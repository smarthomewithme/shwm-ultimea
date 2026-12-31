#pragma once
#include "codec.h"
#include "handshake.h"
#include "preset.h"
#include "profile.h"
#include "addons.h"
#include "readonly_profiles.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <string>

namespace shwm::ultimea {

struct ProbeResult {
  unsigned sequence{0};
  std::string model;
  int firmware{-1}, protocol{-1};
  std::vector<uint8_t> capabilities;
  std::array<std::vector<uint8_t>,9> values;
  bool qualified{false};
  bool valid{false};
};

struct Snapshot {
  std::array<uint8_t, 9> values{};
  uint16_t known{0};
  bool eq_known{false};
  A30EqCurve eq{};
  bool has(Setting f) const { return (known & (1U << unsigned(f))) != 0; }
  unsigned get(Setting f) const { return values[unsigned(f)]; }
};

class Link {
 public:
  virtual ~Link() = default;
  virtual void connect() = 0;
  virtual void disconnect() = 0;
  virtual bool can_send() const = 0;
  virtual bool send(const std::vector<uint8_t> &bytes) = 0;
};

class Engine {
 public:
  explicit Engine(Link &link) : link_(link) {}
  const Snapshot &snapshot() const { return state_; }
  const Capabilities &capabilities() const { return caps_; }
  const char *status() const { return status_; }
  const char *preset_status() const { return preset_status_; }
  uint16_t preset_side_effects() const { return recall_changes_; }
  bool snapshot_current() const {
    return observation_valid_ && now_ - observed_at_ <= observation_max_age_;
  }
  void set_observation_max_age(uint32_t value) { observation_max_age_ = value; }
  unsigned applied() const { return applied_; }
  const ProbeResult &probe_result() const { return probe_result_; }
  const Bytes& addon_state(Extension kind) const { return addon_state_[unsigned(kind)]; }
  bool set_addon(Extension kind,unsigned index,int value) {
    if(!idle()||!supports_extension(last_profile_,kind))return false;
    queue_.push_back({Action::ext_guard,Setting::power});
    Item item{Action::addon_set,Setting::mode,value};
    item.extension=kind;item.index=index;
    queue_.push_back(item);
    return true;
  }
  void append_addon_reads() {
    if(!last_profile_)return;
    for(unsigned i=0;i<extension_wire.size();i++) {
      const auto kind=Extension(i);
      if(!supports_extension(last_profile_,kind)||!extension_wire[i].get)continue;
      Item item{Action::addon_poll,Setting::mode};item.extension=kind;queue_.push_back(item);
    }
  }
  bool probe() {
    if (!idle()) return false;
    probe_work_={};probe_readonly_=nullptr;
    probe_result_.valid=false;
    for (auto field : {Setting::power, Setting::volume, Setting::source, Setting::mode})
      queue_.push_back({Action::probe,field});
    return true;
  }
  const Snapshot &verified_writes() const { return verified_; }
  bool ready() const { return stage_ == Stage::ready; }
  unsigned identity_checks() const { return identity_checks_; }
  const ControlProfile *active_profile() const { return active_profile_; }
  const ControlProfile *last_profile() const { return last_profile_; }
  // Cached observations and an unconsumed capture belong to the old target.
  // The persistent preset layout and identity counter are intentionally unchanged.
  bool invalidate_target() {
    if (!idle()) return false;
    state_={}; verified_={}; capture_state_={}; caps_={}; addon_state_={};
    probe_result_.valid=false; probe_work_={};
    active_profile_=nullptr; last_profile_=nullptr; matched_model_=nullptr; raw_model_.clear(); protocol_=-1;
    observation_valid_=power_ack_only_=power_observed_=capture_ready_=false;
    applied_=0;
    status_="target changed; awaiting identity";
    preset_status_="No preset operation";
    return true;
  }
  bool idle() const { return stage_ == Stage::off && queue_.empty(); }
  bool power_ack_only() const { return power_ack_only_; }
  bool power_observed() const { return power_observed_; }
  uint32_t power_observed_at() const { return power_observed_at_; }
  bool poll() {
    if (!idle()) return false;
    for (unsigned i = 0; i < commands.size(); ++i) if(!last_profile_||last_profile_->reads(Setting(i)))queue_.push_back({Action::poll, Setting(i)});
    append_addon_reads();return true;
  }
  void set_idle(uint32_t ms) { idle_ms_ = ms; }

