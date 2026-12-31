// Live engine, offline: what comes out is measured. "live_test stress" adds the threaded part alone (for the sanitizers).
#include <mutex>
#include <set>
#include <thread>
#include <algorithm>
#include <QCoreApplication>
#include <atomic>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <thread>
#include <csignal>
#ifndef _WIN32
#include <sys/resource.h>
#endif
#include "audio_file.h"
#include "live/live_engine.h"
#include "live/processors.h"
#include "sonora/dsp_api.h"
#include "sonora/processor_registry.h"
using namespace osg;
static int fails = 0;
#define CHECK(x, ...) do { if (!(x)) { ++fails; std::printf("%s:%d: %s   ", __FILE__, __LINE__, #x); std::printf(__VA_ARGS__); std::puts(""); } } while (0)
constexpr double SR = 48000;
constexpr float AMP = 0.1f;

// One sine per note, level by velocity, 2 ms ramps: every number below can be computed.
struct Sine : sonora::Processor, sonora::dsp::Tunable {
  struct V { bool on = false; float g = 0, amp = 0; double ph = 0; } v[128];
  std::atomic<float> gain{1}, c[128]{}; bool pedal = false, held[128] = {}; float bend = 0; std::atomic<int> resets{0};
  static inline std::atomic<int> made{0};
  Sine() { ++made; }
  void setTuning(const float x[128]) override { for (int i = 0; i < 128; ++i) c[i] = x[i]; }
  void prepare(double, int) override {}
  void process(sonora::AudioBuf& a, const sonora::AudioBuf*, const sonora::MidiBuf& in, sonora::MidiBuf&, const sonora::TransportInfo&) override {
    int e = 0;
    for (int i = 0; i < a.nframes; ++i) {
      for (; e < in.n && (int)in.ev[e].frame <= i; ++e) {
        const auto& m = in.ev[e]; const int s = m.status & 0xF0;
        if (s == 0x90 && m.d2) { v[m.d1].on = held[m.d1] = true; v[m.d1].amp = m.d2 / 127.f; }
        else if (s == 0x80 || s == 0x90) { held[m.d1] = false; if (!pedal) v[m.d1].on = false; }
        else if (s == 0xE0) bend = ((m.d2 << 7 | m.d1) - 8192) / 8192.f * 2;
        else if (s == 0xB0 && m.d1 == 64) { pedal = m.d2 >= 64; if (!pedal) for (int n = 0; n < 128; ++n) v[n].on &= held[n]; }
        else if (s == 0xB0 && m.d1 == 123) for (int n = 0; n < 128; ++n) v[n].on = held[n] = false;
      }
      float y = 0;
      for (int n = 0; n < 128; ++n) if (auto& x = v[n]; x.on || x.g > 0) {
        x.g = std::clamp(x.g + (x.on ? 1 : -1) / 96.f, 0.f, 1.f); y += (float)std::sin(x.ph) * x.g * x.amp;
        x.ph += 2 * M_PI * 440 * std::pow(2, (n - 69 + bend + c[n] / 100) / 12) / SR; if (!x.on && x.g <= 0) x.ph = 0;
      }
      a.ch[0][i] = a.ch[1][i] = y * AMP * gain;
    }
  }
  int paramCount() const override { return 1; }
  sonora::ParamInfo paramInfo(int) const override { return {7, "Gain", "x", 0, 2, 1, false, 0}; }
  void setParam(int, float x) override { gain = x; }
  float getParam(int) const override { return gain; }
  size_t saveState(uint8_t*, size_t) const override { return 0; }
  bool loadState(const uint8_t*, size_t) override { return true; }
  void reset() override { ++resets; for (auto& x : v) x = V(); pedal = false; bend = 0; std::memset(held, 0, sizeof held); }
};
struct Late : Sine {   // an effect that delays by 100 samples and says so
  std::vector<float> b[2]{std::vector<float>(100), std::vector<float>(100)}; int at = 0;
  void process(sonora::AudioBuf& a, const sonora::AudioBuf*, const sonora::MidiBuf&, sonora::MidiBuf&, const sonora::TransportInfo&) override {
    for (int i = 0; i < a.nframes; ++i) { for (int k = 0; k < 2; ++k) std::swap(a.ch[k][i], b[k][(size_t)at]); at = (at + 1) % 100; }
  }
  int latencySamples() const override { return 100; }
};
struct Key : Sine {   // passes only the sidechain
  void process(sonora::AudioBuf& a, const sonora::AudioBuf* s, const sonora::MidiBuf&, sonora::MidiBuf&, const sonora::TransportInfo&) override {
    for (int k = 0; k < 2; ++k) for (int i = 0; i < a.nframes; ++i) a.ch[k][i] = s ? s->ch[k][i] : 0;
  }
};
SONORA_REGISTER("test.sine", Sine, "Test", "Sine", true);
SONORA_REGISTER("test.late", Late, "Test", "Late", false);
SONORA_REGISTER("test.key", Key, "Test", "Key", false);

static double hz(int n) { return 440 * std::pow(2, (n - 69) / 12.0); }

struct Rig {
  std::unique_ptr<ConcertDoc> d = std::make_unique<ConcertDoc>(); LiveEngine e; std::vector<float> o[2]; int block = 128; float inHz = 0, inAmp = 0; double t = 0;
  Node &root, *setA, *setB;
  static Node& node(Node& in, Node::Kind k, const char* name) { in.children.push_back(std::make_unique<Node>()); auto& n = *in.children.back(); n.kind = k; n.uid = n.name = name; return n; }
  static Strip& strip(Node& n, StripType t, const char* uid) { n.strips.push_back(std::make_unique<Strip>()); auto& s = *n.strips.back(); s.type = t; s.uid = s.name = uid; if (t == StripType::Instrument) s.instrument.id = "test.sine"; return s; }
  Rig() : root(*(d->root = std::make_unique<Node>())) {
    root.kind = Node::Concert; root.uid = "root"; root.name = "Gig"; root.hasLayout = root.hasTempo = true;
    strip(root, StripType::Output, "out"); strip(root, StripType::Master, "master");
    setA = &node(root, Node::Set, "A"); setB = &node(root, Node::Set, "B");
    e.settings().silencePreviousSec = 1; e.prepareOffline(SR, 512);
  }
  ScreenControl& ctl(const char* uid, ControlType t, int cc = -1) { root.layout.controls.push_back({}); auto& c = root.layout.controls.back(); c.uid = c.name = uid; c.type = t; if (cc >= 0) { c.hw.type = Assignment::Cc; c.hw.number = cc; } return c; }
  void go(const char* p) { e.setConcert(d.get()); e.selectPatch(p); run(0.03); clear(); }
  void clear() { o[0].clear(); o[1].clear(); }
  void run(double sec) {
    for (int left = (int)(sec * SR); left > 0; left -= block) {
      const int n = std::min(left, block); std::vector<float> x((size_t)n); for (auto& s : x) { s = inAmp * (float)std::sin(t); t += 2 * M_PI * inHz / SR; }
      const size_t at = o[0].size(); for (auto& c : o) c.resize(at + (size_t)n);
      const float* in[2] = {x.data(), x.data()}; float* out[2] = {&o[0][at], &o[1][at]}; e.render(in, 2, out, 2, n);
    }
    e.poll();
  }
  void m(int st, int a, int b, const char* port = "kbd") { e.midi({port, (uint8_t)st, (uint8_t)a, (uint8_t)b}); }
  // Amplitude of one frequency between two times (seconds; negative = from the end).
  double amp(double f, double from = -0.1, double to = 0, int c = 0) const {
    const double len = (double)o[c].size() / SR; if (from < 0) from += len; if (to <= 0) to += len;
    double re = 0, im = 0, w = 0; const long a = (long)(from * SR), b = std::min((long)(to * SR), (long)o[c].size());
    for (long i = a; i < b; ++i) { const double h = 0.5 - 0.5 * std::cos(2 * M_PI * (i - a) / (b - a)); re += o[c][(size_t)i] * h * std::cos(2 * M_PI * f * i / SR); im += o[c][(size_t)i] * h * std::sin(2 * M_PI * f * i / SR); w += h; }
    return 2 * std::sqrt(re * re + im * im) / w;
  }
  bool has(int note, double lvl = AMP) const { return std::fabs(amp(hz(note)) - lvl) < 0.08 * lvl + 1e-4; }
  bool no(int note) const { return amp(hz(note)) < 0.002; }
  float step() const { float s = 0; for (auto& c : o) for (size_t i = 1; i < c.size(); ++i) s = std::max(s, std::fabs(c[i] - c[i - 1])); return s; }
};
static double slope(double f, double a) { return 2 * M_PI * f / SR * a; }

