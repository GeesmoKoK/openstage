// osg.loopback: records its input into a loop and plays it, with layers on top. The loop lives in two buffers cut into chunks:
// a new layer copies each chunk it touches to the other buffer, so undo and redo only flip which copy is heard.
#include "../../engine/dsp/src/base.h"
#include "group.h"
#include "audio_file.h"
#include <QFile>
#include <QTemporaryDir>
#include <thread>
#include "processors.h"

namespace osg {
namespace {
using namespace sonora;

class Loopback : public dsp::Base, public LoopbackApi, private GroupMember {
 public:
  enum { REC, PLAY, MODE, REV, UNDO, CLEAR, BARS, SYNC, FADETIME, SPEED, LEVEL, MONITOR, FEEDBACK, FROM, GROUP, FADE, ONSELECT, ONCLOCK, TEMPO, SNAP };
  static constexpr int kMaxSec = 180, kC = 1024, kXf = 256;
  Loopback() {
    add("Record", "", 0, 1, 0, true, 2); add("Play", "", 0, 1, 0, true, 2);
    add("Mode", "", 0, 1, 0, true, 2);                               // overdub, replace
    add("Reverse", "", 0, 1, 0, true, 2); add("Undo", "", 0, 1, 0, true, 2);  // 1 = without the last layer
    add("Clear", "", 0, 1, 0, true, 2);
    add("Length", "bars", 0, 64, 0, true, 65);                       // 0 = until Record is pressed again
    add("Sync", "", 0, 1, 1, true, 2);                               // actions wait for Snap To while the transport runs
    add("Fade Out", "s", 0, 20, 0); add("Speed", "%", 25, 200, 100); add("Loop Level", "dB", -60, 6, 0);
    add("Monitor", "", 0, 1, 1, true, 2); add("Feedback", "%", 0, 100, 100);  // of the older layers on each pass
    add("Play From", "", 0, 2, 0, true, 3);                          // start, where it stopped, as if it had never stopped
    add("Group", "", 0, 26, 0, true, 27);                            // shared with the playbacks
    add("Fade", "", 0, 1, 0, true, 2);                               // down to silence in the time of Fade Out, then stop; off again brings it back
    for (const char* n : {"On Select", "On Clock Start"}) add(n, "", 0, 4, 0, true, 5);   // nothing, clear, play, record, clear and record
    add("Set Tempo", "", 0, 1, 0, true, 2);                          // the first take without Sync and Length sets the tempo and starts the clock
    add("Snap To", "", 0, 3, 2, true, 4);                            // with Sync: at once, beat, bar, end of the loop
  }
  ~Loopback() override { leave(); }
  void onPrepare() override {
    const size_t n = (size_t)(kMaxSec * sr_ / kC + 2);
    std::vector<float> keep;   // a loop outlives another sample rate. ponytail: straight lines between samples, a real resampler if the highs matter
    if (n != nc_ && len_ > 1 && st_ != Recording && rate_ > 0) {
      const auto at = [&](int64_t k, int c) { return buf_[which_[(size_t)(k / kC)]].get()[k * 2 + c]; }; keep.resize((size_t)std::max<int64_t>(1, std::llround((double)len_ * sr_ / rate_)) * 2);
      for (size_t k = 0; k < keep.size() / 2; ++k) { const double x = (double)k * rate_ / sr_; const int64_t i = std::min<int64_t>((int64_t)x, len_ - 1); const float f = (float)(x - (double)i); for (int c = 0; c < 2; ++c) keep[k * 2 + (size_t)c] = at(i, c) * (1 - f) + at((i + 1) % len_, c) * f; }
    }
    rate_ = sr_;
    if (n != nc_) { nc_ = n; for (auto& b : buf_) b.reset((float*)std::calloc(n * kC * 2, sizeof(float))); which_.assign(n, 0); dirty_.assign(n, 0); for (auto& k : peak_) k.assign(n, 0); seen_ = std::vector<std::atomic<float>>(n); len_ = 0; st_ = Empty; }
    if (!keep.empty()) setAudio(keep);
  }
  double rate_ = 0;   // that the buffers are made for
  void reset() override {}  // a loop outlives patch changes; Clear empties it
  void setParam(int id, float v) override {
    const float old = getParam(id); Base::setParam(id, v);
    if (id == GROUP) group_ = pi(GROUP);
    if (v != old) { if (id == REC) tell(Record, pb(REC)); if (id == PLAY) tell(GroupMember::Play, pb(PLAY)); if (id == UNDO) tell(Undo, pb(UNDO)); if (id == REV) tell(Reverse, pb(REV)); if (id == FADE) tell(Fade, pb(FADE)); }
    if (id == REC && v != old) rec_ = v >= 0.5f ? 1 : 2;
    if (id == PLAY && v != old) play_ = v >= 0.5f ? 1 : 2;
    if (id == UNDO && v != old) flip_ = true;
    if (id == CLEAR && v >= 0.5f) { clear_ = true; Base::setParam(CLEAR, 0); }   // springs back: every press counts
  }
  State state() const override { return st_; }
  double position() const override { return shownPos_ / sr_; }
  double length() const override { return (double)len_ / sr_; }
  double barSeconds() const override { return shownBar_; }
  std::vector<float> peaks() const override { std::vector<float> o((size_t)((len_ + kC - 1) / kC)); for (size_t i = 0; i < o.size(); ++i) o[i] = seen_[i].load(std::memory_order_relaxed); return o; }

