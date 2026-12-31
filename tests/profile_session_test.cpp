#include "../components/shwm_ultimea/engine.h"
#include <cassert>
#include <iostream>
#include <string>
using namespace shwm::ultimea;
struct Mock : Link {
  std::vector<Frame> tx;
  bool connected=false;
  void connect() override {}
  void disconnect() override { connected=false; }
  bool can_send() const override { return connected; }
  bool send(const std::vector<uint8_t>& b) override {
    Frame f{}; assert(decode(b.data(),b.size(),f)==DecodeError::none); tx.push_back(f); return true;
  }
};
struct Fixture {
  Mock link; Engine engine{link}; uint32_t now=0;
  void tick() { now+=250;engine.tick(now); }
  void reply(std::vector<uint8_t> p) {
    auto f=link.tx.back();std::vector<uint8_t> b;
    assert(encode({Direction::response,f.group,f.command,p},b));engine.receive(b.data(),b.size());
  }
  void request(uint8_t group,uint8_t code) { tick();assert(link.tx.back().group==group&&link.tx.back().command==code); }
  void start(const char* name,int fw,int proto=1,bool caps=true) {
    tick();link.connected=true;engine.on_link_ready();request(0,1);reply({0x55,0xf0});
    request(1,1);reply({static_cast<uint8_t>(proto),0});if(proto!=1)return;
    request(1,2);std::string s(name);reply({s.begin(),s.end()});
    if(std::string(engine.status()).find("unrecognized")!=std::string::npos)return;
    request(1,5);reply({static_cast<uint8_t>(fw),0});
    if(std::string(engine.status()).find("calibration")!=std::string::npos)return;
    request(0,0);reply(caps?std::vector<uint8_t>{0,1,1,0,0,0,1,1,1,0,0,0,1,0,0,1,1,0}:std::vector<uint8_t>{1});
  }
  unsigned sets()const{unsigned n=0;for(auto &f:link.tx)n+=f.group==2;return n;}
};
int main(){
  for(const auto &r:model_records){
    if(r.control_qualified && r.id!=ModelProfile::aura_a30_v49)continue;
    Fixture f;assert(f.engine.set_scalar(Setting::volume,10));f.start(r.name,r.firmware);
    if(r.control_qualified){assert(f.engine.active_profile()==&a30_control);f.request(2,3);f.reply({10});f.request(1,7);f.reply({10});assert(f.engine.applied()==1);}
    else{f.tick();assert(f.engine.idle()&&!f.engine.active_profile()&&f.sets()==0&&f.engine.identity_checks()==0&&f.link.tx.size()==4);}
  }
  for(int variant:{0,1,2,3}){
    Fixture f;assert(f.engine.enter_custom());
    f.start(variant==0?"Unknown":"Aura A30",variant==1?50:49,variant==2?6:1,variant!=3);
    f.tick();assert(f.engine.idle()&&!f.engine.active_profile()&&f.sets()==0);
  }
  for(unsigned i=0;i<commands.size();++i){
    Fixture f;auto field=Setting(i);const auto value=a30_control.ranges[i].max;
    assert(f.engine.set_scalar(field,value));f.start("Aura A30",49);f.request(2,commands[i].set);f.reply({value});f.request(1,commands[i].get);f.reply({value});assert(f.engine.applied()==1);
  }
  Fixture f;assert(f.engine.enter_custom());f.start("Aura A30",49);f.request(1,8);f.reply({6});f.request(2,4);assert(f.link.tx.back().payload==std::vector<uint8_t>{8});
  std::vector<uint8_t> curve;assert(encode_a30_eq({8,{}},curve));f.reply(curve);f.request(1,8);f.reply(curve);assert(f.engine.applied()==1);
  assert(f.engine.edit_eq(1,-5));f.request(1,8);f.reply(curve);f.request(2,4);auto edited=f.link.tx.back().payload;f.reply(edited);f.request(1,8);f.reply(edited);assert(f.engine.applied()==2);
  auto p=f.engine.capture();assert(p.profile==8&&p.gain[0]==-5&&pack_preset(p).size()==34);
  assert(!f.engine.invalidate_target());f.now+=11000;f.tick();f.tick();assert(f.engine.idle()&&!f.engine.active_profile());
  assert(f.engine.invalidate_target()&&!f.engine.snapshot().known&&!f.engine.snapshot().eq_known&&f.engine.capture().version==0);
  const unsigned before=f.sets();assert(f.engine.recall(p));f.start("Poseidon M60",23);f.tick();assert(f.engine.idle()&&f.sets()==before);
  assert(!a30_control.permits_write(Setting::volume,3,{41}));
  assert(!a30_control.permits_write(Setting::mode,0x19,{1}));
  assert(!a30_control.permits_write(Setting::mode,4,{7}));
  assert(!a30_control.permits_write(Setting::mode,4,{8,0}));
  std::cout<<"Profile session PASS: all generated identities, 4 rejection paths, 9 scalars, Custom and EQ, stale state and cross-model preset, final wire allowlist\n";
}