static void levels() {
  Rig r; auto& p = Rig::node(*r.setA, Node::Patch, "p"); auto& s = Rig::strip(p, StripType::Instrument, "s");
  r.go("p"); r.m(0x90, 60, 127); r.run(0.3);
  CHECK(r.has(60), "%f", r.amp(hz(60))); CHECK(std::fabs(r.amp(hz(60), -0.1, 0, 1) - AMP) < 0.003, "right");
  float pk[2]; r.e.stripMeter("s", pk); CHECK(std::fabs(pk[0] - AMP) < 0.01, "meter %f", pk[0]);
  r.e.masterMeter(pk); CHECK(std::fabs(pk[1] - AMP) < 0.01, "master meter %f", pk[1]);
  CHECK(r.e.heldNotes("") == std::vector<int>{60}, "held");
  r.e.setStripGain("s", 0.5f); r.run(0.3); CHECK(r.has(60, AMP / 2), "%f", r.amp(hz(60)));
  CHECK(r.step() < slope(hz(60), AMP) * 1.1, "gain change clicks: %f", r.step());
  s.gain = 1; r.e.changed(); r.run(0.2); CHECK(r.has(60, AMP / 2), "an unrelated edit must not move the fader");
  s.gain = 0.25f; r.e.changed(); r.run(0.3); CHECK(r.has(60, AMP / 4), "%f", r.amp(hz(60)));
  s.pan = 1; s.gain = 1; r.e.changed(); r.run(0.3); CHECK(r.no(60), "pan left %f", r.amp(hz(60))); CHECK(std::fabs(r.amp(hz(60), -0.1, 0, 1) - AMP) < 0.003, "pan right");
  s.pan = 0; r.d->panLaw = 1; r.e.changed(); r.run(0.3); CHECK(r.has(60, AMP * 0.7071), "-3 dB law %f", r.amp(hz(60)));
  r.d->panLaw = 0; s.stereoPan = true; s.width = 0; s.mute = false; r.e.changed(); r.run(0.3); CHECK(r.has(60, 2 * AMP), "width 0 sums both sides %f", r.amp(hz(60)));
  s.stereoPan = false; s.mute = true; r.e.changed(); r.run(0.3); CHECK(r.no(60), "mute");
  s.mute = false; r.e.changed(); r.e.perform(Action::MasterMute); r.run(0.3); CHECK(r.no(60) && r.e.masterMute(), "master mute"); r.e.perform(Action::MasterMute);
  r.m(0xB0, 7, 64); r.run(0.3); CHECK(r.has(60, AMP * (64 / 90.) * (64 / 90.)), "CC 7 %f", r.amp(hz(60)));
  r.m(0xB0, 7, 90); r.m(0xB0, 11, 0); r.run(0.3); CHECK(r.no(60), "CC 11");
  r.m(0xB0, 11, 127); r.m(0x80, 60, 0); r.run(0.3); CHECK(r.no(60), "note off");
  // sample offset
  Rig q; Rig::strip(Rig::node(*q.setA, Node::Patch, "p"), StripType::Instrument, "s"); q.go("p"); q.block = 512;
  q.e.midi({"k", 0x90, 69, 127}, (int64_t)(300 / SR * 1e9)); q.run(512 / SR); size_t first = 0; while (first < 512 && q.o[0][first] == 0) ++first;
  CHECK(first >= 300 && first <= 302, "event at 300 heard at %zu", first);
}

static void routing() {
  Rig r; auto& p = Rig::node(*r.setA, Node::Patch, "p"); auto& a = Rig::strip(p, StripType::Instrument, "a"); auto& x = Rig::strip(p, StripType::Aux, "x");
  x.input = 5; a.outputIsBus = true; a.output = 9; a.sends = {{5, 0.5f, false, SendMode::PostPan}};
  r.go("p"); r.m(0x90, 60, 127); r.run(0.3); CHECK(r.has(60, AMP / 2), "send %f", r.amp(hz(60)));
  a.pan = 1; r.e.changed(); r.run(0.3); CHECK(r.no(60), "post pan");
  a.sends[0].mode = SendMode::PostFader; r.e.changed(); r.run(0.3); CHECK(r.has(60, AMP / 2), "post fader ignores pan");
  a.gain = 0.5f; r.e.changed(); r.run(0.3); CHECK(r.has(60, AMP / 4), "post fader follows it");
  a.sends[0].mode = SendMode::PreFader; r.e.changed(); r.run(0.3); CHECK(r.has(60, AMP / 2), "pre fader does not");
  auto& y = Rig::strip(p, StripType::Aux, "y"); y.input = 9; a.pan = 0; a.gain = 1; x.outputIsBus = true; x.output = 9;  // a -> 9, a -> 5 -> 9
  r.e.changed(); r.run(0.3); CHECK(r.has(60, AMP * 1.5), "bus into bus %f", r.amp(hz(60)));
  y.outputIsBus = true; y.output = 5; r.e.changed(); r.run(0.2); CHECK(std::isfinite(r.o[0].back()), "a loop between busses must run");
  y.input = 1000; y.outputIsBus = false; y.output = 0; x.output = -1; x.outputIsBus = false; a.output = 1000; a.sends.push_back({0, 1}); r.e.changed(); r.run(0.3); CHECK(r.has(60), "any bus number; send 0 is nothing: %f", r.amp(hz(60)));
  // solo: the soloed strip keeps its reverb, others lose dry sound and sends
  Rig q; auto& n = Rig::node(*q.setA, Node::Patch, "p"); auto &s1 = Rig::strip(n, StripType::Instrument, "s1"), &s2 = Rig::strip(n, StripType::Instrument, "s2"), &ax = Rig::strip(n, StripType::Aux, "ax");
  s2.transpose = 12; ax.input = 1; s1.sends = s2.sends = {{1, 1, false, SendMode::PostPan}}; s1.solo = true;
  q.go("p"); q.m(0x90, 60, 127); q.run(0.3); CHECK(q.has(60, 2 * AMP) && q.no(72), "solo %f %f", q.amp(hz(60)), q.amp(hz(72)));
  s1.solo = false; ax.solo = true; q.e.changed(); q.run(0.3); CHECK(q.has(60) && q.has(72), "aux solo %f", q.amp(hz(60)));
  // latency compensation: two equal strips, one through a late effect, stay in phase; sidechain
  Rig l; auto& u = Rig::node(*l.setA, Node::Patch, "p"); auto &l1 = Rig::strip(u, StripType::Instrument, "l1"); Rig::strip(u, StripType::Instrument, "l2"); Slot late; late.id = "test.late"; l1.audioFx = {late};
  l.go("p"); l.m(0x90, 81, 127); l.run(0.3); CHECK(l.has(81, 2 * AMP), "in phase %f", l.amp(hz(81)));
  l1.audioFx[0].id = "test.key"; l1.audioFx[0].sidechain = "l2"; findStrip(*l.d->root, "l2")->gain = 0; l.e.changed(); l.run(0.3); CHECK(l.has(81), "sidechain %f", l.amp(hz(81)));
  l1.audioFx[0].bypass = true; l.clear(); l.e.changed(); l.run(0.3); CHECK(l.has(81) && l.step() < slope(hz(81), AMP) * 1.5, "bypass %f", l.step());
}

static void notes() {
  Rig r; auto& p = Rig::node(*r.setA, Node::Patch, "p"); auto &lo = Rig::strip(p, StripType::Instrument, "lo"), &hi = Rig::strip(p, StripType::Instrument, "hi");
  lo.keyHigh = 59; hi.keyLow = 60; hi.transpose = 24;
  auto play = [&](std::vector<int> n) { r.m(0xB0, 64, 0); for (int k = 0; k < 128; ++k) r.m(0x80, k, 0); r.run(0.05); for (int k : n) r.m(0x90, k, 127); r.run(0.2); };
  r.go("p"); play({59}); CHECK(r.has(59) && r.no(83), "split"); play({60}); CHECK(r.has(84) && r.no(60), "split");
  lo.floatHigh = hi.floatLow = 5; r.e.changed();
  play({62}); CHECK(r.has(86) && r.no(62), "floating split, nothing held: as written");
  play({52, 57, 62}); CHECK(r.has(62) && r.no(86), "goes with the left hand");
  play({67, 64, 57}); CHECK(r.has(81) && r.no(57), "goes with the right hand");
  play({52, 65}); CHECK(r.has(89), "beyond the free zone");
  hi.keyLow = 0; hi.floatLow = lo.floatHigh = 0; hi.velLow = 100; hi.velLowOffset = hi.velHighOffset = -50; r.e.changed();
  play({40}); CHECK(r.has(40) && r.has(64, AMP * 77 / 127), "layer with velocity offset %f", r.amp(hz(64)));
  r.m(0x80, 40, 0); r.run(0.05); r.m(0x90, 40, 99); r.run(0.2); CHECK(r.has(40, AMP * 99 / 127) && r.no(64), "velocity range");
  lo.velocityCurve = {{0, 1}, {1, 0.5f}}; lo.noteCurve = {{0, 0.5f}, {1, 0.5f}}; r.e.changed(); r.m(0x80, 40, 0); r.run(0.05); r.m(0x90, 40, 127); r.run(0.2);
  CHECK(r.has(40, AMP * 32 / 127), "curves %f", r.amp(hz(40)) / AMP * 127);
  // octave, node transpose, filters, transforms
  r.root.transpose = 1; p.transpose = 1; r.e.perform(Action::OctaveUp); r.e.changed(); play({40}); CHECK(r.amp(hz(54)) > 0.01 && r.no(40), "transpose"); r.e.perform(Action::OctaveDown);
  r.root.transpose = p.transpose = 0; r.e.changed(); play({40}); r.m(0xE0, 127, 127); r.run(0.2); CHECK(r.amp(hz(42)) > 0.01, "bend");
  r.m(0xE0, 0, 64); lo.filterBend = hi.filterBend = true; r.e.changed(); r.m(0xE0, 127, 127); r.run(0.2); CHECK(r.amp(hz(40)) > 0.01, "bend filter");
  lo.filterBend = false; lo.transforms = {{1, -1, false, {{0, 1}, {1, 0}}}}; r.e.changed(); r.m(0xB0, 1, 0); r.run(0.2); CHECK(r.amp(hz(42)) > 0.01, "modulation turned into bend, upside down");
  p.inputTransforms = {{"", 0, 1, -1}}; r.m(0xE0, 0, 64); r.e.changed(); r.m(0xB0, 1, 127); r.run(0.2); CHECK(r.amp(hz(42)) > 0.01, "blocked before");
  // device and channel
  Rig q; auto& n = Rig::node(*q.setA, Node::Patch, "p"); auto& s = Rig::strip(n, StripType::Instrument, "s"); s.device = "lower"; s.channel = 3; q.go("p");
  q.m(0x92, 60, 127, "upper"); q.m(0x90, 70, 127, "lower"); q.m(0x92, 80, 127, "in:lower"); q.run(0.2); CHECK(q.no(60) && q.no(70) && q.has(80), "device and channel");
  auto& kb = q.ctl("Keys", ControlType::Keyboard); kb.hw.type = Assignment::Note; kb.hw.device = "upper"; s.device = "Keys"; s.channel = 0; q.e.changed();
  q.m(0x82, 80, 0, "lower"); q.m(0x90, 64, 127, "upper"); q.m(0x90, 74, 127, "Keys"); q.run(0.2); CHECK(q.no(80) && q.has(64) && q.has(74), "through a keyboard of the layout; the off still arrives");
  CHECK((q.e.heldNotes("Keys") == std::vector<int>{60, 64, 74}), "held of a keyboard");
}

