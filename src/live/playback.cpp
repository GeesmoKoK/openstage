// osg.playback: plays an audio file. The file is cut into chunks; a worker decodes those around the playhead, the first ones
// and those at markers, so the audio thread only reads memory. Also works as an instrument (Keys parameter).
#include <chrono>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <thread>
#include "../../engine/dsp/src/base.h"
#include "audio_file.h"
#include "group.h"
#include "processors.h"
#include "rt.h"
#include "sonora/dsp_api.h"
#include "sonora/timestretch.h"

namespace osg {
namespace {
using namespace sonora;
using dsp::Base;

std::vector<std::pair<std::string, double>> readCues(const std::string& path, int rate) {
  std::vector<std::pair<std::string, double>> out;
  std::ifstream f(fsPath(path), std::ios::binary);
  char h[12];
  if (!f.read(h, 12) || std::memcmp(h, "RIFF", 4) || std::memcmp(h + 8, "WAVE", 4)) return out;
  std::map<uint32_t, std::pair<std::string, uint32_t>> cue;
  auto labels = [&](const std::vector<uint8_t>& b) {
    for (size_t i = 4; i + 12 <= b.size();) {
      const uint32_t n = dsp::getU32(&b[i + 4]);
      if (!std::memcmp(&b[i], "labl", 4) && n >= 4 && n <= b.size() - i - 8) {
        const std::string s(reinterpret_cast<const char*>(b.data() + i + 12), (size_t)n - 4); cue[dsp::getU32(&b[i + 8])].first = s.c_str();
      }
      if (n > b.size()) break;
      i += 8 + n + (n & 1);
    }
  };
  for (uint8_t c[8]; f.read((char*)c, 8);) {
    const uint32_t n = dsp::getU32(c + 4); const auto next = (std::streamoff)f.tellg() + (std::streamoff)n + (std::streamoff)(n & 1);
    const bool isCue = !std::memcmp(c, "cue ", 4);
    if ((isCue || !std::memcmp(c, "LIST", 4)) && n >= 4 && n < (1u << 24)) {
      std::vector<uint8_t> b(n);
      if (!f.read((char*)b.data(), n)) break;
      if (isCue) { for (size_t i = 4; i + 24 <= n; i += 24) cue[dsp::getU32(&b[i])].second = dsp::getU32(&b[i + 20]); }
      else if (!std::memcmp(b.data(), "adtl", 4)) labels(b);
    }
    f.seekg(next);
  }
  for (auto& [id, v] : cue) out.push_back({v.first.empty() ? "Marker " + std::to_string(id) : v.first, (double)v.second / rate});
  std::stable_sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.second < b.second; });
  return out;
}

using Markers = std::vector<std::pair<std::string, double>>;  // name, seconds; in order
constexpr int kChunk = 16384, kTaps = 16, kPhases = 256;
struct File {
  std::string path; int ch = 2, rate = 48000; int64_t frames = 0;
  Markers cues;                       // markers in the file itself
  std::unique_ptr<std::atomic<float*>[]> chunk; size_t n = 0;
  std::unique_ptr<AudioDecoder> dec;  // worker
  ~File() { for (size_t i = 0; i < n; ++i) delete[] chunk[i].load(); }
};
// Windowed sinc, so that 44.1 kHz files and varispeed stay clean.
const float* sincTable() {
  static const std::vector<float> t = [] {
    std::vector<float> v((kPhases + 1) * kTaps);
    for (int p = 0; p <= kPhases; ++p) {
      double sum = 0;
      for (int k = 0; k < kTaps; ++k) {
        const double x = k - (kTaps / 2 - 1) - (double)p / kPhases, w = std::fabs(x) >= kTaps / 2 ? 0 : 0.5 + 0.5 * std::cos(dsp::kPiD * x / (kTaps / 2));
        sum += v[(size_t)(p * kTaps + k)] = (float)((std::fabs(x) < 1e-9 ? 1 : std::sin(dsp::kPiD * x) / (dsp::kPiD * x)) * w);
      }
      for (int k = 0; k < kTaps; ++k) v[(size_t)(p * kTaps + k)] /= (float)sum;
    }
    return v;
  }();
  return t.data();
}