  bool refresh() {
    if (probing() || (last_profile_&&!last_profile_->a30_eq&&!idle()) || capturing_ || recalling_ || stage_ == Stage::closing || queue_.size() + commands.size() > max_queue) return false;
    for (unsigned i = 0; i < commands.size(); ++i) if(!last_profile_||last_profile_->reads(Setting(i)))queue_.push_back({Action::read, Setting(i)});
    append_addon_reads();return true;
  }
  bool set_scalar(Setting f, unsigned value) {
    if(last_profile_&&!last_profile_->a30_eq) {
      if(!idle()||!last_profile_->allows(f,value)||(f==Setting::volume&&last_profile_->relative_volume))return false;
      queue_.push_back({Action::ext_guard,Setting::power});
      queue_.push_back({Action::ext_set,f,static_cast<int>(value)});
      return true;
    }
    return allowed(f, value) && enqueue({Action::set, f, static_cast<int>(value)});
  }
  bool step_volume(int direction) {
    if(!idle()||!last_profile_||(direction!=1&&direction!=-1)||!last_profile_->wire[unsigned(Setting::volume)].set)return false;
    queue_.push_back({Action::ext_guard,Setting::power});
    queue_.push_back({Action::ext_step,Setting::volume,direction});
    return true;
  }
  bool enter_custom() { return (!last_profile_||last_profile_->a30_eq)&&enqueue({Action::custom, Setting::mode}); }
  // Bits follow a30_frequencies. A masked edit starts from a fresh readback.
  bool edit_eq(uint16_t mask, int16_t raw) {
    return (!last_profile_||last_profile_->a30_eq) && mask && mask <= 0x3ff && raw >= -60 && raw <= 60 && raw % 5 == 0 &&
           enqueue({Action::eq_edit, Setting::mode, raw, mask});
  }
  bool capture_fresh() {
    if ((last_profile_&&!last_profile_->a30_eq) || capture_ready_ || !queue_.empty() || (stage_ != Stage::ready && stage_ != Stage::off)) return false;
    capture_state_={};
    capturing_=true;
    preset_status_="Reading soundbar before saving";
    for (auto field : {Setting::power, Setting::mode})
      queue_.push_back({Action::capture,field});
    return true;
  }

  bool capture_running() const { return capturing_; }
  bool take_capture(Preset &preset) {
    if (!capture_ready_) return false;
    capture_ready_=false;
    preset=make_preset(capture_state_);
    if (!preset.version) preset_status_="Preset not saved; no verified sound mode or EQ";
    return preset.version!=0;
  }

  Preset capture() const { return make_preset(state_); }

 private:
  static Preset make_preset(const Snapshot &snapshot) {
    Preset p{};

    if (snapshot.eq_known) {
      if (valid_curve(snapshot.eq)) {
        p.gain = snapshot.eq.gain;
        p.profile = snapshot.eq.profile;
      }
    } else if (snapshot.has(Setting::mode) && allowed(Setting::mode, snapshot.get(Setting::mode))) {
      p.known = mode_bit;
      p.values[unsigned(Setting::mode)] = snapshot.get(Setting::mode);
    }
    p.version = p.known || p.profile ? 1 : 0;
    return p;
  }
 public:
  bool recall(const Preset &preset) {
    const bool poll_only=!queue_.empty() && std::all_of(queue_.begin(),queue_.end(),
        [](const Item &item){return item.action==Action::poll;});
    if ((last_profile_&&!last_profile_->a30_eq) || capture_ready_ || capturing_ || recalling_ || (!queue_.empty() && !poll_only) ||
        (stage_ != Stage::ready && stage_ != Stage::off)) {
      if (!recalling_ && !capturing_) preset_status_="Preset busy; try when soundbar is idle";
      return false;
    }
    recall_changes_=0;
    recall_compensating_=false;
    if (preset.surround_reserved) { preset_status_="Surround in this preset is unsupported"; return false; }
    // The persistent v1 layout is unchanged. Legacy scalar values are never
    // converted into write actions, even when present in every saved slot.
    const bool has_mode=(preset.known&mode_bit)!=0;
    const auto mode=preset.values[unsigned(Setting::mode)];
    if (preset.version!=1 || (preset.known&~0x1ffU) ||
        (preset.profile ? has_mode || !valid_curve({preset.profile,preset.gain})
                        : !has_mode || !allowed(Setting::mode,mode))) {
      preset_status_="Preset not restored; no valid EQ or verified sound mode";
      return false;
    }
    // A user recall takes priority over background reads. Never replace the
    // in-flight item; complete its response before reading a fresh baseline.
    if (poll_only) {
      if (stage_==Stage::ready && pending_) queue_.erase(queue_.begin()+1,queue_.end());
      else queue_.clear();
    }
    for (unsigned i=0;i<commands.size();++i)
      if (i!=unsigned(Setting::mode)) queue_.push_back({Action::observe_before,Setting(i)});
    queue_.push_back({Action::eq_preset,Setting::mode,mode,0,{preset.profile,preset.gain}});
    queue_.push_back({Action::verify_recall,Setting::mode});
    for (unsigned i=0;i<commands.size();++i)
      if (i!=unsigned(Setting::mode)) queue_.push_back({Action::observe_after,Setting(i)});
    expected_mode_=mode;
    expected_curve_={preset.profile,preset.gain};
    recall_before_={};
    recall_target_verified_=false;
    recalling_=true;
    preset_status_="Restoring EQ or sound mode; waiting for readback";
    return true;
  }

  void on_link_ready() {
    if (stage_ == Stage::connecting) { stage_ = Stage::hello; pending_ = false; received_ = 0; }
  }
  void on_link_lost(uint32_t now) {
    received_ = 0;
    if (stage_ == Stage::off || stage_ == Stage::backoff || stage_ == Stage::closing) return;
    if (unconfirmed_) { abort("write uncertain; refresh before retry"); return; }
    restart(now);
  }
  void on_write_error() { if (pending_) abort(wrote_ ? "GATT write uncertain" : "GATT request failed"); }