static void overrides() {
  for (auto o : {RangeOverride::Off, RangeOverride::Replace, RangeOverride::Add}) {
    Rig r; auto& c = Rig::strip(r.root, StripType::Instrument, "c"); c.keyHigh = 59; auto& p = Rig::node(*r.setA, Node::Patch, "p"); auto& s = Rig::strip(p, StripType::Instrument, "s"); s.transpose = 12; s.keyOverride = o;
    r.go("p"); r.m(0x90, 50, 127); r.m(0x90, 70, 127); r.run(0.2);
    CHECK(r.has(82), "outside the concert's range"); CHECK((o == RangeOverride::Replace ? r.no(50) : r.has(50)) && (o == RangeOverride::Off ? r.no(62) : r.has(62)), "override %d", (int)o);
  }
}

static void patchChange() {
  Rig r; auto &a = Rig::node(*r.setA, Node::Patch, "a"), &b = Rig::node(*r.setA, Node::Patch, "b"); auto& c = Rig::strip(r.root, StripType::Instrument, "c"); c.keyHigh = 30;
  Rig::strip(a, StripType::Instrument, "sa"); Rig::strip(b, StripType::Instrument, "sb").transpose = 12; auto& in = Rig::strip(a, StripType::Audio, "in"); in.feedbackProtection = false;
  r.go("a"); r.m(0x90, 60, 127); r.m(0x90, 24, 127); r.run(0.2);
  r.e.selectPatch("b"); CHECK(r.e.currentPatch() == "b", "current"); r.run(0.05); r.m(0x90, 64, 127); r.run(3);
  CHECK(r.has(60) && r.has(24) && r.has(76) && r.no(64) && r.no(72), "held note stays, new note in the new patch: %f %f", r.amp(hz(60)), r.amp(hz(76)));
  CHECK(r.step() < slope(hz(60), AMP) + slope(hz(24), AMP) + slope(hz(76), AMP) + 0.002, "click %f", r.step());
  r.m(0x80, 60, 0); r.run(0.2); CHECK(r.no(60) && r.has(76), "its note-off reaches it");
  r.m(0x80, 64, 0); r.m(0x80, 24, 0); r.run(2);
  // pedal
  r.e.selectPatch("a"); r.run(0.05); r.m(0xB0, 64, 127); r.m(0x90, 60, 127); r.run(0.05); r.m(0x80, 60, 0); r.run(0.05); r.e.selectPatch("b"); r.run(3); CHECK(r.has(60), "sustained note stays");
  r.m(0xB0, 64, 0); r.run(0.2); CHECK(r.no(60), "until the pedal goes up");
  // back while the note still sounds
  r.e.selectPatch("a"); r.run(0.05); r.m(0x90, 60, 127); r.run(0.1); r.e.selectPatch("b"); r.run(0.1); r.e.selectPatch("a"); r.run(0.2); CHECK(r.has(60), "a, b, a"); r.m(0x80, 60, 0); r.run(0.1); CHECK(r.no(60), "off");
  // audio strip: goes on for silencePreviousSec, then fades
  r.inHz = 500; r.inAmp = AMP; r.run(0.2); r.clear(); r.e.selectPatch("b"); r.run(0.9); CHECK(r.amp(500) > AMP * 0.95, "still there %f", r.amp(500)); r.run(0.4); CHECK(r.amp(500) < 1e-4, "silenced %f", r.amp(500));
  CHECK(r.step() < slope(500, AMP) * 1.05, "click %f", r.step());
  r.clear(); r.e.selectPatch("a"); r.run(0.1); CHECK(r.amp(500) > AMP * 0.95 && r.step() < slope(500, AMP) * 1.3, "fades in: %f", r.step());
  // instant silence
  b.instantSilence = true; r.inAmp = 0; r.m(0x90, 60, 127); r.run(0.1); r.clear(); r.e.selectPatch("b"); r.run(0.1); CHECK(r.amp(hz(60), 0.03, 0.1) < 1e-4, "instantly silent"); CHECK(r.step() < slope(hz(60), AMP) * 1.3, "click %f", r.step());
  r.m(0x80, 60, 0); r.e.selectPatch("a"); r.run(0.2); CHECK(r.no(60), "nothing hangs");
  // defer
  b.instantSilence = false; b.defer = true; r.m(0x90, 60, 127); r.run(0.1); r.e.selectPatch("b"); r.run(0.1); CHECK(r.e.currentPatch() == "a" && r.e.pendingPatch() == "b", "deferred");
  r.m(0x90, 62, 127); r.m(0x80, 60, 0); r.run(0.1); CHECK(r.e.currentPatch() == "a" && r.has(62), "another key down"); r.m(0x80, 62, 0); r.run(0.05); r.e.poll(); CHECK(r.e.currentPatch() == "b" && r.e.pendingPatch().empty(), "after the last note");
  r.e.selectPatch("a"); r.run(0.05); r.m(0xB0, 64, 127); r.m(0x90, 60, 127); r.m(0x80, 60, 0); r.run(0.05); r.e.selectPatch("b"); CHECK(r.e.currentPatch() == "b", "the pedal does not hold the change back"); r.m(0xB0, 64, 0); r.run(0.05);
  r.e.selectPatch("a"); r.run(0.05); r.m(0x90, 60, 127); r.run(0.05); r.e.selectPatch("b", true); CHECK(r.e.currentPatch() == "b", "at once when chosen by hand"); r.m(0x80, 60, 0); r.run(0.05);
  // editing: instance survives, a deleted strip fades without a click
  const auto before = r.e.processor("sb", -1); auto& fx = findStrip(*r.root.children[0], "sb")->audioFx; Slot g; g.id = "sonora.utility"; fx.push_back(g); r.m(0x90, 60, 127); r.run(0.1); r.clear(); r.e.changed(); r.run(0.1);
  const auto u = r.e.processor("sb", 0); CHECK(r.e.processor("sb", -1) == before && r.has(72), "kept"); g.id = "sonora.gate"; g.bypass = true; fx.insert(fx.begin(), g); r.e.changed(); r.run(0.1); CHECK(r.e.processor("sb", 1) == u && u, "kept when its slot moves");
  b.strips.clear(); r.clear(); r.e.changed(); r.run(0.2); CHECK(r.no(72) && r.step() < slope(hz(72), AMP) * 1.4, "deleted strip %f", r.step());
  r.m(0x90, 24, 127); r.run(0.1); auto copy = cloneDoc(*r.d); r.e.setConcert(copy.get()); r.d = std::move(copy); r.run(0.1); CHECK(r.has(24), "undo snapshots do not interrupt");
}

static void steps() {   // buttons that move a value, programs of external instruments
  Rig r; auto& p = Rig::node(*r.setA, Node::Patch, "p0"); std::vector<std::vector<uint8_t>> out; r.e.midiOut = [&](const std::string&, const uint8_t* b, size_t n) { out.emplace_back(b, b + n); };
  auto& x = Rig::strip(p, StripType::External, "ext"); x.midiOut = "synth"; x.program = 3; x.input = -1;
  ScreenControl c; c.uid = "stepper"; c.type = ControlType::Button; c.hw.type = Assignment::Cc; c.hw.number = 80; r.root.layout.controls.push_back(c);
  Mapping m; m.kind = Mapping::Strip; m.strip = "ext"; m.param = StripParam::Program; m.step = 1; m.max = 5 / 127.f; r.root.mappings["stepper"] = {m}; r.go("p0"); r.run(0.01); out.clear();
  auto press = [&] { r.m(0xB0, 80, 127); r.run(0.01); r.m(0xB0, 80, 0); r.run(0.01); }; using B = std::vector<uint8_t>; auto last = [&](int k) { return !out.empty() && out.back().size() == 2 && out.back()[0] >> 4 == 0xC && out.back()[1] == k; };
  press(); CHECK(out.size() == 1 && last(4), "one program up"); press(); press(); CHECK(out.size() == 2 && last(5), "stops at the highest"); CHECK(r.e.controlText("stepper") == "6", "%s", r.e.controlText("stepper").c_str());
  auto& k = r.root.mappings["stepper"][0]; k.step = 3; k.min = 2 / 127.f; r.e.changed(); press(); CHECK(last(2), "and from the start"); k.step = 2; k.min = 0; k.stepSize = 2 / 127.f; r.e.changed(); press(); CHECK(last(0), "down by two");
  x.program = 7; r.e.changed(); r.run(0.01); CHECK(last(7), "a program that is edited is sent"); r.e.setControl("stepper", 1); r.run(0.01); CHECK(last(5), "from the screen"); r.e.setControl("stepper", 0); r.run(0.01); CHECK(last(5), "not when let go"); r.e.setControl("stepper", 1); r.run(0.01); CHECK(last(3), "again");
  for (auto kind : {Mapping::Strip, Mapping::AllStrips}) for (int at : {-1, 8, 4096}) { k = {}; k.kind = kind; k.strip = "ext"; k.param = StripParam::SendLevel; k.index = at; r.e.changed(); r.e.setControl("stepper", 1); r.e.controlValue("stepper"); r.e.saveControls(); CHECK(!r.root.mappings["stepper"][0].hasSaved, "nothing to save"); CHECK(r.e.controlTarget("stepper").find("Send") == std::string::npos, "send %d does not exist", at); }
  k = {}; k.kind = Mapping::DoAction; k.action = Action::Tempo; k.step = 1; r.e.setTempo(100); r.e.changed(); press(); r.e.poll(); CHECK(std::fabs(r.e.tempo() - 101) < 0.01, "tempo %f", r.e.tempo()); k.step = 0;
}

