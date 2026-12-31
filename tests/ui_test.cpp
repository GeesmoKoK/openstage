// The program window, driven offscreen through its real widgets. "ui_test" runs every group at once; "ui_test <group>" runs one.
#include <QDirIterator>
#include <QMimeData>
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QContextMenuEvent>
#include <QComboBox>
#include <QInputDialog>
#include <QLabel>
#include "ui/editors.h"
#include "format/concert_file.h"
#include <QToolTip>
#include <QTreeWidgetItemIterator>
#include <thread>
#include "audio_file.h"
#include <QSpinBox>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMouseEvent>
#include <QMenu>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPdfWriter>
#include <QProcess>
#include <QPushButton>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "live/processors.h"
#include "ui/awake.h"
#include "ui/controls.h"
#include "sonora/dsp_api.h"
#include "audio/plugin_scanner.h"
#include "ui/single.h"
#include "ui/inspector.h"
#include "ui/library.h"
#include "ui/main_window.h"
#include "ui/mapping.h"
#include "ui/palette.h"
#include "ui/patch_list.h"
#include "ui/shortcuts.h"
#include "ui/strips.h"
#include "ui/windows.h"
#include "ui/workspace.h"
#include "sonora/processor_registry.h"
#include "sonora/dsp_api.h"
#include "live/processors.h"
#include "../engine/media/audio_file.h"
using namespace osg; using namespace osg::ui;
static int fails = 0;
#define CHECK(x) do { if (!(x)) { ++fails; std::printf("%s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

static void wait(int ms = 40) { QElapsedTimer t; t.start(); do QApplication::processEvents(QEventLoop::AllEvents, 5); while (t.elapsed() < ms); }
template <class F> static bool until(F f, int ms = 60000) { QElapsedTimer t; t.start(); while (!f()) { if (t.elapsed() > ms) return false; wait(10); } return true; }
static void mouse(QWidget* w, QEvent::Type t, QPointF p, Qt::KeyboardModifiers m = {}) { QMouseEvent e(t, p, w->mapToGlobal(p), t == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, t == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, m); QApplication::sendEvent(w, &e); }
static void drag(QWidget* w, QPointF a, QPointF b, Qt::KeyboardModifiers m = {}) { mouse(w, QEvent::MouseButtonPress, a, m); for (int i = 1; i <= 8; ++i) mouse(w, QEvent::MouseMove, a + (b - a) * i / 8., m); mouse(w, QEvent::MouseButtonRelease, b); }
static void key(QWidget* w, int k) { QKeyEvent a(QEvent::KeyPress, k, {}); QApplication::sendEvent(w, &a); }
static void midi(Session& s, int st, int a, int b) { MidiIn m; m.port = "Test keys"; m.status = uint8_t(st); m.d1 = uint8_t(a); m.d2 = uint8_t(b); s.engine.midi(m); }

struct Rig {
  Session s; MainWindow w{s};
  explicit Rig(const char* t = "Keyboard Rig", bool audio = false) { if (audio) { QString e; CHECK(s.openAudio(&e)); } s.create(t); w.resize(1440, 900); w.show(); wait(60); }
  QStringList names() { QStringList l; for (auto* n : patches(s.root(), true)) l << q(n->name); return l; }
  QString uid(const char* name) { for (auto* n : patches(s.root(), true)) if (n->name == name) return q(n->uid); return {}; }
  ScreenControl* ctl(ControlType t) { for (auto& c : s.layout().controls) if (c.type == t) return &c; return nullptr; }
  void act(const char* id) { w.action(id)->trigger(); wait(); }
  template <class T> T* dialog() { for (auto* x : QApplication::topLevelWidgets()) if (auto* d = qobject_cast<T*>(x); d && d->isVisible()) return d; return nullptr; }
};

