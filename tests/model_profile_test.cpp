#include "../components/shwm_ultimea/model_profile.h"
#include <cassert>
#include <iostream>
#include <string>
using namespace shwm::ultimea;
std::vector<uint8_t> name(const std::string &s) { return {s.begin(),s.end()}; }
int main() {
  for(const auto &r:model_records) {
    auto raw=name(r.name);
    assert(resolve_model(raw,r.firmware<0?1:r.firmware,r.protocol)==&r);
    raw.push_back(0);assert(resolve_model(raw,r.firmware<0?1:r.firmware,r.protocol)==&r);
    raw.push_back(1);assert(!resolve_model(raw,r.firmware<0?1:r.firmware,r.protocol));
    if(r.firmware>=0)assert(!resolve_model(name(r.name),r.firmware+1,r.protocol));
    assert(!resolve_model(name(r.name),r.firmware,r.protocol+1));
    assert(permits_control(&r)==r.control_qualified);
  }
  assert(!resolve_model(name("Aura A30 extra"),49,1));
  assert(!resolve_model(name("Aura A3"),49,1));
  assert(!resolve_model(name("aura a30"),49,1));
  assert(!resolve_model({},49,1));
  assert(!permits_control(nullptr));
  std::cout<<"Profile resolver PASS: generated identities, evidence-scoped control qualifications, exact firmware/protocol, NUL padding and rejection\n";
}