static void reloads() {   // the present patch's program change once more
  Rig r; auto& p = Rig::node(*r.setA, Node::Patch, "p0"); p.hasProgram = true; p.program = 9; auto& s = Rig::strip(p, StripType::Instrument, "s"); s.gain = 0.5f; ScreenControl c; c.uid = "f"; c.type = ControlType::FaderV; r.root.layout.controls.push_back(c); Mapping m; m.strip = "s"; r.root.mappings["f"] = {m}; r.d->programChannel = 0; r.go("p0");
  auto again = [&] { r.e.setControl("f", 1); r.e.perform(Action::CurrentProgram, 9 / 127.f); r.run(0.01); r.e.poll(); return r.e.stripGain("s"); }; CHECK(again() != 0.5f, "stays as played"); r.e.settings().reload = true; CHECK(again() == 0.5f, "back as saved: %f", r.e.stripGain("s")); CHECK(!r.e.compareOn(), "and goes on from there");
}

namespace { struct Hosted : Sine, EditedAware {   // keeps its parameter in its own state, as a VST3 does
  float v = 0; int paramCount() const override { return 1; } sonora::ParamInfo paramInfo(int) const override { sonora::ParamInfo p{}; p.id = 7; p.name = "Cut"; p.min = 0; p.max = 1; p.def = 0; return p; }
  void setParam(int, float x) override { v = x; } float getParam(int) const override { return v; }
  size_t saveState(uint8_t* b, size_t n) const override { if (b && n) b[0] = (uint8_t)std::lround(v * 100); return 1; } bool loadState(const uint8_t* b, size_t n) override { if (n) v = b[0] / 100.f; return true; }
  bool takeEdited() override { return false; } bool ownsState() const override { return true; } };
SONORA_REGISTER("test.hosted", Hosted, "Test", "Hosted", true); }
static void hosted() {   // a mapped parameter returns to the value of the concert, not to that of the maker
  Rig r; auto& a = Rig::node(*r.setA, Node::Patch, "a"); Rig::node(*r.setA, Node::Patch, "b"); auto& s = Rig::strip(a, StripType::Instrument, "s"); s.instrument.id = "test.hosted"; s.instrument.params.clear(); s.instrument.state = {30};
  r.ctl("k", ControlType::Knob); Mapping m; m.kind = Mapping::Plugin; m.strip = "s"; m.slot = -1; m.paramId = 7; r.root.mappings["k"] = {m}; r.go("a"); auto at = [&] { return r.e.processor("s", -1)->getParam(7); };
  CHECK(std::fabs(at() - 0.3f) < 1e-4, "as in the concert: %f", at()); r.e.setControl("k", 0.8f); r.run(0.01); CHECK(at() > 0.7f, "moves: %f", at()); { auto c = cloneDoc(*r.d); r.e.keepValues({}, c->root.get()); }
  r.e.selectPatch("b"); r.run(0.1); r.e.selectPatch("a"); r.run(0.1); CHECK(std::fabs(at() - 0.3f) < 1e-4, "and returns: %f", at());
  r.e.setControl("k", 0.8f); r.run(0.01); r.e.keepValues(); r.e.selectPatch("b"); r.run(0.1); r.e.selectPatch("a"); r.run(0.1); CHECK(at() > 0.7f, "saved: stays: %f", at());
}
static void outside() {   // two patches play the same synth outside
  for (int chan : {1, 2}) { Rig r; std::vector<std::vector<uint8_t>> out; r.e.midiOut = [&](const std::string&, const uint8_t* b, size_t n) { out.emplace_back(b, b + n); }; for (auto [n, c] : {std::pair{"a", 1}, {"b", chan}}) { auto& x = Rig::strip(Rig::node(*r.setA, Node::Patch, n), StripType::External, n[0] == 'a' ? "xa" : "xb"); x.midiOut = "synth"; x.midiOutChannel = c; x.program = c; x.input = -1; }
    auto sent = [&](int st, int d1, int d2 = -1) { return std::count_if(out.begin(), out.end(), [&](auto& m) { return m[0] == st && m[1] == d1 && (d2 < 0 || m[2] == d2); }); };
    r.go("a"); r.m(0x90, 60, 100); r.run(0.1); r.m(0xE0, 0, 100); r.m(0xD0, 90, 0); r.run(0.05); r.e.selectPatch("b"); r.run(0.05); r.m(0x80, 60, 0); r.m(0xB0, 64, 127); r.m(0x90, 64, 100); out.clear(); r.run(2.5);
    if (chan == 1) CHECK(!sent(0xB0, 120) && !sent(0xB0, 123) && !sent(0xB0, 64, 0), "the new patch plays on"); else CHECK(sent(0xB0, 120) == 1 && sent(0xE0, 0, 64) == 1 && sent(0xD0, 0) == 1, "the old one is let go: %zu", out.size()); }
  Rig r; std::vector<std::vector<uint8_t>> out; r.e.midiOut = [&](const std::string&, const uint8_t* b, size_t n) { out.emplace_back(b, b + n); }; auto& x = Rig::strip(Rig::node(*r.setA, Node::Patch, "a"), StripType::External, "xa"); x.midiOut = "synth"; x.program = 5; x.input = -1; Rig::node(*r.setA, Node::Patch, "b");
  r.go("a"); r.m(0x90, 60, 100); r.m(0xE0, 0, 100); r.run(0.05); r.e.selectPatch("b"); r.run(0.05); out.clear(); r.m(0xE0, 0, 64); r.run(0.05); CHECK(out.size() == 1 && out[0] == (std::vector<uint8_t>{0xE0, 0, 64}), "the wheel comes back in the old patch: %zu", out.size());
  r.e.selectPatch("a"); r.run(0.05); out.clear(); r.e.resendPrograms("other"); r.run(0.01); CHECK(out.empty(), "not to others"); r.e.resendPrograms("synth"); r.run(0.01); CHECK(out.size() == 1 && out[0] == (std::vector<uint8_t>{0xC0, 5}), "program once more: %zu", out.size());
  std::mutex mx; int got = 0; r.e.setMidiOutDirect([&](const std::string&, const uint8_t*, size_t) { std::lock_guard<std::mutex> l(mx); ++got; }); std::vector<float> z(512); const float* in[2] = {z.data(), z.data()}; float* o[2] = {z.data(), z.data()}; r.m(0x90, 62, 100); r.e.render(in, 2, o, 2, 512); for (int i = 0; i < 500; ++i) { { std::lock_guard<std::mutex> l(mx); if (got) break; } std::this_thread::sleep_for(std::chrono::milliseconds(10)); } r.e.setMidiOutDirect(nullptr); CHECK(got == 1, "sent without the window: %d", got);
}
static void cutoff(const std::string& tmp) {   // a recording that nobody closed; clocks of two devices
  { auto w = sonora::createAudioWriter(tmp + "/cut.wav", {}); std::vector<float> x(2 * 4800, 0.25f); CHECK(w && w->write(x.data(), 4800), "writes"); w->checkpoint(); std::filesystem::copy_file(tmp + "/cut.wav", tmp + "/copy.wav", std::filesystem::copy_options::overwrite_existing);
    std::vector<std::vector<float>> got; int sr = 0; CHECK(sonora::readWholeFile(tmp + "/copy.wav", got, sr) && got.size() == 2 && got[0].size() == 4800 && std::fabs(got[1][4799] - 0.25f) < 1e-4, "complete so far"); w->write(x.data(), 4800); w->close(); CHECK(sonora::readWholeFile(tmp + "/cut.wav", got, sr) && got[0].size() == 9600 && std::fabs(got[0][9599] - 0.25f) < 1e-4, "and goes on"); }
  Rig r; Rig::node(*r.setA, Node::Patch, "p"); r.go("p"); r.block = 100; r.m(0xFA, 0, 0); for (int i = 0; i < 96; ++i) { r.m(0xF8, 0, 0); r.run(600 / SR); r.m(0xF8, 0, 0, "other"); r.run(600 / SR); } CHECK(std::fabs(r.e.tempo() - 100) < 0.5, "one clock leads: %f", r.e.tempo());
  r.run(1.2); for (int i = 0; i < 96; ++i) { r.m(0xF8, 0, 0, "other"); r.run(1000 / SR); } CHECK(std::fabs(r.e.tempo() - 120) < 0.5, "then the other: %f", r.e.tempo());
}
static void leaving() {   // the program ends; a clock starts; several controls are learned
  for (bool arp : {false, true}) { Rig r; std::vector<std::vector<uint8_t>> out; r.e.midiOut = [&](const std::string&, const uint8_t* b, size_t n) { out.emplace_back(b, b + n); }; auto& x = Rig::strip(Rig::node(*r.setA, Node::Patch, "a"), StripType::External, "xa"); x.midiOut = "synth"; x.midiOutChannel = 3; x.input = -1; if (arp) { Slot f; f.id = "osg.arp"; x.midiFx.push_back(f); }
    r.go("a"); r.m(0xB0, 64, 127); r.m(0x90, 60, 100); r.run(0.3); std::map<int, int> on; auto count = [&] { for (auto& m : out) if (m[0] == 0x92 && m[2]) on[m[1]] = 1; else if (m[0] == 0x82 || m[0] == 0x92) on[m[1]] = 0; }; count(); out.clear(); r.e.letGo(); count(); for (auto& [k, v] : on) CHECK(!v, "note %d is let go", k); std::set<int> cc; bool off = !on.empty(); for (auto& m : out) { if (m[0] == 0xB2) cc.insert(m[1]); off |= m[0] == 0x82 || (m[0] == 0x92 && !m[2]); } std::string all; for (auto& m : out) for (auto b : m) all += std::to_string(b) + " "; CHECK(off && (arp || (cc.count(64) && cc.count(123))), "the synth outside is let go: %s", all.c_str()); }
  Rig r; Rig::node(*r.setA, Node::Patch, "a"); r.go("a"); r.e.settings().countIn = true; r.e.changed(); r.m(0xFA, 0, 0); r.run(0.1); CHECK(r.e.playing() && r.e.beats() > 0, "no count-in for a clock from outside: %f", r.e.beats()); r.e.perform(Action::Stop); r.run(0.01); r.e.perform(Action::Play); r.run(0.1); CHECK(r.e.beats() < 0, "but for our own start");
  int n = 0, last = -1; auto learn = [&] { r.e.learn([&](const Assignment& a, const MidiIn&) { ++n; last = a.number; }); }; learn(); r.m(0xB0, 64, 127); r.run(0.01); CHECK(n == 1 && last == 64, "learned"); learn(); r.m(0xB0, 64, 0); r.run(0.01); CHECK(n == 1, "coming up is not the next one"); r.m(0xB0, 65, 0); r.run(0.01); CHECK(n == 2 && last == 65, "another one is"); learn(); r.m(0xB0, 65, 127); r.run(0.01); CHECK(n == 3, "the same once more, pressed");
}
static void tails() {   // the time limit for the previous patch does not hold for instruments, unless they would never end
  for (int kind : {0, 1}) {
    Rig r; auto& a = Rig::node(*r.setA, Node::Patch, "a"); Rig::node(*r.setA, Node::Patch, "b"); auto& s = Rig::strip(a, StripType::Instrument, "s"); if (kind) { Slot f; f.id = "osg.transpose"; if (!sonora::ProcessorRegistry::create(f.id)) f.id = "osg.arp"; s.midiFx.push_back(f); }
    r.e.settings().silencePreviousSec = 0.5; r.go("a"); s.instrument.params.clear(); r.m(0xB0, 64, 127); r.m(0x90, 60, 127); r.run(0.1); r.e.selectPatch("b"); r.run(1.5); CHECK(kind || r.has(60), "held by the pedal"); r.m(0x80, 60, 0); r.m(0xB0, 64, 0); r.run(1); CHECK(r.no(60), "and ends");
  }
}
static void looptempo() {   // a free first take gives the tempo and starts the clock
  Rig r; auto& a = Rig::node(*r.setA, Node::Patch, "a"); auto& s = Rig::strip(a, StripType::Audio, "s"); s.input = 0; Slot l; l.id = "osg.loopback"; s.audioFx.push_back(l); r.go("a"); r.e.setTempo(120); auto p = r.e.processor("s", 0); CHECK(p, "loopback"); if (!p) return;
  auto set = [&](const char* n, float v) { for (int i = 0; i < p->paramCount(); ++i) if (!std::strcmp(p->paramInfo(i).name, n)) p->setParam(p->paramInfo(i).id, v); };
  set("Sync", 0); set("Set Tempo", 1); set("On Clock Start", 1); r.inHz = 300; r.inAmp = AMP; r.run(0.1); set("Record", 1); r.run(3.6); set("Record", 0); r.run(0.5); auto& lp = dynamic_cast<LoopbackApi&>(*p);
  CHECK(std::fabs(r.e.tempo() - 4 * 2 * 60 / lp.length()) < 0.01 && std::fabs(r.e.tempo() - 133.3) < 1, "two bars: %f for %f s", r.e.tempo(), lp.length()); CHECK(r.e.playing() && lp.state() == LoopbackApi::Playing, "clock runs, loop stays"); CHECK(std::fabs(r.e.beats() * 60 / r.e.tempo() - lp.position()) < 0.001, "together: %f %f", r.e.beats(), lp.position());
}

