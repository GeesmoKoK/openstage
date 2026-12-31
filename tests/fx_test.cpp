// The osg.* processors on their own: timing in samples, levels, pitch.
#include <QTemporaryDir>
#include <QCoreApplication>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <thread>
#include "audio_file.h"
#include "live/live_engine.h"
#include "live/processors.h"
#include "live/midi_file.h"
#include "sonora/dsp_api.h"
#include "sonora/processor_registry.h"
using namespace osg;
static int fails = 0;
#define CHECK(x, ...) do { if (!(x)) { ++fails; std::printf("%s:%d: %s   ", __FILE__, __LINE__, #x); std::printf(__VA_ARGS__); std::puts(""); } } while (0)
constexpr double SR = 48000;
struct Hit { long at; int st, a, b; };

struct Rig {
  std::unique_ptr<sonora::Processor> p; std::vector<Hit> in, out; std::vector<float> o[2], x; long t = 0; double ppq = 0, bpm = 120; bool playing = false; int block = 256;
  explicit Rig(const char* id) : p(sonora::ProcessorRegistry::create(id)) { if (auto* f = dynamic_cast<OfflineAware*>(p.get())) f->setOffline(true); p->prepare(SR, 512); }
  void set(const char* name, float v) { for (int i = 0; i < p->paramCount(); ++i) if (auto q = p->paramInfo(i); std::string(q.name) == name) { p->setParam(q.id, v); return; } CHECK(false, "no parameter %s", name); }
  float get(const char* name) { for (int i = 0; i < p->paramCount(); ++i) if (auto q = p->paramInfo(i); std::string(q.name) == name) return p->getParam(q.id); return -999; }
  void on(int n, int v = 100, double sec = 0) { in.push_back({t + std::lround(sec * SR), 0x90, n, v}); }
  void off(int n, double sec = 0) { in.push_back({t + std::lround(sec * SR), 0x80, n, 0}); }
  void run(double sec) {
    for (long end = t + std::lround(sec * SR); t < end;) {
      const int n = (int)std::min<long>(block, end - t); sonora::MidiEvent a[256], b[1024]; sonora::MidiBuf mi{a, 0, 256}, mo{b, 0, 1024};
      std::stable_sort(in.begin(), in.end(), [](auto& p, auto& q) { return p.at < q.at; });
      while (!in.empty() && in[0].at < t + n) { sonora::midiPush(mi, {(uint32_t)(in[0].at - t), (uint8_t)in[0].st, (uint8_t)in[0].a, (uint8_t)in[0].b, nullptr, 0}); in.erase(in.begin()); }
      const size_t k = o[0].size(); sonora::AudioBuf buf{}; buf.nch = 2; buf.nframes = n; for (int c = 0; c < 2; ++c) { o[c].resize(k + (size_t)n); for (int i = 0; i < n; ++i) o[c][k + (size_t)i] = (size_t)i + k < x.size() ? x[k + (size_t)i] : 0; buf.ch[c] = &o[c][k]; }
      p->process(buf, nullptr, mi, mo, {bpm, 4, 4, ppq, (double)t, playing, false, false});
      for (int i = 0; i < mo.n; ++i) { CHECK((int)b[i].frame < n && (!i || b[i].frame >= b[i - 1].frame), "order"); out.push_back({t + (long)b[i].frame, b[i].status, b[i].d1, b[i].d2}); }
      t += n; ppq += n * bpm / 60 / SR;
    }
  }
  void play(bool on) { playing = on; if (on) ppq = 0; }
  std::vector<Hit> ons() const { std::vector<Hit> v; for (auto& h : out) if ((h.st & 0xF0) == 0x90 && h.b) v.push_back(h); return v; }
  std::vector<int> notes() const { std::vector<int> v; for (auto& h : ons()) v.push_back(h.a); return v; }
  bool balanced() const { std::map<int, int> n; for (auto& h : out) if ((h.st & 0xF0) == 0x90 && h.b) ++n[h.a]; else if ((h.st & 0xF0) == 0x80) --n[h.a]; for (auto& [k, v] : n) if (v) return false; return true; }
  double amp(double f, double from, double to) const { double re = 0, im = 0, w = 0; const long a = (long)(from * SR), b = (long)(to * SR); for (long i = a; i < b && i < (long)o[0].size(); ++i) { const double h = 0.5 - 0.5 * std::cos(2 * M_PI * (i - a) / (b - a)); re += o[0][(size_t)i] * h * std::cos(2 * M_PI * f * i / SR); im += o[0][(size_t)i] * h * std::sin(2 * M_PI * f * i / SR); w += h; } return 2 * std::sqrt(re * re + im * im) / w; }
  float step(double from = 0) const { float s = 0; for (size_t i = (size_t)(from * SR) + 1; i < o[0].size(); ++i) s = std::max(s, std::fabs(o[0][i] - o[0][i - 1])); return s; }
  void clear() { o[0].clear(); o[1].clear(); x.clear(); out.clear(); }
};
using V = std::vector<int>;

