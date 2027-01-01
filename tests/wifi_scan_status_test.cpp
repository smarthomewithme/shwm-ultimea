#include "../components/shwm_ultimea_local/wifi_scan_status.h"
#include <cassert>
#include <iostream>
using esphome::shwm_ultimea_local::WiFiScanStatus;
using R=WiFiScanStatus::Result;
int main(){
 WiFiScanStatus s;
 s.complete(0,0); // stale while disarmed cannot poison next scan
 s.arm(100);assert(s.poll(100,false)==R::WAIT);
 s.complete(0,4);assert(s.poll(200,false)==R::WAIT);assert(s.poll(210,true)==R::READY);
 s.disarm();s.complete(9,0);s.arm(400);s.complete(0,0);assert(s.poll(401,false)==R::EMPTY);
 s.disarm();s.arm(500);s.complete(7,3);s.complete(0,4);assert(s.poll(501,false)==R::DRIVER_ERROR);
 s.arm(600);s.complete(0,5);assert(s.poll(650,false)==R::WAIT);assert(s.poll(1399,false)==R::WAIT);assert(s.poll(1400,false)==R::RESULTS_ERROR);
 s.arm(700);assert(s.poll(14699,false)==R::WAIT);assert(s.poll(14700,false)==R::TIMEOUT);
 s.arm(UINT32_MAX-100);assert(s.poll(25,false)==R::WAIT);assert(s.poll(13900,false)==R::TIMEOUT);
 s.arm(100);assert(s.poll(101,true)==R::READY); // ESPHome listener may run before native observer
 std::cout<<"PASS scan event state: zero, error, delayed records, timeout, stale disarmed event, listener ordering and rollover\n";
}