class Playback : public Base, public dsp::SampleLoadable, public PlaybackApi, public OfflineAware, private GroupMember {
 public:
  enum { PLAY, SYNC, SNAP, CYCLE, CSTART, CEND, FADEIN, FADEOUT, TRANSP, FINE, SPEED, KEEP, FROM, GROUP, VOL, NEXTM, PREVM, GOTO, TOSTART, AUTO, FTEMPO, KEYS, FADE };
  Playback() {
    add("Play", "", 0, 1, 0, true, 2); add("Sync", "", 0, 1, 1, true, 2);   // starts and stops with the transport
    add("Snap", "", 0, 4, 0, true, 5);                                      // off, beat, bar, cycle, marker
    add("Cycle", "", 0, 1, 0, true, 2); add("Cycle Start", "s", 0, 36000, 0); add("Cycle End", "s", 0, 36000, 0);  // both 0 = from the marker before the playhead to the next one
    add("Fade In", "s", 0, 20, 0); add("Fade Out", "s", 0, 20, 0);
    add("Transpose", "st", -24, 24, 0, true, 49); add("Fine", "ct", -100, 100, 0); add("Speed", "%", 25, 200, 100);
    add("Keep Pitch", "", 0, 1, 1, true, 2); add("Play From", "", 0, 3, 0, true, 4);  // start, where it stopped, current marker, where the clock is
    add("Group", "", 0, 26, 0, true, 27); add("Volume", "dB", -60, 12, 0);
    add("Next Marker", "", 0, 1, 0, true, 2); add("Previous Marker", "", 0, 1, 0, true, 2); add("Go To Marker", "", 0, 99, 0, true, 100);
    add("Return To Start", "", 0, 1, 0, true, 2); add("Play On Select", "", 0, 1, 0, true, 2);
    add("File Tempo", "bpm", 0, 400, 0);                                    // > 0: speed follows the concert's tempo
    add("Keys", "", 0, 2, 0, true, 3);                                      // off, any key plays while held, keys from C1 (36) jump to markers
    add("Fade", "", 0, 1, 0, true, 2);                                      // down to silence in the time of Fade Out, then stop; off again brings it back
    sincTable();
  }
  ~Playback() override {
    leave();
    quit_ = true; if (th_.joinable()) th_.join();
    delete cur_.load(); delete marks_.load();
  }
  void onPrepare() override {
    ts_ = TimeStretcherRegistry::create("sonora.phasevocoder"); ts_->prepare(sr_, 2, maxBlock_);
    const int cap = std::max(ts_->lead().ahead, maxBlock_ * 24) + 64;
    for (auto& s : src_) s.assign((size_t)cap, 0.f);
  }
  void reset() override { on_ = false; gain_ = 0; pend_ = 0; lastSample_ = -1; tsOn_ = false; }
  void setParam(int id, float v) override {
    if (loading_ && (id == PLAY || id == FADE || momentary(id))) return;   // settings that come back do not start or move anything
    const float old = getParam(id); Base::setParam(id, v);
    if (id == GROUP) group_ = pi(GROUP);
    if (!loading_) { if (id == PLAY) tell(Play, pb(PLAY)); if (id == CYCLE && v != old) tell(Cycle, pb(CYCLE)); if (id == FADE && v != old) tell(Fade, pb(FADE)); if (v >= 0.5f && (id == NEXTM || id == PREVM)) tell(Step, id == NEXTM ? 1 : -1); }
    if (id == PLAY) play_.store(pb(PLAY) ? 1 : 2);
    if (id == GOTO && v != old) jumpTo(pi(GOTO));
    if (v >= 0.5f && momentary(id)) { Base::setParam(id, 0); if (id == NEXTM) step_ += 1; if (id == PREVM) step_ -= 1; if (id == TOSTART) locate(start()); }   // springs back: every press counts
  }
  bool loadState(const uint8_t* b, size_t n) override {
    { std::lock_guard<std::mutex> l(mx_); own_.reset(); }
    loading_ = true; const bool ok = Base::loadState(b, n); loading_ = false;
    std::unique_lock<std::mutex> l(mx_); auto* f = cur_.load(); auto next = std::make_unique<const Markers>(f ? marksOf(*f) : Markers()); l.unlock();
    show(std::move(next)); return ok;
  }
  void setMarkers(std::vector<std::pair<std::string, double>> m) override {
    { std::lock_guard<std::mutex> l(mx_); auto* f = cur_.load(); if (!f) return; const double len = (double)f->frames / f->rate; for (auto& k : m) k.second = std::clamp(k.second, 0.0, len); std::stable_sort(m.begin(), m.end(), [](auto& a, auto& b) { return a.second < b.second; }); own_ = {baseName(f->path), m}; }
    show(std::make_unique<const Markers>(std::move(m)));
  }
  // Any thread but the audio one.
  bool loadFile(const std::string& path) override {
    auto f = std::make_unique<File>(); std::string err;
    f->dec = openAudioFile(path, &err);
    if (!f->dec || f->dec->channels < 1 || f->dec->sampleRate <= 0) return false;
    if (f->dec->frames < 0) { int64_t n = 0; std::vector<float> t((size_t)f->dec->channels * 4096); while (size_t k = f->dec->read(t.data(), 4096)) n += (int64_t)k; f->dec->frames = n; f->dec->seek(0); }
    f->path = path; f->ch = f->dec->channels; f->rate = f->dec->sampleRate; f->frames = f->dec->frames; f->cues = readCues(path, f->rate);
    f->n = (size_t)((f->frames + kChunk - 1) / kChunk); f->chunk.reset(new std::atomic<float*>[f->n + 1]());
    for (size_t i = 0; i < std::min<size_t>(f->n, 3); ++i) load(*f, i);
    std::lock_guard<std::mutex> l(mx_);
    auto* oldMarks = marks_.exchange(new const Markers(marksOf(*f)));
    File* old = cur_.exchange(f.release());
    shown_ = 0; seek_ = -2;
    if (old) { grace(); delete old; }
    delete oldMarks;   // no file, no markers in use: the wait above covers both
    if (!th_.joinable()) th_ = std::thread([this] { work(); });
    return true;
  }
  void setOffline(bool o) override { offline_ = o; }

