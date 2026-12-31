#include "../components/shwm_ultimea/engine.h"
#include <cassert>
#include <iostream>
using namespace shwm::ultimea;
struct LinkMock:Link{
 bool connected=false;std::vector<Frame> tx;
 void connect()override{} void disconnect()override{connected=false;}
 bool can_send()const override{return connected;}
 bool send(const std::vector<uint8_t>& raw)override{Frame f{};assert(decode(raw.data(),raw.size(),f)==DecodeError::none);tx.push_back(f);return true;}
};
struct Fixture{
 LinkMock link;Engine engine{link};unsigned now=0;
 void tick(){now+=250;engine.tick(now);}
 void next(uint8_t g,uint8_t c,const Bytes&p){tick();assert(!link.tx.empty()&&link.tx.back().group==g&&link.tx.back().command==c);std::vector<uint8_t>b;assert(encode({Direction::response,g,c,p},b));engine.receive(b.data(),b.size());}
 void id(const ModelRecord&r,const ControlProfile*p){
  tick();link.connected=true;engine.on_link_ready();next(0,1,{0x55,0xf0});next(1,1,{1,0});std::string name=r.name;
  next(1,2,{name.begin(),name.end()});next(1,5,{uint8_t(r.firmware<0?60:r.firmware),0});
  next(0,0,p->signature_length?Bytes(p->signature.begin(),p->signature.begin()+p->signature_length):Bytes(18,0));
 }
};
int main(){
 unsigned actions=0;
 for(auto&r:model_records){
  auto*p=control_profile_for(&r);if(!p||!p->extensions)continue;
  for(unsigned i=0;i<extension_wire.size();i++){
   auto kind=Extension(i);if(!supports_extension(p,kind))continue;
   Fixture f;assert(f.engine.probe());f.id(r,p);
   f.next(1,13,{1});f.next(1,7,{10});f.next(1,6,{2});f.next(1,8,{1});f.tick();
   auto w=extension_wire[i];
   Bytes baseline,target,readback;
   int value=1;unsigned index=0;
   if(w.channels){
     for(unsigned c=0;c<w.channels;c++)baseline.insert(baseline.end(),{uint8_t(-int(w.limit)/10),10,uint8_t(w.limit/10)});
     for(unsigned c=0;c<w.channels;c++)baseline.push_back(0);
     value=10;
     assert(prepare_addon(p,kind,baseline,index,value,target));
     readback=baseline;readback[3*w.channels]=10;
   }else if(kind==Extension::xupmix){baseline={0};target={1};readback={1};}
   else if(kind==Extension::standby){baseline={15,0,3,0,0,15,0,60,0};value=60;target={60,0};readback=baseline;readback[0]=60;}
   else if(kind==Extension::custom_eq||kind==Extension::style){
     assert(encode_a30_eq({uint8_t(kind==Extension::custom_eq?7:8),{}},baseline));
     value=kind==Extension::custom_eq?5:1;assert(prepare_addon(p,kind,baseline,0,value,target));readback=target;
   } else {baseline={2};target={1};}
   assert(f.engine.set_addon(kind,index,value));f.id(r,p);f.next(1,13,{1});f.next(1,kind==Extension::playback?6:w.get,baseline);
   f.tick();auto sent=f.link.tx.back();assert(sent.group==2&&sent.command==w.set&&sent.payload==target);
   std::vector<uint8_t>bb;
   auto ack=kind==Extension::playback?Bytes{2,1}:target;assert(encode({Direction::response,2,w.set,ack},bb));f.engine.receive(bb.data(),bb.size());
   if(kind!=Extension::playback){f.next(1,w.get,readback);assert(f.engine.applied()==1);assert(f.engine.addon_state(kind)==readback);}
   else assert(f.engine.applied()==0);
   ++actions;
  }
 }
 // D80 INFO may be scalar; same-mode selector is retrieval only in
 // explicit operation, and one independently repeated selector verifies.
 {
  const auto &r=*std::find_if(model_records.begin(),model_records.end(),[](auto&v){return v.id==ModelProfile::poseidon_d80_boom;});
  auto*p=control_profile_for(&r);Fixture f;assert(f.engine.probe());f.id(r,p);
  f.next(1,13,{1});f.next(1,7,{10});f.next(1,6,{1});f.next(1,8,{7});f.tick();
  Bytes baseline,target;assert(encode_a30_eq({7,{}},baseline));assert(prepare_addon(p,Extension::custom_eq,baseline,0,10,target));
  assert(f.engine.set_addon(Extension::custom_eq,0,10));f.id(r,p);f.next(1,13,{1});f.next(1,8,{7});
  f.next(2,4,baseline);assert(f.link.tx.back().payload==Bytes{7});
  f.next(2,4,target);assert(f.link.tx.back().payload==target);
  f.next(1,8,{7});f.next(2,4,target);assert(f.link.tx.back().payload==Bytes{7});
  assert(f.engine.applied()==1);
 }
 // X-Upmix write without echo is never retried; fresh INFO verifies it.
 {
  const auto &r=*std::find_if(model_records.begin(),model_records.end(),[](auto&v){return v.id==ModelProfile::poseidon_d80_boom;});
  auto*p=control_profile_for(&r);Fixture f;assert(f.engine.probe());f.id(r,p);
  f.next(1,13,{1});f.next(1,7,{10});f.next(1,6,{1});f.next(1,8,{1});f.tick();
  assert(f.engine.set_addon(Extension::xupmix,0,1));f.id(r,p);f.next(1,13,{1});f.next(1,24,{0});
  f.tick();assert(f.link.tx.back().group==2&&f.link.tx.back().command==22);
  f.now+=4000;f.engine.tick(f.now);f.next(1,24,{1});assert(f.engine.applied()==1);
 }
 assert(actions>=10);
 assert(!permits_addon_wire(&a30_control,Extension::tone,24,{1,2,3}));
 std::cout<<"Advanced shared profile PASS: "<<actions<<" feature transactions, live baseline, exact scoped wire and readback\n";
}
