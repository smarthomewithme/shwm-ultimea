// Generated from model_registry.json; do not edit.
#pragma once
#include <array>
#include <cstdint>
namespace shwm::ultimea {
struct Command { uint8_t get; uint8_t set; };
struct ScalarRange { uint8_t min; uint8_t max; };
inline constexpr std::array<Command,9> commands{{{13,9}, {7,3}, {14,10}, {6,2}, {8,4}, {10,6}, {15,12}, {12,8}, {11,7}}};
inline constexpr std::array<ScalarRange,9> a30_ranges{{{0,1}, {0,40}, {0,1}, {1,4}, {1,6}, {0,3}, {0,5}, {0,3}, {0,5}}};
inline constexpr std::array<uint8_t,18> a30_caps{{0, 1, 1, 0, 0, 0, 1, 1, 1, 0, 0, 0, 1, 0, 0, 1, 1, 0}};
} // namespace shwm::ultimea