  double position() const override { std::lock_guard<std::mutex> l(mx_); auto* f = cur_.load(); return f ? shown_.load() / f->rate : 0; }
  double length() const override { std::lock_guard<std::mutex> l(mx_); auto* f = cur_.load(); return f ? (double)f->frames / f->rate : 0; }
  double barSeconds() const override { return bar_; }
  bool isPlaying() const override { return running_; }
  std::vector<std::pair<std::string, double>> markers() const override { std::lock_guard<std::mutex> l(mx_); return *marks_.load(); }
  std::string filePath() const override { std::lock_guard<std::mutex> l(mx_); auto* f = cur_.load(); return f ? f->path : std::string(); }
  void locate(double s) override {
    seek_.store(std::max(0.0, s));
    tell(Jump, s);
  }

  void process(AudioBuf& a, const AudioBuf*, const MidiBuf& in, MidiBuf&, const TransportInfo& t) override {
    dsp::DenormGuard dg;
    const int N = a.nframes;
    for (int c = 0; c < a.nch; ++c) std::fill(a.ch[c], a.ch[c] + N, 0.f);
    seq_.fetch_add(1);  // odd: the file and its chunks are in use
    struct Leave { std::atomic<uint32_t>& s; ~Leave() { s.fetch_add(1); } } leave{seq_};
    File* f = cur_.load(); mk_ = marks_.load();
    const bool fresh = t.samplePos != lastSample_; lastSample_ = t.samplePos + N;
    bar_ = pb(SYNC) ? 240 / std::max(1.0, t.bpm) * t.tsNum / std::max(1, t.tsDen) * speed(t.bpm) : 0;
    if (fresh) {  // back after a patch change
      gPlay_ = 0; gJump_ = -1; gStep_ = 0; wasPlaying_ = t.playing && !pb(SYNC);
      if (pb(AUTO)) on(true);
      else if (on_ && !pb(PLAY)) on_ = false;
    }
    if (!f || !f->frames) return;
    if (int c = gPlay_.exchange(0)) { play_ = c; Base::setParam(PLAY, c == 1); }
    if (double j = gJump_.exchange(-1); j >= 0) seek_ = j;
    if (int s = gStep_.exchange(0)) step_ += s;
    cycle(*f);
    if (int c = play_.exchange(0)) on(c == 1);
    if (pb(SYNC) && t.playing != wasPlaying_) { on(t.playing); if (t.playing) Base::setParam(PLAY, 1); else Base::setParam(PLAY, 0); }
    wasPlaying_ = t.playing;
    if (int s = step_.exchange(0)) markerStep(*f, s, t);
    if (double s = seek_.exchange(-1); s == -2) { pos_ = start() * f->rate; tsOn_ = false; xf_ = 0; section_ = nullptr; cycle(*f); } else if (s >= 0) { jump_ = s; pend_ |= 4; }
    if (pi(KEYS)) for (int i = 0; i < in.n; ++i) {
      const auto& e = in.ev[i]; const int st = e.status & 0xF0; const bool dn = st == 0x90 && e.d2;
      if (st != 0x90 && st != 0x80) continue;
      if (pi(KEYS) == 1) { if (dn) { ++keys_; on(true); } else if (keys_ > 0 && !--keys_) on(false); }
      else if (dn && e.d1 >= 36 && (size_t)(e.d1 - 36) < mk_->size()) { jump_ = (*mk_)[(size_t)(e.d1 - 36)].second; pend_ |= 4; if (!on_) on(true); }
    }
    int at = 0;
    if (pend_) {
      const double due = snapFrames(*f, t);
      if (due < N) { run(*f, a, 0, at = (int)due, t.bpm); bpm_ = t.bpm; clock_ = t.playing ? std::max(0.0, (t.ppq + at * t.bpm / 60 / sr_) * 60 / t.bpm) : -1; commit(*f); section_ = nullptr; cycle(*f); }
    }
    run(*f, a, at, N, t.bpm);
    shown_.store(head(*f)); running_ = on_ && !stopping_;
  }

