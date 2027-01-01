#pragma once
#include <atomic>
#include <cstdint>
namespace esphome::shwm_ultimea_local {
/** Only reports ESP-IDF event metadata cross-task; ESPHome still owns every scan record. */
class WiFiScanStatus {
 public:
  enum class Result : uint8_t { WAIT, READY, EMPTY, DRIVER_ERROR, RESULTS_ERROR, TIMEOUT };
  static constexpr uint32_t TIMEOUT_MS=14000, RESULT_GRACE_MS=750;
  void arm(uint32_t now){start_=now;seen_=false;event_.store(ARMED,std::memory_order_release);}
  void disarm(){event_.store(0,std::memory_order_release);}
  // Called on the IDF event task. First event wins; do not retain SSID/BSSID/credentials.
  void complete(uint32_t status,uint16_t count){
    uint32_t expected=ARMED;
    event_.compare_exchange_strong(expected,status?ERROR:(count?NONEMPTY:EMPTY),std::memory_order_release,std::memory_order_relaxed);
  }
  Result poll(uint32_t now,bool results_ready){
    const uint32_t event=event_.load(std::memory_order_acquire);
    if(event==ERROR)return Result::DRIVER_ERROR;
    if(event==EMPTY)return Result::EMPTY;
    if(results_ready)return Result::READY;
    if(event==NONEMPTY){
      if(!seen_){seen_=true;seen_at_=now;}
      if(now-seen_at_>=RESULT_GRACE_MS)return Result::RESULTS_ERROR;
    }
    return now-start_>=TIMEOUT_MS?Result::TIMEOUT:Result::WAIT;
  }
 private:
  static constexpr uint32_t ARMED=1,ERROR=2,EMPTY=3,NONEMPTY=4;
  std::atomic<uint32_t> event_{0};
  uint32_t start_=0,seen_at_=0;
  bool seen_=false;
};
}
