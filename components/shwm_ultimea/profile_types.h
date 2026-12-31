#pragma once
#include "model_profile.h"
#include "codec.h"
#include "profile_data.h"
#include <algorithm>
namespace shwm::ultimea {
enum class Setting : uint8_t { power, volume, mute, source, mode, prompt, brightness, screen, wait, count };
struct ControlProfile {
  ModelProfile model;
  std::array<Command,9> wire;
  std::array<ScalarRange,9> ranges;
  bool a30_eq;
  std::array<uint32_t,9> masks{};
  std::array<uint8_t,64> signature{};
  unsigned signature_length{0};
  bool relative_volume{false};
  bool unknown_volume_max{false};
  unsigned increase_ceiling{40};
  bool zero_source_is_earc{false};
  unsigned curve_modes{0};
  unsigned extensions{0};
  bool apollo_style{false};
  bool reads(Setting field) const { return unsigned(field)<wire.size() && wire[unsigned(field)].get!=0; }
  bool allows(Setting field,unsigned value) const {
    const auto i=unsigned(field);
    return i<ranges.size() && wire[i].set!=0 && value>=ranges[i].min && value<=ranges[i].max &&
      (!masks[i] || (value<32 && (masks[i]&(1U<<value))));
  }
  // Final wire gate, independent of the queue and HA UI. Unknown opcodes or
  // payloads cannot acquire permission from a capability flag or the catalog.
  bool permits_write(Setting field,uint8_t command,const std::vector<uint8_t>& payload) const {
    const auto i=unsigned(field);
    if(i>=wire.size() || !wire[i].set || command!=wire[i].set) return false;
    if(payload.size()==1)
      return allows(field,payload[0]) || (a30_eq && field==Setting::mode && payload[0]==8);
    A30EqCurve curve{};
    return a30_eq && field==Setting::mode &&
        decode_a30_eq({Direction::request,2,command,payload},curve);
  }
  bool matches_caps(const std::vector<uint8_t>& p) const {
    if(a30_eq)return p.size()==a30_caps.size()&&std::equal(p.begin(),p.end(),a30_caps.begin());
    if(signature_length)return p.size()==signature_length&&std::equal(p.begin(),p.end(),signature.begin());
    if(p.size()<17||p.size()>64)return false;
    for(unsigned i=0;i<17;i++)if(i!=13&&p[i]>1)return false;
    return true;
  }
  uint8_t normalize(Setting field,uint8_t v) const {
    return field==Setting::source&&zero_source_is_earc&&v==0?16:v;
  }
};
} // namespace shwm::ultimea
