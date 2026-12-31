#include "live_engine.h"
#include <QStandardPaths>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <set>
#include <thread>
#include "../../engine/dsp/src/base.h"
#include "audio_file.h"
#include "dsp_util.h"
#include "processors.h"
#include "rt.h"
#include "sonora/dsp_api.h"
#include "sonora/processor_registry.h"

namespace osg {
namespace {
using namespace sonora;
using dsp::dB2lin;
constexpr int kEv = 1024, kHw = 64, kPorts = 64, kHeld = 128, kSends = 8;
constexpr int kBend = -1, kTouch = -2, kProgram = -3, kBypass = -1;   // kBypass: as a plug-in mapping's paramId

const bool registered = [] {
  auto add = [](const char* id, const char* cat, const char* name, bool inst, std::unique_ptr<Processor> (*f)()) { ProcessorRegistry::add({id, cat, name, inst, f}); };
  add("osg.playback", "Playback", "Playback", true, makePlayback);
  add("osg.loopback", "Playback", "Loopback", false, makeLoopback);
  add("osg.arp", "MIDI", "Arpeggiator", false, makeArp);
  add("osg.chord", "MIDI", "Chord Trigger", false, makeChord);
  add("osg.transpose", "MIDI", "Transposer", false, makeTranspose);
  add("osg.velocity", "MIDI", "Velocity", false, makeVelocity);
  add("osg.noterepeat", "MIDI", "Note Repeat", false, makeNoteRepeat);
  add("osg.random", "MIDI", "Randomizer", false, makeRandom);
  add("osg.modifier", "MIDI", "Modifier", false, makeModifier);
  add("osg.script", "MIDI", "Script", false, makeScript);
  return true;
}();

int64_t nowNs() { return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
bool foreignState(const Bytes& b) { return b.size() >= 4 && !std::memcmp(b.data(), "UCuA", 4); }   // the original plug-in's block: not ours to read

// The driver without hardware: calls back in real time, silence in.
class NullDriver : public IAudioDriver {
 public:
  ~NullDriver() override { close(); }
  std::string name() const override { return "null"; }
  std::vector<AudioDeviceInfo> listDevices() override { AudioDeviceInfo d; d.id = "null"; d.name = "No Device"; d.driver = "null"; d.backend = "VIRTUAL"; d.inChannels = d.outChannels = 2; return {d}; }
  bool open(const AudioDeviceConfig& c, AudioCallback* cb) override {
    close(); cfg_ = c; cb_ = cb;
    if (c.sampleRate < 8000 || c.bufferSize < 1 || c.inChannels < 0 || c.outChannels < 0 || c.inChannels > kHw || c.outChannels > kHw) return false;
    in_.assign((size_t)(c.inChannels * c.bufferSize), 0.f); out_.assign((size_t)(c.outChannels * c.bufferSize), 0.f);
    return true;
  }
  bool start() override {
    if (!cb_ || run_) return cb_ != nullptr;
    run_ = true;
    th_ = std::thread([this] {
      auto t = std::chrono::steady_clock::now();
      while (run_) { cycle(); t += std::chrono::nanoseconds((int64_t)(1e9 * cfg_.bufferSize / cfg_.sampleRate)); std::this_thread::sleep_until(t); }
    });
    return true;
  }
  void stop() override { run_ = false; if (th_.joinable()) th_.join(); }
  void close() override { stop(); cb_ = nullptr; }
  bool isRunning() const override { return run_; }
  int sampleRate() const override { return cfg_.sampleRate; }
  int bufferSize() const override { return cfg_.bufferSize; }
  int inputChannels() const override { return cfg_.inChannels; }
  int outputChannels() const override { return cfg_.outChannels; }
  int64_t pump(int64_t n) override { int64_t d = 0; if (cb_ && !run_) for (; d < n; d += cfg_.bufferSize) cycle(); return d; }
 private:
  void cycle() {
    const float* i[kHw]; float* o[kHw];
    for (int c = 0; c < cfg_.inChannels; ++c) i[c] = &in_[(size_t)(c * cfg_.bufferSize)];
    for (int c = 0; c < cfg_.outChannels; ++c) o[c] = &out_[(size_t)(c * cfg_.bufferSize)];
    cb_->audioCallback(i, cfg_.inChannels, o, cfg_.outChannels, cfg_.bufferSize);
  }
  AudioDeviceConfig cfg_; AudioCallback* cb_ = nullptr; std::vector<float> in_, out_; std::atomic<bool> run_{false}; std::thread th_;
};
SONORA_REGISTER_DRIVER("null", NullDriver);

// Port names as small numbers. Reading a name back is lock-free; a new name takes the lock (never on the audio thread).
class Ports {
 public:
  int id(std::string s) {
    if (s.empty()) return -1;
    for (const char* p : {"in:", "out:"}) if (s.rfind(p, 0) == 0) s.erase(0, std::strlen(p));
    for (int i = 0, n = n_.load(std::memory_order_acquire); i < n; ++i) if (*v_[i] == s) return i;
    std::lock_guard<std::mutex> l(mx_);
    const int n = n_;
    for (int i = 0; i < n; ++i) if (*v_[i] == s) return i;
    if (n == kPorts) return kPorts - 1;
    v_[n] = std::make_unique<std::string>(std::move(s)); n_.store(n + 1, std::memory_order_release);
    return n;
  }
  std::string name(int i) const { return i >= 0 && i < n_.load(std::memory_order_acquire) ? *v_[i] : std::string(); }
 private:
  std::unique_ptr<std::string> v_[kPorts]; std::atomic<int> n_{0}; std::mutex mx_;
};

struct Inst {                        // a plug-in; lives as long as its slot, whatever the graph does
  std::string id; std::shared_ptr<Processor> p;
  std::map<int, float> params; Bytes state; std::string file;   // what the concert last asked for
  std::map<int, float> home;         // hosted plug-ins: mapped parameters as they were in that state, control thread
  std::atomic<bool> bypass{false}; int mBypass = -1;
  float wet = 1; bool off = false;   // audio thread
  LoopbackApi* loop = nullptr; int noFile = 0;
};
struct Delay { std::vector<float> b[2]; int at = 0; };
struct Held { int16_t port; uint8_t ch, note, outSt, out; };
struct Smooth { float v = 0; bool set = false; float next(float t, float k) { return v += (t - v) * k; } void start(float t) { if (!set) { v = t; set = true; } } };

struct StripState {                  // what a strip keeps between graphs
  std::string uid; int id = 0;
  std::map<int, std::shared_ptr<Inst>> inst;                    // control thread; key = Mapping::slot
  float mGain = -1, mPan = -9; int mMute = -1, mSolo = -1, mProgram = -2; std::array<float, kSends> mSend; // last values from the concert
  std::shared_ptr<Delay> delay;
  std::atomic<float> gain{1}, pan{0}, expr{1}, send[kSends], cc[130], peak[2];
  std::atomic<bool> mute{false}, solo{false}, finished{false}, feedback{false};
  std::atomic<int> program{-1};                                 // sent last to an external instrument
  std::atomic<int> tuneBend{0};                                 // master tuning for plug-ins that cannot be tuned
  // ---- audio thread ----
  std::vector<float> buf[2]; MidiEvent ev[kEv]; int nEv = 0;
  Held held[kHeld]; int nHeld = 0, pedalNotes = 0; bool sustain = false, killing = false;
  int bend = 8192, touch = 0, sentTune = 0; uint64_t block = 0; bool live = false, panic = false;
  double age = 0, quiet = 0; float fade = 1;
  Smooth fader, coef[4], sendS[kSends];
  int zeroAt = 0, crossings = 0, hot = 0, calm = 0, winPos = 0; double gapSum = 0, gapSq = 0, energy = 0, lastRms = 0; float prev = 0;  // feedback detector
  StripState() { mSend.fill(-1); for (auto& s : send) s = 0; for (auto& c : cc) c = -1; for (auto& p : peak) p = 0; }
};

struct Fx { std::shared_ptr<Inst> i; std::shared_ptr<StripState> side; };
struct Move { int port, channel, cc, to; };
struct GStrip {                      // a strip as compiled from the concert; never changes
  std::shared_ptr<StripState> st; StripType type; int level = 0;
  Fx instr; std::vector<Fx> fx; std::vector<std::shared_ptr<Inst>> midi; std::shared_ptr<Delay> delay;
  int input, output; bool inStereo, outBus, outStereo, protect, stereoPan; float width;
  int port = -1, altPort = -1, channel = 0;
  bool fBend, fMod, fSus, fExp, fTouch, volCc, panCc, exprCc;
  std::vector<CcTransform> transforms; std::vector<Move> moves;
  int transpose, keyLow, keyHigh, floatLow, floatHigh, velLow, velHigh; RangeOverride over;
  uint8_t vel[128]; float noteFactor[128];
  struct { int bus; SendMode mode; } sends[kSends]; int nSends = 0;
  int outPort = -1, outCh = 0, program = -1, msb = -1, lsb = -1;
  bool deaf = false; int latency = 0; bool rings = false;   // left alone after a patch change until it is silent by itself
};
struct Entry { std::shared_ptr<GStrip> g; bool tail = false, kill = false; int from = 0; /* entry that plays our instrument */ bool shared = false; };

struct CtlState {
  std::string uid; std::atomic<float> value{0}, hw{-1}; std::atomic<bool> picked{true}, fromHw{false};
  float reported = -1;               // control thread
};
// Has a place of its own in the concert, so that saving can keep it. A player that runs is no setting.
inline bool keepable(const Mapping& m, const std::string& plugin) {
  return m.kind == Mapping::Plugin ? plugin != "osg.playback" && plugin != "osg.loopback" : m.kind != Mapping::DoAction && (m.param <= StripParam::Solo || m.param == StripParam::SendLevel);
}
inline bool noSuchSend(const Mapping& m) { return (m.kind == Mapping::Strip || m.kind == Mapping::AllStrips) && m.param == StripParam::SendLevel && (m.index < 0 || m.index >= kSends); }
struct GMap {
  Mapping m; std::shared_ptr<StripState> st; std::shared_ptr<Inst> i; float lo = 0, hi = 1; int steps = 0;
  float norm(float x) const { return m.min + (m.max - m.min) * evalCurve(m.curve, x); }
};
struct GControl {
  std::shared_ptr<CtlState> st; ControlType type; Assignment hw; int port = -1, feedback = -1; HwMove move; bool mapped = false;
  std::vector<GMap> maps;
};
struct Bus { std::vector<float> b[2]; bool solo = false; };
struct Program { int program, bank; std::string uid; };
struct Graph {
  std::vector<Entry> e; std::vector<int> order; std::vector<int> lastReader; std::vector<std::shared_ptr<Bus>> bus; int splits[128] = {};   // floating width of the split above each key
  std::vector<GControl> controls; std::vector<Program> programs;
  int progChannel = -1, progPort = -1, panLaw = 0; bool passUnmapped = true, sendUnused = true;
  decltype(ConcertDoc::metronome) metro;
  std::map<int, float> feel;   // by port, -1 = the others: exponent for the velocity, from the keyboards of the layout
  std::shared_ptr<StripState> master; int tuner = -1;   // entry the tuner hears: the first audio strip of the patch, else of its set or the concert
};

struct In { enum Kind : uint8_t { Midi, Direct, StripCc, Panic, Gone } kind = Midi; int16_t port = -1; uint8_t st = 0, d1 = 0, d2 = 0; int strip = 0, cc = 0; float v = 0; int64_t t = 0; int frame = 0; };
struct Up { enum Kind : uint8_t { Monitor, Learn, Act, Select } kind; int16_t port; uint8_t st, d1, d2; bool used; Action a; float v; int bank; int64_t t; };
struct MOut { int16_t port; uint8_t n, b[3]; };
struct Pair { float l, r; };

bool isToggle(Action a) { return a == Action::Tuner || a == Action::MasterMute || a == Action::Metronome || a == Action::Record || a == Action::PlayStop || a == Action::ComparePatch; }
bool isValue(Action a) { return a == Action::MasterTuning || a == Action::Tempo || a == Action::CurrentProgram || a == Action::LinkQuantum || a == Action::SmartTab || a == Action::ImagePage; }
}  // namespace

struct LiveEngine::Impl : AudioCallback {
  LiveEngine& api;
  explicit Impl(LiveEngine& a) : api(a) { (void)registered; for (auto& p : keys) for (auto& k : p) k = 0; std::memset(side, 0, sizeof side); alloc(); }

  // ================================================================ shared state
  Ports ports, outs;
  MpscQueue<In, 8192> evq; Ring<Up, 8192> up; Ring<MOut, 8192> mout; Ring<Pair, 1 << 18> rec; Ring<Pair, 1 << 14> tune;
  std::atomic<Graph*> next{nullptr}, inUse{nullptr};
  std::atomic<double> bpm{120}, beatsA{0}, silence{8}; std::atomic<int> sigNum{4}, sigDen{4}, cmd{0} /* 1 play 2 stop 3 continue 4 play at once: who sends the clock does not wait */, octave{0}, hwMove{(int)HwMove::Jump};
  std::atomic<bool> playingA{false}, metroOn{false}, muted{false}, learning{false}, recOn{false}, countIn{false}, tunerA{false}, clockIn{true};
  std::atomic<int> recOut{0}, tunerInput{-1}, sounding{0}; std::atomic<uint32_t> blocks{0}, dropped{0};
  std::atomic<float> cpuA{0}, masterPeak[2]{};
  std::atomic<int64_t> heard[kPorts][16] = {};                   // time of the last channel message
  std::atomic<uint16_t> keys[kPorts][128];                       // bit per channel
  uint16_t pedal[kPorts] = {};                                   // sustain pedals that are down; audio thread
  std::atomic<bool> recLost{false};                              // the file cannot be written any more
  std::atomic<int64_t> lastMidi{0};
  std::atomic_flag rendering = ATOMIC_FLAG_INIT;
  double sr = 48000; int maxBlock = 512; bool offline = false;    // change only while nothing renders

  // ================================================================ control thread
  ConcertDoc* doc = nullptr; std::string cur, pend; LiveSettings set; std::string tempoFrom, rootTempo; std::atomic<bool> moved{false};
  std::unique_ptr<Graph> graph; std::vector<std::unique_ptr<Graph>> retired; std::vector<std::shared_ptr<StripState>> toReset;
  std::map<std::string, std::shared_ptr<StripState>> states; std::map<std::string, std::shared_ptr<CtlState>> ctls;
  std::map<int, int> busIds; std::vector<std::shared_ptr<Bus>> buses;
  std::vector<std::string> prefetch; int nextId = 1; Strip metroStrip;
  std::unique_ptr<IAudioDriver> drv; double tuneOffset = 0;
  std::function<void(const Assignment&, const MidiIn&)> learnFn;
  std::vector<int64_t> taps; bool compare = false; std::map<const void*, std::map<int, float>> kept; std::map<StripState*, std::pair<float, float>> keptMix;
  std::vector<float> tunerBuf; std::string recPath, err; std::thread recTh, outTh; std::atomic<bool> outQuit{false};
  std::function<void(const std::string&, const uint8_t*, size_t)> direct;

  std::vector<Node*> path() const { return doc && doc->root ? pathTo(*doc->root, cur) : std::vector<Node*>{}; }

  // Bus numbers of the concert (any size) -> buffers, in the order in which they are first used. 0 = no bus.
  int busId(int n) { if (n < 1) return 0; auto [i, fresh] = busIds.try_emplace(n, (int)buses.size()); if (fresh) buses.push_back(newBus()); return i->second; }
  std::shared_ptr<Bus> newBus() const { auto b = std::make_shared<Bus>(); for (auto& c : b->b) c.assign((size_t)maxBlock, 0.f); return b; }

  std::shared_ptr<CtlState> ctl(const std::string& uid) { auto& c = ctls[uid]; if (!c) { c = std::make_shared<CtlState>(); c->uid = uid; } return c; }

