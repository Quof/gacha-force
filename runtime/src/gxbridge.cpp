// Puente GX: docs/RUNTIME-NATIVO.md 17.13 y gxbridge.hpp.
//
// Formatos (fuente: Dolphin, lib/ModernGekko/vendor/dolphin/Source/Core/VideoCommon):
// - órdenes de la FIFO y sus longitudes: OpcodeDecoding.cpp;
// - registros de formato de vértices (VCD, VAT) y tamaños de cada atributo: CPMemory.h y
//   VertexLoaderBase.cpp;
// - registros BP de texturas, paletas (0x64/0x65) y copias de EFB (0x49-0x52): BPMemory.h.
// Las órdenes propias de aurora y su contenido: lib/aurora/lib/gx/command_processor.cpp
// (handle_aurora) y lib/aurora/lib/dolphin/gx (las escribe igual su API GX).
#include "gxbridge.hpp"

#include "guest.hpp"

#include <dolphin/gx/GXAurora.h>
#include <dolphin/gx/GXCommandList.h>

#include <algorithm>
#include <cmath>
#include <bit>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace gatcha {
namespace {

// Órdenes propias de aurora: GX_AURORA (GXCommandList.h) y sus subórdenes (GXAurora.h).
constexpr uint8_t kAuroraOpcode = GX_AURORA;
constexpr uint16_t kAuroraArrayBase = GX_AURORA_LOAD_ARRAYBASE;  // | índice del array (0-15)
constexpr uint16_t kAuroraTexObj = GX_AURORA_LOAD_TEXOBJ;
constexpr uint16_t kAuroraTlut = GX_AURORA_LOAD_TLUT;
constexpr uint16_t kAuroraCopySrc = GX_AURORA_LOAD_COPY_SRC;
constexpr uint16_t kAuroraCopyDst = GX_AURORA_LOAD_COPY_DST;
constexpr uint16_t kAuroraCopyDest = GX_AURORA_LOAD_COPY_DEST;
constexpr uint16_t kAuroraDispCopySrc = GX_AURORA_LOAD_DISP_COPY_SRC;

constexpr uint32_t kMem1Size = 24u << 20;

uint16_t be16(const uint8_t* p) { return uint16_t((p[0] << 8) | p[1]); }
uint32_t be32(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}

// Bytes de una componente (CPMemory.h, ComponentFormat): u8, s8, u16, s16, float.
unsigned comp_size(unsigned format) { return format <= 1 ? 1 : format <= 3 ? 2 : 4; }
// Color directo (ColorFormat): RGB565, RGB888, RGB888x, RGBA4444, RGBA6666, RGBA8888.
constexpr unsigned kColorSize[8] = {2, 3, 4, 2, 3, 4, 4, 4};

// Tamaño en bytes de una imagen de textura con sus bloques (y sus mips), para comprobar que cae
// dentro de MEM1. Bloques de 32 bytes: 8x8 para 4 bits, 8x4 para 8 bits, 4x4 para 16 bits; RGBA8
// son 4x4 en dos bloques (64 bytes); CMPR, 8x8 en 4 subbloques de 8 bytes.
uint32_t texture_bytes(unsigned fmt, uint32_t w, uint32_t h, bool mips) {
  unsigned bw, bh, bb;
  switch (fmt) {
  case 0x0: case 0x8: case 0xE: bw = 8; bh = 8; bb = 32; break;  // I4, C4, CMPR
  case 0x1: case 0x2: case 0x9: bw = 8; bh = 4; bb = 32; break;  // I8, IA4, C8
  case 0x6: bw = 4; bh = 4; bb = 64; break;                      // RGBA8
  default: bw = 4; bh = 4; bb = 32; break;                       // IA8, RGB565, RGB5A3, C14X2
  }
  uint32_t total = 0;
  for (;;) {
    total += ((w + bw - 1) / bw) * ((h + bh - 1) / bh) * bb;
    if (!mips || (w == 1 && h == 1))
      break;
    w = std::max(1u, w / 2);
    h = std::max(1u, h / 2);
  }
  return total;
}

}  // namespace

void GxBridge::emit_u16(uint16_t v) {
  out_.push_back(uint8_t(v >> 8));
  out_.push_back(uint8_t(v));
}
void GxBridge::emit_u32(uint32_t v) {
  for (int s = 24; s >= 0; s -= 8)
    out_.push_back(uint8_t(v >> s));
}
void GxBridge::emit_u64(uint64_t v) {
  for (int s = 56; s >= 0; s -= 8)
    out_.push_back(uint8_t(v >> s));
}
void GxBridge::emit_aurora(uint16_t sub) {
  emit_u8(kAuroraOpcode);
  emit_u16(sub);
}

