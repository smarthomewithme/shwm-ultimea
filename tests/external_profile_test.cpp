#include "../components/shwm_ultimea/engine.h"
#include <cassert>
#include <iostream>
using namespace shwm::ultimea;
struct LinkMock:Link{
 bool connected=false;std::vector<Frame> tx;
 void connect()override{}
 void disconnect()override{connected=false;}
 bool can_send()const override{return connected;}
 bool send(const std::vector<uint8_t>& raw)override{Frame f{};assert(decode(raw.data(),raw.size(),f)==DecodeError::none);tx.push_back(f);return true;}
 unsigned sets()const{unsigned count=0;for(auto &f:tx)count+=f.group==2;return count;}
};
struct Fixture{
 LinkMock link;Engine engine{link};unsigned now=0;
 void tick(){now+=250;engine.tick(now);}
 void step(uint8_t g,uint8_t c,std::vector<uint8_t> p){tick();assert(!link.tx.empty()&&link.tx.back().group==g&&link.tx.back().command==c);std::vector<uint8_t>b;assert(encode({Direction::response,g,c,p},b));engine.receive(b.data(),b.size());}
 void identify(const ModelRecord&r,const std::vector<uint8_t>&caps){
  tick();link.connected=true;engine.on_link_ready();step(0,1,{0x55,0xf0});step(1,1,{1,0});std::string name=r.name;
  step(1,2,{name.begin(),name.end()});step(1,5,{uint8_t(r.firmware<0?60:r.firmware),0});step(0,0,caps);
 }
 void close(){now+=12000;engine.tick(now);tick();}
};
int main(){
 unsigned covered=0;
 for(const auto &r:model_records){
  const auto*p=control_profile_for(&r);
  if(!p||p->a30_eq)continue;
  std::vector<uint8_t>caps=p->signature_length?std::vector<uint8_t>(p->signature.begin(),p->signature.begin()+p->signature_length):std::vector<uint8_t>(18,0);
  assert(p->matches_caps(caps));
  auto bad=caps;bad[0]=255;assert(!p->matches_caps(bad));
  Fixture f;assert(f.engine.probe());f.identify(r,caps);
  f.step(1,13,{1});f.step(1,7,{10});f.step(1,6,{1});f.step(1,8,{1});f.tick();
  assert(f.engine.last_profile()==p&&f.engine.probe_result().qualified&&f.link.sets()==0);
  assert(!f.engine.set_scalar(Setting::volume,255));
  // Relative-only models must reject arbitrary absolute targets.
  if(p->relative_volume) {
   assert(!f.engine.set_scalar(Setting::volume,10));assert(f.engine.step_volume(-1));f.identify(r,caps);
   f.step(1,13,{1});f.step(1,7,{10});f.step(2,3,{9});f.step(1,7,{9});assert(f.engine.applied()==1);f.close();
  } else {
   assert(f.engine.set_scalar(Setting::volume,10));f.identify(r,caps);
   f.step(1,13,{1});f.step(1,7,{9});f.step(2,3,{10});f.step(1,7,{10});assert(f.engine.applied()==1);f.close();
  }
  if(p->allows(Setting::source,16)){
   assert(f.engine.set_scalar(Setting::source,16));f.identify(r,caps);
   f.step(1,13,{1});f.step(1,6,{1});f.step(2,2,{16});
   f.step(1,6,{uint8_t(p->zero_source_is_earc?0:16)});assert(f.engine.applied()==1);f.close();
  }
  if(!p->allows(Setting::power,1))assert(!f.engine.set_scalar(Setting::power,1));
  assert(!f.engine.enter_custom());assert(!f.engine.edit_eq(1,5));
  auto writes=f.link.sets();assert(f.engine.step_volume(-1));f.identify(r,bad);f.close();
  assert(f.link.sets()==writes);
  ++covered;
 }
 assert(covered==external_profiles.size());
 std::cout<<"External profiles PASS: "<<covered<<" exact/model-scoped profiles, relative vs absolute volume, source aliases, capability mismatch and legacy EQ refusal\n";
}