  void syncInst(Inst& i, const Slot& s) {
    if (s.bypass != i.mBypass) { i.mBypass = s.bypass; i.bypass = s.bypass; }   // a control may have switched it since
    if (s.state != i.state) {
      Bytes now(i.p->saveState(nullptr, 0)); if (!now.empty()) i.p->saveState(now.data(), now.size());
      if (!s.state.empty() && !foreignState(s.state) && now != s.state) i.p->loadState(s.state.data(), s.state.size());   // equal when it was just captured from here
      i.state = s.state; i.params.clear(); i.home.clear();
    }
    if (s.file != i.file) {
      i.noFile = 0;
      if (!s.file.empty()) {
        if (auto* l = dynamic_cast<dsp::SampleLoadable*>(i.p.get())) i.noFile = !l->loadFile(s.file) ? 1 : l->samplesMissing() ? 2 : 0;
        else if (auto* r = dynamic_cast<dsp::IRLoadable*>(i.p.get())) i.noFile = !r->loadIRFile(s.file);
      }
      i.file = s.file;
    }
    for (auto& [id, v] : s.params) if (auto it = i.params.find(id); it == i.params.end() || it->second != v) { if (auto h = i.home.find(id); h != i.home.end()) h->second = v; i.p->setParam(id, v); }
    if (!dynamic_cast<EditedAware*>(i.p.get())) for (auto& [id, v] : i.params) if (!s.params.count(id)) if (ParamInfo pi; info(*i.p, id, pi)) i.p->setParam(id, pi.def);
    i.params = s.params;
  }
  static bool info(const Processor& p, int id, ParamInfo& out) {
    for (int k = 0, n = p.paramCount(); k < n; ++k) if ((out = p.paramInfo(k)).id == id) return true;
    return false;
  }
  std::shared_ptr<StripState> ensure(const Strip& s) {
    auto& st = states[s.uid];
    if (!st) { st = std::make_shared<StripState>(); st->uid = s.uid; st->id = nextId++; for (auto& b : st->buf) b.assign((size_t)maxBlock, 0.f); }
    if (s.gain != st->mGain) st->gain = st->mGain = s.gain;
    if (s.pan != st->mPan) st->pan = st->mPan = s.pan;
    if (s.mute != st->mMute) { st->mMute = s.mute; st->mute = s.mute; }
    if (s.program != st->mProgram) {   // changed while it plays: heard at once
      const bool first = st->mProgram == -2; st->mProgram = st->program = s.program;
      if (!first && s.program >= 0 && s.type == StripType::External) { In i; i.kind = In::StripCc; i.strip = st->id; i.cc = kProgram; i.v = (float)s.program; i.t = nowNs(); evq.push(i); }
    }
    if (s.solo != st->mSolo) { st->mSolo = s.solo; st->solo = s.solo; }
    for (size_t i = 0; i < s.sends.size() && i < kSends; ++i) if (const float l = s.sends[i].mute ? 0 : s.sends[i].level; l != st->mSend[i]) st->send[i] = st->mSend[i] = l;
    std::vector<std::pair<int, const Slot*>> want;
    if (s.aliasOf.empty()) want.push_back({-1, &s.instrument});
    for (size_t i = 0; i < s.audioFx.size(); ++i) want.push_back({(int)i, &s.audioFx[i]});
    for (size_t i = 0; i < s.midiFx.size(); ++i) want.push_back({100 + (int)i, &s.midiFx[i]});
    std::map<int, std::shared_ptr<Inst>> old, now; old.swap(st->inst);
    auto emptied = [](const Inst& i, const Slot& w) { return w.file.empty() && !i.file.empty(); };   // no plug-in can put a file back: a new one starts without
    auto usable = [](const Slot& w) { return !w.id.empty() && w.id != "foreign"; };
    for (auto& [k, w] : want) if (auto o = old.find(k); usable(*w) && o != old.end() && o->second->id == w->id && !emptied(*o->second, *w)) { now[k] = o->second; old.erase(o); }
    for (auto& [k, w] : want) {
      if (now.count(k) || !usable(*w)) continue;
      for (auto o = old.begin(); o != old.end(); ++o) if (o->second->id == w->id && !emptied(*o->second, *w)) { now[k] = o->second; old.erase(o); break; }  // the slot moved
      if (now.count(k)) continue;
      auto p = ProcessorRegistry::create(w->id);
      if (!p) continue;
      auto i = std::make_shared<Inst>(); i->id = w->id; i->p = std::move(p); i->loop = dynamic_cast<LoopbackApi*>(i->p.get()); i->off = w->bypass; i->wet = w->bypass ? 0.f : 1.f;
      if (auto* o = dynamic_cast<OfflineAware*>(i->p.get())) o->setOffline(offline);
      i->p->prepare(sr, maxBlock); now[k] = i;
    }
    for (auto& [k, w] : want) if (auto i = now.find(k); i != now.end()) syncInst(*i->second, *w);
    st->inst = std::move(now);
    return st;
  }
  std::shared_ptr<Inst> instOf(const std::string& uid, int slot) const {
    std::string id = uid;
    if (slot == -1 && doc) if (auto* s = findStrip(*doc->root, uid); s && !s->aliasOf.empty()) id = s->aliasOf;
    auto st = states.find(id); if (st == states.end()) return nullptr;
    auto i = st->second->inst.find(slot); return i == st->second->inst.end() ? nullptr : i->second;
  }

  // ---------------------------------------------------------------- compile
  std::shared_ptr<GStrip> compile(const Strip& s, int level, const std::vector<Node*>& path, std::map<std::string, const ScreenControl*>& byUid) {
    auto g = std::make_shared<GStrip>();
    g->st = ensure(s); g->type = s.type; g->level = level;
    auto side = [&](const Slot& sl) -> std::shared_ptr<StripState> { auto i = states.find(sl.sidechain); return sl.sidechain.empty() || i == states.end() ? nullptr : i->second; };
    if (s.type == StripType::Instrument) {
      const Strip* owner = s.aliasOf.empty() ? &s : findStrip(*doc->root, s.aliasOf);
      if (owner) { if (owner != &s) ensure(*owner); g->instr = {instOf(owner->uid, -1), side(owner->instrument)}; }
    }
    for (size_t i = 0; i < s.audioFx.size(); ++i) if (auto in = g->st->inst.find((int)i); in != g->st->inst.end()) g->fx.push_back({in->second, side(s.audioFx[i])});
    for (size_t i = 0; i < s.midiFx.size(); ++i) if (auto in = g->st->inst.find(100 + (int)i); in != g->st->inst.end()) g->midi.push_back(in->second);
    g->input = s.type == StripType::Aux ? busId(s.input) : s.input; g->inStereo = s.inputStereo; g->output = s.outputIsBus ? busId(s.output) : s.output; g->outBus = s.outputIsBus; g->outStereo = s.outputStereo;
    g->protect = s.feedbackProtection; g->stereoPan = s.stereoPan; g->width = s.width;
    g->channel = s.channel;
    if (auto k = byUid.find(s.device); k != byUid.end()) {   // a keyboard of the layout: what it is connected to, or itself on screen
      g->port = ports.id(k->second->hw.device); g->altPort = ports.id(s.device);
      if (!g->channel) g->channel = k->second->hw.channel;
    } else g->port = ports.id(s.device);
    g->fBend = s.filterBend; g->fMod = s.filterMod; g->fSus = s.filterSustain; g->fExp = s.filterExpression; g->fTouch = s.filterTouch;
    g->volCc = s.volumeCc; g->panCc = s.panCc; g->exprCc = s.expressionCc;
    g->transforms = s.transforms; g->transpose = s.transpose;
    for (int i = 0; i <= level && i < (int)path.size(); ++i) {
      g->transpose += path[(size_t)i]->transpose;
      for (auto& t : path[(size_t)i]->inputTransforms) g->moves.push_back({ports.id(t.device), t.channel, t.cc, t.to});
    }
    g->keyLow = s.keyLow; g->keyHigh = s.keyHigh; g->floatLow = std::clamp(s.floatLow, 0, 12); g->floatHigh = std::clamp(s.floatHigh, 0, 12);
    g->velLow = s.velLow; g->velHigh = s.velHigh; g->over = s.keyOverride; g->deaf = s.layerBypass;
    for (int v = 0; v < 128; ++v) {
      const float w = s.velHigh > s.velLow ? std::clamp((float)(v - s.velLow) / (s.velHigh - s.velLow), 0.f, 1.f) : 0.f;
      const float o = evalCurve(s.velocityCurve, v / 127.f) * 127 + s.velLowOffset + (s.velHighOffset - s.velLowOffset) * w;
      g->vel[v] = (uint8_t)std::clamp((int)std::lround(o), 1, 127);
      g->noteFactor[v] = s.noteCurve.empty() ? 1.f : evalCurve(s.noteCurve, v / 127.f);
    }
    for (auto& x : s.sends) if (g->nSends < kSends) { g->sends[g->nSends++] = {busId(x.bus), x.mode}; }
    g->outPort = outs.id(s.midiOut); g->outCh = std::clamp(s.midiOutChannel, 1, 16) - 1; g->program = s.program; g->msb = s.bankMsb; g->lsb = s.bankLsb;
    if (g->instr.i) g->latency = g->instr.i->p->latencySamples();
    for (auto& f : g->fx) if (!f.i->bypass) g->latency += f.i->p->latencySamples();
    auto player = [](const std::shared_ptr<Inst>& i) { return i && (dynamic_cast<PlaybackApi*>(i->p.get()) || dynamic_cast<LoopbackApi*>(i->p.get())); };
    g->rings = g->type == StripType::Instrument && g->midi.empty() && !player(g->instr.i) && std::none_of(g->fx.begin(), g->fx.end(), [&](auto& f) { return player(f.i); });   // a player or a latched arpeggio would never end
    return g;
  }

  void build(bool killOld) {
    auto g = std::make_unique<Graph>();
    if (doc && doc->root) {
      const auto p = path(); const Layout& lay = effectiveLayout(p);
      std::map<std::string, const ScreenControl*> byUid; for (auto& c : lay.controls) byUid[c.uid] = &c;
      for (auto* n : p) for (auto& s : n->strips) if (s->uid.size()) { for (auto& f : s->audioFx) if (auto* o = f.sidechain.empty() ? nullptr : findStrip(*doc->root, f.sidechain)) ensure(*o); }
      for (auto& c : lay.controls) if ((c.type == ControlType::Keyboard || c.type == ControlType::MidiActivity) && c.velocitySensitivity != 0) { const float x = std::exp2(-std::clamp(c.velocitySensitivity, -1.f, 1.f)); g->feel[ports.id(c.hw.device)] = x; g->feel[ports.id(c.uid)] = x; }
      bool metro = false;
      for (size_t l = 0; l < p.size(); ++l) for (auto& s : p[l]->strips) { g->e.push_back({compile(*s, (int)l, p, byUid)}); metro |= s->type == StripType::Metronome; if (s->type == StripType::Master && !g->master) g->master = g->e.back().g->st; }
      for (int k = 0; k < (int)g->e.size(); ++k) if (g->e[(size_t)k].g->type == StripType::Audio && (g->tuner < 0 || g->e[(size_t)k].g->level > g->e[(size_t)g->tuner].g->level)) g->tuner = k;
      if (!metro) {
        metroStrip.uid = "metronome"; metroStrip.type = StripType::Metronome; metroStrip.gain = doc->metronome.gain; metroStrip.output = doc->metronome.output;
        g->e.push_back({compile(metroStrip, 0, p, byUid)});
      }
      // Latency: strips of one level wait for the slowest of them, so that a patch change never moves the others.
      for (int l = 0; l < 3; ++l) {
        int most = 0;
        for (auto& e : g->e) if (e.g->level == l && e.g->type <= StripType::Instrument) most = std::max(most, e.g->latency);
        for (auto& e : g->e) if (e.g->level == l && e.g->type <= StripType::Instrument) {
          const int d = std::min(most - e.g->latency, 1 << 16); auto& have = e.g->st->delay;
          if (!d) have = nullptr; else if (!have || (int)have->b[0].size() != d) { have = std::make_shared<Delay>(); for (auto& b : have->b) b.assign((size_t)d, 0.f); }
          e.g->delay = have;
        }
      }
      for (auto& c : lay.controls) g->controls.push_back(control(c, p, *g));
      for (auto* n : patches(*doc->root)) if (n->hasProgram) g->programs.push_back({n->program, n->hasBank ? n->bank : -1, n->uid});
      g->progChannel = doc->programChannel; g->progPort = ports.id(doc->programDevice); g->panLaw = doc->panLaw;
      g->passUnmapped = doc->passUnmapped; g->sendUnused = doc->sendUnusedPrograms; g->metro = doc->metronome;
    }
    // What sounded before and is not wanted any more goes on until its notes end.
    if (graph) for (auto& o : graph->e) {
      const auto st = o.g->st; if (std::any_of(g->e.begin(), g->e.end(), [&](auto& e) { return e.g->st == st; })) continue;
      if (o.g->type >= StripType::Output || (o.tail && st->finished)) { if (o.g->type < StripType::Output) toReset.push_back(st); continue; }
      Entry t = o; t.kill = o.kill || killOld || !alive(st->uid); if (!t.tail) st->finished = false; t.tail = true; g->e.push_back(t);
    }
    for (auto& e : g->e) if (!e.tail) e.g->st->finished = false;
    g->bus = buses; g->lastReader.assign(buses.size(), -1); link(*g); tuning(*g);
    if (graph) retired.push_back(std::move(graph));
    graph = std::move(g); next.store(graph.get());
    collect();
  }
  bool alive(const std::string& uid) const { return doc && doc->root && findStrip(*doc->root, uid); }

  // Processing order: sources, then busses after everything that feeds them, then outputs and master.
  static void link(Graph& g) {
    const int n = (int)g.e.size();
    for (int i = 0; i < n; ++i) {
      auto& e = g.e[(size_t)i]; e.from = i;
      if (e.g->type == StripType::External) for (int j = 0; j < n; ++j) if (auto& o = g.e[(size_t)j]; j != i && !o.tail && o.g->type == StripType::External && o.g->outPort == e.g->outPort && o.g->outCh == e.g->outCh) e.shared = true;   // the same instrument outside
      if (!e.g->instr.i) continue;
      int best = -1;
      for (int j = 0; j < n; ++j) if (g.e[(size_t)j].g->instr.i == e.g->instr.i) { if (j != i) e.shared = true; if (best < 0 || (g.e[(size_t)best].tail && !g.e[(size_t)j].tail)) best = j; }
      e.from = best;
    }
    for (auto& e : g.e) if (!e.tail) {
      auto& s = *e.g; if (s.type != StripType::Instrument && s.type != StripType::External) continue;
      if (s.floatHigh && s.keyHigh < 127) g.splits[s.keyHigh] = std::max(g.splits[s.keyHigh], s.floatHigh);
      if (s.floatLow && s.keyLow > 0) g.splits[s.keyLow - 1] = std::max(g.splits[s.keyLow - 1], s.floatLow);
    }
    std::vector<char> seen((size_t)n, 0);
    std::function<void(int)> visit = [&](int i) {
      if (seen[(size_t)i]) return; seen[(size_t)i] = 1;  // a loop between busses is cut here: that signal arrives one block later
      auto& s = *g.e[(size_t)i].g;
      for (int j = 0; j < n; ++j) {
        auto& o = *g.e[(size_t)j].g; bool feeds = s.type == StripType::Aux && s.input > 0 && o.outBus && o.output == s.input;
        for (int k = 0; k < o.nSends; ++k) feeds |= s.type == StripType::Aux && s.input > 0 && o.sends[k].bus == s.input;
        for (auto& f : s.fx) feeds |= f.side == o.st;
        feeds |= s.instr.side == o.st;
        if (j != i && feeds && o.type < StripType::Output) visit(j);
      }
      g.order.push_back(i);
    };
    auto pass = [&](auto want) { for (int i = 0; i < n; ++i) if (want(g.e[(size_t)i].g->type)) visit(i); };
    pass([](StripType t) { return t < StripType::Aux || t == StripType::Metronome; });
    pass([](StripType t) { return t == StripType::Aux; });
    pass([](StripType t) { return t == StripType::Output; });
    pass([](StripType t) { return t == StripType::Master; });
    for (int k = 0; k < n; ++k) if (auto& s = *g.e[(size_t)g.order[(size_t)k]].g; s.type == StripType::Aux && s.input > 0) g.lastReader[s.input] = k;
  }