  void receive(const uint8_t *data, std::size_t size) {
    for (std::size_t i = 0; i < size; ++i) {
      const auto b = data[i];
      if (!received_ && b != 0xbb) continue;
      buffer_[received_++] = b;
      if (received_ < 3) continue;
      const auto frame_size = 6U + buffer_[1] + (unsigned(buffer_[2]) << 8);
      if (frame_size > buffer_.size()) { received_ = 0; continue; }
      if (received_ != frame_size) continue;
      Frame frame{};
      const auto err = decode(buffer_.data(), received_, frame);
      received_ = 0;
      if (err == DecodeError::none && pending_ && frame.group == expected_group_ && frame.command == expected_command_) {
        pending_ = false;
        // Historical owner tests let DSP settings settle before GET verification.
        next_send_ = now_ + (frame.group == 2 ? 200U : 60U);
        accept(frame);
      }
    }
  }

  void tick(uint32_t now) {
    now_ = now;
    if (stage_ == Stage::closing) { active_profile_=nullptr; link_.disconnect(); stage_ = Stage::off; return; }
    if (stage_ == Stage::off) {
      if (!queue_.empty()) {
        caps_ = {};
        if (queue_.front().action != Action::poll) { verified_ = {}; applied_ = 0; }
        wrote_ = false; unconfirmed_ = false; tries_ = 0;
        start(now);
      }
      return;
    }
    if (stage_ == Stage::backoff) { if (reached(now, deadline_)) start(now); return; }
    if (stage_ == Stage::connecting) { if (reached(now, deadline_)) restart(now); return; }
    if (pending_) {
      if (reached(now, deadline_)) {
        if (stage_==Stage::ready && probing() && queue_.front().field!=Setting::power) {
          pending_=false;
          next_send_=now+60U;
          finish_probe();
        } else if(stage_==Stage::ready&&!queue_.empty()&&queue_.front().action==Action::addon_poll) {
          addon_state_[unsigned(queue_.front().extension)].clear();pending_=false;next_send_=now+60U;finish(false);
        } else if(stage_==Stage::ready&&!queue_.empty()&&queue_.front().action==Action::addon_set&&phase_==Phase::ext_write&&queue_.front().extension==Extension::xupmix){
          pending_=false;phase_=Phase::readback;next_send_=now+60U;
        } else if(stage_==Stage::ready&&!queue_.empty()&&queue_.front().action==Action::addon_set&&phase_==Phase::ext_write&&queue_.front().extension==Extension::playback&&(target_==Bytes{3}||target_==Bytes{4})){
          pending_=false;unconfirmed_=false;finish(false);status_="Playback dispatched; no BLE playback-state acknowledgment";
        } else abort(wrote_ ? "write/readback timeout; result uncertain" : "response timeout");
      }
      return;
    }
    if (stage_ == Stage::ready && queue_.empty()) {
      if (now - last_activity_ >= idle_ms_) { stage_ = Stage::closing; status_ = "idle"; }
      return;
    }
    if (!reached(now, next_send_)) return;
    if (!link_.can_send()) {
      if (now - last_activity_ > 3500) abort("GATT busy or MTU unavailable");
      return;
    }
    received_ = 0;
    if (stage_ == Stage::model) send(now, 1, 2);
    else if (stage_ == Stage::firmware) send(now, 1, 5);
    else if (stage_ == Stage::protocol) send(now, 1, 1);
    else if (stage_ == Stage::hello) send(now, 0, 1, {0xaa, 0xad});
    else if (stage_ == Stage::capabilities) send(now, 0, 0);
    else {
      auto &item = queue_.front();
      if (item.action==Action::probe) {
        send(now,1,item.field==Setting::wait&&probe_readonly_?probe_readonly_->standby_get:commands[unsigned(item.field)].get);
        return;
      }
      if (!active_profile_) return abort("control profile not qualified", true);
      if(item.action==Action::addon_poll||item.action==Action::addon_set) {
        if(!supports_extension(active_profile_,item.extension))return abort("advanced feature not qualified",true);
        const auto w=extension_wire[unsigned(item.extension)];
        if(item.action==Action::addon_poll){send(now,1,w.get);return;}
        if(phase_==Phase::initial){phase_=Phase::ext_baseline;send(now,1,item.extension==Extension::playback?6:w.get);}
        else if(phase_==Phase::ext_write)send(now,2,w.set,target_);
        else if(phase_==Phase::addon_query||phase_==Phase::addon_verify)send(now,2,w.set,{curve_selector_});
        else send(now,1,w.get);
        return;
      }
      const auto cmd = active_profile_->wire[unsigned(item.field)];
      if(item.action==Action::ext_guard) { send(now,1,cmd.get); return; }
      if(item.action==Action::ext_set||item.action==Action::ext_step) {
        if(phase_==Phase::initial){phase_=Phase::ext_baseline;send(now,1,cmd.get);}
        else if(phase_==Phase::ext_write)send(now,2,cmd.set,target_);
        else send(now,1,cmd.get);
        return;
      }
      if(!active_profile_->a30_eq&&item.action!=Action::read&&item.action!=Action::poll)
        return abort("legacy write refused for external profile",true);
      if(!cmd.get){finish(false);return;}
      if (phase_ == Phase::readback || phase_ == Phase::verify_preset_profile ||
          item.action == Action::read || item.action == Action::poll || item.action == Action::capture ||
          item.action == Action::verify_recall || item.action == Action::observe_before ||
          item.action == Action::observe_after) {
        send(now, 1, cmd.get);
        return;
      }
      if (item.action == Action::custom) {
        if (phase_ == Phase::write_eq) send(now, 2, cmd.set, target_);
        else { phase_ = Phase::prepare_eq; send(now, 1, cmd.get); }
      }
      else if (item.action == Action::set) { target_ = {static_cast<uint8_t>(item.value)}; send(now, 2, cmd.set, target_); }
      else if (phase_ == Phase::select_preset_profile) send(now, 2, cmd.set, target_);
      else if (phase_ == Phase::write_eq) send(now, 2, cmd.set, target_);
      else {
        phase_ = Phase::prepare_eq;
        send(now, 1, cmd.get);
      }
    }
  }