static void layers() {   // a layer that is off, how hard the keyboard must be played, where the hardware stands
  Rig r; auto& p = Rig::node(*r.setA, Node::Patch, "p0"); std::vector<std::vector<uint8_t>> out; r.e.midiOut = [&](const std::string&, const uint8_t* b, size_t n) { out.emplace_back(b, b + n); }; auto& x = Rig::strip(p, StripType::External, "ext"); x.midiOut = "synth"; x.input = -1;
  ScreenControl k; k.uid = "kb"; k.type = ControlType::Keyboard; r.root.layout.controls.push_back(k); ScreenControl f; f.uid = "f"; f.type = ControlType::FaderV; f.hw.type = Assignment::Cc; f.hw.number = 20; r.root.layout.controls.push_back(f); Mapping m; m.strip = "ext"; m.min = 0.3f; m.max = 0.6f; r.root.mappings["f"] = {m}; r.go("p0");
  auto hit = [&](int v) { out.clear(); r.m(0x90, 60, v); r.run(0.01); int got = 0; for (auto& o : out) if (o[0] >> 4 == 9) got = o[2]; r.m(0x80, 60, 0); r.run(0.01); return got; };
  CHECK(hit(40) == 40, "as played"); for (auto& c : r.root.layout.controls) if (c.uid == "kb") c.velocitySensitivity = 1; r.e.changed(); CHECK(hit(40) == 71 && hit(127) == 127 && hit(1) >= 1, "easier: %d", hit(40)); for (auto& c : r.root.layout.controls) c.velocitySensitivity = 0;
  x.layerBypass = true; r.e.changed(); CHECK(hit(90) == 0, "off"); x.layerBypass = false; r.e.changed(); CHECK(hit(90) == 90, "on again");
  CHECK(r.e.hardwareValue("f") < 0, "not moved"); r.m(0xB0, 20, 127); r.run(0.01); CHECK(r.e.hardwareValue("f") == 1 && r.e.controlValue("f") > 0.99f, "hardware at the top");
}

struct Windowed : sonora::Processor, EditedAware {   // like a plug-in with a window of its own
  static inline bool touched = false;
  void prepare(double, int) override {} void process(sonora::AudioBuf&, const sonora::AudioBuf*, const sonora::MidiBuf&, sonora::MidiBuf&, const sonora::TransportInfo&) override {}
  int paramCount() const override { return 0; } sonora::ParamInfo paramInfo(int) const override { return {}; } void setParam(int, float) override {} float getParam(int) const override { return 0; }
  size_t saveState(uint8_t*, size_t) const override { return 0; } bool loadState(const uint8_t*, size_t) override { return true; } bool takeEdited() override { return std::exchange(touched, false); } bool ownsState() const override { return true; }
};
static void edited() {
  sonora::ProcessorRegistry::add({"test.windowed", "Test", "Windowed", true, []() -> std::unique_ptr<sonora::Processor> { return std::make_unique<Windowed>(); }});
  Rig r; auto& p = Rig::node(*r.setA, Node::Patch, "p0"); auto& x = Rig::strip(p, StripType::Instrument, "w"); x.instrument.id = "test.windowed"; r.go("p0"); r.e.takeMoved(); CHECK(!r.e.takeMoved(), "at rest"); Windowed::touched = true; CHECK(r.e.takeMoved() && !r.e.takeMoved(), "an edit in its own window is a change");
}

static void lost() {   // a device or a drive that goes away
  Rig r; auto& p = Rig::node(*r.setA, Node::Patch, "p0"); Rig::strip(p, StripType::Instrument, "s"); r.go("p0"); r.m(0x90, 60, 100); r.m(0xB0, 64, 127); r.m(0x90, 64, 100, "other"); r.run(0.2); CHECK(r.amp(hz(60)) > 0.05 && r.amp(hz(64)) > 0.05, "both sound");
  r.e.release("kbd"); r.run(0.6); CHECK(r.amp(hz(60)) < 0.01 && r.amp(hz(64)) > 0.05, "only what the lost one held: %f %f", r.amp(hz(60)), r.amp(hz(64))); r.m(0x80, 64, 0, "other"); r.run(0.6); CHECK(r.amp(hz(64)) < 0.01, "the pedal is up");
#ifndef _WIN32
  rlimit was; getrlimit(RLIMIT_FSIZE, &was); std::signal(SIGXFSZ, SIG_IGN); rlimit small = was; small.rlim_cur = 100000; const auto dir = std::filesystem::temp_directory_path() / "openstage-full"; r.e.settings().recordDir = dir.string();
  setrlimit(RLIMIT_FSIZE, &small); r.e.perform(Action::Record); CHECK(r.e.recording(), "starts"); for (int i = 0; i < 200 && r.e.recording(); ++i) { r.run(0.1); std::this_thread::sleep_for(std::chrono::milliseconds(10)); } setrlimit(RLIMIT_FSIZE, &was); r.run(0.05);
  CHECK(!r.e.recording() && !r.e.lastError().empty(), "says so"); r.e.perform(Action::Record); CHECK(r.e.recording() && r.e.lastError().empty(), "again"); r.run(0.1); r.e.perform(Action::Record, 0); CHECK(!r.e.recording(), "stops"); std::filesystem::remove_all(dir);
#endif
}

static void ahead() {   // every patch is loaded before it is chosen
  Rig r; for (int i = 0; i < 9; ++i) { auto& p = Rig::node(i < 5 ? *r.setA : *r.setB, Node::Patch, ("p" + std::to_string(i)).c_str()); Rig::strip(p, StripType::Instrument, ("s" + std::to_string(i)).c_str()); }
  r.e.setConcert(r.d.get()); r.e.selectPatch("p2"); CHECK(!r.e.processor("s8", -1), "not yet"); r.e.poll(); CHECK(r.e.processor("s3", -1) && !r.e.processor("s8", -1), "nearest first"); for (int i = 0; i < 12; ++i) r.e.poll(); for (int i = 0; i < 9; ++i) CHECK(r.e.processor("s" + std::to_string(i), -1), "patch %d", i);
  // clicks one by one, and together
  auto& m = r.d->metronome; m.gain = 1; m.bar = m.beat = true; m.division = false; m.barNote = 91; m.beatNote = 67; for (bool poly : {false, true}) { m.poly = poly; r.e.changed(); r.e.perform(Action::Metronome, 0); r.e.perform(Action::Stop); r.run(0.2); r.e.perform(Action::Metronome, 1); r.e.perform(Action::Play); r.clear(); r.run(0.05); const double hi = r.amp(hz(91), 0, 0.05), lo = r.amp(hz(67), 0, 0.05); CHECK(hi > 0.05 && (lo > hi / 3) == poly, "%d: %f %f", poly, hi, lo); }
}