  GControl control(const ScreenControl& c, const std::vector<Node*>& p, Graph& g) {
    GControl o; o.st = ctl(c.uid); o.type = c.type; o.hw = c.hw; o.port = ports.id(c.hw.device); o.feedback = outs.id(c.hw.feedbackPort); o.move = c.hwMove;
    auto* maps = effectiveMappings(p, c.uid); if (!maps) return o;
    for (auto& m : *maps) {
      GMap x; x.m = m; x.m.raw.clear();
      if (m.kind == Mapping::DoAction) { o.maps.push_back(x); continue; }
      if (noSuchSend(m)) continue;   // the index comes from a file
      if (m.kind == Mapping::AllStrips) {
        for (auto& e : g.e) if (e.g->type < StripType::Aux) { x.st = e.g->st; x.m.kind = Mapping::Strip; o.maps.push_back(x); }
        continue;
      }
      auto st = states.find(m.strip); if (st == states.end()) continue;
      x.st = st->second;
      if (m.kind == Mapping::Plugin) {
        x.i = instOf(m.strip, m.slot); ParamInfo pi{}; if (!x.i || (m.paramId != kBypass && !info(*x.i->p, m.paramId, pi))) continue;
        if (m.paramId != kBypass && dynamic_cast<EditedAware*>(x.i->p.get())) x.i->home.try_emplace(m.paramId, x.i->p->getParam(m.paramId));
        if (m.paramId == kBypass) x.steps = 2; else { x.lo = pi.min; x.hi = pi.max; x.steps = pi.stepped ? std::max(2, pi.steps) : 0; }
      }
      o.maps.push_back(x);
    }
    o.mapped = !maps->empty();
    return o;
  }

  void tuning(const Graph& g) {
    float cents[128]; Node* from = nullptr; for (auto* n : path()) if (n->hasTuning) from = n;
    const double base = (doc ? doc->masterTuning : 0) + set.tuningCents + tuneOffset;
    for (int i = 0; i < 128; ++i) cents[i] = (float)base + (from && from->tuningMode ? from->tuning[(size_t)(((i - from->rootKey) % 12 + 12) % 12)] : 0.f);
    static const float none[128] = {};
    for (auto& e : g.e) if (!e.tail) {
      const Strip* s = doc ? findStrip(*doc->root, e.g->st->uid) : nullptr; const bool ignore = s && s->ignoreTuning;
      auto* t = e.g->instr.i ? dynamic_cast<dsp::Tunable*>(e.g->instr.i->p.get()) : nullptr;
      if (t) t->setTuning(ignore ? none : cents);
      e.g->st->tuneBend = t || ignore ? 0 : std::clamp((int)std::lround(base / 200 * 8192), -8191, 8191);  // plug-ins and hardware: assumes a bend range of 2 semitones
    }
  }
  void collect() {
    Graph* u = inUse.load();
    std::erase_if(retired, [&](auto& r) { return r.get() != u; });
    auto uses = [](const Graph& g, const StripState* s, const Inst* i) {
      for (auto& e : g.e) { if (e.g->st.get() == s) return true; if (i && e.g->instr.i.get() == i) return true; }
      return false;
    };
    std::erase_if(toReset, [&](auto& s) {
      for (auto& r : retired) if (uses(*r, s.get(), nullptr)) return false;
      if (graph && uses(*graph, s.get(), nullptr)) return true;
      for (auto& [k, i] : s->inst) { bool busy = graph && uses(*graph, nullptr, i.get()); for (auto& r : retired) busy |= uses(*r, nullptr, i.get()); if (!busy) i->p->reset(); }
      return true;
    });
  }
  void syncSettings() { silence = set.silencePreviousSec; countIn = set.countIn; recOut = std::clamp(set.recordOut, 0, kHw / 2 - 1); hwMove = (int)(set.hwMove == HwMove::Setting ? HwMove::Jump : set.hwMove); }

  void rebuild(bool killOld = false) {   // the concert was edited
    syncSettings();
    if (doc && doc->root) {
      if (path().empty()) { auto v = patches(*doc->root); cur = v.empty() ? doc->root->uid : v[0]->uid; }
      std::set<std::string> have;
      std::function<void(Node&)> walk = [&](Node& n) { for (auto& s : n.strips) { have.insert(s->uid); if (states.count(s->uid)) ensure(*s); } for (auto& c : n.children) walk(*c); };
      walk(*doc->root); std::erase_if(states, [&](auto& s) { return !have.count(s.first) && s.first != "metronome"; });
    } else { cur.clear(); states.clear(); }
    build(killOld); applyTempo(); neighbours();
  }
  void applyTempo() {
    // The concert's tempo counts when it is opened or edited, that of a set or patch when it is reached. Otherwise the tempo stays.
    if (!doc) { tempoFrom.clear(); rootTempo.clear(); }
    const auto p = path(); Node *t = nullptr, *s = nullptr; for (auto* n : p) { if (n->hasTempo) t = n; if (n->hasSignature) s = n; }
    auto key = [](const Node& n) { return n.uid + std::to_string(n.tempo); }; const std::string base = !p.empty() && p[0]->hasTempo ? key(*p[0]) : std::string(); const bool fresh = !p.empty() && base != rootTempo; if (!p.empty()) rootTempo = base;
    if (t && t != p[0]) { if (key(*t) != tempoFrom) { tempoFrom = key(*t); api.setTempo(t->tempo); } }
    else { tempoFrom.clear(); if (t && fresh) api.setTempo(t->tempo); }
    if (s) { sigNum = std::clamp(s->sigNum, 1, 99); sigDen = std::clamp(s->sigDen, 1, 64); }
  }
  void neighbours() {
    prefetch.clear(); if (!doc) return;   // all of the concert, the nearest patches first: whichever is chosen is ready
    const auto v = patches(*doc->root); size_t i = 0; while (i < v.size() && v[i]->uid != cur) ++i;
    std::map<Node*, std::vector<Node*>> up; std::vector<Node*> at; std::function<void(Node&)> walk = [&](Node& n) { at.push_back(&n); if (n.kind == Node::Patch) up[&n] = at; for (auto& c : n.children) walk(*c); at.pop_back(); }; walk(*doc->root);
    std::set<std::string> seen;
    for (size_t d = 1; i < v.size() && d < v.size(); ++d) for (const long k : {(long)(i + d), (long)i - (long)d}) if (k >= 0 && k < (long)v.size()) for (auto* n : up[v[(size_t)k]]) for (auto& s : n->strips) if (!states.count(s->uid) && seen.insert(s->uid).second) prefetch.push_back(s->uid);
    std::reverse(prefetch.begin(), prefetch.end());   // taken from the end
  }
  void select(const std::string& uid, bool now = false) {
    if (!doc || !doc->root) return;
    const auto p = pathTo(*doc->root, uid); if (p.empty()) return;
    syncSettings();
    if (uid == cur) { pend.clear(); return; }
    if (!now && p.back()->defer && sounding > 0) { pend = uid; return; }
    pend.clear(); cur = uid; compare = false; kept.clear(); keptMix.clear();
    build(p.back()->instantSilence); onPatch(); applyTempo(); neighbours();
    if (api.onPatchChanged) api.onPatchChanged(cur);
  }
  template <class M> void back(M& m) {   // to the saved value, else to what the concert says
    if (m.m.hasSaved) { setNorm(m, m.m.saved, false); return; }
    if (m.i && m.m.paramId == kBypass) m.i->bypass = m.i->mBypass > 0;
    else if (auto h = m.i ? m.i->home.find(m.m.paramId) : decltype(m.i->home.end()){}; m.i && h != m.i->home.end()) m.i->p->setParam(m.m.paramId, h->second);
    else if (m.i) { ParamInfo pi; auto v = m.i->params.find(m.m.paramId); if (v != m.i->params.end()) m.i->p->setParam(m.m.paramId, v->second); else if (info(*m.i->p, m.m.paramId, pi)) m.i->p->setParam(m.m.paramId, pi.def); }
    else if (m.m.param == StripParam::Volume) m.st->gain = m.st->mGain; else if (m.m.param == StripParam::Pan) m.st->pan = m.st->mPan;
  }
  void onPatch() {
    for (auto& c : graph->controls) {
      for (auto& m : c.maps) {
        if (m.m.kind == Mapping::DoAction) continue;
        const OnPatch o = m.m.onPatch == OnPatch::Setting ? set.onPatch : m.m.onPatch;
        if (o == OnPatch::Reset) back(m);
        if (o == OnPatch::MatchHardware && c.st->hw >= 0 && !m.m.step) { setNorm(m, m.norm(c.st->hw), false); c.st->value = c.st->hw.load(); }
      }
      if (c.mapped) c.st->picked = c.st->hw >= 0 && std::fabs(c.st->hw - value(c)) < 0.02f;
    }
  }

  // ================================================================ parameters (any thread that owns a graph)
  void setNorm(const GMap& m, float n, bool audio) {
    n = std::clamp(n, 0.f, 1.f);
    if (m.i && m.m.paramId == kBypass) { m.i->bypass = n >= 0.5f; return; }
    if (m.i) { float v = m.steps ? std::round(n * (m.steps - 1)) / (m.steps - 1) : n; m.i->p->setParam(m.m.paramId, m.lo + (m.hi - m.lo) * v); return; }
    if (!m.st) return;
    StripState& s = *m.st;
    switch (m.m.param) {
      case StripParam::Volume: s.gain = posToGain(n); break;
      case StripParam::Pan: s.pan = n * 2 - 1; break;
      case StripParam::Mute: s.mute = n >= 0.5f; break;
      case StripParam::Solo: s.solo = n >= 0.5f; break;
      case StripParam::Expression: s.expr = n; break;
      case StripParam::SendLevel: s.send[m.m.index] = posToGain(n); break;
      case StripParam::MidiCc: {
        s.cc[(size_t)(std::clamp(m.m.index, -2, 127) + 2)] = n;
        In i; i.kind = In::StripCc; i.strip = s.id; i.cc = m.m.index; i.v = n;
        if (audio) stripCc(i, curFrame); else { i.t = nowNs(); evq.push(i); }
        break;
      }
      case StripParam::Program: {
        const int k = (int)std::lround(n * 127); if (s.program.exchange(k) == k) return;
        In i; i.kind = In::StripCc; i.strip = s.id; i.cc = kProgram; i.v = (float)k;
        if (audio) stripCc(i, curFrame); else { i.t = nowNs(); evq.push(i); }
      }
    }
  }
  static float getNorm(const GMap& m) {
    if (m.i && m.m.paramId == kBypass) return m.i->bypass ? 1.f : 0.f;
    if (m.i) return m.hi > m.lo ? (m.i->p->getParam(m.m.paramId) - m.lo) / (m.hi - m.lo) : 0;
    if (!m.st) return 0;
    const StripState& s = *m.st;
    switch (m.m.param) {
      case StripParam::Volume: return gainToPos(s.gain);
      case StripParam::Pan: return (s.pan + 1) / 2;
      case StripParam::Mute: return s.mute ? 1.f : 0.f;
      case StripParam::Solo: return s.solo ? 1.f : 0.f;
      case StripParam::Expression: return s.expr;
      case StripParam::SendLevel: return gainToPos(s.send[m.m.index]);
      case StripParam::MidiCc: return std::max(0.f, s.cc[(size_t)(std::clamp(m.m.index, -2, 127) + 2)].load());
      case StripParam::Program: return (float)std::max(0, s.program.load()) / 127;
    }
    return 0;
  }
  float actionValue(Action a) const {
    switch (a) {
      case Action::Tuner: return tunerA; case Action::MasterMute: return muted; case Action::Metronome: return metroOn; case Action::Record: return recOn;
      case Action::PlayStop: return playingA; case Action::ComparePatch: return compare; case Action::CpuLoad: return std::min(1.f, cpuA.load());
      case Action::MasterTuning: return (float)(tuneOffset + 100) / 200; case Action::Tempo: return (float)((bpm - 20) / 280);
      case Action::BeatClock: { const double b = beatsA; return (float)(b - std::floor(b)); }
      case Action::BeatCount: { const int n = sigNum; const double u = beatsA * sigDen / 4; return (float)((int)(((long)std::floor(u) % n + n) % n) + 1) / n; }
      case Action::MidiDisplay: return nowNs() - lastMidi < 200000000 ? 1.f : 0.f;
      default: return isValue(a) ? -1.f : 0.f;   // -1 = the control's own value
    }
  }
  // Where the control stands. Its own position as long as the parameter still agrees with it.
  float value(const GControl& c) const {
    const float x = c.st->value; if (c.maps.empty()) return x;
    const GMap& m = c.maps[0]; if (m.m.step) return 0;   // a button that is pressed again and again
    if (m.m.kind == Mapping::DoAction) { const float v = actionValue(m.m.action); return v < 0 ? x : v; }
    if (m.st && (c.type == ControlType::MeterV || c.type == ControlType::MeterH || c.type == ControlType::Vu)) {
      const auto* pk = graph && graph->master == m.st ? masterPeak : m.st->peak; return gainToPos(std::max(pk[0], pk[1]));
    }
    const float n = getNorm(m);
    if (std::fabs(std::clamp(m.norm(x), 0.f, 1.f) - n) <= (m.steps ? 0.5f / (m.steps - 1) + 1e-4f : 2e-3f)) return x;
    float best = 0, dist = 9; for (int i = 0; i <= 512; ++i) if (const float d = std::fabs(m.norm(i / 512.f) - n); d < dist - 1e-6f) { dist = d; best = i / 512.f; }
    return best;
  }
  bool rtAction(Action a, float v) {   // those that only touch atomics; v < 0 = the other state
    auto flip = [&](std::atomic<bool>& b) { b = v < 0 ? !b : v >= 0.5f; };
    switch (a) {
      case Action::Play: cmd = 1; return true;
      case Action::Stop: cmd = 2; return true;
      case Action::Continue: cmd = 3; return true;
      case Action::PlayStop: cmd = (v < 0 ? !playingA : v >= 0.5f) ? 1 : 2; return true;
      case Action::MasterMute: flip(muted); return true;
      case Action::Metronome: flip(metroOn); if (metroOn && !playingA && !cmd) cmd = 1; return true;   // the bar begins with the first click
      case Action::OctaveUp: octave = std::min(octave + 1, 4); return true;
      case Action::OctaveDown: octave = std::max(octave - 1, -4); return true;
      default: return false;
    }
  }
  static float stepped(const GMap& m, float now, float unit) {
    const float lo = std::min(m.m.min, m.m.max), hi = std::max(m.m.min, m.m.max), by = std::max(m.m.stepSize, unit);
    if (m.m.step == 3 && now > hi - unit * 0.51f) return lo;
    return std::clamp(now + (m.m.step == 2 ? -by : by), lo, hi);
  }
  static float unitOf(const GMap& m) {
    if (m.i) return m.steps ? 1.f / (m.steps - 1) : 1.f / 127;
    return m.m.param == StripParam::Mute || m.m.param == StripParam::Solo ? 1.f : 1.f / 127;
  }
  // x = new position; press = this message is a button going down.
  void apply(const GControl& c, float x, float vel, bool press, bool audio, int64_t t) {
    for (auto& m : c.maps) {
      if (m.m.step && !press) continue;
      if (keepable(m.m, m.i ? m.i->id : std::string())) moved = true;
      if (m.m.kind != Mapping::DoAction && m.m.step) { setNorm(m, stepped(m, getNorm(m), unitOf(m)), audio); continue; }
      if (m.m.kind != Mapping::DoAction) { setNorm(m, m.norm(m.m.useVelocity ? x * vel : x), audio); continue; }
      const Action a = m.m.action; float v = 1;
      if (m.m.step && (a == Action::Tempo || a == Action::MasterTuning)) v = stepped(m, actionValue(a), a == Action::Tempo ? 1.f / 280 : 1.f / 200);
      else if (isValue(a)) v = m.norm(x); else if (isToggle(a) && !audio) v = x; else if (!press) continue; else if (isToggle(a)) v = -1;
      if (a == Action::Panic && audio) { panic(); continue; }
      if (rtAction(a, v)) continue;
      if (audio) up.push({Up::Act, -1, 0, 0, 0, true, a, v, 0, t}); else act(a, v, t);
    }
  }

