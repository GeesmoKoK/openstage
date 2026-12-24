// osg.script: a MIDI effect written by the user in JavaScript. The script runs on a worker thread; every event leaves a fixed
// time after it came in (Latency), so the timing between events is exact. API: docs/script.md.
#include <QCoreApplication>
#include <QJSEngine>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <optional>
#include <thread>
#include "processors.h"
#include "rt.h"

namespace osg {
namespace {
using namespace sonora;

const char* kPrelude = R"JS(
var __out = [], __set = [], __log = [], __val = [], __now = 0;
var __t = { playing: false, blockStartBeat: 1, blockEndBeat: 1, blockLength: 0, tempo: 120, meterNumerator: 4, meterDenominator: 4,
            cycling: false, leftCycleBeat: 1, rightCycleBeat: 1 };
function Trace(x) { if (__log.length < 200) __log.push(String(x)); }
function Event(e) {
  this.channel = 1; this.beatPos = 0; this.articulationID = 0;
  if (e) for (var k in e) if (typeof e[k] !== 'function') this[k] = e[k];
}
Event.prototype.__emit = function (kind, x) {
  var b = this.__bytes(); if (!b) return;
  __out.push(kind, x, b[0] | (Math.max(1, Math.min(16, this.channel | 0)) - 1), b[1], b[2]);
};
Event.prototype.__bytes = function () { return null; };
Event.prototype.send = function () { this.__emit(0, 0); };
Event.prototype.sendAfterMilliseconds = function (ms) { this.__emit(1, +ms || 0); };
Event.prototype.sendAtBeat = function (beat) { this.__emit(2, +beat || 0); };
Event.prototype.sendAfterBeats = function (beats) { this.__emit(3, +beats || 0); };
Event.prototype.trace = function () { Trace(this.toString()); };
Event.prototype.toString = function () { return '[' + this.__name + ' channel:' + this.channel + ' ' + this.__fields.map(function (f) { return f + ':' + this[f]; }, this).join(' ') + ']'; };
Event.prototype.__name = 'Event'; Event.prototype.__fields = [];
function __kind(name, parent, fields, init, bytes) {
  var C = function (e) { for (var i = 0; i < fields.length; ++i) this[fields[i]] = init[i]; Event.call(this, e); };
  C.prototype = Object.create(parent.prototype); C.prototype.constructor = C;
  C.prototype.__name = name; C.prototype.__fields = fields; C.prototype.__bytes = bytes;
  return C;
}
function __7(x) { x = Math.round(+x || 0); return x < 0 ? 0 : x > 127 ? 127 : x; }
var Note = __kind('Note', Event, ['pitch', 'velocity'], [60, 100], function () { return null; });
var NoteOn = __kind('NoteOn', Note, ['pitch', 'velocity'], [60, 100], function () { return [0x90, __7(this.pitch), __7(this.velocity)]; });
var NoteOff = __kind('NoteOff', Note, ['pitch', 'velocity'], [60, 0], function () { return [0x80, __7(this.pitch), __7(this.velocity)]; });
var PolyPressure = __kind('PolyPressure', Event, ['pitch', 'value'], [60, 0], function () { return [0xA0, __7(this.pitch), __7(this.value)]; });
var ControlChange = __kind('ControlChange', Event, ['number', 'value'], [1, 0], function () { return [0xB0, __7(this.number), __7(this.value)]; });
var ProgramChange = __kind('ProgramChange', Event, ['number'], [0], function () { return [0xC0, __7(this.number), 0]; });
var ChannelPressure = __kind('ChannelPressure', Event, ['value'], [0], function () { return [0xD0, __7(this.value), 0]; });
var PitchBend = __kind('PitchBend', Event, ['value'], [0], function () {
  var v = Math.max(0, Math.min(16383, Math.round(+this.value || 0) + 8192)); return [0xE0, v & 127, v >> 7]; });
var MIDI = {
  _names: ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'],
  noteName: function (n) { n = __7(n); return this._names[n % 12] + (Math.floor(n / 12) - 2); },
  noteNumber: function (s) {
    var m = /^([A-Ga-g])([#b]?)(-?\d+)$/.exec(s); if (!m) return undefined;
    return [9, 11, 0, 2, 4, 5, 7]['ABCDEFG'.indexOf(m[1].toUpperCase())] + (m[2] === '#' ? 1 : m[2] === 'b' ? -1 : 0) + (parseInt(m[3]) + 2) * 12;
  },
  ccName: function (n) {
    var c = { 0: 'Bank', 1: 'Modulation', 2: 'Breath', 4: 'Foot Pedal', 5: 'Portamento Time', 7: 'Volume', 8: 'Balance', 10: 'Pan', 11: 'Expression', 64: 'Sustain',
              65: 'Portamento', 66: 'Sostenuto', 67: 'Soft Pedal', 71: 'Resonance', 74: 'Cutoff', 120: 'All Sound Off', 123: 'All Notes Off' };
    return c[n] || 'Controller ' + n;
  },
  allNotesOff: function () { for (var c = 1; c <= 16; ++c) { var e = new ControlChange; e.channel = c; e.number = 123; e.send(); } },
  normalizeStatus: function (x) { return Math.max(128, Math.min(239, Math.round(x))); },
  normalizeChannel: function (x) { return Math.max(1, Math.min(16, Math.round(x))); },
  normalizeData: __7
};
function GetTimingInfo() { var o = {}; for (var k in __t) o[k] = __t[k]; return o; }
function __list() { return typeof PluginParameters !== 'undefined' && PluginParameters instanceof Array ? PluginParameters : []; }
function __index(id) { if (typeof id === 'number') return id; var l = __list(); for (var i = 0; i < l.length; ++i) if (l[i].name === id) return i; return -1; }
function GetParameter(id) { return __val[__index(id)]; }
function SetParameter(id, v) { var i = __index(id); if (i >= 0) { __val[i] = +v; __set.push(i, +v); } }
function __describe() {
  return __list().map(function (p) {
    var menu = p.type === 'menu' || p.type === 'momentary' || p.type === 'checkbox', n = p.valueStrings ? p.valueStrings.length : 2;
    var lo = p.minValue !== undefined ? +p.minValue : 0, hi = p.maxValue !== undefined ? +p.maxValue : menu ? n - 1 : 1;
    if (p.type === 'text') { lo = 0; hi = 1; }
    return [String(p.name || ''), String(p.unit || ''), lo, hi, p.defaultValue !== undefined ? +p.defaultValue : lo, menu ? n : p.numberOfSteps ? +p.numberOfSteps + 1 : 0];
  });
}
function __has(n) { return n === 0 ? typeof HandleMIDI === 'function' : n === 1 ? typeof ProcessMIDI === 'function' : false; }
function __in(st, a, b, beat) {
  var e, k = st & 0xF0;
  if (k === 0x90) { e = new NoteOn; e.pitch = a; e.velocity = b; }
  else if (k === 0x80) { e = new NoteOff; e.pitch = a; e.velocity = b; }
  else if (k === 0xA0) { e = new PolyPressure; e.pitch = a; e.value = b; }
  else if (k === 0xB0) { e = new ControlChange; e.number = a; e.value = b; }
  else if (k === 0xC0) { e = new ProgramChange; e.number = a; }
  else if (k === 0xD0) { e = new ChannelPressure; e.value = a; }
  else { e = new PitchBend; e.value = (b << 7 | a) - 8192; }
  e.channel = (st & 15) + 1; e.beatPos = beat;
  if (typeof HandleMIDI === 'function') HandleMIDI(e); else e.send();
}
function __block() { if (typeof ProcessMIDI === 'function') ProcessMIDI(); }
function __param(i, v) { __val[i] = v; if (typeof ParameterChanged === 'function') ParameterChanged(i, v); }
function __reset() { if (typeof Reset === 'function') Reset(); }
)JS";

class Script : public Processor, public ScriptApi, public OfflineAware {
 public:
  static constexpr int kMax = 128, kCallMs = 100, kCompileMs = 1000;
  Script() : th_([this] { work(); }), dog_([this] { watch(); }) {}
  ~Script() override {
    quit_ = true; poke();
    th_.join(); dog_.join();
  }
  void prepare(double sr, int) override { sr_ = sr; }
  int paramCount() const override { return 1 + (int)table()->info.size(); }
  ParamInfo paramInfo(int i) const override {
    if (i == 0) return {kLatency, "Latency", "ms", 1, 50, 10, false, 0};
    return table()->info[(size_t)i - 1];
  }
  void setParam(int id, float v) override {
    if (id == kLatency) { latency_ = std::clamp(v, 1.f, 50.f); return; }
    if (id < 0 || id >= kMax) return;
    val_[(size_t)id] = v; given_[(size_t)id] = true; poke();
  }
  float getParam(int id) const override { return id == kLatency ? latency_.load() : id >= 0 && id < kMax ? val_[(size_t)id].load() : 0.f; }
  size_t saveState(uint8_t* b, size_t cap) const override {
    const std::string s = script(); if (b && cap >= s.size()) std::copy(s.begin(), s.end(), b); return s.size();
  }
  bool loadState(const uint8_t* b, size_t n) override { setScript(std::string((const char*)b, n)); return true; }
  void reset() override { resetReq_ = true; }
  void setOffline(bool o) override { offline_ = o; }

  void setScript(const std::string& js) override {
    { std::lock_guard<std::mutex> l(mx_); if (js == text_) return; text_ = js; error_.clear(); }
    ++wanted_; active_ = false; poke();
  }
  std::string script() const override { std::lock_guard<std::mutex> l(mx_); return text_; }
  bool compiling() const override { return done_ != wanted_; }
  std::string error() const override { std::lock_guard<std::mutex> l(mx_); return error_; }
  std::string takeLog() override { std::lock_guard<std::mutex> l(mx_); return std::exchange(log_, {}); }

  void process(AudioBuf& a, const AudioBuf*, const MidiBuf& in, MidiBuf& mo, const TransportInfo& t) override {
    const int N = a.nframes; const bool on = active_;
    if (resetReq_.exchange(false)) { nq_ = 0; if (on) in_.push({Msg::Reset}); }
    if (on) {
      Msg b{Msg::Begin, 0, 0, 0, clock_, t.ppq}; b.t = t; b.n = N; in_.push(b);
      for (int i = 0; i < in.n; ++i) { const auto& e = in.ev[i]; if (e.status >= 0x80 && e.status < 0xF0) in_.push({Msg::Event, e.status, e.d1, e.d2, clock_ + e.frame, t.ppq + e.frame * t.bpm / 60 / sr_}); }
      b.kind = Msg::Block; if (in_.push(b)) ++pushed_;
      poke();
      // Offline only. By the clock, and without sleeping: on Windows the shortest sleep can take 15 ms, once per block.
      if (offline_) for (const auto end = Clock::now() + std::chrono::seconds(2); handled_ != pushed_ && active_ && Clock::now() < end;) std::this_thread::yield();
    }
    for (Out o; nq_ < (int)q_.size() && out_.pop(o);) q_[(size_t)nq_++] = o;
    // earliest first; what is late goes out at once
    for (;;) {
      int best = -1;
      for (int i = 0; i < nq_; ++i) if (q_[(size_t)i].at < clock_ + N && (best < 0 || q_[(size_t)i].at < q_[(size_t)best].at || (q_[(size_t)i].at == q_[(size_t)best].at && q_[(size_t)i].order < q_[(size_t)best].order))) best = i;
      if (best < 0) break;
      const Out o = q_[(size_t)best]; q_[(size_t)best] = q_[(size_t)--nq_];
      midiPush(mo, {(uint32_t)std::clamp((int)(o.at - clock_), 0, N - 1), o.st, o.d1, o.d2, nullptr, 0});
    }
    if (!on) for (int i = 0; i < in.n; ++i) midiPush(mo, in.ev[i]);  // no script, or one that failed: MIDI passes
    clock_ += N;
  }

 private:
  static constexpr int kLatency = 1000;
  struct Table { std::vector<std::string> text; std::vector<ParamInfo> info; };
  struct Msg { enum Kind { Event, Begin, Block, Reset } kind = Event; uint8_t st = 0, d1 = 0, d2 = 0; double at = 0, ppq = 0; TransportInfo t{}; int n = 0; };
  struct Out { double at; uint8_t st, d1, d2; uint32_t order; };
  using Clock = std::chrono::steady_clock;

  const Table* table() const { return table_.load(std::memory_order_acquire); }
  void poke() { wake_.fetch_add(1); wake_.notify_one(); }
  static int64_t nowMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count(); }

  void watch() {
    while (!quit_) {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
      std::lock_guard<std::mutex> l(jsMx_);
      if (js_ && busyUntil_ && nowMs() > busyUntil_) { js_->setInterrupted(true); busyUntil_ = 0; late_ = true; }
    }
  }
  void fail(const QString& m) {
    active_ = false;
    std::lock_guard<std::mutex> l(mx_); error_ = m.toStdString();
  }
  // Runs one piece of JavaScript under the time limit. False: the script is off.
  template <class F> bool guarded(int ms, F&& f) {
    { std::lock_guard<std::mutex> l(jsMx_); late_ = false; busyUntil_ = nowMs() + ms; }
    const QJSValue r = f();
    bool late; { std::lock_guard<std::mutex> l(jsMx_); busyUntil_ = 0; late = late_; js_->setInterrupted(false); }
    if (late) { fail(QString("Stopped: the script ran for more than %1 ms.").arg(ms)); return false; }
    if (r.isError()) { fail(QString("Line %1: %2").arg(r.property("lineNumber").toInt()).arg(r.toString())); return false; }
    return true;
  }
  void collect(double at, double ppq, const TransportInfo& t) {
    const int n = arr_[0].property("length").toInt();
    const double spb = sr_ * 60 / std::max(1.0, t.bpm), lat = latency_ * 0.001 * sr_;
    for (int i = 0; i + 4 < n; i += 5) {
      auto num = [&](int k) { return arr_[0].property((quint32)(i + k)).toNumber(); };
      const double x = num(1); double w = at;
      switch ((int)num(0)) { case 1: w += x * 0.001 * sr_; break; case 2: w += (x - 1 - ppq) * spb; break; case 3: w += x * spb; break; default: break; }
      if (std::isfinite(w)) out_.push({std::max(w, at) + lat, (uint8_t)num(2), (uint8_t)num(3), (uint8_t)num(4), order_++});
    }
    if (n) arr_[0].setProperty("length", 0);
    if (const int k = arr_[1].property("length").toInt()) {
      for (int i = 0; i + 1 < k; i += 2) if (const int id = arr_[1].property((quint32)i).toInt(); id >= 0 && id < kMax) seen_[(size_t)id] = val_[(size_t)id] = (float)arr_[1].property((quint32)i + 1).toNumber();
      arr_[1].setProperty("length", 0);
    }
    if (const int k = arr_[2].property("length").toInt()) {
      std::lock_guard<std::mutex> l(mx_);
      for (int i = 0; i < k && log_.size() < 65536; ++i) log_ += arr_[2].property((quint32)i).toString().toStdString() + "\n";
      arr_[2].setProperty("length", 0);
    }
  }
  void compile() {
    const uint32_t w = wanted_; const std::string text = script();
    { std::lock_guard<std::mutex> l(jsMx_); for (auto* v : {&in_f_, &block_, &param_, &time_}) *v = QJSValue(); for (auto& v : arr_) v = QJSValue(); js_.reset(); }
    for (Msg m; in_.pop(m);) if (m.kind == Msg::Block) ++handled_;
    if (text.find_first_not_of(" \t\r\n") == std::string::npos) { done_ = w; return; }
    if (!QCoreApplication::instance()) { fail("No application object"); done_ = w; return; }
    { std::lock_guard<std::mutex> l(jsMx_); js_.emplace(); }
    js_->evaluate(kPrelude);
    QJSValue g = js_->globalObject();
    arr_ = {g.property("__out"), g.property("__set"), g.property("__log")};
    in_f_ = g.property("__in"); block_ = g.property("__block"); param_ = g.property("__param"); time_ = g.property("__t");
    QJSValue desc;
    if (guarded(kCompileMs, [&] { return js_->evaluate(QString::fromStdString(text), "script"); }) &&
        guarded(kCompileMs, [&] { return desc = g.property("__describe").call(); })) {
      const Table* old = table(); auto t = std::make_unique<Table>();
      const int n = std::min(kMax, desc.property("length").toInt());
      t->text.reserve((size_t)n * 2);
      std::array<std::pair<bool, float>, kMax> v{};
      for (int i = 0; i < n; ++i) {
        const QJSValue d = desc.property((quint32)i);
        auto f = [&](int k) { const double x = d.property((quint32)k).toNumber(); return std::isfinite(x) ? (float)x : 0.f; };
        t->text.push_back(d.property(0).toString().toStdString()); t->text.push_back(d.property(1).toString().toStdString());
        const int steps = (int)f(5);
        t->info.push_back({i, t->text[(size_t)i * 2].c_str(), t->text[(size_t)i * 2 + 1].c_str(), f(2), std::max(f(2), f(3)), f(4), steps > 0, steps});
        // A value set before stays when this is the first script, or when the parameter kept its name.
        if (old->info.empty() && given_[(size_t)i]) v[(size_t)i] = {true, val_[(size_t)i]};
        for (auto& o : old->info) if (t->text[(size_t)i * 2] == o.name) v[(size_t)i] = {true, val_[(size_t)o.id]};
      }
      for (int i = 0; i < n; ++i) { val_[(size_t)i] = v[(size_t)i].first ? v[(size_t)i].second : t->info[(size_t)i].def; seen_[(size_t)i] = NAN; }
      table_.store(t.get(), std::memory_order_release); tables_.push_back(std::move(t));
      if (wanted_ == w) active_ = params();
    }
    collect(0, 0, TransportInfo{120, 4, 4, 0, 0, false, false, false});
    done_ = w;
  }
  bool params() {
    for (auto& i : table()->info) {
      const float v = val_[(size_t)i.id];
      if (v == seen_[(size_t)i.id]) continue;
      seen_[(size_t)i.id] = v;
      if (!guarded(kCallMs, [&] { return param_.call({i.id, (double)v}); })) return false;
    }
    return true;
  }
  void timing(const TransportInfo& t, double ppq, int n) {
    time_.setProperty("playing", t.playing); time_.setProperty("cycling", t.looping); time_.setProperty("tempo", t.bpm);
    time_.setProperty("blockStartBeat", ppq + 1); time_.setProperty("blockEndBeat", ppq + 1 + n * t.bpm / 60 / sr_); time_.setProperty("blockLength", n);
    time_.setProperty("meterNumerator", t.tsNum); time_.setProperty("meterDenominator", t.tsDen);
  }
  void work() {
    TransportInfo last{120, 4, 4, 0, 0, false, false, false};
    for (uint32_t w = wake_; !quit_;) {
      if (done_ != wanted_) compile();
      if (active_ && !params()) active_ = false;
      for (Msg m; done_ == wanted_ && in_.pop(m);) {
        if (active_) {
          bool ok = true;
          if (m.kind == Msg::Event) ok = guarded(kCallMs, [&] { return in_f_.call({(m.st & 0xF0) == 0x90 && !m.d2 ? (m.st & 15) | 0x80 : m.st, m.d1, m.d2, m.ppq + 1}); });
          else if (m.kind == Msg::Begin) { last = m.t; timing(m.t, m.ppq, m.n); }
          else if (m.kind == Msg::Block) { ok = guarded(kCallMs, [&] { return block_.call(); }); }
          else ok = guarded(kCallMs, [&] { return js_->globalObject().property("__reset").call(); });
          if (js_) collect(m.at, m.ppq, last);
          if (!ok) active_ = false;
        }
        if (m.kind == Msg::Block) ++handled_;
      }
      wake_.wait(w); w = wake_;
    }
    std::lock_guard<std::mutex> l(jsMx_);
    for (auto* v : {&in_f_, &block_, &param_, &time_}) *v = QJSValue();
    for (auto& v : arr_) v = QJSValue();
    js_.reset();  // in the thread that made it
  }

  std::atomic<double> sr_{48000}; std::atomic<float> latency_{10};
  std::array<std::atomic<float>, kMax> val_{}; std::array<std::atomic<bool>, kMax> given_{}; std::array<float, kMax> seen_{};
  std::vector<std::unique_ptr<Table>> tables_; Table none_; std::atomic<const Table*> table_{&none_};  // kept: names are handed out as pointers
  std::atomic<bool> quit_{false}, active_{false}, offline_{false}, resetReq_{false};
  std::atomic<uint32_t> wake_{0}, wanted_{0}, done_{0}, pushed_{0}, handled_{0};
  mutable std::mutex mx_; std::string text_, error_, log_;
  Ring<Msg, 4096> in_; Ring<Out, 4096> out_;
  std::array<Out, 1024> q_{}; int nq_ = 0; double clock_ = 0;  // audio thread
  std::mutex jsMx_; std::optional<QJSEngine> js_; QJSValue in_f_, block_, param_, time_; std::array<QJSValue, 3> arr_;
  int64_t busyUntil_ = 0; bool late_ = false; uint32_t order_ = 0;
  std::thread th_, dog_;  // last: they use everything above
};
}  // namespace
std::unique_ptr<sonora::Processor> makeScript() { return std::make_unique<Script>(); }
}  // namespace osg
