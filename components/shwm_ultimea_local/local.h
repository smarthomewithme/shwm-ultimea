#pragma once
#include "esphome/components/api/api_server.h"
#include "esphome/components/shwm_ultimea/shwm_ultimea.h"
#include "esphome/components/uart/uart.h"
#include "esphome/components/wifi/wifi_component.h"
#include "esphome/core/preferences.h"
#include <array>
namespace esphome::shwm_ultimea_local {
class Provisioner final : public Component, public uart::UARTDevice {
 public:
  void set_control(shwm_ultimea::Ultimea *control){control_=control;control_->require_target();}
  void set_tracker(esp32_ble_tracker::ESP32BLETracker *tracker){tracker_=tracker;}
  void set_version(const std::string& version){version_=version;}
  float get_setup_priority() const override{return setup_priority::AFTER_WIFI;}
  void setup() override;
  void loop() override;
  void advertise(const esp32_ble_tracker::ESPBTDevice &device);
  bool configured()const{return configured_;}
  bool selected()const{return config_.address!=0;}
 private:
  struct Config {
    uint32_t schema;
    std::array<uint8_t,32> noise;
    char ssid[33], password[65];
    uint64_t address;
    uint8_t address_type;
  };
  struct Peer{uint64_t address;esp_ble_addr_type_t type;std::string label;};
  void command(const std::string&);
  void reply(const std::string&,const std::string&);
  void apply_network();
  bool save(const Config&);
  Config config_{};
  ESPPreferenceObject prefs_;
  shwm_ultimea::Ultimea *control_{};
  esp32_ble_tracker::ESP32BLETracker *tracker_{};
  std::vector<Peer> peers_;
  std::string version_,input_,scan_,verify_;
  uint32_t opened_=0,scan_at_=0,verify_at_=0,verify_check_=0;
  unsigned index_=0;
  bool configured_=false,unlocked_=false,overflow_=false,restore_=false;
};
}