static void patchList() {
  Rig r; auto& l = *r.w.patches; const auto first = r.names(); CHECK(first.size() == 8);
  r.act("newPatch"); CHECK(r.names().size() == 9 && r.names()[1] == "New Patch" && r.s.engine.currentPatch() == r.s.node().uid);
  l.tree->currentItem()->setText(0, "Opener"); wait(); CHECK(r.names()[1] == "Opener"); r.act("undo"); r.act("undo"); CHECK(r.names() == first); r.act("redo"); CHECK(r.names().size() == 9); r.act("undo");
  l.moveTo({r.uid("Front Row Grand"), r.uid("Late Bar Tines")}, r.uid("Slow Harbour"), 1); wait(); CHECK(r.names().mid(0, 4) == (QStringList{first[2], first[3], first[0], first[1]})); r.act("undo");
  r.act("setFromSelection"); CHECK(r.s.node().kind == Node::Set && r.s.root().children.size() == 2); r.act("duplicate"); CHECK(r.s.root().children.size() == 3); r.act("copy"); r.act("paste"); CHECK(r.s.root().children.size() == 4); r.act("delete"); CHECK(r.s.root().children.size() == 3);
  l.sortPrograms(); wait(); CHECK(patches(r.s.root(), true)[4]->program == 4); r.s.selectNode(std::string(patches(r.s.root())[0]->uid)); r.act("nextPatch"); CHECK(r.s.node().uid == patches(r.s.root())[1]->uid);
}
static void round1() {
  Rig r; auto& l = *r.w.patches; const auto ps = patches(r.s.root()); const size_t strips = ps[0]->strips.size() + ps[1]->strips.size(), all = ps.size();
  l.sortPrograms(); wait(); const std::string third = patches(r.s.root())[2]->uid; const int n = patches(r.s.root())[2]->program + 1;
  for (QChar d : QString::number(n)) CHECK(l.typeNumber(d)); CHECK(until([&] { return r.s.node().uid == third; })); CHECK(!l.typeNumber("x"));
  l.tree->clearSelection(); int k = 0; for (QTreeWidgetItemIterator i(l.tree); *i; ++i) if ((*i)->text(0) == "Front Row Grand" || (*i)->text(0) == "Late Bar Tines") { (*i)->setSelected(true); ++k; }
  CHECK(k == 2); r.act("combine"); CHECK(patches(r.s.root()).size() == all + 1 && r.s.node().strips.size() == strips);
  r.act("undo"); CHECK(patches(r.s.root()).size() == all);
  emit l.tree->moved({r.uid("Front Row Grand")}, r.uid("Slow Harbour"), -1, true); wait(); const auto names = r.names(); CHECK(names.count("Front Row Grand") == 2 && names.indexOf("Slow Harbour") == names.lastIndexOf("Front Row Grand") + 1);
  r.act("modeLayout"); auto* st = r.w.stage; const auto c = *r.ctl(ControlType::Smart); const size_t before = r.s.layout().controls.size();
  const auto at = st->screenRect(q(c.uid)).center(); drag(st, at, at + QPointF(0, 70), Qt::AltModifier); wait();
  CHECK(r.s.layout().controls.size() == before + 1); auto* same = r.s.control(q(c.uid)); CHECK(same && same->x == c.x && same->y == c.y);
  r.act("modeEdit"); CHECK(r.w.strips->findChild<QToolButton*>("topLevel")); CHECK(r.w.action("revert") != nullptr);
}
static void round2() {
  Rig r; auto& l = *r.w.patches; r.act("modePerform"); auto* st = r.w.stage; auto type = [&](const char* t) { for (; *t; ++t) { QKeyEvent e(QEvent::KeyPress, std::toupper(*t), {}, QString(QChar(*t))); QApplication::sendEvent(st, &e); } };
  type("flate b"); CHECK(l.naming()); wait(); CHECK(r.s.engine.currentPatch() == r.uid("Late Bar Tines").toStdString()); key(st, Qt::Key_Return); CHECK(!l.naming()); r.act("modeEdit");
  r.s.selectNode(r.uid("Bass and Tines").toStdString()); wait(); const auto a = r.s.node().strips[0]->uid, b = r.s.node().strips[1]->uid; r.s.selectStrip(a); wait();
  auto learn = [&](const char* n, int note) { auto* k = r.w.inspector->findChild<QPushButton*>(n); CHECK(k); if (!k) return; k->setChecked(true); midi(r.s, 0xB0, 7, 9); wait(120); midi(r.s, 0x90, note, 90); midi(r.s, 0x80, note, 0); until([&] { auto* x = findStrip(r.s.root(), a); return x->keyLow == note || x->keyHigh == note; }); wait(120); };
  learn("learnLow", 41); CHECK(findStrip(r.s.root(), a)->keyLow == 41); learn("learnHigh", 77); CHECK(findStrip(r.s.root(), a)->keyHigh == 77);
  r.s.edit("solo", [&] { findStrip(r.s.root(), a)->solo = true; }); auto mute = [&](const std::string& u) { for (auto* x : r.w.strips->column(u)->findChildren<QToolButton*>()) if (x->text() == "M") return x; return (QToolButton*)nullptr; };
  CHECK(until([&] { return mute(b)->property("silenced").toBool(); }, 60000)); CHECK(until([&] { return !mute(b)->property("silenced").toBool(); }, 60000)); CHECK(!mute(a)->property("silenced").toBool()); r.act("undo");
  auto* slot = r.w.strips->findChild<SlotButton*>(QString("slot:%1:%2").arg(q(a)).arg(findStrip(r.s.root(), a)->audioFx.size())); CHECK(slot);
  if (slot) { QMenu m; slot->fillMenu(m); auto* f = m.findChild<QLineEdit*>("findPlugin"); CHECK(f); if (f) { const size_t n = findStrip(r.s.root(), a)->audioFx.size(); f->setText("reverb"); int shown = 0; for (auto* x : m.actions()) shown += x->isVisible() && x->text().contains("reverb", Qt::CaseInsensitive); CHECK(shown >= 1); emit f->returnPressed(); wait(); const auto& fx = findStrip(r.s.root(), a)->audioFx; CHECK(fx.size() == n + 1 && q(fx.back().name).contains("reverb", Qt::CaseInsensitive)); } }
  if (auto* w = r.w.openPlugin(q(a), int(findStrip(r.s.root(), a)->audioFx.size()) - 1)) { CHECK(w->savePreset("One") && w->savePreset("Two")); w->close(); wait(); }
  if (auto* w = r.w.openPlugin(q(a), int(findStrip(r.s.root(), a)->audioFx.size()) - 1)) { auto now = [&] { return findStrip(r.s.root(), a)->audioFx.back().preset; }; auto* p = w->findChild<QToolButton*>("previousPreset"); CHECK(p); if (p) { w->loadPreset("Two"); p->click(); wait(); CHECK(now() == "One"); w->findChild<QToolButton*>("nextPreset")->click(); wait(); CHECK(now() == "Two"); } } else CHECK(!"plug-in window");
}
static void round3() {
  Rig r("Bare Stage"); r.act("instrumentStrip"); const auto id = r.s.node().strips[0]->uid; auto st = [&]() -> Strip& { return *findStrip(r.s.root(), id); }; auto returns = [&](int bus) { int n = 0; for (auto& x : r.s.root().strips) n += x->type == StripType::Aux && x->input == bus; return n; };
  auto pick = [&](const char* slot, const QString& t) { auto* b = r.w.strips->column(id)->findChild<QToolButton*>(slot); CHECK(b); if (!b) return; emit b->menu()->aboutToShow(); std::function<QAction*(QMenu*)> find = [&](QMenu* m) -> QAction* { for (auto* a : m->actions()) { if (a->text() == t) return a; if (a->menu()) if (auto* k = find(a->menu())) return k; } return nullptr; }; auto* a = find(b->menu()); CHECK(a); if (a) a->trigger(); wait(); };
  pick("addSend", "Bus 3"); CHECK(st().sends.size() == 1 && st().sends[0].bus == 3 && returns(3) == 1); pick("addSend", "Bus 3"); CHECK(st().sends.size() == 2 && returns(3) == 1); pick("send:1", "Bus 4"); CHECK(st().sends[1].bus == 4 && returns(4) == 1); pick("send:1", "Before fader"); CHECK(st().sends[1].mode == SendMode::PreFader); pick("send:1", "Remove the send"); CHECK(st().sends.size() == 1);
  pick("output", "Bus 5"); CHECK(st().outputIsBus && st().output == 5 && returns(5) == 1); r.act("undo"); CHECK(!st().outputIsBus && !returns(5)); pick("output", "Output 3-4"); CHECK(st().output == 2 && !st().outputIsBus);
  // playback window: waveform, markers, buttons that act on every press
  QTemporaryDir d; const QString f = d.filePath("song.wav"); { QFile o(f); CHECK(o.open(QIODevice::WriteOnly)); const quint32 n = 48000 * 8 * 2; QByteArray h("RIFF"); auto u4 = [&](quint32 v) { h.append(reinterpret_cast<const char*>(&v), 4); }; auto u2 = [&](quint16 v) { h.append(reinterpret_cast<const char*>(&v), 2); }; u4(36 + n); h += "WAVEfmt "; u4(16); u2(1); u2(1); u4(48000); u4(96000); u2(2); u2(16); h += "data"; u4(n); for (quint32 i = 0; i < n / 2; ++i) u2(quint16(qint16(9000 * std::sin(i * .03)))); o.write(h); }
  r.s.edit("playback", [&] { auto& x = st().instrument; x = {}; x.id = "osg.playback"; x.name = "Playback"; x.file = f.toStdString(); }); wait(); auto* w = r.w.openPlugin(q(id), -1); CHECK(w); if (!w) return; auto* wave = w->findChild<QWidget*>("waveform"); CHECK(wave); if (!wave) return; auto info = [&] { return r.s.engine.playback(id, -1); };
  auto menu = [&](double x, const char* t) { QContextMenuEvent e(QContextMenuEvent::Mouse, QPoint(int(x * wave->width()), 40), wave->mapToGlobal(QPoint(5, 5))); QApplication::sendEvent(wave, &e); auto* m = wave->findChild<QMenu*>("markerMenu"); CHECK(m); if (!m) return; for (auto* a : m->actions()) if (a->text() == t) a->trigger(); m->close(); wait(); };
  r.s.setParam(id, -1, 1, 0); wait(); menu(.25, "Add marker"); menu(.75, "Add marker"); CHECK(info().markers.size() == 2 && std::fabs(info().markers[0].second - 2) < .05); menu(.5, "Remove marker"); CHECK(info().markers.size() == 1 && info().markers[0].second > 5); r.act("undo"); CHECK(info().markers.size() == 2);
  menu(.5, "Rename marker..."); if (auto* in = wave->findChild<QInputDialog*>()) { in->setTextValue("Verse"); in->accept(); wait(); CHECK(info().markers[0].first == "Verse"); } else CHECK(!"rename dialog");
  auto* next = w->findChild<QPushButton*>("param:15"); CHECK(next && !next->isCheckable()); if (next) { next->click(); CHECK(until([&] { return std::fabs(info().position - 2) < .05; })); next->click(); CHECK(until([&] { return std::fabs(info().position - 6) < .05; })); } mouse(wave, QEvent::MouseButtonPress, {wave->width() / 2., 40}); mouse(wave, QEvent::MouseButtonRelease, {wave->width() / 2., 40}); CHECK(until([&] { return std::fabs(info().position - 4) < .05; }));
  const QString file = d.filePath("Marks.concert"); QString err; CHECK(r.s.save(file, &err)); { Session s; CHECK(s.open(file, &err)); if (auto p = s.engine.playback(id, -1); p.markers.size() != 2 || p.markers[0].first != "Verse") CHECK(!"markers after opening again"); } w->grab(); w->close(); wait();
  // table of assignments, and dragging along one axis
  r.act("modeLayout"); layout::add(r.s, {defaultControl(ControlType::Knob)}, {700, 500}); wait(); const QString knob = r.s.controls().value(0); r.s.edit("hw", [&] { auto& h = r.s.control(knob)->hw; h.type = Assignment::Cc; h.number = 21; }); wait();
  auto* sg = r.w.stage; const QPointF c = sg->screenRect(knob).center(); const float x = r.s.control(knob)->x, y = r.s.control(knob)->y; drag(sg, c, c + QPointF(90, 25), Qt::ShiftModifier); wait(); CHECK(r.s.control(knob)->x > x + 30 && r.s.control(knob)->y == y); CHECK(r.s.controls().contains(knob)); { const QPointF k = sg->screenRect(knob).center(); mouse(sg, QEvent::MouseButtonPress, k, Qt::ShiftModifier); mouse(sg, QEvent::MouseButtonRelease, k); CHECK(!r.s.controls().contains(knob)); }
  r.act("modeEdit"); r.s.selectNode(patches(r.s.root())[0]->uid); r.act("showMappings"); wait(); auto* t = r.w.findChild<AssignmentTable*>(); CHECK(t && t->isVisible() && !sg->isVisible()); if (!t) return; int row = -1; for (int i = 0; i < t->table->rowCount(); ++i) if (t->table->item(i, 0)->data(Qt::UserRole).toString() == knob) row = i; CHECK(row >= 0); if (row < 0) return;
  CHECK(t->table->item(row, 1)->text().contains("21")); CHECK(t->table->item(row, 3)->text() == "Not mapped"); midi(r.s, 0xB0, 21, 50); CHECK(until([&] { return !t->table->item(row, 0)->text().isEmpty(); })); emit t->table->cellClicked(row, 1); wait(); CHECK(r.s.controls() == QStringList{knob}); Mapping m; m.strip = id; r.w.inspector->mapping->assign(m); wait(); CHECK(t->table->item(row, 3)->text() == r.s.mappingName(m)); r.act("showWorkspace"); CHECK(sg->isVisible() && !t->isVisible());
}
static void round4() {
  Rig r("Bare Stage"); r.act("instrumentStrip"); const auto id = r.s.node().strips[0]->uid; auto st = [&]() -> Strip& { return *findStrip(r.s.root(), id); }; const auto kid = r.ctl(ControlType::Keyboard)->uid; auto* sg = r.w.stage;
  // notes from the computer keyboard
  auto press = [&](int k, bool down = true, QWidget* to = nullptr) { QKeyEvent e(down ? QEvent::KeyPress : QEvent::KeyRelease, k, {}); QApplication::sendEvent(to ? to : sg, &e); }; auto held = [&] { return r.s.engine.heldNotes(kid); };
  r.act("musicalTyping"); press(Qt::Key_A); press(Qt::Key_D); press(Qt::Key_T); CHECK(until([&] { return held() == std::vector<int>{60, 64, 66}; })); press(Qt::Key_D, false); CHECK(until([&] { return held() == std::vector<int>{60, 66}; })); press(Qt::Key_X); press(Qt::Key_A, false); press(Qt::Key_T, false); CHECK(until([&] { return held().empty(); })); press(Qt::Key_A); CHECK(until([&] { return held() == std::vector<int>{72}; }));
  { QKeyEvent e(QEvent::KeyPress, Qt::Key_D, {}, "d"); QApplication::sendEvent(r.w.patches->find, &e); } wait(); CHECK(r.w.patches->find->text() == "d"); r.w.patches->find->clear(); CHECK(held() == std::vector<int>{72}); r.act("musicalTyping"); CHECK(until([&] { return held().empty(); })); press(Qt::Key_A); wait(); CHECK(held().empty());
  // a strip that hears nothing
  r.s.edit("none", [&] { st().device = "-"; }); float pk[2] = {}; CHECK(until([&] { r.s.engine.stripMeter(id, pk); return pk[0] < 1e-5f; }, 60000)); midi(r.s, 0x90, 60, 100); wait(150); r.s.engine.stripMeter(id, pk); CHECK(pk[0] < 1e-4f); midi(r.s, 0x80, 60, 0); r.s.selectStrip(id); wait(); auto* in = r.w.inspector; bool none = false; for (auto* c : in->findChildren<QComboBox*>()) none |= c->accessibleName() == "Keyboard" && c->currentText() == "None"; CHECK(none); r.act("undo");
  // chords by ear
  r.s.edit("chord", [&] { Slot x; x.id = "osg.chord"; x.name = "Chords"; x.params[0] = 1; st().midiFx = {x}; }); wait(); auto* w = r.w.openPlugin(q(id), 100); CHECK(w); if (!w) return; auto* learn = w->findChild<QPushButton*>("chordLearn"); CHECK(learn); if (!learn) return;
  auto teach = [&](std::vector<int> n) { learn->setChecked(true); for (int k : n) { midi(r.s, 0x90, k, 80); midi(r.s, 0x80, k, 0); } wait(500); learn->setChecked(false); wait(); }; auto chord = [&](int k) { return dynamic_cast<ChordApi&>(*r.s.engine.processor(id, 100)).chord(k); };
  teach({48, 60, 64, 67}); CHECK((chord(48) == std::vector<int>{12, 16, 19})); CHECK(until([&] { return w->findChild<QLabel*>("chordText")->text() == "C2: C3 E3 G3"; })); teach({50, 50, 53}); CHECK((chord(50) == std::vector<int>{0, 3}) && chord(48).size() == 3); r.act("undo"); CHECK(chord(50) == std::vector<int>{0} && chord(48).size() == 3); w->findChild<QPushButton*>("chordClear")->click(); wait(); CHECK(chord(48) == std::vector<int>{0});
  r.s.setParam(id, 100, 0, 0); teach({60, 60, 63, 67}); CHECK(r.s.engine.processor(id, 100)->getParam(5) == 3 && r.s.engine.processor(id, 100)->getParam(7) == -37); w->close(); wait();
  // a sound for one strip
  auto* lib = r.w.findChild<LibraryView*>(); CHECK(lib); if (!lib) return; r.act("instrumentStrip"); r.s.selectStrip(id); r.s.edit("keys", [&] { st().keyLow = 40; st().gain = 0.5f; }); const size_t n = r.s.node().strips.size(); auto* leaf = lib->tree->topLevelItem(1)->child(0); CHECK(lib->loadStrip(leaf)); wait(); CHECK(r.s.node().strips.size() == n && st().keyLow == 40 && st().gain == 0.5f && q(st().name).size() && st().midiFx.empty() && !st().instrument.id.empty());
  Node one; one.uid = newUid(); one.strips.push_back(cloneStrip(st(), true)); QString e; CHECK(saveSound(one, "Round four", &e)); lib->refresh(); QTreeWidgetItem* mine = nullptr; for (int i = 0; i < lib->tree->topLevelItem(0)->childCount(); ++i) if (lib->tree->topLevelItem(0)->child(i)->text(0) == "Round four") mine = lib->tree->topLevelItem(0)->child(i); CHECK(mine); if (mine) { const QString f = mine->data(0, Qt::UserRole + 1).toString(); r.act("undo"); CHECK(lib->loadStrip(mine)); CHECK(st().instrument.id == one.strips[0]->instrument.id); QFileInfo(f).isDir() ? QDir(f).removeRecursively() : QFile::remove(f); }
  // how notes and programs are written; cut
  CHECK(noteName(60) == "C3"); counting().middleC = 4; CHECK(noteName(60) == "C4"); counting().middleC = 3; r.s.selectStrip(id); r.act("cut"); wait(); CHECK(!findStrip(r.s.root(), id)); r.act("paste"); CHECK(r.s.node().strips.size() == n);
#ifdef OPENSTAGE_PDF
  { QTemporaryDir d; const QString f = d.filePath("score.pdf"); { QPdfWriter o(f); QPainter p(&o); p.fillRect(0, 0, 9999, 9999, Qt::red); o.newPage(); p.fillRect(0, 0, 9999, 9999, Qt::blue); o.newPage(); p.drawText(500, 500, "Three"); }
    r.act("modeLayout"); auto bg = defaultControl(ControlType::Background), bt = defaultControl(ControlType::Button); bg.image = f.toStdString(); layout::add(r.s, {bg}, {500, 400}); wait(); const auto bid = r.s.controls().value(0); layout::add(r.s, {bt}, {900, 700}); wait(); const auto tid = r.s.controls().value(0).toStdString(); Mapping m; m.kind = Mapping::DoAction; m.action = Action::NextPage; r.s.edit("map", [&] { r.s.root().mappings[tid] = {m}; }); r.act("modeEdit"); wait();
    const std::string pf = f.toStdString(); CHECK(pdfPages(pf) == 3); auto colour = [&] { return sg->view(*r.s.control(bid)).image.toImage().pixelColor(300, 300); }; CHECK(colour().red() > 200 && colour().blue() < 80); r.s.engine.setControl(tid, 1); r.s.engine.setControl(tid, 0); CHECK(until([&] { return pdfPage(pf) == 1; })); CHECK(colour().blue() > 200 && colour().red() < 80); sg->turnPages(0, 1); CHECK(pdfPage(pf) == 2); sg->turnPages(1, 0); CHECK(pdfPage(pf) == 2); }
#else
  std::puts("  without PDF");
#endif
}
namespace { struct Shaky : sonora::IAudioDriver {   // an audio device that a test can pull out
  static inline bool there = true, runs = false; static inline uint32_t drops = 0; static inline std::vector<sonora::AudioDeviceInfo> list; static inline int opened = 0; sonora::AudioDeviceInfo used[2]; std::string name() const override { return "null"; } std::vector<sonora::AudioDeviceInfo> listDevices() override { return list; }
  sonora::AudioDeviceInfo device(bool in) const override { return used[in]; }
  bool open(const sonora::AudioDeviceConfig& c, sonora::AudioCallback*) override {
    ++opened; for (int k = 0; k < 2; ++k) { used[k] = {}; const auto& id = k ? c.inputId : c.outputId; for (auto& d : list) if (used[k].id.empty() && (k ? d.inChannels : d.outChannels) && (id.empty() || d.id == id)) used[k] = d; if (!k && !id.empty() && used[0].id.empty()) return false; }
    return there; } bool start() override { drops = 0; return runs = true; } void stop() override { runs = false; } void close() override {} bool isRunning() const override { return runs; }
  int sampleRate() const override { return 48000; } int bufferSize() const override { return 128; } int inputChannels() const override { return used[1].inChannels; } int outputChannels() const override { return 2; } uint32_t xrunCount() const override { return drops; } std::string lastError() const override { return "pulled out"; } }; }
