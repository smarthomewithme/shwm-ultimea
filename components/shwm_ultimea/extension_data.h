#pragma once
#include <array>
#include <cstdint>
namespace shwm::ultimea {
enum class Extension:uint8_t {tone, surround, height, xupmix, standby, custom_eq, style, playback, count};
struct ExtensionWire {uint8_t get,set,channels,limit;};
inline constexpr std::array<ExtensionWire,8> extension_wire{{{27,24,3,60}, {28,25,1,60}, {29,26,1,30}, {24,22,0,0}, {23,21,0,0}, {8,4,0,0}, {8,4,0,0}, {0,23,0,0}}};
struct StylePreset {const char* name; std::array<int16_t,10> gains; bool apollo_only;};
inline constexpr std::array<StylePreset,9> style_presets{{{"bass",{{55, 50, 25, 0, 0, -35, -50, -50, 0, 0}},false}, {"rock",{{50, 35, -30, 50, -20, 15, 35, 40, 45, 45}},false}, {"pop",{{40, 35, 20, 0, -20, 0, 25, 35, 35, 40}},false}, {"classical",{{0, 0, 0, 35, 35, 35, 0, -20, -25, -25}},false}, {"flat",{{0, 0, 0, 0, 0, 0, 0, 0, 0, 0}},false}, {"right",{{30, 20, -15, 45, 10, 25, 15, 15, 15, 15}},true}, {"top",{{50, 40, 0, 25, -10, -10, -5, 0, 25, 25}},true}, {"left",{{50, 45, 25, 0, -10, -20, -20, 0, 20, 25}},true}, {"bottom",{{20, 20, 10, 20, 10, 20, 10, 15, 10, 10}},true}}};
}
