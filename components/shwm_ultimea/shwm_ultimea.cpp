#include "shwm_ultimea.h"
#include "esphome/core/hal.h"

namespace esphome::shwm_ultimea {

using esp32_ble::ESPBTUUID;
using esp32_ble_tracker::ClientState;
using media_player::MediaPlayerEntityFeature;

static constexpr const char *service = "27758daa-bf3a-4ac6-bee5-6259ccb7c9b7";
static constexpr const char *write_uuid = "27758d11-bf3a-4ac6-bee5-6259ccb7c9b7";
static constexpr const char *notify_uuid = "27758d22-bf3a-4ac6-bee5-6259ccb7c9b7";

void Ultimea::setup() {
  for (unsigned i = 0; i < saved_.size(); ++i) {
    prefs_[i] = global_preferences->make_preference<Stored>(0x53485520U + i);
    prefs_[i].load(&saved_[i]);
  }
  next_poll_ = millis() + 3000U;
  if(!target_required_) {observe_only_=true;probe_pending_=engine_.probe();}
}
void Ultimea::connect() {
  negotiating_ = true;
  mtu_ = 23;
  // A30 V49: HCI LE Connection Complete identifies a random peer address.
  parent()->set_remote_addr_type(address_type_);
  parent()->set_enabled(true);
  parent()->connect();
}
bool Ultimea::select_target(uint64_t address,esp_ble_addr_type_t type,bool verify,bool observe) {
  if (!target_idle() || !address || maintenance_ || !engine_.invalidate_target()) return false;
  parent()->set_address(address);
  address_type_=type;
  target_confirmed_=!verify;
  observe_only_=observe;
  if (observe) { probe_pending_=engine_.probe(); return probe_pending_; }
  return !verify || engine_.poll();
}
void Ultimea::disconnect() {
  negotiating_ = notify_ready_ = writing_ = false;
  write_handle_ = notify_handle_ = cccd_ = 0;
  parent()->set_enabled(false);
}
void Ultimea::lost() {
  if (!negotiating_ && !notify_ready_) return;
  negotiating_ = notify_ready_ = writing_ = false;
  write_handle_ = notify_handle_ = cccd_ = 0;
  engine_.on_link_lost(millis());
}

bool Ultimea::send(const std::vector<uint8_t> &wire) {
  if (!can_send() || wire.size() > 47 || wire.size() > unsigned(mtu_ - 3)) {
    if (can_send() && wire.size() > unsigned(mtu_ - 3)) local_status_ = "ATT MTU too small for frame";
    return false;
  }
  // A30 exposes Write Without Response (ATT opcode 0x52). The Engine's
  // pending application response serializes commands and verifies readback.
  const auto status = esp_ble_gattc_write_char(
      parent()->get_gattc_if(), parent()->get_conn_id(), write_handle_, wire.size(),
      const_cast<uint8_t *>(wire.data()), ESP_GATT_WRITE_TYPE_NO_RSP, ESP_GATT_AUTH_REQ_NONE);
  return status == ESP_OK;
}

void Ultimea::gattc_event_handler(esp_gattc_cb_event_t event, esp_gatt_if_t, esp_ble_gattc_cb_param_t *p) {
  switch (event) {
    case ESP_GATTC_OPEN_EVT:
      open_status_ = p->open.status;
      if (p->open.status != ESP_GATT_OK) lost();
      break;
    case ESP_GATTC_DISCONNECT_EVT: disconnect_reason_ = p->disconnect.reason; lost(); break;
    case ESP_GATTC_CLOSE_EVT: lost(); break;
    case ESP_GATTC_CFG_MTU_EVT:
      if (negotiating_ && p->cfg_mtu.status == ESP_GATT_OK) mtu_ = p->cfg_mtu.mtu;
      break;
    case ESP_GATTC_SEARCH_CMPL_EVT: {
      if (!negotiating_) break;
      const auto service_id = ESPBTUUID::from_raw(service);
      auto *out = parent()->get_characteristic(service_id, ESPBTUUID::from_raw(write_uuid));
      auto *in = parent()->get_characteristic(service_id, ESPBTUUID::from_raw(notify_uuid));
      if (p->search_cmpl.status != ESP_GATT_OK || !out || !in ||
          !(out->properties & ESP_GATT_CHAR_PROP_BIT_WRITE_NR) || !(in->properties & ESP_GATT_CHAR_PROP_BIT_NOTIFY)) {
        lost();
        break;
      }
      auto *descriptor = in->get_descriptor(ESPBTUUID::from_uint16(0x2902));
      if (!descriptor) { lost(); break; }
      write_handle_ = out->handle;
      notify_handle_ = in->handle;
      cccd_ = descriptor->handle;
      if (parent()->register_for_notify(notify_handle_) != ESP_OK) lost();
      break;
    }
    case ESP_GATTC_REG_FOR_NOTIFY_EVT:
      if (negotiating_ && p->reg_for_notify.handle == notify_handle_) {
        if (p->reg_for_notify.status != ESP_GATT_OK) lost();
        else node_state = ClientState::ESTABLISHED;
      }
      break;
    case ESP_GATTC_WRITE_DESCR_EVT:
      if (negotiating_ && p->write.handle == cccd_) {
        if (p->write.status != ESP_GATT_OK) lost();
        else {
          negotiating_ = false;
          notify_ready_ = true;
          engine_.on_link_ready();
        }
      }
      break;
    case ESP_GATTC_NOTIFY_EVT:
      if (notify_ready_ && p->notify.handle == notify_handle_)
        engine_.receive(p->notify.value, p->notify.value_len);
      break;
    // A successful host-side Write Command is not a device ACK. A late
    // GATTC completion has no transaction ID; only matched protocol replies
    // and independent GETs are authoritative. Rejection at send() is handled
    // synchronously; otherwise a missing protocol reply times out safely.
    case ESP_GATTC_WRITE_CHAR_EVT: break;
    default: break;
  }
}

void Ultimea::calibrate() {
  const bool accepted=!maintenance_ && (!target_required_||target_confirmed_) && engine_.probe();
  if (accepted) probe_pending_=true;
  request(accepted);
}
static std::string probe_hex(const std::vector<uint8_t>& data) {
  constexpr char alphabet[]="0123456789abcdef";
  std::string result;
  for (auto v:data) { result+=alphabet[v>>4]; result+=alphabet[v&15]; }
  return result;
}
std::string Ultimea::calibration_part(unsigned part) const {
  const auto &r=engine_.probe_result();
  if (!r.valid) return "pending";
  const auto prefix=std::to_string(r.sequence)+":";
  if(part==0) {
    std::string model;
    for(char c:r.model) { if(c=='"'||c=='\\')model+='\\'; model+=c; }
    return prefix+"{\"model\":\""+model+"\",\"firmware\":"+std::to_string(r.firmware)+
       ",\"protocol\":"+std::to_string(r.protocol)+",\"qualified\":"+(r.qualified?"true":"false")+"}";
  }
  if(part==1)return prefix+probe_hex(r.capabilities);
  if(part==2)return prefix+"{\"power\":\""+probe_hex(r.values[0])+"\",\"volume\":\""+
     probe_hex(r.values[1])+"\",\"source\":\""+probe_hex(r.values[2])+"\",\"mode\":\""+probe_hex(r.values[3])+"\"}";
  if(part==3)return prefix+"{\"mute\":\""+probe_hex(r.values[4])+"\",\"prompt\":\""+probe_hex(r.values[5])+"\",\"brightness\":\""+probe_hex(r.values[6])+"\",\"screen\":\""+probe_hex(r.values[7])+"\",\"standby\":\""+probe_hex(r.values[8])+"\"}";
  return "pending";
}
float Ultimea::scalar(unsigned index) const {
  if(observe_only_ || !engine_.last_profile() || index>=9 || !engine_.last_profile()->reads(Setting(index))) return NAN;
  if (index >= 9 || !engine_.snapshot().has(Setting(index))) return NAN;
  return engine_.snapshot().get(Setting(index));
}
float Ultimea::level(unsigned mask) const {
  if(observe_only_) return NAN;
  if(!is_a30_profile()) {
    if(!has_extension(unsigned(::shwm::ultimea::Extension::custom_eq))||!mask||(mask&(mask-1)))return NAN;
    ::shwm::ultimea::A30EqCurve curve{};
    if(!::shwm::ultimea::decode_profile(engine_.addon_state(::shwm::ultimea::Extension::custom_eq),curve)||curve.profile!=7)return NAN;
    for(unsigned i=0;i<10;i++)if(mask==(1U<<i))return curve.gain[i]/10.0f;
    return NAN;
  }
  const auto &s = engine_.snapshot();
  if (!s.eq_known || !mask) return NAN;
  int result = 100;
  for (unsigned i = 0; i < 10; ++i) {
    if (!(mask & (1U << i))) continue;
    if (result != 100 && result != s.eq.gain[i]) return NAN;
    result = s.eq.gain[i];
  }
  return result == 100 ? NAN : result / 10.0f;
}
std::string Ultimea::mode_label() const {
  if(observe_only_) return "Calibration only";
  const auto &s = engine_.snapshot();
  if (s.eq_known) return s.eq.profile == 7 ? "Custom 07" : "Custom 08";
  if (!s.has(Setting::mode)) return "Unknown";
  static constexpr const char *names[]={"Unknown","Movie","Music","Voice","Sport","Night","Game"};
  const auto code=s.get(Setting::mode);
  const auto *profile=engine_.last_profile();
  if(profile && profile->model==::shwm::ultimea::ModelProfile::skywave_x40_v18 && code==4)return "Standard";
  if(profile&&!profile->a30_eq && code==7)return has_extension(unsigned(::shwm::ultimea::Extension::custom_eq))?"Custom EQ":"Custom";
  if(profile&&!profile->a30_eq && code==8)
    return profile->model==::shwm::ultimea::ModelProfile::poseidon_m60_v23?"Custom":"Style";
  return code<7?names[code]:"Mode code "+std::to_string(code);
}
std::string Ultimea::source_label() const {
  const float v=scalar(3);
  if(v==0)return "ARC";
  if(v==1)return "Optical";
  if(v==2)return "Bluetooth";
  if(v==3)return "AUX";
  if(v==4)return "USB";
  if(v==5)return "HDMI";
  if(v==16)return "eARC";
  return "Other or unknown";
}
void Ultimea::source_select(const std::string &name) {
  if(name=="ARC")set_scalar(3,0);
  else if(name=="Optical")set_scalar(3,1);
  else if(name=="Bluetooth")set_scalar(3,2);
  else if(name=="AUX")set_scalar(3,3);
  else if(name=="USB")set_scalar(3,4);
  else if(name=="HDMI")set_scalar(3,5);
  else if(name=="eARC")set_scalar(3,16);
}
void Ultimea::mode_select(const std::string &name) {
  const auto *profile=engine_.last_profile();
  if(!profile)return;
  const bool x40=profile->model==::shwm::ultimea::ModelProfile::skywave_x40_v18;
  if(name=="Movie")set_scalar(4,1);
  else if(name=="Music")set_scalar(4,2);
  else if(name=="Voice")set_scalar(4,3);
  else if(name=="Sport"&&!x40)set_scalar(4,4);
  else if(name=="Standard"&&x40)set_scalar(4,4);
  else if(name=="Night")set_scalar(4,5);
  else if(name=="Game")set_scalar(4,6);
  else if(name=="Custom EQ"&&profile->a30_eq)custom();
  else if(name=="Custom EQ"&&has_extension(unsigned(::shwm::ultimea::Extension::custom_eq)))set_scalar(4,7);
  else if(name=="Custom"&&profile->model==::shwm::ultimea::ModelProfile::poseidon_m60_v23)set_scalar(4,8);
  else if(name=="Custom"&&!profile->a30_eq)set_scalar(4,7);
  else if(name=="Style"&&!profile->a30_eq&&profile->model!=::shwm::ultimea::ModelProfile::poseidon_m60_v23)set_scalar(4,8);
}
const char *Ultimea::snapshot_status() const {
  const auto &s=engine_.snapshot();
  if (!s.known) return "Unconfirmed";
  return engine_.snapshot_current() ? "Current readback" : "Last observed; refresh to verify";
}
std::string Ultimea::diagnostic() const {
  std::string message = engine_.status();
  if (local_status_) message += std::string(" [") + local_status_ + "]";
  if (engine_.power_ack_only()) message += " [power ACK only]";
  if (engine_.power_observed()) {
    message += " [power age " + std::to_string((millis() - engine_.power_observed_at()) / 1000U) + "s]";
  }
  if (open_status_ || disconnect_reason_)
    message += " [GATT " + std::to_string(open_status_) + ", disconnect " + std::to_string(disconnect_reason_) + "]";
  return message;
}
std::string Ultimea::verified_label() const {
  static constexpr const char *names[] = {"power","volume","mute","source","mode","prompt","brightness","screen","wait"};
  const auto &s = engine_.verified_writes();
  std::string result;
  for (unsigned i = 0; i < 9; ++i) {
    if (!s.has(Setting(i))) continue;
    if (!result.empty()) result += ", ";
    result += std::string(names[i]) + "=" + std::to_string(s.get(Setting(i)));
  }
  if (s.eq_known) result += " (all EQ bands read back)";
  return result.empty() ? "None" : result;
}
void Ultimea::request(bool accepted) { local_status_ = accepted ? nullptr : "Request not queued"; }
void Ultimea::set_scalar(unsigned index, unsigned value) {
  const bool accepted=usable() && index < 9 && engine_.set_scalar(Setting(index), value);
  request(accepted);
  // A factory mode may change additional controls. Read them after the action.
  if (accepted && index==unsigned(Setting::mode)) recall_refresh_=true;
}
void Ultimea::set_eq(unsigned mask, float value) {
  if(!is_a30_profile()){
    if(!mask||(mask&(mask-1))||!std::isfinite(value)){request(false);return;}
    for(unsigned i=0;i<10;i++)if(mask==(1U<<i)){audio_set(unsigned(::shwm::ultimea::Extension::custom_eq),i,value);return;}
    request(false);return;
  }
  request(usable() && std::isfinite(value) && value >= -6 && value <= 6 &&
          engine_.edit_eq(mask, std::lround(value * 10)));
}
bool Ultimea::has_extension(unsigned kind) const {
  return kind<unsigned(::shwm::ultimea::Extension::count)&&::shwm::ultimea::supports_extension(engine_.last_profile(),::shwm::ultimea::Extension(kind));
}
float Ultimea::audio_level(unsigned kind,unsigned index) const {
  using namespace ::shwm::ultimea;
  if(observe_only_||!has_extension(kind))return NAN;
  auto type=Extension(kind);
  const auto& raw=engine_.addon_state(type);
  if(type==Extension::xupmix)return raw.size()==1?raw[0]:NAN;
  Bytes current;
  if(!level_data(type,raw,current)||index>=current.size())return NAN;
  return signed_level(current[index])/10.0f;
}
void Ultimea::audio_set(unsigned kind,unsigned index,float value) {
  using namespace ::shwm::ultimea;
  if(!usable()||!has_extension(kind)||!std::isfinite(value)||std::abs(value)>60){request(false);return;}
  request(engine_.set_addon(Extension(kind),index,kind==unsigned(Extension::xupmix)?int(value):std::lround(value*10)));
}
std::string Ultimea::style_label() const {
  using namespace ::shwm::ultimea;
  if(!has_extension(unsigned(Extension::style)))return "Unavailable";
  A30EqCurve curve{};
  if(!decode_profile(engine_.addon_state(Extension::style),curve)||curve.profile!=8)return "Unavailable";
  for(const auto &preset:style_presets)if(curve.gain==preset.gains)return preset.name;
  return "Other or unknown";
}
void Ultimea::style_select(const std::string &name) {
  using namespace ::shwm::ultimea;
  if(!usable()||!has_extension(unsigned(Extension::style))){request(false);return;}
  for(unsigned i=0;i<style_presets.size();i++)if(name==style_presets[i].name){request(engine_.set_addon(Extension::style,0,i));return;}
  request(false);
}
float Ultimea::standby_minutes() const {
  using namespace ::shwm::ultimea;
  if(!has_extension(unsigned(Extension::standby)))return NAN;
  unsigned current;std::vector<unsigned> options;
  return standby_data(engine_.addon_state(Extension::standby),current,options)?float(current):NAN;
}
void Ultimea::standby_select(unsigned value) {
  using namespace ::shwm::ultimea;
  request(usable()&&has_extension(unsigned(Extension::standby))&&engine_.set_addon(Extension::standby,0,value));
}
void Ultimea::loop() {
  const auto now = millis();
  engine_.tick(now);
  if(probe_pending_ && engine_.idle()) {
    probe_pending_=false;
    if(engine_.probe_result().valid) observe_only_=!engine_.probe_result().qualified;
  }
  if (save_pending_>=0 && !engine_.capture_running()) finish_save();
  // Read only: startup and periodic sync; never compete with a queued user action.
  const bool idle = engine_.idle();
  if (idle && !was_idle_) idle_since_ = now;
  was_idle_ = idle;
  if (usable() && idle && now - idle_since_ >= 750U &&
      (recall_refresh_ || static_cast<int32_t>(now - next_poll_) >= 0)) {
    if (engine_.poll()) {
      recall_refresh_ = false;
      was_idle_ = false;
      next_poll_ = now + poll_interval_;
    }
  }
  const auto &s = engine_.snapshot();
  const int power = !observe_only_ && s.has(Setting::power) ? int(s.get(Setting::power)) : -1;
  const int mute = !observe_only_ && s.has(Setting::mute) ? int(s.get(Setting::mute)) : -1;
  const int volume_raw = !observe_only_ && s.has(Setting::volume) ? int(s.get(Setting::volume)) : -1;
  if (power == last_power_ && mute == last_mute_ && volume_raw == last_volume_) return;
  last_power_ = power;
  last_mute_ = mute;
  last_volume_ = volume_raw;
  state = power == 1 ? media_player::MEDIA_PLAYER_STATE_ON :
          power == 0 ? media_player::MEDIA_PLAYER_STATE_OFF : media_player::MEDIA_PLAYER_STATE_NONE;
  const auto *profile=engine_.last_profile();
  const unsigned maximum=profile?profile->ranges[unsigned(Setting::volume)].max:0;
  volume = volume_raw<0||!profile||profile->unknown_volume_max||!maximum||unsigned(volume_raw)>maximum
    ? NAN:volume_raw/static_cast<float>(maximum);
  publish_state();
}
bool Ultimea::is_muted() const { return last_mute_ == 0; }
media_player::MediaPlayerTraits Ultimea::get_traits() {
  media_player::MediaPlayerTraits traits;
  traits.clear_feature_flags(media_player::BASE_MEDIA_PLAYER_FEATURES);
  const auto *profile=engine_.last_profile();
  if(!profile&&!target_required_)profile=&::shwm::ultimea::a30_control;
  if(profile) {
    if(profile->wire[unsigned(Setting::volume)].set) {
      traits.add_feature_flags(MediaPlayerEntityFeature::VOLUME_STEP);
      if(!profile->relative_volume&&!profile->unknown_volume_max)traits.add_feature_flags(MediaPlayerEntityFeature::VOLUME_SET);
    }
    if(profile->wire[unsigned(Setting::mute)].set)traits.add_feature_flags(MediaPlayerEntityFeature::VOLUME_MUTE);
    if(profile->allows(Setting::power,1))traits.add_feature_flags(MediaPlayerEntityFeature::TURN_ON);
    if(profile->allows(Setting::power,0))traits.add_feature_flags(MediaPlayerEntityFeature::TURN_OFF);
    if(has_extension(unsigned(::shwm::ultimea::Extension::playback)))traits.add_feature_flags(MediaPlayerEntityFeature::PLAY|MediaPlayerEntityFeature::PAUSE|MediaPlayerEntityFeature::NEXT_TRACK|MediaPlayerEntityFeature::PREVIOUS_TRACK);
  }
  return traits;
}
void Ultimea::control(const media_player::MediaPlayerCall &call) {
  if (call.get_command().has_value()) {
    switch (*call.get_command()) {
      case media_player::MEDIA_PLAYER_COMMAND_PLAY: request(usable()&&engine_.set_addon(::shwm::ultimea::Extension::playback,0,1));return;
      case media_player::MEDIA_PLAYER_COMMAND_PAUSE: request(usable()&&engine_.set_addon(::shwm::ultimea::Extension::playback,0,2));return;
      case media_player::MEDIA_PLAYER_COMMAND_NEXT: request(usable()&&engine_.set_addon(::shwm::ultimea::Extension::playback,0,3));return;
      case media_player::MEDIA_PLAYER_COMMAND_PREVIOUS: request(usable()&&engine_.set_addon(::shwm::ultimea::Extension::playback,0,4));return;
      case media_player::MEDIA_PLAYER_COMMAND_VOLUME_UP: request(usable()&&engine_.step_volume(1));return;
      case media_player::MEDIA_PLAYER_COMMAND_VOLUME_DOWN: request(usable()&&engine_.step_volume(-1));return;
      case media_player::MEDIA_PLAYER_COMMAND_TURN_ON: set_scalar(0, 1); return;
      case media_player::MEDIA_PLAYER_COMMAND_TURN_OFF: set_scalar(0, 0); return;
      case media_player::MEDIA_PLAYER_COMMAND_MUTE: set_scalar(2, 0); return;
      case media_player::MEDIA_PLAYER_COMMAND_UNMUTE: set_scalar(2, 1); return;
      default: return;
    }
  }
  const auto *profile=engine_.last_profile();
  if (profile&&!profile->relative_volume&&!profile->unknown_volume_max&&call.get_volume().has_value()&&std::isfinite(*call.get_volume()))
    set_scalar(1,std::lround(std::clamp(*call.get_volume(),0.0f,1.0f)*profile->ranges[unsigned(Setting::volume)].max));
}

void Ultimea::save_slot(unsigned index) {
  if (!usable() || index >= saved_.size() || save_pending_>=0 || !engine_.capture_fresh()) {
    local_status_="Preset save busy; try when soundbar is idle";
    return;
  }
  save_pending_=static_cast<int>(index);
  local_status_=nullptr;
}
void Ultimea::finish_save() {
  const auto index=static_cast<unsigned>(save_pending_);
  save_pending_=-1;
  Preset current;
  if (!engine_.take_capture(current)) return;
  const auto bytes = ::shwm::ultimea::pack_preset(current);
  if (saved_[index] == bytes) { local_status_ = "Preset already saved"; return; }
  if (!prefs_[index].save(&bytes) || !global_preferences->sync()) { local_status_ = "Preset flash save failed"; return; }
  saved_[index] = bytes;
  local_status_ = current.profile ? "EQ preset saved from fresh readback" : "Sound mode preset saved from fresh readback";
}
void Ultimea::recall_slot(unsigned index) {
  if (index>=saved_.size() || !stored(index)) { local_status_="No valid preset in slot"; return; }
  const auto preset=::shwm::ultimea::unpack_preset(saved_[index]);
  if (!usable() || save_pending_>=0) { local_status_="Preset restore unavailable"; return; }
  local_status_=nullptr;
  if (engine_.recall(preset)) recall_refresh_ = true;
}
bool Ultimea::stored(unsigned index) const { return index < saved_.size() && saved_[index][0] == 1; }

}  // namespace esphome::shwm_ultimea
