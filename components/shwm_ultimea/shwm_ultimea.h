#pragma once
#include "engine.h"
#include "esphome/components/ble_client/ble_client.h"
#include "esphome/components/media_player/media_player.h"
#include "esphome/core/preferences.h"

namespace esphome::shwm_ultimea {

using ::shwm::ultimea::Setting;
using ::shwm::ultimea::Preset;

class Ultimea final : public Component, public ble_client::BLEClientNode,
                      public media_player::MediaPlayer, private ::shwm::ultimea::Link {
 public:
  Ultimea() : engine_(*this) {}
  void setup() override;
  void loop() override;
  void gattc_event_handler(esp_gattc_cb_event_t event, esp_gatt_if_t, esp_ble_gattc_cb_param_t *param) override;
  media_player::MediaPlayerTraits get_traits() override;
  bool is_muted() const override;
  void set_idle(uint32_t ms) { engine_.set_idle(ms); }
  void set_poll_interval(uint32_t ms) { poll_interval_ = ms; engine_.set_observation_max_age(ms + 15000U); }
  void refresh() { if (observe_only_) calibrate(); else request(usable() && engine_.refresh()); }
  void calibrate();
  std::string calibration_part(unsigned part) const;
  unsigned calibration_sequence() const { return engine_.probe_result().sequence; }
  bool calibration_valid() const { return engine_.probe_result().valid; }
  void custom() {
    const bool accepted=usable() && engine_.enter_custom();
    request(accepted);
    if (accepted) recall_refresh_=true;
  }
  void flat() { request(usable() && engine_.edit_eq(0x3ff, 0)); }
  void require_target() { target_required_=true; }
  bool select_target(uint64_t address, esp_ble_addr_type_t type, bool verify, bool observe=false);
  void confirm_target() { target_confirmed_=true; }
  bool target_idle() { return engine_.idle() && parent()->state()==esp32_ble_tracker::ClientState::IDLE; }
  unsigned identity_checks() const { return engine_.identity_checks(); }
  bool set_maintenance(bool value) {
    if (value && !target_idle()) return false;
    maintenance_=value;
    return true;
  }
  void set_scalar(unsigned index, unsigned value);
  void set_eq(unsigned mask, float value);
  float audio_level(unsigned kind,unsigned index) const;
  void audio_set(unsigned kind,unsigned index,float value);
  std::string style_label() const;
  void style_select(const std::string &name);
  float standby_minutes() const;
  void standby_select(unsigned value);
  bool has_extension(unsigned kind) const;
  void set_address_type(bool random) { address_type_=random?BLE_ADDR_TYPE_RANDOM:BLE_ADDR_TYPE_PUBLIC; }
  float level(unsigned mask) const;
  float scalar(unsigned index) const;
  std::string mode_label() const;
  std::string source_label() const;
  void source_select(const std::string &name);
  void mode_select(const std::string &name);
  bool is_a30_profile() const { return engine_.last_profile() && engine_.last_profile()->a30_eq; }
  bool qualified_profile() const { return engine_.last_profile()!=nullptr; }
  std::string diagnostic() const;
  std::string verified_label() const;
  const char *preset_status() const { return local_status_ ? local_status_ : engine_.preset_status(); }
  const char *snapshot_status() const;
  bool connected() const { return engine_.ready(); }
  void save_slot(unsigned index);
  void recall_slot(unsigned index);
  bool stored(unsigned index) const;
  unsigned applied() const { return engine_.applied(); }
  int mtu() const { return negotiating_ || notify_ready_ ? mtu_ : 0; }

 protected:
  void control(const media_player::MediaPlayerCall &call) override;

 private:
  using Stored = ::shwm::ultimea::StoredPreset;
  void finish_save();
  bool usable() const { return !observe_only_ && !maintenance_ && (!target_required_||target_confirmed_); }
  void request(bool accepted);
  void connect() override;
  void disconnect() override;
  bool can_send() const override { return notify_ready_ && !writing_; }
  bool send(const std::vector<uint8_t> &wire) override;
  void lost();
  ::shwm::ultimea::Engine engine_;
  std::array<Stored, 3> saved_{};
  std::array<ESPPreferenceObject, 3> prefs_{};
  const char *local_status_{nullptr};
  uint16_t write_handle_{0}, notify_handle_{0}, cccd_{0}, mtu_{23};
  unsigned open_status_{0}, disconnect_reason_{0};
  bool negotiating_{false}, notify_ready_{false}, writing_{false};
  bool target_required_{false},target_confirmed_{false},maintenance_{false};
  bool observe_only_{false}, probe_pending_{false};
  esp_ble_addr_type_t address_type_{BLE_ADDR_TYPE_RANDOM};
  int last_power_{-2}, last_mute_{-2}, last_volume_{-2};
  uint32_t next_poll_{0}, poll_interval_{60000};
  bool recall_refresh_{false}, was_idle_{true};
  int save_pending_{-1};
  uint32_t idle_since_{0};
};

}  // namespace esphome::shwm_ultimea
