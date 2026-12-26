// Frames between those of the game, for displays above 60 Hz.
//
// The game moves everything 60 times per second, and its speed is tied to that. A frame is a list of GX
// commands in which each object is placed by matrices relative to the camera; an extra frame is the same
// list with those matrices part of the way from the previous frame to this one. Objects are recognised
// from one frame to the next by the geometry they draw, and how each one was moving is remembered: that
// tells a movement from a jump (a change of camera, another object with the same shape, a texture that
// scrolls and starts over, the next drawing of an animated one). What jumps is drawn where the game says.
#pragma once

#include <cstdint>
#include <vector>

namespace gatcha {

// Where a frame loads matrices, noted by GxBridge.
struct MatrixSite {
  uint64_t key = 0;     // geometry drawn with it, and register
  uint32_t offset = 0;  // of its first value in the commands (big-endian floats)
  uint16_t address = 0;  // XF register
  uint16_t count = 0;    // values
};

struct GxFrame {
  std::vector<uint8_t> commands;
  std::vector<MatrixSite> sites;
};

class Interpolator {
public:
  // Finds in `frame` the objects of the previous one, and keeps it for the next. Call once per frame.
  void next(const GxFrame& frame);
  // Writes in `commands` (a copy of those of the last frame) the positions at `t`: 0 = previous, 1 = last.
  void apply(double t, std::vector<uint8_t>& commands) const;
  size_t moving() const { return moves_.size(); }
  size_t known() const { return previous_.size(); }

private:
  struct Move {
    uint32_t offset, count, at;  // in the commands, and in ends_ and steps_
  };
  enum : uint8_t { kUnknown, kKnown };  // whether steps_ says how it was moving
  std::vector<MatrixSite> previous_;
  std::vector<uint32_t> previous_at_;  // first value of each site in values_
  std::vector<uint8_t> state_;
  std::vector<float> values_, steps_;  // of the last frame, and how much they changed in it
  std::vector<float> ends_;             // where the movement of the last frame ends
  std::vector<Move> moves_;
};

}  // namespace gatcha