 private:
  void told(What w, double v) override {   // from a member of the group
    if (w == Play) { gPlay_ = v > 0 ? 1 : 2; if (v <= 0) Base::setParam(PLAY, 0); }
    else if (w == Jump) gJump_ = v; else if (w == Step) gStep_ += (int)v; else if (w == Cycle) Base::setParam(CYCLE, (float)v); else if (w == Fade) Base::setParam(FADE, (float)v);
  }
  double start() const { return pb(CYCLE) ? p(CSTART) : 0; }
  void on(bool v) { pend_ = (pend_ & 4) | (v ? 1 : 2); }
  void jumpTo(int m) { std::lock_guard<std::mutex> l(mx_); const auto& k = *marks_.load(); if ((size_t)m < k.size()) locate(k[(size_t)m].second); }
  static bool momentary(int id) { return id == NEXTM || id == PREVM || id == TOSTART; }
  static std::string baseName(const std::string& p) { return p.substr(p.find_last_of("/\\") + 1); }
  const Markers& marksOf(const File& f) const { return own_ && own_->first == baseName(f.path) ? own_->second : f.cues; }   // with mx_
  void show(std::unique_ptr<const Markers> m) {
    const Markers* old; { std::lock_guard<std::mutex> l(mx_); old = marks_.exchange(m.release()); }
    grace(); delete old;   // without the lock: offline the audio thread may be waiting for the worker, which needs it
  }
  // Markers of the user's own, with the name of the file they belong to.
  void saveExtra(std::vector<uint8_t>& o) const override {
    std::lock_guard<std::mutex> l(mx_); if (!own_) return;
    auto str = [&](const std::string& s) { dsp::putU32(o, (uint32_t)s.size()); o.insert(o.end(), s.begin(), s.end()); };
    str(own_->first); dsp::putU32(o, (uint32_t)own_->second.size());
    for (auto& [n, t] : own_->second) { str(n); dsp::putU32(o, (uint32_t)std::lround(t * 10000)); }
  }
  bool loadExtra(const uint8_t* b, size_t n) override {
    size_t i = 0; bool ok = true;
    auto num = [&]() -> uint32_t { if (n - i < 4) { ok = false; return 0; } i += 4; return dsp::getU32(b + i - 4); };
    auto str = [&] { const size_t k = num(); if (k > n - i) { ok = false; return std::string(); } i += k; return std::string((const char*)b + i - k, k); };
    std::pair<std::string, Markers> r; r.first = str();
    for (uint32_t k = num(); ok && k > 0; --k) { auto s = str(); const double t = num() / 10000.0; if (ok) r.second.push_back({s, t}); }
    if (!ok) return false;
    std::stable_sort(r.second.begin(), r.second.end(), [](auto& a, auto& c) { return a.second < c.second; });
    std::lock_guard<std::mutex> l(mx_); own_ = std::move(r); return true;
  }
  // The part that Cycle repeats: the two times when they are set, else the section between markers that holds the playhead.
  void cycle(const File& f) {
    if (!pb(CYCLE)) { cyc_ = false; return; }
    const double a = p(CSTART) * f.rate, b = p(CEND) * f.rate;
    if (a > 0 || b > 0) { cs_ = std::min(a, std::max(0.0, (double)f.frames - 64)); ce_ = b > cs_ + 64 ? std::min(b, (double)f.frames) : (double)f.frames; section_ = nullptr; }
    else if (!cyc_ || section_ != mk_) {
      const double h = head(f); cs_ = 0; ce_ = (double)f.frames; section_ = mk_;
      for (auto& m : *mk_) { const double t = m.second * f.rate; if (t > (double)f.frames - 64) break; if (t <= h + 0.5) cs_ = t; else if (t > cs_ + 64) { ce_ = t; break; } }
    }
    cyc_ = true;
  }
  void markerStep(const File& f, int s, const TransportInfo& t) {
    const double now = head(f) / f.rate, len = (double)f.frames / f.rate;
    if (mk_->empty()) { jump_ = std::clamp(now + s * (pb(SYNC) ? 8 * t.tsNum * 4.0 / std::max(1, t.tsDen) * 60 / std::max(1.0, t.bpm) * speed(t.bpm) : 20), 0.0, len); pend_ |= 4; return; }  // eight bars or 20 s
    if (s > 0) { for (auto& m : *mk_) if (m.second > now + 0.01) { jump_ = m.second; pend_ |= 4; return; } if (!on_) { jump_ = len; pend_ |= 4; } return; }
    jump_ = 0; for (auto& m : *mk_) if (m.second < now - 0.5) jump_ = m.second;
    pend_ |= 4;
  }
  // Frames until the pending command falls due.
  double snapFrames(const File& f, const TransportInfo& t) const {
    const int snap = pi(SNAP); const double spb = sr_ * 60 / std::max(1.0, t.bpm);
    if (snap == 1 || snap == 2) {
      const double u = snap == 1 ? 1 : t.tsNum * 4.0 / std::max(1, t.tsDen), r = std::ceil(t.ppq / u - 1e-6) * u - t.ppq;
      return std::max(0.0, std::round(r * spb));
    }
    if (snap >= 3 && on_) {
      double to = cyc_ && head(f) < ce_ ? ce_ : (double)f.frames;
      if (snap == 4) for (auto& m : *mk_) if (m.second * f.rate > head(f) + 1) { to = std::min(to, m.second * f.rate); break; }
      return std::max(0.0, (to - head(f)) / rate(f, t.bpm));
    }
    return 0;
  }
  std::atomic<double> bar_{0};
  double speed(double bpm) const { return p(SPEED) * 0.01 * (p(FTEMPO) > 0 ? bpm / p(FTEMPO) : 1); }
  double rate(const File& f, double bpm) const { return speed(bpm) * f.rate / sr_; }  // file frames per output frame
  // What is heard now; the stretcher has read further.
  double head(const File&) const {
    if (!tsOn_) return pos_;
    const double h = pos_ - ahead_;
    return cyc_ && h < cs_ && pos_ >= cs_ ? h + ce_ - cs_ : std::max(0.0, h);
  }
  void leaveStretch(const File& f) { pos_ = head(f); tsOn_ = false; }
  void commit(const File& f) {
    const int w = pend_; pend_ = 0;
    if (w & 2) { if (on_) stopping_ = true; }
    if (w & 1) { if (!on_ && pi(FROM) != 1) { double to = start(); if (pi(FROM) == 2) for (auto& m : *mk_) if (m.second * f.rate <= pos_ + 0.5) to = m.second; if (pi(FROM) == 3 && clock_ >= 0) { to += clock_ * speed(bpm_); if (cyc_ && ce_ > cs_ && to * f.rate >= ce_) to = (cs_ + std::fmod(to * f.rate - cs_, ce_ - cs_)) / f.rate; } pos_ = std::min(to * f.rate, (double)f.frames); } if (on_ && !stopping_) { if (w & 4) jumpFade(f); return; } on_ = true; stopping_ = false; gain_ = 0; tsOn_ = false; slow_ = false; Base::setParam(FADE, 0); }
    if (w & 4) { if (on_ && !(w & 1)) jumpFade(f); else { pos_ = std::min(jump_ * f.rate, (double)f.frames); tsOn_ = false; } }
  }
  void jumpFade(const File& f) { oldPos_ = head(f); xf_ = kXf; pos_ = std::min(jump_ * f.rate, (double)f.frames); tsOn_ = false; }