 private:
  enum class Stage { off, connecting, backoff, model, firmware, protocol, hello, capabilities, ready, closing };
  enum class Action { probe, addon_poll, addon_set, ext_guard, ext_set, ext_step, read, poll, capture, observe_before, observe_after, verify_recall, set, custom, eq_edit, eq_preset };
  enum class Phase { initial, ext_baseline, ext_write, addon_query, addon_verify, prepare_eq, select_preset_profile, verify_preset_profile, write_eq, readback };
  struct Item { Action action; Setting field; int value{0}; uint16_t mask{0}; A30EqCurve curve{}; Extension extension{Extension::count}; unsigned index{0}; };
  static constexpr std::size_t max_queue = 24;
  static constexpr uint16_t mode_bit=1U<<unsigned(Setting::mode);
  bool probing() const { return !queue_.empty() && queue_.front().action==Action::probe; }
  bool enqueue(Item item) {
    if (probing() || capturing_ || recalling_ || queue_.size() >= max_queue || stage_ == Stage::closing) return false;
    queue_.push_back(item);
    return true;
  }
  static bool reached(uint32_t now, uint32_t due) { return static_cast<int32_t>(now - due) >= 0; }
  void start(uint32_t now) {
    ++tries_;
    active_profile_=nullptr; matched_model_=nullptr; raw_model_.clear(); protocol_=-1;
    stage_ = Stage::connecting;
    last_activity_ = next_send_ = now;
    deadline_ = now + 8000;
    status_ = "connecting";
    link_.connect();
  }
  void restart(uint32_t now) {
    if (stage_ == Stage::ready) { abort("connection lost"); return; }
    pending_ = false;
    const bool background_only = !queue_.empty() && std::all_of(queue_.begin(), queue_.end(),
        [](const Item &item) { return item.action == Action::poll; });
    if (tries_ >= (background_only ? 1U : 3U)) { abort("BLE busy or unavailable"); return; }
    stage_ = Stage::backoff;
    link_.disconnect();
    deadline_ = now + 700 * tries_;
    status_ = "BLE backoff";
  }
  void abort(const char *reason, bool invalidate_identity = false) {
    status_ = reason;
    observation_valid_=false;
    if (capturing_) { capturing_=false; preset_status_="Preset not saved; fresh read incomplete"; }
    if (recalling_) {
      recalling_=false;
      preset_status_=recall_target_verified_ ? "EQ or sound mode verified; other settings not fully checked"
          : "Preset incomplete; inspect readback before retry";
    }
    if (invalidate_identity) {
      last_profile_=nullptr;
      state_ = {}; power_ack_only_ = false; power_observed_ = false;
    } else if (unconfirmed_ && !queue_.empty()) {
      if(queue_.front().action==Action::addon_set) addon_state_[unsigned(queue_.front().extension)].clear();
      const auto field = queue_.front().field;
      if (field == Setting::power) {
        // A matched power ACK is useful but is not independent verification.
        // Without an ACK invalidate power; never invent a transition.
        status_ = pending_power_ack_ ? "Power ACK; readback unavailable" : "Power write uncertain; refresh";
        if (!pending_power_ack_) {
          state_.known &= ~(1U << unsigned(Setting::power));
          power_ack_only_ = false;
          power_observed_ = false;
        }
      } else {
        state_.known &= ~(1U << unsigned(field));
        if (field == Setting::mode) state_.eq_known = false;
      }
    }
    unconfirmed_ = false;
    pending_power_ack_ = false;
    caps_ = {};
    active_profile_=nullptr; matched_model_=nullptr; raw_model_.clear(); protocol_=-1;
    pending_ = false;
    queue_.clear();
    phase_ = Phase::initial;
    stage_ = Stage::closing;
  }
  void send(uint32_t now, uint8_t group, uint8_t command, const std::vector<uint8_t> &payload = {}) {
    if (group==2 && (stage_!=Stage::ready || queue_.empty() || !active_profile_ ||
        (queue_.front().action==Action::addon_set ?
           !(permits_addon_wire(active_profile_,queue_.front().extension,command,payload) ||
               ((phase_==Phase::addon_query||phase_==Phase::addon_verify)&&command==4&&payload==Bytes{curve_selector_}&&
                supports_extension(active_profile_,queue_.front().extension)&&
                ((queue_.front().extension==Extension::custom_eq&&curve_selector_==7)||(queue_.front().extension==Extension::style&&curve_selector_==8)))) :
           !active_profile_->permits_write(queue_.front().field,command,payload))))
      return abort("SET refused by active model profile", true);
    std::vector<uint8_t> wire;
    encode({Direction::request, group, command, payload}, wire);
    expected_group_ = group;
    expected_command_ = command;
    deadline_ = now + (active_profile_&&!active_profile_->a30_eq?3200U:2000U);
    last_activity_ = now;
    pending_ = true;
    wrote_ |= group == 2;
    unconfirmed_ |= group == 2;
    if (group == 2) { pending_power_ack_=false; observation_valid_=false; }
    if (!link_.send(wire)) abort(group == 2 ? "SET failed; result uncertain" : "GATT request rejected");
  }
  // A factory mode can change live volume or display brightness itself. Restore
  // only freshly observed values, never the corresponding values in a v1 slot.
  // One bounded attempt, only after complete observation and target verification.
  bool compensate_recall() {
    constexpr uint16_t restorable=(1U<<unsigned(Setting::volume))|(1U<<unsigned(Setting::brightness));
    if (recall_compensating_ || !recall_target_verified_ || !recall_changes_ ||
        (recall_changes_ & ~restorable)) return false;
    for (auto field : {Setting::volume, Setting::brightness}) {
      const auto i=unsigned(field);
      if ((recall_changes_ & (1U<<i)) && !allowed(field,recall_before_[i])) return false;
    }
    for (auto field : {Setting::volume, Setting::brightness}) {
      const auto i=unsigned(field);
      if (recall_changes_ & (1U<<i))
        queue_.push_back({Action::set,field,recall_before_[i]});
    }
    queue_.push_back({Action::verify_recall,Setting::mode});
    for (unsigned i=0;i<commands.size();++i)
      if (i!=unsigned(Setting::mode)) queue_.push_back({Action::observe_after,Setting(i)});
    recall_compensating_=true;
    recall_target_verified_=false;
    recall_changes_=0;
    status_="processing";
    preset_status_="Restoring live volume or brightness; waiting for readback";
    return true;
  }
  void finish(bool applied) {
    const auto action=queue_.front().action;
    if (applied) {
      ++applied_;
      const auto i = unsigned(queue_.front().field);
      verified_.known |= 1U << i;
      verified_.values[i] = state_.values[i];
      if (queue_.front().field == Setting::mode) {
        verified_.eq_known = state_.eq_known;
        verified_.eq = state_.eq;
      }
    }
    const bool stop_poll = queue_.front().action == Action::poll &&
                           queue_.front().field == Setting::power && state_.get(Setting::power) == 0;
    const bool polling = queue_.front().action == Action::poll || queue_.front().action == Action::addon_poll;
    queue_.pop_front();
    if (stop_poll) {
      while (!queue_.empty() && (queue_.front().action == Action::poll||queue_.front().action==Action::addon_poll)) queue_.pop_front();
      addon_state_={};
    }
    unconfirmed_ = false;
    pending_power_ack_ = false;
    phase_ = Phase::initial;
    status_ = queue_.empty() ? "verified" : "processing";
    if (queue_.empty()) {
      if (recalling_) {
        if (compensate_recall()) return;
        recalling_=false;
        preset_status_=recall_changes_ ? "EQ or sound mode verified; soundbar changed other settings"
          : recall_compensating_ ? "EQ or sound mode verified; live volume/brightness restored"
          : "EQ or sound mode verified; other settings unchanged";
      }
      if (action==Action::capture) { capturing_=false; capture_ready_=true; }
      if (polling || action==Action::read) {
        observation_valid_=!stop_poll;
        observed_at_=now_;
      }
    }
    // Background reads release BLE immediately; keep interactive idle timeout for user actions.
    if ((polling || action==Action::capture) && queue_.empty()) stage_ = Stage::closing;
  }
  void finish_probe() {
    queue_.pop_front();
    if(queue_.empty()) {
      probe_work_.sequence=probe_result_.sequence+1;
      probe_work_.valid=true;
      probe_result_=probe_work_;
      status_="read-only calibration complete";
      stage_=Stage::closing;
    }
  }
  bool update_state(const Frame &f, Setting field) {
    if(active_profile_&&!active_profile_->a30_eq) {
      if(field==Setting::mode) {
        if(f.payload.size()!=1) {
          A30EqCurve curve{};
          if(!decode_a30_eq(f,curve))return false;
        }
        state_.eq_known=false;
      } else if(f.payload.size()!=1)return false;
      if(field==Setting::power) {
        if(f.payload[0]>1)return false;
        power_ack_only_=false;power_observed_=true;power_observed_at_=now_;
      }
      state_.known|=1U<<unsigned(field);
      state_.values[unsigned(field)]=active_profile_->normalize(field,f.payload[0]);
      return true;
    }
    if (field == Setting::mode) {
      A30EqCurve curve{};
      if (decode_a30_eq(f, curve)) {
        state_.eq = curve;
        state_.eq_known = true;
      } else {
        if (f.payload.size() != 1 || f.payload[0] == 7 || f.payload[0] == 8) return false;
        state_.eq_known = false;
      }
    } else if (f.payload.size() != 1) return false;
    if (field == Setting::power) {
      if (f.payload[0] > 1) return false;
      power_ack_only_ = false;
      power_observed_ = true;
      power_observed_at_ = now_;
    }
    state_.known |= 1U << unsigned(field);
    state_.values[unsigned(field)] = f.payload[0];
    return true;
  }
  void accept(const Frame &f) {
    const auto &p = f.payload;
    const auto scalar = p.empty() || p.size() > 2 ? -1 : int(p[0]) + (p.size() == 2 ? 256 * p[1] : 0);
    if (stage_ == Stage::model) {
      if (probing()) {
        auto end=p.end();
        while(end!=p.begin() && *(end-1)==0) --end;
        if(end==p.begin() || end-p.begin()>40 || !std::all_of(p.begin(),end,[](uint8_t b){return b>=32 && b<=126;}))
          return abort("invalid model identity",true);
        probe_work_.model.assign(p.begin(),end);
        raw_model_=p;
        stage_=Stage::firmware;
        return;
      }
      if (std::none_of(model_records.begin(),model_records.end(),
          [&](const ModelRecord &record){ return model_matches(p,record.name); }))
        return abort("unrecognized model; use calibration", true);
      raw_model_=p;
      stage_ = Stage::firmware;
    } else if (stage_ == Stage::firmware) {
      matched_model_=resolve_model(raw_model_,scalar,protocol_);
      if (probing()) {
        if(scalar<0) return abort("invalid firmware identity",true);
        probe_work_.firmware=scalar;
        probe_work_.protocol=protocol_;
        stage_=Stage::capabilities;
        return;
      }
      if (!matched_model_)
        return abort("unsupported firmware or protocol; use calibration", true);
      if (!control_profile_for(matched_model_)) return abort("recognized model; calibration required", true);
      stage_ = Stage::capabilities;
    } else if (stage_ == Stage::protocol) {
      if (scalar != 1) return abort("unsupported protocol", true);
      protocol_=scalar;
      stage_ = Stage::model;
    } else if (stage_ == Stage::hello) {
      if (p.size() != 2 || p[1] != handshake[p[0]]) return abort("handshake refused", true);
      stage_ = Stage::protocol;
    } else if (stage_ == Stage::capabilities) {
      if (probing()) {
        if(p.empty() || p.size()>64) return abort("invalid probe capabilities",true);
        probe_work_.capabilities=p;
        probe_readonly_=readonly_for(matched_model_,p);
        if(probe_readonly_)for(unsigned i=0;i<commands.size();i++)if(probe_readonly_->mask&(1U<<i))queue_.push_back({Action::probe,Setting(i)});
        const auto *candidate=control_profile_for(matched_model_);
        probe_work_.qualified=candidate&&candidate->matches_caps(p);
        if(last_profile_!=candidate||!probe_work_.qualified){state_={};addon_state_={};observation_valid_=false;}
        last_profile_=probe_work_.qualified?candidate:nullptr;
        stage_=Stage::ready;
        status_="read-only calibration";
        return;
      }
      const auto *candidate=control_profile_for(matched_model_);
      if (!candidate||!candidate->matches_caps(p)||(last_profile_&&candidate!=last_profile_))
        return abort("capability baseline does not match qualified model", true);
      std::copy(p.begin(), p.end(), caps_.bytes.begin());
      caps_.length = p.size();
      active_profile_=candidate;
      last_profile_=candidate;
      if (!active_profile_) return abort("control profile not qualified", true);
      ++identity_checks_;
      stage_ = Stage::ready;
      status_ = "connected";
    } else if (stage_ == Stage::ready && !queue_.empty()) {
      const auto &item = queue_.front();
      if (item.action==Action::probe) {
        const auto field=item.field;
        unsigned index=field==Setting::power?0:field==Setting::volume?1:field==Setting::source?2:field==Setting::mode?3:field==Setting::mute?4:field==Setting::prompt?5:field==Setting::brightness?6:field==Setting::screen?7:8;
        if (((field==Setting::mode||field==Setting::wait) ? p.empty() || p.size()>64 : p.size()!=1) ||
            (field==Setting::power && p[0]>1)) {
          if(field==Setting::power)return abort("invalid probe power observation",true);
          finish_probe();
          return;
        }
        probe_work_.values[index]=p;
        if(field==Setting::power && p[0]==0) while(queue_.size()>1)queue_.pop_back();
        finish_probe();
        return;
      }
      if(item.action==Action::addon_poll||item.action==Action::addon_set) {
        const auto kind=item.extension;
        auto& current=addon_state_[unsigned(kind)];
        if(item.action==Action::addon_poll) {
          if(addon_valid(kind,p))current=p;
          else if(!( (kind==Extension::custom_eq||kind==Extension::style)&&p.size()==1&&current.size()==41&&p[0]==current[0] )) current.clear();
          finish(false);return;
        }
        if(f.group==2) {
          if(phase_==Phase::addon_query) {
            A30EqCurve curve{};
            if(!decode_profile(p,curve)||curve.profile!=curve_selector_||
               !prepare_addon(active_profile_,kind,p,item.index,item.value,target_))return abort("Selected curve could not be read");
            current=p;unconfirmed_=false;
            if(target_==p){finish(false);return;}
            phase_=Phase::ext_write;return;
          }
          if(phase_==Phase::addon_verify) {
            unconfirmed_=false;
            if(!addon_matches(kind,target_,p)){current.clear();return abort("Selected curve verification failed");}
            current=p;finish(false);++applied_;return;
          }
          if(kind==Extension::playback) {
            if(target_.size()!=1||p!=Bytes{2,target_[0]})return abort("Playback echo mismatch");
            unconfirmed_=false;finish(false);status_="Playback command acknowledged; state unobserved";return;
          }
          if(p!=target_)return abort("Advanced SET echo mismatch");
          phase_=Phase::readback;return;
        }
        if(phase_==Phase::ext_baseline) {
          if(kind==Extension::playback){
            if(p!=Bytes{2}||item.value<1||item.value>4)return abort("Playback requires Bluetooth input");
            target_={uint8_t(item.value)};
          } else {
            const bool d80=active_profile_->model==ModelProfile::poseidon_d80_boom||active_profile_->model==ModelProfile::poseidon_d80;
            if(d80&&p.size()==1&&((kind==Extension::custom_eq&&p[0]==7)||(kind==Extension::style&&p[0]==8))){
              curve_selector_=p[0];phase_=Phase::addon_query;return;
            }
            if(!prepare_addon(active_profile_,kind,p,item.index,item.value,target_))return abort("Advanced baseline or value not qualified");
            current=p;
            if(addon_matches(kind,target_,p)){finish(false);return;}
          }
          phase_=Phase::ext_write;return;
        }
        if(phase_==Phase::readback) {
          const bool d80=active_profile_->model==ModelProfile::poseidon_d80_boom||active_profile_->model==ModelProfile::poseidon_d80;
          if(d80&&target_.size()==41&&p.size()==1&&p[0]==target_[0]&&(kind==Extension::custom_eq||kind==Extension::style)){
            curve_selector_=p[0];phase_=Phase::addon_verify;return;
          }
          unconfirmed_=false;
          if(!addon_matches(kind,target_,p)){current.clear();return abort("Advanced independent readback mismatch");}
          current=p;finish(false);++applied_;return;
        }
        return abort("Advanced transaction state");
      }
      if(item.action==Action::ext_guard) {
        if(!update_state(f,Setting::power))return abort("invalid power baseline");
        if(p[0]==0&&queue_.size()>1&&queue_[1].field!=Setting::power)return abort("soundbar must be awake");
        finish(false);return;
      }
      if(item.action==Action::ext_set||item.action==Action::ext_step) {
        const auto field=item.field;
        if(f.group==2) {
          const bool curve_echo=field==Setting::mode&&target_.size()==1&&target_[0]<32&&
            (active_profile_->curve_modes&(1U<<target_[0]))&&p.size()==41&&p[0]==target_[0];
          A30EqCurve decoded{};
          if(p!=target_&&!(curve_echo&&decode_a30_eq(f,decoded)))return abort("external SET echo mismatch");
          curve_echo_=curve_echo?p:Bytes{};
          phase_=Phase::readback;return;
        }
        if(!update_state(f,field))return abort("external readback invalid");
        if(phase_==Phase::ext_baseline) {
          int target=item.value;
          auto previous=state_.get(field);
          if(item.action==Action::ext_step) {
            const auto &range=active_profile_->ranges[unsigned(field)];
            if(previous<range.min||previous>range.max)return abort("volume baseline outside qualified range");
            target=int(previous)+item.value;
            if(item.value>0&&target>int(active_profile_->increase_ceiling))return abort("volume increase limit");
          } else if(field==Setting::volume&&active_profile_->relative_volume)return abort("relative volume only");
          if(target<0||!active_profile_->allows(field,unsigned(target)))return abort("external SET outside profile");
          if(unsigned(target)==previous&&!(field==Setting::mode&&target<32&&(active_profile_->curve_modes&(1U<<target)))){finish(false);return;}
          target_={uint8_t(target)};curve_echo_.clear();phase_=Phase::ext_write;return;
        }
        if(phase_==Phase::readback) {
          unconfirmed_=false;
          if(state_.get(field)!=target_[0])return abort("external independent readback mismatch");
          if(field==Setting::mode&&!curve_echo_.empty()){
            if(p.size()==41&&p!=curve_echo_)return abort("external curve response mismatch");
            const auto kind=target_[0]==7?Extension::custom_eq:Extension::style;
            if(supports_extension(active_profile_,kind))addon_state_[unsigned(kind)]=curve_echo_;
          }
          finish(true);return;
        }
        return abort("external transaction state");
      }
      if (f.group == 2) {
        A30EqCurve curve{};
        if (p != target_ && !((item.action == Action::custom || phase_ == Phase::select_preset_profile) && decode_a30_eq(f, curve) && curve.profile == 8))
          return abort("SET echo mismatch");
        if (item.field == Setting::power) {
          state_.known |= 1U << unsigned(Setting::power);
          state_.values[unsigned(Setting::power)] = p[0];
          power_ack_only_ = true;
          power_observed_ = true;
          power_observed_at_ = now_;
          pending_power_ack_ = true;
          status_ = "Power ACK; awaiting readback";
        }
        phase_ = phase_ == Phase::select_preset_profile ? Phase::verify_preset_profile : Phase::readback;
        return;
      }
      if (!update_state(f, item.field)) return abort("invalid readback");
      if (item.action==Action::verify_recall) {
        const bool same=expected_curve_.profile
            ? state_.eq_known && state_.eq.profile==expected_curve_.profile && state_.eq.gain==expected_curve_.gain
            : p.size()==1 && p[0]==expected_mode_;
        if (!same) return abort("Preset final readback differs");
        recall_target_verified_=true;
      }
      if (item.action==Action::observe_before) {
        if (item.field==Setting::power && p[0]!=1) return abort("Preset restore requires power on");
        recall_before_[unsigned(item.field)]=p[0];
      } else if (item.action==Action::observe_after && recall_before_[unsigned(item.field)]!=p[0]) {
        recall_changes_|=1U<<unsigned(item.field);
      }
      if (item.action==Action::capture) {
        if (item.field==Setting::power && p[0]!=1) return abort("Preset capture requires power on");
        const auto i=unsigned(item.field);
        capture_state_.values[i]=state_.values[i];
        capture_state_.known|=1U<<i;
        if (item.field==Setting::mode) {
          capture_state_.eq_known=state_.eq_known;
          capture_state_.eq=state_.eq;
        }
      }
      if (phase_ == Phase::readback) {
        unconfirmed_ = false; // valid independent observation, even if it differs from requested value
        if (p != target_ && !(item.action == Action::custom && state_.eq_known && state_.eq.profile == 8))
          return abort("independent readback mismatch");
        finish(true);
      } else if (phase_ == Phase::verify_preset_profile) {
        unconfirmed_ = false;
        if (!state_.eq_known || state_.eq.profile != 8) return abort("preset profile readback mismatch");
        if (!encode_a30_eq(item.curve, target_)) return abort("invalid preset curve");
        if (p == target_) finish(true);
        else phase_ = Phase::write_eq;
      } else if (phase_ == Phase::prepare_eq) {
        if (item.action==Action::eq_preset&&!item.curve.profile) {
          if (!state_.eq_known&&state_.get(Setting::mode)==static_cast<unsigned>(item.value)) {
            finish(false);
          } else {
            target_={static_cast<uint8_t>(item.value)};
            phase_=Phase::write_eq;
          }
          return;
        }
        if (item.action == Action::custom) {
          if (state_.eq_known && state_.eq.profile == 8) { finish(false); return; }
          // Use the same qualified factory-mode allowlist for all six modes.
          if (state_.eq_known || !allowed(Setting::mode,state_.get(Setting::mode)))
            return abort("Custom 08 entry requires a verified factory mode baseline");
          target_ = {8}; phase_ = Phase::write_eq; return;
        }
        if (!state_.eq_known && item.action == Action::eq_preset && item.curve.profile == 8 &&
            allowed(Setting::mode,state_.get(Setting::mode))) {
          target_ = {8};
          phase_ = Phase::select_preset_profile;
          return;
        }
        if (!state_.eq_known) return abort("custom EQ baseline required");
        auto curve = state_.eq;
        if (item.action == Action::eq_preset) {
          if (item.curve.profile != curve.profile) return abort("preset EQ profile mismatch");
          curve = item.curve;
        } else for (unsigned i = 0; i < 10; ++i) if (item.mask & (1U << i)) curve.gain[i] = static_cast<int16_t>(item.value);
        if (!encode_a30_eq(curve, target_)) return abort("invalid EQ target");
        if (p == target_) finish(false);
        else phase_ = Phase::write_eq;
      } else finish(false);
    }
  }

