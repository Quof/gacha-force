#include "interpolate.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <unordered_map>

namespace gatcha {
namespace {

constexpr uint16_t kTextureMatrices = 0x78, kProjection = 0x1020;

float load(const uint8_t* p) {
  return std::bit_cast<float>(uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]);
}
void store(uint8_t* p, float f) {
  const uint32_t v = std::bit_cast<uint32_t>(f);
  p[0] = uint8_t(v >> 24), p[1] = uint8_t(v >> 16), p[2] = uint8_t(v >> 8), p[3] = uint8_t(v);
}

bool places(const MatrixSite& s) { return s.address < kTextureMatrices && s.count >= 12; }

bool textures(const MatrixSite& s) {
  return (s.address >= kTextureMatrices && s.address < 0x100) || (s.address >= 0x500 && s.address < 0x600);
}

float length(float x, float y, float z) { return std::sqrt(x * x + y * y + z * z); }

// How far a placement moves, relative to its distance to the camera.
float distance(const float* a, const float* b) {
  return length(a[3] - b[3], a[7] - b[7], a[11] - b[11]) / std::max({std::abs(a[11]), std::abs(b[11]), 1.f});
}

// A placement goes from `a` to `b`; `step` is what it moved in the frame before, or null.
bool moves_on(const float* a, const float* b, const float* step) {
  const float far = distance(a, b);
  // Small movements always; large ones only if it was already moving about as much.
  float allowed = 0.05f;
  if (step)
    allowed = std::max(allowed, 2.5f * length(step[3], step[7], step[11]) / std::max(std::abs(b[11]), 1.f) + 0.01f);
  if (!(far <= std::min(allowed, 0.3f)))
    return false;
  // Turning more than about 50 degrees at once, or changing size.
  float change = 0, size = 0;
  for (int r = 0; r < 3; ++r)
    for (int c = 0; c < 3; ++c) {
      const float d = a[r * 4 + c] - b[r * 4 + c];
      change += d * d;
      size += b[r * 4 + c] * b[r * 4 + c];
    }
  return change <= size * 0.5f;
}

}  // namespace

void Interpolator::next(const GxFrame& frame) {
  const std::vector<MatrixSite> old = std::move(previous_);
  const std::vector<uint32_t> old_at = std::move(previous_at_);
  const std::vector<uint8_t> old_state = std::move(state_);
  const std::vector<float> old_values = std::move(values_), old_steps = std::move(steps_);
  previous_ = frame.sites;
  previous_at_.clear();
  values_.clear();
  moves_.clear();
  for (const MatrixSite& s : previous_) {
    previous_at_.push_back(uint32_t(values_.size()));
    for (uint32_t i = 0; i < s.count; ++i)
      values_.push_back(load(&frame.commands[s.offset + i * 4]));
  }
  steps_.assign(values_.size(), 0.f);
  ends_ = values_;
  state_.assign(previous_.size(), kUnknown);
  if (old.empty())
    return;

  std::unordered_map<uint64_t, std::vector<uint32_t>> known, seen;
  known.reserve(old.size());
  seen.reserve(previous_.size());
  for (uint32_t i = 0; i < old.size(); ++i)
    known[old[i].key].push_back(i);
  for (uint32_t i = 0; i < previous_.size(); ++i)
    seen[previous_[i].key].push_back(i);
  uint32_t placed = 0, jumped = 0;
  const auto step_of = [&](uint32_t i) { return old_state[i] == kKnown ? &old_steps[old_at[i]] : nullptr; };
  for (const auto& [key, now] : seen) {
    const auto it = known.find(key);
    if (it == known.end())
      continue;
    const auto& then = it->second;
    const bool same_number = then.size() == now.size();
    for (size_t n = 0; n < now.size(); ++n) {
      const uint32_t index = now[n];
      const MatrixSite& s = previous_[index];
      const float* const b = &values_[previous_at_[index]];
      float* const step = &steps_[previous_at_[index]];
      uint32_t match = then[std::min(n, then.size() - 1)];
      if (!std::all_of(b, b + s.count, [](float v) { return std::isfinite(v); }))
        continue;

      if (places(s)) {
        ++placed;
        bool ok = same_number && moves_on(&old_values[old_at[match]], b, step_of(match));
        // Several with the same shape, and some came or went: the closest to where each one would be.
        if (!ok && then.size() > 1) {
          float best = 1e9f;
          for (const uint32_t c : then) {
            const float* const a = &old_values[old_at[c]];
            const float* const d = step_of(c);
            float expected[12];
            for (int i = 0; i < 12; ++i)
              expected[i] = a[i] + (d ? d[i] : 0.f);
            if (const float gap = distance(expected, b); gap < best && moves_on(a, b, d))
              best = gap, match = c, ok = true;
          }
        }
        jumped += !ok;
        if (!ok)
          continue;
      } else if (!same_number) {
        continue;
      }

      const float* const a = &old_values[old_at[match]];
      const float* const before = step_of(match);
      state_[index] = kKnown;
      bool still = true;
      if (textures(s)) {
        // The place in the texture: a jump keeps the speed it had. If it had none, or it is always fast,
        // it is not scrolling but showing another part: no movement.
        bool jump = false, scrolls = before != nullptr;
        for (uint32_t i = 3; i < s.count; i += 4) {
          const float d = std::abs(b[i] - a[i]), was = before ? before[i] : 0.f;
          if (d > 0.004f && std::abs(b[i] - a[i] - was) > 0.5f * std::abs(was) + 0.004f)
            jump = true;
          if (std::abs(was) > 0.12f || (!jump && d > 0.12f))
            scrolls = false, jump = true;
        }
        for (uint32_t i = 0; i < s.count; ++i) {
          step[i] = jump && scrolls ? before[i] : b[i] - a[i];
          still &= step[i] == 0.f;
          if (jump && scrolls)  // up to where it would have been, and not back from where it starts over
            ends_[previous_at_[index] + i] = a[i] + before[i];
        }
        if (jump && !scrolls)
          continue;
      } else {
        if (s.address == kProjection && !(a[0] * b[0] > 0 && std::abs(a[0] / b[0] - 1.f) < 0.1f && a[4] == b[4])) {
          state_[index] = kUnknown;
          continue;
        }
        for (uint32_t i = 0; i < s.count; ++i) {
          step[i] = b[i] - a[i];
          still &= step[i] == 0.f;
        }
      }
      if (!still)
        moves_.push_back({s.offset, s.count, previous_at_[index]});
    }
  }
  // Another camera or another scene: nothing moves.
  if (jumped * 2 > placed) {
    moves_.clear();
    std::fill(state_.begin(), state_.end(), kUnknown);
  }
}

void Interpolator::apply(double t, std::vector<uint8_t>& commands) const {
  const float left = 1.f - float(t);
  for (const Move& m : moves_)
    for (uint32_t i = 0; i < m.count; ++i)
      store(&commands[m.offset + i * 4], ends_[m.at + i] - steps_[m.at + i] * left);
}

}  // namespace gatcha