static void midiFx() {
  // switched while keys are down: what went through is let go
  { Rig r("osg.arp"); r.set("Run", 0); r.on(60); r.in.push_back({0, 0xB0, 64, 127}); r.run(0.1); r.set("Run", 1); r.run(0.1); r.off(60); r.in.push_back({r.t, 0xB0, 64, 0}); r.run(0.2); CHECK(r.balanced(), "Run on"); bool up = false; for (auto& h : r.out) up |= h.st == 0xB0 && h.a == 64 && h.b == 0; CHECK(up, "the pedal too");
    r.on(62); r.run(0.3); r.set("Run", 0); r.off(62); r.run(1); CHECK(r.ons().size() > 2, "arpeggio"); std::map<int, int> n; for (auto& h : r.out) if ((h.st & 0xF0) == 0x90 && h.b) ++n[h.a]; else if ((h.st & 0xF0) == 0x80) --n[h.a]; for (auto& [k, v] : n) CHECK(v <= 0, "Run off: %d", k); }
  { Rig r("osg.arp"); r.set("Run", 0); r.in.push_back({0, 0xB0, 64, 127}); r.run(0.1); r.set("Run", 1); r.run(0.1); r.set("Run", 0); r.in.push_back({r.t, 0xB0, 64, 0}); r.run(0.1); r.set("Run", 1); r.on(60); r.off(60, 0.1); r.run(0.3); r.out.clear(); r.run(1); CHECK(r.ons().empty(), "the pedal went up while it was off"); }
  { Rig r("osg.noterepeat"); r.set("Repeats", 0); r.on(60); r.run(0.1); r.set("Thru", 0); r.off(60); r.run(0.1); CHECK(r.ons().size() == 1 && r.balanced(), "Thru off"); r.on(60); r.off(60, 0.05); r.run(0.1); CHECK(r.ons().size() == 1, "stays off"); }
  for (int inside : {0, 1}) { Rig r("osg.chord"); const char* low = nullptr; for (int i = 0; i < r.p->paramCount(); ++i) if (auto q = r.p->paramInfo(i); q.id == 1) low = q.name; CHECK(low, "range"); if (!low) continue; const std::string name = low; r.set(name.c_str(), inside ? 0 : 72); r.on(60); r.run(0.1); CHECK(!r.ons().empty(), "sounds"); r.set(name.c_str(), inside ? 72 : 0); r.off(60); r.run(0.5); std::map<int, int> n; for (auto& h : r.out) if ((h.st & 0xF0) == 0x90 && h.b) ++n[h.a]; else if ((h.st & 0xF0) == 0x80) --n[h.a]; for (auto& [k, v] : n) CHECK(v <= 0, "range changed: %d", k); }
  { Rig r("osg.arp"); r.set("Rate", 4); r.on(64); r.on(60, 80); r.on(67); r.run(1.1); auto h = r.ons(); CHECK((r.notes() == V{64, 60, 64, 67, 60}) || (r.notes() == V{60, 64, 67, 60, 64}), "up");
    for (size_t i = 0; i < h.size(); ++i) CHECK(std::labs(h[i].at - (long)(i * 12000)) <= 1, "step %zu at %ld", i, h[i].at); CHECK(h[0].b == 80 || h[0].b == 100, "velocity"); r.off(60); r.off(64); r.off(67); r.run(1); CHECK(r.balanced(), "every note ends"); const size_t n = r.ons().size(); r.run(1); CHECK(r.ons().size() == n, "stops"); }
  { Rig r("osg.arp"); r.set("Rate", 4); r.set("Latch", 1); r.on(60); r.off(60, 0.05); r.run(1); const size_t n = r.ons().size(); CHECK(n > 1, "latched"); r.set("Latch", 0); r.run(1); CHECK(r.ons().size() == n && r.balanced(), "ends when Latch goes off"); }
  for (int mode : {1, 2}) { Rig r("osg.arp"); r.set("Rate", 4); r.set("Latch", 1); r.set("Latch Mode", mode); r.on(60); r.on(64); r.off(60, 0.01); r.off(64, 0.01); r.run(0.6); r.on(67); r.off(67, 0.01); r.run(1.2); auto v = r.notes(); std::sort(v.begin(), v.end()); v.erase(std::unique(v.begin(), v.end()), v.end()); CHECK(v == (mode == 1 ? V{60, 64, 67, 71} : V{60, 64, 67}), "latch mode %d: %zu notes", mode, v.size()); r.set("Latch", 0); r.run(1); CHECK(r.balanced(), "ends"); }
  { Rig r("osg.arp"); r.set("Rate", 4); r.set("Latch", 1); r.set("Latch Mode", 2); for (int k : {60, 64, 67}) { r.on(k); r.off(k, 0.01); r.run(0.02); } r.run(0.5); r.set("Delete Last", 1); r.run(0.3); r.clear(); r.run(1); auto v = r.notes(); CHECK(!v.empty() && std::count(v.begin(), v.end(), 67) == 0 && std::count(v.begin(), v.end(), 64), "last one gone"); r.set("Clear", 1); r.run(0.3); r.clear(); r.run(1); CHECK(r.ons().empty() && r.get("Clear") == 0 && r.get("Latch") == 1, "cleared"); }
  { Rig r("osg.arp"); r.set("Rate", 5); r.set("Order", 2); r.set("Octaves", 2); r.set("Swing", 100); r.set("Latch", 1); r.on(60); r.on(64); r.off(60, 0.01); r.off(64, 0.01); r.run(0.99); CHECK((r.notes() == V{60, 64, 72, 76, 72, 64, 60, 64}), "up/down in two octaves, latched"); auto h = r.ons(); CHECK(h.size() > 2 && std::labs(h[1].at - 9000) <= 1 && std::labs(h[2].at - 12000) <= 1, "swing %ld", h.size() > 1 ? h[1].at : 0);
    r.on(50); r.run(0.3); CHECK(r.notes().back() == 50 || r.notes().back() == 62, "new key replaces the latched ones"); }
  { Rig r("osg.arp"); r.set("Rate", 4); r.set("Start On", 1); r.set("Step 2", 0); r.set("Steps", 2); r.run(0.1); r.on(60); r.run(1.3); auto h = r.ons(); CHECK(h.size() == 3 && h[0].at == 12000 && h[1].at == 36000, "grid and rests: %zu %ld", h.size(), h.empty() ? 0 : h[0].at); }
  { Rig r("osg.chord"); r.on(60); r.run(0.01); CHECK((r.notes() == V{60, 64, 67}), "triad"); r.set("Note 2", 3); r.off(60); r.run(0.01); CHECK(r.balanced(), "changed while held"); r.set("Mode", 1); dynamic_cast<ChordApi&>(*r.p).setChord(50, {0, 12, -5}); r.out.clear(); r.on(50); r.on(51); r.off(50); r.off(51); r.run(0.01); auto n = r.notes(); std::sort(n.begin(), n.end()); CHECK((n == V{45, 50, 51, 62}) && r.balanced(), "per key");
    std::vector<uint8_t> st(r.p->saveState(nullptr, 0)); r.p->saveState(st.data(), st.size()); Rig q("osg.chord"); q.p->loadState(st.data(), st.size()); CHECK((dynamic_cast<ChordApi&>(*q.p).chord(50) == V{0, 12, -5}), "saved"); }
  { Rig r("osg.transpose"); r.set("Transpose", 1); r.set("Scale", 1); for (int n : {60, 62, 64}) { r.on(n); r.on(n); r.off(n); r.off(n); } r.run(0.01); CHECK((r.notes() == V{60, 60, 62, 62, 65, 65}) && r.balanced(), "into C major"); }
  { Rig r("osg.velocity"); r.set("Scale", 50); r.set("Add", 10); r.on(60, 100); r.off(60); r.run(0.01); CHECK(r.ons()[0].b == 60, "%d", r.ons()[0].b); r.set("Mode", 2); r.set("Range Low", 90); r.set("Range High", 90); r.on(60, 3); r.run(0.01); CHECK(r.ons()[1].b == 90, "fixed"); r.set("Mode", 0); r.set("Threshold", 60); r.set("Ratio", 4); r.off(60); r.on(60, 100); r.run(0.01); CHECK(r.ons()[2].b == 70, "compress"); }
  { Rig r("osg.noterepeat"); r.set("Rate", 4); r.set("Repeats", 2); r.set("Velocity Ramp", 50); r.set("Transpose", 12); r.on(60, 100, 0.001); r.off(60, 0.1); r.run(2); auto h = r.ons(); CHECK(h.size() == 3 && h[1].at == 12048 && h[2].at == 24048 && h[1].b == 50 && h[2].b == 25 && h[2].a == 84 && r.balanced(), "%zu %ld %ld %d %d %d", h.size(), h[1].at, h[2].at, h[1].b, h[2].b, h[2].a); }
  { Rig r("osg.random"); r.set("Seed", 5); r.set("Amount", 50); for (int i = 0; i < 40; ++i) { r.on(60, 64, i * 0.01); r.off(60, i * 0.01 + 0.005); } r.run(1); int lo = 127, hi = 0; for (auto& h : r.ons()) lo = std::min(lo, h.b), hi = std::max(hi, h.b); CHECK(lo < 30 && hi > 95 && r.ons().size() == 40, "%d..%d", lo, hi); r.set("Event", 1); for (int i = 0; i < 40; ++i) { r.on(60, 64, i * 0.01); r.off(60, i * 0.01 + 0.005); } r.run(1); CHECK(r.balanced(), "random notes end"); }
  { Rig r("osg.modifier"); r.set("Output", -1); r.in.push_back({0, 0xB0, 1, 127}); r.in.push_back({1, 0xB0, 2, 5}); r.run(0.01); CHECK(r.out.size() == 2 && r.out[0].st == 0xE0 && r.out[0].b == 127 && r.out[1].a == 2, "modulation to bend"); }
}

