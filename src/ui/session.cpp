#include "session.h"
#include "look.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QStandardPaths>
#include <functional>
#include "audio/vst3_processor.h"
#include "audio/plugin_scanner.h"
#include "format/concert_file.h"
#include "library.h"
#include "live/midi_file.h"

namespace osg::ui {

QStringList audioFiles(const QMimeData* m) {
  static const QStringList kinds{"wav", "aif", "aiff", "flac", "mp3", "ogg"}; QStringList out;
  for (auto& u : m->urls()) if (const QFileInfo f(u.toLocalFile()); u.isLocalFile() && f.isFile() && kinds.contains(f.suffix().toLower())) out << f.absoluteFilePath();
  return out;
}
QString dataDir(const QString& sub) {
  const QString d = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + (sub.isEmpty() ? "" : "/" + sub);
  QDir().mkpath(d);
  return d;
}
bool Session::headless() { return QGuiApplication::platformName() == "offscreen" || qEnvironmentVariableIsSet("OPENSTAGE_NULL_AUDIO"); }

Session::Session(QObject* parent) : QObject(parent) {
  clock_.start();
  loadSettings();
  engine.onPatchChanged = [this](const std::string& uid) {
    if (node_ != uid && node().kind == Node::Patch) { node_ = uid; if (focus_ == OnStrip && !strip()) focus_ = OnNode; emit selectionChanged(); }
    sendFiles();
    emit liveChanged();
  };
  engine.onMidi = [this](const MidiIn& m, bool used) {
    if (m.status < 0xf8) lastMidi = now();
    midiLog.push_back({now(), m, used}); ++midiTotal;
    if (midiLog.size() > 5000) midiLog.pop_front();
  };
  sender_.setSingleShot(true); sender_.setTimerType(Qt::PreciseTimer); connect(&sender_, &QTimer::timeout, this, &Session::sendDue);
  engine.onUiAction = [this](Action a, float v) { emit uiAction(int(a), v); };
  engine.midiOut = [this](const std::string& port, const uint8_t* d, size_t n) { if (midi_) midi_->send("out:" + port, d, n, 0); };
  connect(this, &Session::changed, this, [this] { channelsLook_ = true; });
  connect(&tick_, &QTimer::timeout, this, [this] { engine.poll(); watchAudio(); if (engine.takeMoved() && !moved_) { moved_ = true; emit fileChanged(); } emit tick(); });
  tick_.start(33);
  connect(&auto_, &QTimer::timeout, this, [this] { if (!onStage) autosave(); });
  auto_.start(60000);
  connect(&tram::PluginScanner::instance(), &tram::PluginScanner::finished, this, [this] { engine.pluginsFound(); engine.takeMoved(); emit changed(); });
  adopt(newConcert(), true);
}
Session::~Session() {
  dropSending(); if (midi_) midi_->setInputCallback({}); engine.letGo(); engine.setMidiOutDirect(nullptr);
  midi_.reset();
  engine.closeAudio();
  engine.setConcert(nullptr);
}

// ---------------------------------------------------------------- files
void Session::adopt(std::unique_ptr<ConcertDoc> d, bool asSaved) {
  dropSending(); entered_.clear(); placed_.clear(); engine.setConcert(nullptr);
  doc_ = std::move(d);
  undo_.clear(); redo_.clear(); savedDepth_ = asSaved ? 0 : -1; engine.takeMoved(); moved_ = false;
  controls_.clear(); strip_.clear(); focus_ = OnNode;
  engine.setConcert(doc_.get()); engine.takeMoved();   // what plug-ins say while they are loaded is no change
  const auto ps = patches(root());
  node_ = ps.empty() ? root().uid : ps[0]->uid;
  if (!ps.empty()) engine.selectPatch(node_, true);
  std::function<void(Node&)> rest = [&](Node& n) { for (auto& c : n.layout.controls) if (c.type == ControlType::PitchWheel) engine.setControl(c.uid, .5f); for (auto& k : n.children) rest(*k); }; rest(root());   // a bend wheel rests in the middle
  emit fileChanged(); emit changed(); emit selectionChanged(); emit liveChanged();
}
void Session::create(const QString& name) { if (!autosaved_.isEmpty()) discardRecovery(); adopt(makeTemplate(name), true); }
bool Session::open(const QString& p, QString* error) {
  std::string err;
  auto d = readConcert(p.toStdString(), &err);
  if (!d || !d->root) { if (error) *error = err.empty() ? tr("The concert could not be read.") : q(err); return false; }
  d->path = p.toStdString();
  if (!autosaved_.isEmpty()) discardRecovery();
  adopt(std::move(d), true); addRecent(p);
  return true;
}
bool Session::save(const QString& to, QString* error) {
  QString p = to.isEmpty() ? path() : to;
  if (p.isEmpty()) { if (error) *error = tr("The concert has no file yet."); return false; }
  if (!p.endsWith(".concert")) p += ".concert";
  captureAll();
  if (p != path() || root().name == "Untitled Concert") root().name = QFileInfo(p).completeBaseName().toStdString();
  std::string err;
  if (!writeConcert(*doc_, p.toStdString(), &err, &placed_)) { if (error) *error = err.empty() ? tr("The concert could not be written.") : q(err); return false; }
  doc_->path = p.toStdString(); savedDepth_ = int(undo_.size()); engine.takeMoved(); moved_ = false;
  if (!undo_.empty()) undo_.back().key.clear();         // later edits start a new step
  addRecent(p); if (!autosaved_.isEmpty()) discardRecovery();
  emit fileChanged(); emit tweaked();
  return true;
}
QString Session::title() const { return path().isEmpty() ? q(doc_->root->name) : QFileInfo(path()).completeBaseName(); }
QStringList Session::recent() const {
  QStringList out;
  for (auto& f : QSettings().value("recent").toStringList()) if (QFileInfo::exists(f)) out << f;
  return out;
}
void Session::addRecent(const QString& p) {
  const QString full = QFileInfo(p).absoluteFilePath();
  auto r = recent(); r.removeAll(full); r.prepend(full);
  QSettings().setValue("recent", QStringList(r.mid(0, 12)));
}
// Each run writes to a file of its own: a concert kept from an earlier run stays until it is brought back or thrown away.
static QString kept(int i) { return dataDir("autosave") + (i ? QString("/session-%1.concert").arg(i) : QString("/session.concert")); }
static QString keptKey(const QString& file) { return "autosave/" + QFileInfo(file).completeBaseName(); }
QString Session::assignHardware(const QString& id, const Assignment& a) {
  QString also; for (auto& c : layout().controls) if (q(c.uid) != id && a.type != Assignment::Note && c.hw.type == a.type && c.hw.number == a.number && c.hw.channel == a.channel && c.hw.device == a.device) also = q(c.name);
  edit(tr("Learn hardware"), [&] { if (auto* c = control(id)) { const auto old = c->hw; c->hw = a; c->hw.thruAuto = old.thruAuto; c->hw.feedbackPort = old.feedbackPort; if (c->type == ControlType::Keyboard) { c->hw.type = Assignment::Note; c->hw.number = 0; } } });
  return also;
}
void Session::autosave() {
  if (!dirty()) return;
  captureStates(); auto copy = cloneDoc(*doc_); engine.keepValues({}, copy->root.get());   // the open concert keeps the values that patches return to
  QString to = autosaved_; for (int i = 0; to.isEmpty(); ++i) if (!QFileInfo::exists(kept(i))) to = kept(i);
  std::string err;
  if (writeConcert(*copy, to.toStdString(), &err, &placed_, true)) { QSettings().setValue(keptKey(to), path()); autosaved_ = to; }
}
std::optional<Session::Recovery> Session::recoverable() const {
  if (!autosaved_.isEmpty()) return {};
  for (auto& f : QDir(dataDir("autosave")).entryInfoList({"session*.concert"}, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time)) {
    QSettings s; return Recovery{f.filePath(), s.value(keptKey(f.filePath()), s.value("autosave/original")).toString()};
  }
  return {};
}
bool Session::recover(QString* error) {
  const auto r = recoverable();
  std::string err;
  auto d = r ? readConcert(r->file.toStdString(), &err, true) : nullptr;
  if (!d || !d->root) { if (error) *error = q(err); return false; }
  d->path = r->original.toStdString();
  adopt(std::move(d), false); autosaved_ = r->file;
  return true;
}
void Session::discardRecovery() {   // this run's own file, else the one that recoverable() offers
  const auto r = recoverable(); const QFileInfo f(r ? r->file : autosaved_);
  if (!r && autosaved_.isEmpty()) return;
  if (f.isDir()) QDir(f.filePath()).removeRecursively(); else if (f.exists()) QFile::remove(f.filePath());
  QSettings().remove(keptKey(f.filePath())); autosaved_.clear();
}

// ---------------------------------------------------------------- undo
static size_t bytesOf(const Node& n) {
  size_t b = 2000 + n.rawPlist.size() + n.layout.raw.size() + n.layout.controls.size() * 500;
  for (auto& s : n.strips) { b += 1000 + s->rawCst.size() + s->rawPlist.size() + s->instrument.state.size(); for (auto& f : s->audioFx) b += 200 + f.state.size(); }
  for (auto& [_, v] : n.mappings) for (auto& m : v) b += 200 + m.raw.size();
  for (auto& c : n.children) b += bytesOf(*c);
  return b;
}
void Session::edit(const QString& name, const std::function<void()>& change, const QString& key) {
  const bool merge = !key.isEmpty() && !undo_.empty() && undo_.back().key == key && int(undo_.size()) != savedDepth_ &&
                     (key.startsWith('#') || now() - lastEdit_ < 1200);
  if (!merge) {
    if (savedDepth_ > int(undo_.size())) savedDepth_ = -1;     // the saved state was ahead and is gone
    undo_.push_back({name, key, cloneDoc(*doc_), bytesOf(root())});
    size_t total = 0; for (auto& i : undo_) total += i.size;
    while (undo_.size() > 1 && (undo_.size() > 200 || total > (size_t(400) << 20))) { total -= undo_.front().size; undo_.erase(undo_.begin()); --savedDepth_; if (savedDepth_ < 0) savedDepth_ = -1; }
  }
  redo_.clear(); lastEdit_ = now();
  change();
  afterChange(key.isEmpty());
}
void Session::step(bool back) {
  auto &from = back ? undo_ : redo_, &to = back ? redo_ : undo_;
  if (from.empty()) return;
  captureStates();   // sounds set in the windows of plug-ins are no steps: they stay
  Item i = std::move(from.back()); from.pop_back();
  std::swap(*doc_, *i.doc); std::swap(doc_->path, i.doc->path);
  i.key.clear(); to.push_back(std::move(i));
  afterChange(true); emit selectionChanged(); emit liveChanged();
}
void Session::undo() { step(true); }
void Session::redo() { step(false); }
void Session::checkSelection() {
  if (pathTo(root(), node_).empty()) {
    const auto live = engine.currentPatch(); const auto ps = patches(root());
    node_ = !pathTo(root(), live).empty() ? live : ps.empty() ? root().uid : ps[0]->uid;
    if (!ps.empty() && node_ != live && node().kind == Node::Patch) engine.selectPatch(node_, true);
  }
  if (focus_ == OnStrip && !strip()) { strip_.clear(); focus_ = OnNode; }
  QStringList keep; for (auto& c : controls_) if (control(c)) keep << c;
  controls_ = keep; if (focus_ == OnControl && controls_.isEmpty()) focus_ = OnNode;
}
void Session::afterChange(bool structure) {
  if (structure) checkSelection();
  engine.changed();
  if (structure) emit changed(); else emit tweaked();
  emit fileChanged();
}

// ---------------------------------------------------------------- selection
Node& Session::node() { auto p = pathTo(root(), node_); return p.empty() ? root() : *p.back(); }
std::vector<Node*> Session::nodePath() { auto p = pathTo(root(), node_); return p.empty() ? std::vector<Node*>{&root()} : p; }
std::vector<Node*> Session::livePath() { auto p = pathTo(root(), engine.currentPatch()); return p.empty() ? nodePath() : p; }
void Session::selectNode(const std::string& uid) {
  auto p = pathTo(root(), uid);
  if (p.empty()) return;
  node_ = uid; focus_ = OnNode; strip_.clear();
  if (p.back()->kind == Node::Patch && engine.currentPatch() != uid) { engine.selectPatch(uid, true); emit liveChanged(); }
  emit selectionChanged();
}
void Session::selectNodes(const QStringList& n) { if (nodes_ == n) return; nodes_ = n; emit nodesChanged(); }
std::vector<Node*> Session::alsoSelected() {
  std::vector<Node*> v; if (!nodes_.contains(q(node_)) || node().kind == Node::Concert) return v;
  for (auto& i : nodes_) if (auto p = pathTo(root(), i.toStdString()); p.size() > 1 && p.back()->uid != node_) v.push_back(p.back());
  return v;
}
int Session::channelsUsed(bool out) {
  int most = 0; std::function<void(Node&)> walk = [&](Node& n) {
    for (auto& s : n.strips) {
      if (out && s->type != StripType::Master && !s->outputIsBus && s->output >= 0) most = std::max(most, s->output + (s->outputStereo || s->type == StripType::Output ? 2 : 1));
      if (!out && (s->type == StripType::Audio || s->type == StripType::External) && s->input >= 0) most = std::max(most, s->input + (s->inputStereo ? 2 : 1));
    }
    for (auto& c : n.children) walk(*c);
  };
  walk(root()); if (out) most = std::max(most, doc().metronome.output + 2); return std::min(most, 64);
}
void Session::selectStrip(const std::string& uid) { if (strip_ == uid && focus_ == OnStrip) return; strip_ = uid; focus_ = uid.empty() ? OnNode : OnStrip; emit selectionChanged(); }
void Session::selectControls(const QStringList& c) {
  if (controls_ == c && (focus_ == OnControl) == !c.isEmpty()) return;
  controls_ = c; if (!c.isEmpty()) focus_ = OnControl; else if (focus_ == OnControl) focus_ = OnNode;
  emit selectionChanged();
}
Node* Session::layoutOwner() { auto p = nodePath(); for (auto i = p.rbegin(); i != p.rend(); ++i) if ((*i)->hasLayout) return *i; return &root(); }
ScreenControl* Session::control(const QString& uid) { for (auto& c : layout().controls) if (c.uid == uid.toStdString()) return &c; return nullptr; }

// ---------------------------------------------------------------- strips
Node* Session::ownerOf(const std::string& uid) {
  std::function<Node*(Node&)> f = [&](Node& n) -> Node* {
    for (auto& s : n.strips) if (s->uid == uid) return &n;
    for (auto& c : n.children) if (auto* r = f(*c)) return r;
    return nullptr;
  };
  return f(root());
}
Slot* Session::slot(const std::string& uid, int i) {
  Strip* s = findStrip(root(), uid);
  if (!s) return nullptr;
  if (i < 0) return &s->instrument;
  auto& v = i >= 100 ? s->midiFx : s->audioFx; i %= 100;
  return i < int(v.size()) ? &v[i] : nullptr;
}
static void eachMapping(Node& n, const std::function<void(Mapping&)>& fn) {
  for (auto& [_, v] : n.mappings) for (auto& m : v) if (m.kind == Mapping::Plugin) fn(m);
  for (auto& c : n.children) eachMapping(*c, fn);
}
void Session::shiftSlots(const std::string& strip, int from, int by, int gone) {
  eachMapping(root(), [&](Mapping& m) {
    if (m.strip != strip || m.slot < from || m.slot / 100 != from / 100) return;
    if (m.slot == gone) m.strip.clear(); else m.slot += by;
    m.raw.clear();
  });
}
void Session::moveSlot(const std::string& from, int slotNo, const std::string& to, int at, bool copy) {
  if (!slot(from, slotNo) || (from == to && slotNo == at) || at < -1) return;
  captureStates();
  edit(copy ? tr("Copy a plug-in") : tr("Move a plug-in"), [&] {
    Strip *a = findStrip(root(), from), *b = findStrip(root(), to); if (!a || !b) return;
    const Slot s = *slot(from, slotNo); const std::string mark = "#moving";
    if (!copy) {
      eachMapping(root(), [&](Mapping& m) { if (m.strip == from && m.slot == slotNo) m.strip = mark; });
      if (slotNo < 0) a->instrument = {}; else { auto& v = slotNo >= 100 ? a->midiFx : a->audioFx; v.erase(v.begin() + slotNo % 100); shiftSlots(from, slotNo, -1); }
    }
    int where = at;
    if (at < 0) b->instrument = s;
    else { auto& v = at >= 100 ? b->midiFx : b->audioFx; const int i = std::clamp(at % 100, 0, int(v.size())); where = at / 100 * 100 + i; shiftSlots(to, where, 1); v.insert(v.begin() + i, s); }
    eachMapping(root(), [&](Mapping& m) { if (m.strip == mark) { m.strip = to; m.slot = where; m.raw.clear(); } });
  });
}
void Session::setParam(const std::string& uid, int i, int param, float v) {
  if (!slot(uid, i)) return;
  if (auto p = engine.processor(uid, i)) { if (auto* own = dynamic_cast<EditedAware*>(p.get()); own && own->ownsState()) slot(uid, i)->params.try_emplace(param, p->getParam(param)); /* for undo */ p->setParam(param, v); engine.settled(uid, i, param, v); }
  edit(tr("Change %1").arg(q(slot(uid, i)->name)), [&] { slot(uid, i)->params[param] = v; }, QString("param:%1:%2:%3").arg(q(uid)).arg(i).arg(param));
  Mapping m; m.kind = Mapping::Plugin; m.strip = uid; m.slot = i; m.paramId = param; emit touched(m);
}
void Session::setGroupParam(const std::string& uid, int at, int param, float v) {
  const Slot* me = slot(uid, at); auto p = engine.processor(uid, at); if (!me || !p) return; const std::string id = me->id;
  int group = -1; for (int i = 0; i < p->paramCount(); ++i) if (const auto k = p->paramInfo(i); std::string_view(k.name) == "Group") group = k.id;
  const float mine = group < 0 ? 0 : p->getParam(group); std::vector<std::pair<std::string, int>> all;
  std::function<void(Node&)> walk = [&](Node& n) { for (auto& s : n.strips) { auto look = [&](const Slot& k, int i) { if (const auto g = k.params.find(group); k.id == id && g != k.params.end() && g->second == mine) all.push_back({s->uid, i}); }; look(s->instrument, -1); for (int i = 0; i < int(s->audioFx.size()); ++i) look(s->audioFx[i], i); } for (auto& c : n.children) walk(*c); };
  if (mine > 0 && param != group) walk(root());
  if (all.size() < 2) return setParam(uid, at, param, v);
  for (auto& [u, i] : all) if (auto x = engine.processor(u, i)) x->setParam(param, v);
  edit(tr("Change the group"), [&] { for (auto& [u, i] : all) slot(u, i)->params[param] = v; }, QString("group:%1:%2").arg(q(id)).arg(param));
  Mapping m; m.kind = Mapping::Plugin; m.strip = uid; m.slot = at; m.paramId = param; emit touched(m);
}
void Session::setGain(const std::string& uid, float g) {
  engine.setStripGain(uid, g);
  edit(tr("Change level"), [&] { if (auto* s = findStrip(root(), uid)) s->gain = g; }, "gain:" + q(uid));
  Mapping m; m.strip = uid; emit touched(m);
}
void Session::setPan(const std::string& uid, float v) {
  engine.setStripPan(uid, v);
  edit(tr("Change pan"), [&] { if (auto* s = findStrip(root(), uid)) s->pan = v; }, "pan:" + q(uid));
  Mapping m; m.strip = uid; m.param = StripParam::Pan; emit touched(m);
}
void Session::setMaster(float g) { for (auto& s : root().strips) if (s->type == StripType::Master) return setGain(s->uid, g); }
float Session::master() { for (auto& s : root().strips) if (s->type == StripType::Master) return s->gain; return 1; }

QString Session::mappingName(const Mapping& m) {
  if (m.kind == Mapping::DoAction && m.action == Action::None && m.paramId > 0) return tr("Unknown action %1").arg(m.paramId);
  if (m.kind == Mapping::DoAction) return m.action == Action::None ? tr("Not mapped") : actionName(m.action);
  if (m.kind == Mapping::AllStrips) return tr("All strips") + " / " + paramName(m.param);
  const Strip* s = findStrip(root(), m.strip);
  if (s && m.kind == Mapping::Plugin && m.paramId == -1) return q(s->name) + " / " + tr("Bypass");
  if (!s) return m.strip.empty() ? tr("Not mapped") : tr("Missing strip");
  if (m.kind == Mapping::Strip)
    return q(s->name) + " / " + paramName(m.param) + (m.param == StripParam::SendLevel ? " " + QString::number(m.index + 1) : m.param == StripParam::MidiCc ? " " + QString::number(m.index) : "");
  const Slot* sl = slot(m.strip, m.slot);
  QString param = tr("Parameter %1").arg(m.paramId);
  if (auto p = engine.processor(m.strip, m.slot)) for (int i = 0; i < p->paramCount(); ++i) if (auto pi = p->paramInfo(i); pi.id == m.paramId) param = QString::fromUtf8(pi.name);
  return q(s->name) + " / " + (sl ? q(sl->name) : tr("Missing plug-in")) + " / " + param;
}
void Session::newState(const std::string& uid, int at, Bytes b) {
  Slot* s = slot(uid, at); if (!s || b.empty() || s->state == b) return;
  const Bytes was = s->state; const std::string id = s->id;
  for (auto* steps : {&undo_, &redo_}) for (auto& step : *steps) {
    Strip* x = findStrip(*step.doc->root, uid); if (!x) continue;
    std::vector<std::pair<int, Slot*>> v; auto look = [&](Slot& k, int n) { if (k.id == id && k.state == was) v.push_back({n, &k}); };
    look(x->instrument, -1); for (int i = 0; i < int(x->audioFx.size()); ++i) look(x->audioFx[i], i); for (int i = 0; i < int(x->midiFx.size()); ++i) look(x->midiFx[i], 100 + i);
    auto same = std::find_if(v.begin(), v.end(), [&](auto& p) { return p.first == at; });
    if (same != v.end()) same->second->state = b; else if (v.size() == 1) v[0].second->state = b;   // it had another place then
  }
  engine.captured(uid, at, b); s->state = std::move(b);
}
void Session::captureStates() {
  std::function<void(Node&)> walk = [&](Node& n) {
    for (auto& s : n.strips) {
      std::vector<int> ids{-1};
      for (int i = 0; i < int(s->audioFx.size()); ++i) ids.push_back(i);
      for (int i = 0; i < int(s->midiFx.size()); ++i) ids.push_back(100 + i);
      for (int i : ids) {
        Slot* sl = slot(s->uid, i);
        if (!sl) continue;
        auto p = engine.processor(s->uid, i); auto* own = dynamic_cast<EditedAware*>(p.get());
        if (!own || !own->ownsState()) continue;
        if (const size_t need = p->saveState(nullptr, 0)) { Bytes b(need); b.resize(p->saveState(b.data(), b.size())); newState(s->uid, i, std::move(b)); }
        if (!sl->params.empty()) {
          for (auto& [id, v] : sl->params) {
            const float was = std::exchange(v, p->getParam(id)); if (v == was) continue;   // the steps of undo that held the same go along
            for (auto* steps : {&undo_, &redo_}) for (auto& step : *steps) if (auto* x = findStrip(*step.doc->root, s->uid)) {
              Slot* k = i < 0 ? &x->instrument : i >= 100 ? (size_t(i - 100) < x->midiFx.size() ? &x->midiFx[size_t(i - 100)] : nullptr) : size_t(i) < x->audioFx.size() ? &x->audioFx[size_t(i)] : nullptr;
              if (k && k->id == sl->id) if (auto o = k->params.find(id); o != k->params.end() && o->second == was) o->second = v; }
          }
          engine.captured(s->uid, i, sl->params); }   // else they would undo what was set in its own window
      }
    }
    for (auto& c : n.children) walk(*c);
  };
  walk(root());
}

// ---------------------------------------------------------------- device
static QStringList listed(sonora::IAudioDriver* d) { std::unique_ptr<sonora::IAudioDriver> own; if (!d) d = (own = sonora::DriverRegistry::create(Session::headless() ? "null" : "rtaudio")).get(); QStringList v; if (d) for (auto& i : d->listDevices()) v << q(i.id); return v; }
bool Session::waits(int k) const { auto* d = engine.driver(); return d && !wanted_[k].id.isEmpty() && q(d->device(k == 1).id) != wanted_[k].id && (k == 0 || askedIn_ > 0); }
QStringList Session::away() { QStringList v; if (waits(0) || waits(1)) { const auto here = listed(engine.driver()); for (int k = 0; k < 2; ++k) if (waits(k) && !here.contains(wanted_[k].id)) v << wanted_[k].id; } return v; }
QString Session::audioNote() {
  auto* d = engine.driver(); if (!d || !d->isRunning()) return {};
  if (waits(0)) return tr("%1 is gone, the sound now comes from %2. It returns when the device does; to stay here, choose Apply in Settings, Audio.").arg(wanted_[0].name, q(d->device(false).name));
  return waits(1) && channelsUsed(false) > 0 ? tr("The audio input %1 is not connected.").arg(wanted_[1].name) : QString();
}
bool Session::openAudio(QString* error) { home_[0] = home_[1] = {}; return reopenAudio(error); }
bool Session::reopenAudio(QString* error) {
  QSettings s; sonora::AudioDeviceConfig c;
  c.inputId = s.value("audio/input").toString().toStdString(); c.outputId = s.value("audio/output").toString().toStdString();
  c.sampleRate = s.value("audio/rate", 48000).toInt(); c.bufferSize = s.value("audio/buffer", 128).toInt();
  c.inChannels = askedIn_ = std::max(s.value("audio/inputs", 2).toInt(), channelsUsed(false)); c.outChannels = askedOut_ = std::max(s.value("audio/outputs", 2).toInt(), channelsUsed(true));
  std::string err; audioWanted_ = true; c.exclusive = !c.outputId.empty();
  QStringList here; if (!home_[0].id.isEmpty() || !home_[1].id.isEmpty()) { engine.closeAudio(); here = listed(nullptr); }   // closed first: a device in use counts as listed
  for (int k = 0; k < 2; ++k) {
    auto& id = k ? c.inputId : c.outputId; const QString name = s.value(k ? "audio/inputName" : "audio/outputName").toString();
    wanted_[k] = id.empty() ? home_[k] : Device{q(id), name.isEmpty() ? q(id) : name}; if (id.empty() && here.contains(home_[k].id)) id = home_[k].id.toStdString();
  }
  const bool ok = engine.openAudio(headless() ? "null" : "rtaudio", c, &err);
  if (!ok && error) *error = err.empty() ? tr("The audio device could not be opened.") : q(err);
  audioProblem_ = ok ? QString() : err.empty() ? tr("The audio device could not be opened.") : q(err); audioRetry_ = now() + 3000;
  absent_ = ok ? away() : QStringList(); deviceLook_ = now() + 3000;
  return ok;
}
void Session::watchAudio() {
  if (!audioWanted_) return;
  if (auto* d = engine.driver(); d && d->isRunning()) {   // a strip was sent to channels that are not open yet
    if (channelsLook_) { channelsLook_ = false; if (channelsUsed(true) > askedOut_ || channelsUsed(false) > askedIn_) reopenAudio(nullptr); }
    // Only one that was away and is back is opened: trying again and again would break up the sound. ponytail: asks on this thread, a worker if that shows
    if (now() >= deviceLook_ && (waits(0) || waits(1))) { deviceLook_ = now() + 3000; const auto before = absent_; absent_ = away(); if (std::any_of(before.begin(), before.end(), [&](auto& x) { return !absent_.contains(x); })) reopenAudio(nullptr); }
    return;
  }
  if (audioProblem_.isEmpty()) { auto* d = engine.driver();
    QSettings st; for (int k = 0; k < 2 && d; ++k) if (const auto x = d->device(k == 1); !x.id.empty() && !waits(k) && st.value(k ? "audio/input" : "audio/output").toString().isEmpty()) home_[k] = {q(x.id), q(x.name)};
    const auto e = d ? d->lastError() : std::string(); audioProblem_ = e.empty() ? tr("The audio device is gone.") : q(e); audioRetry_ = now() + 1000; }
  else if (now() >= audioRetry_) reopenAudio(nullptr);
}
// ---- to external instruments, besides what the engine plays
void Session::passSysEx(const std::string& port, const std::vector<uint8_t>& m) {
  if (!engine.midiOut) return; std::vector<std::string> done;
  for (auto* n : pathTo(root(), engine.currentPatch())) for (auto& s : n->strips) {
    if (s->type != StripType::External || s->filterSysEx || s->layerBypass || s->midiOut.empty() || std::find(done.begin(), done.end(), s->midiOut) != done.end()) continue;
    const auto* c = control(q(s->device)); if (const auto& from = c ? c->hw.device : s->device; !from.empty() && from != port) continue;
    engine.midiOut(s->midiOut, m.data(), m.size()); done.push_back(s->midiOut);
  }
}
static QByteArray midiContent(const std::string& file) { QFile f(q(file)); return f.open(QIODevice::ReadOnly) && f.size() <= (8 << 20) ? f.read(8 << 20) : QByteArray(); }   // empty: cannot be used
static QString contentKey(const QByteArray& b) { return QCryptographicHash::hash(b, QCryptographicHash::Sha256).toHex(); }
static QStringList allowedMidi() { return QSettings().value("midi/allowedFiles").toStringList(); }
static void allowMidi(const QString& key) { auto l = allowedMidi(); if (!l.contains(key)) QSettings().setValue("midi/allowedFiles", l << key); }
std::vector<Session::HeldMidi> Session::heldMidiFiles() {
  std::vector<HeldMidi> v; const auto ok = allowedMidi() + declined_;
  std::function<void(Node&)> walk = [&](Node& n) { for (auto& s : n.strips) if (s->type == StripType::External && !s->midiFile.empty()) if (const auto b = midiContent(s->midiFile); !b.isEmpty()) if (const auto k = contentKey(b); !ok.contains(k)) v.push_back({k, QFileInfo(q(s->midiFile)).fileName(), q(s->midiOut)}); for (auto& c : n.children) walk(*c); };
  walk(root()); return v;
}
void Session::answerMidiFiles(const QStringList& keys, bool send) {
  for (auto& k : keys) if (send) allowMidi(k); else declined_ << k;
  if (send) { entered_.clear(); sendFiles(); }
}
bool Session::sendMidiFile(const Strip& s, QString* error, bool chosen) {   // read once: what is checked is what is sent
  const auto file = midiContent(s.midiFile); std::vector<TimedMidi> v; const auto key = contentKey(file);
  if (file.isEmpty() || !parseMidiFile(reinterpret_cast<const uint8_t*>(file.constData()), size_t(file.size()), v)) { if (error) *error = tr("It cannot be read, or it is not a standard MIDI file of type 0 or 1."); return false; }
  if (chosen) allowMidi(key); else if (!allowedMidi().contains(key)) { if (!declined_.contains(key)) QTimer::singleShot(0, this, &Session::midiFilesHeld); return false; }
  if (s.midiOut.empty()) { if (error) *error = tr("The strip has no MIDI port."); return false; }
  size_t bytes = 0; for (auto& e : v) bytes += e.data.size();
  if (toSend_.size() + v.size() > 500000 || sendBytes_ + bytes > (16 << 20)) { if (error) *error = tr("Too much is waiting to be sent."); return false; }
  sendBytes_ += bytes; const double from = toSend_.empty() ? double(now()) : std::max(double(now()), toSend_.back().at); for (auto& e : v) toSend_.push_back({from + e.ms, s.midiOut, std::move(e.data)});
  sendDue(); return true;
}
void Session::sendDue() {
  while (!toSend_.empty() && toSend_.front().at <= double(now())) { const auto e = std::move(toSend_.front()); toSend_.pop_front(); sendBytes_ -= e.data.size(); if (engine.midiOut) engine.midiOut(e.port, e.data.data(), e.data.size()); }
  if (!toSend_.empty()) sender_.start(int(std::clamp(toSend_.front().at - double(now()), 1., 60000.)));
}
void Session::dropSending() {   // what was cut short may have left notes on
  sender_.stop(); std::vector<std::string> ports; for (auto& e : toSend_) if (std::find(ports.begin(), ports.end(), e.port) == ports.end()) ports.push_back(e.port);
  toSend_.clear(); sendBytes_ = 0; if (engine.midiOut) for (auto& p : ports) for (int c = 0; c < 16; ++c) { const uint8_t off[] = {uint8_t(0xb0 | c), 123, 0}; engine.midiOut(p, off, 3); }
}
void Session::sendFiles() {   // those of the patch each time, those of its set and the concert when they are entered
  const auto was = std::move(entered_); entered_.clear();
  for (auto* n : pathTo(root(), engine.currentPatch())) { entered_ << q(n->uid); if (n->kind == Node::Patch || !was.contains(q(n->uid))) for (auto& s : n->strips) if (s->type == StripType::External && !s->midiFile.empty()) sendMidiFile(*s); }
}
void Session::openMidi() {
  if (headless()) return;
  midi_ = sonora::DriverRegistry::createMidi("rtmidi");
  if (!midi_) return;
  midi_->setInputCallback([this](const std::string& id, const uint8_t* d, size_t n, int64_t) {
    if (!n || d[0] < 0x80) return;
    if (d[0] == 0xf0) { if (n <= (1 << 20) && d[n - 1] == 0xf7) QMetaObject::invokeMethod(this, [this, port = id.rfind("in:", 0) == 0 ? id.substr(3) : id, m = std::vector<uint8_t>(d, d + n)] { passSysEx(port, m); }, Qt::QueuedConnection); return; }
    engine.midi({id.rfind("in:", 0) == 0 ? id.substr(3) : id, d[0], n > 1 ? d[1] : uint8_t(0), n > 2 ? d[2] : uint8_t(0)});
  });
  engine.setMidiOutDirect([m = midi_.get()](const std::string& port, const uint8_t* d, size_t n) { m->send("out:" + port, d, n, 0); });   // notes do not wait for the window
  auto refresh = [this] {
    QStringList in, out; const auto off = QSettings().value("midi/disabled").toStringList();
    for (auto& p : midi_->listPorts()) {
      const QString name = q(p.name);
      if (name.contains("OpenStage")) continue;
      if (p.isInput) { in << name; if (off.contains(name)) midi_->closePort(p.id); else midi_->openInput(p.id); if (off.contains(name) && !off_.contains(name)) engine.release(p.name); }
      if (p.isOutput) { out << name; midi_->openOutput(p.id); if (!outputs_.contains(name)) engine.resendPrograms(p.name); }
    }
    for (auto& gone : inputs_) if (!in.contains(gone)) { midi_->closePort("in:" + gone.toStdString()); engine.release(gone.toStdString()); }
    for (auto& gone : outputs_) if (!out.contains(gone)) midi_->closePort("out:" + gone.toStdString());   // opened afresh when it is back
    inputs_ = in; outputs_ = out; off_ = off;
  };
  refresh();
  connect(&ports_, &QTimer::timeout, this, refresh);   // devices plugged in later
  ports_.start(4000);
}
QStringList Session::midiInputs() const { return inputs_; }
QString Session::slotProblem(const std::string& strip, int at) {
  auto* x = slot(strip, at); if (!x || x->id.rfind("vst3:", 0) != 0) return {};
  if (!tram::PluginScanner::instance().find(x->id.substr(5))) return tr("%1 is not installed on this computer. Its settings are kept.").arg(q(x->name));
  auto p = std::dynamic_pointer_cast<tram::Vst3Processor>(engine.processor(strip, at)); return p ? q(p->error()) : QString();
}
QString Session::missing(const QStringList& inputs) {
  const auto path = livePath(); QStringList dead, away, quiet, files, part; bool keys = false; std::vector<std::string> named;
  for (auto* n : path) for (auto& s : n->strips) {
    keys |= s->type == StripType::Instrument || s->type == StripType::External; named.push_back(s->device);
    auto look = [&](int i) { if (!slotProblem(s->uid, i).isEmpty()) dead << q(slot(s->uid, i)->name); if (const int no = engine.fileMissing(s->uid, i)) if (auto* x = slot(s->uid, i)) (no == 2 ? part : files) << QFileInfo(q(x->file)).fileName(); }; look(-1);
    for (int i = 0; i < int(s->audioFx.size()); ++i) look(i); for (int i = 0; i < int(s->midiFx.size()); ++i) look(100 + i);
  }
  const auto& screen = effectiveLayout(path).controls; for (auto& c : screen) named.push_back(c.hw.device);
  for (auto& d : named) if (!d.empty() && !inputs.contains(q(d)) && std::none_of(screen.begin(), screen.end(), [&](auto& c) { return c.uid == d; })) away << q(d);
  if (auto* d = engine.driver(); d && d->isRunning()) for (auto* n : path) for (auto& s : n->strips) {
    if (s->type != StripType::Master && !s->outputIsBus && s->output >= d->outputChannels()) quiet << tr("output %1").arg(s->output + 1);
    if ((s->type == StripType::Audio || s->type == StripType::External) && s->input >= d->inputChannels()) quiet << tr("input %1").arg(s->input + 1);
  }
  quiet.removeDuplicates(); dead.removeDuplicates(); away.removeDuplicates(); QStringList out;
  if (!dead.isEmpty()) out << tr("These plug-ins cannot play here: %1.").arg(dead.join(", "));
  files.removeDuplicates(); if (!files.isEmpty()) out << tr("These files are missing or cannot be played: %1.").arg(files.join(", "));
  part.removeDuplicates(); if (!part.isEmpty()) out << tr("Some samples of these instruments are missing, so some keys are silent: %1.").arg(part.join(", "));
  if (!quiet.isEmpty()) out << tr("The audio device does not have: %1.").arg(quiet.join(", "));
  if (QSettings().value("midi/warn", true).toBool()) { if (inputs.isEmpty() && keys) out << tr("No MIDI device is connected."); else if (!away.isEmpty()) out << tr("Not connected: %1.").arg(away.join(", ")); }
  return out.join(" ");
}
QStringList Session::midiOutputs() const { return outputs_; }
void Session::loadSettings() {
  QSettings s; auto& e = engine.settings(); e.programBase = counting().programs; e.reload = s.value("midi/reload", false).toBool(); engine.setMidiClockIn(s.value("midi/clockIn", true).toBool());
  e.onPatch = OnPatch(s.value("live/onPatch", int(OnPatch::Reset)).toInt()); if (e.onPatch == OnPatch::Setting) e.onPatch = OnPatch::Reset; e.hwMove = HwMove(s.value("live/hwMove", int(HwMove::Jump)).toInt());
  e.silencePreviousSec = s.value("live/silence", 8.0).toDouble(); e.tuningCents = s.value("live/tuning", 0.0).toDouble();
  e.countIn = s.value("record/countIn", false).toBool(); e.recordBits = s.value("record/bits", 24).toInt(); e.recordOut = std::clamp(s.value("record/output", 0).toInt(), 0, 31);
  e.recordDir = s.value("record/dir", QStandardPaths::writableLocation(QStandardPaths::MusicLocation) + "/OpenStage").toString().toStdString();
}
void Session::storeSettings() {
  QSettings s; auto& e = engine.settings();
  s.setValue("live/onPatch", int(e.onPatch)); s.setValue("live/hwMove", int(e.hwMove)); s.setValue("live/silence", e.silencePreviousSec); s.setValue("live/tuning", e.tuningCents);
  s.setValue("record/countIn", e.countIn); s.setValue("record/bits", e.recordBits); s.setValue("record/output", e.recordOut); s.setValue("record/dir", q(e.recordDir));
}

// ---------------------------------------------------------------- names
#define T(s) QCoreApplication::translate("osg::ui::Names", s)
QString actionName(Action a) {
  switch (a) {
    case Action::CurrentProgram: return T("Program number"); case Action::NextPatch: return T("Next patch"); case Action::PrevPatch: return T("Previous patch");
    case Action::Plus10: return T("Ten patches on"); case Action::Minus10: return T("Ten patches back"); case Action::NextSet: return T("Next set"); case Action::PrevSet: return T("Previous set");
    case Action::PatchName: return T("Patch name"); case Action::SetName: return T("Set name"); case Action::ConcertName: return T("Concert name"); case Action::PatchNotes: return T("Notes of the patch");
    case Action::Tuner: return T("Tuner"); case Action::MasterTuning: return T("Master tuning"); case Action::MasterMute: return T("Master mute"); case Action::TapTempo: return T("Tap tempo");
    case Action::Metronome: return T("Metronome"); case Action::BeatClock: return T("Beat clock"); case Action::BeatCount: return T("Beat count"); case Action::MidiDisplay: return T("Last MIDI message");
    case Action::Panic: return T("Panic"); case Action::CpuLoad: return T("Processor load"); case Action::Record: return T("Record"); case Action::PlayStop: return T("Play or stop");
    case Action::Play: return T("Play"); case Action::Stop: return T("Stop"); case Action::Continue: return T("Continue"); case Action::ComparePatch: return T("Compare with saved patch");
    case Action::CurrentTime: return T("Time of day"); case Action::SmartTab: return T("Smart control page"); case Action::LinkPeers: return T("Link: peers"); case Action::LinkQuantum: return T("Link: quantum");
    case Action::OctaveUp: return T("All strips octave up"); case Action::OctaveDown: return T("All strips octave down"); case Action::ShowPlugin: return T("Show plug-in window");
    case Action::ImagePage: return T("Page of the PDF"); case Action::NextPage: return T("Next page"); case Action::PrevPage: return T("Previous page"); case Action::Tempo: return T("Tempo"); default: return T("None");
  }
}
QString paramName(StripParam p) {
  switch (p) { case StripParam::Volume: return T("Volume"); case StripParam::Pan: return T("Pan"); case StripParam::Mute: return T("Mute"); case StripParam::Solo: return T("Solo");
    case StripParam::Expression: return T("Expression"); case StripParam::SendLevel: return T("Send"); case StripParam::Program: return T("Program"); default: return T("MIDI controller"); }
}
QString controlTypeName(ControlType t) {
  switch (t) {
    case ControlType::MidiActivity: return T("MIDI activity"); case ControlType::Knob: return T("Knob"); case ControlType::DirectionalKnob: return T("Centre knob"); case ControlType::FaderV: return T("Fader, upright");
    case ControlType::FaderH: return T("Fader, flat"); case ControlType::Button: return T("Button"); case ControlType::DrumPad: return T("Drum pad"); case ControlType::MeterV: return T("Meter, upright");
    case ControlType::MeterH: return T("Meter, flat"); case ControlType::Vu: return T("Needle meter"); case ControlType::ParamText: return T("Parameter text"); case ControlType::Drawbar: return T("Drawbar");
    case ControlType::Progress: return T("Progress"); case ControlType::Waveform: return T("Waveform"); case ControlType::Selector: return T("Selector"); case ControlType::Text: return T("Text");
    case ControlType::Background: return T("Background"); case ControlType::Smart: return T("Smart control"); case ControlType::Keyboard: return T("Keyboard"); case ControlType::ModWheel: return T("Modulation wheel");
    case ControlType::PitchWheel: return T("Pitch wheel"); case ControlType::Sustain: return T("Sustain pedal"); case ControlType::FootPedal: return T("Foot pedal"); case ControlType::FootSwitch: return T("Foot switch");
    default: return {};
  }
}
#undef T

}  // namespace osg::ui
