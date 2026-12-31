#include "../components/shwm_ultimea/engine.h"
#include <cassert>
#include <functional>
#include <iostream>

using namespace shwm::ultimea;

struct MockLink : Link {
  std::vector<Frame> writes;
  unsigned connects{0}, closes{0};
  bool connected{false};
  void connect() override { ++connects; }
  void disconnect() override { connected = false; ++closes; }
  bool can_send() const override { return connected; }
  bool send(const std::vector<uint8_t> &wire) override {
    Frame frame{};
    assert(decode(wire.data(), wire.size(), frame) == DecodeError::none);
    writes.push_back(frame);
    return true;
  }
};

struct Fixture {
  MockLink link;
  Engine engine{link};
  uint32_t now{20};

  void tick() { now += 250; engine.tick(now); }
  Frame last() const { assert(!link.writes.empty()); return link.writes.back(); }
  void respond(uint8_t group, uint8_t cmd, const std::vector<uint8_t> &payload, bool split = false) {
    std::vector<uint8_t> wire;
    assert(encode({Direction::response, group, cmd, payload}, wire));
    if (split) {
      engine.receive(wire.data(), 3);
      engine.receive(wire.data() + 3, wire.size() - 3);
    } else engine.receive(wire.data(), wire.size());
  }
  void reply(std::vector<uint8_t> payload, bool split = false) {
    const auto request = last();
    respond(request.group, request.command, payload, split);
  }
  void identify(bool supported = true) {
    tick();
    assert(link.connects > 0);
    link.connected = true;
    engine.on_link_ready();
    tick();
    assert(last().group == 0 && last().command == 1);
    reply({0x55, handshake[0x55]}); tick();
    assert(last().group == 1 && last().command == 1);
    reply({1,0}); tick();
    assert(last().group == 1 && last().command == 2);
    if (!supported) { reply({'O','t','h','e','r'}); return; }
    reply({'A','u','r','a',' ','A','3','0'}); tick();
    reply({49,0}); tick();
    reply({0,1,1,0,0,0,1,1,1,0,0,0,1,0,0,1,1,0});
  }
  void observe_preserved(bool changed = false, bool dim_changed = false, bool source_changed = false) {
    const uint8_t values[]{1,17,0,2,1,4,0,3};
    for (const auto field : {0,1,2,3,5,6,7,8}) {
      tick();
      assert(last().group == 1 && last().command == commands[field].get);
      const auto i=field>4?field-1:field;
      reply({static_cast<uint8_t>(changed && field==1?18:dim_changed && field==6?1:source_changed && field==3?3:values[i])});
    }
  }
  void only_eq_writes(unsigned count) const {
    unsigned seen=0;
    for (const auto &frame : link.writes) {
      if (frame.group==2) { assert(frame.command==0x04); ++seen; }
    }
    assert(seen==count);
  }
};

