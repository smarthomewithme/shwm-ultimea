#pragma once
#include <algorithm>
#include <array>
#include <cstdint>

namespace shwm::ultimea {

struct Preset {
  uint8_t version{0};
  uint8_t profile{0};
  uint16_t known{0};
  std::array<int16_t, 10> gain{};
  std::array<uint8_t, 9> values{};
  uint8_t surround_reserved{0};
};
using StoredPreset = std::array<uint8_t, 34>;

inline StoredPreset pack_preset(const Preset &p) {
  StoredPreset b{};
  b[0] = p.version; b[1] = p.profile; b[2] = static_cast<uint8_t>(p.known); b[3] = static_cast<uint8_t>(p.known >> 8);
  for (unsigned i = 0; i < 10; ++i) {
    const auto raw = static_cast<uint16_t>(p.gain[i]);
    b[4 + i * 2] = static_cast<uint8_t>(raw); b[5 + i * 2] = static_cast<uint8_t>(raw >> 8);
  }
  std::copy(p.values.begin(), p.values.end(), b.begin() + 24);
  b[33] = p.surround_reserved;
  return b;
}
inline Preset unpack_preset(const StoredPreset &b) {
  Preset p{};
  p.version = b[0]; p.profile = b[1]; p.known = b[2] | (b[3] << 8);
  for (unsigned i = 0; i < 10; ++i) {
    const int raw = b[4 + i * 2] | (b[5 + i * 2] << 8);
    p.gain[i] = static_cast<int16_t>(raw >= 32768 ? raw - 65536 : raw);
  }
  std::copy_n(b.begin() + 24, p.values.size(), p.values.begin());
  p.surround_reserved = b[33];
  return p;
}

}  // namespace shwm::ultimea