  // ================================================================ audio thread
  std::vector<float> hw[kHw], tmp[2]; MidiEvent evA[kEv]; In evs[2048]; int nEvs = 0;
  double beats = 0, samples = 0; int64_t lastCb = 0; int curFrame = 0, countLeft = 0; bool playing = false; uint64_t blockNo = 0;
  int8_t side[128][128];                                         // per split and held key: -1 below, 1 above
  int bankMsb[16] = {}, bankLsb[16] = {}; bool bankSeen[16] = {};
  double clkFirst = 0, clkLast = 0, clkBeats = 0; int clkN = 0, clkPort = -1, learnt = -1;
  struct { double ph = 0, f = 1000; float g = 0; } clicks[4]; Smooth masterS, muteS; float recGate = 0;
  Graph* g = nullptr;

  void alloc() {
    if (buses.empty()) buses.push_back(newBus()); else for (auto& b : buses) for (auto& c : b->b) c.assign((size_t)maxBlock, 0.f);
    for (auto& h : hw) h.assign((size_t)maxBlock, 0.f);
    for (auto& t : tmp) t.assign((size_t)maxBlock, 0.f);
  }
  void reprepare(double rate, int block, bool off) {              // nothing renders now
    const bool again = recOn && rate != sr; if (again) record(false);   // a file has one rate: the rest goes in a new one
    offline = off; const bool same = rate == sr && block == maxBlock; sr = rate; maxBlock = block; alloc(); lastCb = 0;
    for (auto& [k, s] : states) {
      for (auto& b : s->buf) b.assign((size_t)maxBlock, 0.f);
      for (auto& [n, i] : s->inst) { if (auto* o = dynamic_cast<OfflineAware*>(i->p.get())) o->setOffline(off); if (!same) i->p->prepare(sr, maxBlock); }
    }
    if (graph) { for (auto& e : graph->e) for (auto& b : e.g->st->buf) b.assign((size_t)maxBlock, 0.f); if (!same) build(true); }
    if (again) record(true);
  }

  void push(StripState& s, int st, int d1, int d2, int frame) {
    if (s.nEv < kEv) s.ev[s.nEv++] = {(uint32_t)std::max(0, frame), (uint8_t)st, (uint8_t)d1, (uint8_t)d2, nullptr, 0};
  }
  static bool hears(const GStrip& s, int port, int ch) {
    return !s.deaf && (s.type == StripType::Instrument || s.type == StripType::External) && (s.channel == 0 || s.channel == ch + 1) &&
           (s.port < 0 || s.port == port || s.altPort == port);
  }
  static int outCh(const GStrip& s, int ch) { return s.channel ? 0 : ch; }

  bool lowSide(int split, int note) const { return side[split][note] < 0; }
  void assignSplits(int note) {
    for (int s = 0; s < 127; ++s) {
      const int w = g->splits[s]; if (!w) continue;
      int v = note <= s ? -1 : 1;
      if (note > s - w && note <= s + w) {   // free zone: goes with the nearest key that is down
        int best = 999;
        for (int k = 0; k < 128; ++k) if (side[s][k] && k != note) { const int d = std::abs(k - note); if (d < best) { best = d; v = side[s][k]; } }
        for (int k = 0; k < 128; ++k) { if (side[s][k] < 0 && k > note) v = -1; if (side[s][k] > 0 && k < note) v = 1; }
      }
      side[s][note] = (int8_t)v;
    }
  }
  bool inRange(const GStrip& s, int n) const {
    const bool lo = s.floatLow && s.keyLow > 0 ? n >= s.keyLow - s.floatLow && !lowSide(s.keyLow - 1, n) : n >= s.keyLow;
    const bool hi = s.floatHigh && s.keyHigh < 127 ? n <= s.keyHigh + s.floatHigh && lowSide(s.keyHigh, n) : n <= s.keyHigh;
    return lo && hi;
  }
  void noteOn(int port, int ch, int note, int vel, int frame) {
    if (!g->feel.empty()) { auto f = g->feel.find(port); if (f == g->feel.end()) f = g->feel.find(-1); if (f != g->feel.end()) vel = std::clamp((int)std::lround(127 * std::pow(vel / 127.f, f->second)), 1, 127); }
    assignSplits(note);
    bool cover[3] = {}, replace[4] = {};
    for (auto& e : g->e) if (!e.tail && hears(*e.g, port, ch) && inRange(*e.g, note)) { cover[e.g->level] = true; if (e.g->over == RangeOverride::Replace) replace[e.g->level] = true; }
    for (auto& e : g->e) {
      const GStrip& s = *e.g; if (e.tail || !hears(s, port, ch) || !inRange(s, note) || vel < s.velLow || vel > s.velHigh) continue;
      bool plays = true;
      if (s.over == RangeOverride::Off) for (int l = 0; l < s.level; ++l) plays &= !cover[l];   // the level above has the range
      for (int l = s.level + 1; l < 3; ++l) plays &= !replace[l];
      const int out = note + s.transpose + 12 * octave;
      if (!plays || out < 0 || out > 127) continue;
      StripState& st = *s.st; const int c = outCh(s, ch); int k = 0;
      while (k < st.nHeld && !(st.held[k].port == port && st.held[k].ch == ch && st.held[k].note == note)) ++k;
      if (k < st.nHeld) push(st, 0x80 | (st.held[k].outSt & 15), st.held[k].out, 0, frame); else if (st.nHeld == kHeld) continue; else ++st.nHeld;
      st.held[k] = {(int16_t)port, (uint8_t)ch, (uint8_t)note, (uint8_t)(0x90 | c), (uint8_t)out};
      push(st, 0x90 | c, out, std::clamp((int)std::lround(s.vel[vel] * s.noteFactor[note]), 1, 127), frame);
    }
  }
  void noteOff(int port, int ch, int note, int vel, int frame) {   // to whoever got the note-on, also in an earlier patch
    for (auto& r : side) r[note] = 0;
    for (auto& e : g->e) {
      StripState& st = *e.g->st;
      for (int k = 0; k < st.nHeld; ++k) if (const Held h = st.held[k]; h.port == port && h.ch == ch && h.note == note) {
        push(st, 0x80 | (h.outSt & 15), h.out, vel, frame); st.held[k] = st.held[--st.nHeld]; if (st.sustain) ++st.pedalNotes; break;
      }
    }
  }
  void bendTo(const GStrip& s, int c, int v14, int frame) { StripState& st = *s.st; st.bend = v14; const int b = std::clamp(v14 + st.sentTune, 0, 16383); push(st, 0xE0 | c, b & 127, b >> 7, frame); }
  // A controller for one strip. num >= 0: v = 0..127 kept as fraction; also bend and aftertouch.
  void toStrip(const GStrip& s, int c, int num, float v, int frame) {
    StripState& st = *s.st;
    if (num == 7 && s.volCc) { st.gain = posToGain(v); return; }
    if (num == 10 && s.panCc) { st.pan = v * 2 - 1; return; }
    if (num == 11 && s.exprCc) { st.expr = v; return; }
    if (num == kBend) { bendTo(s, c, (int)std::lround(v * 16383), frame); return; }
    const int d = (int)std::lround(v * 127);
    if (num == kTouch) { st.touch = d; push(st, 0xD0 | c, d, 0, frame); return; }
    if (num == 64) { st.sustain = d >= 64; if (!st.sustain) st.pedalNotes = 0; }
    if (num >= 0) push(st, 0xB0 | c, num, d, frame);
  }
  void sendProgram(const GStrip& s, int program) {
    const int v[3] = {s.msb, s.lsb, program}; for (int k = 0; k < 3; ++k) if (v[k] >= 0) send(s, {0, (uint8_t)(k == 2 ? 0xC0 : 0xB0), (uint8_t)(k == 2 ? v[k] : k * 32), (uint8_t)(k == 2 ? 0 : v[k]), nullptr, 0});
  }
  void stripCc(const In& i, int frame) { for (auto& e : g->e) if (e.g->st->id == i.strip) if (i.cc == kProgram) { if (!e.tail && e.g->type == StripType::External) sendProgram(*e.g, (int)i.v); } else toStrip(*e.g, 0, i.cc, i.v, frame); }
  void controller(int port, int ch, int num, float v, int frame, bool blocked) {
    for (auto& e : g->e) {
      const GStrip& s = *e.g; if (!hears(s, port, ch)) continue;
      const int c = outCh(s, ch); int n = num; float x = v;
      if (num == 64 && v < 0.5f && s.st->sustain && (e.tail || blocked)) { toStrip(s, c, 64, 0, frame); continue; }  // a pedal that went down here always comes up
      if (e.tail ? !(num == kBend ? s.st->bend != 8192 : num == kTouch && s.st->touch) : blocked) continue;   // what was bent goes back with the wheel
      if ((n == kBend && s.fBend) || (n == 1 && s.fMod) || (n == 64 && s.fSus) || (n == 11 && s.fExp) || (n == kTouch && s.fTouch)) continue;
      for (auto& m : s.moves) if (n >= 0 && m.cc == n && (m.port < 0 || m.port == port) && (!m.channel || m.channel == ch + 1)) { n = m.to < 0 ? -99 : m.to; }
      if (n == -99) continue;
      bool drop = false;
      for (auto& t : s.transforms) if (t.in == n) { drop = t.filter; x = evalCurve(t.curve, x); n = t.out; break; }
      if (!drop) toStrip(s, c, n, x, frame);
    }
  }
  void panic() {
    for (auto& e : g->e) {
      StripState& st = *e.g->st;
      for (int k = 0; k < st.nHeld; ++k) push(st, 0x80 | (st.held[k].outSt & 15), st.held[k].out, 0, curFrame);
      st.nHeld = st.pedalNotes = 0; st.sustain = false;
      if (e.g->type != StripType::Instrument && e.g->type != StripType::External) continue;
      for (int c = 0; c < (e.g->type == StripType::External ? 1 : 16); ++c) for (int cc : {64, 120, 123}) push(st, 0xB0 | c, cc, 0, curFrame);
      st.panic = true;
    }
    for (auto& p : keys) for (auto& k : p) k.store(0, std::memory_order_relaxed);
    std::memset(side, 0, sizeof side);
  }
  void gone(int port, int frame) {
    if (port < 0) return;
    for (int n = 0; n < 128; ++n) if (const uint16_t k = keys[port][n].exchange(0, std::memory_order_relaxed)) for (int c = 0; c < 16; ++c) if (k >> c & 1) noteOff(port, c, n, 64, frame);
    for (int c = 0; c < 16; ++c) if (pedal[port] >> c & 1) controller(port, c, 64, 0, frame, false);
    pedal[port] = 0;
  }
  // One message for the screen controls. True = it belongs to a control and must not reach the strips.
  bool controls(const In& i, int64_t t) {
    const int st = i.st & 0xF0, ch = i.st & 15; bool taken = false, known = false;
    for (auto& c : g->controls) {
      const Assignment& h = c.hw; if (h.type == Assignment::None || (c.port >= 0 && c.port != i.port) || (h.channel && h.channel != ch + 1)) continue;
      float raw = 0; bool down = true, note = false;
      switch (h.type) {
        case Assignment::Cc: if (st != 0xB0 || i.d1 != h.number) continue; raw = i.d2 / 127.f; down = i.d2 >= 64; break;
        case Assignment::Note:
          if (st != 0x90 && st != 0x80) continue;
          if (c.type == ControlType::Keyboard) { known = true; continue; }
          if (i.d1 != h.number) continue;
          note = true; down = st == 0x90 && i.d2; raw = down ? 1.f : 0.f; break;
        case Assignment::PitchBend: if (st != 0xE0) continue; raw = (float)(i.d2 << 7 | i.d1) / 16383; break;
        case Assignment::Aftertouch: if (st != 0xD0) continue; raw = i.d1 / 127.f; break;
        case Assignment::Program: if (st != 0xC0 || i.d1 != h.number) continue; raw = 1; break;
        default: continue;
      }
      known = true;
      // Automatic: what plays an instrument goes on to it even when the control is mapped; other controllers stop here.
      const bool plays = h.type == Assignment::PitchBend || h.type == Assignment::Aftertouch || (h.type == Assignment::Cc && (h.number == 1 || h.number == 7 || h.number == 10 || h.number == 11 || h.number == 64));
      taken |= !h.thruAlways && (!h.thruAuto || (!plays && (c.mapped || h.type == Assignment::Cc)));
      CtlState& s = *c.st; const float was = s.hw, cur = value(c); float x = raw, hwNow = raw; bool press = raw >= 0.5f && was < 0.5f;
      auto relative = [&](int d) { x = std::clamp(cur + d / 127.f, 0.f, 1.f); hwNow = x; };
      const int d2 = i.d2; bool jump = note || c.type == ControlType::Button || c.type == ControlType::DrumPad || c.type == ControlType::FootSwitch || c.type == ControlType::Sustain;
      switch (h.mode) {
        case Assignment::RelativeTwos: relative(d2 < 64 ? d2 : d2 - 128); jump = true; break;
        case Assignment::RelativeSign: relative(d2 & 64 ? -(d2 & 63) : d2 & 63); jump = true; break;
        case Assignment::RelativeOffset: relative(d2 - 64); jump = true; break;
        case Assignment::Single: if (note && !down) continue; x = s.value >= 0.5f ? 0.f : 1.f; press = jump = true; hwNow = x; break;
        case Assignment::Alternating: x = down ? 1.f : 0.f; press = jump = true; break;
        case Assignment::Momentary: x = down ? 1.f : 0.f; press = down && was < 0.5f; jump = true; break;
        case Assignment::Absolute: break;
      }
      const HwMove mv = c.move == HwMove::Setting ? (HwMove)hwMove.load() : c.move;
      if (!jump && c.mapped && mv != HwMove::Jump && was >= 0) {
        if (mv == HwMove::Relative) { const float d = raw - was; x = d > 0 ? (was < 1 ? cur + d * (1 - cur) / (1 - was) : cur) : (was > 0 ? cur + d * cur / was : cur); }
        else { if ((was - cur) * (raw - cur) <= 0 || std::fabs(raw - cur) < 0.02f) s.picked = true; if (!s.picked) { s.hw = hwNow; continue; } }
      } else if (!jump && c.mapped && mv == HwMove::Pickup) { s.picked = std::fabs(raw - cur) < 0.02f; if (!s.picked) { s.hw = hwNow; continue; } }
      s.hw = hwNow; s.value = x; s.fromHw = h.mode == Assignment::Absolute && !note;
      if (note && !down && c.maps.size() && std::all_of(c.maps.begin(), c.maps.end(), [](auto& m) { return m.m.useVelocity; }) && c.type == ControlType::DrumPad) continue;  // a pad keeps the velocity it was hit with
      apply(c, x, note ? i.d2 / 127.f : 1.f, press, true, t);
    }
    return taken || (!known && !g->passUnmapped);
  }
  void clock(const In& i, double at) {
    if (!clockIn) return;
    if (i.port != clkPort) { if (clkN && at - clkLast < sr) return; clkPort = i.port; clkN = 0; }   // one device leads until it is silent for a second
    if (i.st == 0xFA) { cmd = 4; clkBeats = 0; clkN = 0; }
    if (i.st == 0xFB) cmd = 3;
    if (i.st == 0xFC) cmd = 2;
    if (i.st != 0xF8) return;
    if (clkN && at - clkLast > sr) clkN = 0;
    if (!clkN) clkFirst = at;
    clkLast = at;
    if (++clkN >= 13) {   // over the last one to two beats: steady, yet follows changes
      const double dt = (clkLast - clkFirst) / (clkN - 1); if (dt <= 0) { clkN = 0; return; }
      const double b = std::clamp(sr * 60 / (dt * 24), 20.0, 400.0); if (std::fabs(b - bpm) > 0.05) bpm = b;
      if (clkN >= 49) { clkFirst += dt * 24; clkN -= 24; }
    }
    if (playing) { const double e = clkBeats - (beats + (at - samples) * bpm / 60 / sr); if (std::fabs(e) > 0.25) beats += e; else beats += e * 0.1; }
    clkBeats += 1.0 / 24;
  }
  void event(const In& i, int frame) {
    curFrame = frame;
    if (i.kind == In::StripCc) { stripCc(i, frame); return; }
    if (i.kind == In::Panic) { panic(); return; }
    if (i.kind == In::Gone) { gone(i.port, frame); return; }
    if (i.st >= 0xF0) { clock(i, samples + frame); if (i.st != 0xF8) up.push({Up::Monitor, i.port, i.st, i.d1, i.d2, true, Action::None, 0, 0, i.t}); return; }
    const int st = i.st & 0xF0, ch = i.st & 15; const bool on = st == 0x90 && i.d2, off = st == 0x80 || (st == 0x90 && !i.d2);
    lastMidi.store(i.t, std::memory_order_relaxed); if (i.port >= 0) heard[i.port][ch].store(i.t, std::memory_order_relaxed);
    const int what = (i.port + 1) << 16 | i.st << 8 | i.d1;   // a button or pedal that was learned comes up: not the next one
    if (learning && !off && i.kind == In::Midi && !(st == 0xB0 && (i.d1 >= 120 || (!i.d2 && what == learnt)))) { learnt = what; learning = false; up.push({Up::Learn, i.port, i.st, i.d1, i.d2, true, Action::None, 0, 0, i.t}); return; }
    if ((on || off) && i.port >= 0) { auto& k = keys[i.port][i.d1 & 127]; k.store((uint16_t)(on ? k | 1 << ch : k & ~(1 << ch)), std::memory_order_relaxed); }
    const bool taken = i.kind == In::Midi && controls(i, i.t); bool used = true;
    if (on) { if (!taken) noteOn(i.port, ch, i.d1 & 127, i.d2 & 127, frame); }
    else if (off) noteOff(i.port, ch, i.d1 & 127, i.d2, frame);
    else if (st == 0xA0) {
      for (auto& e : g->e) if (!e.tail && !taken && !e.g->fTouch) for (int k = 0; k < e.g->st->nHeld; ++k) if (const Held& h = e.g->st->held[k]; h.port == i.port && h.ch == ch && h.note == i.d1) push(*e.g->st, 0xA0 | (h.outSt & 15), h.out, i.d2, frame);
    }
    else if (st == 0xB0) {
      if (i.d1 == 64 && i.port >= 0) { auto& p = pedal[i.port]; p = (uint16_t)(i.d2 >= 64 ? p | 1 << ch : p & ~(1 << ch)); }
      const bool prog = g->progChannel == 0 || g->progChannel == ch + 1;
      if (prog && (i.d1 == 0 || i.d1 == 32)) { (i.d1 ? bankLsb : bankMsb)[ch] = i.d2; bankSeen[ch] = true; }
      else controller(i.port, ch, i.d1, i.d2 / 127.f, frame, taken);
    }
    else if (st == 0xE0) controller(i.port, ch, kBend, (float)(i.d2 << 7 | i.d1) / 16383, frame, taken);
    else if (st == 0xD0) controller(i.port, ch, kTouch, i.d1 / 127.f, frame, taken);
    else if (st == 0xC0 && !taken) used = program(i, ch, frame);
    up.push({Up::Monitor, i.port, i.st, i.d1, i.d2, used, Action::None, 0, 0, i.t});
  }
  static bool bankFits(int bank, int msb, int lsb) { return bank < 0 || bank == msb * 128 + lsb || (lsb == 0 && bank == msb); }
  bool program(const In& i, int ch, int frame) {
    const bool sel = (g->progChannel == 0 || g->progChannel == ch + 1) && (g->progPort < 0 || g->progPort == i.port);
    if (sel) for (auto& p : g->programs) if (p.program == i.d1 && (!bankSeen[ch] || bankFits(p.bank, bankMsb[ch], bankLsb[ch]))) {
      up.push({Up::Select, i.port, i.st, i.d1, 0, true, Action::None, 0, bankSeen[ch] ? bankMsb[ch] << 7 | bankLsb[ch] : -1, i.t}); return true;
    }
    if (!g->sendUnused) return false;
    bool any = false;
    for (auto& e : g->e) if (!e.tail && e.g->type == StripType::External && hears(*e.g, i.port, ch)) {
      any = true;
      if (bankSeen[ch]) { push(*e.g->st, 0xB0, 0, bankMsb[ch], frame); push(*e.g->st, 0xB0, 32, bankLsb[ch], frame); }
      push(*e.g->st, 0xC0, i.d1, 0, frame);
    }
    return any;
  }