static void script() {
  Rig r("osg.script"); auto& s = dynamic_cast<ScriptApi&>(*r.p); auto load = [&](const char* js) { s.setScript(js); for (int i = 0; i < 300 && s.compiling(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5)); };
  r.on(60); r.off(60, 0.001); r.run(0.01); CHECK(r.out.size() == 2 && r.out[0].at == 0, "empty script lets MIDI through"); r.clear();
  load(R"(var NeedsTimingInfo = true;
    var PluginParameters = [{name:'Interval', type:'lin', minValue:-12, maxValue:12, numberOfSteps:24, defaultValue:7}, {name:'Kind', type:'menu', valueStrings:['a','b','c'], defaultValue:1}];
    function HandleMIDI(event) {
      if (event instanceof Note) { event.send(); event.pitch += GetParameter('Interval'); event.sendAfterMilliseconds(100); }
      else if (event instanceof ControlChange && event.number == 1) { var p = new PitchBend; p.value = event.value * 64; p.send(); }
      else event.send();
    }
    function ParameterChanged(i, v) { Trace('param ' + i + ' ' + v); }
    var done = false;
    function ProcessMIDI() { var t = GetTimingInfo(); if (t.playing && !done) { done = true; var n = new NoteOn; n.pitch = MIDI.noteNumber('C4'); n.velocity = 50; n.sendAtBeat(2); n = new NoteOff(n); n.sendAfterBeats(2); } })");
  CHECK(s.error().empty(), "%s", s.error().c_str()); CHECK(r.p->paramCount() == 3 && r.get("Interval") == 7 && r.get("Kind") == 1 && std::string(r.p->paramInfo(1).name) == "Interval", "parameters"); CHECK(s.takeLog() == "param 0 7\nparam 1 1\n", "log");
  r.t = 0; r.on(60, 90, 0.05); r.off(60, 0.06); r.in.push_back({4000, 0xB0, 1, 127}); r.run(0.5); auto h = r.ons(); const long lat = h.empty() ? 0 : h[0].at - 2400;
  CHECK(h.size() == 2 && lat > 0 && lat <= 960 && h[1].a == 67 && std::labs(h[1].at - h[0].at - 4800) <= 1 && r.balanced(), "constant delay %ld, %zu", lat, h.size()); bool bend = false; for (auto& e : r.out) bend |= e.st == 0xE0 && e.b == 127; CHECK(bend, "bend");
  r.set("Interval", 5); r.clear(); r.play(true); const long t0 = r.t; r.run(1.2); h = r.ons(); CHECK(h.size() == 1 && h[0].a == 72 && std::labs(h[0].at - t0 - 24000 - lat) <= 2 && r.balanced(), "at beat 2: %ld", h.empty() ? 0 : h[0].at - t0); CHECK(s.error().empty(), "%s", s.error().c_str()); CHECK(s.takeLog() == "param 0 5\n", "told once");
  load("function HandleMIDI(e) {\n  nothere();\n}"); r.clear(); r.on(60); r.run(0.05); CHECK(s.error().find("Line 2") != std::string::npos, "%s", s.error().c_str()); r.on(62); r.run(0.05); CHECK(!r.out.empty() && r.out.back().a == 62, "a broken script lets MIDI through");
  load("function HandleMIDI(e) { while (true) {} }"); CHECK(s.error().empty(), "new start"); r.on(60); const auto w = std::chrono::steady_clock::now(); r.run(0.02); CHECK(!s.error().empty() && std::chrono::steady_clock::now() - w < std::chrono::seconds(1), "endless loop stopped: %s", s.error().c_str());
  load("while (true) {}"); CHECK(!s.error().empty(), "also while loading"); load("syntax error here"); CHECK(!s.error().empty(), "syntax");
}