int main() {
  {
    Fixture f;
    f.tick();
    assert(f.link.connects == 0);
    assert(f.engine.edit_eq(15, 60));
    f.identify(false);
    f.tick();
    assert(f.link.writes.size() == 3 && f.link.closes == 1);
  }
  {
    Fixture f;
    for (unsigned source = 1; source <= 4; ++source) assert(allowed(Setting::source, source));
    assert(!allowed(Setting::source, 0) && !allowed(Setting::source, 5));
    for (unsigned mode=1;mode<=6;++mode) assert(allowed(Setting::mode,mode));
    for (unsigned mode : {0,7,8,255}) assert(!f.engine.set_scalar(Setting::mode, mode));
    assert(!f.engine.set_scalar(Setting::volume, 41));
    assert(!f.engine.edit_eq(1, 4));
    assert(f.engine.edit_eq(15, 60));
    assert(f.engine.edit_eq(1 << 8, -60));
    f.identify();
    assert(f.engine.capabilities().value(2) == 1);
    assert(f.engine.capabilities().value(20) == -1);
    A30EqCurve original{8, {0,0,0,0,5,10,15,-5,-10,20}};
    std::vector<uint8_t> baseline;
    assert(encode_a30_eq(original, baseline));
    auto expected = original;
    for (unsigned index = 0; index < 4; ++index) expected.gain[index] = 60;
    std::vector<uint8_t> expected_payload;
    assert(encode_a30_eq(expected, expected_payload));
    f.tick();
    f.respond(1,7,{40});  // unrelated notification cannot complete EQ read
    f.reply(baseline, true); f.tick();
    assert(f.last().group == 2 && f.last().payload == expected_payload);
    f.reply(expected_payload); f.tick();
    assert(f.last().group == 1 && f.engine.applied() == 0);
    f.reply(expected_payload); f.tick();
    assert(f.engine.applied() == 1 && f.engine.snapshot().eq.gain == expected.gain);
    f.reply(expected_payload); f.tick();
    expected.gain[8] = -60;
    assert(encode_a30_eq(expected, expected_payload));
    assert(f.last().group == 2 && f.last().payload == expected_payload);
    f.reply(expected_payload); f.tick(); f.reply(expected_payload);
    assert(f.engine.applied() == 2);
    const auto preset = f.engine.capture();
    assert(preset.version == 1 && preset.known == 0 && preset.profile == 8);
    assert(preset.gain == expected.gain);
    assert(f.engine.recall(preset));
    f.observe_preserved();
    f.tick(); f.reply(expected_payload); f.tick();
    assert(f.engine.applied() == 2);  // identical curve requires no write
    f.reply(expected_payload);
    f.observe_preserved();
    f.now += 10001; f.tick(); f.tick();
    assert(f.link.closes == 1);
    Engine after_restart(f.link);
    assert(!after_restart.snapshot().eq_known && after_restart.capture().version == 0);
  }
  {
    Fixture f;
    assert(f.engine.set_scalar(Setting::volume, 20));
    assert(f.engine.set_scalar(Setting::volume, 21));
    f.identify(); f.tick();
    assert(f.last().group == 2);
    const auto n = f.link.writes.size();
    f.engine.on_link_lost(f.now);
    f.tick();
    f.now += 20000; f.tick();
    assert(f.link.writes.size() == n && f.link.connects == 1);
    assert(f.engine.applied() == 0 && !f.engine.snapshot().has(Setting::volume));
  }
  {
    Fixture f;
    assert(f.engine.set_scalar(Setting::volume, 20));
    f.identify(); f.tick();
    f.reply({20}); f.tick();
    f.reply({19}); f.tick();
    assert(f.engine.applied() == 0 && f.link.closes == 1);
  }
  {
    Fixture f;
    for (unsigned i = 0; i < 24; ++i) assert(f.engine.set_scalar(Setting::volume, i));
    assert(!f.engine.set_scalar(Setting::volume, 25));
    assert(!f.engine.refresh());
    f.tick();
    for (unsigned i = 0; i < 3; ++i) {
      f.now += 8100; f.tick();
      f.now += 2500; f.tick();
    }
    assert(f.link.connects == 3 && f.link.writes.empty() && f.link.closes == 3);
  }
  {
    Fixture f;
    assert(f.engine.edit_eq(0x3ff, 0));
    f.identify(); f.tick();
    f.reply({2}); f.tick();
    assert(f.link.writes.size() == 6 && f.link.closes == 1);
  }
  {
    Fixture f;
    Preset preset{};
    preset.version = 1; preset.profile = 8; preset.gain[0] = 60; preset.gain[9] = -60;
    Preset conflict = preset;
    conflict.known = 1U << unsigned(Setting::mode);
    conflict.values[unsigned(Setting::mode)] = 2;
    assert(!f.engine.recall(conflict));
    assert(f.engine.recall(preset));
    f.identify(); f.observe_preserved(); f.tick();
    assert(f.last().group == 1 && f.last().command == 8);
    f.reply({2}); f.tick();
    assert(f.last().group == 2 && f.last().payload == std::vector<uint8_t>{8});
    std::vector<uint8_t> flat, target;
    assert(encode_a30_eq({8, {}}, flat));
    assert(encode_a30_eq({8, preset.gain}, target));
    f.reply(flat); f.tick();
    assert(f.last().group == 1 && f.last().command == 8);
    f.reply(flat); f.tick();
    assert(f.last().group == 2 && f.last().payload == target);
    f.reply(target); f.tick();
    assert(f.last().group == 1 && f.last().command == 8 && f.engine.applied() == 0);
    f.reply(target);
    assert(f.engine.applied() == 1 && f.engine.snapshot().eq.gain == preset.gain);
    f.tick(); f.reply(target); f.observe_preserved();
    f.only_eq_writes(2);
  }
  {
    Fixture f;
    assert(f.engine.enter_custom());
    f.identify(); f.tick();
    assert(f.last().group == 1 && f.last().command == 8);
    f.reply({2}); f.tick();
    assert(f.last().group == 2 && f.last().payload == std::vector<uint8_t>{8});
    const auto n = f.link.writes.size();
    f.engine.on_link_lost(f.now);
    assert(!f.engine.refresh());
    f.tick();
    assert(f.link.writes.size() == n && f.link.closes == 1);
  }
  {
    Fixture f;
    assert(f.engine.enter_custom());
    f.identify(); f.tick();
    assert(f.last().group == 1 && f.last().command == 8);
    f.reply({9}); f.tick();
    assert(f.link.writes.size() == 6 && f.link.closes == 1);
  }
  {
    Fixture f;
    assert(f.engine.set_scalar(Setting::power, 1));
    f.identify(); f.tick(); f.reply({1}); f.tick(); f.reply({1});
    assert(f.engine.snapshot().get(Setting::power) == 1 && !f.engine.power_ack_only());
    f.now += 11000; f.tick(); f.tick();
    assert(f.engine.idle());
    assert(f.engine.set_scalar(Setting::volume, 20));
    f.identify();
    assert(f.engine.snapshot().has(Setting::power));
    f.tick(); f.reply({20}); f.tick(); f.reply({20});
    assert(f.engine.snapshot().get(Setting::power) == 1);
  }
  {
    Fixture f;
    assert(f.engine.set_scalar(Setting::power, 0));
    f.identify(); f.tick(); f.reply({0});
    assert(f.engine.power_ack_only() && f.engine.snapshot().has(Setting::power));
    assert(f.engine.snapshot().get(Setting::power) == 0 && f.engine.applied() == 0);
    f.engine.on_link_lost(f.now); f.tick();
    assert(f.engine.idle() && f.engine.power_ack_only());
    assert(f.engine.poll()); f.identify(); f.tick();
    assert(f.last().group == 1 && f.last().command == 0x0d);
    f.reply({0}); f.tick();
    assert(f.engine.idle() && !f.engine.power_ack_only() && f.engine.applied() == 0);
  }
  {
    Fixture f;
    assert(f.engine.set_scalar(Setting::power, 0));
    f.identify(); f.tick(); f.reply({0}); f.tick(); f.reply({1}); f.tick();
    assert(!f.engine.power_ack_only() && f.engine.snapshot().get(Setting::power) == 1);
    assert(f.engine.applied() == 0);
  }
  {
    Fixture f;
    assert(f.engine.poll()); f.identify(); f.tick();
    assert(f.last().command == 0x0d); f.reply({0}); f.tick();
    assert(f.engine.idle() && f.link.writes.size() == 6);
    for (const auto &frame : f.link.writes) assert(frame.group != 2);
    assert(f.engine.set_scalar(Setting::volume, 12));
    f.identify(false); f.tick();
    assert(!f.engine.snapshot().has(Setting::power));
  }
  {
    Fixture f;
    assert(f.engine.poll()); f.identify(); f.tick();
    assert(f.last().command == 0x0d); f.reply({1});
    const std::vector<std::vector<uint8_t>> values{{20},{1},{2},{2},{1},{3},{0},{2}};
    for (const auto &v : values) { f.tick(); f.reply(v); }
    f.tick();
    assert(f.engine.idle() && f.engine.snapshot().known == 0x1ff);
    assert(f.engine.snapshot().get(Setting::power) == 1);
    assert(f.link.writes.size() == 14);
    for (const auto &frame : f.link.writes) assert(frame.group != 2);
    assert(f.engine.poll());
    f.tick(); f.now += 8100; f.tick(); f.tick();
    assert(f.engine.idle() && f.link.connects == 2);
    assert(f.engine.snapshot().get(Setting::power) == 1);
  }
  {
    Fixture f;
    assert(f.engine.set_scalar(Setting::power, 1));
    f.identify(); f.tick(); f.reply({1}); f.tick(); f.reply({1});
    f.now += 11000; f.tick(); f.tick();
    assert(f.engine.set_scalar(Setting::power, 0)); f.identify(); f.tick();
    f.engine.on_link_lost(f.now); f.tick();
    assert(!f.engine.snapshot().has(Setting::power) && !f.engine.power_ack_only());
    assert(f.engine.applied() == 0);
  }
  {
    Fixture f;
    assert(f.engine.set_scalar(Setting::volume, 12)); f.identify(); f.tick();
    f.reply({12}); f.tick(); f.reply({12});
    f.now += 11000; f.tick(); f.tick();
    assert(f.engine.applied() == 1 && f.engine.poll());
    f.identify(); f.tick(); f.reply({0}); f.tick();
    assert(f.engine.idle() && f.engine.applied() == 1);
    assert(f.engine.verified_writes().get(Setting::volume) == 12);
    assert(f.engine.power_observed());
  }
  {
    Fixture f;
    assert(f.engine.capture_fresh() && f.engine.capture_running());
    assert(!f.engine.set_scalar(Setting::volume,29));
    f.identify();
    const uint8_t fresh_values[]{1,2};
    const uint8_t gets[]{13,8};
    for (unsigned i=0;i<2;i++) {
      f.tick(); assert(f.last().group==1 && f.last().command==gets[i]); f.reply({fresh_values[i]});
    }
    Preset saved;
    assert(!f.engine.capture_running() && f.engine.take_capture(saved));
    f.tick();
    assert(f.engine.idle() && f.link.closes==1);
    assert(saved.version==1 && saved.known==16 && saved.values[1]==0 && saved.values[4]==2);
    const StoredPreset previous_format{1,0,0xfa,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,17,0,2,2,1,4,0,3,0};
    assert(pack_preset(saved)!=previous_format && pack_preset(unpack_preset(previous_format))==previous_format);
    auto legacy_eq=unpack_preset(previous_format);
    legacy_eq.known&=~16U;
    legacy_eq.profile=7;
    legacy_eq.gain[0]=-15;
    const std::array<StoredPreset,3> slots{previous_format,pack_preset(legacy_eq),pack_preset(saved)};
    for (unsigned slot=0;slot<slots.size();++slot) {
      Fixture after_restart;
      const auto decoded=unpack_preset(slots[slot]);
      assert(after_restart.link.writes.empty()&&after_restart.engine.recall(decoded));
      after_restart.identify();
      after_restart.observe_preserved();
      std::vector<uint8_t> expected{2};
      if(decoded.profile) {
        std::vector<uint8_t> previous;
        assert(encode_a30_eq({7,{}},previous)&&encode_a30_eq({7,decoded.gain},expected));
        after_restart.tick(); after_restart.reply(previous);
      } else { after_restart.tick(); after_restart.reply({1}); }
      after_restart.tick(); assert(after_restart.last().group==2&&after_restart.last().payload==expected);
      after_restart.reply(expected);
      after_restart.tick(); assert(after_restart.last().group==1); after_restart.reply(expected);
      after_restart.tick(); assert(after_restart.last().group==1); after_restart.reply(expected);
      after_restart.observe_preserved(slot==0); // DSP may change volume itself
      if (slot==0) {
        after_restart.tick();
        assert(after_restart.last().group==2 && after_restart.last().command==0x03 &&
               after_restart.last().payload==std::vector<uint8_t>{17});
        after_restart.reply({17}); after_restart.tick(); after_restart.reply({17});
        after_restart.tick(); after_restart.reply(expected); after_restart.observe_preserved();
        assert(after_restart.engine.applied()==2);
      } else after_restart.only_eq_writes(1);
      assert(after_restart.engine.preset_side_effects()==0);
      assert(std::string(after_restart.engine.preset_status())==(slot==0?
          "EQ or sound mode verified; live volume/brightness restored":"EQ or sound mode verified; other settings unchanged"));
    }
    auto unsupported=saved;unsupported.surround_reserved=1;
    Fixture after_restart;
    assert(!after_restart.engine.recall(unsupported));
    assert(std::string(after_restart.engine.preset_status()).find("unsupported")!=std::string::npos);
  }
  {
    Fixture f;
    Preset preset{};
    preset.version=1;preset.known=1U<<unsigned(Setting::volume);preset.values[1]=17;
    assert(!f.engine.recall(preset));
    preset.known|=1U<<unsigned(Setting::mode);
    preset.values[4]=9;
    assert(!f.engine.recall(preset));
    preset.values[4]=2;
    assert(f.engine.recall(preset));
    f.identify();f.observe_preserved();f.tick();f.reply({1});f.tick();f.reply({2});f.tick();f.reply({2});f.tick();
    assert(f.last().group==1);
    f.reply({1}); // later device change invalidates a successful earlier readback
    assert(std::string(f.engine.preset_status()).find("incomplete")!=std::string::npos);
  }
  {
    Fixture f;
    Preset preset{};
    preset.version=1;preset.known=16;preset.values[4]=2;
    assert(f.engine.recall(preset));f.identify();f.observe_preserved();
    f.tick();f.reply({1});f.tick();f.reply({2});f.tick();f.reply({2});f.tick();f.reply({2});f.tick();
    f.now+=2500;f.tick();
    assert(std::string(f.engine.preset_status()).find("not fully checked")!=std::string::npos);
    f.only_eq_writes(1);
  }
  {
    Fixture f;
    Preset preset{};
    preset.version=1;preset.known=16;preset.values[4]=2;
    assert(f.engine.recall(preset));f.identify();f.observe_preserved();
    f.tick();f.reply({2});f.tick();f.reply({2});f.observe_preserved();
    f.only_eq_writes(0);
    assert(f.engine.preset_side_effects()==0);
  }
  {
    Fixture f;
    Preset preset{};
    preset.version=1;preset.profile=7;
    assert(f.engine.recall(preset));f.identify();f.tick();f.reply({0});
    f.only_eq_writes(0);
    assert(std::string(f.engine.preset_status()).find("incomplete")!=std::string::npos);
  }
  {
    Fixture f;
    assert(f.engine.capture_fresh());
    f.identify();f.tick();f.reply({1});f.tick();
    f.now+=2500;f.tick();
    Preset unavailable;
    assert(!f.engine.capture_running()&&!f.engine.take_capture(unavailable));
    assert(std::string(f.engine.preset_status()).find("not saved")!=std::string::npos);
  }
  for (uint8_t mode : {4,5,6}) {
    Fixture f;
    assert(f.engine.set_scalar(Setting::mode,mode));
    f.identify(); f.tick();
    assert(f.last().group==2 && f.last().command==4 && f.last().payload==std::vector<uint8_t>{mode});
    f.reply({mode}); f.tick();
    assert(f.last().group==1 && f.last().command==8);
    f.reply({mode});
    assert(f.engine.applied()==1 && f.engine.snapshot().get(Setting::mode)==mode);
    assert(f.engine.capture().values[4]==mode);
  }
  // Night may change volume and brightness itself. Restore live baseline,
  // never old scalar values embedded in a legacy preset.
  for (unsigned scenario=0;scenario<4;++scenario) {
    Fixture f;
    Preset preset{};
    preset.version=1; preset.known=16|2|64; preset.values[4]=5;
    preset.values[1]=35; preset.values[6]=0;
    assert(f.engine.recall(preset)); f.identify(); f.observe_preserved();
    f.tick(); f.reply({2}); f.tick(); f.reply({5}); f.tick(); f.reply({5}); f.tick(); f.reply({5});
    f.observe_preserved(true,true,scenario==3);
    if (scenario==3) {
      f.only_eq_writes(1);
      assert(f.engine.preset_side_effects()==(2|64|8));
      continue; // unrelated source change: do not send compensating writes
    }
    f.tick();
    assert(f.last().group==2 && f.last().command==0x03 && f.last().payload==std::vector<uint8_t>{17});
    if (scenario==1) {
      const auto n=f.link.writes.size();
      f.engine.on_link_lost(f.now); f.tick(); f.now+=20000; f.tick();
      assert(f.link.writes.size()==n);
      assert(std::string(f.engine.preset_status()).find("incomplete")!=std::string::npos);
      continue;
    }
    f.reply({17}); f.tick(); assert(f.last().group==1 && f.last().command==7); f.reply({17});
    f.tick(); assert(f.last().group==2 && f.last().command==0x0c && f.last().payload==std::vector<uint8_t>{4});
    f.reply({4}); f.tick(); assert(f.last().group==1 && f.last().command==0x0f); f.reply({4});
    f.tick(); assert(f.last().group==1 && f.last().command==8); f.reply({5});
    f.observe_preserved(scenario==2,scenario==2);
    assert(f.engine.applied()==3);
    assert(f.engine.preset_side_effects()==(scenario==2?(2|64):0));
    const auto n=f.link.writes.size();
    f.tick(); f.now+=20000; f.tick(); f.tick();
    assert(f.link.writes.size()==n); // no repeated compensation
    assert(std::string(f.engine.preset_status())==(scenario==2?
        "EQ or sound mode verified; soundbar changed other settings":
        "EQ or sound mode verified; live volume/brightness restored"));
  }
  // All six factory modes use exactly the same direct Custom 08 selector
  // and preset path. No intermediate factory mode SET is permitted.
  for (uint8_t mode : {1,2,3,4,5,6}) {
    for (bool recall : {false,true}) {
      Fixture f;
      Preset preset{}; preset.version=1; preset.profile=8; preset.gain[0]=15;
      std::vector<uint8_t> flat,target;
      assert(encode_a30_eq({8,{}},flat) && encode_a30_eq({8,preset.gain},target));
      assert(recall ? f.engine.recall(preset) : f.engine.enter_custom());
      f.identify(); if (recall) f.observe_preserved();
      f.tick(); assert(f.last().group==1 && f.last().command==8); f.reply({mode});
      f.tick(); assert(f.last().group==2 && f.last().command==4 && f.last().payload==std::vector<uint8_t>{8});
      f.reply(flat); f.tick(); assert(f.last().group==1 && f.last().command==8); f.reply(flat);
      if (recall) {
        f.tick(); assert(f.last().group==2 && f.last().command==4 && f.last().payload==target);
        f.reply(target); f.tick(); f.reply(target); f.tick(); f.reply(target);
        f.observe_preserved(); f.only_eq_writes(2);
        assert(f.engine.snapshot().eq.gain==preset.gain && f.engine.preset_side_effects()==0);
      } else f.only_eq_writes(1);
      assert(f.engine.snapshot().eq_known && f.engine.snapshot().eq.profile==8 && f.engine.applied()==1);
    }
    // Factory preset needs no intermediate Music or Custom selector.
    Fixture f; Preset preset{}; preset.version=1; preset.known=16; preset.values[4]=1;
    assert(f.engine.recall(preset)); f.identify(); f.observe_preserved();
    f.tick(); f.reply({mode}); f.tick();
    if (mode==1) {
      // Already on target: only independent verification, no redundant SET.
      assert(f.last().group==1 && f.last().command==8);
      f.reply({1}); f.observe_preserved(); f.only_eq_writes(0);
    } else {
      assert(f.last().group==2 && f.last().command==4 && f.last().payload==std::vector<uint8_t>{1});
      f.reply({1}); f.tick(); f.reply({1}); f.tick(); f.reply({1}); f.observe_preserved();
      f.only_eq_writes(1);
    }
    assert(f.engine.snapshot().get(Setting::mode)==1 && f.engine.preset_side_effects()==0);
  }
  for (uint8_t mode : {4,5,6}) {
    for (bool recall : {false,true}) {
      for (unsigned failure=0;failure<3;++failure) {
        Fixture f; Preset preset{}; preset.version=1; preset.profile=8; preset.gain[0]=15;
        assert(recall ? f.engine.recall(preset) : f.engine.enter_custom());
        f.identify(); if (recall) f.observe_preserved();
        f.tick(); f.reply({mode}); f.tick();
        assert(f.last().group==2 && f.last().command==4 && f.last().payload==std::vector<uint8_t>{8});
        if (failure==0) f.reply({4}); // wrong ACK
        else {
          f.reply({8}); f.tick();
          if (failure==1) f.reply({mode}); // wrong independent readback
          else { f.now+=2500; f.tick(); } // missing readback
        }
        f.tick(); f.only_eq_writes(1);
        const auto n=f.link.writes.size(); f.now+=20000; f.tick(); assert(f.link.writes.size()==n);
        assert(f.engine.applied()==0);
      }
    }
  }
  // An in-flight background GET is allowed to finish, then recall gets a
  // fresh baseline; a pending write is never replaced by another request.
  {
    Fixture f; assert(f.engine.poll()); f.identify(); f.tick();
    assert(f.last().group==1 && f.last().command==0x0d);
    Preset preset{}; preset.version=1; preset.known=16; preset.values[4]=2;
    assert(f.engine.recall(preset)); f.reply({1}); f.observe_preserved();
    f.tick(); f.reply({6}); f.tick(); assert(f.last().payload==std::vector<uint8_t>{2});
    f.reply({2}); f.tick(); f.reply({2}); f.tick(); f.reply({2}); f.observe_preserved();
    f.only_eq_writes(1);
  }
  {
    Fixture f; assert(f.engine.set_scalar(Setting::mode,4)); f.identify(); f.tick();
    Preset preset{}; preset.version=1; preset.known=16; preset.values[4]=2;
    assert(!f.engine.recall(preset)); f.reply({4}); f.tick(); f.reply({4});
    f.only_eq_writes(1);
  }
  std::cout << "Engine scenarios PASS: legacy controls, ACK-only power, polling/reconnect, preset read-before-save, 34-byte compatibility, verified restore and incomplete capture\n";
}