void GxBridge::write(uint64_t value, unsigned size) {
  const auto t0 = std::chrono::steady_clock::now();
  for (int s = int(size) * 8 - 8; s >= 0; s -= 8)
    in_.push_back(uint8_t(value >> s));
  ++cur_.writes;
  cur_.bytes += size;
  cur_.write_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

void GxBridge::process() {
  if (in_pos_ == in_.size())
    return;
  const auto t0 = std::chrono::steady_clock::now();
  while (in_pos_ < in_.size()) {
    const size_t n = command(in_.data() + in_pos_, in_.size() - in_pos_, false);
    if (n == 0)
      break;  // orden a medias: se espera al resto
    if (dump_frames > 0 && closed_ < uint64_t(dump_frames))
      raw_frame_.insert(raw_frame_.end(), in_.begin() + ptrdiff_t(in_pos_), in_.begin() + ptrdiff_t(in_pos_ + n));
    in_pos_ += n;
  }
  if (in_pos_ == in_.size()) {
    in_.clear();
    in_pos_ = 0;
  } else if (in_pos_ > (1u << 20)) {
    in_.erase(in_.begin(), in_.begin() + ptrdiff_t(in_pos_));
    in_pos_ = 0;
  }
  // Sin la espera al hilo principal (close_frame), que se mide aparte.
  cur_.process_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() - waited_ms_;
  total_wait_ms += waited_ms_;
  waited_ms_ = 0;
}

void GxBridge::fail(const std::string& why, const uint8_t* p, size_t avail) {
  std::string text = "puente GX: " + why + " (bytes:";
  char b[8];
  for (size_t i = 0; i < std::min<size_t>(avail, 24); ++i) {
    std::snprintf(b, sizeof b, " %02X", p[i]);
    text += b;
  }
  text += ")";
  g_.stop(text);
}

// Bytes de un vértice con el formato `vat` (VertexLoaderBase.cpp: posición, normal, colores y
// coordenadas de textura; los índices de matriz son 1 byte cada uno).
size_t GxBridge::vertex_size(unsigned vat) const {
  const uint32_t a = vat_a_[vat], b = vat_b_[vat], c = vat_c_[vat];
  size_t size = 0;
  for (unsigned i = 0; i < 9; ++i)  // PosMatIdx y Tex0-7MatIdx (bits 0-8 de VCD_LO)
    size += (vcd_lo_ >> i) & 1;
  auto attr = [&](unsigned type, size_t direct, size_t index_count) {
    if (type == 1)
      size += direct;
    else if (type == 2)
      size += index_count;
    else if (type == 3)
      size += 2 * index_count;
  };
  // Posición: 2 o 3 componentes.
  attr((vcd_lo_ >> 9) & 3, ((a & 1) ? 3 : 2) * comp_size((a >> 1) & 7), 1);
  // Normal: 3 componentes, o 9 con NBT; con NBT e índices de 3 (bit 31 de VAT_A), 3 índices.
  {
    const bool nbt = (a >> 9) & 1, idx3 = (a >> 31) & 1;
    attr((vcd_lo_ >> 11) & 3, (nbt ? 9 : 3) * comp_size((a >> 10) & 7), nbt && idx3 ? 3 : 1);
  }
  attr((vcd_lo_ >> 13) & 3, kColorSize[(a >> 14) & 7], 1);
  attr((vcd_lo_ >> 15) & 3, kColorSize[(a >> 18) & 7], 1);
  // Coordenadas de textura 0-7: 1 o 2 componentes.
  const unsigned tex_elems[8] = {(a >> 21) & 1, b & 1, (b >> 9) & 1, (b >> 18) & 1,
                                 (b >> 27) & 1, (c >> 5) & 1, (c >> 14) & 1, (c >> 23) & 1};
  const unsigned tex_fmt[8] = {(a >> 22) & 7, (b >> 1) & 7, (b >> 10) & 7, (b >> 19) & 7,
                               (b >> 28) & 7, (c >> 6) & 7, (c >> 15) & 7, (c >> 24) & 7};
  for (unsigned t = 0; t < 8; ++t)
    attr((vcd_hi_ >> (2 * t)) & 3, (tex_elems[t] ? 2 : 1) * comp_size(tex_fmt[t]), 1);
  return size;
}

// Antes de un dibujo: las bases de los arrays indexados que use (con el tamaño hasta el mayor
// índice del dibujo) y las texturas cambiadas.
void GxBridge::before_draw(const uint8_t* p, unsigned vat, unsigned count) {
  const uint32_t a = vat_a_[vat], b = vat_b_[vat], c = vat_c_[vat];
  struct Attr {
    unsigned array, type, indices;
    uint32_t elem;
  };
  Attr attrs[12];
  unsigned n = 0;
  size_t offset = 0;
  for (unsigned i = 0; i < 9; ++i)
    offset += (vcd_lo_ >> i) & 1;
  const unsigned types[12] = {
      (vcd_lo_ >> 9) & 3,  (vcd_lo_ >> 11) & 3, (vcd_lo_ >> 13) & 3, (vcd_lo_ >> 15) & 3,
      (vcd_hi_ >> 0) & 3,  (vcd_hi_ >> 2) & 3,  (vcd_hi_ >> 4) & 3,  (vcd_hi_ >> 6) & 3,
      (vcd_hi_ >> 8) & 3,  (vcd_hi_ >> 10) & 3, (vcd_hi_ >> 12) & 3, (vcd_hi_ >> 14) & 3};
  const bool nbt = (a >> 9) & 1, idx3 = (a >> 31) & 1;
  const uint32_t direct[12] = {
      uint32_t(((a & 1) ? 3 : 2) * comp_size((a >> 1) & 7)),
      uint32_t((nbt ? 9 : 3) * comp_size((a >> 10) & 7)),
      kColorSize[(a >> 14) & 7],
      kColorSize[(a >> 18) & 7],
      uint32_t((((a >> 21) & 1) ? 2 : 1) * comp_size((a >> 22) & 7)),
      uint32_t(((b & 1) ? 2 : 1) * comp_size((b >> 1) & 7)),
      uint32_t((((b >> 9) & 1) ? 2 : 1) * comp_size((b >> 10) & 7)),
      uint32_t((((b >> 18) & 1) ? 2 : 1) * comp_size((b >> 19) & 7)),
      uint32_t((((b >> 27) & 1) ? 2 : 1) * comp_size((b >> 28) & 7)),
      uint32_t((((c >> 5) & 1) ? 2 : 1) * comp_size((c >> 6) & 7)),
      uint32_t((((c >> 14) & 1) ? 2 : 1) * comp_size((c >> 15) & 7)),
      uint32_t((((c >> 23) & 1) ? 2 : 1) * comp_size((c >> 24) & 7))};
  // Disposición del vértice: posiciones de cada atributo indexado.
  size_t pos[12];
  for (unsigned i = 0; i < 12; ++i) {
    const unsigned t = types[i];
    const unsigned indices = (i == 1 && nbt && idx3) ? 3 : 1;
    pos[i] = offset;
    if (t == 1) {
      offset += direct[i];
    } else if (t >= 2) {
      // Con índices, un elemento del array: en NBT con 3 índices cada uno apunta a un vector.
      const uint32_t elem = (i == 1 && nbt && idx3) ? direct[i] / 3 : direct[i];
      attrs[n++] = {i, t, indices, elem};
      offset += (t == 2 ? 1 : 2) * indices;
    }
  }
  const size_t vsize = offset;
  for (unsigned k = 0; k < n; ++k) {
    const Attr& at = attrs[k];
    uint32_t max_index = 0;
    const size_t base = pos[at.array];
    for (unsigned v = 0; v < count; ++v) {
      const uint8_t* q = p + 3 + v * vsize + base;
      for (unsigned j = 0; j < at.indices; ++j) {
        const uint32_t idx = at.type == 2 ? q[j] : be16(q + 2 * j);
        // El índice "todo unos" (0xFF o 0xFFFF) no dibuja el vértice (VertexLoaderBase).
        if (idx != (at.type == 2 ? 0xFFu : 0xFFFFu))
          max_index = std::max(max_index, idx);
      }
    }
    const uint32_t stride = array_stride_[at.array] & 0xFF;
    send_array(at.array, max_index * std::max(stride, 1u) + std::max(at.elem, stride));
  }
  choose_projection(p + 3, vat, count, pos[0], vsize);
  name_matrices(p, vsize);
  ++cur_.draws;
  send_textures();
}

void GxBridge::note_matrix(uint32_t address, uint32_t count, size_t offset) {
  sites_.push_back({0, uint32_t(offset), uint16_t(address), uint16_t(count)});
}

// The matrices loaded since the last draw are those of this one. Its name is what does not change while
// the object moves: kind and number of vertices, where they are and with what texture.
void GxBridge::name_matrices(const uint8_t* draw, size_t stride) {
  if (sites_waiting_ == sites_.size())
    return;
  uint64_t h = 0xCBF29CE484222325ull;
  const auto mix = [&h](uint64_t v) { h = (h ^ v) * 0x100000001B3ull, h ^= h >> 29; };
  mix(draw[0]);
  mix(be16(draw + 1));
  mix(uint64_t(vcd_lo_) << 32 | vcd_hi_);
  mix(tex_image3_[0]);
  if (((vcd_lo_ >> 9) & 3) >= 2) {
    mix(array_base_[0]);
    for (size_t i = 0; i < std::min<size_t>(stride, 24); ++i)
      mix(draw[3 + i]);
  }
  for (; sites_waiting_ < sites_.size(); ++sites_waiting_) {
    MatrixSite& s = sites_[sites_waiting_];
    s.key = (h ^ (uint64_t(s.address) << 16 | s.count)) * 0x9E3779B97F4A7C15ull;
  }
}

void GxBridge::keep_matrices(uint32_t address, const uint8_t* values, uint32_t count) {
  for (uint32_t i = 0; i < count && address + i < std::size(matrices_); ++i)
    matrices_[address + i] = std::bit_cast<float>(be32(values + 4 * i));
}

// Whether a draw of the flat layer reaches both sides of the original picture.
bool GxBridge::spans_picture(const uint8_t* vertices, unsigned vat, unsigned count, size_t position, size_t stride) const {
  const uint32_t a = vat_a_[vat];
  const unsigned type = (vcd_lo_ >> 9) & 3, format = (a >> 1) & 7, parts = (a & 1) ? 3 : 2;
  const float scale = format < 4 ? 1.f / float(1u << ((a >> 4) & 0x1F)) : 1.f;
  const size_t size = comp_size(format);
  const bool own_matrix = vcd_lo_ & 1;  // each vertex brings its matrix
  const bool perspective = projection_type_ == 0;
  float low = 1e9f, high = -1e9f;
  for (unsigned v = 0; v < count; ++v) {
    const uint8_t* const vertex = vertices + v * stride;
    const uint8_t* p = vertex + position;
    if (type >= 2) {
      const uint32_t index = type == 2 ? p[0] : be16(p);
      if (index == (type == 2 ? 0xFFu : 0xFFFFu))
        continue;
      p = g_.ptr(0x80000000u | ((array_base_[0] & 0x03FFFFFFu) + index * (array_stride_[0] & 0xFF)), uint32_t(parts * size));
      if (!p)
        return false;
    }
    float in[3] = {0, 0, 0};
    for (unsigned k = 0; k < parts; ++k, p += size) {
      switch (format) {
      case 0: in[k] = float(p[0]); break;
      case 1: in[k] = float(int8_t(p[0])); break;
      case 2: in[k] = float(be16(p)); break;
      case 3: in[k] = float(int16_t(be16(p))); break;
      default: in[k] = std::bit_cast<float>(be32(p)); break;
      }
      in[k] *= scale;
    }
    const uint32_t row = (own_matrix ? vertex[0] & 0x3F : matrix_index_) * 4;
    if (row + 12 > std::size(matrices_))
      return false;
    const float* const m = &matrices_[row];
    const float x = m[0] * in[0] + m[1] * in[1] + m[2] * in[2] + m[3];
    const float z = m[8] * in[0] + m[9] * in[1] + m[10] * in[2] + m[11];
    if (perspective && z > -1e-3f)
      continue;
    const float at = perspective ? (projection_[0] * x + projection_[1] * z) / -z : projection_[0] * x + projection_[1];
    low = std::min(low, at);
    high = std::max(high, at);
  }
  // The perspective ones already have the wider view: the original picture ends sooner.
  const float edge = perspective ? 0.97f / projection_wide_ : 0.97f;
  return low <= -edge && high >= edge;
}

void GxBridge::choose_projection(const uint8_t* vertices, unsigned vat, unsigned count, size_t position, size_t stride) {
  const float wide = g_.camera_aspect.load(std::memory_order_relaxed);
  int choice = 0;
  projection_wide_ = wide;
  if (wide != 1.f) {
    if (projection_type_ != 0) {
      // Pictures (the logos, the film) keep their shape; plain colours fill the screen.
      choice = vcd_hi_ == 0 && spans_picture(vertices, vat, count, position, stride) ? 0 : 1;
    } else if (std::abs(projection_[2] - 3.7320508f) < 1e-3f) {  // cot(30 / 2)
      choice = spans_picture(vertices, vat, count, position, stride) ? 1 : 0;
    }
  }
  if (choice == projection_sent_)
    return;
  projection_sent_ = choice;
  float p[6];
  std::copy(std::begin(projection_), std::end(projection_), p);
  if (choice == 1) {
    const float factor = projection_type_ != 0 ? 1.f / wide : wide;
    p[0] *= factor;
    p[1] *= factor;
  }
  emit_u8(0x10);
  emit_u32((6u << 16) | 0x1020);
  note_matrix(0x1020, 6, out_.size());
  for (const float f : p)
    emit_u32(std::bit_cast<uint32_t>(f));
  emit_u32(projection_type_);
}

void GxBridge::send_array(unsigned idx, uint32_t size) {
  if (array_sent_[idx] && array_sent_size_[idx] >= size) {
    // aurora lo vuelve a copiar la primera vez que se usa en cada fotograma.
    if (array_counted_[idx] != closed_ + 1) {
      array_counted_[idx] = closed_ + 1;
      cur_.array_bytes += array_sent_size_[idx];
    }
    return;
  }
  const uint32_t phys = array_base_[idx] & 0x03FFFFFFu;
  if (phys >= kMem1Size)
    g_.stop("puente GX: array " + std::to_string(idx) + " fuera de MEM1");
  // Redondeado a 4 KiB para no reenviar el array en cada dibujo que use un índice mayor.
  size = std::min((size + 4095u) & ~4095u, kMem1Size - phys);
  emit_aurora(uint16_t(kAuroraArrayBase | idx));
  emit_u64(uint64_t(reinterpret_cast<uintptr_t>(g_.ptr(0x80000000u | phys, size))));
  emit_u32(size);
  emit_u8(0);  // big-endian
  array_sent_[idx] = true;
  array_sent_size_[idx] = size;
  array_counted_[idx] = closed_ + 1;
  cur_.array_bytes += size;
}

void GxBridge::send_textures() {
  for (unsigned i = 0; i < 8; ++i) {
    if (!tex_dirty_[i])
      continue;
    tex_dirty_[i] = false;
    const uint32_t img0 = tex_image0_[i], img3 = tex_image3_[i];
    const uint32_t phys = (img3 & 0x00FFFFFFu) << 5;
    if (phys == 0)
      continue;  // sin imagen todavía
    const uint32_t w = (img0 & 0x3FF) + 1, h = ((img0 >> 10) & 0x3FF) + 1;
    const unsigned fmt = (img0 >> 20) & 0xF;
    const bool mips = ((tex_mode0_[i] >> 5) & 3) != 0;  // TexMode0.min_filter & 3
    const uint32_t bytes = texture_bytes(fmt, w, h, mips);
    if (phys >= kMem1Size || bytes > kMem1Size - phys) {
      char t[120];
      std::snprintf(t, sizeof t, "textura %u fuera de MEM1: %08X, %ux%u formato %u", i, phys, w, h, fmt);
      g_.stop(std::string("puente GX: ") + t);
    }
    uint32_t tlut_slot = 0;
    if (fmt == 0x8 || fmt == 0x9 || fmt == 0xA) {
      // Paleta: el registro de TLUT de la textura da su sitio en TMEM y su formato; la carga
      // (BP 0x64/0x65) que dejó ahí la paleta da su dirección en la RAM y sus entradas.
      const uint32_t tmem = tex_tlut_[i] & 0x3FF, tfmt = (tex_tlut_[i] >> 10) & 3;
      const auto it = std::find_if(tlut_loads_.begin(), tlut_loads_.end(),
                                   [&](const TlutLoad& l) { return l.tmem == tmem; });
      if (it == tlut_loads_.end()) {
        std::fprintf(stderr, "[gx] textura %u con paleta en TMEM %03X sin cargar\n", i, tmem);
        continue;
      }
      tlut_slot = uint32_t(it - tlut_loads_.begin());
      emit_aurora(kAuroraTlut);
      emit_u8(uint8_t(tlut_slot));
      emit_u64(uint64_t(reinterpret_cast<uintptr_t>(g_.ptr(0x80000000u | it->addr, it->entries * 2))));
      emit_u32(tfmt);
      emit_u16(uint16_t(it->entries));
      emit_u32(0);  // sin identificador: aurora reconoce la paleta por su contenido
      emit_u32(0);
    }
    emit_aurora(kAuroraTexObj);
    emit_u8(uint8_t(i));
    emit_u64(uint64_t(reinterpret_cast<uintptr_t>(g_.ptr(0x80000000u | phys, bytes))));
    emit_u32(w);
    emit_u32(h);
    emit_u32(fmt);
    emit_u32(tlut_slot);
    emit_u8(mips ? 1 : 0);
    emit_u32(0);  // sin identificador: aurora reconoce la textura por su contenido (hash)
    emit_u32(0);
  }
}

// Origen del viewport (XF 0x101D/0x101E, palabras 3 y 4). En el hardware la esquina es
// origen - 2 × (campo de BP 0x59 & 0x1FF) - tamaño / 2 (VertexManagerBase.cpp:698-699 de Dolphin);
// aurora resta siempre 340 (lib/gx/regs.cpp, xf_load_viewport, igual que su GXSetViewport).
// Se manda origen - 2 × campo + 340, que en aurora da la misma esquina.
uint32_t GxBridge::viewport_origin_fix(unsigned word, uint32_t bits) const {
  if (word != 3 && word != 4)
    return bits;
  const uint32_t field = word == 3 ? (bp_[0x59] & 0x1FF) : ((bp_[0x59] >> 10) & 0x1FF);
  float f;
  std::memcpy(&f, &bits, 4);
  f = f - 2.0f * float(field) + 340.0f;
  uint32_t out;
  std::memcpy(&out, &f, 4);
  return out;
}

void GxBridge::emit_xf_viewport() {
  if (xf_viewport_valid_ != 0x3F)
    return;
  emit_u8(0x10);
  emit_u32((5u << 16) | 0x101A);
  for (unsigned w = 0; w < 6; ++w)
    emit_u32(viewport_origin_fix(w, xf_viewport_[w]));
}

void GxBridge::call_display_list(uint32_t addr, uint32_t size) {
  const uint32_t phys = addr & 0x03FFFFFFu;
  const uint8_t* dl = g_.ptr(0x80000000u | phys, size);
  if (dl == nullptr)
    g_.stop("puente GX: display list fuera de MEM1");
  size_t pos = 0;
  while (pos < size) {
    const size_t n = command(dl + pos, size - pos, true);
    if (n == 0)
      break;  // relleno final incompleto: el hardware lo ignora
    pos += n;
  }
}

size_t GxBridge::command(const uint8_t* p, size_t avail, bool dl) {
  const uint8_t op = p[0];
  if (op == 0x00)
    return 1;  // NOP
  if (op >= 0x80 && op < 0xC0) {
    if (avail < 3)
      return 0;
    const unsigned vat = op & 7, count = be16(p + 1);
    const size_t len = 3 + count * vertex_size(vat);
    if (avail < len)
      return 0;
    before_draw(p, vat, count);
    emit(p, len);
    return len;
  }
  switch (op) {
  case 0x08: {  // CP
    if (avail < 6)
      return 0;
    const uint8_t reg = p[1];
    const uint32_t v = be32(p + 2);
    if (reg >= 0xA0 && reg < 0xB0) {  // base de un array: se manda como orden de aurora
      array_base_[reg - 0xA0] = v;
      array_sent_[reg - 0xA0] = false;
      return 6;
    }
    if (reg == 0x30) matrix_index_ = v & 0x3F;
    if (reg == 0x50) vcd_lo_ = v;
    else if (reg == 0x60) vcd_hi_ = v;
    else if (reg >= 0x70 && reg < 0x78) vat_a_[reg - 0x70] = v;
    else if (reg >= 0x80 && reg < 0x88) vat_b_[reg - 0x80] = v;
    else if (reg >= 0x90 && reg < 0x98) vat_c_[reg - 0x90] = v;
    else if (reg >= 0xB0 && reg < 0xC0) array_stride_[reg - 0xB0] = v;
    emit(p, 6);
    return 6;
  }
  case 0x10: {  // XF: cabecera con (cuenta - 1) en los bits 16-19 y la dirección
    if (avail < 5)
      return 0;
    const uint32_t hdr = be32(p + 1);
    if (hdr >> 20)
      fail("orden XF con cuenta mayor de 16", p, avail);
    const uint32_t count = ((hdr >> 16) & 0xF) + 1, addr = hdr & 0xFFFF;
    const size_t len = 5 + 4 * count;
    if (avail < len)
      return 0;
    if (addr < 0x100)
      keep_matrices(addr, p + 5, count);
    if (addr == 0x1018)
      matrix_index_ = be32(p + 5) & 0x3F;
    if (addr == 0x1020 && count == 7) {  // projection (GXSetProjection): sent with the next draw
      for (uint32_t k = 0; k < 6; ++k)
        projection_[k] = std::bit_cast<float>(be32(p + 5 + 4 * k));
      projection_type_ = be32(p + 5 + 4 * 6);
      projection_sent_ = -1;
      return len;
    }
    if (addr + count <= 0x101A || addr > 0x101F) {
      if (addr < 0x100 || (addr >= 0x400 && addr < 0x600))
        note_matrix(addr, count, out_.size() + 5);
      emit(p, len);
      return len;
    }
    // Toca el viewport: se guarda y se manda con el origen en el convenio de aurora.
    std::vector<uint8_t> q(p, p + len);
    for (uint32_t k = 0; k < count; ++k) {
      if (addr + k < 0x101A || addr + k > 0x101F)
        continue;
      const unsigned w = addr + k - 0x101A;
      xf_viewport_[w] = be32(p + 5 + 4 * k);
      xf_viewport_valid_ |= 1u << w;
      const uint32_t fixed = viewport_origin_fix(w, xf_viewport_[w]);
      q[5 + 4 * k] = uint8_t(fixed >> 24); q[6 + 4 * k] = uint8_t(fixed >> 16);
      q[7 + 4 * k] = uint8_t(fixed >> 8); q[8 + 4 * k] = uint8_t(fixed);
    }
    emit(q.data(), len);
    return len;
  }
  case 0x20: case 0x28: case 0x30: case 0x38: {  // carga indexada de XF desde los arrays 12-15
    if (avail < 5)
      return 0;
    const unsigned array = 12 + (op - 0x20) / 8;
    const uint32_t index = be16(p + 1), len = ((be16(p + 3) >> 12) + 1) * 4;
    send_array(array, index * (array_stride_[array] & 0xFF) + len);
    if (const uint32_t to = be16(p + 3) & 0xFFF; to < 0x100)
      if (const uint8_t* m = g_.ptr(0x80000000u | ((array_base_[array] & 0x03FFFFFFu) + index * (array_stride_[array] & 0xFF)), len))
        keep_matrices(to, m, len / 4);
    emit(p, 5);
    return 5;
  }
  case 0x40: {  // CALL_DL: dirección y tamaño; se mete su contenido
    if (avail < 9)
      return 0;
    if (dl)
      fail("display list dentro de otra", p, avail);
    call_display_list(be32(p + 1), be32(p + 5));
    return 9;
  }
  case 0x48:  // invalidar la caché de vértices
    emit(p, 1);
    return 1;
  case 0x61: {  // BP
    if (avail < 5)
      return 0;
    const uint8_t reg = p[1];
    const uint32_t raw = (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 8) | p[4];
    // BP 0xFE: máscara de la siguiente escritura BP (BPMemory.h, BPMEM_BP_MASK).
    if (reg == 0xFE) {
      bp_mask_ = raw;
      emit(p, 5);
      return 5;
    }
    const uint32_t v = (bp_[reg] & ~bp_mask_) | (raw & bp_mask_);
    bp_mask_ = 0xFFFFFF;
    bp_[reg] = v;
    if (reg == 0x45) {  // fin de dibujo (BPMEM_SETDRAWDONE)
      pe_events.push_back({true, 0, closed_});
      if (cur_.draws != 0)
        ++early_done;
      return 5;
    }
    if (reg == 0x47)  // token sin interrupción (BPMEM_PE_TOKEN_ID)
      return 5;
    if (reg == 0x48) {  // token con interrupción (BPMEM_PE_TOKEN_INT_ID)
      pe_events.push_back({false, uint16_t(v), closed_});
      return 5;
    }
    if (reg == 0x59) {
      // Desplazamiento del scissor. En el hardware se resta 2 × (campo & 0x1FF) a las coordenadas
      // del scissor y del viewport, y el SDK guarda (desplazamiento + 342) / 2 (BPMemory.h:1265-1276
      // y BPFunctions.cpp:81-97 de Dolphin; este juego escribe 0x02ACAB: 171 y 171). aurora, como su
      // GXSetScissorBoxOffset guarda (desplazamiento - 342) / 2, extiende el signo y lo SUMA
      // (lib/gx/regs.cpp, bp_scissor). Se le manda -(campo & 0x1FF), que sumado da lo mismo que
      // el hardware (sin la vuelta cada 1024 del hardware). La máscara BP ya está aplicada en v.
      const uint32_t hx = v & 0x1FF, hy = (v >> 10) & 0x1FF;
      const uint32_t nv = ((0x400u - hx) & 0x3FF) | (((0x400u - hy) & 0x3FF) << 10);
      const uint8_t mask[5] = {0x61, 0xFE, 0xFF, 0xFF, 0xFF};
      const uint8_t q[5] = {0x61, 0x59, uint8_t(nv >> 16), uint8_t(nv >> 8), uint8_t(nv)};
      emit(mask, 5);
      emit(q, 5);
      emit_xf_viewport();  // el origen del viewport depende de este desplazamiento
      return 5;
    }
    if (reg == 0x64)  // dirección en la RAM de la paleta a cargar (BPMEM_LOADTLUT0)
      return 5;
    if (reg == 0x65) {  // carga de paleta: sitio en TMEM (bits 0-9) y líneas de 32 bytes (10-20)
      const uint32_t tmem = v & 0x3FF, entries = ((v >> 10) & 0x7FF) * 16;
      // La GameCube no mira los bits altos de la dirección (BPStructs.cpp:403-408 de Dolphin:
      // tlut_src << 5 & 0x01FFFFFF); este juego los pone (p. ej. 2797CF y E797CF).
      const uint32_t addr = ((bp_[0x64] & 0x00FFFFFFu) << 5) & 0x01FFFFFFu;
      auto it = std::find_if(tlut_loads_.begin(), tlut_loads_.end(), [&](const TlutLoad& l) { return l.tmem == tmem; });
      if (it != tlut_loads_.end()) {
        it->addr = addr;
        it->entries = entries;
      } else if (tlut_loads_.size() < 20) {  // MaxTluts de aurora
        tlut_loads_.push_back({tmem, addr, entries});
      } else {
        fail("más de 20 sitios de paleta en TMEM", p, avail);
      }
      tex_dirty_.fill(true);
      return 5;
    }
    if ((reg >= 0x80 && reg < 0x9C) || (reg >= 0xA0 && reg < 0xBC)) {
      const unsigned idx = reg & 0x1F, kind = idx / 4, map = (idx & 3) + (reg >= 0xA0 ? 4 : 0);
      switch (kind) {
      case 0: tex_mode0_[map] = v; break;
      case 1: tex_mode1_[map] = v; break;
      case 2: tex_image0_[map] = v; break;
      case 5: tex_image3_[map] = v; break;
      case 6: tex_tlut_[map] = v; break;
      default: break;
      }
      tex_dirty_[map] = true;
      emit(p, 5);
      return 5;
    }
    if (reg == 0x52) {  // copia de la EFB
      const uint32_t tl = bp_[0x49], sz = bp_[0x4A];
      const uint32_t x = tl & 0x3FF, y = (tl >> 10) & 0x3FF;
      const uint32_t w = (sz & 0x3FF) + 1, h = ((sz >> 10) & 0x3FF) + 1;
      if ((v >> 14) & 1) {  // a la XFB: fin de fotograma
        emit_aurora(kAuroraDispCopySrc);
        emit_u32(x); emit_u32(y); emit_u32(w); emit_u32(h);
        emit(p, 5);
        close_frame();
        return 5;
      }
      // A textura. Formato (como lo codifica GXSetTexCopyDst): bit 3 = bit 3 del formato, bits
      // 4-6 = bits 0-2, bits 15-16 = 3 en los de intensidad; copia de Z si PE está en Z24 (BP
      // 0x43, formato de píxel 3), que es lo que hace GXCopyTex antes de una copia de Z.
      const unsigned low = ((v >> 3) & 1) << 3 | ((v >> 4) & 7);
      const bool intensity = ((v >> 15) & 3) == 3, z = (bp_[0x43] & 7) == 3;
      unsigned fmt;
      if (z) {
        fmt = low == 1 ? 0x11 : low == 3 ? 0x13 : low == 6 ? 0x16 : 0x30 | low;
      } else if (intensity) {
        fmt = low == 6 ? 0x26 : low;
      } else {
        fmt = (low >= 4 && low <= 6) ? low : 0x20 | low;
      }
      const bool half = (v >> 9) & 1;
      const uint32_t dw = half ? (w + 1) / 2 : w, dh = half ? (h + 1) / 2 : h;
      const uint32_t phys = (bp_[0x4B] & 0x00FFFFFFu) << 5;
      const uint32_t stride = (bp_[0x4D] & 0x3FF) * 32;
      const uint32_t size = stride * ((dh + 3) / 4);
      emit_aurora(kAuroraCopySrc);
      emit_u32(x); emit_u32(y); emit_u32(w); emit_u32(h);
      emit_aurora(kAuroraCopyDst);
      emit_u32(dw); emit_u32(dh); emit_u32(fmt); emit_u8(half ? 1 : 0);
      emit_aurora(kAuroraCopyDest);
      emit_u64(uint64_t(reinterpret_cast<uintptr_t>(g_.ptr(0x80000000u | phys, std::max(size, 1u)))));
      emit(p, 5);
      auto it = std::find_if(copy_dests_.begin(), copy_dests_.end(), [&](const CopyDest& d) { return d.addr == phys; });
      if (it == copy_dests_.end())
        copy_dests_.push_back({phys, size, closed_});
      else
        it->size = std::max(it->size, size);
      return 5;
    }
    emit(p, 5);
    return 5;
  }
  default:
    fail("orden desconocida", p, avail);
  }
}

void GxBridge::close_frame() {
  cur_.out_bytes = out_.size();
  stats.push_back(cur_);
  cur_ = {};
  if (dump_frames > 0 && closed_ < uint64_t(dump_frames) && !dump_dir.empty()) {
    std::filesystem::create_directories(dump_dir);
    const std::string n = std::to_string(closed_);
    std::ofstream(dump_dir + "/fifo-" + n + ".bin", std::ios::binary)
        .write(reinterpret_cast<const char*>(raw_frame_.data()), std::streamsize(raw_frame_.size()));
    std::ofstream(dump_dir + "/aurora-" + n + ".bin", std::ios::binary)
        .write(reinterpret_cast<const char*>(out_.data()), std::streamsize(out_.size()));
  }
  raw_frame_.clear();
  ++closed_;
  // Si el hilo principal se retrasa, el juego espera, como con una GPU ocupada. No se puede tirar
  // ningún fotograma (cambian registros que valen para los siguientes) ni juntar varios en uno:
  // sus arrays de vértices desbordan el búfer de 8 MiB de aurora, que aborta. Guest::service_events
  // descuenta la espera como parada del host (17.10).
  const auto wait_start = std::chrono::steady_clock::now();
  std::unique_lock lock{frames_mutex_};
  while (frames_.size() >= kMaxQueued && !g_.stop_requested.load(std::memory_order_relaxed))
    frames_cv_.wait_for(lock, std::chrono::milliseconds(20));
  waited_ms_ += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - wait_start).count();
  sites_.resize(sites_waiting_);  // those that nothing used
  frames_.push_back({std::move(out_), std::move(sites_)});
  out_.clear();
  sites_.clear();
  sites_waiting_ = 0;
  ready_cv_.notify_one();
}

void GxBridge::frame_consumed(double ms) {
  aurora_ms_sum = aurora_ms_sum + ms;
  aurora_ms_max = std::max(aurora_ms_max.load(), ms);
  consumed_.fetch_add(1, std::memory_order_release);
  g_.wake();
}

bool GxBridge::take_frame(GxFrame& out, std::chrono::milliseconds wait) {
  std::unique_lock lock{frames_mutex_};
  if (!ready_cv_.wait_for(lock, wait, [this] { return !frames_.empty(); }))
    return false;
  out = std::move(frames_.front());
  frames_.pop_front();
  frames_cv_.notify_one();
  return true;
}

size_t GxBridge::frames_queued() {
  std::lock_guard lock{frames_mutex_};
  return frames_.size();
}

}  // namespace gatcha