static std::string wav(const std::filesystem::path& dir, const char* name, int rate, double sec, double f, bool cues) {
  const std::string path = (dir / name).string(); sonora::WriterSpec s; s.sampleRate = rate; s.bits = 32; s.floatPcm = true; auto w = sonora::createAudioWriter(path, s); std::vector<float> d((size_t)(rate * sec) * 2);
  // twice the frequency in the second half
  double ph = 0; for (size_t i = 0; i < d.size() / 2; ++i) { d[2 * i] = d[2 * i + 1] = 0.25f * (float)std::sin(ph); ph += 2 * M_PI * f * (i < d.size() / 4 ? 1 : 2) / rate; } w->write(d.data(), d.size() / 2); w->close();
  if (cues) { std::fstream o(path, std::ios::in | std::ios::out | std::ios::binary | std::ios::ate); auto u = [&](uint32_t v) { o.write((char*)&v, 4); }; const uint32_t a = (uint32_t)(rate * sec / 2);
    o.write("cue ", 4); u(4 + 48); u(2); for (uint32_t id : {1u, 2u}) { u(id); u(0); o.write("data", 4); u(0); u(0); u(id == 1 ? 0 : a); } o.write("LIST", 4); u(4 + 8 + 4 + 8); o.write("adtl", 4); o.write("labl", 4); u(4 + 7); u(2); o.write("Chorus\0\0", 8); const uint32_t n = (uint32_t)o.tellp() - 8; o.seekp(4); u(n); }
  return path;
}
static void playback(const std::filesystem::path& dir) {
  const auto f48 = wav(dir, "a.wav", 48000, 4, 500, true), f44 = wav(dir, "b.wav", 44100, 4, 500, false), big = wav(dir, "c.wav", 48000, 60, 500, false);
  auto make = [&](const std::string& f) { auto r = std::make_unique<Rig>("osg.playback"); CHECK(dynamic_cast<sonora::dsp::SampleLoadable&>(*r->p).loadFile(f), "load"); r->set("Sync", 0); r->run(0.01); r->clear(); return r; };
  { auto r = make(f48); auto& a = dynamic_cast<PlaybackApi&>(*r->p); auto m = a.markers(); CHECK(m.size() == 2 && m[1].first == "Chorus" && m[1].second == 2 && a.length() == 4, "markers %zu", m.size());
    r->set("Play", 1); r->run(1); double e = 0; for (int i = 200; i < 48000; ++i) e = std::max(e, std::fabs(r->o[0][(size_t)i] - 0.25 * std::sin(2 * M_PI * 500 * i / SR))); CHECK(e < 1e-4, "sample for sample: %g", e); CHECK(a.isPlaying() && std::fabs(a.position() - 1) < 0.01, "position %f", a.position());
    r->set("Next Marker", 1); r->run(1); CHECK(r->amp(1000, 1.1, 1.9) > 0.24 && r->step() < 2 * M_PI * 1500 / SR * 0.25, "jump without a click: %f %f", r->amp(1000, 1.1, 1.9), r->step()); r->run(1.2); CHECK(!a.isPlaying() && r->get("Play") == 0, "ends"); }
  { auto r = make(f44); r->set("Play", 1); r->run(1); CHECK(std::fabs(r->amp(500, 0.2, 0.9) - 0.25) < 0.002, "44.1 kHz in tune: %f", r->amp(500, 0.2, 0.9)); double e = 0; for (int i = 5000; i < 40000; ++i) e = std::max(e, std::fabs(r->o[0][(size_t)i] - 0.25 * std::sin(2 * M_PI * 500 * i / SR))); CHECK(e < 2e-3, "clean: %g", e); }
  { auto r = make(f48); r->set("Keep Pitch", 0); r->set("Speed", 150); r->set("Play", 1); r->run(1); CHECK(r->amp(750, 0.2, 0.9) > 0.245, "varispeed %f", r->amp(750, 0.2, 0.9)); }
  { auto r = make(f48); r->set("Transpose", 12); r->set("Play", 1); r->run(1.5); auto& a = dynamic_cast<PlaybackApi&>(*r->p); CHECK(r->amp(1000, 0.3, 1.3) > 0.2 && r->amp(500, 0.3, 1.3) < 0.01, "octave up %f", r->amp(1000, 0.3, 1.3)); CHECK(std::fabs(a.position() - 1.5) < 0.02, "same tempo %f", a.position()); }
  { auto r = make(f48); r->set("Speed", 50); r->set("Play", 1); r->run(1.5); auto& a = dynamic_cast<PlaybackApi&>(*r->p); CHECK(r->amp(500, 0.3, 1.3) > 0.2 && std::fabs(a.position() - 0.75) < 0.02, "half speed, same pitch %f %f", r->amp(500, 0.3, 1.3), a.position()); }
  { auto r = make(f48); r->set("Cycle", 1); r->set("Cycle Start", 0.5f); r->set("Cycle End", 1); r->set("Play", 1); r->run(3); auto& a = dynamic_cast<PlaybackApi&>(*r->p); CHECK(r->amp(500, 2, 2.9) > 0.24 && a.position() < 1 && a.position() >= 0.5 && r->step() < 2 * M_PI * 500 / SR * 0.25 * 1.1, "cycle %f %f", a.position(), r->step());
    r->set("Fade Out", 0.5f); r->clear(); r->set("Play", 0); r->run(1); CHECK(r->amp(500, 0.2, 0.3) > 0.1 && r->amp(500, 0.2, 0.3) < 0.15 && r->amp(500, 0.6, 0.9) < 1e-5, "fade out %f", r->amp(500, 0.2, 0.3)); }
  for (const float semis : {0.f, 12.f}) for (const float end : {1.f, 2.f}) {   // a jump to or beyond the end of the cycle stays there
    auto r = make(f48); auto& a = dynamic_cast<PlaybackApi&>(*r->p); r->set("Transpose", semis); r->set("Cycle", 1); r->set("Cycle Start", 0.5f); r->set("Cycle End", end); r->set("Play", 1); r->run(2.2); CHECK(a.position() < end, "goes round"); r->set("Next Marker", 1); r->run(0.5); CHECK(std::fabs(a.position() - 2.5) < 0.05, "past the cycle: %f", a.position());
    a.locate(0.6); r->run(3); CHECK(a.isPlaying() && a.position() < end, "round again: %f", a.position()); a.locate(3); r->run(1.5); CHECK(!a.isPlaying(), "ends like any file"); }
  { auto r = make(f48); r->set("Sync", 1); r->set("Snap", 2); r->run(0.3); CHECK(r->step() == 0, "waits for the transport"); r->play(true); r->clear(); r->run(0.5); CHECK(r->amp(500, 0.1, 0.4) > 0.24, "starts with it"); r->playing = false; r->run(2); r->clear(); r->run(0.1); CHECK(r->step() == 0, "stops at the bar");
    r->set("Sync", 0); r->ppq = 1; r->clear(); r->set("Play", 1); r->run(2); size_t i = 0; while (i < r->o[0].size() && r->o[0][i] == 0) ++i; CHECK(std::labs((long)i - 72000) <= 2, "on the bar line: %zu", i); }
  { auto r = make(f48); auto& a = dynamic_cast<PlaybackApi&>(*r->p); r->set("Play", 1); r->run(0.5); r->set("Next Marker", 1); r->run(0.2); r->set("Cycle", 1); r->clear(); r->run(5); CHECK(a.isPlaying() && a.position() >= 2 && r->amp(1000, 3, 4.9) > 0.24, "cycle repeats the section: %f %f", a.position(), r->amp(1000, 3, 4.9));
    r->set("Previous Marker", 1); r->run(0.1); r->set("Previous Marker", 1); r->clear(); r->run(5); CHECK(a.isPlaying() && a.position() < 2 && r->amp(500, 3, 4.9) > 0.24, "another section after a jump: %f", a.position()); CHECK(r->get("Next Marker") == 0, "springs back");
    r->set("Transpose", 12); r->run(0.5); r->clear(); r->run(5); CHECK(a.position() < 2 && r->amp(1000, 1, 4.9) > 0.15, "also transposed: %f %f", a.position(), r->amp(1000, 1, 4.9)); }
  { auto r = make(f48); auto& a = dynamic_cast<PlaybackApi&>(*r->p); std::vector<uint8_t> was(r->p->saveState(nullptr, 0)); r->p->saveState(was.data(), was.size()); a.setMarkers({{"Late", 3}, {"Early", 1}, {"Beyond", 99}}); auto m = a.markers(); CHECK(m.size() == 3 && m[0].first == "Early" && m[2].second == 4, "own markers");
    r->set("Play From", 2); r->set("Next Marker", 1); r->run(0.1); r->set("Next Marker", 1); r->run(0.1); CHECK(std::fabs(a.position() - 3) < 1e-3, "two presses, two markers: %f", a.position());
    std::vector<uint8_t> now(r->p->saveState(nullptr, 0)); r->p->saveState(now.data(), now.size()); auto n = std::make_unique<Rig>("osg.playback"); n->p->loadState(now.data(), now.size()); dynamic_cast<sonora::dsp::SampleLoadable&>(*n->p).loadFile(f48); auto& b = dynamic_cast<PlaybackApi&>(*n->p); CHECK(b.markers() == m, "kept in the state"); dynamic_cast<sonora::dsp::SampleLoadable&>(*n->p).loadFile(big); CHECK(b.markers().empty(), "not for another file");
    for (size_t cut = 0; cut < now.size(); ++cut) { std::vector<uint8_t> bad(now.begin(), now.begin() + (long)cut); n->p->loadState(bad.data(), bad.size()); } r->p->loadState(was.data(), was.size()); CHECK(a.markers().size() == 2, "undone"); }
  { auto r = make(big); auto& a = dynamic_cast<PlaybackApi&>(*r->p); r->set("Next Marker", 1); r->run(0.1); CHECK(std::fabs(a.position() - 20) < 1e-3, "20 s without markers: %f", a.position()); r->set("Previous Marker", 1); r->run(0.1); CHECK(a.position() == 0, "and back"); }
  { auto r = make(big); auto& a = dynamic_cast<PlaybackApi&>(*r->p); r->set("Play From", 3); r->play(true); r->run(3); r->set("Play", 1); r->run(1); CHECK(std::fabs(a.position() - 4) < 0.05, "with the clock: %f", a.position()); r->set("Play", 0); r->run(2); r->set("Play", 1); r->run(1); CHECK(std::fabs(a.position() - 7) < 0.05, "in time again: %f", a.position()); }
  { auto r = make(big); auto& a = dynamic_cast<PlaybackApi&>(*r->p); a.locate(45); r->set("Play", 1); r->run(2); CHECK(r->amp(1000, 0.3, 1.9) > 0.24, "streams from far inside: %f", r->amp(1000, 0.3, 1.9)); }
  { auto a = make(f48), b = make(f48); a->set("Group", 3); b->set("Group", 3); a->run(0.01); b->run(0.01); a->set("Play", 1); a->run(0.2); b->run(0.2); CHECK(b->amp(500, 0.05, 0.2) > 0.2, "group starts together"); CHECK(b->get("Play") == 1, "and shows it");
    auto c = make(f48); c->set("Group", 4); Rig l("osg.loopback"); l.set("Group", 4); auto all = [&](double s) { for (int i = 0; i < std::lround(s * 100); ++i) for (auto* r : {a.get(), b.get(), c.get(), &l}) r->run(0.01); }; all(0.05); a->set("Next Marker", 1); all(0.05); CHECK(dynamic_cast<PlaybackApi&>(*b->p).position() > 2, "jumps together"); a->set("Cycle", 1); CHECK(b->get("Cycle") == 1, "cycle too");
    c->set("Play", 1); all(0.05); CHECK(a->get("Play") == 0 && b->get("Play") == 0 && !dynamic_cast<PlaybackApi&>(*b->p).isPlaying() && dynamic_cast<PlaybackApi&>(*c->p).isPlaying(), "one group stops the other"); l.x.assign(l.o[0].size() + 48000, 0.2f); l.set("Record", 1); all(0.3); l.set("Record", 0); all(0.1); CHECK(dynamic_cast<LoopbackApi&>(*l.p).state() == LoopbackApi::Playing, "loopback in a group"); c->set("Play", 0); all(0.1); CHECK(dynamic_cast<LoopbackApi&>(*l.p).state() == LoopbackApi::Stopped, "stops with the playback");
    c.reset(); a->set("Play", 1); a->run(0.1); CHECK(dynamic_cast<PlaybackApi&>(*a->p).isPlaying(), "members come and go"); }
  { auto r = make(f48); auto& a = dynamic_cast<PlaybackApi&>(*r->p); r->set("Fade Out", 1); r->set("Play", 1); r->run(0.2); r->set("Fade", 1); r->clear(); r->run(0.5); CHECK(std::fabs(r->amp(500, 0.45, 0.5) - 0.25 * 0.525) < 0.01, "fades: %f", r->amp(500, 0.45, 0.5)); r->set("Fade", 0); r->clear(); r->run(0.3); CHECK(std::fabs(r->amp(500, 0.2, 0.3) - 0.25 * 0.75) < 0.01, "and comes back as slowly: %f", r->amp(500, 0.2, 0.3)); r->set("Fade", 1); r->run(1); CHECK(!a.isPlaying() && r->get("Fade") == 0 && r->get("Play") == 0, "ends stopped"); }
}

