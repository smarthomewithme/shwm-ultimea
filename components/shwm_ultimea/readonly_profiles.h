#pragma once
#include "model_profile.h"
#include <array>
#include <algorithm>
namespace shwm::ultimea {
struct ReadOnlyProfile {ModelProfile model;std::array<uint8_t,64> signature;unsigned length,mask,standby_get;};
inline constexpr std::array<ReadOnlyProfile,2> readonly_profiles{{{ModelProfile::aura_a60_pro_v57,{{0, 1, 0, 1, 1, 0, 1, 1, 1, 1, 0, 0, 1, 0, 0, 1, 1, 1, 1, 1, 1, 0, 0, 1, 1}},25,484,23}, {ModelProfile::aura_a40_v56,{{0, 1, 1, 0, 0, 0, 1, 1, 1, 0, 0, 0, 1, 0, 0, 1, 1, 0}},18,228,0}}};
inline const ReadOnlyProfile* readonly_for(const ModelRecord* r,const std::vector<uint8_t>& p){if(!r)return nullptr;for(const auto &profile:readonly_profiles)if(profile.model==r->id&&p.size()==profile.length&&std::equal(p.begin(),p.end(),profile.signature.begin()))return &profile;return nullptr;}
}