  double takeTempo() override { return tempo_.load(std::memory_order_relaxed) > 0 ? tempo_.exchange(0) : 0; }
  double rate() const override { return sr_; }
  std::vector<float> audio() const override {
    if (st_ == Recording || st_ == Overdubbing) return {};
    std::vector<float> o((size_t)len_ * 2); for (size_t k = 0; k < o.size() / 2; ++k) { const float* s = buf_[which_[k / kC]].get() + k * 2; o[k * 2] = s[0]; o[k * 2 + 1] = s[1]; } return o;
  }
  void setAudio(const std::vector<float>& x) override {
    if (!buf_[0]) return;
    while (busy_.exchange(true, std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::microseconds(200));   // process() steps aside meanwhile
    const int64_t n = std::min<int64_t>((int64_t)x.size() / 2, maxLen());
    std::copy(x.begin(), x.begin() + n * 2, buf_[0].get()); std::fill(which_.begin(), which_.end(), 0); std::fill(dirty_.begin(), dirty_.end(), 0);
    for (size_t c = 0; c < (size_t)((n + kC - 1) / kC); ++c) { float m = 0; for (size_t k = c * kC * 2; k < std::min((c + 1) * kC * 2, (size_t)n * 2); ++k) m = std::max(m, std::fabs(x[k])); peak_[0][c] = m; seen_[c].store(m, std::memory_order_relaxed); }
    len_ = n; st_ = n ? Stopped : Empty; pos_ = ghost_ = 0; shownPos_ = 0; pend_ = tail_ = flipXf_ = 0; gain_ = wet_ = 0; stopping_ = slow_ = false; rec_ = play_ = 0; flip_ = clear_ = false; quiet(REC); quiet(PLAY); quiet(UNDO);
    busy_.store(false, std::memory_order_release);
  }

  void process(AudioBuf& a, const AudioBuf*, const MidiBuf&, MidiBuf&, const TransportInfo& t) override {
    dsp::DenormGuard dg;
    const int N = a.nframes; if (a.nch < 1 || !buf_[0] || !buf_[1]) return;
    const bool back = t.samplePos != lastSample_; const double away = lastSample_ < 0 ? 0 : std::max(0.0, t.samplePos - lastSample_); lastSample_ = t.samplePos + N;   // after a patch change
    if (back) roam(away);
    if (busy_.exchange(true, std::memory_order_acquire)) { if (!pb(MONITOR)) for (int c = 0; c < std::min(a.nch, 2); ++c) std::fill(a.ch[c], a.ch[c] + N, 0.f); return; }
    struct Done { std::atomic<bool>& b; ~Done() { b.store(false, std::memory_order_release); } } done{busy_};
    const int act = back ? pi(ONSELECT) : t.playing && !ran_ ? pi(ONCLOCK) : 0; ran_ = t.playing;
    if (act == 1 || act == 4) clear_ = true;
    if (clear_.exchange(false)) { st_ = Empty; len_ = 0; pos_ = 0; gain_ = 0; pend_ = 0; tail_ = 0; std::fill(which_.begin(), which_.end(), 0); std::fill(dirty_.begin(), dirty_.end(), 0); quiet(REC); quiet(PLAY); quiet(UNDO); }
    if (back) gRec_ = gPlay_ = 0;   // what the group did meanwhile is past
    if (act == 2 && len_ > 0) { play_ = 1; Base::setParam(PLAY, 1); }
    if (act >= 3) { rec_ = 1; Base::setParam(REC, 1); }
    if (int c = gRec_.exchange(0)) { rec_ = c; Base::setParam(REC, c == 1); }
    if (int c = gPlay_.exchange(0)) { play_ = c; Base::setParam(PLAY, c == 1); if (c == 2) Base::setParam(REC, 0); }
    if (int c = rec_.exchange(0)) pend_ = c == 1 ? pRec : (st_ == Armed ? 0 : pRecEnd), st_ = c == 1 && st_ == Empty ? Armed : c == 2 && st_ == Armed ? Empty : st_.load();
    if (int c = play_.exchange(0)) pend_ = c == 1 ? pPlay : pStop;
    if (flip_.exchange(false)) for (size_t c = 0; c < nc_; ++c) which_[c] ^= dirty_[c], flipXf_ = kXf, seen_[c].store(peak_[which_[c]][c], std::memory_order_relaxed);
    bpm_ = std::max(1.0, t.bpm); bar_ = t.tsNum * 4.0 / std::max(1, t.tsDen);
    const double spb = sr_ * 60 / std::max(1.0, t.bpm), bar = t.tsNum * 4.0 / std::max(1, t.tsDen);
    shownBar_ = pb(SYNC) ? bar * 60 / bpm_ * p(SPEED) * 0.01 : 0;
    int64_t due = !pend_ ? -1 : 0;
    if (pend_ && !(pend_ == pStop && st_ != Recording) && pb(SYNC) && t.playing && pi(SNAP)) {
      const double step = std::fabs(p(SPEED)) * 0.01;
      if (pi(SNAP) == 3 && len_ > 0 && (st_ == Playing || st_ == Overdubbing)) {   // where the loop starts again
        const double left = pb(REV) ? pos_ : (double)len_ - pos_; const bool there = pb(REV) ? pos_ >= (double)len_ - step : pos_ < step;
        due = there ? 0 : pb(REV) ? (int64_t)std::floor(left / step) + 1 : (int64_t)std::ceil(left / step);
      } else { const double unit = pi(SNAP) == 1 ? 4.0 / std::max(1, t.tsDen) : pi(SNAP) == 3 && pi(BARS) ? pi(BARS) * bar : bar; due = std::llround((std::ceil(t.ppq / unit - 1e-6) * unit - t.ppq) * spb); }
    }
    const int64_t want = pi(BARS) ? std::min<int64_t>(std::llround(pi(BARS) * bar * spb), maxLen()) : maxLen();
    const float lev = dsp::dB2lin(p(LEVEL)), up = 1.f / 192, fd = p(FADETIME) > 0 ? 1.f / std::max(192.f, p(FADETIME) * (float)sr_) : 1.f / (4 * (float)sr_), fb = p(FEEDBACK) * 0.01f;
    const bool mon = pb(MONITOR), rev = pb(REV), rep = pi(MODE) == 1; const double sp = p(SPEED) * 0.01; const bool unity = std::fabs(sp - 1) < 1e-4;
    bool fade = pb(FADE); slow_ |= fade;
    float *L = a.ch[0], *R = a.nch > 1 ? a.ch[1] : a.ch[0];
    for (int i = 0; i < N; ++i) {
      if (due == i) { command(); due = -1; }
      const float in[2] = {L[i], R[i]}; float o[2] = {};
      if (st_ == Recording) {
        put(len_, in); shownPos_ = (double)++len_;
        if (len_ >= want) close(pi(BARS) > 0 && pb(REC));
      } else if (len_ > 0 && (st_ == Playing || st_ == Overdubbing)) {
        const int64_t k = std::min((int64_t)pos_, len_ - 1);
        if (unity) get(k, o);
        else { float x[2], y[2]; get(k, x); get(k + 1 < len_ ? k + 1 : 0, y); const float w = (float)(pos_ - (double)k); for (int c = 0; c < 2; ++c) o[c] = x[c] + (y[c] - x[c]) * w; }
        if (flipXf_ > 0) {  // undo and redo fade over
          const float w = (float)flipXf_-- / kXf; const size_t c = (size_t)(k / kC); const float* q = buf_[which_[c] ^ dirty_[c]].get() + k * 2;
          o[0] += (q[0] - o[0]) * w; o[1] += (q[1] - o[1]) * w;
        }
        if (tail_ > 0) {  // the input goes on for a moment, so that the end runs into the start
          const float w = (float)tail_-- / kXf; float x[2]; get(k, x);
          for (int c = 0; c < 2; ++c) { o[c] = x[c] * (1 - w); x[c] += (in[c] - x[c]) * w; if (!mon) o[c] = x[c]; }
          put(k, x);
        }
        const float tgt = st_ == Overdubbing && unity ? 1.f : 0.f; wet_ += std::clamp(tgt - wet_, -up, up);
        if (wet_ > 0) {
          touch(k); float x[2]; get(k, x);
          const float hold = 1 - wet_ * (1 - (rep ? 0.f : fb));
          for (int c = 0; c < 2; ++c) x[c] = x[c] * hold + in[c] * wet_;
          put(k, x);
        }
        pos_ += rev ? -sp : sp;
        if (pos_ >= (double)len_) pos_ -= (double)len_; else if (pos_ < 0) pos_ += (double)len_;
        gain_ = stopping_ ? std::max(0.f, gain_ - up) : fade ? std::max(0.f, gain_ - fd) : std::min(1.f, gain_ + (slow_ ? fd : up));
        if (!fade && gain_ >= 1) slow_ = false;
        if ((stopping_ || fade) && gain_ <= 0) { stopping_ = fade = slow_ = false; quiet(FADE); st_ = Stopped; wet_ = 0; quiet(PLAY); quiet(REC); }
        shownPos_ = ghost_ = pos_;
      } else if (st_ == Stopped) roam(1);
      L[i] = (mon ? in[0] : 0) + o[0] * lev * gain_; if (a.nch > 1) R[i] = (mon ? in[1] : 0) + o[1] * lev * gain_;
    }
  }

 private:
  void told(What w, double v) override {   // from a member of the group
    if (w == Record) gRec_ = v > 0 ? 1 : 2; else if (w == GroupMember::Play) gPlay_ = v > 0 ? 1 : 2; else if (w == Fade) Base::setParam(FADE, (float)v); else if (w == Reverse) Base::setParam(REV, (float)v);
    else if (w == Undo && pb(UNDO) != (v > 0)) { Base::setParam(UNDO, (float)v); flip_ = true; }
  }
  enum { pRec = 1, pRecEnd, pPlay, pStop };
  int64_t maxLen() const { return (int64_t)(nc_ - 1) * kC; }
  void quiet(int id) { Base::setParam(id, 0); }
  void command() {
    const int c = pend_; pend_ = 0;
    if (c == pRec) {
      if (len_ == 0) { st_ = Recording; return; }
      std::fill(dirty_.begin(), dirty_.end(), 0); quiet(UNDO);     // a new layer; the one before can no longer be undone
      if (st_ == Stopped) start();
      st_ = Overdubbing;
    } else if (c == pRecEnd) { if (st_ == Recording) close(false); else if (st_ == Overdubbing) st_ = Playing; }
    else if (c == pPlay) { if (st_ == Recording) close(false); else if (len_ && st_ == Stopped) { start(); st_ = Playing; } stopping_ = false; }
    else if (c == pStop) { if (st_ == Recording) close(false); if (st_ == Playing || st_ == Overdubbing) stopping_ = true; }
  }
  void roam(double by) {   // where the loop would be by now
    if (len_ <= 0) return; const double n = (double)len_; ghost_ = std::fmod(ghost_ + by * p(SPEED) * 0.01 * (pb(REV) ? -1 : 1), n); if (ghost_ < 0) ghost_ += n;
  }
  void start() { if (pi(FROM) == 2) pos_ = std::min(ghost_, (double)std::max<int64_t>(0, len_ - 1)); if (!pi(FROM)) pos_ = pb(REV) && len_ ? (double)(len_ - 1) : 0; gain_ = 0; stopping_ = slow_ = false; quiet(FADE); }
  void close(bool overdub) {  // the first layer is complete
    if (len_ < 2 * kXf) { len_ = 0; st_ = Empty; return; }
    pos_ = pb(REV) ? (double)(len_ - 1) : 0; gain_ = 1; wet_ = 0; tail_ = pb(REV) ? 0 : kXf; stopping_ = false;
    st_ = overdub ? Overdubbing : Playing; Base::setParam(PLAY, 1); if (!overdub) quiet(REC);
    std::fill(dirty_.begin(), dirty_.end(), 0);
    if (pb(TEMPO) && !pb(SYNC) && !pi(BARS)) {   // as many whole bars as come nearest to the present tempo
      const double one = bar_ * 60 * sr_ / (double)len_, n = std::max(1.0, bpm_ / one), lo = std::floor(n), hi = lo + 1, b = one * (bpm_ / (one * lo) < one * hi / bpm_ ? lo : hi);
      if (b >= 20 && b <= 400) { tempo_ = b; ran_ = true; }   // the clock that starts now is ours: On Clock Start does not act
    }
  }
  float* cell(int64_t k) { const size_t c = (size_t)(k / kC); return buf_[which_[c]].get() + k * 2; }
  void get(int64_t k, float o[2]) { const float* s = cell(k); o[0] = s[0]; o[1] = s[1]; }
  void put(int64_t k, const float v[2]) {
    float* s = cell(k); s[0] = v[0]; s[1] = v[1];
    const size_t c = (size_t)(k / kC); float& m = peak_[which_[c]][c]; const float x = std::max(std::fabs(v[0]), std::fabs(v[1]));
    m = k % kC == (pb(REV) ? kC - 1 : 0) ? x : std::max(m, x); seen_[c].store(m, std::memory_order_relaxed);
  }
  void touch(int64_t k) {
    const size_t c = (size_t)(k / kC); if (dirty_[c]) return;
    const float* s = buf_[which_[c]].get() + c * kC * 2; which_[c] ^= 1; dirty_[c] = 1;
    std::copy(s, s + kC * 2, buf_[which_[c]].get() + c * kC * 2); peak_[which_[c]][c] = peak_[which_[c] ^ 1][c];
  }
  struct Free { void operator()(float* p) const { std::free(p); } };
  std::unique_ptr<float, Free> buf_[2]; std::vector<uint8_t> which_, dirty_; size_t nc_ = 0;
  std::vector<float> peak_[2]; std::vector<std::atomic<float>> seen_;   // highest level of each chunk: of both copies, and of the one that is heard
  std::atomic<int> rec_{0}, play_{0}, gRec_{0}, gPlay_{0}; double lastSample_ = -1; bool ran_ = false; std::atomic<bool> flip_{false}, clear_{false}, busy_{false};
  std::atomic<State> st_{Empty}; std::atomic<int64_t> len_{0}; std::atomic<double> shownPos_{0};
  std::atomic<double> tempo_{0}; double bpm_ = 120, bar_ = 4;
  std::atomic<double> shownBar_{0}; double ghost_ = 0;
  double pos_ = 0; int pend_ = 0, tail_ = 0, flipXf_ = 0; float gain_ = 0, wet_ = 0; bool stopping_ = false, slow_ = false;
};
}  // namespace
bool saveLoop(const LoopbackApi& l, const std::string& file, int bits, std::string* error) {
  const auto x = l.audio(); if (x.empty()) { if (error) *error = "There is no finished loop"; return false; }
  WriterSpec w; w.sampleRate = (int)std::lround(l.rate()); w.bits = bits; w.floatPcm = bits == 32;
  auto f = createAudioWriter(file, w, error); return f && f->write(x.data(), x.size() / 2) && f->close();
}
bool loadLoop(LoopbackApi& l, const std::string& file, std::string* error) {
  {  // counted, since the length a file states may be missing or wrong
    auto d = openAudioFile(file, error); if (!d) return false;
    if (d->sampleRate <= 0 || d->channels < 1 || d->channels > 64) { if (error) *error = "The file cannot be used as a loop"; return false; }
    std::vector<float> b((size_t)d->channels * 4096); const int64_t most = (int64_t)d->sampleRate * Loopback::kMaxSec; int64_t n = 0;
    for (size_t k; n <= most && (k = d->read(b.data(), 4096)) > 0;) n += (int64_t)k;
    if (n > most) { if (error) *error = "A loop can last three minutes at most"; return false; }
  }
  QTemporaryDir dir; const std::string at = dir.filePath("loop.wav").toStdString();   // at the rate of the engine
  std::vector<std::vector<float>> c; int sr = 0;
  if (!importAudioFile(file, at, (int)std::lround(l.rate()), 32, error) || !readWholeFile(at, c, sr, error)) return false;
  if (c.empty() || c[0].empty()) { if (error) *error = "The file is empty"; return false; }
  std::vector<float> x(c[0].size() * 2); for (size_t i = 0; i < c[0].size(); ++i) { x[i * 2] = c[0][i]; x[i * 2 + 1] = c.size() > 1 ? c[1][i] : c[0][i]; }
  l.setAudio(x); return true;
}
std::unique_ptr<sonora::Processor> makeLoopback() { return std::make_unique<Loopback>(); }
}  // namespace osg
