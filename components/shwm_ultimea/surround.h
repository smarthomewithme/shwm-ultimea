#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace shwm::ultimea::surround {
// APK 1.4.5/520 evidence: wire units, not a physical dB calibration.
inline constexpr uint8_t single_get=0x1c, single_set=0x19;
inline constexpr uint8_t multiple_get=0x36, multiple_set=0x31;
inline constexpr std::size_t single_flag=20, multiple_flag=27;
using Bytes=std::vector<uint8_t>;
struct Range { int min_tenths, step_tenths, max_tenths; };
struct Single { Range range; int current_tenths; };
// Slot order: front L/R, mid L/R, rear L/R. Physical presence and mode values
// are profile-specific; preserve the raw mode instead of guessing its meaning.
struct Multiple { uint8_t mode; Range range; std::array<int,6> levels_tenths; };
struct MultipleAck { uint8_t mode; std::array<int,6> levels_tenths; };
inline constexpr int signed_byte(uint8_t b) { return b<128 ? int(b) : int(b)-256; }
inline bool decode_single(const Bytes &p,Single &out) {
  if(p.size()!=4) return false;
  out={{signed_byte(p[0])*10,signed_byte(p[1]),signed_byte(p[2])*10},signed_byte(p[3])};
  return true;
}
inline bool decode_multiple(const Bytes &p,Multiple &out) {
  if(p.size()!=10) return false;
  Multiple value{p[0],{signed_byte(p[1])*10,int(p[2]),signed_byte(p[3])*10},{}};
  for(std::size_t i=0;i<6;++i) value.levels_tenths[i]=signed_byte(p[4+i]);
  out=value;
  return true;
}
inline bool decode_single_ack(const Bytes &p,int &out) {
  if(p.size()!=1) return false;
  out=signed_byte(p[0]);
  return true;
}
inline bool decode_multiple_ack(const Bytes &p,MultipleAck &out) {
  if(p.size()!=7) return false;
  MultipleAck value{p[0],{}};
  for(std::size_t i=0;i<6;++i) value.levels_tenths[i]=signed_byte(p[1+i]);
  out=value;
  return true;
}
// Deliberately offline serializer: not a BLE operation or a write permission.
// A complete SET must be authorized separately against exact device evidence.
inline bool encode_single_payload(int tenths,Bytes &out) {
  if(tenths < -128 || tenths > 127) return false;
  out={static_cast<uint8_t>(tenths)};
  return true;
}
inline bool encode_multiple_prefix(uint8_t mode,const std::vector<int> &levels,Bytes &out) {
  if(levels.size()>6) return false;
  Bytes value{mode};
  for(int level:levels) {
    if(level < -128 || level > 127) return false;
    value.push_back(static_cast<uint8_t>(level));
  }
  out=value;
  return true;
}
inline bool valid_range(const Range &r) {
  return r.min_tenths<=r.max_tenths && r.step_tenths>0 &&
      r.min_tenths>=-1280 && r.max_tenths<=1270;
}
inline bool within_range(const Range &r,int tenths) {
  return valid_range(r) && tenths>=-128 && tenths<=127 &&
      tenths>=r.min_tenths && tenths<=r.max_tenths &&
      (tenths-r.min_tenths)%r.step_tenths==0;
}
enum class Flag { absent, disabled, enabled, unknown };
inline Flag capability(const Bytes &p,std::size_t index) {
  if(index>=p.size()) return Flag::absent;
  if(p[index]==0) return Flag::disabled;
  if(p[index]==1) return Flag::enabled;
  return Flag::unknown;
}
enum class Availability { unavailable, read_candidate };
// No model has qualified for live SHWM Surround control yet. Flags are useful
// for research selection, never an authorization. Transport and protocol
// matching plus physical GET/SET/GET/restore must be implemented in the engine
// before any runtime route is connected to these serializers.
inline Availability candidate(const Bytes &caps,bool multiple) {
  return capability(caps,multiple?multiple_flag:single_flag)==Flag::enabled
      ? Availability::read_candidate : Availability::unavailable;
}
} // namespace shwm::ultimea::surround