  float at(const File& f, int64_t i, int c) const {
    if (i < 0 || i >= f.frames) return 0;
    const float* d = f.chunk[(size_t)(i / kChunk)].load(std::memory_order_acquire);
    return d ? d[(i % kChunk) * f.ch + std::min(c, f.ch - 1)] : 0.f;
  }
  void frame(const File& f, double pos, double r, float out[2]) const {
    const int64_t i = (int64_t)std::floor(pos); const double fr = pos - (double)i;
    if (fr < 1e-9 && r == 1) { out[0] = at(f, i, 0); out[1] = at(f, i, 1); return; }
    const double ph = fr * kPhases; const int q = (int)ph; const float w = (float)(ph - q);
    const float* h = sincTable() + q * kTaps; float s[2] = {};
    for (int k = 0; k < kTaps; ++k) { const float c = h[k] + (h[k + kTaps] - h[k]) * w; const int64_t j = i + k - (kTaps / 2 - 1); s[0] += c * at(f, j, 0); s[1] += c * at(f, j, 1); }
    out[0] = s[0]; out[1] = s[1];
  }
  // Next frames of the file at rate r, going round the cycle.
  void pull(const File& f, float* l, float* r, int n, double step) {
    const double end = cyc_ && !past_ ? ce_ : 1e18, len = end - cs_;
    for (int i = 0; i < n; ++i) {
      float s[2]; frame(f, pos_, step, s);
      if (pos_ > end - kXf && pos_ < end && len > 4 * kXf) {  // short crossfade into the start of the cycle
        float b[2]; frame(f, pos_ - len, step, b); const float w = (float)((pos_ - end + kXf) / kXf);
        for (int c = 0; c < 2; ++c) s[c] += (b[c] - s[c]) * w;
      }
      l[i] = s[0]; r[i] = s[1]; pos_ += step;
      if (pos_ >= end) pos_ -= len;
    }
  }
  void run(const File& f, AudioBuf& a, int from, int to, double bpm) {
    if (!on_ || a.nch < 1) return;
    if (offline_) for (int64_t c = (int64_t)head(f) / kChunk, k = std::max<int64_t>(0, c); k <= c + 1; ++k) wait(f, k);
    if (offline_ && cyc_) wait(f, (int64_t)cs_ / kChunk);
    const float vol = dsp::dB2lin(p(VOL)), up = 1.f / (float)std::max(48.0, p(FADEIN) * sr_), down = 1.f / (float)std::max(192.0, p(FADEOUT) * sr_), fd = p(FADEOUT) > 0 ? down : 1.f / (float)(4 * sr_);
    const bool fade = pb(FADE); slow_ |= fade;
    const double base = f.rate / sr_, sp = std::clamp(speed(bpm), 0.05, 8.0), semis = p(TRANSP) + p(FINE) * 0.01;
    const bool keep = pb(KEEP) && std::fabs(sp - 1) > 1e-6, stretch = keep || semis != 0;
    for (int i = from; i < to;) {
      const int n = std::min(to - i, maxBlock_);
      if (!stretch) leaveStretch(f);
      past_ = cyc_ && pos_ >= ce_;   // a jump beyond the cycle: plays on from there
      float *l = a.ch[0] + i, *r = a.nch > 1 ? a.ch[1] + i : src_[2].data();
      if (stretch) {
        // Keep Pitch off: speed is in the resampler; on: in the stretcher.
        const double step = keep ? base : base * sp;
        ts_->setRatio(keep ? 1 / sp : 1, semis);
        const float* in[2] = {src_[0].data(), src_[1].data()}; float* out[2] = {l, r};
        if (!tsOn_) {
          tsOn_ = true; ts_->reset(); const auto ld = ts_->lead(); const double p0 = pos_;
          pos_ -= ld.before * step; pull(f, src_[0].data(), src_[1].data(), ld.ahead, step); ts_->prime(in, ld.ahead);
          float* junk[2] = {src_[2].data(), src_[3].data()};
          for (int s = ld.skip; s > 0;) { const int k = std::min(s, maxBlock_), q = ts_->inputRequired(k); pull(f, src_[0].data(), src_[1].data(), q, step); ts_->process(in, q, junk, k); s -= k; }
          ahead_ = pos_ - p0; if (ahead_ < 0) ahead_ += ce_ - cs_;
        }
        const int q = std::min(ts_->inputRequired(n), (int)src_[0].size());
        pull(f, src_[0].data(), src_[1].data(), q, step); ts_->process(in, q, out, n);
      } else { pull(f, l, r, n, base * sp); }
      const bool ended = (!cyc_ || past_) && head(f) >= (double)f.frames;
      for (int k = 0; k < n; ++k) {
        if (xf_ > 0) { float o[2]; frame(f, oldPos_, base * sp, o); oldPos_ += base * sp; const float w = (float)xf_-- / kXf; l[k] += (o[0] - l[k]) * w; r[k] += (o[1] - r[k]) * w; }
        gain_ = stopping_ ? std::max(0.f, gain_ - down) : fade ? std::max(0.f, gain_ - fd) : std::min(1.f, gain_ + (slow_ ? fd : up));
        l[k] *= gain_ * vol; r[k] *= gain_ * vol;
      }
      i += n;
      if (!fade && gain_ >= 1) slow_ = false;
      if (((stopping_ || fade) && gain_ <= 0) || ended) { Base::setParam(FADE, 0); slow_ = false; if (ended) pos_ = 0, tsOn_ = false; else leaveStretch(f); Base::setParam(PLAY, 0); on_ = stopping_ = false; for (int c = 0; c < a.nch; ++c) std::fill(a.ch[c] + i, a.ch[c] + to, 0.f); return; }
    }
  }