static void loopback() {
  auto tone = [](Rig& r, double f, double sec) { r.x.assign(r.o[0].size(), 0); for (long i = 0; i < (long)(sec * SR); ++i) r.x.push_back(0.2f * (float)std::sin(2 * M_PI * f * i / SR)); };
  Rig r("osg.loopback"); auto& a = dynamic_cast<LoopbackApi&>(*r.p); r.bpm = 120; r.play(true); r.set("Length", 1); tone(r, 500, 2.4); r.run(0.4); r.set("Record", 1); r.run(1.0); CHECK(a.state() == LoopbackApi::Armed, "waits for the bar");
  r.run(1); CHECK(a.state() == LoopbackApi::Recording, "records"); r.set("Mode", 0); r.x.clear(); r.run(1.4); r.set("Record", 0); r.run(1.6); CHECK(a.state() == LoopbackApi::Playing && std::fabs(a.length() - 2) < 1e-6, "one bar: %f s, state %d", a.length(), (int)a.state());
  // recorded 2.0..4.0 of the song: tone for 0.4 s, then silence
  r.clear(); r.run(2); double tones = 0; for (double t = 0; t < 2; t += 0.1) tones += r.amp(500, t, t + 0.1) > 0.15; CHECK(tones >= 3 && tones <= 4, "plays what came in: %f", tones);
  { Rig n("osg.loopback"); auto& c = dynamic_cast<LoopbackApi&>(*n.p); n.bpm = 120; n.play(true); tone(n, 500, 9); n.run(0.6); n.set("Snap To", 1); n.set("Record", 1); n.run(0.3); CHECK(c.state() == LoopbackApi::Armed, "waits for the beat"); n.run(0.2); CHECK(c.state() == LoopbackApi::Recording, "on the beat");
    n.set("Snap To", 0); n.set("Record", 0); n.run(0.02); CHECK(c.state() == LoopbackApi::Playing && c.length() < 0.2, "at once: %f", c.length()); n.set("Clear", 1); n.run(0.1); n.set("Length", 1); n.set("Record", 1); n.run(0.1); n.set("Record", 0); n.run(0.1); n.set("Clear", 1); n.set("Length", 0); n.run(0.01); n.set("Record", 1); n.run(0.7); n.set("Record", 0); n.run(0.1); CHECK(std::fabs(c.length() - 0.7) < 0.02, "free take: %f", c.length());
    n.set("Snap To", 3); for (int rev : {0, 1}) { n.set("Reverse", (float)rev); n.run(0.2); const double left = rev ? c.position() : c.length() - c.position(); n.set("Record", 1); n.run(std::max(0.0, left - 0.03)); CHECK(c.state() == LoopbackApi::Playing, "waits for the loop"); n.run(0.06); CHECK(c.state() == LoopbackApi::Overdubbing, "from its start, %d", rev); n.set("Snap To", 0); n.set("Record", 0); n.run(0.05); n.set("Snap To", 3); } }
  Rig q("osg.loopback"); auto& b = dynamic_cast<LoopbackApi&>(*q.p); q.set("Monitor", 0); tone(q, 500, 1); q.set("Record", 1); q.run(1); q.set("Record", 0); q.run(0.5); CHECK(b.state() == LoopbackApi::Playing && std::fabs(b.length() - 1) < 0.01, "free length %f", b.length()); q.clear(); q.run(3); CHECK(q.amp(500, 0.1, 2.9) > 0.19 && q.step() < 2 * M_PI * 500 / SR * 0.2 * 1.2, "loops without a click %f %f", q.amp(500, 0.1, 2.9), q.step());
  q.clear(); tone(q, 1000, 1); q.set("Record", 1); q.run(1); q.set("Record", 0); q.x.clear(); q.run(0.1); q.clear(); q.run(2); CHECK(q.amp(500, 0.1, 1.9) > 0.18 && q.amp(1000, 0.1, 1.9) > 0.17, "overdub %f", q.amp(1000, 0.1, 1.9)); { const auto k = b.peaks(); CHECK(k.size() == 47 && k[20] > 0.3 && k[20] < 0.42, "peaks of both layers: %zu %f", k.size(), k.size() > 20 ? k[20] : 0.f); }
  q.set("Undo", 1); q.run(0.1); CHECK(std::fabs(b.peaks()[20] - 0.2) < 0.01, "peaks without it: %f", b.peaks()[20]); q.clear(); q.run(1); CHECK(q.amp(1000, 0, 1) < 0.002 && q.amp(500, 0, 1) > 0.19, "undo %f", q.amp(1000, 0, 1)); q.set("Undo", 0); q.run(0.1); q.clear(); q.run(1); CHECK(q.amp(1000, 0, 1) > 0.17, "redo");
  q.set("Speed", 50); q.run(0.1); q.clear(); q.run(1); CHECK(q.amp(250, 0, 1) > 0.18, "half speed"); q.set("Speed", 100); q.set("Reverse", 1); q.run(0.1); q.clear(); q.run(1); CHECK(q.amp(500, 0, 1) > 0.18, "backwards");
  q.set("Mode", 1); q.clear(); tone(q, 700, 1.2); q.set("Record", 1); q.run(1.2); q.set("Record", 0); q.x.clear(); q.run(0.1); q.clear(); q.run(1); CHECK(q.amp(700, 0, 1) > 0.18 && q.amp(500, 0, 1) < 0.01, "replace %f %f", q.amp(700, 0, 1), q.amp(500, 0, 1));
  q.set("Fade Out", 5); q.set("Play", 0); q.run(0.05); CHECK(b.state() == LoopbackApi::Stopped, "stops at once");
  { q.set("Mode", 0); q.set("Reverse", 0); q.set("Play From", 2); q.set("Play", 1); q.run(0.05); const double len = b.length(), at = b.position(); q.set("Play", 0); q.run(0.3); q.t += 48000; q.run(0.2); q.set("Play", 1); q.run(0.4); const double want = std::fmod(at + 1.9, len); CHECK(std::fabs(b.position() - want) < 0.02, "as if never stopped: %f, not %f", b.position(), want); q.set("Play", 0); q.run(0.05); }
  CHECK(std::fabs(a.barSeconds() - 2) < 1e-6 && b.barSeconds() == 2, "bars"); q.set("Sync", 0); q.run(0.01); CHECK(b.barSeconds() == 0, "no bars without Sync"); q.set("Sync", 1); r.run(0.3); r.set("Play", 0); r.run(0.05); CHECK(a.state() == LoopbackApi::Stopped, "does not wait for the bar"); q.set("Clear", 1); q.run(0.01); CHECK(b.state() == LoopbackApi::Empty && b.length() == 0, "clear");
  { // a loop outlives another sample rate
    Rig u("osg.loopback"); auto& l = dynamic_cast<LoopbackApi&>(*u.p); const double was = l.rate(), other = was == 48000 ? 44100 : 48000; std::vector<float> x((size_t)was * 2); for (size_t k = 0; k < x.size(); ++k) x[k] = 0.5f * (float)std::sin(2 * M_PI * 100 * (double)(k / 2) / was);
    l.setAudio(x); u.p->prepare(other, 256); const auto y = l.audio(); CHECK(y.size() == (size_t)other * 2, "%zu", y.size()); float off = 0; for (size_t k = 0; k < y.size(); ++k) off = std::max(off, std::fabs(y[k] - 0.5f * (float)std::sin(2 * M_PI * 100 * (double)(k / 2) / other))); CHECK(off < 0.001f, "%f", off); u.p->prepare(other, 512); CHECK(l.audio().size() == y.size(), "another buffer"); }
  { QTemporaryDir d; const auto f = d.filePath("l.wav").toStdString(); std::string e; Rig u("osg.loopback"); auto& l = dynamic_cast<LoopbackApi&>(*u.p); CHECK(!saveLoop(l, f, 24, &e) && !e.empty(), "nothing to export"); std::vector<float> x(48000); for (size_t i = 0; i < x.size(); ++i) x[i] = 0.5f * std::sin(0.05f * (float)(i / 2)); l.setAudio(x); CHECK(l.state() == LoopbackApi::Stopped && std::fabs(l.length() - 24000 / l.rate()) < 1e-6, "loop put in"); CHECK(saveLoop(l, f, 32, &e), "export: %s", e.c_str());
    Rig v("osg.loopback"); auto& m = dynamic_cast<LoopbackApi&>(*v.p); CHECK(loadLoop(m, f, &e), "import: %s", e.c_str()); const auto y = m.audio(); float worst = y.size() == x.size() ? 0 : 1; for (size_t i = 0; i < std::min(x.size(), y.size()); ++i) worst = std::max(worst, std::fabs(x[i] - y[i])); CHECK(worst < 1e-3f, "the same loop, off by %g", worst); CHECK(!loadLoop(m, f + "x", &e), "no such file"); { const auto g = d.filePath("long.wav").toStdString(); sonora::WriterSpec w; w.sampleRate = 8000; w.channels = 1; w.bits = 16; auto o = sonora::createAudioWriter(g, w, &e); std::vector<float> z(8000 * 181); CHECK(o && o->write(z.data(), z.size()) && o->close() && !loadLoop(m, g, &e) && e.find("three minutes") != std::string::npos && m.length() < 1, "too long: %s", e.c_str()); } v.set("Monitor", 0); v.x.clear(); v.set("Play", 1); v.run(0.2); CHECK(m.state() == LoopbackApi::Playing, "plays it");
    auto away = [&] { v.t += 48000; }; v.set("On Select", 2); v.set("Play", 0); v.run(0.2); away(); v.run(0.1); CHECK(m.state() == LoopbackApi::Playing && v.get("Play") == 1, "plays when chosen"); v.set("On Select", 1); v.run(0.1); CHECK(m.state() == LoopbackApi::Playing, "only when chosen"); away(); v.run(0.1); CHECK(m.state() == LoopbackApi::Empty, "clears when chosen");
    loadLoop(m, f, &e); v.set("On Select", 0); v.set("Sync", 0); v.set("On Clock Start", 4); v.run(0.1); CHECK(m.length() > 0, "waits for the clock"); v.play(true); v.run(0.1); CHECK(m.state() == LoopbackApi::Recording, "clears and records with the clock"); }
}