static void programs() {
  Rig r; std::vector<Node*> p; for (auto* n : {"p0", "p1", "p2"}) { p.push_back(&Rig::node(*r.setA, Node::Patch, n)); p.back()->hasProgram = true; p.back()->program = (int)p.size() - 1; } auto& q = Rig::node(*r.setB, Node::Patch, "q"); q.hasProgram = q.hasBank = true; q.program = 1; q.bank = 2;
  std::vector<std::vector<uint8_t>> out; r.e.midiOut = [&](const std::string& port, const uint8_t* b, size_t n) { CHECK(port == "synth", "%s", port.c_str()); out.emplace_back(b, b + n); };
  auto& x = Rig::strip(r.root, StripType::External, "ext"); x.midiOut = "synth"; x.midiOutChannel = 5; x.program = 9; x.input = -1; int changes = 0; r.e.onPatchChanged = [&](const std::string&) { ++changes; };
  r.go("p0"); CHECK(out.size() == 1 && out[0] == std::vector<uint8_t>({0xC4, 9}), "its own program first"); out.clear();
  r.m(0xC0, 2, 0); r.run(0.01); CHECK(r.e.currentPatch() == "p2" && changes == 1, "program change"); r.m(0xB0, 0, 0); r.m(0xB0, 32, 2); r.m(0xC0, 1, 0); r.run(0.01); CHECK(r.e.currentPatch() == "q", "with bank: %s", r.e.currentPatch().c_str());
  CHECK(out.empty(), "used ones are not passed on"); r.m(0xC0, 77, 0); r.m(0x90, 60, 100); r.run(0.01);
  CHECK(out.size() == 4 && out[2] == std::vector<uint8_t>({0xC4, 77}) && out[3] == std::vector<uint8_t>({0x94, 60, 100}), "unused goes to the external strip");
  r.d->programChannel = 2; r.e.changed(); r.m(0xC0, 0, 0); r.run(0.01); CHECK(r.e.currentPatch() == "q", "other channel");
  r.e.perform(Action::PrevSet); CHECK(r.e.currentPatch() == "p0", "set"); r.e.perform(Action::NextPatch); CHECK(r.e.currentPatch() == "p1", "next"); p[2]->skip = true; r.e.changed(); r.e.perform(Action::NextPatch); CHECK(r.e.currentPatch() == "q", "skips");
  r.e.perform(Action::Minus10); CHECK(r.e.currentPatch() == "p0", "-10"); r.e.selectPatch("p2"); r.e.perform(Action::PrevPatch); CHECK(r.e.currentPatch() == "p1", "from a skipped one back"); r.e.selectPatch("p2"); r.e.perform(Action::NextPatch); CHECK(r.e.currentPatch() == "q", "and on");
}

static void controls() {
  Rig r; auto &a = Rig::node(*r.setA, Node::Patch, "a"), &b = Rig::node(*r.setA, Node::Patch, "b"); auto &s = Rig::strip(a, StripType::Instrument, "s"), &z = Rig::strip(b, StripType::Instrument, "z"); s.volumeCc = false; (void)z;
  auto& k = r.ctl("knob", ControlType::Knob, 20); Mapping v; v.strip = "s"; r.root.mappings["knob"] = {v};
  r.go("a"); CHECK(std::fabs(r.e.controlValue("knob") - 90 / 127.) < 0.0005, "shows the fader: %f", r.e.controlValue("knob")); CHECK(r.e.controlText("knob") == "0.0 dB" && r.e.controlTarget("knob") == "Volume", "%s", r.e.controlText("knob").c_str());
  r.e.setControl("knob", 0.5f); CHECK(r.e.controlText("knob") == "-6.1 dB" && r.e.controlValue("knob") == 0.5f, "%s", r.e.controlText("knob").c_str());
  r.m(0x90, 60, 127); r.run(0.2); CHECK(r.has(60, AMP / 2), "%f", r.amp(hz(60)));
  r.m(0xB0, 20, 127); r.run(0.2); CHECK(r.has(60, AMP * 2), "jump: hardware 127 = +6 dB"); CHECK(r.e.controlText("knob") == "6.0 dB", "text");
  // pickup and relative
  k.hwMove = HwMove::Pickup; r.e.changed(); r.e.setControl("knob", 0.5f); r.m(0xB0, 20, 110); r.run(0.01); CHECK(r.e.controlValue("knob") == 0.5f, "waits: %f", r.e.controlValue("knob")); r.m(0xB0, 20, 60); r.run(0.01); CHECK(std::fabs(r.e.controlValue("knob") - 60 / 127.f) < 1e-3, "picked up"); r.m(0xB0, 20, 90); r.run(0.01); CHECK(std::fabs(r.e.controlValue("knob") - 90 / 127.f) < 1e-3, "follows");
  k.hwMove = HwMove::Relative; r.e.changed(); r.e.setControl("knob", 0.2f); r.m(0xB0, 20, 100); r.run(0.01); const float rel = r.e.controlValue("knob"); CHECK(rel > 0.2f && rel < 0.6f, "relative %f", rel); r.m(0xB0, 20, 127); r.run(0.01); CHECK(r.e.controlValue("knob") > 0.99f, "arrives");
  k.hw.mode = Assignment::RelativeTwos; r.e.changed(); r.e.setControl("knob", 0.5f); r.m(0xB0, 20, 127); r.m(0xB0, 20, 126); r.run(0.01); CHECK(std::fabs(r.e.controlValue("knob") - (0.5f - 3 / 127.f)) < 1e-3, "endless knob %f", r.e.controlValue("knob"));
  k.hw.mode = Assignment::Absolute; k.hwMove = HwMove::Jump;
  // several mappings, range, inversion, plug-in parameter, curve, override per patch
  Mapping g; g.kind = Mapping::Plugin; g.strip = "s"; g.slot = -1; g.paramId = 7; g.min = 1; g.max = 0.5f; r.root.mappings["knob"] = {g, v}; r.e.changed(); r.e.setControl("knob", 1);
  CHECK(std::fabs(r.e.processor("s", -1)->getParam(7) - 1) < 1e-4 && r.e.controlText("knob") == "1.00 x" && r.e.controlTarget("knob") == "Gain", "inverted range %s", r.e.controlText("knob").c_str());
  r.e.setControl("knob", 0); CHECK(r.e.processor("s", -1)->getParam(7) == 2, "other end"); r.e.processor("s", -1)->setParam(7, 1.5f); CHECK(std::fabs(r.e.controlValue("knob") - 0.5f) < 0.01, "follows the plug-in %f", r.e.controlValue("knob"));
  std::vector<std::string> moved; r.e.onControl = [&](const ControlValue& c) { moved.push_back(c.control); }; r.e.poll(); CHECK(moved == std::vector<std::string>{"knob"}, "onControl"); r.e.poll(); CHECK(moved.size() == 1, "once");
  // on patch change
  Mapping w; w.strip = "z"; w.onPatch = OnPatch::Reset; w.saved = 0.5f; w.hasSaved = true; b.mappings["knob"] = {w}; r.e.changed(); r.e.selectPatch("b"); CHECK(r.e.controlText("knob") == "-6.1 dB", "reset to saved %s", r.e.controlText("knob").c_str());
  b.mappings["knob"][0].onPatch = OnPatch::Setting; b.mappings["knob"][0].hasSaved = false; r.e.selectPatch("a"); r.e.changed(); r.e.selectPatch("b"); const auto asSaved = r.e.controlText("knob"); r.e.setControl("knob", 1); CHECK(r.e.controlText("knob") != asSaved, "moved"); r.e.selectPatch("a"); r.e.selectPatch("b"); CHECK(r.e.controlText("knob") == asSaved, "back by default: %s, not %s", asSaved.c_str(), r.e.controlText("knob").c_str());
  b.mappings["knob"][0].hasSaved = true;
  b.mappings["knob"][0].onPatch = OnPatch::Keep; r.e.selectPatch("a"); r.e.changed(); r.e.selectPatch("b"); r.e.setControl("knob", 1); r.e.selectPatch("a"); r.e.selectPatch("b"); CHECK(r.e.controlText("knob") == "6.0 dB", "keep");
  b.mappings["knob"][0].onPatch = OnPatch::MatchHardware; r.e.selectPatch("a"); r.m(0xB0, 20, 0); r.run(0.01); r.e.selectPatch("b"); CHECK(r.e.controlText("knob") == "-inf dB", "match hardware %s", r.e.controlText("knob").c_str());
  r.e.setControl("knob", 0.25f); r.e.saveControls(); CHECK(b.mappings["knob"][0].saved == 0.25f, "saved %f", b.mappings["knob"][0].saved); r.e.setControl("knob", 1); r.e.resetControl("knob"); CHECK(std::fabs(r.e.controlValue("knob") - 0.25f) < 1e-3, "reset"); r.e.selectPatch("a");
  // thru: a wheel reaches the strips, mapped or not, unless it is told not to; screen wheel as well
  auto& wh = r.ctl("bend", ControlType::PitchWheel); wh.hw.type = Assignment::PitchBend; r.root.mappings.erase("knob"); r.e.setStripGain("s", 1); r.e.processor("s", -1)->setParam(7, 1); r.e.changed(); r.m(0xE0, 127, 127); r.run(0.2); CHECK(r.has(62), "thru");
  r.e.setControl("bend", 0.5f); r.run(0.2); CHECK(r.has(60), "from the screen"); Mapping pan; pan.strip = "s"; pan.param = StripParam::Pan; r.root.mappings["bend"] = {pan}; r.e.changed(); r.m(0xE0, 0, 0); r.run(0.2); CHECK(r.has(58) && r.e.controlText("bend") == "L64", "mapped: still passed on, %s", r.e.controlText("bend").c_str());
  wh.hw.thruAuto = false; r.e.changed(); r.m(0xE0, 0, 64); r.run(0.2); CHECK(r.has(58), "never"); wh.hw.thruAuto = true; r.e.changed(); r.m(0xE0, 0, 64); r.run(0.2); CHECK(r.has(60), "back in the middle");
  { auto& kn = r.ctl("tone", ControlType::Knob, 74); s.transforms = {{74, -1}}; r.e.changed(); r.m(0xB0, 74, 127); r.run(0.2); CHECK(r.has(60) && r.e.controlValue("tone") > 0.99f, "an ordinary controller stops at its control"); kn.hw.thruAlways = true; r.e.changed(); r.m(0xB0, 74, 127); r.run(0.2); CHECK(r.has(62), "always"); r.m(0xB0, 74, 64); s.transforms.clear(); r.m(0xE0, 0, 64); r.run(0.2); r.e.changed(); }
  // CC to a strip, all strips
  r.e.setControl("bend", 0.5f); Mapping cc; cc.strip = "s"; cc.param = StripParam::MidiCc; cc.index = -1; r.root.mappings["knob"] = {cc}; r.e.changed(); r.e.setControl("knob", 1); r.run(0.2); CHECK(r.has(62), "controller target"); r.e.setControl("knob", 0.5f);
  Mapping all; all.kind = Mapping::AllStrips; all.param = StripParam::Mute; r.root.mappings["knob"] = {all}; r.e.changed(); r.e.setControl("knob", 1); r.run(0.2); CHECK(r.amp(hz(60)) < 1e-3 && r.e.controlText("knob") == "On", "all strips"); r.e.setControl("knob", 0);
  // buttons and actions
  auto& bt = r.ctl("btn", ControlType::Button); bt.hw.type = Assignment::Note; bt.hw.number = 36; bt.hw.mode = Assignment::Momentary; bt.hw.feedbackPort = "pads"; Mapping act; act.kind = Mapping::DoAction; act.action = Action::Metronome; r.root.mappings["btn"] = {act};
  std::vector<uint8_t> fb; r.e.midiOut = [&](const std::string& p, const uint8_t* d, size_t n) { if (p == "pads") fb.assign(d, d + n); }; r.e.changed(); r.e.poll();
  r.m(0x90, 36, 100); r.run(0.01); r.m(0x80, 36, 0); r.run(0.01); CHECK(r.e.metronomeOn() && r.e.controlValue("btn") == 1 && r.e.controlText("btn") == "On", "press toggles"); CHECK((fb == std::vector<uint8_t>{0x90, 36, 127}), "lamp"); r.m(0x90, 36, 100); r.m(0x80, 36, 0); r.run(0.01); CHECK(!r.e.metronomeOn(), "again");
  r.root.mappings["btn"][0].action = Action::NextPatch; r.e.changed(); r.m(0x90, 36, 100); r.run(0.01); CHECK(r.e.currentPatch() == "b", "next patch from a pad"); r.e.selectPatch("a"); r.e.setControl("btn", 1); CHECK(r.e.currentPatch() == "b", "from the screen");
  r.root.mappings["btn"][0].action = Action::PatchName; r.e.changed(); CHECK(r.e.controlText("btn") == "b", "name"); r.root.mappings["btn"][0].action = Action::Tempo; r.e.changed(); r.e.setTempo(99); CHECK(r.e.controlText("btn") == "99.0 BPM", "tempo text");
  for (int k = 0; k < (int)Action::Count; ++k) { r.root.mappings["btn"][0].action = (Action)k; r.e.changed(); CHECK(k == 0 || !r.e.controlTarget("btn").empty(), "action %d has a name", k); r.e.controlText("btn"); }
  // single-message button, pad velocity
  Mapping mu; mu.strip = "z"; mu.param = StripParam::Volume; mu.useVelocity = true; mu.min = 0; mu.max = 1; bt.type = ControlType::DrumPad; r.root.mappings["btn"] = {mu}; r.e.changed(); r.m(0x90, 36, 127); r.run(0.01); CHECK(r.e.controlText("btn") == "6.0 dB", "velocity"); r.m(0x80, 36, 0); r.m(0x90, 36, 64); r.run(0.01); CHECK(r.e.controlText("btn") == "-5.9 dB", "velocity %s", r.e.controlText("btn").c_str());
  // learn
  Assignment got; r.e.learn([&](const Assignment& x, const MidiIn&) { got = x; }); r.m(0xB3, 44, 9); r.run(0.01); CHECK(got.type == Assignment::Cc && got.number == 44 && got.channel == 4 && got.device == "kbd", "learn");
  int seen = 0; bool used = true; r.e.onMidi = [&](const MidiIn&, bool u) { ++seen; used = u; }; r.m(0xC0, 5, 0); r.run(0.01); CHECK(seen == 1 && !used, "monitor");
  // compare
  r.e.selectPatch("a"); r.e.processor("s", -1)->setParam(7, 0.5f); r.e.perform(Action::ComparePatch); CHECK(r.e.compareOn() && r.e.processor("s", -1)->getParam(7) == 1, "saved"); r.e.perform(Action::ComparePatch, 0); CHECK(!r.e.compareOn() && r.e.processor("s", -1)->getParam(7) == 0.5f, "edited");
}