  // ---- worker ----
  static void load(File& f, size_t i) {
    auto* d = new float[(size_t)kChunk * (size_t)f.ch]();
    if (f.dec->seek((int64_t)i * kChunk)) for (size_t got = 0; got < kChunk;) { const size_t k = f.dec->read(d + got * (size_t)f.ch, kChunk - got); if (!k) break; got += k; }
    f.chunk[i].store(d, std::memory_order_release);
  }
  void grace() const { const uint32_t s = seq_.load(); while ((s & 1) && seq_.load() == s) std::this_thread::sleep_for(std::chrono::microseconds(200)); }  // until the block that may still read has ended
  void wait(const File& f, int64_t c) const { if (c < (int64_t)f.n) while (!f.chunk[(size_t)c].load(std::memory_order_acquire) && !quit_ && cur_.load() == &f) { want_.store(c); std::this_thread::yield(); } }
  void work() {
    std::vector<char> keep;
    // Memory taken from the audio thread, with the block that may still read it. Never wait for that block here:
    // offline it may itself be waiting for this thread to load something.
    std::vector<std::pair<std::unique_ptr<float[]>, uint32_t>> old;
    while (!quit_) {
      bool did = false;
      {
        std::lock_guard<std::mutex> l(mx_);
        File& f = *cur_.load();
        keep.assign(f.n, 0);
        auto mark = [&](double sec, int k) { for (int64_t c = (int64_t)(sec * f.rate) / kChunk, e = c + k; c < e; ++c) if (c >= 0 && c < (int64_t)f.n) keep[(size_t)c] = 1; };
        // Within ten seconds of the playhead; the first second of every place it can jump to.
        const int near = 1 + 10 * f.rate / kChunk, jump = 2 + f.rate / kChunk;
        mark(shown_.load() / f.rate - 1, near); mark(0, jump); mark(p(CSTART), jump);
        for (auto& m : *marks_.load()) mark(m.second, jump);
        if (const int64_t w = want_.exchange(-1); w >= 0 && w < (int64_t)f.n) { keep[(size_t)w] = 1; if (!f.chunk[(size_t)w].load()) { load(f, (size_t)w); did = true; } }
        size_t first = f.n, cur = (size_t)(shown_.load() / kChunk);
        for (size_t k = 0; k < f.n; ++k) { const size_t c = (cur + k) % f.n; if (keep[c] && !f.chunk[c].load()) { first = c; break; } }
        if (first < f.n) { load(f, first); did = true; }
        else for (size_t c = 0; c < f.n; ++c) if (!keep[c] && f.chunk[c].load()) { std::unique_ptr<float[]> d(f.chunk[c].exchange(nullptr)); old.emplace_back(std::move(d), seq_.load()); }
        std::erase_if(old, [&](auto& o) { return !(o.second & 1) || seq_.load() != o.second; });
      }
      if (!did) std::this_thread::sleep_for(std::chrono::milliseconds(offline_ ? 1 : 15));
    }
  }