static void round5() {
  sonora::DriverRegistry::Entry* e = nullptr; for (auto& x : sonora::DriverRegistry::audio()) if (x.name == "null") e = &x; CHECK(e); if (!e) return; const auto real = e->factory; e->factory = +[]() -> std::unique_ptr<sonora::IAudioDriver> { return std::make_unique<Shaky>(); };
  { Rig r("Bare Stage", true); auto* a = r.w.findChild<QLabel*>("alert"); CHECK(a && !a->isVisible()); if (!a) return;
    // dropouts show for a while
    auto shown = [&] { for (auto* l : r.w.findChildren<QLabel*>()) if (l->text() == "Dropouts: 3" && l->property("role") == "warn") return true; return false; }; CHECK(!shown()); Shaky::drops = 3; CHECK(until(shown));
    // a device that goes and comes back, seen in full screen too
    r.act("modeFull"); CHECK(staysAwake() && r.s.onStage); Shaky::there = Shaky::runs = false; CHECK(until([&] { return a->isVisible() && a->text().contains("pulled out"); })); wait(1300); CHECK(a->isVisible() && !Shaky::runs); Shaky::there = true; CHECK(until([&] { return Shaky::runs && !a->isVisible(); }, 60000)); CHECK(r.s.audioProblem().isEmpty());
    QSettings().setValue("view/awake", false); r.act("modePerform"); CHECK(!staysAwake()); QSettings().remove("view/awake"); r.act("modeFull"); CHECK(staysAwake()); r.act("modeEdit"); CHECK(!staysAwake() && !r.s.onStage);
    // a recording that cannot be made says so
    QTemporaryDir d; QFile f(d.filePath("file")); CHECK(f.open(QIODevice::WriteOnly)); f.close(); r.s.engine.settings().recordDir = (f.fileName() + "/in").toStdString(); r.act("record"); CHECK(until([&] { return a->isVisible() && a->text().startsWith("Nothing is being recorded"); })); CHECK(!r.w.action("record")->isChecked()); }
  e->factory = real;
  // one instrument in two patches
  Rig r("Bare Stage"); r.act("instrumentStrip"); const auto first = r.s.node().uid; const auto own = r.s.strip()->uid; r.act("copy"); r.act("newPatch"); r.act("pasteAlias"); auto* al = r.s.strip(); CHECK(al && al->aliasOf == own && al->instrument.id.empty() && r.s.node().uid != first); if (!al) return; const auto aid = al->uid;
  CHECK(until([&] { return r.s.engine.processor(aid, -1) && r.s.engine.processor(aid, -1) == r.s.engine.processor(own, -1); })); r.act("copy"); r.act("pasteAlias"); const auto bid = r.s.strip()->uid; CHECK(r.s.strip()->aliasOf == own);
  r.s.selectNode(first); wait(); r.w.patches->remove(); wait(); auto *x = findStrip(r.s.root(), aid), *y = findStrip(r.s.root(), bid); CHECK(!findStrip(r.s.root(), own) && x && y && x->aliasOf.empty() && !x->instrument.id.empty() && y->aliasOf == aid); CHECK(until([&] { return r.s.engine.processor(bid, -1) != nullptr; }));
  r.act("undo"); CHECK(findStrip(r.s.root(), aid)->aliasOf == own); r.s.selectNode(first); r.s.selectStrip(own); r.act("cut"); CHECK(findStrip(r.s.root(), aid)->aliasOf.empty() && findStrip(r.s.root(), bid)->aliasOf == aid); r.act("pasteAlias"); CHECK(r.s.strip() && r.s.strip()->aliasOf.empty() && !r.s.strip()->instrument.id.empty());
  // loops in files
  r.s.edit("loop", [&] { Slot l; l.id = "osg.loopback"; l.name = "Loopback"; findStrip(r.s.root(), aid)->audioFx = {l}; }); wait(); auto* w = r.w.openPlugin(q(aid), 0); CHECK(w && w->findChild<QPushButton*>("loopImport") && until([&] { return !w->findChild<QPushButton*>("loopExport")->isEnabled(); })); if (w) { dynamic_cast<LoopbackApi&>(*r.s.engine.processor(aid, 0)).setAudio(std::vector<float>(9600, .5f)); CHECK(until([&] { return w->findChild<QPushButton*>("loopExport")->isEnabled(); })); w->close(); wait(); }
  // straight to the stage
  QTemporaryDir d; QString err; CHECK(r.s.save(d.filePath("Last.concert"), &err)); r.w.startUp(1); wait(); CHECK(!r.s.onStage); r.w.startUp(3); wait(); CHECK(r.s.onStage && r.s.title() == "Last"); r.act("modeEdit");
}
static void round6() {
  Rig r("Bare Stage"); auto& s = r.s; const auto a = s.node().uid; s.edit("no", [&] { s.node().hasProgram = true; s.node().program = 4; }); wait();
  // a copy takes no number, and a number used twice is marked
  r.act("duplicate"); const auto b = s.node().uid; CHECK(b != a && !s.node().hasProgram); s.edit("no", [&] { s.node().hasProgram = true; s.node().program = 4; }); s.selectNode(a); wait(); s.selectNode(b); wait(); CHECK(sameProgram(s.root(), s.node()) && sameProgram(s.root(), s.node())->uid == a);
  auto* l = r.w.inspector->findChild<QLabel*>("programTwice"); CHECK(l && l->text().startsWith("Also used by")); s.edit("no", [&] { s.node().hasBank = true; s.node().bank = 3; }); CHECK(!sameProgram(s.root(), s.node())); s.edit("no", [&] { s.node().hasBank = false; s.node().program = 5; }); wait(); l = r.w.inspector->findChild<QLabel*>("programTwice"); CHECK(l && l->text().isEmpty());
  // where an external instrument comes back
  r.w.strips->addStrips(StripType::External, 1, false); wait(); const auto id = s.strip()->uid; auto* col = r.w.strips->findChild<QWidget*>("strip:" + q(id)); CHECK(col && col->findChild<QToolButton*>("output")); bool in = false; for (auto* w : r.w.inspector->findChildren<QSpinBox*>()) if (w->accessibleName() == "Input channel") { in = true; w->setValue(3); } CHECK(in && findStrip(s.root(), id)->input == 2); for (auto* w : r.w.inspector->findChildren<QSpinBox*>()) if (w->accessibleName() == "Input channel") { w->setValue(0); break; } CHECK(findStrip(s.root(), id)->input == -1);
  // the mapping form writes programs as programs
  r.act("modeLayout"); layout::add(s, {defaultControl(ControlType::Button)}, {500, 400}); wait(); const auto btn = s.controls().value(0); r.act("modeEdit"); s.selectControls({btn}); wait(); Mapping m; m.strip = id; m.param = StripParam::Program; m.step = 1; s.edit("map", [&] { s.node().mappings[btn.toStdString()] = {m}; }); wait(); s.selectControls({btn}); wait();
  auto* pn = r.w.inspector->mapping; auto* hi = pn->findChild<QSpinBox*>("map:Highest value"); auto* st = pn->findChild<QComboBox*>("map:step"); CHECK(hi && hi->value() == 128 && st && st->currentIndex() == 1); if (hi) { hi->setValue(11); wait(); CHECK(std::lround(s.node().mappings[btn.toStdString()][0].max * 127) == 10); }
  // the ruler counts bars
  auto shot = [&](double bar) { ScreenControl c = defaultControl(ControlType::Waveform); c.x = c.y = 0; ControlView v; v.color = theme::accent; v.textColor = theme::text; v.length = 95; v.bar = bar; v.pos = .25; QImage im(int(c.w), int(c.h), QImage::Format_RGB32); im.fill(Qt::black); QPainter p(&im); paintControl(p, c, v); return im; }; const auto x = shot(2), y = shot(0); CHECK(x != y); if (qEnvironmentVariableIsSet("SHOTS")) { x.save(qEnvironmentVariable("SHOTS") + "/r6-bars.png"); y.save(qEnvironmentVariable("SHOTS") + "/r6-time.png"); }
  shot(1e-4); QTemporaryDir d; QString e; CHECK(s.save(d.filePath("Six.concert"), &e)); CHECK(s.open(d.filePath("Six.concert"), &e)); bool kept = false; std::function<void(Node&)> walk = [&](Node& n) { for (auto& [_, v] : n.mappings) for (auto& k : v) kept |= k.param == StripParam::Program && k.step == 1 && std::lround(k.max * 127) == 10; for (auto& c : n.children) walk(*c); }; walk(s.root()); CHECK(kept);
}
static void round7() {
  Rig r("Bare Stage"); auto& s = r.s; auto pick = [&](const char* n) { for (auto* c : r.w.inspector->findChildren<QComboBox*>()) if (c->accessibleName() == n) return c; return (QComboBox*)nullptr; };
  // keys taken from a strip above
  r.act("instrumentStrip"); const auto patch = s.node().uid; const auto own = s.strip()->uid; wait(); CHECK(!pick("Keys of a strip above")); s.selectNode(std::string(s.root().uid)); r.act("instrumentStrip"); wait(); CHECK(!pick("Keys of a strip above")); s.selectNode(patch); s.selectStrip(own); wait(); auto* c = pick("Keys of a strip above"); CHECK(c); if (c) { c->setCurrentIndex(1); emit c->activated(1); CHECK(findStrip(s.root(), own)->keyOverride == RangeOverride::Replace); }
  // the metronome as a strip
  r.act("metronomeStrip"); const auto met = s.strip()->uid; CHECK(s.strip()->type == StripType::Metronome && s.ownerOf(met) == &s.root()); const size_t n = s.root().strips.size(); r.act("metronomeStrip"); CHECK(s.root().strips.size() == n && s.strip()->uid == met && r.w.strips->findChild<QWidget*>("strip:" + q(met)));
  // what a control changed on stage is saved
  auto fader = defaultControl(ControlType::FaderV), knob = fader; fader.uid = "f7"; knob.uid = "k7"; s.edit("map", [&] { s.root().layout.controls.push_back(fader); s.root().layout.controls.push_back(knob); Mapping m; m.strip = met; s.root().mappings["f7"] = {m}; m.kind = Mapping::Plugin; m.strip = own; m.slot = -1; m.paramId = s.engine.processor(own, -1)->paramInfo(3).id; s.root().mappings["k7"] = {m}; });
  QTemporaryDir d; QString e; const auto f = d.filePath("Seven.concert"); CHECK(s.save(f, &e) && !s.dirty()); s.engine.setControl("f7", .25f); s.engine.setControl("k7", .9f); CHECK(until([&] { return s.dirty(); })); const float g = s.engine.stripGain(met), v = s.engine.processor(own, -1)->getParam(s.root().mappings["k7"][0].paramId); CHECK(g != findStrip(s.root(), met)->gain);
  CHECK(s.save({}, &e) && !s.dirty()); wait(); CHECK(!s.dirty()); CHECK(s.engine.stripGain(met) == g); CHECK(s.open(f, &e)); wait(); CHECK(std::abs(findStrip(s.root(), met)->gain - g) < 1e-3f); s.selectNode(patch); CHECK(until([&] { auto p = s.engine.processor(own, -1); return p && std::abs(p->getParam(s.root().mappings["k7"][0].paramId) - v) < 1e-3f; })); CHECK(!s.dirty());
}
static void round8() {
  Rig r("Bare Stage"); auto& s = r.s; r.act("instrumentStrip"); const auto id = s.strip()->uid; CHECK(s.missing({"Keys"}).isEmpty()); CHECK(s.missing({}).contains("No MIDI device"));
  s.edit("dev", [&] { s.strip()->device = "Old piano"; }); CHECK(s.missing({"Keys"}).contains("Old piano") && s.missing({"Old piano"}).isEmpty()); QSettings().setValue("midi/warn", false); CHECK(s.missing({}).isEmpty()); QSettings().remove("midi/warn");
  // a plug-in that is not on this computer
  s.edit("plug", [&] { auto& x = s.strip()->instrument; x = {}; x.id = "vst3:00000000000000000000000000000000"; x.name = "Gone Synth"; }); wait(); CHECK(s.slotProblem(id, -1).contains("not installed")); auto* b = r.w.strips->findChild<QWidget*>("slot:" + q(id) + ":-1"); CHECK(b && b->toolTip().contains("not installed")); auto* a = r.w.findChild<QLabel*>("alert"); CHECK(a && until([&] { return a->text().contains("Gone Synth"); }));
  // markup in a name stays text, in tool tips and messages
  const QString bad = "<b>x</b><img src='/etc/hostname'>"; for (int k = 0; k < 2; ++k) { QToolTip::showText({10, 10 + k}, bad + QString::number(k), b); wait(); int seen = 0; for (auto* w : QApplication::allWidgets()) if (auto* t = qobject_cast<QLabel*>(w); t && t->text().startsWith("<b>x")) { ++seen; CHECK(t->textFormat() == Qt::PlainText); } CHECK(seen == 1); } QToolTip::hideText();
  { QMessageBox m(&r.w); m.setText(bad); m.show(); wait(); for (auto* t : m.findChildren<QLabel*>()) if (t->text() == bad) CHECK(t->textFormat() == Qt::PlainText); }
  showAbout(&r.w); wait(); { auto* m = r.w.findChild<QMessageBox*>(); CHECK(m); if (m) { bool bold = false; for (auto* t : m->findChildren<QLabel*>()) if (t->text().startsWith("<b>OpenStage")) bold = t->textFormat() == Qt::RichText; CHECK(bold); m->close(); } }
  // settings
  SettingsDialog d(s, &r.w); auto* c = d.findChild<QCheckBox*>("clockIn"); CHECK(c && c->isChecked()); if (c) { c->setChecked(false); CHECK(!QSettings().value("midi/clockIn").toBool()); s.engine.midi({"x", 0xFA, 0, 0}); wait(); CHECK(!s.engine.playing()); c->setChecked(true); }
}
static void round9() {
  Rig r("Bare Stage"); auto& s = r.s; const auto a = s.node().uid; r.act("instrumentStrip"); const auto id = s.strip()->uid;
  // a copy has what the controls changed
  ScreenControl f = defaultControl(ControlType::FaderV); f.uid = "f9"; s.edit("map", [&] { s.root().layout.controls.push_back(f); Mapping m; m.strip = id; s.root().mappings["f9"] = {m}; }); s.engine.setControl("f9", .3f); const float g = s.engine.stripGain(id); s.selectNode(a); r.act("duplicate"); wait(); const auto b = s.node().uid; CHECK(b != a && !s.node().strips.empty() && std::abs(s.node().strips.back()->gain - g) < 1e-4f);
  // stepping keeps the selected control
  s.selectControls({"f9"}); r.act("prevPatch"); wait(); CHECK(s.node().uid == a && s.focus() == Session::OnControl && s.controls() == QStringList{"f9"}); s.selectNode(b); wait();
  // several patches at once
  auto* t = r.w.patches->tree; for (QTreeWidgetItemIterator i(t); *i; ++i) if ((*i)->data(0, Qt::UserRole).toString() == q(a)) (*i)->setSelected(true); wait(); CHECK(s.alsoSelected().size() == 1); auto box = [&](const char* n) { for (auto* c : r.w.inspector->findChildren<QCheckBox*>()) if (c->isVisible() && c->accessibleName() == n) return c; return (QCheckBox*)nullptr; };
  CHECK(until([&] { return !box("Has a program number") && box("Silence the previous patch at once"); })); auto* c = box("Silence the previous patch at once"); CHECK(c); auto silent = [&](const std::string& n) { return pathTo(s.root(), n).back()->instantSilence; }; if (c) { c->setChecked(true); wait(); CHECK(silent(a) && silent(b)); r.act("undo"); wait(); CHECK(!silent(a) && !silent(b)); }
  for (QTreeWidgetItemIterator i(t); *i; ++i) (*i)->setSelected((*i)->data(0, Qt::UserRole).toString() == q(a) || (*i)->data(0, Qt::UserRole).toString() == q(b)); QTemporaryDir d; QString e; const auto file = d.filePath("Two.patch"); CHECK(r.w.patches->exportFile(file, &e)); std::string err; auto two = readPatch(file.toStdString(), &err); CHECK(two && two->kind == Node::Set && two->children.size() == 2);
  t->clearSelection(); wait(); for (int k = 0; k < 2; ++k) for (QTreeWidgetItemIterator i(t); *i; ++i) if ((*i)->data(0, Qt::UserRole).toString() == q(k ? b : a)) { (*i)->setSelected(true); wait(); } CHECK(t->selectedItems().size() == 2);   // one by one, with time in between
  s.selectNode(b); wait(); CHECK(s.alsoSelected().size() + 1 == size_t(t->selectedItems().size()));
  // channels follow the strips
  s.edit("out", [&] { findStrip(s.root(), id)->output = 6; findStrip(s.root(), id)->outputIsBus = false; findStrip(s.root(), id)->outputStereo = true; }); CHECK(s.channelsUsed(true) == 8);
  // programs written from 0
  counting().programs = 0; for (QTreeWidgetItemIterator i(t); *i; ++i) if ((*i)->data(0, Qt::UserRole).toString() == q(b)) { (*i)->setText(1, "0"); break; } CHECK(pathTo(s.root(), b).back()->hasProgram && pathTo(s.root(), b).back()->program == 0); counting().programs = 1;
}
static void round10() {
  Rig r("Bare Stage"); auto& s = r.s; r.act("instrumentStrip"); const auto id = s.strip()->uid;
  // bypass can be mapped from the browser and learnt
  MappingBrowser b(s); b.fill(); int seen = 0; for (QTreeWidgetItemIterator i(b.tree); *i; ++i) seen += (*i)->text(0) == "Bypass"; CHECK(seen >= 1);
  std::optional<Mapping> got; QObject::connect(&s, &Session::touched, &r.w, [&](const Mapping& m) { got = m; }); auto* sb = r.w.strips->findChild<SlotButton*>("slot:" + q(id) + ":-1"); CHECK(sb); if (sb) sb->bypass(); CHECK(got && got->kind == Mapping::Plugin && got->paramId == -1 && got->strip == id && got->slot == -1);
  // graph points by number
  Curve c; auto* d = openCurve(&r.w, "Graph", {{0, 0}, {.5f, .5f}, {1, 1}}, [&](const Curve& x) { c = x; }); auto *e = d->findChild<CurveEdit*>(); auto *in = d->findChild<QSpinBox*>("curveIn"), *out = d->findChild<QSpinBox*>("curveOut"); CHECK(e && in && out && !in->isEnabled()); wait();
  mouse(e, QEvent::MouseButtonPress, e->pointAt(.5f, .5f)); CHECK(in->isEnabled() && in->value() == 64); in->setValue(100); out->setValue(64); CHECK(c.size() == 3 && std::lround(c[1].first * 127) == 100 && std::lround(c[1].second * 127) == 64); key(e, Qt::Key_Up); CHECK(out->value() == 65);
  if (qEnvironmentVariableIsSet("SHOTS")) d->grab().save(qEnvironmentVariable("SHOTS") + "/r10.png"); mouse(e, QEvent::MouseButtonPress, e->pointAt(0, 0)); CHECK(!in->isEnabled() && out->isEnabled()); d->close();
}
static void round11() {
  Rig r("Bare Stage"); auto& s = r.s; r.act("instrumentStrip"); const auto a = s.strip()->uid; r.act("instrumentStrip"); const auto b = s.strip()->uid; wait(); auto tag = [&](const std::string& u) { for (auto* x : r.w.strips->column(u)->findChildren<QAbstractButton*>()) if (x->accessibleName().startsWith("Strip ")) return x; return (QAbstractButton*)nullptr; };
  s.selectStrip(b); wait(); CHECK(tag(b)); if (!tag(b)) return; key(tag(b), Qt::Key_Left); CHECK(s.strip()->uid == a); wait(); key(tag(a), Qt::Key_Right); CHECK(s.strip()->uid == b); key(tag(b), Qt::Key_Right); CHECK(s.strip()->uid == b);
  wait(150); QCheckBox* on = nullptr; CHECK(until([&] { on = nullptr; for (auto* c : r.w.inspector->findChildren<QCheckBox*>()) if (c->objectName().contains(q(b)) && c->accessibleName() == "Plays") on = c; return on != nullptr; })); if (on) { CHECK(on->isChecked()); on->setChecked(false); CHECK(findStrip(s.root(), b)->layerBypass); }
}
static void round12() {
  { Session a; a.create("Bare Stage"); a.edit("n", [&] { a.root().name = "Kept"; }); a.autosave(); const auto f = a.recoverable(); CHECK(!f);
    Session b; const auto k = b.recoverable(); CHECK(k); b.create("Bare Stage"); b.edit("n", [&] { b.root().name = "Other"; }); b.autosave(); b.discardRecovery();   // "Later", then work and a normal end
    Session c; QString e; CHECK(c.recoverable() && c.recover(&e) && c.root().name == "Kept"); c.discardRecovery(); CHECK(!Session().recoverable()); }
  Rig r; r.act("modeLayout"); layout::add(r.s, {defaultControl(ControlType::Knob)}, {700, 500}); wait(); const QString knob = r.s.controls().value(0); r.s.edit("hw", [&] { auto& h = r.s.control(knob)->hw; h.type = Assignment::Cc; h.number = 21; }); r.act("modeEdit"); r.act("showMappings"); wait();
  auto* t = r.w.findChild<AssignmentTable*>(); CHECK(t && t->isVisible()); if (!t) return; auto row = [&] { for (int i = 0; i < t->table->rowCount(); ++i) if (t->table->item(i, 1)->data(Qt::UserRole).toString() == knob) return i; return -1; }; CHECK(row() >= 0);
  t->table->selectRow(row()); t->assign->setChecked(true); midi(r.s, 0xB0, 33, 50); CHECK(until([&] { return r.s.control(knob)->hw.number == 33; })); CHECK(!t->assign->isChecked()); wait();
  t->table->selectRow(row()); t->findChild<QPushButton*>("unassign")->click(); CHECK(r.s.control(knob)->hw.type == Assignment::None);
  r.act("showWorkspace"); r.act("audioStrip"); wait(); const auto mic = r.s.strip()->uid; CHECK(until([&] { return r.s.engine.tunedStrip() == mic; })); CHECK(until([&] { auto* n = r.w.strips->column(mic)->findChild<QAbstractButton*>("nameTag"); return n && !n->accessibleDescription().isEmpty(); }));
}
static void round13() {
  Rig r("Bare Stage"); auto& s = r.s; QTemporaryDir d; QStringList files; for (auto* n : {"One.wav", "Two.WAV", "notes.txt"}) { QFile f(d.filePath(n)); CHECK(f.open(QIODevice::WriteOnly)); files << f.fileName(); }
  auto drop = [&](QWidget* w, const QStringList& l) { QMimeData m; QList<QUrl> u; for (auto& f : l) u << QUrl::fromLocalFile(f); m.setUrls(u); QDragEnterEvent in({5, 5}, Qt::CopyAction, &m, Qt::LeftButton, Qt::NoModifier); in.ignore(); QApplication::sendEvent(w, &in); if (!in.isAccepted()) return false; QDropEvent e({5, 5}, Qt::CopyAction, &m, Qt::LeftButton, Qt::NoModifier); QApplication::sendEvent(w, &e); return true; };
  const size_t n = s.node().strips.size(); CHECK(drop(r.w.strips, files)); CHECK(s.node().strips.size() == n + 2 && s.strip() && s.strip()->name == "One" && s.strip()->instrument.id == "osg.playback"); CHECK(!drop(r.w.strips, {files[2]})); wait();
  const auto id = s.strip()->uid; auto* w = r.w.openPlugin(q(id), -1); CHECK(w && drop(w, {files[1]})); CHECK(q(s.slot(id, -1)->file) == QFileInfo(files[1]).absoluteFilePath()); wait();
  SlotButton* b = nullptr; for (auto* x : r.w.strips->column(id)->findChildren<SlotButton*>()) if (x->slot == -1) b = x; CHECK(b && drop(b, {files[0]})); CHECK(q(s.slot(id, -1)->file) == QFileInfo(files[0]).absoluteFilePath()); r.act("undo"); CHECK(q(s.slot(id, -1)->file) == QFileInfo(files[1]).absoluteFilePath());
#ifndef Q_OS_MACOS
  QStringList keys; for (auto* a : r.w.findChildren<QAction*>()) for (auto& k : a->shortcuts()) { const auto t = k.toString(QKeySequence::PortableText); CHECK(!t.contains("Meta")); if (t.startsWith("Alt+")) { CHECK(!keys.contains(t)); keys << t; } } CHECK(r.w.action("panic")->shortcut() == QKeySequence("Alt+Shift+P"));
#endif
  auto* x = r.w.findChild<QToolButton*>("leaveFull"); CHECK(x && !x->isVisible()); if (!x) return; r.act("modeFull"); wait(); CHECK(x->isVisible()); if (qEnvironmentVariableIsSet("SHOTS")) r.w.grab().save(qEnvironmentVariable("SHOTS") + "/r13.png"); x->click(); wait(); CHECK(!x->isVisible() && !s.onStage);
}
static void round14() {
  Rig r("Bare Stage"); auto& s = r.s; QTemporaryDir d; const auto file = d.filePath("set.mid"); { QFile f(file); CHECK(f.open(QIODevice::WriteOnly)); f.write(QByteArray::fromHex("4d54686400000006000000010060" "4d54726b0000000e" "00f0037d01f7" "30903c40" "00ff2f00")); }
  std::vector<std::vector<uint8_t>> out; s.engine.midiOut = [&](const std::string& p, const uint8_t* b, size_t n) { if (p == "synth") out.emplace_back(b, b + n); };
  const std::string a = s.node().uid; r.w.strips->addStrips(StripType::External, 1); const auto id = s.strip()->uid; s.edit("port", [&] { auto* x = findStrip(s.root(), id); x->midiOut = "synth"; x->midiFile = file.toStdString(); }); wait();
  const std::vector<uint8_t> ex{0xF0, 1, 2, 3, 0xF7}; auto has = [&](const std::vector<uint8_t>& m) { return std::count(out.begin(), out.end(), m); }; s.passSysEx("keys", ex); CHECK(!has(ex)); s.edit("pass", [&] { findStrip(s.root(), id)->filterSysEx = false; }); s.passSysEx("keys", ex); CHECK(has(ex) == 1);
  s.edit("from", [&] { findStrip(s.root(), id)->device = "other"; }); s.passSysEx("keys", ex); CHECK(has(ex) == 1);
  const auto other = [&] { r.act("newPatch"); return s.node().uid; }(); wait(); out.clear(); s.selectNode(a); CHECK(until([&] { return r.dialog<QMessageBox>() != nullptr; })); CHECK(out.empty()); auto answer = [&](const char* t) { auto* m = r.dialog<QMessageBox>(); if (!m) return; for (auto* b : m->buttons()) if (b->text() == t) b->click(); wait(); };
  { Session n; n.create("Bare Stage"); } answer("Send them"); CHECK(until([&] { return has({0x90, 0x3C, 0x40}) == 1; })); s.selectNode(other); wait();
  { const auto file2 = d.filePath("two.mid"); QFile f(file); CHECK(f.open(QIODevice::ReadOnly)); auto b = f.readAll(); b[27] = 0x7e; QFile g(file2); CHECK(g.open(QIODevice::WriteOnly)); g.write(b); g.close(); s.edit("two", [&] { findStrip(s.root(), id)->midiFile = file2.toStdString(); }); out.clear(); s.selectNode(a); CHECK(until([&] { return r.dialog<QMessageBox>() != nullptr; })); answer("Do not send"); s.selectNode(other); s.selectNode(a); wait(100); CHECK(out.empty() && !r.dialog<QMessageBox>()); s.selectNode(other); r.act("undo"); }
  wait(); out.clear(); s.selectNode(a); CHECK(until([&] { return has({0x90, 0x3C, 0x40}) == 1; })); CHECK(has({0xF0, 0x7D, 1, 0xF7}) == 1);
  s.selectStrip(id); wait(); r.w.inspector->openTab("MIDI output"); wait(); auto* b = r.w.inspector->findChild<QPushButton*>("midiFile"); CHECK(b && b->text() == "set.mid"); if (qEnvironmentVariableIsSet("SHOTS")) r.w.inspector->grab().save(qEnvironmentVariable("SHOTS") + "/r14.png"); if (auto* no = r.w.inspector->findChild<QPushButton*>("noMidiFile")) no->click(); CHECK(findStrip(s.root(), id)->midiFile.empty()); s.engine.midiOut = {};
}
static void round15() {
  Rig r("Bare Stage"); auto& s = r.s; QTemporaryDir d; const std::string a = [&] { r.act("instrumentStrip"); return s.strip()->uid; }(), b = [&] { r.act("instrumentStrip"); return s.strip()->uid; }();
  s.edit("range", [&] { auto* x = findStrip(s.root(), a); x->keyLow = 40; x->keyHigh = 60; x->velLow = 20; x->floatHigh = 3; }); auto button = [&](const char* n) { return r.w.inspector->findChild<QPushButton*>(n); };
  s.selectStrip(a); wait(150); CHECK(button("copyLayer")); if (!button("copyLayer")) return; button("copyLayer")->click(); s.selectStrip(b); wait(150); button("pasteLayer")->click(); { auto* x = findStrip(s.root(), b); CHECK(x->keyLow == 40 && x->keyHigh == 60 && x->velLow == 20 && x->floatHigh == 3); }
  // settings from one plug-in to another of the same kind
  auto choose = [&](QWidget* w, const QString& t) { for (auto* m : w->findChildren<QMenu*>()) for (auto* x : m->actions()) if (x->text() == t) { emit m->aboutToShow(); CHECK(x->isEnabled()); x->trigger(); return; } CHECK(false); };
  auto* one = r.w.openPlugin(q(a), -1); auto* two = r.w.openPlugin(q(b), -1); CHECK(one && two); const int id = s.engine.processor(a, -1)->paramInfo(0).id; const auto pi = s.engine.processor(a, -1)->paramInfo(0); s.setParam(a, -1, id, pi.max); choose(one, "Copy settings"); choose(two, "Paste settings"); CHECK(s.engine.processor(b, -1)->getParam(id) == pi.max); r.act("undo"); one->close(); two->close(); wait();
  // files: a track that goes away stays in the concert, an sfz takes its samples along
  auto wav = [&](const QString& f) { QDir().mkpath(QFileInfo(f).path()); std::string e; sonora::WriterSpec w; w.sampleRate = 48000; auto o = sonora::createAudioWriter(f.toStdString(), w, &e); std::vector<float> x(9600, 0.25f); CHECK(o && o->write(x.data(), x.size() / 2) && o->close()); };
  const auto song = d.filePath("stick/song.wav"), sfz = d.filePath("kit/map/kit.sfz"); wav(song); wav(d.filePath("kit/samples/a.wav")); QDir().mkpath(d.filePath("kit/map")); { QFile f(sfz); CHECK(f.open(QIODevice::WriteOnly)); f.write("<control> default_path=../samples/\n<region> sample=a.wav key=60\n"); }
  s.edit("files", [&] { auto* x = findStrip(s.root(), a); x->instrument = {}; x->instrument.id = "osg.playback"; x->instrument.file = song.toStdString(); auto* y = findStrip(s.root(), b); y->instrument = {}; y->instrument.id = "sonora.sampler"; y->instrument.file = sfz.toStdString(); });
  QString e; const auto at = d.filePath("Show.concert"); CHECK(s.save(at, &e)); r.act("newPatch"); s.autosave(); CHECK(!QFileInfo::exists(dataDir("autosave") + "/session.concert/media")); CHECK(QFile::remove(song)); QDir(d.filePath("kit")).removeRecursively(); CHECK(s.save(at, &e)); CHECK(s.save(at, &e));
  Session t; CHECK(t.open(at, &e)); const auto kept = q(t.slot(a, -1)->file); CHECK(QFileInfo(kept).canonicalFilePath().startsWith(QFileInfo(at).canonicalFilePath()) && QFileInfo::exists(kept)); const auto kit = t.slot(b, -1)->file; CHECK(sonora::dsp::sfzSamples(kit).size() == 1 && QFileInfo::exists(q(sonora::dsp::sfzSamples(kit)[0]))); CHECK(!t.dirty());
  t.node().name = "Renamed"; CHECK(t.save(at, &e)); { Session v; CHECK(v.open(at, &e) && v.root().name == "Show" && QFileInfo::exists(q(v.slot(a, -1)->file))); } CHECK(QDir(d.path()).entryList({".*"}, QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty());   // while its own track is open
  const auto more = d.filePath("Copy.concert"); CHECK(t.save(more, &e)); Session u; CHECK(u.open(more, &e)); const auto k2 = u.slot(b, -1)->file; CHECK(k2 != kit && QFileInfo::exists(q(sonora::dsp::sfzSamples(k2).at(0))));
  wav(d.filePath("secret.wav")); { QFile f(q(k2)); CHECK(f.open(QIODevice::Append)); f.write("<region> sample=../../../../../secret.wav key=61\n<region> sample=../../../../secret.wav key=62\n<region> sample=../../../../../../secret.wav key=63\n"); } CHECK(u.save(d.filePath("Third.concert"), &e)); QDirIterator i(d.filePath("Third.concert"), {"secret*"}, QDir::Files, QDirIterator::Subdirectories); CHECK(!i.hasNext());
  bool near = false; for (auto& x : sonora::dsp::sfzSamples(k2)) near |= QFileInfo::exists(q(x)) && x.find("secret") != std::string::npos; CHECK(near);   // it was within reach
  { Rig o("Bare Stage"); o.act("instrumentStrip"); const std::string z = o.s.strip()->uid; o.s.edit("import", [&] { auto& y = findStrip(o.s.root(), z)->instrument; y = {}; y.id = "sonora.sampler"; y.file = k2; }); CHECK(o.s.save(d.filePath("Fourth.concert"), &e));   // as in an imported patch
    QDirIterator j(d.filePath("Fourth.concert"), {"secret*"}, QDir::Files, QDirIterator::Subdirectories); CHECK(!j.hasNext()); QDirIterator k(d.filePath("Fourth.concert"), {"a.wav"}, QDir::Files, QDirIterator::Subdirectories); CHECK(k.hasNext()); }
}
struct Windowed : sonora::Processor, EditedAware {   // like a plug-in with a window of its own
  uint8_t sound = 1; bool touched = false; void turn(uint8_t v) { sound = v; touched = true; }
  void prepare(double, int) override {} void process(sonora::AudioBuf&, const sonora::AudioBuf*, const sonora::MidiBuf&, sonora::MidiBuf&, const sonora::TransportInfo&) override {}
  int paramCount() const override { return 0; } sonora::ParamInfo paramInfo(int) const override { return {}; } void setParam(int, float) override {} float getParam(int) const override { return 0; }
  size_t saveState(uint8_t* b, size_t n) const override { if (b && n) *b = sound; return 1; } bool loadState(const uint8_t* b, size_t n) override { if (n) sound = *b; return n > 0; }
  bool takeEdited() override { return std::exchange(touched, false); } bool ownsState() const override { return true; }
};
static void round16() {
  sonora::ProcessorRegistry::add({"test.windowed", "Test", "Windowed", true, []() -> std::unique_ptr<sonora::Processor> { return std::make_unique<Windowed>(); }});
  Rig r("Bare Stage"); auto& s = r.s; r.act("instrumentStrip"); const std::string a = s.strip()->uid;
  s.edit("in", [&] { auto& x = findStrip(s.root(), a)->instrument; x = {}; x.id = "test.windowed"; x.name = "W"; }); auto now = [&] { return dynamic_cast<Windowed*>(s.engine.processor(a, -1).get()); };
  auto rename = [&](const char* n) { s.edit("rename", [&] { s.node().name = n; }); };
  now()->turn(5); s.captureAll(); now()->turn(6); rename("x"); wait(150); CHECK(now()->sound == 6);          // another edit leaves its sound alone
  now()->turn(7); s.captureAll(); s.undo(); wait(150); CHECK(now()->sound == 7); now()->turn(8); s.redo(); wait(150); CHECK(now()->sound == 8);
  s.edit("preset", [&] { s.slot(a, -1)->state = {20}; }); wait(150); CHECK(now()->sound == 20); s.undo(); wait(150); CHECK(now()->sound == 8); s.redo(); wait(150); CHECK(now()->sound == 20);   // an edit of ours is undone
  now()->turn(9); auto* b = [&] { for (auto* x : r.w.findChildren<SlotButton*>()) if (x->strip == a && x->slot == -1) return x; return (SlotButton*)nullptr; }(); CHECK(b); if (b) { b->clear(); wait(150); CHECK(!now()); s.undo(); wait(150); CHECK(now() && now()->sound == 9); }
  // notes: of the patch on the stage, and of a strip
  s.edit("text", [&] { s.node().text = "Verse one\nC  G  Am"; findStrip(s.root(), a)->text = "left hand"; ScreenControl c; c.uid = "lyrics"; c.type = ControlType::ParamText; c.w = 400; c.h = 200; s.root().layout.controls.push_back(c); Mapping m; m.kind = Mapping::DoAction; m.action = Action::PatchNotes; s.node().mappings["lyrics"] = {m}; });
  wait(150); const auto v = r.w.stage->view(*s.control("lyrics")); CHECK(v.wrap && v.text == "Verse one\nC  G  Am"); if (qEnvironmentVariableIsSet("SHOTS")) { QImage im(400, 200, QImage::Format_ARGB32); im.fill(Qt::black); { QPainter p(&im); paintControl(p, *s.control("lyrics"), v); } im.save(qEnvironmentVariable("SHOTS") + "/notes.png"); } s.selectStrip(a); wait(150); auto* n = r.w.inspector->findChild<QPlainTextEdit*>("strip:" + q(a) + ":notes"); CHECK(n && n->toPlainText() == "left hand");
  QTemporaryDir d; QString e; const auto at = d.filePath("N.concert"); CHECK(s.save(at, &e)); Session t; CHECK(t.open(at, &e)); auto* k = findStrip(t.root(), a); CHECK(k && k->text == "left hand"); const auto ms = t.node().mappings.find("lyrics"); CHECK(ms != t.node().mappings.end() && ms->second.size() == 1 && ms->second[0].action == Action::PatchNotes);
}
static void round17() {
  Rig r("Bare Stage"); auto& s = r.s; auto& l = *r.w.patches; r.act("instrumentStrip"); const std::string a = s.strip()->uid, first = s.node().uid;
  // a mapped fader moved and saved stays where it is when something else is undone; an edit of the level itself is undone
  s.edit("map", [&] { ScreenControl c; c.uid = "f"; c.type = ControlType::FaderV; c.hw.type = Assignment::Cc; c.hw.number = 21; s.root().layout.controls.push_back(c); Mapping m; m.strip = a; s.node().mappings["f"] = {m}; });
  auto gain = [&] { return findStrip(s.root(), a)->gain; }; auto fader = [&](int v) { midi(s, 0xB0, 21, v); CHECK(until([&] { return std::fabs(s.engine.controlValue("f") - float(v) / 127) < 0.01f; })); };
  fader(100); s.edit("rename", [&] { s.node().name = "Strings"; }); fader(20); s.captureAll(); const float low = gain(); CHECK(low < 0.5f); s.undo(); wait(); CHECK(gain() == low); s.redo(); CHECK(gain() == low);
  s.setGain(a, 0.9f); s.undo(); CHECK(gain() == low);
  // a patch with a shared instrument takes it along; inside the concert it goes on sharing
  s.edit("sound", [&] { findStrip(s.root(), a)->instrument.id = "sonora.organ"; }); s.selectStrip(a); r.w.strips->copySelected(); r.act("newPatch"); s.selectNode(s.node().uid); r.w.strips->paste(true); const std::string b = s.strip()->uid, second = s.node().uid; CHECK(findStrip(s.root(), b)->aliasOf == a);
  QTemporaryDir d; QString e; s.selectNode(second); CHECK(l.exportFile(d.filePath("B.patch"), &e)); { std::string x; auto n = readPatch(d.filePath("B.patch").toStdString(), &x); CHECK(n); bool has = false; if (n) for (auto& k : n->strips) has |= k->instrument.id == "sonora.organ" && k->aliasOf.empty(); CHECK(has); }
  l.copy(); l.paste(); wait(); { bool shares = false; for (auto& k : s.node().strips) shares |= k->aliasOf == a && k->instrument.id.empty(); CHECK(shares); }
  s.selectNode(second); l.copy(); s.selectStrip(b); r.w.strips->copySelected(); { Rig o("Bare Stage"); o.w.patches->paste(); wait(); bool own = false; for (auto& k : o.s.node().strips) own |= k->instrument.id == "sonora.organ" && k->aliasOf.empty(); CHECK(own); o.w.strips->paste(); CHECK(o.s.strip() && o.s.strip()->instrument.id == "sonora.organ" && o.s.strip()->aliasOf.empty()); }
  // strips stay on their level
  const std::string master = [&] { for (auto& k : s.root().strips) if (k->type == StripType::Master) return k->uid; return std::string(); }(); CHECK(!master.empty()); r.w.strips->moveStrip(master, b); CHECK(s.ownerOf(master) == &s.root());
  // typing plays only the patch that is meant
  s.selectNode(first); s.edit("names", [&] { s.node().name = "Strings"; pathTo(s.root(), second).back()->name = "Strat clean"; }); QStringList played; QObject::connect(&s, &Session::selectionChanged, &l, [&] { played << q(s.node().name); });
  auto type = [&](int k, const char* t) { QKeyEvent x(QEvent::KeyPress, k, {}, t); l.typeName(x); }; s.selectNode(s.root().uid); played.clear(); type(Qt::Key_F, "f"); type(Qt::Key_S, "s"); type(Qt::Key_T, "t"); type(Qt::Key_R, "r"); CHECK(played.isEmpty()); type(Qt::Key_I, "i"); CHECK(s.node().uid == first && played.count("Strings") == played.size()); type(Qt::Key_Return, "");
}
static void round18() {
  Rig r("Bare Stage"); auto& s = r.s; auto& l = *r.w.patches; r.act("instrumentStrip"); const std::string a = s.strip()->uid, first = s.node().uid; QTemporaryDir d; QString e;
  auto returns = [](Session& x, int bus) { std::vector<Strip*> v; for (auto& k : x.root().strips) if (k->type == StripType::Aux && k->input == bus) v.push_back(k.get()); return v; };
  // through bus 3, whose return has an effect and goes on to bus 4; the patch maps a control to the return
  s.edit("bus", [&] { auto* x = findStrip(s.root(), a); x->outputIsBus = true; x->output = 3; addReturn(s, a, 3); auto* k = returns(s, 3)[0]; Slot fx; fx.id = "sonora.delay"; k->audioFx = {fx}; k->sends.push_back({4, 1}); addReturn(s, a, 4); Mapping m; m.strip = k->uid; s.node().mappings["f"] = {m}; });
  const std::string home = returns(s, 3)[0]->uid; CHECK(l.exportFile(d.filePath("B.patch"), &e));
  { Rig o("Bare Stage"); CHECK(o.w.patches->importFile(d.filePath("B.patch"), &e)); const auto v = returns(o.s, 3); CHECK(v.size() == 1 && v[0]->audioFx.size() == 1 && !v[0]->lent && returns(o.s, 4).size() == 1); if (v.size() == 1) CHECK(o.s.node().mappings["f"].at(0).strip == v[0]->uid); for (auto& k : o.s.node().strips) CHECK(k->type != StripType::Aux);
    CHECK(o.w.patches->importFile(d.filePath("B.patch"), &e)); CHECK(returns(o.s, 3).size() == 1 && o.s.node().mappings["f"].at(0).strip == returns(o.s, 3)[0]->uid); o.act("undo"); o.act("undo"); CHECK(returns(o.s, 3).empty());
    s.selectStrip(a); r.w.strips->copySelected(); o.w.strips->paste(); CHECK(returns(o.s, 3).size() == 1); }
  s.selectNode(first); l.copy(); l.paste(); wait(); CHECK(returns(s, 3).size() == 1 && s.node().mappings["f"].at(0).strip == home); r.act("undo"); s.selectNode(first);
  // a sound loaded over a patch leaves its instrument to the strips that share it
  s.edit("sound", [&] { findStrip(s.root(), a)->instrument.id = "sonora.organ"; }); s.selectStrip(a); r.w.strips->copySelected(); r.act("newPatch"); r.w.strips->paste(true); const std::string b = s.strip()->uid; s.selectNode(first); auto* lib = r.w.findChild<LibraryView*>(); CHECK(lib);
  if (lib) { QTreeWidgetItem* i = lib->tree->topLevelItem(1)->child(0); CHECK(i && lib->load(i, false)); CHECK(!findStrip(s.root(), a)); auto* x = findStrip(s.root(), b); CHECK(x && x->aliasOf.empty() && x->instrument.id == "sonora.organ"); r.act("undo"); CHECK(findStrip(s.root(), b)->aliasOf == a); }
  // the window of a graph goes on editing its own mapping
  s.edit("maps", [&] { for (const char* id : {"k1", "k2"}) { ScreenControl c; c.uid = id; c.type = ControlType::Knob; c.w = c.h = 80; s.root().layout.controls.push_back(c); Mapping m; m.strip = a; m.param = id[1] == '1' ? StripParam::Volume : StripParam::Pan; s.node().mappings[id] = {m}; } });
  s.selectControls({"k1"}); wait(150); QToolButton* g = nullptr; for (auto* x : r.w.inspector->findChildren<QToolButton*>()) if (x->accessibleName() == "Graph") g = x; CHECK(g); if (g) { g->click(); s.selectControls({"k2"}); wait(150); CurveEdit* c = nullptr; for (auto* x : r.w.findChildren<CurveEdit*>()) c = x; CHECK(c); if (c) emit c->edited({{0, 1}, {1, 0}}); CHECK(s.node().mappings["k1"][0].curve.size() == 2 && s.node().mappings["k2"][0].curve.empty()); if (c) c->window()->close(); }
  // Shift: the whole group; and a track that cannot be played is named
  s.edit("group", [&] { for (auto& id : {a, b}) { auto* x = findStrip(s.root(), id); x->aliasOf.clear(); x->instrument = {}; x->instrument.id = "osg.playback"; } }); auto p = s.engine.processor(a, -1); CHECK(p); if (!p) return; int group = 0, snap = 0; for (int i = 0; i < p->paramCount(); ++i) { const auto k = p->paramInfo(i); if (!std::strcmp(k.name, "Group")) group = k.id; if (!std::strcmp(k.name, "Snap")) snap = k.id; }
  auto of = [&](const std::string& id) { auto& m = s.slot(id, -1)->params; return m.count(snap) ? m[snap] : -1.f; }; s.setGroupParam(a, -1, snap, 1); CHECK(of(a) == 1 && of(b) == -1); s.setParam(a, -1, group, 2); s.setParam(b, -1, group, 2); s.setGroupParam(a, -1, snap, 3); CHECK(of(a) == 3 && of(b) == 3); r.act("undo"); CHECK(of(a) == 1 && of(b) == -1);
  CHECK(!s.missing({}).contains("gone.wav")); s.edit("file", [&] { s.slot(a, -1)->file = d.filePath("gone.wav").toStdString(); }); CHECK(s.missing({}).contains("gone.wav"));
}
static void round19() {
  sonora::DriverRegistry::Entry* e = nullptr; for (auto& x : sonora::DriverRegistry::audio()) if (x.name == "null") e = &x; CHECK(e); if (!e) return; const auto real = e->factory; e->factory = +[]() -> std::unique_ptr<sonora::IAudioDriver> { return std::make_unique<Shaky>(); };
  auto dev = [](const char* id, int in, int out) { sonora::AudioDeviceInfo d; d.id = id; d.name = std::string("The ") + id; d.inChannels = in; d.outChannels = out; return d; };
  const auto card = dev("card", 2, 2), laptop = dev("laptop", 0, 2), guitar = dev("guitar", 2, 0); QSettings st; Shaky::there = true;
  { // the default device goes: the sound moves on, says so, and comes back with the device
    Shaky::list = {card, laptop}; Rig r("Bare Stage", true); auto* a = r.w.findChild<QLabel*>("alert"); auto on = [&] { auto* d = r.s.engine.driver(); return d && d->isRunning() ? d->device(false).id : std::string(); }; CHECK(on() == "card" && r.s.audioNote().isEmpty());
    Shaky::list = {laptop}; Shaky::runs = false; CHECK(until([&] { return on() == "laptop"; }, 60000)); CHECK(until([&] { return a->isVisible() && a->text().contains("The card") && a->text().contains("The laptop"); }));
    const int n = Shaky::opened; wait(3500); CHECK(Shaky::opened == n); Shaky::list = {laptop, card}; CHECK(until([&] { return on() == "card"; }, 60000)); CHECK(r.s.audioNote().isEmpty());
    Shaky::list = {laptop}; Shaky::runs = false; CHECK(until([&] { return on() == "laptop"; })); QString err; CHECK(r.s.openAudio(&err) && r.s.audioNote().isEmpty()); }   // Apply: stay
  { // a chosen input that comes later
    st.setValue("audio/input", "guitar"); st.setValue("audio/inputName", "The guitar"); Shaky::list = {laptop}; Rig r("Bare Stage", true); CHECK(r.s.engine.driver()->inputChannels() == 0); r.act("audioStrip"); CHECK(r.s.audioNote().contains("The guitar"));
    SettingsDialog d(r.s, &r.w); auto* in = d.findChild<QComboBox*>("audioIn"); CHECK(in && in->currentData().toString() == "guitar" && in->currentText().contains("The guitar")); auto* go = d.findChild<QPushButton*>("applyAudio"); CHECK(go); if (go) go->click(); CHECK(QSettings().value("audio/input").toString() == "guitar" && QSettings().value("audio/inputName").toString() == "The guitar");
    Shaky::list = {laptop, guitar}; CHECK(until([&] { return r.s.engine.driver() && r.s.engine.driver()->inputChannels() == 2; })); CHECK(r.s.audioNote().isEmpty()); }
  for (const char* k : {"audio/input", "audio/output", "audio/inputName", "audio/outputName"}) QSettings().remove(k); Shaky::list.clear(); e->factory = real;
}
static void round20() {
  QTemporaryDir d; QString e; std::string err; auto returns = [](Node& n) { int k = 0; for (auto& x : n.strips) k += x->type == StripType::Aux; return k; };
  auto files = [](const QString& at, const QString& name) { QDirIterator i(at, {name}, QDir::Files, QDirIterator::Subdirectories); return i.hasNext() ? i.next() : QString(); };
  { // a damaged openstage.json is told, and what it named survives saving
    QFile w(d.filePath("tone.wav")); CHECK(w.open(QIODevice::WriteOnly)); w.write(QByteArray(4000, 1)); w.close(); const QString c = d.filePath("Broken.concert");
    { Rig r("Bare Stage"); r.act("instrumentStrip"); const auto a = r.s.strip()->uid; r.s.edit("x", [&] { auto& y = findStrip(r.s.root(), a)->instrument; y = {}; y.id = "osg.playback"; y.file = w.fileName().toStdString(); }); CHECK(r.s.save(c, &e) && !files(c + "/Media", "tone.wav").isEmpty()); }
    QFile j(c + "/openstage.json"); CHECK(j.open(QIODevice::ReadWrite) && j.resize(j.size() / 2)); const auto left = j.readAll(); j.close();
    Rig r("Bare Stage"); CHECK(r.w.openConcert(c) && r.s.doc().damaged && r.w.findChild<QMessageBox*>()); CHECK(r.s.save(c, &e)); CHECK(!files(c + "/Media-damaged", "tone.wav").isEmpty()); QFile k(c + "/openstage-damaged.json"); CHECK(k.open(QIODevice::ReadOnly) && k.readAll() == left);
    CHECK(r.s.save(c, &e) && !files(c + "/Media-damaged", "tone.wav").isEmpty()); auto again = readConcert(c.toStdString(), &err); CHECK(again && !again->damaged);
    QFile::remove(c + "/openstage.json"); auto bare = readConcert(c.toStdString(), &err); CHECK(bare && !bare->damaged); }
  { // several patches take the returns of their set along, and a selected set stays whole
    Rig r("Bare Stage"); auto& s = r.s; auto& l = *r.w.patches; l.addSet(); const std::string set = s.node().uid; l.addPatch(); const std::string p1 = s.node().uid; r.act("instrumentStrip"); const std::string a = s.strip()->uid; s.selectNode(p1); l.addPatch(); const std::string p2 = s.node().uid; r.act("instrumentStrip"); const std::string b = s.strip()->uid; std::string bus;
    s.edit("bus", [&] { auto x = std::make_unique<Strip>(); bus = x->uid = newUid(); x->type = StripType::Aux; x->input = 5; Slot f; f.id = "sonora.delay"; x->audioFx = {f}; Node& k = *pathTo(s.root(), set).back(); k.strips.push_back(std::move(x)); for (auto& i : {a, b}) { auto* y = findStrip(s.root(), i); y->outputIsBus = true; y->output = 5; } Mapping m; m.strip = bus; pathTo(s.root(), p2).back()->mappings["f"] = {m}; });
    auto pick = [&](std::vector<std::string> ids) { l.tree->clearSelection(); for (QTreeWidgetItemIterator t(l.tree); *t; ++t) if (std::find(ids.begin(), ids.end(), (*t)->data(0, Qt::UserRole).toString().toStdString()) != ids.end()) (*t)->setSelected(true); wait(); }; pick({p1, p2}); CHECK(l.selected().size() == 2 && l.exportFile(d.filePath("Two.patch"), &e));
    { Rig o("Bare Stage"); CHECK(o.w.patches->importFile(d.filePath("Two.patch"), &e)); CHECK(returns(o.s.root()) == 1); Strip* k = nullptr; for (auto& x : o.s.root().strips) if (x->type == StripType::Aux) k = x.get(); CHECK(k && k->input == 5 && k->audioFx.size() == 1 && !k->lent); Node& n = *o.s.root().children.back(); CHECK(n.kind == Node::Set && n.children.size() == 2 && returns(n) == 0 && returns(*n.children[0]) == 0 && returns(*n.children[1]) == 0); if (k && n.children.size() == 2) CHECK(n.children[1]->mappings["f"].at(0).strip == k->uid); }
    s.selectNode(s.root().uid); l.addPatch(); const std::string p3 = s.node().uid; r.act("instrumentStrip"); pick({set, p3}); CHECK(l.selected().size() == 2 && l.exportFile(d.filePath("Mixed.patch"), &e));
    { Rig o("Bare Stage"); const size_t had = o.s.root().children.size(); CHECK(o.w.patches->importFile(d.filePath("Mixed.patch"), &e)); CHECK(o.s.root().children.size() == had + 2); int whole = 0; for (auto& c : o.s.root().children) whole += c->kind == Node::Set && returns(*c) == 1 && c->children.size() == 2; CHECK(whole == 1); o.act("undo"); CHECK(o.s.root().children.size() == had); }
    pick({p1, p3}); s.selectNode(p3); pick({p1, p3}); l.combine(); wait(); CHECK(returns(s.root()) == 1 || returns(*pathTo(s.root(), set).back()) == 1); { const auto path = s.nodePath(); int reach = 0; for (auto* n : path) reach += returns(*n); CHECK(reach == 1 && s.node().strips.size() == 2); } }
  Rig r("Bare Stage"); auto& s = r.s; auto knob = [](const char* id, const char* name, float x) { ScreenControl c; c.uid = id; c.name = name; c.type = ControlType::Knob; c.x = x; c.y = 40; c.w = c.h = 80; return c; };
  { // a layout with other names: the same types in order, and what is left is counted
    Layout l; l.controls = {knob("n1", "Other", 0), knob("n2", "K2", 100)}; CHECK(writeLayout(l, d.filePath("L.layout").toStdString(), &err)); s.selectNode(s.root().uid);
    s.edit("k", [&] { s.root().layout.controls = {knob("k1", "K1", 0), knob("k2", "K2", 100), knob("k3", "K3", 200)}; Mapping m; m.kind = Mapping::DoAction; m.action = Action::Panic; for (auto* i : {"k1", "k2", "k3"}) s.root().mappings[i] = {m}; });
    int lost = 0; CHECK(layout::importFile(s, d.filePath("L.layout"), &e, &lost)); auto& c = s.layout().controls; CHECK(lost == 1 && c.size() == 2 && s.control("k1") && s.control("k1")->name == "Other" && s.control("k2") && s.control("k2")->name == "K2"); r.act("undo"); CHECK(s.layout().controls.size() == 3); }
  // minus on a mapping of the level above
  { std::string p; for (auto* n : patches(s.root())) { p = n->uid; break; } CHECK(!p.empty()); s.selectNode(p); s.selectControls({"k1"}); auto* m = r.w.findChild<MappingPanel*>(); CHECK(m); if (m) { m->show("k1"); QToolButton* minus = nullptr; for (auto* b : m->findChildren<QToolButton*>()) if (b->accessibleName() == "Remove the mapping") minus = b; CHECK(minus && m->list->count() == 1); if (minus) { minus->click(); auto i = s.node().mappings.find("k1"); CHECK(i != s.node().mappings.end() && i->second.empty() && s.root().mappings["k1"].size() == 1 && m->list->count() == 0); } } }
  // one control of a group, and the clipboard of the layout
  r.act("modeLayout"); wait(); s.selectControls({"k1", "k2"}); layout::group(s); s.selectControls({}); auto* g = r.w.stage; { const auto a = g->screenRect("k1").center(); const float x1 = s.control("k1")->x, x2 = s.control("k2")->x; drag(g, a, a + QPointF(0, 90), Qt::ControlModifier); wait(); CHECK(s.control("k1")->y > 60 && s.control("k2")->y == 40 && s.control("k2")->x == x2 && std::fabs(s.control("k1")->x - x1) < 1 && s.controls() == QStringList{"k1"} && s.control("k1")->group == s.control("k2")->group); }
  s.edit("hw", [&] { auto& h = s.control("k3")->hw; h.type = Assignment::Cc; h.number = 21; }); s.selectControls({"k3"}); r.act("cut"); CHECK(s.layout().controls.size() == 2); r.act("paste"); CHECK(s.layout().controls.size() == 3 && s.layout().controls.back().name == "K3" && s.layout().controls.back().hw.number == 21 && s.layout().controls.back().hw.type == Assignment::Cc); r.act("paste"); CHECK(s.layout().controls.size() == 4 && s.layout().controls.back().hw.type == Assignment::None);
}
static void round21() {
  Rig r("Bare Stage"); auto& s = r.s; r.act("instrumentStrip"); const auto id = s.strip()->uid; const auto p = s.node().uid; const size_t had = patches(s.root()).size();
  // nothing is deleted while performing
  for (const char* mode : {"modePerform", "modeFull"}) { r.act(mode); wait(); for (const char* a : {"delete", "cut", "paste", "duplicate", "newPatch"}) { r.act(a); } s.selectNode(p); r.act("delete"); CHECK(patches(s.root()).size() == had && findStrip(s.root(), id)); }
  r.act("modeEdit"); wait(); s.selectNode(p); r.act("duplicate"); CHECK(patches(s.root()).size() == had + 1); r.act("undo");
  // the activity light belongs to its device and channel
  s.selectNode(p); auto light = [](const char* id, const char* port, int ch) { ScreenControl c; c.uid = c.name = id; c.type = ControlType::MidiActivity; c.w = c.h = 50; c.hw.device = port; c.hw.channel = ch; return c; };
  s.edit("lights", [&] { for (auto& c : {light("mine", "Test keys", 1), light("other", "Other keys", 0), light("chan", "Test keys", 2), light("any", "", 0)}) s.layout().controls.push_back(c); }); wait(250);
  const auto lit = [&](const char* i) { auto* c = s.control(i); return c && s.engine.midiActive(c->hw.device, c->hw.channel); }; { QElapsedTimer t; t.start(); bool ok = false; while (!ok && t.elapsed() < 8000) { midi(s, 0xB0, 20, 5); s.engine.poll(); if (!s.engine.driver()) s.engine.render(nullptr, 0, nullptr, 0, 64); ok = lit("mine") && lit("any") && !lit("other") && !lit("chan"); } CHECK(ok); }
  CHECK(until([&] { return !lit("mine") && !lit("any"); }));
}
static void round22() {
  QTemporaryDir d; QString e; std::string err;
  { sonora::WriterSpec k; k.sampleRate = 48000; for (const char* n : {"song.wav", "Low C.WAV"}) { auto f = sonora::createAudioWriter(d.filePath(n).toStdString(), k, &err); CHECK(f); if (!f) return; std::vector<float> x(2 * 48000 * 4, .1f); CHECK(f->write(x.data(), x.size() / 2) && f->close()); } }
  auto text = [&](const char* n, const QByteArray& t) { QFile f(d.filePath(n)); CHECK(f.open(QIODevice::WriteOnly)); f.write(t); f.close(); return d.filePath(n).toStdString(); };
  { // the file goes when the document has none
    Rig r("Bare Stage"); auto& s = r.s; r.act("instrumentStrip"); const auto id = s.strip()->uid; s.edit("play", [&] { auto& y = findStrip(s.root(), id)->instrument; y = {}; y.id = "osg.playback"; }); auto len = [&] { auto* p = dynamic_cast<PlaybackApi*>(s.engine.processor(id, -1).get()); return p ? p->length() : -1.; };
    auto load = [&] { s.edit("load", [&] { s.slot(id, -1)->file = d.filePath("song.wav").toStdString(); }); }; load(); CHECK(until([&] { return len() > 3.9; })); r.act("undo"); CHECK(len() == 0); r.act("redo"); CHECK(until([&] { return len() > 3.9; }));
    auto* w = r.w.openPlugin(q(id), -1); CHECK(w); if (!w) return; wait(); auto* none = w->findChild<QPushButton*>("removeFile"); CHECK(none && until([&] { return none->isEnabled(); })); if (none) none->click(); CHECK(s.slot(id, -1)->file.empty() && len() == 0); r.act("undo"); CHECK(until([&] { return len() > 3.9; }));
    // a marker by its name, and a typed value
    w->close(); wait(); w = r.w.openPlugin(q(id), -1); /* the old one draws itself again on the new plug-in */ auto* wave = w ? w->findChild<QWidget*>("waveform") : nullptr; auto* pb = dynamic_cast<PlaybackApi*>(s.engine.processor(id, -1).get()); CHECK(wave && pb); if (!wave || !pb) return; pb->setMarkers({{"A", 0}, {"B", 2}}); auto at = [&](double t) { return until([&] { return std::fabs(pb->position() - t) < .02; }); };
    mouse(wave, QEvent::MouseButtonPress, {wave->width() * .75, wave->height() - 28.}); mouse(wave, QEvent::MouseMove, {wave->width() * .76, wave->height() - 28.}); CHECK(at(2)); mouse(wave, QEvent::MouseButtonPress, {wave->width() * .75, 40}); CHECK(at(3));
    int tempo = -1; auto pr = s.engine.processor(id, -1); for (int i = 0; i < pr->paramCount(); ++i) if (const auto k = pr->paramInfo(i); !std::strcmp(k.name, "File Tempo")) tempo = k.id; auto* v = w->findChild<QLabel*>(QString("value:%1").arg(tempo)); CHECK(v); if (!v) return;
    mouse(v, QEvent::MouseButtonPress, {5, 5}); auto* box = w->findChild<QDoubleSpinBox*>(QString("type:%1").arg(tempo)); CHECK(box); if (box) { box->setValue(93); key(box, Qt::Key_Return); } wait(); CHECK(s.slot(id, -1)->params[tempo] == 93 && pr->getParam(tempo) == 93 && !w->findChild<QDoubleSpinBox*>(QString("type:%1").arg(tempo))); }
  { // samples with other upper and lower case are found, missing ones are told
    Rig r("Bare Stage"); auto& s = r.s; r.act("instrumentStrip"); const auto id = s.strip()->uid; auto use = [&](const std::string& f) { s.edit("sfz", [&] { auto& y = findStrip(s.root(), id)->instrument; y = {}; y.id = "sonora.sampler"; y.file = f; }); return s.missing({"-"}); };
    CHECK(!use(text("ok.sfz", "<region> sample=low c.wav key=60\n<region> sample=*silence key=61\n")).contains("ok.sfz")); CHECK(use(text("part.sfz", "<region> sample=Low C.WAV key=60\n<region> sample=gone.wav key=61\n")).contains("part.sfz")); CHECK(s.engine.fileMissing(id, -1) == 2); CHECK(use(text("none.sfz", "<region> sample=gone.wav key=61\n")).contains("none.sfz")); CHECK(s.engine.fileMissing(id, -1) == 1);
    use(d.filePath("ok.sfz").toStdString()); CHECK(s.save(d.filePath("Case.concert"), &e)); QDirIterator i(d.filePath("Case.concert"), {"*.WAV"}, QDir::Files, QDirIterator::Subdirectories); CHECK(i.hasNext()); auto back = readConcert(d.filePath("Case.concert").toStdString(), &err); CHECK(back); if (back) { auto* k = findStrip(*back->root, id); CHECK(k && sonora::dsp::sfzSamples(k->instrument.file).size() == 1 && QFileInfo::exists(q(sonora::dsp::sfzSamples(k->instrument.file)[0]))); } }
  { // the second copy hands its concert over
    QTemporaryDir run; QStringList got; Single one(run.path()); CHECK(one.start({}) == Single::First); { Single two(run.path()); CHECK(two.start("x.concert", 200) == Single::Silent); }
    one.listen([&](const QString& f) { got << f; }); Single::Result res = Single::First; std::thread t([&] { Single two(run.path()); res = two.start(d.filePath("Case.concert"), 15000); }); CHECK(until([&] { return got.size() == 1; }, 60000)); t.join(); CHECK(res == Single::Handed && got == QStringList{QFileInfo(d.filePath("Case.concert")).absoluteFilePath()}); }
}
namespace { bool installed = false; int made = 0;
struct Late : sonora::Processor, EditedAware {   // a plug-in that is found later
  bool there = installed; Late() { ++made; }
  void prepare(double, int) override {} void process(sonora::AudioBuf&, const sonora::AudioBuf*, const sonora::MidiBuf&, sonora::MidiBuf&, const sonora::TransportInfo&) override {}
  int paramCount() const override { return 0; } sonora::ParamInfo paramInfo(int) const override { return {}; } void setParam(int, float) override {} float getParam(int) const override { return 0; }
  size_t saveState(uint8_t* b, size_t n) const override { if (b) std::memcpy(b, st.data(), std::min(n, st.size())); return st.size(); } bool loadState(const uint8_t* b, size_t n) override { st.assign(b, b + n); return true; } void reset() override {}
  bool absent() const override { return !there; } bool ownsState() const override { return there; } bool takeEdited() override { return false; } std::vector<uint8_t> st; }; }
static void round23() {
  { sonora::ProcessorRegistry::entries().push_back({"test.late", "Test", "Late", false, [] { return std::unique_ptr<sonora::Processor>(new Late); }});
    Rig r("Bare Stage"); auto& s = r.s; r.act("instrumentStrip"); const auto id = s.strip()->uid; s.edit("late", [&] { auto& y = findStrip(s.root(), id)->instrument; y = {}; y.id = "test.late"; y.state = {1, 2, 3}; });
    auto p = s.engine.processor(id, -1); CHECK(p && made == 1); s.engine.pluginsFound(); CHECK(s.engine.processor(id, -1) != p); installed = true; s.engine.pluginsFound(); auto now = s.engine.processor(id, -1); auto* l = dynamic_cast<Late*>(now.get()); CHECK(l && l->there && l->st == (std::vector<uint8_t>{1, 2, 3})); const int n = made; s.engine.pluginsFound(); CHECK(made == n && s.engine.processor(id, -1) == now); }
  { Rig r("Bare Stage"); auto& k = *r.w.shortcuts; auto* a = r.w.findChild<QAction*>("undo"); CHECK(a); if (!a) return; const auto was = k.sets();
    k.use(k.sets()[0]); k.assign(a, QKeySequence("Ctrl+Alt+F9")); const auto one = k.current(); k.use(k.sets()[0]); k.assign(a, QKeySequence("Ctrl+Alt+F10")); const auto two = k.current(); CHECK(one != two); k.use(one); CHECK(a->shortcut() == QKeySequence("Ctrl+Alt+F9")); k.duplicate(two); const auto three = k.current(); CHECK(three != two);
    for (auto& n : {one, two, three}) k.remove(n); CHECK(k.sets() == was); }
  { Rig r("Bare Stage"); auto& s = r.s; auto node = [](Node::Kind k, const char* n, bool skip) { auto x = std::make_unique<Node>(); x->kind = k; x->name = n; x->uid = std::string("n-") + n; x->skip = skip; x->hasProgram = true; return x; };
    s.edit("list", [&] { auto& c = s.root().children; c.clear(); for (auto [n, skip] : {std::pair{"S1", false}, {"S2", true}, {"S3", false}}) { auto x = node(Node::Set, n, skip); for (const char* p : {"a", "b", "c"}) x->children.push_back(node(Node::Patch, (std::string(n) + p).c_str(), !std::strcmp(p, "b"))); c.push_back(std::move(x)); } });
    auto go = [&](const char* from, const char* key) { s.selectNode(std::string("n-") + from); r.act(key); return s.engine.currentPatch(); };
    CHECK(go("S1b", "nextPatch") == "n-S1c"); CHECK(go("S1b", "prevPatch") == "n-S1a"); CHECK(go("S2b", "nextPatch") == "n-S3a"); CHECK(go("S2b", "prevPatch") == "n-S1c"); CHECK(go("S2a", "nextSet") == "n-S3a"); CHECK(go("S2a", "prevSet") == "n-S1a"); CHECK(go("S3c", "nextPatch") == "n-S3c"); CHECK(go("S1c", "nextSet") == "n-S3a");
    s.selectNode("n-S1"); wait(); CHECK(until([&] { return !r.w.inspector->findChild<QLabel*>("programTwice"); }, 60000)); s.selectNode("n-S1a"); wait(); CHECK(until([&] { return r.w.inspector->findChild<QLabel*>("programTwice") != nullptr; }, 60000)); }
}
static void round24() {
  { // the copy for a crash holds the fader as it stands, the open concert does not
    Rig r("Bare Stage"); auto& s = r.s; r.act("instrumentStrip"); const auto id = s.strip()->uid; s.edit("map", [&] { s.root().layout.controls.clear(); auto c = defaultControl(ControlType::FaderV); c.uid = "f"; s.root().layout.controls.push_back(c); Mapping m; m.kind = Mapping::Strip; m.strip = id; m.param = StripParam::Volume; s.root().mappings["f"] = {m}; });
    const float was = findStrip(s.root(), id)->gain; s.engine.setControl("f", .2f); wait(); CHECK(s.engine.stripGain(id) != was); s.autosave(); CHECK(findStrip(s.root(), id)->gain == was); s.edit("x", [&] { s.root().name = "x"; }); CHECK(s.engine.stripGain(id) != was); s.engine.resetControl("f"); CHECK(s.engine.stripGain(id) == was);
    s.engine.setControl("f", .2f); wait(); const float now = s.engine.stripGain(id); s.autosave(); Session after; std::string err; const auto k = after.recoverable(); CHECK(k); if (k) { auto d = readConcert(k->file.toStdString(), &err, true); CHECK(d); auto* x = d ? findStrip(*d->root, id) : nullptr; CHECK(x && std::fabs(x->gain - now) < 1e-4f); } }
  { // the list of markers follows the file
    QTemporaryDir d; std::string err; sonora::WriterSpec k; k.sampleRate = 48000; const auto f = d.filePath("song.wav").toStdString(); { auto w = sonora::createAudioWriter(f, k, &err); std::vector<float> x(2 * 48000 * 4, .1f); CHECK(w && w->write(x.data(), x.size() / 2) && w->close()); }
    Rig r("Bare Stage"); auto& s = r.s; r.act("instrumentStrip"); const auto id = s.strip()->uid; s.edit("map", [&] { auto& y = findStrip(s.root(), id)->instrument; y = {}; y.id = "osg.playback"; y.file = f; s.root().layout.controls.clear(); auto c = defaultControl(ControlType::Selector); c.uid = "l"; c.markers = true; s.root().layout.controls.push_back(c); });
    auto p = s.engine.processor(id, -1); auto* pb = dynamic_cast<PlaybackApi*>(p.get()); CHECK(pb && until([&] { return pb->length() > 3.9; }, 60000)); if (!pb) return; pb->setMarkers({{"A", 0}, {"B", 2}}); s.edit("map", [&] { Mapping m; m.kind = Mapping::Plugin; m.strip = id; m.slot = -1; for (int i = 0; i < p->paramCount(); ++i) if (!std::strcmp(p->paramInfo(i).name, "Next Marker")) m.paramId = p->paramInfo(i).id; s.root().mappings["l"] = {m}; });
    struct Paints : QObject { int n = 0; bool eventFilter(QObject*, QEvent* e) override { n += e->type() == QEvent::Paint; return false; } } paints; r.w.stage->installEventFilter(&paints); wait(400); const auto v = r.w.stage->view(*s.control("l")); CHECK(v.items.size() == 2 && v.items[0].current); paints.n = 0; wait(200); const int idle = paints.n; pb->locate(3); CHECK(until([&] { return paints.n > idle; }, 60000)); CHECK(idle == 0 && r.w.stage->view(*s.control("l")).items[1].current); }
}
static std::string testGain() {   // the plug-in that is built for tests
  auto& sc = tram::PluginScanner::instance(); bool done = false; auto c = QObject::connect(&sc, &tram::PluginScanner::finished, [&] { done = true; }); sc.scan({QCoreApplication::applicationDirPath() + "/testplugs"}); CHECK(until([&] { return done; })); QObject::disconnect(c);
  std::string uid; for (auto& p : sc.plugins()) if (p.name == "Tram Test Gain") uid = p.uid; CHECK(!uid.empty()); return uid;
}
static void round25() {
  const auto uid = testGain(); if (uid.empty()) return;
  QTemporaryDir d; QString e; Rig r("Bare Stage"); auto& s = r.s; r.act("instrumentStrip"); const auto id = s.strip()->uid, home = s.engine.currentPatch(); s.edit("fx", [&] { Slot x; x.id = "vst3:" + uid; x.name = "Gain"; findStrip(s.root(), id)->audioFx = {x}; });
  auto at = [&] { return s.engine.processor(id, 0)->getParam(7); }; auto is = [&](float v) { return until([&] { return std::fabs(at() - v) < 1e-3; }); }; CHECK(is(1));
  // undo goes to the value before, and an older value does not come back over what its own window did
  s.setParam(id, 0, 7, .6f); CHECK(is(.6f)); wait(100); s.setParam(id, 0, 9, 0); s.setParam(id, 0, 7, .4f); wait(100); r.act("undo"); CHECK(is(.6f)); r.act("undo"); r.act("undo"); CHECK(is(1)); r.act("redo"); CHECK(is(.6f));
  const QString f = d.filePath("Hosted.concert"); CHECK(s.save(f, &e)); CHECK(!s.dirty()); wait(2200); CHECK(!s.dirty());
  // it loads a sound of its own: the concert has changed
  auto tell = [&](float v) { s.engine.processor(id, 0)->setParam(9, v); s.captureStates(); }; tell(.5f); CHECK(until([&] { return s.dirty(); })); CHECK(is(.25f)); CHECK(s.save(f, &e)); CHECK(s.open(f, &e)); CHECK(is(.25f)); wait(300); CHECK(!s.dirty());
  wait(2200); CHECK(!s.dirty()); const int was = s.engine.processor(id, 0)->latencySamples(); tell(1); CHECK(until([&] { return s.dirty(); })); CHECK(until([&] { return s.engine.processor(id, 0)->latencySamples() != was; }));
  // a preset file is a step like any other, and mapped parameters return to it
  s.setParam(id, 0, 7, .5f); wait(100); Bytes b; { auto p = s.engine.processor(id, 0); b.resize(p->saveState(nullptr, 0)); b.resize(p->saveState(b.data(), b.size())); } { QFile o(d.filePath("Half.vstpreset")); CHECK(o.open(QIODevice::WriteOnly)); o.write(reinterpret_cast<const char*>(b.data()), qsizetype(b.size())); }
  s.setParam(id, 0, 7, .9f); s.edit("map", [&] { s.root().layout.controls.clear(); auto k = defaultControl(ControlType::Knob); k.uid = "k"; s.root().layout.controls.push_back(k); Mapping m; m.kind = Mapping::Plugin; m.strip = id; m.slot = 0; m.paramId = 7; s.root().mappings["k"] = {m}; }); wait(100);
  auto* w = r.w.openPlugin(q(id), 0); CHECK(w); if (!w) return; w->openPresetFile(d.filePath("Half.vstpreset")); CHECK(is(.5f)); s.engine.setControl("k", .1f); CHECK(is(.1f)); r.act("newPatch"); wait(); s.selectNode(home); CHECK(is(.5f)); r.act("undo"); r.act("undo"); CHECK(is(.9f));
  s.setParam(id, 0, 7, .7f); s.engine.setControl("k", .1f); s.engine.resetControl("k"); CHECK(is(.7f));
  // saving over a preset asks
  w = r.w.openPlugin(q(id), 0); CHECK(w); if (!w) return; CHECK(w->savePreset("Lead")); QAction* save = nullptr; for (auto* a : w->findChildren<QAction*>()) if (a->text() == "Save preset...") save = a; CHECK(save); if (!save) return;
  auto name = [&](const char* n) { save->trigger(); auto* in = w->findChild<QInputDialog*>(); CHECK(in); if (in) { in->setTextValue(n); in->accept(); } wait(); return w->findChild<QMessageBox*>("replacePreset"); }; auto file = [&](const char* n) { QFile o(w->presetDir() + "/" + n + ".json"); return o.open(QIODevice::ReadOnly) ? o.readAll() : QByteArray(); };
  const auto first = file("Lead"); s.setParam(id, 0, 7, .3f); wait(100); auto* box = name(" lead "); CHECK(box && file("Lead") == first); if (box) box->reject(); wait(); CHECK(file("Lead") == first); CHECK(!name("Other") && !file("Other").isEmpty()); box = name("Lead"); CHECK(box); if (box) box->button(QMessageBox::Yes)->click(); wait(); CHECK(file("Lead") != first);
  QDir(w->presetDir()).removeRecursively();
}
static void round26() {   // undo of something else leaves alone what was set in the plug-in's own window
  const auto uid = testGain(); if (uid.empty()) return; Rig r("Bare Stage"); auto& s = r.s; r.act("instrumentStrip"); const auto id = s.strip()->uid; s.edit("fx", [&] { Slot x; x.id = "vst3:" + uid; x.name = "Gain"; findStrip(s.root(), id)->audioFx = {x}; });
  auto is = [&](float v) { return until([&] { return std::fabs(s.engine.processor(id, 0)->getParam(7) - v) < 1e-3; }); }; const float gain = findStrip(s.root(), id)->gain;
  s.setParam(id, 0, 7, .6f); s.edit("level", [&] { findStrip(s.root(), id)->gain = .5f; }); s.engine.processor(id, 0)->setParam(7, .2f); wait(100); r.act("undo"); CHECK(findStrip(s.root(), id)->gain == gain && is(.2f)); r.act("redo"); CHECK(findStrip(s.root(), id)->gain == .5f && is(.2f)); r.act("undo"); r.act("undo"); CHECK(is(1));
}
static void stage() {
  Rig r("Keyboard Rig", true); auto* st = r.w.stage; r.act("modePerform"); CHECK(!r.w.patches->isVisible() && st->isVisible()); const auto kid = r.ctl(ControlType::Keyboard)->uid; const QRectF k = st->screenRect(q(kid)); const QPointF p(k.center().x(), k.bottom() - 8);
  mouse(st, QEvent::MouseButtonPress, p); CHECK(until([&] { return !r.s.engine.heldNotes(kid).empty(); })); float pk[2] = {}; CHECK(until([&] { r.s.engine.masterMeter(pk); return pk[0] > .001f; }, 60000)); mouse(st, QEvent::MouseButtonRelease, p); CHECK(until([&] { return r.s.engine.heldNotes(kid).empty(); }));
  auto* c = r.ctl(ControlType::Smart); const auto id = c->uid; const auto a = st->screenRect(q(id)).center(); const float was = r.s.engine.controlValue(id); drag(st, a, a + QPointF(0, 60)); wait(80); CHECK(std::fabs(r.s.engine.controlValue(id) - was) > .05f); mouse(st, QEvent::MouseButtonPress, a, Qt::AltModifier); mouse(st, QEvent::MouseButtonRelease, a); wait(80); CHECK(std::fabs(r.s.engine.controlValue(id) - was) < .02f);
  st->setFocus(); key(st, Qt::Key_Down); wait(); CHECK(patches(r.s.root())[1]->uid == r.s.engine.currentPatch()); r.act("modeEdit"); r.act("modeFull"); key(st, Qt::Key_Escape); wait(); CHECK(r.w.mode() == MainWindow::EditMode);
}
static void layoutMode() {
  Rig r("Bare Stage"); r.act("modeLayout"); auto* st = r.w.stage; const size_t n = r.s.layout().controls.size(); layout::add(r.s, {defaultControl(ControlType::Knob)}, {1300, 500}); wait(); CHECK(r.s.layout().controls.size() == n + 1); const QString id = r.s.controls().value(0); const float x = r.s.control(id)->x;
  const auto c = st->screenRect(id).center(); drag(st, c, c + QPointF(-60, 30)); wait(); CHECK(r.s.control(id)->x < x - 40); r.act("undo"); CHECK(r.s.control(id)->x == x); r.act("duplicate"); const QString two = r.s.controls().value(0); r.s.selectControls({id, two}); r.act("alignTop"); CHECK(r.s.control(id)->y == r.s.control(two)->y); r.act("group"); CHECK(!r.s.control(id)->group.empty()); r.act("ungroup"); CHECK(r.s.control(id)->group.empty());
  r.s.selectControls({id}); r.act("learn"); midi(r.s, 0xB2, 21, 64); CHECK(until([&] { return r.s.control(id)->hw.type == Assignment::Cc; })); CHECK(r.s.control(id)->hw.number == 21); r.act("learn"); r.s.selectControls({two}); r.act("delete"); CHECK(!r.s.control(two));
}
static void strips() {
  Rig r("Bare Stage"); r.act("instrumentStrip"); const auto id = r.s.node().strips[0]->uid; auto st = [&]() -> Strip& { return *findStrip(r.s.root(), id); }; auto slot = [&](int i) { return r.w.strips->findChild<SlotButton*>(QString("slot:%1:%2").arg(q(id)).arg(i)); };
  slot(-1)->choose("sonora.synth", "Synth"); wait(); slot(0)->choose("sonora.delay", "Delay"); wait(); slot(1)->choose("sonora.reverb", "Reverb"); wait(); CHECK(st().audioFx.size() == 2 && r.s.engine.processor(id, -1)); slot(1)->move(-1); wait(); CHECK(st().audioFx[0].id == "sonora.reverb"); slot(0)->bypass(); wait(); CHECK(st().audioFx[0].bypass); slot(1)->clear(); wait(); CHECK(st().audioFx.size() == 1);
  r.s.edit("foreign", [&] { Slot f; f.id = "foreign"; f.name = "Some Delay"; f.state = {'U', 'C', 'u', 'A', 9}; st().audioFx.push_back(f); }); wait(); CHECK(!r.w.openPlugin(q(id), 1)); slot(1)->choose("sonora.delay", "Delay"); wait(); CHECK(st().audioFx[1].id == "sonora.delay" && st().audioFx[1].state.size() == 5);
  int seen = 0; for (auto& i : sonora::ProcessorRegistry::list()) { if (i.id.rfind("sonora.", 0) && i.id.rfind("osg.", 0)) continue; const int b = isMidiFx(i.category) ? 100 : 0; r.s.edit("put", [&] { auto& v = b ? st().midiFx : st().audioFx; v.resize(1); v[0] = {}; v[0].id = i.id; v[0].name = i.id; }); wait(5); if (auto* w = r.w.openPlugin(q(id), b)) { w->grab(); ++seen; w->close(); wait(5); } else { ++fails; std::printf("no window: %s\n", i.id.c_str()); } } CHECK(seen > 30);
}
static void inspectors() {
  Rig r; auto& in = *r.w.inspector; auto each = [&] { for (int i = 0; i < in.tabs->count(); ++i) { in.tabs->setCurrentIndex(i); wait(5); } }; each(); r.s.selectNode(std::string(r.s.root().uid)); wait(); each(); r.s.selectNode(r.uid("Bass and Tines").toStdString()); wait(); each(); r.s.selectStrip(std::string(r.s.node().strips[0]->uid)); wait(); each();
  r.s.selectControls({q(r.ctl(ControlType::Smart)->uid)}); wait(); each(); Mapping a; a.kind = Mapping::DoAction; a.action = Action::NextPatch; in.mapping->assign(a); wait(); const auto& v = r.s.node().mappings[r.ctl(ControlType::Smart)->uid]; CHECK(std::any_of(v.begin(), v.end(), [](auto& x) { return x.action == Action::NextPatch; }));
  r.act("modeLayout"); for (int t = 0; t < int(ControlType::Count); ++t) { layout::add(r.s, {defaultControl(ControlType(t))}, {400, 400}); wait(10); } r.w.grab();
}
static void files() {
  QTemporaryDir d; Rig r; QString e; const QString f = d.filePath("Show.concert"); r.act("newPatch"); CHECK(r.s.dirty()); CHECK(r.s.save(f, &e)); CHECK(!r.s.dirty()); const auto names = r.names(); r.act("newPatch"); r.s.autosave(); { Session after; const auto rec = after.recoverable(); CHECK(rec && rec->original == f); if (rec) CHECK(after.recover(&e) && patches(after.root(), true).size() == size_t(names.size()) + 1); after.discardRecovery(); }
  CHECK(r.w.openConcert(f)); CHECK(r.names() == names); CHECK(!r.w.openConcert(d.filePath("none.concert"))); wait(); if (auto* m = r.dialog<QMessageBox>()) m->close(); for (auto& t : templateNames()) { Session x, y; x.create(t); CHECK(x.save(d.filePath(t + ".concert"), &e) && y.open(d.filePath(t + ".concert"), &e)); CHECK(y.root().layout.controls.size() == x.root().layout.controls.size()); }
  for (size_t i = 0; i < factorySounds().size(); ++i) { const auto n = makeSound(int(i)); for (auto& s : n->strips) for (auto* v : {&s->audioFx, &s->midiFx}) for (auto& x : *v) CHECK(sonora::ProcessorRegistry::create(x.id)); } CHECK(factorySounds().size() >= 40);
}
static void windows() {
  Rig r; r.act("midiMonitor"); auto* mm = r.dialog<MidiMonitor>(); CHECK(mm); if (mm) { midi(r.s, 0x90, 60, 100); midi(r.s, 0x80, 60, 0); CHECK(until([&] { return mm->rows() >= 2; })); mm->close(); } r.act("tuner"); CHECK(r.s.engine.tunerOn()); r.act("tuner"); CHECK(!r.s.engine.tunerOn()); r.act("settings"); auto* s = r.dialog<SettingsDialog>(); CHECK(s && s->tabs->count() == 6); if (s) s->close();
  std::map<QString, QString> used; for (auto* a : r.w.shortcuts->actions()) for (auto& k : a->shortcuts()) { auto& o = used[k.toString()]; if (!o.isEmpty()) { ++fails; std::printf("same key: %s %s\n", qPrintable(o), qPrintable(a->objectName())); } o = a->objectName(); } auto* np = r.w.action("newPatch"); CHECK(r.w.shortcuts->assign(np, QKeySequence("Ctrl+J")) && np->shortcut() == QKeySequence("Ctrl+J"));
}
int main(int argc, char** argv) {
  static const std::vector<std::pair<const char*, void (*)()>> groups{{"patches", patchList}, {"round1", round1}, {"round2", round2}, {"round3", round3}, {"round4", round4}, {"round5", round5}, {"round6", round6}, {"round7", round7}, {"round8", round8}, {"round9", round9}, {"round10", round10}, {"round11", round11}, {"round12", round12}, {"round13", round13}, {"round14", round14}, {"round15", round15}, {"round16", round16}, {"round17", round17}, {"round18", round18}, {"round19", round19}, {"round20", round20}, {"round21", round21}, {"round22", round22}, {"round23", round23}, {"round24", round24}, {"round25", round25}, {"round26", round26}, {"stage", stage}, {"layout", layoutMode}, {"strips", strips}, {"inspectors", inspectors}, {"files", files}, {"windows", windows}};
  qputenv("QT_QPA_PLATFORM", "offscreen"); QTemporaryDir home; for (auto [k, v] : {std::pair{"XDG_CONFIG_HOME", "/c"}, {"XDG_DATA_HOME", "/d"}}) { QDir().mkpath(home.path() + v); qputenv(k, (home.path() + v).toUtf8()); }
  QApplication app(argc, argv); app.setOrganizationName("OpenStage"); app.setApplicationName(argc > 1 ? QString("OpenStage test ") + argv[1] : QString("OpenStage"));   // the XDG folders above count on Linux only; elsewhere the groups would share settings and recovery
  QSettings::setDefaultFormat(QSettings::IniFormat); if (argc > 1) QSettings().clear(); app.setQuitOnLastWindowClosed(false);
  if (argc < 2) { std::vector<std::unique_ptr<QProcess>> ps; for (auto& g : groups) { ps.push_back(std::make_unique<QProcess>()); ps.back()->setProcessChannelMode(QProcess::ForwardedChannels); ps.back()->start(app.applicationFilePath(), {g.first}); }
    for (size_t i = 0; i < ps.size(); ++i) { const bool ok = ps[i]->waitForFinished(60000) && ps[i]->exitStatus() == QProcess::NormalExit && !ps[i]->exitCode(); if (!ok) { ++fails; ps[i]->kill(); ps[i]->waitForFinished(2000); } std::printf("%-11s %s\n", groups[i].first, ok ? "ok" : "FAILED"); } return fails != 0; }
  applyLook(app); for (auto& g : groups) if (!std::strcmp(argv[1], g.first)) { g.second(); return fails != 0; } std::puts("no such group"); return 2;
}