static void clocks() {
  Rig r; auto& p = Rig::node(*r.setA, Node::Patch, "p"); auto& s = Rig::strip(p, StripType::Instrument, "s"); r.go("p"); p.hasTempo = true; p.tempo = 90; Rig::node(*r.setA, Node::Patch, "q"); r.e.selectPatch("q"); r.e.setTempo(130);
  r.e.selectPatch("p"); CHECK(r.e.tempo() == 90, "patch tempo"); r.e.selectPatch("q"); CHECK(r.e.tempo() == 90, "stays where the patch does not ask"); r.e.setTempo(101); r.e.selectPatch("p"); CHECK(r.e.tempo() == 90, "asked again"); r.e.selectPatch("q"); r.root.hasTempo = true; r.root.tempo = 77; r.e.changed(); CHECK(r.e.tempo() == 77, "the concert's when edited"); r.e.setTempo(120);
  r.e.perform(Action::Play); r.run(1); CHECK(r.e.playing() && std::fabs(r.e.beats() - 2) < 0.01, "beats %f", r.e.beats()); r.e.perform(Action::Stop); r.run(0.01); CHECK(!r.e.playing(), "stop");
  // metronome: accents on the bar, at the right moments
  r.d->metronome.gain = 1; r.d->metronome.division = false; r.e.changed(); r.run(0.3); r.e.perform(Action::Metronome); r.clear(); r.run(2.2);
  for (int k = 0; k < 4; ++k) { double e0 = 0, e1 = 0; const size_t at = (size_t)(k * 0.5 * SR); for (size_t i = 0; i < 480; ++i) { e1 += std::fabs(r.o[0][at + i]); if (at) e0 += std::fabs(r.o[0][at - 480 + i]); } CHECK(e1 > 50 && e0 < 0.01, "click %d: %f before %f", k, e1, e0); }
  CHECK(r.amp(hz(91), 0.0001, 0.05) > 3 * r.amp(hz(91), 0.5, 0.55), "bar click is another note"); r.e.perform(Action::Metronome); r.e.perform(Action::Stop); r.run(0.5);
  r.e.settings().countIn = true; r.e.poll(); r.e.perform(Action::Play); r.run(1.9); CHECK(r.e.beats() < 0, "count-in %f", r.e.beats()); r.run(0.6); CHECK(std::fabs(r.e.beats() - 1) < 0.01, "then from one %f", r.e.beats()); r.e.perform(Action::Stop); r.run(0.01);
  // MIDI clock at 100 bpm, block-accurate
  r.block = 100; r.m(0xFA, 0, 0); for (int i = 0; i < 96; ++i) { r.m(0xF8, 0, 0); r.run(1200 / SR); } CHECK(std::fabs(r.e.tempo() - 100) < 0.2 && r.e.playing(), "clock %f", r.e.tempo()); CHECK(std::fabs(r.e.beats() - 4) < 0.05, "in step %f", r.e.beats()); r.m(0xFC, 0, 0); r.run(0.01); CHECK(!r.e.playing(), "clock stop"); r.e.setMidiClockIn(false); r.m(0xFA, 0, 0); r.run(0.01); CHECK(!r.e.playing(), "clock ignored"); r.e.setMidiClockIn(true);
  // tuning
  r.block = 128; r.e.selectPatch("p"); r.root.hasTuning = true; r.root.tuningMode = 1; r.root.rootKey = 2; r.root.tuning[7] = 50; r.e.changed(); r.m(0x90, 69, 127); r.m(0x90, 62, 127); r.run(0.6);
  CHECK(std::fabs(r.amp(440 * std::pow(2, 0.5 / 12), -0.4) - AMP) < 0.005 && std::fabs(r.amp(hz(62), -0.4) - AMP) < 0.005, "scale tuning"); r.e.perform(Action::MasterTuning, 1); r.run(0.6); CHECK(std::fabs(r.amp(hz(63), -0.4) - AMP) < 0.005, "+100 cents"); s.ignoreTuning = true; r.e.changed(); r.run(0.6); CHECK(std::fabs(r.amp(hz(62), -0.4) - AMP) < 0.005, "ignored");
  // tuner
  r.inHz = 442; r.inAmp = 0.2f; r.e.setTuner(true, 0); r.run(0.2); r.e.tuner(); r.run(0.1); const auto t = r.e.tuner(); CHECK(t.valid && t.note == 69 && std::fabs(t.cents - 7.85) < 1, "tuner %d %f", t.note, t.cents);
  // panic
  r.e.perform(Action::Panic); r.inAmp = 0; r.run(0.2); CHECK(r.no(62) && r.no(69) && r.e.heldNotes("").empty(), "panic");
}