  static constexpr int kXf = 256;
  std::atomic<File*> cur_{nullptr}; std::atomic<const Markers*> marks_{new Markers()}; std::optional<std::pair<std::string, Markers>> own_; std::atomic<bool> loading_{false}; mutable std::mutex mx_;  // mx_: worker and control thread only
  std::thread th_; std::atomic<bool> quit_{false}, offline_{false}, running_{false};
  mutable std::atomic<uint32_t> seq_{0}; mutable std::atomic<int64_t> want_{-1};
  std::atomic<double> shown_{0}, seek_{-1}; std::atomic<int> play_{0}, step_{0}, gPlay_{0}, gStep_{0}; std::atomic<double> gJump_{-1};  // g: from the group; dropped while the patch does not sound
  std::unique_ptr<TimeStretcher> ts_; std::vector<float> src_[4];
  // audio thread
  double pos_ = 0, oldPos_ = 0, jump_ = 0, ahead_ = 0, lastSample_ = -1; int xf_ = 0, pend_ = 0 /* 1 play 2 stop 4 jump */, keys_ = 0;
  const Markers *mk_ = nullptr, *section_ = nullptr; double cs_ = 0, ce_ = 0; double clock_ = -1, bpm_ = 120; bool cyc_ = false, past_ = false, slow_ = false;  // cycle: from, to in frames; slow: coming back from a fade
  bool on_ = false, stopping_ = false, wasPlaying_ = false, tsOn_ = false; float gain_ = 0;
};
}  // namespace
std::unique_ptr<sonora::Processor> makePlayback() { return std::make_unique<Playback>(); }
}  // namespace osg