  void panCoefs(const GStrip& s, float pan, float c[4]) const {
    auto law = [&](float p, float& l, float& r) {   // level in the centre: 0, -3, -4.5, -6 dB
      static constexpr PanLaw map[4] = {PanLaw::Balance0dB, PanLaw::ConstPower3dB, PanLaw::Compromise4_5dB, PanLaw::Linear6dB};
      panGains(map[std::clamp(g->panLaw, 0, 3)], p, l, r);
    };
    c[1] = c[2] = 0;
    if (!s.stereoPan) law(pan, c[0], c[3]);
    else { law(std::clamp(pan - s.width, -1.f, 1.f), c[0], c[1]); law(std::clamp(pan + s.width, -1.f, 1.f), c[2], c[3]); }
  }
  void runFx(const Fx& f, float* const x[2], int n, const TransportInfo& t) {
    Inst& i = *f.i; const float want = i.bypass ? 0.f : 1.f;
    if (i.wet == 0 && want == 0) return;
    AudioBuf a{}; a.ch[0] = x[0]; a.ch[1] = x[1]; a.nch = 2; a.nframes = n;
    AudioBuf sc{}; if (f.side) { sc.ch[0] = f.side->buf[0].data(); sc.ch[1] = f.side->buf[1].data(); sc.nch = 2; sc.nframes = n; }
    MidiBuf none{nullptr, 0, 0}, out{nullptr, 0, 0};
    const bool mix = i.wet != want; if (mix) for (int c = 0; c < 2; ++c) std::copy_n(x[c], n, tmp[c].data());
    i.p->process(a, f.side ? &sc : nullptr, none, out, t);
    if (!mix) return;
    const float step = (want - i.wet > 0 ? 1.f : -1.f) / (0.01f * (float)sr);
    for (int k = 0; k < n; ++k) { i.wet = std::clamp(i.wet + step, 0.f, 1.f); for (int c = 0; c < 2; ++c) x[c][k] = tmp[c][(size_t)k] + (x[c][k] - tmp[c][(size_t)k]) * i.wet; }
  }
  // A tone that does not die away and hardly changes its pitch: mute until it has been quiet for two seconds.
  void feedbackGuard(StripState& s, const float* x, int n) {
    for (int i = 0; i < n; ++i) {
      if (s.prev <= 0 && x[i] > 0) { if (s.crossings++) { s.gapSum += s.zeroAt; s.gapSq += (double)s.zeroAt * s.zeroAt; } s.zeroAt = 0; }
      ++s.zeroAt; s.prev = x[i]; s.energy += x[i] * x[i];
    }
    if ((s.winPos += n) < sr / 10) return;
    const double rms = std::sqrt(s.energy / s.winPos), k = std::max(1, s.crossings - 1), mean = s.gapSum / k, dev = std::sqrt(std::max(0.0, s.gapSq / k - mean * mean));
    const bool tone = s.crossings > 5 && dev < std::max(0.75, 0.05 * mean);
    s.hot = rms > 0.35 && tone && rms > s.lastRms * 0.98 ? s.hot + 1 : 0; s.calm = rms < 0.05 ? s.calm + 1 : 0;
    if (s.hot >= 8) s.feedback = true;
    if (s.feedback && s.calm >= 20) s.feedback = false;
    s.lastRms = rms; s.winPos = s.crossings = 0; s.gapSum = s.gapSq = s.energy = 0;
  }
  void click(float* const x[2], int n) {
    const bool on = metroOn || countLeft > 0; const auto& m = g->metro;
    const double unit = 4.0 / sigDen, dv = std::clamp(m.divisionValue, 1, 16), perTick = unit / dv, step = bpm / 60 / sr; const int num = sigNum;
    long tick = (long)std::ceil(beats / perTick - 1e-6);
    for (int i = 0; i < n; ++i) {
      if (on && beats + i * step >= tick * perTick - step * 0.5) {
        const long beat = (long)std::floor((double)tick / dv), inBeat = tick - beat * (long)dv; const int inBar = (int)((beat % num + num) % num); ++tick;
        const bool group = inBar && m.group && num % 3 == 0 && num > 3 && inBar % 3 == 0; bool one = !m.poly;   // one: only the first that is due
        const struct { bool due; int note, vel; } k[4] = {{!inBeat && !inBar && m.bar, m.barNote, m.barVel}, {!inBeat && group, m.groupNote, m.groupVel}, {!inBeat && m.beat, m.beatNote, m.beatVel}, {(inBeat || m.poly) && m.division, m.divNote, m.divVel}};
        bool any = false; for (int c = 0; c < 4; ++c) if (k[c].due && !(one && any)) { if (one) for (auto& o : clicks) o.g = 0; any = true; clicks[c] = {0, 440 * std::pow(2.0, (k[c].note - 69) / 12.0), (float)k[c].vel / 127}; }
      }
      float y = 0; for (auto& c : clicks) if (c.g > 1e-5f) { y += c.g * (float)std::sin(c.ph); c.ph += 2 * dsp::kPiD * c.f / sr; c.g *= (float)std::exp(-1 / (0.02 * sr)); }
      x[0][i] = x[1][i] = y;
    }
  }

  void strip(Entry& e, const float* const* in, int nIn, int n, const TransportInfo& t, bool audible, bool tails) {
    const GStrip& s = *e.g; StripState& st = *s.st; float* x[2] = {st.buf[0].data(), st.buf[1].data()};
    const bool tailEnds = e.tail && st.killing;
    if (s.type == StripType::Output || s.type == StripType::Master) {
      const int a = s.type == StripType::Master ? 0 : std::clamp(s.output, 0, kHw - 2);
      for (int c = 0; c < 2; ++c) if (a + c < nHwOut) std::copy_n(hw[a + c].data(), n, x[c]); else std::fill_n(x[c], n, 0.f);
    } else if (s.type == StripType::Metronome) click(x, n);
    else if (s.type == StripType::Aux && s.input > 0) { for (int c = 0; c < 2; ++c) std::copy_n(g->bus[(size_t)s.input]->b[c].data(), n, x[c]); }
    else if ((s.type == StripType::Audio || s.type == StripType::External) && s.input >= 0 && s.input < nIn) {
      std::copy_n(in[s.input], n, x[0]); std::copy_n(in[s.inStereo && s.input + 1 < nIn ? s.input + 1 : s.input], n, x[1]);
    } else for (auto* c : x) std::fill_n(c, n, 0.f);
    if (s.instr.i && e.from == (int)(&e - g->e.data())) {
      for (int k = 1; k < st.nEv; ++k) { const MidiEvent v = st.ev[k]; int j = k; for (; j > 0 && st.ev[j - 1].frame > v.frame; --j) st.ev[j] = st.ev[j - 1]; st.ev[j] = v; }  // merged from several strips
      AudioBuf a{}; a.ch[0] = x[0]; a.ch[1] = x[1]; a.nch = 2; a.nframes = n; MidiBuf mi{st.ev, st.nEv, kEv}, mo{evA, 0, kEv};
      AudioBuf sc{}; if (s.instr.side) { sc.ch[0] = s.instr.side->buf[0].data(); sc.ch[1] = s.instr.side->buf[1].data(); sc.nch = 2; sc.nframes = n; }
      if (!s.instr.i->bypass) s.instr.i->p->process(a, s.instr.side ? &sc : nullptr, mi, mo, t);
    }
    st.nEv = 0;
    if (s.type == StripType::Audio && s.protect) feedbackGuard(st, x[0], n);
    for (auto& f : s.fx) runFx(f, x, n, t);
    float sum = 0; for (int k = 0; k < n; ++k) sum += std::fabs(x[0][k]) + std::fabs(x[1][k]);
    if (!std::isfinite(sum)) { for (auto* c : x) std::fill_n(c, n, 0.f); sum = 0; }   // a broken plug-in must not take the mix with it
    if (s.delay) { Delay& d = *s.delay; const int L = (int)d.b[0].size(); int p = d.at; for (int c = 0; c < 2; ++c) { p = d.at; for (int k = 0; k < n; ++k) { std::swap(d.b[c][(size_t)p], x[c][k]); if (++p == L) p = 0; } } d.at = p; }

    // ---- fade of strips that come and go
    const bool holding = st.nHeld > 0 || st.pedalNotes > 0; float fadeTo = 1, fadeSec = 0.01f;
    if (e.tail) {
      st.age = holding || (s.type == StripType::Aux && tails) ? 0 : st.age + n; st.quiet = sum < 1e-5f * (float)n ? st.quiet + n : 0;
      if (e.kill || (!s.rings && st.age > silence * sr)) { fadeTo = 0; fadeSec = e.kill ? 0.01f : 0.05f; }
    } else st.age = st.quiet = 0;
    const float fstep = 1.f / (fadeSec * (float)sr), k5 = 1 - std::exp(-1.f / (0.005f * (float)sr));

    float gt = st.gain * st.expr * st.expr; if (st.mute || st.feedback) gt = 0;
    const bool master = s.type == StripType::Master, output = s.type == StripType::Output;
    float ct[4]; panCoefs(s, master || output ? 0.f : st.pan.load(), ct); if (master || output) { ct[0] = ct[3] = 1; ct[1] = ct[2] = 0; }
    st.fader.start(gt); for (int c = 0; c < 4; ++c) st.coef[c].start(audible ? ct[c] : 0);
    float *o[2] = {nullptr, nullptr}, *b[kSends][2]; float bt[kSends] = {};
    if (!master && !output) {
      if (s.outBus) { if (s.output > 0) for (int c = 0; c < 2; ++c) o[c] = g->bus[(size_t)s.output]->b[c].data(); }
      else if (s.output >= 0 && s.output < nHwOut) { o[0] = hw[s.output].data(); o[1] = s.outStereo && s.output + 1 < nHwOut ? hw[s.output + 1].data() : o[0]; }
      if (!audible && !(s.outBus && g->bus[(size_t)s.output]->solo)) for (auto& c : ct) c = 0;
      for (int k = 0; k < s.nSends; ++k) {
        for (int c = 0; c < 2; ++c) b[k][c] = g->bus[(size_t)s.sends[k].bus]->b[c].data();
        bt[k] = s.sends[k].bus && (audible || g->bus[(size_t)s.sends[k].bus]->solo) && !(st.mute || st.feedback) ? st.send[k].load() : 0.f; st.sendS[k].start(bt[k]);
      }
    }
    const float mono = !s.outBus && !s.outStereo ? 0.5f : 1.f; float pk[2] = {}; float* chain[kHw];
    if (master) for (int c = 0; c < kHw; ++c) chain[c] = hw[c].data();
    if (output || master) { const int a = master ? 0 : std::clamp(s.output, 0, kHw - 2); if (output || s.fx.size()) for (int c = 0; c < 2; ++c) std::copy_n(x[c], n, hw[a + c].data()); }
    for (int i = 0; i < n; ++i) {
      if (st.fade != fadeTo) st.fade = fadeTo > st.fade ? std::min(fadeTo, st.fade + fstep) : std::max(fadeTo, st.fade - fstep);
      const float f = st.fader.next(gt, k5) * st.fade;
      if (master) { for (int c = 0; c < nHwOut; ++c) chain[c][i] *= f; pk[0] = std::max(pk[0], std::fabs(chain[0][i])); pk[1] = std::max(pk[1], std::fabs(chain[1][i])); continue; }
      const float l = x[0][i], r = x[1][i], c0 = st.coef[0].next(ct[0], k5), c1 = st.coef[1].next(ct[1], k5), c2 = st.coef[2].next(ct[2], k5), c3 = st.coef[3].next(ct[3], k5);
      const float yl = f * (l * c0 + r * c2), yr = f * (l * c1 + r * c3);
      if (output) { const int a = std::clamp(s.output, 0, kHw - 2); hw[a][(size_t)i] = yl; hw[a + 1][(size_t)i] = yr; }
      else if (o[0]) { o[0][i] += yl * mono; o[1][i] += yr * mono; }
      for (int k = 0; k < s.nSends; ++k) {
        const float v = st.sendS[k].next(bt[k], k5); if (v < 1e-7f) continue;
        switch (s.sends[k].mode) {
          case SendMode::PreFader: b[k][0][i] += l * v * st.fade; b[k][1][i] += r * v * st.fade; break;
          case SendMode::PostFader: b[k][0][i] += l * f * v; b[k][1][i] += r * f * v; break;
          case SendMode::PostPan: b[k][0][i] += (audible ? yl : l * f) * v; b[k][1][i] += (audible ? yr : r * f) * v; break;
        }
      }
      pk[0] = std::max(pk[0], std::fabs(yl)); pk[1] = std::max(pk[1], std::fabs(yr));
    }
    meter(st.peak, pk, n);
    if (e.tail && !st.finished) {
      if (tailEnds) { st.killing = false; st.finished = true; }
      else if ((st.fade <= 0 && fadeTo <= 0) || (!holding && st.quiet > sr && (s.type != StripType::Aux || !tails))) st.killing = true;
    }
  }
  void meter(std::atomic<float>* m, const float* pk, int n) { const float d = (float)std::exp(-n / (0.3 * sr)); for (int c = 0; c < 2; ++c) m[c].store(std::max(pk[c], m[c].load(std::memory_order_relaxed) * d), std::memory_order_relaxed); }

