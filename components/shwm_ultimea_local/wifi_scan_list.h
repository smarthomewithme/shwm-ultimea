#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
namespace esphome::shwm_ultimea_local {
/** Bounded SSID-only list: no BSSID, credentials, device identity or persistent storage. */
class WiFiScanList {
 public:
  static constexpr size_t LIMIT=16;
  void clear(){items_.clear();}
  void add(std::string_view ssid,int rssi,bool secured){
    if(ssid.empty()||ssid.size()>32||rssi<-127||rssi>0||std::any_of(ssid.begin(),ssid.end(),[](unsigned char c){return c<32||c==127;}))return;
    auto found=std::find_if(items_.begin(),items_.end(),[&](const Item& i){return i.ssid==ssid;});
    if(found!=items_.end()){found->rssi=std::max(found->rssi,rssi);found->secured|=secured;sort();return;}
    if(items_.size()>=LIMIT){if(rssi<=items_.back().rssi)return;items_.pop_back();}
    items_.push_back({std::string(ssid),rssi,secured});sort();
  }
  std::string response() const {
    constexpr char digits[]="0123456789abcdef";std::string result="OK NETWORKS";
    for(const auto& item:items_){result+=' ';for(unsigned char c:item.ssid){result+=digits[c>>4];result+=digits[c&15];}result+=","+std::to_string(item.rssi)+","+(item.secured?"1":"0");}
    return result;
  }
 private:
  struct Item {std::string ssid;int rssi;bool secured;};
  std::vector<Item> items_;
  void sort(){std::sort(items_.begin(),items_.end(),[](const Item&a,const Item&b){return a.rssi!=b.rssi?a.rssi>b.rssi:a.ssid<b.ssid;});}
};
}