static void midiFiles() {
  std::vector<uint8_t> f{'M','T','h','d',0,0,0,6,0,1,0,2,0,96,  'M','T','r','k',0,0,0,18, 0,0xFF,0x51,3,0x07,0xA1,0x20, 96,0xFF,0x51,3,0x0F,0x42,0x40, 0,0xFF,0x2F,0,
    'M','T','r','k',0,0,0,22, 0,0xF0,3,1,2,0xF7, 96,0x90,60,100, 96,60,0, 0,0xF0,1,5, 0,0xF7,1,0xF7, 0};
  std::vector<TimedMidi> v; CHECK(parseMidiFile(f.data(), f.size(), v) && v.size() == 4, "%zu messages", v.size()); if (v.size() != 4) return;
  CHECK((v[0].data == std::vector<uint8_t>{0xF0, 1, 2, 0xF7}) && v[0].ms == 0 && v[1].ms == 500 && v[2].ms == 1500 && (v[2].data == std::vector<uint8_t>{0x90, 60, 0}) && (v[3].data == std::vector<uint8_t>{0xF0, 5, 0xF7}), "times %f %f", v[1].ms, v[2].ms);
  for (size_t n = 0; n < f.size(); ++n) { std::vector<uint8_t> cut(f.begin(), f.begin() + (long)n); parseMidiFile(cut.data(), cut.size(), v); } unsigned x = 1; for (int k = 0; k < 20000; ++k) { auto g = f; for (int i = 0; i < 4; ++i) { x = x * 1103515245 + 12345; g[14 + (x >> 8) % (g.size() - 14)] = uint8_t(x >> 20); } parseMidiFile(g.data(), g.size(), v); }
}

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv); LiveEngine keepsTheRegistry; const auto dir = std::filesystem::temp_directory_path() / ("openstage-fx-" + newUid()); std::filesystem::create_directories(dir);
  int n = 0; for (auto& d : sonora::ProcessorRegistry::list()) n += d.id.rfind("osg.", 0) == 0; CHECK(n == 10, "%d processors", n);
  std::setvbuf(stdout, nullptr, _IONBF, 0);   // what was reached stays in the log when the test is stopped
  std::puts("midi effects"); midiFx(); std::puts("script"); script(); std::puts("playback"); playback(dir); std::puts("loopback"); loopback(); midiFiles();
  std::filesystem::remove_all(dir); std::puts(fails ? "fx FAILED" : "fx ok"); return fails != 0;
}