  Link &link_;
  Snapshot state_{}, verified_{}, capture_state_{};
  A30EqCurve expected_curve_{};
  std::array<uint8_t, commands.size()> recall_before_{};
  uint16_t recall_changes_=0;
  uint8_t expected_mode_=0;
  Capabilities caps_{};
  ProbeResult probe_work_, probe_result_;
  const ReadOnlyProfile *probe_readonly_{nullptr};
  std::array<Bytes,8> addon_state_{};
  Bytes curve_echo_;
  uint8_t curve_selector_{0};
  std::vector<uint8_t> raw_model_;
  const ModelRecord *matched_model_{nullptr};
  const ControlProfile *active_profile_{nullptr}, *last_profile_{nullptr};
  int protocol_{-1};
  std::deque<Item> queue_;
  std::vector<uint8_t> target_;
  std::array<uint8_t, 70> buffer_{};
  std::size_t received_{0};
  Stage stage_{Stage::off};
  Phase phase_{Phase::initial};
  uint32_t now_{0}, next_send_{0}, last_activity_{0}, deadline_{0}, idle_ms_{10000};
  uint8_t expected_group_{0}, expected_command_{0};
  unsigned tries_{0}, applied_{0}, identity_checks_{0};
  bool pending_{false}, wrote_{false}, unconfirmed_{false}, power_ack_only_{false}, pending_power_ack_{false};
  bool power_observed_{false};
  uint32_t power_observed_at_{0};
  uint32_t observed_at_{0},observation_max_age_{60000};
  bool observation_valid_{false},capturing_{false},capture_ready_{false},recalling_{false},recall_target_verified_{false},recall_compensating_{false};
  const char *preset_status_{"No preset operation"};
  const char *status_{"idle"};
};

}  // namespace shwm::ultimea
