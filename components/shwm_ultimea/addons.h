#pragma once
#include "profile_types.h"
#include "extension_data.h"
#include <string>
namespace shwm::ultimea {
using Bytes=std::vector<uint8_t>;
inline bool supports_extension(const ControlProfile* p,Extension kind) {
  return p && unsigned(kind)<extension_wire.size() && (p->extensions&(1U<<unsigned(kind)));
}
inline int signed_level(uint8_t v){return v<128?int(v):int(v)-256;}
inline unsigned u16(const Bytes& data,unsigned offset){return unsigned(data[offset])|(unsigned(data[offset+1])<<8);}
inline bool level_data(Extension kind,const Bytes& data,Bytes& current){
  const auto w=extension_wire[unsigned(kind)];
  if(!w.channels||data.size()!=4U*w.channels)return false;
  current.clear();
  for(unsigned i=0;i<w.channels;i++){
    const int value=signed_level(data[3*w.channels+i]);
    if(signed_level(data[3*i])*10!=-int(w.limit)||data[3*i+1]!=10||
       int(data[3*i+2])*10!=w.limit||value< -int(w.limit)||value>int(w.limit))return false;
    current.push_back(data[3*w.channels+i]);
  }
  return true;
}
inline bool standby_data(const Bytes& data,unsigned &current,std::vector<unsigned>& options){
  if(data.size()<5||data[2]>24||data.size()!=3U+2U*data[2])return false;
  current=u16(data,0);options.clear();
  for(unsigned i=3;i<data.size();i+=2)options.push_back(u16(data,i));
  return std::find(options.begin(),options.end(),current)!=options.end();
}
inline bool decode_profile(const Bytes& data,A30EqCurve& curve){
  return decode_a30_eq({Direction::response,1,8,data},curve);
}
inline bool addon_valid(Extension kind,const Bytes& raw){
  if(unsigned(kind)>=extension_wire.size())return false;
  if(extension_wire[unsigned(kind)].channels){Bytes current;return level_data(kind,raw,current);}
  if(kind==Extension::xupmix)return raw==Bytes{0}||raw==Bytes{1};
  if(kind==Extension::standby){unsigned value;std::vector<unsigned> options;return standby_data(raw,value,options);}
  if(kind==Extension::custom_eq||kind==Extension::style){A30EqCurve curve{};return decode_profile(raw,curve);}
  return false;
}
inline bool prepare_addon(const ControlProfile* profile,Extension kind,const Bytes& baseline,
                          unsigned index,int value,Bytes& target) {
  if(!supports_extension(profile,kind)||!addon_valid(kind,baseline))return false;
  const auto w=extension_wire[unsigned(kind)];
  if(w.channels) {
    if(index>=w.channels||value< -int(w.limit)||value>int(w.limit)||value%10||!level_data(kind,baseline,target))return false;
    target[index]=uint8_t(value);return true;
  }
  if(kind==Extension::xupmix){if(value<0||value>1)return false;target={uint8_t(value)};return true;}
  if(kind==Extension::standby){
    unsigned current;std::vector<unsigned> options;
    if(value<0||!standby_data(baseline,current,options)||std::find(options.begin(),options.end(),unsigned(value))==options.end())return false;
    target={uint8_t(value),uint8_t(unsigned(value)>>8)};return true;
  }
  A30EqCurve curve{};
  if(!decode_profile(baseline,curve))return false;
  if(kind==Extension::custom_eq){
    if(curve.profile!=7||index>=10||value< -60||value>60||value%5)return false;
    curve.gain[index]=int16_t(value);
  } else if(kind==Extension::style){
    if(curve.profile!=8||value<0||unsigned(value)>=style_presets.size())return false;
    const auto &preset=style_presets[unsigned(value)];
    if(preset.apollo_only&&!profile->apollo_style)return false;
    curve.gain=preset.gains;
  } else return false;
  return encode_a30_eq(curve,target);
}
inline bool addon_matches(Extension kind,const Bytes& target,const Bytes& raw){
  if(!addon_valid(kind,raw))return false;
  if(extension_wire[unsigned(kind)].channels){Bytes current;return level_data(kind,raw,current)&&target==current;}
  if(kind==Extension::standby){
    unsigned current;std::vector<unsigned> options;
    return target.size()==2&&standby_data(raw,current,options)&&u16(target,0)==current;
  }
  return target==raw;
}
inline bool permits_addon_wire(const ControlProfile* profile,Extension kind,uint8_t command,const Bytes& data){
  if(!supports_extension(profile,kind)||command!=extension_wire[unsigned(kind)].set)return false;
  const auto w=extension_wire[unsigned(kind)];
  if(w.channels) {
    if(data.size()!=w.channels)return false;
    return std::all_of(data.begin(),data.end(),[&](uint8_t b){const int v=signed_level(b);return v>=-int(w.limit)&&v<=int(w.limit)&&v%10==0;});
  }
  if(kind==Extension::xupmix)return data==Bytes{0}||data==Bytes{1};
  if(kind==Extension::standby)return data.size()==2;
  if(kind==Extension::playback)return data.size()==1&&data[0]>=1&&data[0]<=4;
  A30EqCurve curve{};
  if(!decode_a30_eq({Direction::request,2,4,data},curve))return false;
  if(kind==Extension::custom_eq)return curve.profile==7;
  if(kind==Extension::style){
    if(curve.profile!=8)return false;
    for(const auto &preset:style_presets)if((!preset.apollo_only||profile->apollo_style)&&curve.gain==preset.gains)return true;
  }
  return false;
}
}
