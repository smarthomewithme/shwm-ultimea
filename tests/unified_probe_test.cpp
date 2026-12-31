#include "../components/shwm_ultimea/engine.h"
#include <cassert>
#include <iostream>
using namespace shwm::ultimea;
struct Mock:Link {
  std::vector<Frame> tx; bool connected=false;
  void connect() override{}
  void disconnect() override{connected=false;}
  bool can_send()const override{return connected;}
  bool send(const std::vector<uint8_t>& raw)override{Frame f{};assert(decode(raw.data(),raw.size(),f)==DecodeError::none);assert(f.group!=2);tx.push_back(f);return true;}
};
struct Fixture{
  Mock link;Engine engine{link};unsigned now=0;
  void tick(){now+=250;engine.tick(now);}
  void reply(uint8_t g,uint8_t c,std::vector<uint8_t> p){tick();assert(link.tx.back().group==g&&link.tx.back().command==c);std::vector<uint8_t>b;assert(encode({Direction::response,g,c,p},b));engine.receive(b.data(),b.size());}
  void identify(const std::string& model,unsigned fw,std::vector<uint8_t> caps){
    tick();link.connected=true;engine.on_link_ready();reply(0,1,{0x55,0xf0});reply(1,1,{1,0});reply(1,2,{model.begin(),model.end()});reply(1,5,{uint8_t(fw),0});reply(0,0,caps);
  }
};
int main(){
  Fixture f;
  assert(f.engine.probe());
  assert(!f.engine.set_scalar(Setting::volume,10));
  assert(!f.engine.refresh());
  f.identify("Apollo S90",14,{1,2,3});
  f.reply(1,13,{1});f.reply(1,7,{20});f.reply(1,6,{2});f.reply(1,8,{3});f.tick();
  auto p=f.engine.probe_result();assert(p.valid&&!p.qualified&&p.sequence==1&&p.model=="Apollo S90"&&p.firmware==14&&p.values[1][0]==20);
  assert(f.engine.idle());assert(f.engine.probe());
  f.identify("A brand new SHWM model",25,{3,4});f.reply(1,13,{1});f.reply(1,7,{17});
  f.tick();assert(f.link.tx.back().command==6);f.now+=2200;f.engine.tick(f.now);f.reply(1,8,{4});f.tick();
  p=f.engine.probe_result();assert(p.valid&&!p.qualified&&p.sequence==2&&p.values[2].empty()&&p.values[3][0]==4);
  assert(f.engine.probe());f.identify("Aura A30",49,{a30_caps.begin(),a30_caps.end()});f.reply(1,13,{0});f.tick();
  p=f.engine.probe_result();assert(p.valid&&p.qualified&&p.sequence==3&&p.values[1].empty());
  assert(f.engine.probe());f.identify("Aura A30",49,{1,2,3});f.reply(1,13,{0});f.tick();
  p=f.engine.probe_result();assert(p.valid&&!p.qualified&&p.sequence==4);
  assert(f.engine.probe());
  std::vector<uint8_t> a40caps{0,1,1,0,0,0,1,1,1,0,0,0,1,0,0,1,1,0};
  f.identify("Aura A40",56,a40caps);f.reply(1,13,{1});f.reply(1,7,{13});f.reply(1,6,{1});f.reply(1,8,{2});
  f.reply(1,14,{1});f.reply(1,10,{0});f.reply(1,15,{2});f.reply(1,12,{2});f.tick();
  p=f.engine.probe_result();assert(p.valid&&!p.qualified&&p.values[4][0]==1&&p.values[7][0]==2);
  std::cout<<"Unified probe PASS: unknown and Apollo identity, write rejection, partial reads, off state and strict capability gate\n";
}
