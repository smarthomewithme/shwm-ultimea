#pragma once
#include "model_profile.h"
#include "codec.h"
#include <array>
#include <algorithm>
#include <cstddef>
#include <vector>
#include <cstdint>

#include "profile_types.h"
#include "external_profiles.h"
namespace shwm::ultimea {
// Keep A30 as the owner-verified baseline. Keep
// pre-identity queue validation compatible; the session gate rechecks it.
inline constexpr ControlProfile a30_control{ModelProfile::aura_a30_v49,commands,
    a30_ranges,true};
inline const ControlProfile *control_profile_for(const ModelRecord *record) {
  if(!permits_control(record))return nullptr;
  if(record->id==a30_control.model)return &a30_control;
  for(const auto &profile:external_profiles)if(profile.model==record->id)return &profile;
  return nullptr;
}
inline bool allowed(Setting field,unsigned value) { return a30_control.allows(field,value); }

struct Capabilities {
  std::array<uint8_t, 64> bytes{};
  std::size_t length{0};
  int value(std::size_t index) const { return index < length ? bytes[index] : -1; }
};

inline bool identifies_a30(const std::vector<uint8_t> &payload) {
  constexpr char model[] = "Aura A30";
  if (payload.size() < sizeof(model) - 1) return false;
  for (std::size_t i = 0; i < sizeof(model) - 1; ++i) if (payload[i] != model[i]) return false;
  for (std::size_t i = sizeof(model) - 1; i < payload.size(); ++i) if (payload[i] != 0) return false;
  return true;
}

}  // namespace shwm::ultimea
