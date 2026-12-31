// MIDI effects: osg.arp, osg.chord, osg.transpose, osg.velocity, osg.noterepeat, osg.random, osg.modifier.
// They get no audio (nch 0). TransportInfo::ppq always advances, also when the transport is stopped.
#include "../../engine/dsp/src/base.h"
#include "processors.h"

namespace osg {
namespace {
using namespace sonora;
using dsp::syncBeats;
constexpr const char* kStepNames[16] = {"Step 1", "Step 2", "Step 3", "Step 4", "Step 5", "Step 6", "Step 7", "Step 8",
                                        "Step 9", "Step 10", "Step 11", "Step 12", "Step 13", "Step 14", "Step 15", "Step 16"};
constexpr const char* kPitch[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
constexpr const char* kOffsets[8] = {"Note 1", "Note 2", "Note 3", "Note 4", "Note 5", "Note 6", "Note 7", "Note 8"};

bool isOn(const MidiEvent& e) { return (e.status & 0xF0) == 0x90 && e.d2; }
bool isOff(const MidiEvent& e) { return (e.status & 0xF0) == 0x80 || ((e.status & 0xF0) == 0x90 && !e.d2); }
bool isKill(const MidiEvent& e) { return (e.status & 0xF0) == 0xB0 && (e.d1 == 120 || e.d1 == 123); }

// Events may be written for any later moment; process() sorts what is due and keeps overlapping equal notes in order.
class MidiFx : public dsp::Base {
 public:
  void process(AudioBuf& a, const AudioBuf*, const MidiBuf& in, MidiBuf& mo, const TransportInfo& t) override {
    N_ = a.nframes; n_ = 0; spb_ = sr_ * 60 / std::max(1.0, t.bpm);
    for (int i = 0; i < nq_;) {
      if (q_[i].at < N_) { emit(q_[i]); q_[i] = q_[--nq_]; } else ++i;
    }
    run(in, t);
    for (int i = 1; i < n_; ++i) { Ev e = ev_[i]; int j = i; for (; j > 0 && later(ev_[j - 1], e); --j) ev_[j] = ev_[j - 1]; ev_[j] = e; }
    for (int i = 0; i < n_; ++i) {
      const auto f = (uint32_t)std::clamp((int)ev_[i].at, 0, N_ - 1);
      MidiEvent e{f, ev_[i].st, ev_[i].d1, ev_[i].d2, nullptr, 0};
      uint8_t& c = count_[e.status & 15][e.d1 & 127];
      if (isOn(e)) { if (c++) midiPush(mo, {f, (uint8_t)(0x80 | (e.status & 15)), e.d1, 0, nullptr, 0}); }
      else if (isOff(e)) { if (c > 1) { --c; continue; } c = 0; }
      else if (isKill(e)) std::memset(count_, 0, sizeof count_);
      midiPush(mo, e);
    }
    for (int i = 0; i < nq_; ++i) q_[i].at -= N_;
  }
  void reset() override { nq_ = 0; std::memset(count_, 0, sizeof count_); std::memset(to_, 255, sizeof to_); std::memset(thru_, 0, sizeof thru_); }
 protected:
  struct Ev { double at; uint8_t st, d1, d2; uint32_t order; };
  virtual void run(const MidiBuf& in, const TransportInfo& t) = 0;
  void out(double at, int st, int d1, int d2) {
    Ev e{at, (uint8_t)st, (uint8_t)std::clamp(d1, 0, 127), (uint8_t)std::clamp(d2, 0, 127), order_++};
    if (at < N_) emit(e); else if (nq_ < (int)std::size(q_)) q_[nq_++] = e;
  }
  void out(const MidiEvent& e) { out(e.frame, e.status, e.d1, e.d2); }
  void kill(const MidiEvent& e) {   // not every instrument outside obeys these two: releases that were due later go first
    const int n = std::exchange(nq_, 0); for (int k = 0; k < n; ++k) if ((q_[k].st & 0xF0) == 0x80) out(e.frame, q_[k].st, q_[k].d1, 0);
    std::memset(to_, 255, sizeof to_); std::memset(thru_, 0, sizeof thru_); out(e); }
  // Does this note message go on as it is? A release does when its key did, whatever the switch says by now.
  bool through(const MidiEvent& e, bool open) { bool& f = thru_[e.status & 15][e.d1 & 127]; if (isOn(e)) { f |= open; return open; } return std::exchange(f, false) || open; }
  float rnd() { rng_ = rng_ * 1664525u + 1013904223u; return (float)(rng_ >> 8) / 16777216.f; }
  double spb_ = 24000; int N_ = 0;
  uint8_t to_[16][128];            // key -> note it was turned into, 255 = none
  bool thru_[16][128] = {};
  uint32_t rng_ = 1;
 private:
  static bool later(const Ev& a, const Ev& b) { return (int)a.at != (int)b.at ? a.at > b.at : a.order > b.order; }
  void emit(const Ev& e) { if (n_ < (int)std::size(ev_)) ev_[n_++] = e; }
  Ev q_[512], ev_[1024]; int nq_ = 0, n_ = 0; uint32_t order_ = 0; uint8_t count_[16][128] = {};
};

// Notes changed one to one: map() gives the new note (or -1 = drop); the note-off follows the note-on.
class NoteMapper : public MidiFx {
 protected:
  virtual int map(int note, int& vel) = 0;
  void run(const MidiBuf& in, const TransportInfo&) override {
    for (int i = 0; i < in.n; ++i) {
      MidiEvent e = in.ev[i];
      if (isKill(e)) { kill(e); continue; }
      const int st = e.status & 0xF0;
      if (st != 0x80 && st != 0x90 && st != 0xA0) { out(e); continue; }
      uint8_t& to = to_[e.status & 15][e.d1 & 127];
      if (isOn(e)) {
        int v = e.d2; const int n = map(e.d1, v);
        if (to != 255) out(e.frame, 0x80 | (e.status & 15), to, 0);
        to = 255;
        if (n < 0 || n > 127) continue;
        to = (uint8_t)n; out(e.frame, e.status, n, std::clamp(v, 1, 127));
      } else if (to != 255) { out(e.frame, e.status, to, e.d2); if (isOff(e)) to = 255; }
    }
  }
};

class Transpose : public NoteMapper {
 public:
  Transpose() {
    add("Transpose", "st", -48, 48, 0, true, 97); add("Root", "", 0, 11, 0, true, 12); add("Scale", "", 0, 15, 0, true, 16);
    for (int i = 0; i < 12; ++i) add(kPitch[i], "", 0, 1, 1, true, 2);
  }
 protected:
  int map(int note, int&) override {
    // chromatic, major, minor, harmonic minor, melodic minor, dorian, phrygian, lydian, mixolydian, locrian,
    // major pentatonic, minor pentatonic, blues, whole tone, diminished, user (bit 0 = root)
    static constexpr int scales[15] = {0xFFF, 0xAB5, 0x5AD, 0x9AD, 0xAAD, 0x6AD, 0x5AB, 0xAD5, 0x6B5, 0x56B, 0x295, 0x4A9, 0x4E9, 0x555, 0xB6D};
    int mask = 0;
    if (pi(2) < 15) mask = scales[pi(2)]; else for (int i = 0; i < 12; ++i) if (pb(3 + i)) mask |= 1 << i;
    const int n = note + pi(0), root = pi(1);
    for (int d = 0; d < 7; ++d) for (int s : {-d, d}) if (mask >> (((n + s - root) % 12 + 12) % 12) & 1) return n + s;
    return -1;
  }
};

class Velocity : public NoteMapper {
 public:
  Velocity() {
    add("Mode", "", 0, 2, 1, true, 3);   // compress/expand, add/scale, range
    add("Threshold", "", 1, 127, 64, true, 127); add("Ratio", ":1", 0.1f, 10, 1); add("Make-up", "", -127, 127, 0, true, 255);
    add("Add", "", -127, 127, 0, true, 255); add("Scale", "%", 0, 400, 100);
    add("Range Low", "", 1, 127, 1, true, 127); add("Range High", "", 1, 127, 127, true, 127); add("Random", "", 0, 64, 0, true, 65);
  }
 protected:
  int map(int note, int& vel) override {
    float v = (float)vel;
    switch (pi(0)) {
      case 0: v = v > p(1) ? p(1) + (v - p(1)) / p(2) : v; v += p(3); break;
      case 1: v = v * p(5) * 0.01f + p(4); break;
      default: v = p(6) + (v - 1) / 126 * (p(7) - p(6));
    }
    vel = std::clamp((int)std::lround(v + (rnd() * 2 - 1) * p(8)), 1, 127);
    return note;
  }
};

class Chord : public MidiFx, public ChordApi {
 public:
  Chord() {
    add("Mode", "", 0, 1, 0, true, 2);   // one chord moved by the key, or a chord per key
    add("Low Key", "", 0, 127, 0, true, 128); add("High Key", "", 0, 127, 127, true, 128); add("Strum", "ms", 0, 200, 0);
    static constexpr int def[8] = {0, 4, 7, -37, -37, -37, -37, -37};
    for (int i = 0; i < 8; ++i) add(kOffsets[i], "st", -37, 36, (float)def[i], true, 74);  // -37 = off
    for (auto& c : chord_) c.store(pack({0}), std::memory_order_relaxed);
  }
  void setChord(int key, const std::vector<int>& o) override { if (key >= 0 && key < 128) chord_[key].store(pack(o)); }
  std::vector<int> chord(int key) const override {
    std::vector<int> v; const uint64_t c = chord_[key & 127].load();
    for (int i = 0; i < 8; ++i) if (int8_t o = (int8_t)(c >> (8 * i)); o != -128) v.push_back(o);
    return v;
  }
  void reset() override { MidiFx::reset(); for (auto& c : act_) for (auto& x : c) x = kNone; }
 protected:
  void saveExtra(std::vector<uint8_t>& o) const override { for (auto& c : chord_) { const uint64_t v = c.load(); dsp::putU32(o, (uint32_t)v); dsp::putU32(o, (uint32_t)(v >> 32)); } }
  bool loadExtra(const uint8_t* b, size_t n) override {
    if (n < 1024) return false;
    for (int i = 0; i < 128; ++i) chord_[i].store(dsp::getU32(b + 8 * i) | (uint64_t)dsp::getU32(b + 8 * i + 4) << 32);
    return true;
  }
  void run(const MidiBuf& in, const TransportInfo&) override {
    for (int i = 0; i < in.n; ++i) {
      const MidiEvent e = in.ev[i];
      if (isKill(e)) { kill(e); for (auto& c : act_) for (auto& x : c) x = kNone; continue; }
      if (!isOn(e) && !isOff(e)) { out(e); continue; }
      uint64_t& a = act_[e.status & 15][e.d1]; const bool away = e.d1 < pi(1) || e.d1 > pi(2);
      if (through(e, away && (isOn(e) || a == kNone))) out(e);
      if (away && isOn(e)) continue;
      const int ch = e.status & 15; const double strum = p(3) * 0.001 * sr_;
      play(a, e, 0x80 | ch, 0, strum);
      a = kNone;
      if (!isOn(e)) continue;
      if (pi(0)) a = chord_[e.d1].load(std::memory_order_relaxed);
      else for (int k = 0; k < 8; ++k) { const int o = pi(4 + k); a = (a & ~(255ull << (8 * k))) | (uint64_t)(uint8_t)(int8_t)(o < -36 ? -128 : o) << (8 * k); }
      play(a, e, 0x90 | ch, e.d2, strum);
    }
  }
 private:
  static constexpr uint64_t kNone = 0x8080808080808080ull;
  static uint64_t pack(const std::vector<int>& o) {
    uint64_t v = kNone;
    for (size_t k = 0; k < o.size() && k < 8; ++k) v = (v & ~(255ull << (8 * k))) | (uint64_t)(uint8_t)(int8_t)std::clamp(o[k], -127, 127) << (8 * k);
    return v;
  }
  void play(uint64_t c, const MidiEvent& e, int st, int vel, double strum) {  // the off is as late as the on, so none is lost
    int k = 0;
    for (int i = 0; i < 8; ++i) {
      const int8_t o = (int8_t)(c >> (8 * i)); const int n = e.d1 + o;
      if (o != -128 && n >= 0 && n < 128) out(e.frame + strum * k++, st, n, vel);
    }
  }
  std::atomic<uint64_t> chord_[128]; uint64_t act_[16][128];
};

class NoteRepeat : public MidiFx {
 public:
  NoteRepeat() {
    add("Rate", "", 0, 14, 4, true, 15); add("Free Time", "ms", 10, 4000, 250); add("Repeats", "", 0, 32, 3, true, 33);
    add("Velocity Ramp", "%", 0, 200, 80); add("Transpose", "st", -24, 24, 0, true, 49); add("Gate", "%", 5, 100, 50); add("Thru", "", 0, 1, 1, true, 2);
  }
 protected:
  void run(const MidiBuf& in, const TransportInfo&) override {
    for (int i = 0; i < in.n; ++i) {
      const MidiEvent e = in.ev[i];
      if (isKill(e)) { kill(e); continue; }
      if ((!isOn(e) && !isOff(e)) || through(e, pb(6))) out(e);
      if (!isOn(e)) continue;
      const double step = syncBeats(pi(0)) > 0 ? syncBeats(pi(0)) * spb_ : p(1) * 0.001 * sr_;
      float v = e.d2; const int ch = e.status & 15;
      for (int k = 1; k <= pi(2); ++k) {
        v = std::min(127.f, v * p(3) * 0.01f); const int n = e.d1 + k * pi(4);
        if (v < 1 || n < 0 || n > 127) break;
        out(e.frame + k * step, 0x90 | ch, n, (int)std::lround(v)); out(e.frame + (k + p(5) * 0.01 * 0.999) * step, 0x80 | ch, n, 0);
      }
    }
  }
};

class Random : public MidiFx {
 public:
  Random() {
    add("Event", "", 0, 5, 0, true, 6);  // velocity, note, timing, pitch bend, aftertouch, controller
    add("Amount", "%", 0, 100, 20); add("Direction", "", 0, 2, 0, true, 3);  // both, up, down
    add("Controller", "", 0, 127, 1, true, 128); add("Seed", "", 0, 999, 0, true, 1000);  // 0 = other values every time
  }
  void reset() override { MidiFx::reset(); if (pi(4)) rng_ = (uint32_t)pi(4) * 7919u; std::memset(delay_, 0, sizeof delay_); }
 protected:
  void run(const MidiBuf& in, const TransportInfo&) override {
    if (pi(4) != seed_) { seed_ = pi(4); if (seed_) rng_ = (uint32_t)seed_ * 7919u; }
    for (int i = 0; i < in.n; ++i) {
      MidiEvent e = in.ev[i];
      if (isKill(e)) { kill(e); continue; }
      const int st = e.status & 0xF0, type = pi(0); const float r = (pi(2) == 0 ? rnd() * 2 - 1 : pi(2) == 1 ? rnd() : -rnd()) * p(1) * 0.01f;
      uint8_t& to = to_[e.status & 15][e.d1 & 127];
      if (isOn(e)) {
        double at = e.frame; int n = e.d1, v = e.d2;
        if (type == 0) v = std::clamp((int)std::lround(v + r * 127), 1, 127);
        if (type == 1) n = std::clamp((int)std::lround(n + r * 24), 0, 127);
        if (type == 2) at += std::fabs(r) * 0.1 * sr_;
        if (to != 255) out(e.frame, 0x80 | (e.status & 15), to, 0);
        to = (uint8_t)n; delay_[e.d1 & 127] = (float)(at - e.frame);
        out(at, e.status, n, v);
      } else if (isOff(e)) { if (to != 255) out(e.frame + delay_[e.d1 & 127], e.status, to, e.d2); to = 255; }
      else if (st == 0xE0 && type == 3) { const int b = std::clamp((e.d2 << 7 | e.d1) + (int)(r * 8191), 0, 16383); out(e.frame, e.status, b & 127, b >> 7); }
      else if (st == 0xD0 && type == 4) out(e.frame, e.status, (int)(e.d1 + r * 127), 0);
      else if (st == 0xB0 && type == 5 && e.d1 == pi(3)) out(e.frame, e.status, e.d1, (int)(e.d2 + r * 127));
      else out(e);
    }
  }
 private:
  float delay_[128] = {}; int seed_ = 0;
};

class Modifier : public MidiFx {
 public:
  Modifier() {
    add("Input", "", -2, 127, 1, true, 130);    // -1 pitch bend, -2 aftertouch, else the controller
    add("Output", "", -3, 127, 1, true, 131);   // the same, -3 = nothing
    add("Scale", "%", -400, 400, 100); add("Add", "", -127, 127, 0, true, 255); add("Thru", "", 0, 1, 0, true, 2);
  }
 protected:
  void run(const MidiBuf& in, const TransportInfo&) override {
    for (int i = 0; i < in.n; ++i) {
      const MidiEvent e = in.ev[i]; const int st = e.status & 0xF0, ch = e.status & 15;
      const int src = st == 0xE0 ? -1 : st == 0xD0 ? -2 : st == 0xB0 ? e.d1 : -99;
      if (src != pi(0) || isKill(e)) { out(e); continue; }
      if (pb(4)) out(e);
      const float v = std::clamp((src == -1 ? (e.d2 << 7 | e.d1) / 129.f : src == -2 ? e.d1 : e.d2) * p(2) * 0.01f + p(3), 0.f, 127.f);
      if (const int to = pi(1); to == -1) { const int b = std::min(16383, (int)std::lround(v * 129.f)); out(e.frame, 0xE0 | ch, b & 127, b >> 7); }
      else if (to == -2) out(e.frame, 0xD0 | ch, (int)std::lround(v), 0);
      else if (to >= 0) out(e.frame, 0xB0 | ch, to, (int)std::lround(v));
    }
  }
};

class Arp : public MidiFx {
 public:
  enum { RUN, RATE, MODE, OCT, GATE, SWING, VEL, LATCH, SYNC, LEN, STEP1, HOLD = STEP1 + 16, CLEAR, BACK };
  Arp() {
    add("Run", "", 0, 1, 1, true, 2); add("Rate", "", 1, 14, 5, true, 14);
    add("Order", "", 0, 7, 0, true, 8);   // up, down, up/down, down/up, outside in, random, as played, chord
    add("Octaves", "", 1, 4, 1, true, 4); add("Gate", "%", 5, 200, 80); add("Swing", "%", 0, 100, 0);
    add("Velocity", "", 0, 127, 0, true, 128);   // 0 = as played
    add("Latch", "", 0, 1, 0, true, 2); add("Start On", "", 0, 1, 0, true, 2);  // key, or the next step of the beat
    add("Steps", "", 1, 16, 16, true, 16);
    for (auto* n : kStepNames) add(n, "%", 0, 100, 100);  // velocity of the step, 0 = rest
    add("Latch Mode", "", 0, 2, 0, true, 3);     // what a key does to latched notes: start anew, transpose them, join them
    add("Clear", "", 0, 1, 0, true, 2); add("Delete Last", "", 0, 1, 0, true, 2);   // latched notes; they spring back
  }
  void reset() override { MidiFx::reset(); nh_ = 0; pedal_ = false; down_ = 0; k_ = 0; next_ = -1; }
 protected:
  struct Key { uint8_t note, vel, ch; bool down; };
  void run(const MidiBuf& in, const TransportInfo& t) override {
    if (pb(CLEAR)) { Base::setParam(CLEAR, 0); int n = 0; for (int k = 0; k < nh_; ++k) if (h_[k].down) h_[n++] = h_[k]; nh_ = n; }
    if (pb(BACK)) { Base::setParam(BACK, 0); if (nh_) --nh_; }
    b0_ = t.ppq; drop();   // Latch may have been switched off
    const bool jump = next_ >= 0 && std::fabs(b0_ - next_) > 0.01, rate = div() != div_;
    if (rate && !pb(SYNC)) { const double at = org_ + k_ * div_; div_ = div(); org_ = at; k_ = 0; }  // the next step stays where it was
    div_ = div();
    if ((jump || rate) && pb(SYNC)) grid(b0_); else if (jump) org_ += b0_ - next_;
    next_ = b0_ + N_ / spb_;
    double from = 0;
    for (int i = 0; i < in.n; ++i) {
      const MidiEvent& e = in.ev[i];
      const bool pedal = (e.status & 0xF0) == 0xB0 && e.d1 == 64;
      if (!pb(RUN)) { if (isKill(e)) { kill(e); down_ = 0; pedal_ = false; continue; } if (isOn(e) || isOff(e)) through(e, true); if (pedal) { pedal_ = e.d2 >= 64; const auto bit = (uint16_t)(1 << (e.status & 15)); down_ = (uint16_t)(pedal_ ? down_ | bit : down_ & ~bit); } out(e); continue; }
      if (isOff(e) && through(e, false)) out(e);   // pressed before Run was switched on
      if (pedal && e.d2 < 64 && down_ >> (e.status & 15) & 1) { down_ = (uint16_t)(down_ & ~(1 << (e.status & 15))); out(e); }
      steps(from, e.frame); from = e.frame;
      if (isKill(e)) { kill(e); nh_ = 0; down_ = 0; }
      else if (isOn(e)) press(e);
      else if (isOff(e)) { for (int k = 0; k < nh_; ++k) if (h_[k].note == e.d1 && h_[k].down) h_[k].down = false; drop(); }
      else if (pedal) { pedal_ = e.d2 >= 64; drop(); }
      else out(e);
    }
    if (pb(RUN)) steps(from, N_); else nh_ = 0;
  }
 private:
  double div() const { return syncBeats(pi(RATE)); }
  double stepBeat(long k) const { return (pb(SYNC) ? 0 : org_) + (k + (k & 1 ? p(SWING) * 0.005 : 0)) * div(); }
  void grid(double b) { k_ = (long)std::floor(b / div()) - 1; while (stepBeat(k_) < b - 1e-6) ++k_; }  // first step from b on
  void press(const MidiEvent& e) {
    bool any = false;
    for (int k = 0; k < nh_; ++k) any |= h_[k].down;
    if (!any && pb(LATCH) && nh_ && pi(HOLD) == 1) {   // the lowest note goes to the key, the others with it
      int low = 127, high = 0; for (int k = 0; k < nh_; ++k) { low = std::min<int>(low, h_[k].note); high = std::max<int>(high, h_[k].note); }
      const int by = e.d1 - low; if (high + by <= 127) for (int k = 0; k < nh_; ++k) h_[k].note = (uint8_t)(h_[k].note + by);
      return;
    }
    if (!any && pb(LATCH) && pi(HOLD) != 2) nh_ = 0;
    if (!nh_) {
      idx_ = 0; pat_ = 0;
      const double b = b0_ + e.frame / spb_;
      if (pb(SYNC)) grid(b); else { org_ = b; k_ = 0; }
    }
    for (int k = 0; k < nh_; ++k) if (h_[k].note == e.d1) { h_[k] = {e.d1, e.d2, (uint8_t)(e.status & 15), true}; return; }
    if (nh_ < 32) h_[nh_++] = {e.d1, e.d2, (uint8_t)(e.status & 15), true};
  }
  void drop() {
    if (pedal_ || pb(LATCH)) return;
    int n = 0; for (int k = 0; k < nh_; ++k) if (h_[k].down) h_[n++] = h_[k];
    nh_ = n;
  }
  void steps(double from, double to) {
    while (nh_) {
      const double f = (stepBeat(k_) - b0_) * spb_;
      if (f >= to - 1e-3) return;
      ++k_;
      if (f < from - 1) continue;
      const float lvl = p(STEP1 + pat_ % pi(LEN)) * 0.01f; ++pat_;
      if (lvl <= 0) continue;
      Key s[32]; std::copy(h_, h_ + nh_, s);
      if (pi(MODE) != 6) std::sort(s, s + nh_, [](const Key& a, const Key& b) { return a.note < b.note; });
      const int c = nh_ * pi(OCT); const long i = idx_++;
      if (pi(MODE) == 7) { for (int k = 0; k < nh_; ++k) note(f, s[k], (int)(i % pi(OCT)), lvl); continue; }
      int j = 0;
      switch (pi(MODE)) {
        case 1: j = c - 1 - (int)(i % c); break;
        case 2: case 3: { const int per = std::max(1, 2 * c - 2); j = (int)(i % per); if (j >= c) j = per - j; if (pi(MODE) == 3) j = c - 1 - j; break; }
        case 4: j = (int)(i % c); j = j & 1 ? c - 1 - j / 2 : j / 2; break;
        case 5: j = std::min(c - 1, (int)(rnd() * c)); break;
        default: j = (int)(i % c);
      }
      note(f, s[j % nh_], j / nh_, lvl);
    }
  }
  void note(double f, const Key& k, int oct, float lvl) {
    const int n = k.note + 12 * oct; if (n > 127) return;
    out(f, 0x90 | k.ch, n, std::max(1, (int)std::lround((pi(VEL) ? pi(VEL) : k.vel) * lvl)));
    out(f + div() * spb_ * p(GATE) * 0.01, 0x80 | k.ch, n, 0);
  }
  Key h_[32]; int nh_ = 0; bool pedal_ = false; uint16_t down_ = 0;   // channels whose pedal the instrument has seen go down
   double org_ = 0, b0_ = 0, next_ = -1, div_ = 0; long k_ = 0, idx_ = 0, pat_ = 0;
};
}  // namespace

std::unique_ptr<sonora::Processor> makeArp() { return std::make_unique<Arp>(); }
std::unique_ptr<sonora::Processor> makeChord() { return std::make_unique<Chord>(); }
std::unique_ptr<sonora::Processor> makeTranspose() { return std::make_unique<Transpose>(); }
std::unique_ptr<sonora::Processor> makeVelocity() { return std::make_unique<Velocity>(); }
std::unique_ptr<sonora::Processor> makeNoteRepeat() { return std::make_unique<NoteRepeat>(); }
std::unique_ptr<sonora::Processor> makeRandom() { return std::make_unique<Random>(); }
std::unique_ptr<sonora::Processor> makeModifier() { return std::make_unique<Modifier>(); }
}  // namespace osg