  int nHwOut = 2;
  void block(const float* const* in, int nIn, float* const* out, int nOut, int n) {
    ++blockNo; nHwOut = std::clamp(nOut, 2, kHw);
    TransportInfo t{bpm, sigNum, sigDen, beats, samples, playing, recOn, false};
    for (int c = 0; c < nHwOut; ++c) std::fill_n(hw[c].data(), n, 0.f);
    // ---- MIDI of every strip first: strips can share an instrument
    int held = 0; bool tails = false, anySolo = false; for (auto& b : g->bus) b->solo = false;
    for (auto& e : g->e) {
      const GStrip& s = *e.g; StripState& st = *s.st; if (e.tail && st.finished) { st.nEv = 0; continue; }
      if (st.block != blockNo - 1) { st.fade = s.type == StripType::Audio ? 0.f : 1.f; st.live = false; st.killing = false; }
      st.block = blockNo;
      if (!e.tail && !st.live) {
        st.live = true; st.killing = false;
        if (s.type == StripType::External && (s.program >= 0 || s.msb >= 0 || s.lsb >= 0)) {  // select the sound first
          st.program = s.program; sendProgram(s, s.program);
        }
      } else if (e.tail) st.live = false;
      held += st.nHeld;   // under the pedal the old patch rings on by itself
      tails |= e.tail && s.type < StripType::Aux && !st.finished;
      if (!e.tail && st.solo && s.type <= StripType::Aux) { anySolo = true; if (s.type == StripType::Aux && s.input > 0) g->bus[(size_t)s.input]->solo = true; }
      if (s.type != StripType::Instrument && s.type != StripType::External) continue;
      if (const int b = st.tuneBend; b != st.sentTune && !e.tail) { st.sentTune = b; bendTo(s, 0, st.bend, 0); }
      if (st.killing) {
        for (int k = 0; k < st.nHeld; ++k) push(st, 0x80 | (st.held[k].outSt & 15), st.held[k].out, 0, 0);
        const bool out = s.type == StripType::External; if (!out || !e.shared || st.sustain) push(st, 0xB0, 64, 0, 0);
        if (!e.shared) for (int c = 0; c < (out ? 1 : 16); ++c) { push(st, 0xB0 | c, 123, 0, 0); push(st, 0xB0 | c, 120, 0, 0); if (st.bend != 8192) push(st, 0xE0 | c, 0, 64, 0); if (st.touch) push(st, 0xD0 | c, 0, 0, 0); }
        if (!e.shared) { st.bend = 8192; st.sentTune = st.touch = 0; }
        st.nHeld = st.pedalNotes = 0; st.sustain = false;
      }
      for (auto& m : s.midi) {
        const bool off = m->bypass; if (off != m->off) { m->off = off; m->p->reset(); push(st, 0xB0, 123, 0, 0); }
        if (off) continue;
        AudioBuf a{}; a.nframes = n; MidiBuf mi{st.ev, st.nEv, kEv}, mo{evA, 0, kEv}; m->p->process(a, nullptr, mi, mo, t);
        std::copy_n(evA, mo.n, st.ev); st.nEv = mo.n;
        if (st.panic) m->p->reset();   // after it has let its own notes go
      }
      st.panic = false;
      if (s.type == StripType::External) { for (int k = 0; k < st.nEv; ++k) send(s, st.ev[k]); st.nEv = 0; }
    }
    sounding.store(held, std::memory_order_relaxed);
    for (auto& e : g->e) if (auto& to = g->e[(size_t)e.from]; &to != &e && !(e.tail && e.g->st->finished)) { StripState &a = *e.g->st, &b = *to.g->st; for (int k = 0; k < a.nEv; ++k) if (b.nEv < kEv) b.ev[b.nEv++] = a.ev[k]; a.nEv = 0; }
    // ---- audio
    const bool tuning = tunerA; const int heard = tunerInput;
    for (size_t k = 0; k < g->order.size(); ++k) {
      Entry& e = g->e[(size_t)g->order[k]]; const GStrip& s = *e.g;
      const bool tuned = tuning && s.type == StripType::Audio && (heard < 0 ? g->order[k] == g->tuner : s.input == heard || (s.inStereo && s.input + 1 == heard));   // not heard while it is tuned
      if (!(e.tail && s.st->finished)) strip(e, in, nIn, n, t, !tuned && (!anySolo || s.st->solo || s.type >= StripType::Aux), tails);
      if (s.type == StripType::Aux && s.input > 0 && g->lastReader[(size_t)s.input] == (int)k) for (auto& c : g->bus[(size_t)s.input]->b) std::fill_n(c.data(), n, 0.f);
    }
    for (size_t b = 0; b < g->bus.size(); ++b) if (g->lastReader[b] < 0) for (auto& c : g->bus[b]->b) std::fill_n(c.data(), n, 0.f);
    // ---- out
    const float mt = muted ? 0.f : 1.f, k5 = 1 - std::exp(-1.f / (0.005f * (float)sr)); muteS.start(mt); float pk[2] = {};
    const bool rolling = recOn; const size_t ro = size_t(recOut) * 2;
    for (int i = 0; i < n; ++i) {
      const float m = muteS.next(mt, k5); const float l = hw[0][(size_t)i] * m, r = hw[1][(size_t)i] * m;
      if (rolling && !rec.push({hw[ro][(size_t)i] * m, hw[ro + 1][(size_t)i] * m})) dropped.fetch_add(1, std::memory_order_relaxed);
      pk[0] = std::max(pk[0], std::fabs(l)); pk[1] = std::max(pk[1], std::fabs(r));
      for (int c = 0; c < nOut; ++c) out[c][i] = c < kHw ? hw[c][(size_t)i] * m : 0.f;
    }
    meter(masterPeak, pk, n);
    if (tuning) if (const int c = heard >= 0 ? heard : g->tuner >= 0 ? g->e[(size_t)g->tuner].g->input : 0; c >= 0 && c < nIn) for (int i = 0; i < n; ++i) tune.push({in[c][i], 0});
    beats += n * bpm / 60 / sr; samples += n;
    for (auto& e : g->e) for (auto& f : e.g->fx) if (f.i->loop) if (const double b = f.i->loop->takeTempo(); b > 0) {   // a free first take gives the tempo: bar one is where the loop began
      bpm = b; countLeft = 0; beats = f.i->loop->position() * b / 60; playing = playingA = true;
    }
    if (countLeft > 0 && (countLeft -= n) <= 0) { countLeft = 0; beats = 0; playing = true; }
  }
  void send(const GStrip& s, const MidiEvent& e) {
    const int k = e.status & 0xF0; MOut m{(int16_t)s.outPort, (uint8_t)(k == 0xC0 || k == 0xD0 ? 2 : 3), {(uint8_t)(k | s.outCh), e.d1, e.d2}}; mout.push(m);
  }
  void audioCallback(const float* const* in, int nIn, float* const* out, int nOut, int frames) override { render(in, nIn, out, nOut, frames); }

  void render(const float* const* in, int nIn, float* const* out, int nOut, int frames) {
    if (rendering.test_and_set(std::memory_order_acquire)) { for (int c = 0; c < nOut; ++c) std::fill_n(out[c], frames, 0.f); return; }
    dsp::DenormGuard dg; const int64_t t0 = nowNs();
    for (g = next.load(); ; g = next.load()) { inUse.store(g); if (g == next.load()) break; }
    nEvs = 0;
    for (In i; nEvs < (int)std::size(evs) && evq.pop(i);) {
      // Live: an event keeps its place within the block, one block later. Offline: t counts from the start of this call.
      const double at = offline ? (double)i.t * 1e-9 * sr : lastCb ? (double)(i.t - lastCb) * 1e-9 * sr : 0;
      i.frame = std::clamp((int)std::lround(at), nEvs ? evs[nEvs - 1].frame : 0, std::max(0, frames - 1)); evs[nEvs++] = i;
    }
    lastCb = t0; nIn = std::min(nIn, kHw);
    int e = 0;
    for (int pos = 0; pos < frames;) {
      if (const int c = cmd.exchange(0)) {
        if (c == 1 || c == 4) { const bool in = c == 1 && countIn; countLeft = 0; beats = 0; playing = !in; if (in) { const double b = sigNum * 4.0 / sigDen; countLeft = (int)std::lround(b * 60 / bpm * sr); beats = -b; } }
        else { countLeft = 0; playing = c == 3; }
        playingA = playing || countLeft > 0;
      }
      int n = std::min(maxBlock, frames - pos); if (countLeft > 0) n = std::min(n, countLeft);
      if (g) {
        for (; e < nEvs && evs[e].frame < pos + n; ++e) event(evs[e], evs[e].frame - pos);
        const float* i[kHw]; float* o[kHw]; const int no = std::min(nOut, kHw);
        for (int c = 0; c < nIn; ++c) i[c] = in[c] + pos;
        for (int c = 0; c < no; ++c) o[c] = out[c] + pos;
        block(i, nIn, o, no, n);
        for (int c = no; c < nOut; ++c) std::fill_n(out[c] + pos, n, 0.f);
      } else for (int c = 0; c < nOut; ++c) std::fill_n(out[c] + pos, n, 0.f);
      beatsA.store(beats, std::memory_order_relaxed); pos += n;
    }
    blocks.fetch_add(1, std::memory_order_relaxed);
    const float load = (float)((double)(nowNs() - t0) * 1e-9 * sr / std::max(1, frames)); cpuA.store(cpuA * 0.95f + load * 0.05f, std::memory_order_relaxed);
    rendering.clear(std::memory_order_release);
  }

