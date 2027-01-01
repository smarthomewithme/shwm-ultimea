#include "local.h"
#include "esphome/core/hal.h"
#include "esphome/core/application.h"
#include <algorithm>
#include <cstring>
#include <string_view>
#include <esp_random.h>
#include <esp_wifi.h>
namespace esphome::shwm_ultimea_local {
namespace {
constexpr char digits[]="0123456789abcdef";
std::string hex(const void* ptr,size_t n){
  auto data=static_cast<const uint8_t*>(ptr);std::string result;
  for(size_t i=0;i<n;++i){result+=digits[data[i]>>4];result+=digits[data[i]&15];}
  return result;
}
bool decode(std::string_view s,void* out,size_t n){
  if(s.size()!=n*2)return false;
  auto *data=static_cast<uint8_t*>(out);
  for(size_t i=0;i<n;i++){
    auto a=std::find(digits,digits+16,s[2*i]);auto b=std::find(digits,digits+16,s[2*i+1]);
    if(a==digits+16||b==digits+16)return false;
    data[i]=uint8_t((a-digits)*16+(b-digits));
  }
  return true;
}
template<size_t N> bool text(std::string_view s,char (&out)[N],bool empty=false){
  if(s=="-")return empty;
  size_t n=s.size()/2;
  if(!n||n>=N||!decode(s,out,n))return false;
  return std::none_of(out,out+n,[](char c){return static_cast<unsigned char>(c)<32||c==127;});
}
std::vector<std::string> split(const std::string& s){
  std::vector<std::string> fields;size_t start=0,end;
  while((end=s.find(' ',start))!=std::string::npos){fields.push_back(s.substr(start,end-start));start=end+1;}
  fields.push_back(s.substr(start));return fields;
}
bool valid_id(const std::string& s){
  return !s.empty()&&s.size()<=9&&s.find_first_not_of("0123456789")==std::string::npos;
}
bool nonzero(const std::array<uint8_t,32>& key){return std::any_of(key.begin(),key.end(),[](auto b){return b!=0;});}
bool equal_key(const std::array<uint8_t,32>& a,const std::array<uint8_t,32>& b){
  unsigned difference=0;for(size_t i=0;i<a.size();i++)difference|=a[i]^b[i];return difference==0;
}
}
void Provisioner::setup(){
  wifi::global_wifi_component->add_scan_results_listener(this);
  // The ESPHome network component already owns the event loop and Wi-Fi driver.
  // This additional observer reads only completion metadata, never AP records.
  if(esp_event_handler_instance_register(WIFI_EVENT,WIFI_EVENT_SCAN_DONE,&Provisioner::wifi_scan_event,this,&wifi_scan_event_instance_)!=ESP_OK)wifi_scan_event_instance_=nullptr;
  prefs_=global_preferences->make_preference<Config>(0x53484c31U);
  if(prefs_.load(&config_)&&config_.schema==1&&config_.ssid[32]=='\0'&&config_.password[64]=='\0'&&
     config_.ssid[0]&&nonzero(config_.noise)){
    configured_=true;restore_=config_.address!=0;apply_network();
  }
}
void Provisioner::apply_network(){
  auto *wifi=wifi::global_wifi_component;
  wifi->disable();
  api::global_api_server->set_noise_psk(config_.noise.data());
  wifi::WiFiAP network;network.set_ssid(config_.ssid);network.set_password(config_.password);
  wifi->set_sta(network);wifi->enable();
}
// ESPHome owns the Wi-Fi driver and event consumption. Do not fetch scan records independently.
// Listener registration alone does NOT request full scans on ESPHome 2026.9.1.
// A temporary randomized STA prevents connecting to an unrelated network.
void Provisioner::start_wifi_scan(){
  auto *wifi=wifi::global_wifi_component;uint32_t random[6];esp_fill_random(random,sizeof(random));
  wifi::WiFiAP scan_only;scan_only.set_ssid("SHWM-SCAN-"+hex(random,8));scan_only.set_password(hex(random+2,16));
  wifi->set_keep_scan_results(true);wifi->set_passive_scan(false);wifi->set_sta(scan_only);wifi_scan_started_=true;
  wifi_scan_status_.arm(millis());
  // enable() initializes an initially-disabled radio. Reassert the temporary STA because
  // ESPHome's start() may load its own saved STA settings; fast_connect is disabled in this firmware.
  wifi->enable();wifi->set_sta(scan_only);
  wifi_mode_t mode;
  if(esp_wifi_get_mode(&mode)!=ESP_OK||mode!=WIFI_MODE_STA)finish_wifi_scan("ERR WIFI_SCAN_START");
}
void Provisioner::wifi_scan_event(void *arg,esp_event_base_t,int32_t,void *data){
  if(data){const auto &event=*static_cast<const wifi_event_sta_scan_done_t*>(data);
    static_cast<Provisioner*>(arg)->wifi_scan_status_.complete(event.status,event.number);}
}
void Provisioner::on_wifi_scan_results(const wifi::wifi_scan_vector_t<wifi::WiFiScanResult> &results){
  if(wifi_scan_.empty()||!wifi_scan_started_||wifi_scan_ready_)return;
  wifi_networks_.clear();for(const auto &network:results){
    const auto ssid=network.get_ssid();
    if(network.get_channel()<1||network.get_channel()>14||network.get_is_hidden())continue;
    wifi_networks_.add(std::string_view(ssid.c_str(),ssid.size()),network.get_rssi(),network.get_with_auth());
  }
  wifi_scan_ready_=true;
}
void Provisioner::finish_wifi_scan(const char *error){
  wifi_scan_status_.disarm();
  auto *wifi=wifi::global_wifi_component;wifi->disable();wifi->set_keep_scan_results(false);wifi->set_passive_scan(false);
  wifi::WiFiAP original;
  if(configured_){original.set_ssid(config_.ssid);original.set_password(config_.password);}
  else original.set_ssid("SHWM-UNPROVISIONED-DO-NOT-USE");
  wifi->set_sta(original);if(wifi_scan_restore_){wifi->enable();wifi->set_sta(original);}
  control_->set_maintenance(false);reply(wifi_scan_,error?std::string(error):wifi_networks_.response());
  wifi_scan_.clear();wifi_networks_.clear();wifi_scan_started_=wifi_scan_ready_=wifi_scan_restore_=false;
}
bool Provisioner::save(const Config& next){
  if(!prefs_.save(&next)||!global_preferences->sync())return false;
  Config read{};
  if(!prefs_.load(&read)||read.schema!=next.schema||read.noise!=next.noise||
    std::memcmp(read.ssid,next.ssid,sizeof(read.ssid))||std::memcmp(read.password,next.password,sizeof(read.password))||
    read.address!=next.address||read.address_type!=next.address_type)return false;
  config_=read;return true;
}
void Provisioner::reply(const std::string& id,const std::string& payload){
  const auto line="SHWML "+id+" "+payload+"\n";
  write_array(reinterpret_cast<const uint8_t*>(line.data()),line.size());
}
void Provisioner::advertise(const esp32_ble_tracker::ESPBTDevice& device){
  if(scan_.empty()||peers_.size()>=8)return;
  auto address=device.address_uint64();
  if(!address||std::any_of(peers_.begin(),peers_.end(),[&](const Peer& p){return p.address==address;}))return;
  std::string name=device.get_name().c_str(), lower=name;
  for(char &c:lower)if(c>='A'&&c<='Z')c+=32;
  bool family=false,manufacturer=false,service=false,hint=false;
  for(const char* prefix:{"ultimea","aura","poseidon","apollo","nova","solo","skywave"})family|=lower.rfind(prefix,0)==0;
  for(const auto&m:device.get_manufacturer_datas())manufacturer|=m.uuid==esp32_ble::ESPBTUUID::from_uint16(3468);
  for(const auto&u:device.get_service_uuids()){
    service|=u==esp32_ble::ESPBTUUID::from_raw("27758daa-bf3a-4ac6-bee5-6259ccb7c9b7");
    hint|=u==esp32_ble::ESPBTUUID::from_uint16(0x260A);
  }
  if(!manufacturer&&!service&&!(hint&&family)&&!family)return;
  name.resize(std::min<size_t>(name.size(),24));
  for(char &c:name)if(c<32||c>126)c='?';
  peers_.push_back({address,device.get_address_type(),name.empty()?"ULTIMEA":name});
}
void Provisioner::command(const std::string& line){
  auto f=split(line);
  if(f.size()<3||f[0]!="SHWML"||!valid_id(f[1]))return;
  const auto&id=f[1], &op=f[2];
  if(op=="HELLO"&&f.size()==3){reply(id,"OK "+version_);return;}
  if(op=="STATUS"&&f.size()==3){
    char ip[network::IP_ADDRESS_BUFFER_SIZE]="-";
    if(wifi::global_wifi_component->is_connected())wifi::global_wifi_component->wifi_sta_ip_addresses()[0].str_to(ip);
    reply(id,std::string("OK ")+(configured_?"1 ":"0 ")+(config_.address?"1 ":"0 ")+App.get_name().c_str()+" "+ip);return;
  }
  if(!scan_.empty()||!verify_.empty()||!wifi_scan_.empty()||restore_){reply(id,"ERR BUSY");return;}
  if(op=="BEGIN"&&((!configured_&&f.size()==3)||(configured_&&f.size()==4))){
    if(configured_){std::array<uint8_t,32> key{};if(!decode(f[3],key.data(),key.size())||!equal_key(key,config_.noise)){reply(id,"ERR LOCKED");return;}}
    unlocked_=true;opened_=millis();reply(id,"OK READY");return;
  }
  if(!unlocked_||millis()-opened_>300000U){reply(id,"ERR LOCKED");return;}
  if(op=="SAVE_LOCAL"&&f.size()==6){
    Config next{};next.schema=1;next.address=config_.address;next.address_type=config_.address_type;
    if(!text(f[3],next.ssid)||!text(f[4],next.password,true)||(next.password[0]&&strlen(next.password)<8)||
       !decode(f[5],next.noise.data(),next.noise.size())||!nonzero(next.noise)){
      reply(id,"ERR INPUT");return;
    }
    if(configured_&&!equal_key(next.noise,config_.noise)){reply(id,"ERR LOCKED");return;}
    if(!save(next)){reply(id,"ERR STORAGE");return;}
    configured_=true;apply_network();reply(id,"OK SAVED");return;
  }
  if(op=="WIFI_SCAN"&&f.size()==3){
    if(!wifi_scan_event_instance_){reply(id,"ERR WIFI_SCAN_START");return;}
    if(!control_->set_maintenance(true)){reply(id,"ERR BUSY");return;}
    auto *wifi=wifi::global_wifi_component;wifi_scan_restore_=configured_&&!wifi->is_disabled();wifi->disable();
    // Let queued events from a previous connection drain before accepting scan results.
    wifi_scan_=id;wifi_scan_at_=millis();wifi_scan_started_=wifi_scan_ready_=false;wifi_networks_.clear();return;
  }
  if(op=="SCAN"&&f.size()==3&&configured_&&control_->set_maintenance(true)){
    peers_.clear();scan_=id;scan_at_=millis();tracker_->start_scan();return;
  }
  if(op=="SELECT"&&f.size()==4&&f[3].size()==1&&f[3][0]>='0'&&f[3][0]<='7'&&size_t(f[3][0]-'0')<peers_.size()){
    index_=unsigned(f[3][0]-'0');const auto&p=peers_[index_];
    verify_check_=control_->calibration_sequence();
    if(!control_->select_target(p.address,p.type,true,true)){reply(id,"ERR BUSY");return;}
    verify_=id;verify_at_=millis();return;
  }
  if(op=="END"&&f.size()==3){unlocked_=false;peers_.clear();reply(id,"OK CLOSED");return;}
  reply(id,"ERR COMMAND");
}
void Provisioner::loop(){
  if(restore_&&control_->select_target(config_.address,static_cast<esp_ble_addr_type_t>(config_.address_type),false,true))restore_=false;
  for(unsigned i=0;i<160&&available();i++){
    uint8_t c;if(!read_byte(&c))break;
    if(c=='\r')continue;
    if(c=='\n'){
      if(!overflow_)command(input_);
      std::fill(input_.begin(),input_.end(),'\0');input_.clear();overflow_=false;
    }else if(c>=32&&c<=126&&input_.size()<512&&!overflow_)input_+=char(c);
    else overflow_=true;
  }
  if(!wifi_scan_.empty()){
    const auto elapsed=millis()-wifi_scan_at_;
    if(!wifi_scan_started_&&elapsed>=150U)start_wifi_scan();
    else if(wifi_scan_started_){
      switch(wifi_scan_status_.poll(millis(),wifi_scan_ready_)){
        case WiFiScanStatus::Result::READY: case WiFiScanStatus::Result::EMPTY: finish_wifi_scan();break;
        case WiFiScanStatus::Result::DRIVER_ERROR: finish_wifi_scan("ERR WIFI_SCAN_DRIVER");break;
        case WiFiScanStatus::Result::RESULTS_ERROR: finish_wifi_scan("ERR WIFI_SCAN_RESULTS");break;
        case WiFiScanStatus::Result::TIMEOUT: finish_wifi_scan("ERR WIFI_SCAN_TIMEOUT");break;
        default: break;
      }
    }
  }
  if(!scan_.empty()&&millis()-scan_at_>=6500U){
    tracker_->stop_scan();control_->set_maintenance(false);
    std::string list="OK PEERS";
    for(const auto&p:peers_)list+=" "+hex(p.label.data(),p.label.size());
    reply(scan_,list);scan_.clear();
  }
  if(!verify_.empty()&&((millis()-verify_at_>500U&&control_->target_idle())||millis()-verify_at_>32000U)){
    const auto&p=peers_[index_];auto next=config_;next.address=p.address;next.address_type=p.type;
    const bool good=control_->calibration_valid()&&control_->calibration_sequence()>verify_check_&&control_->target_idle()&&save(next);
    if(good)control_->confirm_target();else if(config_.address)restore_=true;
    reply(verify_,good?(control_->qualified_profile()?"OK VERIFIED PROFILE":"OK OBSERVED"):"ERR IDENTITY");
    verify_.clear();
  }
}
}