static void audioIn(const std::string& tmp) {
  Rig r; auto& p = Rig::node(*r.setA, Node::Patch, "p"); auto& s = Rig::strip(p, StripType::Audio, "s"); r.go("p"); r.inHz = 300; r.inAmp = 0.05f; r.run(0.2); CHECK(std::fabs(r.amp(300) - 0.05) < 0.002, "through");
  r.e.settings().recordDir = tmp; r.e.perform(Action::Record); CHECK(r.e.recording(), "%s", r.e.lastError().c_str()); r.run(0.5); r.e.perform(Action::Record, 0); std::vector<std::vector<float>> w; int sr = 0;
  CHECK(sonora::readWholeFile(r.e.recordFile(), w, sr) && sr == 48000 && w.size() == 2 && w[0].size() == 24000, "%zu", w.empty() ? 0 : w[0].size()); if (w.size() == 2) { double e = 0; for (size_t i = 0; i < w[0].size(); ++i) e = std::max(e, (double)std::fabs(w[0][i] - r.o[0][r.o[0].size() - 24000 + i])); CHECK(e < 1e-5, "file = output: %g", e); }
  { r.e.perform(Action::Record); const auto one = r.e.recordFile(); r.run(0.5); r.e.prepareOffline(44100, 512); CHECK(r.e.recording(), "goes on at another rate"); const auto two = r.e.recordFile(); r.run(0.2); r.e.perform(Action::Record, 0); r.e.prepareOffline(SR, 512); r.run(0.1);
    std::vector<std::vector<float>> x; int k = 0; CHECK(one != two && sonora::readWholeFile(one, x, k) && k == 48000 && x[0].size() == 24000, "the first part"); CHECK(sonora::readWholeFile(two, x, k) && k == 44100 && !x[0].empty(), "the rest: %d", k); }
  r.e.settings().recordOut = 1; r.e.changed(); r.run(0.1); r.e.perform(Action::Record); r.run(0.5); r.e.perform(Action::Record, 0); CHECK(sonora::readWholeFile(r.e.recordFile(), w, sr) && w.size() == 2, "second pair"); if (w.size() == 2) { float top = 0; for (float x : w[0]) top = std::max(top, std::fabs(x)); CHECK(top == 0, "outputs 3 and 4 are silent here: %g", top); } r.e.settings().recordOut = 0; r.e.changed();
  r.inAmp = 0.9f; r.run(1.5); CHECK(r.e.feedbackMuted("s") && r.amp(300) < 1e-3, "feedback closes the strip"); r.inAmp = 0; r.run(2.5); CHECK(!r.e.feedbackMuted("s"), "and opens again"); s.feedbackProtection = false; r.inAmp = 0.9f; r.e.changed(); r.run(1.5); CHECK(r.amp(300) > 0.8, "off");
  r.inAmp = 0;
}

static void tunerMute() {   // the first audio strip of the patch is heard by the tuner and by nobody else; the second goes on
  Rig r; auto& p = Rig::node(*r.setA, Node::Patch, "p"); Rig::strip(p, StripType::Audio, "one"); auto& two = Rig::strip(p, StripType::Audio, "two"); two.gain = 0.5f; r.go("p"); r.inHz = 440; r.inAmp = 0.1f; r.run(0.3); const double both = r.amp(440);
  r.e.setTuner(true); r.run(0.4); CHECK(std::fabs(r.amp(440) - both / 3) < 0.003, "only the second: %f of %f", r.amp(440), both); r.e.tuner(); r.run(0.1); CHECK(r.e.tuner().valid && r.e.tuner().note == 69, "hears it");
  r.e.setTuner(true, 0); r.run(0.4); CHECK(r.amp(440) < 1e-3, "every strip of a chosen input"); r.e.setTuner(false); r.run(0.4); CHECK(std::fabs(r.amp(440) - both) < 0.003, "back"); r.inAmp = 0;
}

static void alias() {
  Rig r; auto &a = Rig::node(*r.setA, Node::Patch, "a"), &b = Rig::node(*r.setA, Node::Patch, "b"); Rig::strip(a, StripType::Instrument, "s"); auto& x = Rig::strip(b, StripType::Instrument, "x"); x.aliasOf = "s"; x.transpose = 12; x.gain = 0.5f;
  const int n = Sine::made; r.go("a"); r.e.poll(); r.e.poll(); r.m(0x90, 60, 127); r.run(0.1); r.e.selectPatch("b"); r.m(0x90, 60, 127); r.run(0.1); r.m(0x90, 64, 127); r.run(0.2);
  CHECK(Sine::made == n + 1 && r.e.processor("x", -1) == r.e.processor("s", -1), "one instrument"); CHECK(r.has(76, AMP / 2) && r.has(60, AMP / 2), "alias plays it %f", r.amp(hz(76)));
  r.m(0x80, 60, 0); r.run(3); CHECK(r.has(76, AMP / 2) && r.no(60), "the end of the old patch leaves the shared instrument alone");
}

// Control thread changes patches, edits and moves controls while another renders and a third plays.
static void stress() {
  ConcertDoc d; d.root = std::make_unique<Node>(); auto& root = *d.root; root.kind = Node::Concert; root.uid = "root"; root.hasLayout = true;
  Rig::strip(root, StripType::Master, "m"); ScreenControl k; k.uid = "k"; k.hw.type = Assignment::Cc; k.hw.number = 20; root.layout.controls = {k}; std::vector<std::string> ids;
  const char* inst[] = {"test.sine", "sonora.synth", "sonora.fm", "sonora.organ"}; const char* fx[] = {"sonora.delay", "sonora.chorus", "sonora.eq8", "osg.loopback"}; const char* mfx[] = {"osg.arp", "osg.chord", "osg.transpose", "osg.random"};
  for (int i = 0; i < 6; ++i) { auto& p = Rig::node(root, Node::Patch, ("p" + std::to_string(i)).c_str()); ids.push_back(p.uid); for (int j = 0; j < 2; ++j) { const std::string u = p.uid + "s" + std::to_string(j); auto& s = Rig::strip(p, j ? StripType::Audio : StripType::Instrument, u.c_str()); if (!j) { s.instrument.id = inst[i % 4]; Slot m; m.id = mfx[i % 4]; s.midiFx = {m}; Mapping q; q.strip = u; p.mappings["k"] = {q}; } Slot f; f.id = fx[(i + j) % 4]; s.audioFx = {f}; s.sends = {{1, 0.2f}}; } Rig::strip(p, StripType::Aux, (p.uid + "x").c_str()).input = 1; }
  LiveEngine e; e.settings().silencePreviousSec = 0.05; e.prepareOffline(SR, 128); e.setConcert(&d); std::atomic<bool> quit{false}; std::atomic<int> bad{0};
  std::thread audio([&] { std::vector<float> a(256), b(256), in(256, 0.01f); while (!quit) { const float* i[2] = {in.data(), in.data()}; float* o[2] = {a.data(), b.data()}; e.render(i, 2, o, 2, 200); for (float x : a) if (!std::isfinite(x) || std::fabs(x) > 50) ++bad; } });
  std::thread keys([&] { for (int i = 0; !quit; ++i) { e.midi({"kbd", (uint8_t)(i & 1 ? 0x80 : 0x90), (uint8_t)(40 + i / 2 % 40), 100}); if (i % 7 == 0) e.midi({"pads", 0xB0, 20, (uint8_t)(i & 127)}); if (i % 64 == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1)); } });
  std::string changed; e.onPatchChanged = [&](const std::string& u) { changed = u; };
  for (int i = 0; i < 400; ++i) { e.selectPatch(ids[(size_t)(i * 7 % 6)]); e.setControl("k", (float)(i % 100) / 100); if (i % 5 == 0) { auto* s = findStrip(root, ids[(size_t)(i % 6)] + "s0"); s->gain = (float)(i % 9) / 9; if (i % 25 == 0) s->audioFx.size() > 1 ? s->audioFx.pop_back() : s->audioFx.push_back(s->audioFx[0]); e.changed(); } e.poll(); std::this_thread::sleep_for(std::chrono::microseconds(500)); }
  quit = true; audio.join(); keys.join(); CHECK(!bad, "%d bad samples", bad.load()); CHECK(!changed.empty(), "patches changed");
  // the driver without hardware
  std::string err; CHECK(e.openAudio("null", {}, &err), "%s", err.c_str()); const double b0 = e.beats(); std::this_thread::sleep_for(std::chrono::milliseconds(200)); CHECK(e.beats() - b0 > 0.2 && e.driver()->isRunning(), "null driver runs"); e.selectPatch(ids[1]); e.closeAudio(); CHECK(!e.openAudio("nonsense", {}, &err) && !err.empty(), "error");
}

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv); std::setlocale(LC_NUMERIC, "C");
  const auto tmp = std::filesystem::temp_directory_path() / ("openstage-live-" + newUid()); std::filesystem::create_directories(tmp);
  if (argc < 2) { levels(); routing(); notes(); overrides(); patchChange(); programs(); steps(); reloads(); layers(); edited(); lost(); ahead(); tails(); hosted(); outside(); cutoff(tmp.string()); leaving(); looptempo(); controls(); clocks(); audioIn(tmp.string()); tunerMute(); alias(); }
  stress();
  std::filesystem::remove_all(tmp);
  std::puts(fails ? "live FAILED" : "live ok"); return fails != 0;
}