  // ================================================================ control thread again
  const GControl* find(const std::string& uid) const { if (graph) for (auto& c : graph->controls) if (c.st->uid == uid) return &c; return nullptr; }
  void step(int by) {
    if (!doc) return;
    const auto all = patches(*doc->root, true); const std::string& at = pend.empty() ? cur : pend; long i = 0; while (i < (long)all.size() && all[(size_t)i]->uid != at) ++i;
    std::vector<Node*> v = patches(*doc->root); if (v.empty()) return;
    // Position among those that are not skipped, also when the current one is skipped itself.
    long k = 0; bool in = false; for (long j = 0; j < (long)all.size() && j <= i; ++j) if (k < (long)v.size() && all[(size_t)j] == v[(size_t)k]) { if (j == i) in = true; else ++k; }
    if (!in && by > 0) --k;
    select(v[(size_t)std::clamp(k + by, 0L, (long)v.size() - 1)]->uid);
  }
  void stepSet(int by) {
    if (!doc) return;
    std::vector<std::pair<Node*, std::string>> sets;   // set, first patch; loose patches count as one each
    for (auto& c : doc->root->children) if (auto v = patches(*c); !v.empty()) sets.push_back({c.get(), v[0]->uid});
    const auto p = pathTo(*doc->root, pend.empty() ? cur : pend); long i = 0; while (i < (long)sets.size() && (p.size() < 2 || sets[(size_t)i].first != p[1])) ++i;
    if (i + by >= 0 && i + by < (long)sets.size()) select(sets[(size_t)(i + by)].second);
  }
  void tap(int64_t t) {
    if (!taps.empty() && t - taps.back() > 2000000000) taps.clear();
    taps.push_back(t); if (taps.size() > 5) taps.erase(taps.begin());
    if (taps.size() >= 2) api.setTempo(60e9 * (double)(taps.size() - 1) / (double)(taps.back() - taps.front()));
  }
  void act(Action a, float v, int64_t t) {
    if (rtAction(a, v)) return;
    auto on = [&](bool now) { return v < 0 ? !now : v >= 0.5f; };
    switch (a) {
      case Action::NextPatch: step(1); break;
      case Action::PrevPatch: step(-1); break;
      case Action::Plus10: step(10); break;
      case Action::Minus10: step(-10); break;
      case Action::NextSet: stepSet(1); break;
      case Action::PrevSet: stepSet(-1); break;
      case Action::CurrentProgram: selectProgram((int)std::lround(v * 127), -1); break;
      case Action::TapTempo: tap(t); break;
      case Action::Tempo: api.setTempo(20 + v * 280); break;
      case Action::MasterTuning: tuneOffset = std::clamp(v, 0.f, 1.f) * 200 - 100; if (graph) tuning(*graph); break;
      case Action::Tuner: api.setTuner(on(tunerA), tunerInput); if (api.onUiAction) api.onUiAction(a, tunerA ? 1.f : 0.f); break;
      case Action::Record: record(on(recOn)); break;
      case Action::ComparePatch: compareTo(on(compare)); break;
      case Action::Panic: { In i; i.kind = In::Panic; i.t = offline ? 0 : nowNs(); evq.push(i); break; }
      case Action::SmartTab: case Action::ShowPlugin: case Action::ImagePage: case Action::NextPage: case Action::PrevPage: case Action::MidiDisplay: if (api.onUiAction) api.onUiAction(a, v); break;
      default: break;   // only shown
    }
  }
  void selectProgram(int program, int bank) {
    if (doc) for (bool exact : {true, false}) for (auto* n : patches(*doc->root))   // a patch with that very bank goes first
      if (n->hasProgram && n->program == program && (bank < 0 || (exact ? n->hasBank : !n->hasBank)) && (bank < 0 || !exact || bankFits(n->bank, bank >> 7, bank & 127))) { if (n->uid == cur && set.reload) reload(); else select(n->uid); return; }
  }
  void reload() {
    compareTo(true); compare = false; kept.clear(); keptMix.clear(); pend.clear(); if (!graph) return;
    for (auto& e : graph->e) {
      const Strip* s = doc && !e.tail ? findStrip(*doc->root, e.g->st->uid) : nullptr; if (!s) continue;
      e.g->st->mute = s->mute; e.g->st->solo = s->solo; for (size_t k = 0; k < s->sends.size() && k < kSends; ++k) e.g->st->send[k] = s->sends[k].mute ? 0.f : s->sends[k].level;
      for (auto& [k, i] : e.g->st->inst) if (i->id.rfind("vst3:", 0) == 0 && !i->state.empty()) { i->p->loadState(i->state.data(), i->state.size()); for (auto& [id, v] : i->home) i->p->setParam(id, v); }
    }
    for (auto& c : graph->controls) for (auto& m : c.maps) if (m.m.kind != Mapping::DoAction && m.m.hasSaved && (m.m.onPatch == OnPatch::Setting ? set.onPatch : m.m.onPatch) == OnPatch::Reset) setNorm(m, m.m.saved, false);
  }
  void compareTo(bool on) {   // on: the patch as saved; off: back to how it was played
    if (on == compare || !graph) return;
    compare = on;
    for (auto& e : graph->e) {
      const Strip* s = doc && !e.tail ? findStrip(*doc->root, e.g->st->uid) : nullptr; if (!s) continue;
      if (on) keptMix[e.g->st.get()] = {e.g->st->gain, e.g->st->pan};
      const auto mix = on ? std::pair{s->gain, s->pan} : keptMix.count(e.g->st.get()) ? keptMix[e.g->st.get()] : std::pair{e.g->st->gain.load(), e.g->st->pan.load()};
      e.g->st->gain = mix.first; e.g->st->pan = mix.second;
      for (auto& [k, i] : e.g->st->inst) {
        if (dynamic_cast<PlaybackApi*>(i->p.get()) || dynamic_cast<LoopbackApi*>(i->p.get())) continue;
        auto& keep = kept[i.get()];
        for (int q = 0, n = i->p->paramCount(); q < n; ++q) {
          const ParamInfo pi = i->p->paramInfo(q); const float now = i->p->getParam(pi.id);
          if (on) { keep[pi.id] = now; auto w = i->params.find(pi.id); if (w != i->params.end()) i->p->setParam(pi.id, w->second); else if (i->state.empty()) i->p->setParam(pi.id, pi.def); }
          else if (auto w = keep.find(pi.id); w != keep.end() && w->second != now) i->p->setParam(pi.id, w->second);
        }
      }
    }
    if (!on) { kept.clear(); keptMix.clear(); }
  }
  void record(bool on) {
    if (!on) { recOn = false; if (recTh.joinable()) recTh.join(); return; }
    if (recOn) return;
    namespace fs = std::filesystem; std::error_code ec;
    std::string dir = set.recordDir.empty() ? QStandardPaths::writableLocation(QStandardPaths::MusicLocation).toStdString() + "/OpenStage" : set.recordDir;
    fs::create_directories(fsPath(dir), ec);
    std::string name = doc && doc->root ? doc->root->name : "Recording"; for (auto& c : name) if (std::strchr("/\\:*?\"<>|", c)) c = '-';
    char stamp[32]; const std::time_t now = std::time(nullptr); std::strftime(stamp, sizeof stamp, " %Y-%m-%d %H.%M.%S", std::localtime(&now));
    for (int k = 1;; ++k) { recPath = dir + "/" + name + stamp + (k > 1 ? " " + std::to_string(k) : "") + ".wav"; if (!fs::exists(fsPath(recPath), ec)) break; }
    WriterSpec w; w.sampleRate = (int)std::lround(sr); w.bits = set.recordBits; w.floatPcm = set.recordBits == 32;
    std::shared_ptr<AudioWriter> f = createAudioWriter(recPath, w, &err);
    if (!f) { recPath.clear(); return; }
    for (Pair p; rec.pop(p);) {}
    if (recTh.joinable()) recTh.join();
    recOn = true; recLost = false; err.clear();
    recTh = std::thread([this, f] {
      std::vector<Pair> b(8192); auto put = [&](size_t n) { if (n && !recLost && !f->write(&b[0].l, n)) { recLost = true; recOn = false; } };
      int round = 0; for (bool more = true; more;) {
        more = recOn; const uint32_t was = blocks; size_t n = 0;
        do { for (n = 0; n < b.size() && rec.pop(b[n]);) ++n; put(n); } while (n);
        if (!more) { for (int k = 0; k < 20 && blocks == was && rendering.test(); ++k) std::this_thread::sleep_for(std::chrono::milliseconds(1)); for (n = 0; n < b.size() && rec.pop(b[n]);) ++n; put(n); }
        else { std::this_thread::sleep_for(std::chrono::milliseconds(20)); if (++round % 100 == 0) f->checkpoint(); }
      }
      f->close();
    });
  }
  static std::string db(float g) { if (g < 1e-5f) return "-inf dB"; char s[24]; std::snprintf(s, sizeof s, "%.1f dB", 20 * std::log10(g)); return s; }
  void drainOut(const std::function<void(const std::string&, const uint8_t*, size_t)>& f) { for (MOut m; mout.pop(m);) if (f) f(outs.name(m.port), m.b, m.n); }
};

// ================================================================== API
LiveEngine::LiveEngine() : d(std::make_unique<Impl>(*this)) {}
LiveEngine::~LiveEngine() { d->record(false); setMidiOutDirect(nullptr); closeAudio(); }

bool LiveEngine::openAudio(const std::string& name, const AudioDeviceConfig& cfg, std::string* error) {
  closeAudio();
  auto drv = DriverRegistry::create(name);
  if (!drv) { if (error) *error = "There is no audio driver named " + name; return false; }
  if (!drv->open(cfg, d.get())) { if (error) *error = drv->lastError().empty() ? "The audio device could not be opened" : drv->lastError(); return false; }
  d->reprepare(drv->sampleRate(), std::clamp(drv->bufferSize(), 16, 4096), false);
  if (!drv->start()) { if (error) *error = drv->lastError().empty() ? "The audio device did not start" : drv->lastError(); drv->close(); return false; }
  d->drv = std::move(drv);
  return true;
}
void LiveEngine::closeAudio() { if (d->drv) { d->drv->stop(); d->drv->close(); d->drv.reset(); } }
IAudioDriver* LiveEngine::driver() const { return d->drv.get(); }
void LiveEngine::prepareOffline(double sr, int maxBlock) { closeAudio(); d->reprepare(sr, std::clamp(maxBlock, 16, 8192), true); }
void LiveEngine::render(const float* const* in, int nIn, float* const* out, int nOut, int frames) { d->render(in, nIn, out, nOut, frames); }

void LiveEngine::letGo() {
  closeAudio(); setMidiOutDirect(nullptr); if (!d->graph) return;
  In i; i.kind = In::Panic; i.t = 0; d->evq.push(i); d->render(nullptr, 0, nullptr, 0, std::min(d->maxBlock, 512)); d->drainOut(midiOut);   // one more block, so that the MIDI effects let go too
}
void LiveEngine::resendPrograms(const std::string& port) {
  if (d->graph) for (auto& e : d->graph->e) if (const auto& s = *e.g; !e.tail && s.type == StripType::External && s.outPort == d->outs.id(port) && s.outPort >= 0) { In i; i.kind = In::StripCc; i.strip = s.st->id; i.cc = kProgram; i.v = (float)s.st->program; i.t = nowNs(); d->evq.push(i); }
}
void LiveEngine::pluginsFound() {
  if (!d->doc) return;
  size_t gone = 0; for (auto& [k, s] : d->states) gone += std::erase_if(s->inst, [](auto& i) { auto* e = dynamic_cast<EditedAware*>(i.second->p.get()); return e && e->absent(); });
  if (gone) d->rebuild();
}
void LiveEngine::setConcert(ConcertDoc* c) { d->doc = c; d->pend.clear(); d->compare = false; d->kept.clear(); d->keptMix.clear(); d->rebuild(); }
void LiveEngine::changed() { d->rebuild(); }
void LiveEngine::selectPatch(const std::string& uid, bool now) { d->select(uid, now); }
std::string LiveEngine::currentPatch() const { return d->cur; }
std::string LiveEngine::pendingPatch() const { return d->pend; }
LiveSettings& LiveEngine::settings() { return d->set; }

void LiveEngine::release(const std::string& port) { In i; i.kind = In::Gone; i.port = (int16_t)d->ports.id(port); i.t = d->offline ? 0 : nowNs(); d->evq.push(i); }
void LiveEngine::captured(const std::string& strip, int slot, const Bytes& state) { if (auto i = d->instOf(strip, slot)) i->state = state; }
void LiveEngine::captured(const std::string& strip, int slot, const std::map<int, float>& params) { if (auto i = d->instOf(strip, slot)) i->params = params; }
void LiveEngine::settled(const std::string& strip, int slot, int param, float v) { if (auto i = d->instOf(strip, slot)) if (auto h = i->home.find(param); h != i->home.end()) h->second = v; }
void LiveEngine::midi(const MidiIn& m) { midi(m, d->offline ? 0 : nowNs()); }
void LiveEngine::midi(const MidiIn& m, int64_t t) {
  if (m.status < 0x80) return;
  In i; i.port = (int16_t)d->ports.id(m.port); i.st = m.status; i.d1 = m.d1 & 127; i.d2 = m.d2 & 127; i.t = t; d->evq.push(i);
}
void LiveEngine::setMidiOutDirect(std::function<void(const std::string&, const uint8_t*, size_t)> f) {
  d->outQuit = true; if (d->outTh.joinable()) d->outTh.join();
  d->direct = std::move(f); if (!d->direct) return;
  d->outQuit = false; d->outTh = std::thread([p = d.get()] { while (!p->outQuit) { p->drainOut(p->direct); std::this_thread::sleep_for(std::chrono::milliseconds(1)); } });
}

void LiveEngine::setControl(const std::string& uid, float v, float vel) {
  d->syncSettings(); v = std::clamp(v, 0.f, 1.f);
  const GControl* at = d->find(uid); if (!at) { d->ctl(uid)->value = v; return; }
  const GControl copy = *at, *c = &copy;   // an action may change the patch, which frees the graph with its controls
  const float was = d->value(*c); c->st->value = v; c->st->fromHw = false;
  if (c->mapped) { d->apply(*c, v, vel, v >= 0.5f && (was < 0.5f || (c->maps.size() && c->maps[0].m.kind == Mapping::DoAction)), false, nowNs()); c->st->picked = c->st->hw >= 0 && std::fabs(c->st->hw - v) < 0.02f; return; }
  // Not mapped: as if its hardware had moved.
  In i; i.kind = In::Direct; i.port = (int16_t)(c->port >= 0 ? c->port : d->ports.id("screen")); i.t = d->offline ? 0 : nowNs();
  Assignment h = c->hw; const int d7 = (int)std::lround(v * 127), ch = std::max(0, h.channel - 1);
  if (h.type == Assignment::None) switch (c->type) {
    case ControlType::ModWheel: h.type = Assignment::Cc; h.number = 1; break;
    case ControlType::PitchWheel: h.type = Assignment::PitchBend; break;
    case ControlType::Sustain: h.type = Assignment::Cc; h.number = 64; break;
    case ControlType::FootPedal: h.type = Assignment::Cc; h.number = 11; break;
    default: return;
  }
  switch (h.type) {
    case Assignment::Cc: i.st = (uint8_t)(0xB0 | ch); i.d1 = (uint8_t)h.number; i.d2 = (uint8_t)d7; break;
    case Assignment::Note: if (c->type == ControlType::Keyboard) return; i.st = (uint8_t)((v > 0 ? 0x90 : 0x80) | ch); i.d1 = (uint8_t)h.number; i.d2 = (uint8_t)(v > 0 ? std::clamp((int)std::lround(vel * 127), 1, 127) : 0); break;
    case Assignment::PitchBend: { const int b = v == 0.5f ? 8192 : (int)std::lround(v * 16383); i.st = (uint8_t)(0xE0 | ch); i.d1 = b & 127; i.d2 = (uint8_t)(b >> 7); break; }
    case Assignment::Aftertouch: i.st = (uint8_t)(0xD0 | ch); i.d1 = (uint8_t)d7; break;
    case Assignment::Program: if (v < 0.5f) return; i.st = (uint8_t)(0xC0 | ch); i.d1 = (uint8_t)h.number; break;
    default: return;
  }
  d->evq.push(i);
}
float LiveEngine::hardwareValue(const std::string& uid) const { auto i = d->ctls.find(uid); return i == d->ctls.end() ? -1.f : i->second->hw.load(); }
float LiveEngine::controlValue(const std::string& uid) const {
  if (auto* c = d->find(uid)) return d->value(*c);
  auto i = d->ctls.find(uid); return i == d->ctls.end() ? 0.f : i->second->value.load();
}
std::string LiveEngine::controlTarget(const std::string& uid) const {
  const GControl* c = d->find(uid); if (!c || c->maps.empty()) return {};
  const GMap& m = c->maps[0];
  if (m.m.kind == Mapping::DoAction) {
    static const char* names[] = {"", "Current Program", "Next Patch", "Previous Patch", "Patch +10", "Patch -10", "Next Set", "Previous Set", "Patch Name", "Set Name",
      "Concert Name", "Tuner", "Master Tuning", "Master Mute", "Tap Tempo", "Metronome", "Beat Clock", "Beat Count", "MIDI Activity", "Panic", "CPU Load", "Record", "Play/Stop", "Play", "Stop",
      "Continue", "Compare Patch", "Current Time", "Smart Tab", "Link Peers", "Link Quantum", "Octave Up", "Octave Down", "Show Plug-in", "Image Page", "Tempo", "Next Page", "Previous Page", "Patch Notes"};
    static_assert(sizeof names / sizeof *names == (size_t)Action::Count, "a name for every action");
    return names[std::clamp((int)m.m.action, 0, (int)Action::Count - 1)];
  }
  if (m.i && m.m.paramId == kBypass) return "Bypass";
  if (m.i) { ParamInfo pi; return Impl::info(*m.i->p, m.m.paramId, pi) ? pi.name : ""; }
  switch (m.m.param) {
    case StripParam::Volume: return "Volume"; case StripParam::Pan: return "Pan"; case StripParam::Mute: return "Mute"; case StripParam::Solo: return "Solo";
    case StripParam::Expression: return "Expression"; case StripParam::SendLevel: return "Send " + std::to_string(m.m.index + 1);
    case StripParam::MidiCc: return m.m.index == kBend ? "Pitch Bend" : m.m.index == kTouch ? "Aftertouch" : "CC " + std::to_string(m.m.index);
    case StripParam::Program: return "Program";
  }
  return {};
}
std::string LiveEngine::controlText(const std::string& uid) const {
  const GControl* c = d->find(uid); char s[64];
  if (!c || c->maps.empty()) { std::snprintf(s, sizeof s, "%d", (int)std::lround(controlValue(uid) * 127)); return s; }
  const GMap& m = c->maps[0];
  if (m.m.kind == Mapping::DoAction) {
    const auto p = d->path(); const Action a = m.m.action;
    switch (a) {
      case Action::PatchName: return p.empty() ? "" : p.back()->name;
      case Action::PatchNotes: return p.empty() ? "" : p.back()->text;
      case Action::SetName: return p.size() > 1 && p[1]->kind == Node::Set ? p[1]->name : "";
      case Action::ConcertName: return p.empty() ? "" : p[0]->name;
      case Action::CurrentProgram: return p.empty() || !p.back()->hasProgram ? "-" : std::to_string(p.back()->program + d->set.programBase);
      case Action::Tempo: case Action::TapTempo: std::snprintf(s, sizeof s, "%.1f BPM", tempo()); return s;
      case Action::MasterTuning: std::snprintf(s, sizeof s, "%+.0f ct", d->tuneOffset); return s;
      case Action::CpuLoad: std::snprintf(s, sizeof s, "%.0f %%", cpu() * 100); return s;
      case Action::BeatClock: case Action::BeatCount: { const int n = d->sigNum; const long u = (long)std::floor(beats() * d->sigDen / 4); std::snprintf(s, sizeof s, "%ld.%ld", (u - ((u % n + n) % n)) / n + 1, (u % n + n) % n + 1); return s; }
      case Action::CurrentTime: { const std::time_t t = std::time(nullptr); std::strftime(s, sizeof s, "%H:%M:%S", std::localtime(&t)); return s; }
      case Action::LinkPeers: return "0";
      default: return isToggle(a) ? d->actionValue(a) >= 0.5f ? "On" : "Off" : controlTarget(uid);
    }
  }
  const float n = Impl::getNorm(m);
  if (m.i && m.m.paramId == kBypass) return n >= 0.5f ? "On" : "Off";
  if (m.i) {
    ParamInfo pi; if (!Impl::info(*m.i->p, m.m.paramId, pi)) return {};
    const float v = m.i->p->getParam(m.m.paramId), span = pi.max - pi.min;
    if (pi.stepped && pi.steps == 2 && span == 1) return v >= pi.min + 0.5f ? "On" : "Off";
    std::snprintf(s, sizeof s, "%.*f%s%s", pi.stepped ? 0 : span >= 200 ? 0 : span > 10 ? 1 : 2, v, pi.unit && *pi.unit ? " " : "", pi.unit ? pi.unit : ""); return s;
  }
  switch (m.m.param) {
    case StripParam::Volume: return Impl::db(m.st->gain);
    case StripParam::SendLevel: return Impl::db(m.st->send[m.m.index]);
    case StripParam::Pan: { const int p = (int)std::lround(m.st->pan * 64); if (!p) return "C"; std::snprintf(s, sizeof s, "%c%d", p < 0 ? 'L' : 'R', std::abs(p)); return s; }
    case StripParam::Mute: case StripParam::Solo: return n >= 0.5f ? "On" : "Off";
    case StripParam::Expression: std::snprintf(s, sizeof s, "%.0f %%", n * 100); return s;
    case StripParam::MidiCc: std::snprintf(s, sizeof s, "%d", (int)std::lround(n * 127)); return s;
    case StripParam::Program: return m.st->program < 0 ? "-" : std::to_string(m.st->program + d->set.programBase);
  }
  return {};
}
void LiveEngine::resetControl(const std::string& uid) {
  const GControl* c = d->find(uid); if (!c) return;
  for (auto& m : c->maps) {
    if (m.m.kind == Mapping::DoAction) continue;
    d->back(m);
  }
  c->st->fromHw = false; c->st->picked = false;
}
bool LiveEngine::takeMoved() {
  bool any = d->moved.exchange(false), late = false;
  for (auto& [k, s] : d->states) for (auto& [n, i] : s->inst) if (auto* e = dynamic_cast<EditedAware*>(i->p.get())) late |= e->serviceRestart();
  if (late && d->graph) d->build(false);   // other delays to even out
  for (auto& [k, s] : d->states) for (auto& [n, i] : s->inst) if (auto* e = dynamic_cast<EditedAware*>(i->p.get()); e && e->takeEdited()) { any = true; for (auto& [id, v] : i->home) v = i->p->getParam(id); }
  return any;
}
// before: the steps of undo; those that held the value of now take the new one too, so that undoing something else moves no fader.
void LiveEngine::keepValues(const std::vector<Node*>& before, Node* into) {
  if (!d->doc || !d->doc->root || d->compare) return;
  Node& to = into ? *into : *d->doc->root;
  auto put = [&](Strip& s, auto&& at, const auto& v) {   // at: finds the value in a strip, null when it has none
    auto* now = at(s); if (!now || *now == v) return; const auto was = *now; *now = v;
    for (auto* r : before) if (auto* x = findStrip(*r, s.uid)) if (auto* p = at(*x); p && *p == was) *p = v;
  };
  auto keep = [&](const Mapping& m) {
    if (m.kind == Mapping::AllStrips || noSuchSend(m)) return;
    auto* s = findStrip(to, m.strip); auto st = d->states.find(m.strip); if (!s || st == d->states.end()) return;
    StripState& x = *st->second;
    if (m.kind == Mapping::Strip) switch (m.param) {
      case StripParam::Volume: if (x.gain != x.mGain) put(*s, [](Strip& k) { return &k.gain; }, x.gain.load()); return;
      case StripParam::Pan: if (x.pan != x.mPan) put(*s, [](Strip& k) { return &k.pan; }, x.pan.load()); return;
      case StripParam::Mute: put(*s, [](Strip& k) { return &k.mute; }, x.mute.load()); return;
      case StripParam::Solo: put(*s, [](Strip& k) { return &k.solo; }, x.solo.load()); return;
      case StripParam::SendLevel: if ((size_t)m.index < s->sends.size() && !s->sends[(size_t)m.index].mute) put(*s, [&](Strip& k) { return (size_t)m.index < k.sends.size() ? &k.sends[(size_t)m.index].level : nullptr; }, x.send[m.index].load()); return;
      default: return;
    }
    if (m.kind != Mapping::Plugin) return;
    auto in = d->instOf(m.strip, m.slot); if (!in || !keepable(m, in->id)) return;
    if (m.slot == -1 && !s->aliasOf.empty()) s = findStrip(to, s->aliasOf);
    if (!s) return;
    auto slotOf = [&](Strip& k) { Slot* sl = m.slot == -1 ? &k.instrument : m.slot >= 100 ? (size_t)(m.slot - 100) < k.midiFx.size() ? &k.midiFx[(size_t)m.slot - 100] : nullptr : m.slot >= 0 && (size_t)m.slot < k.audioFx.size() ? &k.audioFx[(size_t)m.slot] : nullptr; return sl && sl->id == in->id ? sl : nullptr; };
    Slot* sl = slotOf(*s); if (!sl) return;
    if (m.paramId == kBypass) { put(*s, [&](Strip& k) { auto* y = slotOf(k); return y ? &y->bypass : nullptr; }, in->bypass.load()); return; }
    if (auto h = in->home.find(m.paramId); h != in->home.end()) { if (!into) h->second = in->p->getParam(m.paramId); return; }   // hosted plug-ins keep all of it in their state
    ParamInfo pi{}; if (Impl::info(*in->p, m.paramId, pi)) if (const float v = in->p->getParam(m.paramId); sl->params.count(m.paramId) ? sl->params[m.paramId] != v : v != pi.def) put(*s, [&](Strip& k) { auto* y = slotOf(k); return y ? &y->params.try_emplace(m.paramId, pi.def).first->second : nullptr; }, v);
  };
  std::function<void(Node&)> walk = [&](Node& n) { for (auto& [_, v] : n.mappings) for (auto& m : v) keep(m); for (auto& c : n.children) walk(*c); };
  if (d->set.onPatch == OnPatch::Keep) walk(*d->doc->root);   // every patch that was changed
  else { const auto p = d->path(); if (!p.empty()) for (auto& c : effectiveLayout(p).controls) if (auto* v = effectiveMappings(p, c.uid)) for (auto& m : *v) keep(m); }
  changed();   // the engine takes them as asked for: nothing moves
}
void LiveEngine::saveControls() {
  const auto p = d->path(); if (p.empty()) return;
  for (auto& sc : effectiveLayout(p).controls) {
    Node* at = nullptr; if (!effectiveMappings(p, sc.uid, &at) || !at) continue;
    for (auto& m : at->mappings[sc.uid]) {
      if (m.kind == Mapping::DoAction || m.kind == Mapping::AllStrips || noSuchSend(m)) continue;
      GMap x; x.m = m; auto st = d->states.find(m.strip); if (st == d->states.end()) continue;
      x.st = st->second;
      if (m.kind == Mapping::Plugin) { x.i = d->instOf(m.strip, m.slot); ParamInfo pi{}; if (!x.i || (m.paramId != kBypass && !Impl::info(*x.i->p, m.paramId, pi))) continue; x.lo = pi.min; x.hi = pi.max; }
      m.saved = Impl::getNorm(x); m.hasSaved = true;
    }
  }
  changed();
}
void LiveEngine::perform(Action a, float v) { d->act(a, isToggle(a) && v > 0 ? -1 : v, nowNs()); }
void LiveEngine::learn(std::function<void(const Assignment&, const MidiIn&)> f) { d->learnFn = std::move(f); d->learning = (bool)d->learnFn; }

std::shared_ptr<Processor> LiveEngine::processor(const std::string& strip, int slot) const { auto i = d->instOf(strip, slot); return i ? i->p : nullptr; }
void LiveEngine::setStripGain(const std::string& u, float g) { if (auto i = d->states.find(u); i != d->states.end()) i->second->gain = std::max(0.f, g); }
void LiveEngine::setStripPan(const std::string& u, float p) { if (auto i = d->states.find(u); i != d->states.end()) i->second->pan = std::clamp(p, -1.f, 1.f); }
float LiveEngine::stripGain(const std::string& u) const { auto i = d->states.find(u); return i == d->states.end() ? 1.f : i->second->gain.load(); }
float LiveEngine::stripPan(const std::string& u) const { auto i = d->states.find(u); return i == d->states.end() ? 0.f : i->second->pan.load(); }
int LiveEngine::fileMissing(const std::string& u, int slot) const { auto i = d->instOf(u, slot); return i ? i->noFile : 0; }
bool LiveEngine::feedbackMuted(const std::string& u) const { auto i = d->states.find(u); return i != d->states.end() && i->second->feedback; }
void LiveEngine::stripMeter(const std::string& u, float p[2]) const {
  auto i = d->states.find(u); const bool m = d->graph && i != d->states.end() && d->graph->master == i->second;
  for (int c = 0; c < 2; ++c) p[c] = i == d->states.end() ? 0.f : m ? d->masterPeak[c].load() : i->second->peak[c].load();
}
bool LiveEngine::midiActive(const std::string& device, int channel) const {
  const int port = device.empty() ? -1 : d->ports.id(device); const int64_t since = nowNs() - 150000000;
  for (int p = 0; p < kPorts; ++p) if (port < 0 || p == port) for (int c = 0; c < 16; ++c) if ((!channel || c == channel - 1) && d->heard[p][c].load(std::memory_order_relaxed) > since) return true;
  return false;
}
std::vector<int> LiveEngine::heldNotes(const std::string& k) const {
  int a = -1, b = -1; if (!k.empty()) { b = d->ports.id(k); a = b; if (auto* c = d->find(k)) a = c->port; }
  std::vector<int> v;
  for (int n = 0; n < 128; ++n) for (int p = 0; p < kPorts; ++p) if ((a < 0 || p == a || p == b) && d->keys[p][n]) { v.push_back(n); break; }
  return v;
}

double LiveEngine::tempo() const { return d->bpm; }
void LiveEngine::setTempo(double b) { if (std::isfinite(b)) d->bpm = std::clamp(b, 20.0, 400.0); }
bool LiveEngine::playing() const { const int c = d->cmd; return c ? c != 2 : d->playingA.load(); }
double LiveEngine::beats() const { return d->beatsA; }
bool LiveEngine::metronomeOn() const { return d->metroOn; }
bool LiveEngine::masterMute() const { return d->muted; }
bool LiveEngine::recording() const { return d->recOn; }
std::string LiveEngine::recordFile() const { return d->recPath; }
std::string LiveEngine::lastError() const { return d->err; }
bool LiveEngine::compareOn() const { return d->compare; }
float LiveEngine::cpu() const { return d->cpuA; }
void LiveEngine::masterMeter(float p[2]) const { for (int c = 0; c < 2; ++c) p[c] = d->masterPeak[c]; }
void LiveEngine::setMidiClockIn(bool on) { d->clockIn = on; }
void LiveEngine::setTuner(bool on, int input) { d->tunerInput = input; d->tunerA = on; if (!on) d->tunerBuf.clear(); }
std::string LiveEngine::tunedStrip() const {
  if (!d->graph) return {}; const int in = d->tunerInput; const auto& e = d->graph->e;
  if (in < 0) return d->graph->tuner < 0 ? std::string() : e[(size_t)d->graph->tuner].g->st->uid;
  for (auto& x : e) if (x.g->type == StripType::Audio && !x.tail && (x.g->input == in || (x.g->inStereo && x.g->input + 1 == in))) return x.g->st->uid;
  return {};
}
bool LiveEngine::tunerOn() const { return d->tunerA; }
TunerReading LiveEngine::tuner() const {
  TunerReading r; auto& b = d->tunerBuf; const size_t want = (size_t)(d->sr * 0.085);
  for (Pair p; d->tune.pop(p);) b.push_back(p.l);
  if (b.size() > want) b.erase(b.begin(), b.end() - (long)want);
  if (!d->tunerA || b.size() < want) return r;
  float peak = 0, conf = 0; for (float x : b) peak = std::max(peak, std::fabs(x));
  if (peak < 0.003f) return r;
  r.hz = dsp::detectPitchYin(b.data(), (int)b.size(), d->sr, &conf, 27.f, 1500.f);
  if (r.hz <= 0 || conf < 0.5f) return r;
  const double n = 69 + 12 * std::log2(r.hz / 440.0) - d->set.tuningCents / 100;
  r.valid = true; r.note = (int)std::lround(n); r.cents = (float)((n - r.note) * 100);
  return r;
}
PlaybackInfo LiveEngine::playback(const std::string& strip, int slot) const {
  PlaybackInfo r; auto i = d->instOf(strip, slot); auto* p = i ? dynamic_cast<PlaybackApi*>(i->p.get()) : nullptr;
  if (p) { r.file = p->filePath(); r.valid = !r.file.empty(); r.position = p->position(); r.length = p->length(); r.markers = p->markers(); r.bar = p->barSeconds(); }
  return r;
}

void LiveEngine::poll() {
  if (d->recLost && d->recTh.joinable()) { d->recTh.join(); d->recLost = false; d->err = "the disk is full or the drive is gone. What was recorded so far is kept"; }
  d->syncSettings();
  if (!d->offline && !(d->drv && d->drv->isRunning())) {   // no device: the clock, controls and MIDI go on without sound
    float a[512], b[512]; float* o[2] = {a, b};
    for (int left = (int)(d->sr / 30); left > 0; left -= 512) d->render(nullptr, 0, o, 2, std::min(left, 512));
  }
  for (Up u; d->up.pop(u);) {
    const MidiIn m{d->ports.name(u.port), u.st, u.d1, u.d2};
    if (u.kind == Up::Monitor) { if (onMidi) onMidi(m, u.used); }
    else if (u.kind == Up::Act) d->act(u.a, u.v, u.t);
    else if (u.kind == Up::Select) d->selectProgram(u.d1, u.bank);
    else if (auto f = std::exchange(d->learnFn, nullptr)) {
      Assignment a; a.device = m.port; a.channel = (u.st & 15) + 1; a.number = u.d1;
      switch (u.st & 0xF0) {
        case 0x90: a.type = Assignment::Note; a.mode = Assignment::Momentary; break;
        case 0xB0: a.type = Assignment::Cc; break;
        case 0xC0: a.type = Assignment::Program; a.mode = Assignment::Single; break;
        case 0xE0: a.type = Assignment::PitchBend; a.number = 0; break;
        default: a.type = Assignment::Aftertouch; a.number = 0;
      }
      f(a, m);
    }
  }
  if (!d->pend.empty() && d->sounding == 0) { bool idle = true; for (auto& p : d->keys) for (auto& k : p) idle &= k == 0; if (idle) d->select(std::string(d->pend), true); }
  if (!d->direct) d->drainOut(midiOut);
  if (d->graph) {
    if (std::any_of(d->graph->e.begin(), d->graph->e.end(), [](auto& e) { return e.tail && e.g->st->finished; })) d->build(false);
    std::vector<std::pair<std::string, float>> moved;   // the callbacks may edit the concert
    for (auto& c : d->graph->controls) {
      const float v = d->value(c); if (std::fabs(v - c.st->reported) < 1e-4f) continue;
      c.st->reported = v; moved.push_back({c.st->uid, v});
      if (c.feedback < 0 || c.st->fromHw) continue;
      const Assignment& h = c.hw; const uint8_t ch = (uint8_t)std::max(0, h.channel - 1), v7 = (uint8_t)std::lround(v * 127); const int b14 = (int)std::lround(v * 16383);
      uint8_t b[3] = {0, (uint8_t)h.number, v7}; size_t n = 3;
      if (h.type == Assignment::Cc) b[0] = 0xB0 | ch; else if (h.type == Assignment::Note) b[0] = 0x90 | ch;
      else if (h.type == Assignment::PitchBend) { b[0] = 0xE0 | ch; b[1] = b14 & 127; b[2] = (uint8_t)(b14 >> 7); } else if (h.type == Assignment::Aftertouch) { b[0] = 0xD0 | ch; b[1] = v7; n = 2; } else continue;
      if (midiOut) midiOut(d->outs.name(c.feedback), b, n);
    }
    if (onControl) for (auto& [u, v] : moved) onControl({u, v});
  }
  if (!d->prefetch.empty() && d->doc) {   // one strip per call, so that the window stays alive
    const std::string u = d->prefetch.back(); d->prefetch.pop_back(); if (auto* s = findStrip(*d->doc->root, u)) d->ensure(*s);
  }
  d->collect();
}

}  // namespace osg
