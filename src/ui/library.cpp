#include "ui/strips.h"
#include "library.h"
#include <QDir>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QTreeWidget>
#include "format/concert_file.h"
#include "look.h"
#include "sonora/processor_registry.h"

namespace osg::ui {
namespace {
using P = std::vector<std::pair<int, float>>;
struct Fx { const char* id; P p; };
struct Lay { const char* name; const char* inst; const char* icon; P p; std::vector<Fx> fx; int lo = 0, hi = 127, transpose = 0; float gain = 1; };
struct Snd { const char* cat; const char* name; std::vector<Lay> layers; };

// Parameter numbers are those of the processors in engine/dsp.
const Fx Room{"sonora.reverb", {{0, .7f}, {1, .9f}, {2, 5}, {8, 14}}}, Hall{"sonora.reverb", {{0, 1.4f}, {1, 3.2f}, {2, 25}, {8, 26}}}, Cloud{"sonora.reverb", {{0, 2.2f}, {1, 8}, {2, 40}, {5, 60}, {8, 45}}},
    Plate{"sonora.convreverb", {{0, 22}, {2, 1.8f}, {5, 1}}}, Wide{"sonora.chorus", {{0, .6f}, {1, 3.5f}, {4, 100}, {5, 45}}}, Echo{"sonora.delay", {{0, 1}, {3, 3}, {4, 3}, {5, 32}, {8, 22}}},
    Slap{"sonora.delay", {{0, 2}, {1, 115}, {2, 122}, {5, 12}, {8, 18}, {10, 30}}}, Swirl{"sonora.phaser", {{0, .35f}, {1, 65}, {4, 4}, {5, 45}}}, Turn{"sonora.rotary", {{0, 1}, {8, 4}}},
    Fast{"sonora.rotary", {{0, 2}, {8, 6}}}, Shake{"sonora.tremolo", {{0, 5.2f}, {1, 45}, {3, 180}}}, Tame{"sonora.comp", {{0, -20}, {1, 3}, {2, 12}, {3, 140}, {5, 3}}};
const std::vector<Snd>& sounds() {
  static const std::vector<Snd> v{
      {"Pianos", "Rehearsal Upright", {{"Piano", "sonora.piano", "keys", {{2, .48f}, {3, .55f}, {4, 3.5f}, {7, .7f}}, {Room}}}},
      {"Pianos", "Front Row Grand", {{"Piano", "sonora.piano", "keys", {{1, 9}, {2, .62f}, {6, .8f}}, {Hall}}}},
      {"Pianos", "Felt and Dust", {{"Piano", "sonora.piano", "keys", {{2, .2f}, {3, .15f}, {7, .8f}}, {{"sonora.tape", {{0, 5}, {2, 8000}, {4, 18}}}, Room}}}},
      {"Pianos", "Late Bar Tines", {{"Tines", "sonora.piano", "keys", {{0, 1}, {8, 4.6f}, {9, .35f}, {10, .35f}}, {Wide, Room}}}},
      {"Pianos", "Barking Reeds", {{"Reeds", "sonora.piano", "keys", {{0, 1}, {2, .7f}, {10, .85f}}, {{"sonora.tube", {{0, 13}}}, Room}}}},
      {"Pianos", "Glass Tines", {{"Tines", "sonora.fm", "bell", {{8, 1}, {15, 14}, {17, .28f}, {19, .4f}, {20, 0}, {12, 2.4f}, {13, .1f}}, {Wide, Plate}}}},
      {"Pianos", "Piano over Air", {{"Piano", "sonora.piano", "keys", {{1, 8}}, {Hall}}, {"Air", "sonora.synth", "wave", {{0, 1}, {16, 2400}, {22, 1.2f}, {25, 2}, {12, 3}}, {Cloud}, 0, 127, 0, .35f}}},
      {"Organs", "Sunday Drawbars", {{"Organ", "sonora.organ", "organ", {{3, 6}, {4, 4}}, {Turn, Hall}}}},
      {"Organs", "Smoke Room", {{"Organ", "sonora.organ", "organ", {{9, 1}, {10, 1}, {12, .6f}, {15, 7}}, {Turn, Room}}}},
      {"Organs", "All Stops Out", {{"Organ", "sonora.organ", "organ", {{3, 8}, {4, 8}, {5, 8}, {6, 8}, {7, 8}, {8, 8}, {15, 12}}, {Fast, Room}}}},
      {"Organs", "Transistor Beat", {{"Organ", "sonora.organ", "organ", {{0, 0}, {1, 0}, {3, 7}, {5, 5}, {13, .7f}, {15, 9}}, {{"sonora.tremolo", {{0, 6.4f}, {1, 25}}}, Slap}}}},
      {"Organs", "Split Bass Pedals", {{"Pedals", "sonora.organ", "organ", {{0, 8}, {1, 0}, {2, 5}}, {}, 0, 47}, {"Manual", "sonora.organ", "organ", {{3, 6}, {5, 3}}, {Turn, Room}, 48, 127}}},
      {"Pads", "Slow Harbour", {{"Pad", "sonora.synth", "wave", {{0, 2}, {5, 3}, {9, .5f}, {12, 5}, {13, 22}, {16, 1800}, {22, 1.6f}, {24, .9f}, {25, 2.8f}}, {Wide, Cloud}}}},
      {"Pads", "Paper Lantern", {{"Pad", "sonora.synth", "wave", {{0, 1}, {5, 6}, {9, .3f}, {12, 3}, {16, 3200}, {22, .9f}, {25, 2}, {45, .1f}}, {Swirl, Hall}}}},
      {"Pads", "Ice Field", {{"Pad", "sonora.synth", "wave", {{0, 6}, {12, 7}, {13, 30}, {14, 1}, {16, 5200}, {17, 2.4f}, {22, 2.4f}, {25, 4}}, {Cloud}}}},
      {"Pads", "Breathing Room", {{"Pad", "sonora.synth", "wave", {{0, 3}, {11, .12f}, {16, 1200}, {18, 3}, {22, 1}, {26, 2}, {28, .7f}, {25, 2}}, {Wide, Hall}}}},
      {"Strings", "Chamber Bows", {{"Strings", "sonora.synth", "strings", {{0, 2}, {5, 2}, {8, -9}, {9, .7f}, {12, 5}, {13, 16}, {16, 3600}, {22, .28f}, {24, .9f}, {25, .7f}}, {Hall}}}},
      {"Strings", "Tape Section", {{"Strings", "sonora.synth", "strings", {{0, 2}, {12, 4}, {13, 24}, {16, 2600}, {22, .12f}, {24, .9f}, {25, .5f}}, {{"sonora.tape", {{0, 9}, {2, 7000}, {4, 35}, {5, 25}}}, Room}}}},
      {"Brass", "Eighties Fanfare", {{"Brass", "sonora.synth", "brass", {{0, 2}, {5, 2}, {8, 12}, {9, .8f}, {12, 3}, {16, 900}, {18, 3.4f}, {22, .03f}, {26, .06f}, {27, .7f}, {28, .6f}}, {Wide, Hall}}}},
      {"Brass", "Muted Corner", {{"Brass", "sonora.synth", "brass", {{0, 3}, {16, 700}, {17, 1.8f}, {18, 2}, {22, .05f}, {26, .05f}, {27, .3f}}, {Room}}}},
      {"Leads", "Straight Line", {{"Lead", "sonora.synth", "synth", {{0, 2}, {34, .06f}, {35, 1}, {16, 5200}, {20, 5}}, {Echo}}}},
      {"Leads", "Hollow Whistle", {{"Lead", "sonora.synth", "synth", {{0, 3}, {34, .1f}, {35, 1}, {16, 2400}, {45, .06f}}, {Echo, Plate}}}},
      {"Leads", "Seven Saws", {{"Lead", "sonora.synth", "synth", {{0, 2}, {12, 7}, {13, 28}, {14, .9f}, {16, 9000}}, {Echo, Hall}}}},
      {"Leads", "Torn Speaker", {{"Lead", "sonora.synth", "synth", {{0, 2}, {5, 2}, {8, 7}, {9, .8f}, {35, 1}, {20, 12}}, {{"sonora.saturator", {{0, 16}, {1, 2}, {2, 6000}}}, Slap}}}},
      {"Basses", "Round Bottom", {{"Bass", "sonora.synth", "bass", {{0, 1}, {10, .6f}, {35, 1}, {16, 900}, {18, 1.5f}, {25, .12f}}, {Tame}}}},
      {"Basses", "Rubber Step", {{"Bass", "sonora.synth", "bass", {{0, 2}, {10, .4f}, {35, 1}, {16, 420}, {17, 3.2f}, {18, 3.2f}, {27, .22f}, {28, .05f}}, {Tame}}}},
      {"Basses", "Iron Pick", {{"Bass", "sonora.fm", "bass", {{8, 1}, {15, 1}, {17, .8f}, {19, .25f}, {20, .1f}, {24, .3f}, {12, 1.4f}, {13, .3f}}, {{"sonora.tube", {{0, 9}}}, Tame}}}},
      {"Bells", "Copper Chimes", {{"Bells", "sonora.fm", "bell", {{8, 1}, {15, 3.5f}, {17, .6f}, {12, 3.5f}, {13, 0}, {14, 3}, {19, 2.4f}, {20, 0}}, {Hall}}}},
      {"Bells", "Music Box Attic", {{"Bells", "sonora.fm", "bell", {{8, 4}, {15, 11}, {17, .2f}, {12, .9f}, {13, 0}, {19, .2f}, {20, 0}}, {Plate}}}},
      {"Bells", "Wooden Bars", {{"Mallets", "sonora.fm", "bell", {{8, 1}, {15, 4}, {17, .45f}, {12, .45f}, {13, 0}, {19, .08f}, {20, 0}}, {Room}}}},
      {"Moving", "Running Lights", {{"Pattern", "sonora.synth", "synth", {{0, 2}, {38, 1}, {39, 2}, {40, 5}, {41, 2}, {16, 1700}, {17, 2.6f}, {23, .2f}, {24, .2f}}, {Echo, Hall}}}},
      {"Moving", "Clockwork Pulse", {{"Pulse", "sonora.synth", "synth", {{0, 3}, {38, 1}, {39, 0}, {40, 4}, {42, .3f}, {16, 2600}}, {Echo}}}},
      {"Splits", "Bass and Tines", {{"Bass", "sonora.synth", "bass", {{0, 1}, {10, .6f}, {35, 1}, {16, 900}}, {Tame}, 0, 52}, {"Tines", "sonora.piano", "keys", {{0, 1}, {9, .3f}}, {Wide, Room}, 53, 127}}},
      {"Splits", "Strings and Lead", {{"Strings", "sonora.synth", "strings", {{0, 2}, {12, 5}, {13, 16}, {16, 3200}, {22, .3f}, {25, .7f}}, {Hall}, 0, 66}, {"Lead", "sonora.synth", "synth", {{0, 2}, {35, 1}, {34, .05f}}, {Echo}, 67, 127}}},
      {"Drums", "Sixteen Pads", {{"Kit", "sonora.drums", "drums", {}, {Tame, Room}}}},
      {"Drums", "Crushed Kit", {{"Kit", "sonora.drums", "drums", {{5, -3}, {13, -2}}, {{"sonora.bitcrusher", {{0, 9}, {1, 4}, {3, 60}}}, Tame}}}},
      {"Guitar", "Clean Porch", {{"Guitar", "", "guitar", {}, {{"sonora.gate", {{0, -62}}}, Tame, Wide, Plate}}}},
      {"Guitar", "Warm Crunch", {{"Guitar", "", "guitar", {}, {{"sonora.gate", {{0, -55}}}, {"sonora.tube", {{0, 18}, {2, 5500}}}, {"sonora.filter", {{0, 0}, {1, 5200}}}, Room}}}},
      {"Guitar", "Wall of Fuzz", {{"Guitar", "", "guitar", {}, {{"sonora.gate", {{0, -48}}}, {"sonora.saturator", {{0, 30}, {1, 1}, {2, 4500}}}, {"sonora.filter", {{0, 0}, {1, 4600}}}, Echo}}}},
      {"Guitar", "Long Tunnel", {{"Guitar", "", "guitar", {}, {Tame, Swirl, Echo, Cloud}}}},
      {"Voice", "Lead Voice", {{"Voice", "", "voice", {}, {{"sonora.eq8", {{3, 1}, {5, 95}, {61, 2.5f}}}, Tame, {"sonora.deesser", {}}, Plate}}}},
      {"Voice", "Steady Pitch", {{"Voice", "", "voice", {}, {{"sonora.eq8", {{3, 1}, {5, 95}}}, {"sonora.autotune", {{2, 25}}}, Tame, Plate}}}},
      {"Voice", "Three Singers", {{"Voice", "", "voice", {}, {Tame, {"sonora.harmonizer", {{4, 4}, {9, 7}}}, Hall}}}},
      {"Voice", "Stage Whisper", {{"Voice", "", "voice", {}, {Tame, Slap, Cloud}}}}};
  return v;
}
Slot makeSlot(const std::string& id, const P& p) {
  Slot s; s.id = id;
  if (auto* d = sonora::ProcessorRegistry::find(id)) { s.name = d->displayName; if (auto c = s.name.find(" ("); c != std::string::npos) s.name.resize(c); }
  for (auto [k, v] : p) s.params[k] = v;
  return s;
}
}  // namespace

const std::vector<FactorySound>& factorySounds() {
  static const auto v = [] { std::vector<FactorySound> o; for (auto& s : sounds()) o.push_back({s.cat, s.name}); return o; }();
  return v;
}
std::unique_ptr<Node> makeSound(int i) {
  const Snd& s = sounds().at(i);
  auto n = std::make_unique<Node>(); n->kind = Node::Patch; n->uid = newUid(); n->name = s.name; n->icon = s.layers[0].icon;
  static const QStringList cats = [] { QStringList c; for (auto& x : sounds()) if (!c.contains(x.cat)) c << x.cat; return c; }();
  for (auto& l : s.layers) {
    auto st = std::make_unique<Strip>();
    st->uid = newUid(); st->name = l.name; st->icon = l.icon; st->type = *l.inst ? StripType::Instrument : StripType::Audio; st->color = 1 + int(cats.indexOf(s.cat) + n->strips.size()) % (kSwatches - 1);
    st->gain = l.gain; st->keyLow = l.lo; st->keyHigh = l.hi; st->transpose = l.transpose; st->inputStereo = false;
    if (*l.inst) st->instrument = makeSlot(l.inst, l.p);
    for (auto& f : l.fx) st->audioFx.push_back(makeSlot(f.id, f.p));
    n->strips.push_back(std::move(st));
  }
  return n;
}
static int soundIndex(const char* name) { for (size_t i = 0; i < sounds().size(); ++i) if (!qstrcmp(sounds()[i].name, name)) return int(i); return 0; }

QStringList templateNames() { return {"Keyboard Rig", "Guitar Rig", "Voice and Loops", "Two Manuals", "Bare Stage"}; }
std::unique_ptr<ConcertDoc> makeTemplate(const QString& name) {
  auto d = newConcert(); Node& r = *d->root;
  auto fill = [&](const char* set, std::initializer_list<const char*> names) {
    auto& s = *r.children[0]; s.name = set; s.children.clear();
    for (auto* n : names) { s.children.push_back(makeSound(soundIndex(n))); s.children.back()->icon = s.children.back()->strips[0]->icon; }
  };
  auto& lay = r.layout;
  auto drop = [&](std::initializer_list<const char*> u) { std::erase_if(lay.controls, [&](auto& c) { return std::any_of(u.begin(), u.end(), [&](auto* x) { return c.uid == x; }); }); };
  auto add = [&](ControlType t, const QString& id, float x, float y, float w, float h) -> ScreenControl& {
    ScreenControl c; c.uid = c.name = id.toStdString(); c.type = t; c.x = x; c.y = y; c.w = w; c.h = h; lay.controls.push_back(c); return lay.controls.back();
  };
  auto act = [&](const QString& id, Action a) { Mapping m; m.kind = Mapping::DoAction; m.action = a; r.mappings[id.toStdString()] = {m}; };
  const int kind = std::max(0, int(templateNames().indexOf(name)));
  // the first smart controls of every patch follow its own strips
  auto mapLevels = [&](Node& p) { for (size_t i = 0; i < p.strips.size() && i < 4; ++i) { Mapping m; m.strip = p.strips[i]->uid; p.mappings["Smart " + std::to_string(i + 1)] = {m}; }
    auto& st = *p.strips.back(); int k = 5;
    for (int f = 0; f < int(st.audioFx.size()) && k <= 8; ++f, ++k) { Mapping m; m.kind = Mapping::Plugin; m.strip = st.uid; m.slot = f; const auto& id = st.audioFx[f].id;
      m.paramId = id == "sonora.reverb" || id == "sonora.delay" ? 8 : id == "sonora.chorus" || id == "sonora.phaser" ? 5 : 0; p.mappings["Smart " + std::to_string(k)] = {m}; } };
  auto pedals = [&] {
    drop({"Keyboard", "Bend", "Modulation", "Sustain", "Expression"});
    const char* n[] = {"Back", "On", "Tuner", "Tap", "Mute"}; const Action a[] = {Action::PrevPatch, Action::NextPatch, Action::Tuner, Action::TapTempo, Action::MasterMute};
    for (int i = 0; i < 5; ++i) { auto& c = add(ControlType::FootSwitch, n[i], 540 + i * 204.f, 700, 154, 190); c.hw.mode = Assignment::Momentary; act(n[i], a[i]); }
    auto& w = add(ControlType::FootPedal, "Pedal", 40, 700, 460, 190); w.hw.type = Assignment::Cc; w.hw.number = 11;
  };
  switch (kind) {
    case 0: fill("First Set", {"Front Row Grand", "Late Bar Tines", "Smoke Room", "Slow Harbour", "Chamber Bows", "Eighties Fanfare", "Bass and Tines", "Seven Saws"}); break;
    case 1: fill("First Set", {"Clean Porch", "Warm Crunch", "Wall of Fuzz", "Long Tunnel"}); pedals(); break;
    case 2: fill("First Set", {"Lead Voice", "Three Singers", "Stage Whisper", "Steady Pitch"}); pedals(); break;
    case 3: {
      fill("First Set", {"Sunday Drawbars", "Smoke Room", "All Stops Out", "Split Bass Pedals"});
      for (int i = 0; i < 8; ++i) std::erase_if(lay.controls, [&](auto& c) { return c.uid == "Smart " + std::to_string(i + 1); });
      const char* ft[] = {"16'", "5 1/3'", "8'", "4'", "2 2/3'", "2'", "1 3/5'", "1 1/3'", "1'"};
      for (int i = 0; i < 9; ++i) { auto& c = add(ControlType::Drawbar, QString("Bar %1").arg(i + 1), 540 + i * 78.f, 210, 66, 380); c.label = ft[i]; c.color = i < 2 ? 4 : 1; }
      for (auto& p : r.children[0]->children) for (int i = 0; i < 9; ++i) { Mapping m; m.kind = Mapping::Plugin; m.strip = p->strips.back()->uid; m.slot = -1; m.paramId = i; p->mappings["Bar " + std::to_string(i + 1)] = {m}; }
      for (auto& c : lay.controls) if (c.uid == "Keyboard") { c.y = 850; c.h = 130; }
      auto& up = add(ControlType::Keyboard, "Upper Keyboard", 240, 715, 1320, 130); up.hw.type = Assignment::Note; up.hw.channel = 2;
      break;
    }
    default: {
      auto& s = *r.children[0]; s.children[0]->name = "Empty Patch"; s.children[0]->strips.clear();
      drop({"Smart 5", "Smart 6", "Smart 7", "Smart 8"});
    }
  }
  if (kind < 3) for (auto& p : r.children[0]->children) mapLevels(*p);
  return d;
}

// ---------------------------------------------------------------- browser
QString userPatchDir() { return dataDir("patches"); }
LibraryView::LibraryView(Session& s, QWidget* parent) : QWidget(parent), s_(s) {
  auto* v = new QVBoxLayout(this); v->setContentsMargins(theme::pad, theme::pad, theme::pad, theme::pad);
  find_ = new QLineEdit; find_->setPlaceholderText(tr("Find a sound")); find_->setClearButtonEnabled(true); find_->setAccessibleName(tr("Find a sound"));
  tree = new QTreeWidget; tree->setHeaderHidden(true); tree->setAccessibleName(tr("Sounds")); tree->setIndentation(14);
  setWhatsThis(tr("Double click loads a sound into the selected patch. Patches you save here appear under My patches."));
  auto* row = new QHBoxLayout; auto* load1 = new QPushButton(tr("Load")); auto* add = new QPushButton(tr("Add as patch")); auto* keep = new QPushButton(tr("Save patch..."));
  auto* one = new QPushButton(tr("Load into strip")); one->setObjectName("loadStrip"); one->setWhatsThis(tr("Gives the selected strip the plug-ins of the sound. The other strips, and the keys, level and output of this one, stay as they are."));
  for (auto* b : {load1, one, add, keep}) { b->setFocusPolicy(Qt::TabFocus); row->addWidget(b); }
  row->addStretch(); v->addWidget(find_); v->addWidget(tree, 1); v->addLayout(row);
  connect(tree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* i) { load(i, false); });
  connect(load1, &QPushButton::clicked, this, [this] { load(tree->currentItem(), false); });
  connect(one, &QPushButton::clicked, this, [this] { loadStrip(tree->currentItem()); });
  auto can = [this, one] { auto* x = s_.strip(); one->setEnabled(x && (x->type == StripType::Instrument || x->type == StripType::Audio || x->type == StripType::Aux)); }; connect(&s, &Session::selectionChanged, this, can); can();
  connect(add, &QPushButton::clicked, this, [this] { load(tree->currentItem(), true); });
  connect(keep, &QPushButton::clicked, this, [this] {
    auto* in = new QInputDialog(window()); in->setAttribute(Qt::WA_DeleteOnClose); in->setWindowTitle(tr("Save patch")); in->setLabelText(tr("Name in your library:")); in->setTextValue(q(s_.node().name));
    connect(in, &QInputDialog::textValueSelected, this, [this](const QString& n) { QString e; if (!saveCurrent(n, &e) && !e.isEmpty()) { auto* m = new QMessageBox(QMessageBox::Warning, tr("Save patch"), e, QMessageBox::Ok, window()); m->setAttribute(Qt::WA_DeleteOnClose); m->open(); } });
    in->open();
  });
  connect(find_, &QLineEdit::textChanged, this, [this](const QString& t) {
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
      auto* c = tree->topLevelItem(i); int seen = 0;
      for (int k = 0; k < c->childCount(); ++k) { const bool hit = t.isEmpty() || c->child(k)->text(0).contains(t, Qt::CaseInsensitive) || c->text(0).contains(t, Qt::CaseInsensitive); c->child(k)->setHidden(!hit); seen += hit; }
      c->setHidden(!t.isEmpty() && !seen); c->setExpanded(!t.isEmpty());
    }
  });
  refresh();
}
void LibraryView::refresh() {
  tree->clear();
  auto* mine = new QTreeWidgetItem(tree, {tr("My patches")});
  for (auto& f : QDir(userPatchDir()).entryInfoList({"*.patch"}, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) { auto* i = new QTreeWidgetItem(mine, {f.completeBaseName()}); i->setData(0, Qt::UserRole + 1, f.filePath()); i->setIcon(0, icon("patch", theme::dim)); }
  QTreeWidgetItem* cat = nullptr; int n = 0;
  for (auto& f : factorySounds()) {
    if (!cat || cat->text(0) != f.category) cat = new QTreeWidgetItem(tree, {f.category});
    auto* i = new QTreeWidgetItem(cat, {f.name}); i->setData(0, Qt::UserRole, n++); i->setIcon(0, icon(q(sounds()[n - 1].layers[0].icon), theme::dim));
  }
  mine->setExpanded(true);
}
static std::unique_ptr<Node> sound(QTreeWidgetItem* i) {
  if (!i || i->childCount() || !i->parent()) return nullptr;
  std::string err;
  if (const QString f = i->data(0, Qt::UserRole + 1).toString(); !f.isEmpty()) { auto r = readPatch(f.toStdString(), &err); return r ? cloneNode(*r, true) : nullptr; }
  return i->data(0, Qt::UserRole).isValid() ? makeSound(i->data(0, Qt::UserRole).toInt()) : nullptr;
}
bool LibraryView::load(QTreeWidgetItem* i, bool asNew) {
  auto n = sound(i); if (!n) return false;
  Node& at = s_.node(); std::string added;
  if (asNew || at.kind != Node::Patch || n->kind != Node::Patch) {
    added = n->uid;
    s_.edit(tr("Add %1").arg(q(n->name)), [&] {
      auto p = s_.nodePath(); Node* parent = p.back(); size_t pos = parent->children.size();
      if (parent->kind == Node::Patch) { Node* me = parent; parent = p[p.size() - 2]; for (size_t k = 0; k < parent->children.size(); ++k) if (parent->children[k].get() == me) pos = k + 1; }
      if (n->kind == Node::Set && parent->kind == Node::Set) { parent = p[0]; pos = parent->children.size(); }
      settleReturns(*n, pathTo(s_.root(), parent->uid)); Node& here = *n; parent->children.insert(parent->children.begin() + pos, std::move(n)); addReturns(s_, here);
    });
    s_.selectNode(added);
  } else {
    s_.captureAll();
    s_.edit(tr("Load %1").arg(q(n->name)), [&] {
      Node& t = s_.node(); std::vector<std::string> gone; for (auto& st : t.strips) gone.push_back(st->uid);
      keepShared(s_.root(), gone); auto above = s_.nodePath(); above.pop_back(); settleReturns(*n, above);
      for (auto& [_, v] : t.mappings) std::erase_if(v, [&](auto& m) { return m.kind <= Mapping::Plugin && std::find(gone.begin(), gone.end(), m.strip) != gone.end(); });
      std::erase_if(t.mappings, [](auto& kv) { return kv.second.empty(); });
      t.strips = std::move(n->strips); t.icon = n->icon; for (auto& [k, v] : n->mappings) t.mappings[k] = v;
      t.name = n->name; addReturns(s_, t);
    });
  }
  return true;
}
bool LibraryView::loadStrip(QTreeWidgetItem* i) {
  auto* to = s_.strip(); if (!to || (to->type != StripType::Instrument && to->type != StripType::Audio && to->type != StripType::Aux)) return false;
  const auto n = sound(i); if (!n) return false;
  Strip* from = nullptr; for (auto& x : n->strips) if (x->type == to->type) { from = x.get(); break; }
  if (!from) return false;
  const std::string id = to->uid; s_.captureStates();
  s_.edit(tr("Load %1").arg(q(n->name)), [&] {
    std::function<void(Node&)> walk = [&](Node& k) { for (auto& [_, v] : k.mappings) std::erase_if(v, [&](auto& m) { return m.kind == Mapping::Plugin && m.strip == id; }); for (auto& c : k.children) walk(*c); }; walk(s_.root());
    auto* t = findStrip(s_.root(), id); t->aliasOf.clear(); t->instrument = from->instrument; t->midiFx = from->midiFx; t->audioFx = from->audioFx; t->icon = from->icon; t->name = n->strips.size() == 1 ? n->name : from->name;
  });
  return true;
}
bool LibraryView::saveCurrent(const QString& name, QString* error) { s_.captureAll(); const bool ok = saveSound(s_.node().kind == Node::Concert ? s_.node() : *standalone(s_.node(), s_.root()), name, error); refresh(); return ok; }
bool saveSound(const Node& n, const QString& name, QString* error) {
  auto tr = [](const char* t) { return LibraryView::tr(t); };
  QString clean = name.trimmed(); clean.remove(QRegularExpression("[/\\\\:*?\"<>|]"));
  if (clean.isEmpty() || clean.startsWith('.')) { if (error) *error = tr("Give the patch a name."); return false; }
  const QString base = userPatchDir() + "/" + clean; QString file = base + ".patch";
  for (int i = 2; QFileInfo::exists(file); ++i) file = base + QString(" %1.patch").arg(i);   // an older sound is never replaced
  std::string err;
  const bool ok = writePatch(n, file.toStdString(), &err);
  if (!ok && error) *error = q(err);
  return ok;
}

}  // namespace osg::ui
