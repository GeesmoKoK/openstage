#include "inspector.h"
#include "patch_list.h"
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include "editors.h"
#include "form.h"
#include "library.h"
#include "mapping.h"
#include "strips.h"
#include "workspace.h"

namespace osg::ui {
using namespace theme;

QFormLayout* formColumn(QWidget* parent, QBoxLayout* into, const QString& title, int width) {
  auto* w = new QWidget(parent); w->setMinimumWidth(width); if (width) w->setMaximumWidth(width + 90); auto* v = new QVBoxLayout(w); v->setContentsMargins(0, 0, 0, 0); v->setSpacing(4);
  auto* t = new QLabel(title); t->setProperty("role", "head"); v->addWidget(t); auto* f = new QFormLayout; f->setVerticalSpacing(4); f->setHorizontalSpacing(8); f->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter); v->addLayout(f); v->addStretch(); into->addWidget(w); return f;
}
static QString channels(int i) { return i ? QString::number(i) : QObject::tr("All"); }
static QStringList channelNames() { QStringList l; for (int i = 0; i <= 16; ++i) l << channels(i); return l; }
static QStringList curveNamesKeys() { QStringList l; for (int i = 0; i < 12; ++i) l << noteName(60 + i).chopped(1); return l; }

Inspector::Inspector(Session& s, QWidget* parent) : QWidget(parent), s_(s) {
  setObjectName("panel"); setAttribute(Qt::WA_StyledBackground); auto* v = new QVBoxLayout(this); v->setContentsMargins(0, 0, 0, 0); v->setSpacing(0);
  title_ = new QLabel; title_->setProperty("role", "head"); title_->setContentsMargins(8, 5, 8, 3); v->addWidget(title_);
  tabs = new QTabWidget; tabs->setDocumentMode(true); tabs->tabBar()->setDrawBase(false); tabs->tabBar()->setExpanding(false); tabs->setAccessibleName(tr("Inspector")); v->addWidget(tabs, 1);
  library = new LibraryView(s, this); library->hide(); mapping = new MappingPanel(s, this); mapping->hide();
  later_.setSingleShot(true); connect(&later_, &QTimer::timeout, this, &Inspector::rebuild);
  auto soon = [this] { later_.start(0); };
  connect(&s, &Session::changed, this, soon); connect(&s, &Session::selectionChanged, this, soon); connect(&s, &Session::nodesChanged, this, soon);
  rebuild();
}
void Inspector::openTab(const QString& t) { if (later_.isActive()) { later_.stop(); rebuild(); } for (int i = 0; i < tabs->count(); ++i) if (tabs->tabText(i) == t) tabs->setCurrentIndex(i); }
void Inspector::rebuild() {
  const QString kind = QString::number(s_.focus() * 10 + (s_.focus() == Session::OnNode ? s_.node().kind : 0)); static QHash<QString, QString> last;
  if (tabs->count()) last[built_] = tabs->tabText(tabs->currentIndex());
  auto* fw = window()->focusWidget(); const QString focus = fw && isAncestorOf(fw) ? fw->objectName() : QString();
  tabs->setUpdatesEnabled(false);
  for (QWidget* keep : {static_cast<QWidget*>(library), static_cast<QWidget*>(mapping)}) { keep->hide(); keep->setParent(this); }
  while (tabs->count()) { auto* w = tabs->widget(0); tabs->removeTab(0); w->hide(); w->deleteLater(); }
  built_ = kind;
  if (s_.focus() == Session::OnStrip && s_.strip()) stripPages(); else if (s_.focus() == Session::OnControl && !s_.controls().isEmpty()) controlPages(); else nodePages();
  for (int i = 0; i < tabs->count(); ++i) if (tabs->tabText(i) == last.value(kind)) tabs->setCurrentIndex(i);
  tabs->setUpdatesEnabled(true);
  if (!focus.isEmpty()) if (auto* w = findChild<QWidget*>(focus); w && w->isVisible()) w->setFocus();
}
QWidget* Inspector::columns(const QString& tab, QHBoxLayout*& into) {
  auto* sc = new QScrollArea; sc->setWidgetResizable(true); auto* w = new QWidget; into = new QHBoxLayout(w); into->setContentsMargins(10, 8, 10, 8); into->setSpacing(22); sc->setWidget(w); tabs->addTab(sc, tab); return w;
}

// ---------------------------------------------------------------- concert, set, patch
void Inspector::nodePages() {
  Node& n = s_.node(); const std::string id = n.uid; auto get = [this, id]() -> Node* { auto p = pathTo(s_.root(), id); return p.empty() ? nullptr : p.back(); };
  const QString kindName = n.kind == Node::Concert ? tr("Concert") : n.kind == Node::Set ? tr("Set") : tr("Patch"); title_->setText(kindName + ": " + q(n.name)); const QString key = "node:" + q(id);
  const int more = int(s_.alsoSelected().size()); auto also = [this] { return s_.alsoSelected(); }; if (more) title_->setText(tr("Multiple selection: %1").arg(more + 1));
  QHBoxLayout* h; auto* page = columns(tr("General"), h);
  { Form<Node> f(s_, formColumn(page, h, kindName), key, get); f.others = also;
    if (!more) f.text(tr("Name"), &Node::name);
    if (n.kind != Node::Concert) { f.figure(tr("Figure"), &Node::icon); f.color(tr("Colour"), &Node::color); f.check(tr("Skip in the list"), &Node::skip);
      if (!more && n.kind == Node::Patch) {   // these belong to one patch
      f.check(tr("Has a program number"), &Node::hasProgram); if (n.hasProgram) { auto* w = new QSpinBox; const int base = counting().programs; w->setRange(base, base + 127); w->setValue(n.program + base); f.put(tr("Program"), w); connect(w, &QSpinBox::valueChanged, w, f.set<int>(tr("Program"), [base](Node& t, int v) { t.program = v - base; }, true));
        auto* twice = new QLabel; twice->setProperty("role", "warn"); f.put(QString(), twice); twice->setObjectName("programTwice");
        auto look = [this, twice, id = n.uid] { auto p = pathTo(s_.root(), id); const Node* o = p.empty() ? nullptr : sameProgram(s_.root(), *p.back()); twice->setText(o ? tr("Also used by %1").arg(q(o->name)) : QString()); }; look(); connect(&s_, &Session::changed, twice, look); connect(&s_, &Session::tweaked, twice, look); }
      f.check(tr("Has a bank"), &Node::hasBank); if (n.hasBank) f.num(tr("Bank"), &Node::bank, 0, 16383); } }
  }
  { Form<Node> f(s_, formColumn(page, h, tr("Time and pitch")), key, get); f.others = also;
    if (n.kind != Node::Concert) f.check(tr("Own tempo"), &Node::hasTempo); if (n.hasTempo) f.real(tr("Tempo"), &Node::tempo, 20, 400, 1, tr(" bpm"));
    if (n.kind != Node::Concert) f.check(tr("Own time signature"), &Node::hasSignature); if (n.hasSignature) { f.num(tr("Beats in a bar"), &Node::sigNum, 1, 32); auto* w = new QComboBox; w->addItems({"1", "2", "4", "8", "16"}); w->setCurrentText(QString::number(n.sigDen)); f.put(tr("Beat value"), w); connect(w, &QComboBox::textActivated, w, f.set<QString>(tr("Beat value"), [](Node& t, const QString& v) { t.sigDen = v.toInt(); }, false)); }
    f.num(tr("Transpose"), &Node::transpose, -48, 48, {}, tr(" st"));
    if (n.kind != Node::Concert) f.check(tr("Own tuning"), &Node::hasTuning);
    if (n.hasTuning) { f.pick(tr("Tuning"), &Node::tuningMode, {tr("Equal steps"), tr("Own scale")}); if (n.tuningMode) { f.pick(tr("Root key"), &Node::rootKey, curveNamesKeys());
        auto* grid = new QWidget; auto* g = new QGridLayout(grid); g->setContentsMargins(0, 0, 0, 0); g->setSpacing(3); const auto names = curveNamesKeys();
        for (int i = 0; i < 12; ++i) { auto* w = new QDoubleSpinBox; w->setRange(-100, 100); w->setDecimals(1); w->setValue(n.tuning[i]); w->setFixedWidth(58); w->setAccessibleName(tr("Cents for step %1").arg(i + 1)); w->setPrefix(QString()); g->addWidget(new QLabel(names[(i + n.rootKey) % 12]), i / 3, i % 3 * 2); g->addWidget(w, i / 3, i % 3 * 2 + 1);
          connect(w, &QDoubleSpinBox::valueChanged, w, f.set<double>(tr("Cents %1").arg(i), [i](Node& t, double v) { t.tuning[i] = float(v); }, true)); } f.put(tr("Cents"), grid); } }
  }
  if (n.kind == Node::Concert) {
    Form<ConcertDoc> d(s_, formColumn(page, h, tr("MIDI and output")), "doc", [this] { return &s_.doc(); });
    d.pick(tr("Program changes"), &ConcertDoc::programChannel, QStringList{tr("Off")} + channelNames(), -1); d.choice(tr("From device"), &ConcertDoc::programDevice, s_.midiInputs(), tr("All devices"));
    d.check(tr("Pass unmapped controllers to the strips"), &ConcertDoc::passUnmapped); d.check(tr("Send on unused program numbers"), &ConcertDoc::sendUnusedPrograms);
    d.pick(tr("Pan law"), &ConcertDoc::panLaw, {tr("0 dB"), tr("-3 dB"), tr("-4.5 dB"), tr("-6 dB")}); d.real(tr("Master tuning"), &ConcertDoc::masterTuning, -100, 100, 1, tr(" cents"), 1, 1);
  } else {
    Form<Node> f(s_, formColumn(page, h, tr("When it is chosen")), key, get); f.others = also;
    f.check(tr("Start only after the held notes end"), &Node::defer); f.check(tr("Silence the previous patch at once"), &Node::instantSilence); if (!more) { f.check(tr("Own stage layout"), &Node::hasLayout);
    auto* own = static_cast<QCheckBox*>(page->findChild<QWidget*>(key + ":" + tr("Own stage layout"))); disconnect(own, &QCheckBox::toggled, nullptr, nullptr);
    connect(own, &QCheckBox::toggled, this, [this, get](bool on) { s_.edit(on ? tr("Give this level its own layout") : tr("Use the layout above"), [&] { Node* t = get(); if (on && t) { t->layout = s_.layout(); t->hasLayout = true; } else if (t) t->hasLayout = false; }); }); }
  }
  h->addStretch();
  if (n.kind == Node::Concert) {
    using Met = decltype(ConcertDoc::metronome); page = columns(tr("Metronome"), h);
    auto m = [this] { return &s_.doc().metronome; };
    { Form<Met> f(s_, formColumn(page, h, tr("Clicks")), "metro", m); f.check(tr("Bar"), &Met::bar); f.check(tr("Group"), &Met::group); f.check(tr("Beat"), &Met::beat); f.check(tr("Division"), &Met::division); f.check(tr("Sound together"), &Met::poly); auto* w = new QComboBox; w->addItems({"8", "16", "32"}); w->setCurrentText(QString::number(s_.doc().metronome.divisionValue)); f.put(tr("Division value"), w); connect(w, &QComboBox::textActivated, w, f.set<QString>(tr("Division value"), [](Met& t, const QString& v) { t.divisionValue = v.toInt(); }, false)); }
    { Form<Met> f(s_, formColumn(page, h, tr("Keys")), "metro", m); f.note(tr("Bar key"), &Met::barNote); f.note(tr("Group key"), &Met::groupNote); f.note(tr("Beat key"), &Met::beatNote); f.note(tr("Division key"), &Met::divNote); }
    { Form<Met> f(s_, formColumn(page, h, tr("Strength")), "metro", m); f.num(tr("Bar strength"), &Met::barVel, 1, 127); f.num(tr("Group strength"), &Met::groupVel, 1, 127); f.num(tr("Beat strength"), &Met::beatVel, 1, 127); f.num(tr("Division strength"), &Met::divVel, 1, 127); }
    { Form<Met> f(s_, formColumn(page, h, tr("Output")), "metro", m); f.real(tr("Level"), &Met::gain, 0, 200, 5, " %", 100, 0); f.num(tr("First channel"), &Met::output, 0, 62); }
    h->addStretch();
  }
  if (more) return;   // the rest belongs to one patch
  if (n.kind == Node::Patch) {
    auto* w = new QWidget; auto* v = new QVBoxLayout(w); v->setContentsMargins(10, 6, 10, 6); auto* row = new QHBoxLayout; auto* ed = new LayerEditor(s_); auto* key1 = new QPushButton(tr("Keys")); auto* vel = new QPushButton(tr("Velocity"));
    for (auto* b : {key1, vel}) { b->setCheckable(true); b->setAutoExclusive(true); row->addWidget(b); } key1->setChecked(true); auto* hint = new QLabel(ed->whatsThis()); hint->setProperty("role", "dim"); row->addWidget(hint); row->addStretch();
    connect(vel, &QPushButton::toggled, ed, &LayerEditor::setVelocity); auto* sc = new QScrollArea; sc->setWidget(ed); sc->setWidgetResizable(true); v->addLayout(row); v->addWidget(sc, 1); tabs->addTab(w, tr("Layers"));
  }
  tabs->addTab(library, tr("Sounds")); library->show();
  transformPage();
  auto* notes = new QPlainTextEdit(q(n.text)); notes->setObjectName(key + ":notes"); notes->setAccessibleName(tr("Notes")); notes->setPlaceholderText(tr("Lyrics, chords, reminders. A parameter text on the stage shows them when it is mapped to Notes of the patch.")); notes->setTabChangesFocus(true); tabs->addTab(notes, tr("Notes"));
  connect(notes, &QPlainTextEdit::textChanged, this, [this, notes, get, key] { s_.edit(tr("Edit notes"), [&] { if (auto* t = get()) t->text = notes->toPlainText().toStdString(); }, key + ":text"); });
  if (n.kind == Node::Concert && !s_.doc().warnings.empty()) { auto* w = new QPlainTextEdit; w->setReadOnly(true); QStringList l; for (auto& x : s_.doc().warnings) l << q(x); w->setPlainText(l.join('\n')); tabs->addTab(w, tr("Not brought over (%1)").arg(l.size())); }
}
void Inspector::transformPage() {   // controllers blocked or renumbered on the way in, at this level
  auto* w = new QWidget; auto* v = new QVBoxLayout(w); v->setContentsMargins(10, 6, 10, 6); auto* row = new QHBoxLayout; auto* add = toolButton("plus", tr("Add a rule"), {}); auto* del = toolButton("minus", tr("Remove the rule"), {}); auto* hint = new QLabel(tr("Controllers that are renumbered or blocked before they reach this level.")); hint->setProperty("role", "dim");
  row->addWidget(add); row->addWidget(del); row->addWidget(hint); row->addStretch(); v->addLayout(row);
  auto* t = new QTableWidget(0, 4); t->setHorizontalHeaderLabels({tr("Device"), tr("Channel"), tr("Controller"), tr("Becomes")}); t->verticalHeader()->hide(); t->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch); t->verticalHeader()->setDefaultSectionSize(28); t->setAccessibleName(tr("MIDI input rules")); v->addWidget(t, 1); tabs->addTab(w, tr("MIDI input"));
  const std::string id = s_.node().uid;
  for (size_t i = 0; i < s_.node().inputTransforms.size(); ++i) {
    const auto x = s_.node().inputTransforms[i]; const int r = int(i); t->insertRow(r);
    auto change = [this, i, id](std::function<void(InputTransform&)> fn, const QString& k) { s_.edit(tr("Change a MIDI rule"), [&] { auto p = pathTo(s_.root(), id); if (!p.empty() && i < p.back()->inputTransforms.size()) fn(p.back()->inputTransforms[i]); }, QString("rule:%1:%2").arg(i).arg(k)); };
    auto* dev = new QComboBox; dev->addItem(tr("All devices")); dev->addItems(s_.midiInputs()); if (!x.device.empty() && dev->findText(q(x.device)) < 0) dev->addItem(q(x.device)); dev->setCurrentIndex(x.device.empty() ? 0 : dev->findText(q(x.device))); connect(dev, &QComboBox::activated, dev, [=](int k) { const auto name = k ? dev->currentText().toStdString() : std::string(); change([=](auto& y) { y.device = name; }, "dev"); }); t->setCellWidget(r, 0, dev);
    auto spin = [&](int col, int lo, int hi, int val, const QString& low, int InputTransform::*f) { auto* sp = new QSpinBox; sp->setRange(lo, hi); sp->setSpecialValueText(low); sp->setValue(val); connect(sp, &QSpinBox::valueChanged, sp, [=](int k) { change([=](auto& y) { y.*f = k; }, QString::number(col)); }); t->setCellWidget(r, col, sp); };
    spin(1, 0, 16, x.channel, tr("All"), &InputTransform::channel); spin(2, 0, 127, x.cc, {}, &InputTransform::cc); spin(3, -1, 127, x.to, tr("Blocked"), &InputTransform::to);
  }
  connect(add, &QToolButton::clicked, this, [this] { s_.edit(tr("Add a MIDI rule"), [&] { s_.node().inputTransforms.push_back({}); }); });
  connect(del, &QToolButton::clicked, this, [this, t] { const int r = t->currentRow() < 0 ? t->rowCount() - 1 : t->currentRow(); if (r >= 0) s_.edit(tr("Remove a MIDI rule"), [&] { auto& l = s_.node().inputTransforms; l.erase(l.begin() + r); }); });
}

// ---------------------------------------------------------------- strip
void Inspector::learnKey(QPushButton* b, bool high) {   // the next key played ends the range of the selected strip
  if (!b) { s_.engine.learn(nullptr); return; }
  const std::string id = s_.strip() ? s_.strip()->uid : std::string(); QPointer<QPushButton> still(b);
  s_.engine.learn([this, id, still, high](const Assignment& a, const MidiIn&) {
    if (!still || !still->isChecked()) return;
    if (a.type != Assignment::Note) { QTimer::singleShot(0, this, [this, still, high] { if (still && still->isChecked()) learnKey(still, high); }); return; }
    { const QSignalBlocker quiet(still); still->setChecked(false); }
    s_.edit(high ? tr("Learn the highest key") : tr("Learn the lowest key"), [&] { if (auto* x = findStrip(s_.root(), id)) { (high ? x->keyHigh : x->keyLow) = a.number; if (high) x->keyLow = std::min(x->keyLow, a.number); else x->keyHigh = std::max(x->keyHigh, a.number); } });
  });
}
void Inspector::stripPages() {
  Strip& st = *s_.strip(); const std::string id = st.uid; auto get = [this, id] { return findStrip(s_.root(), id); }; const QString key = "strip:" + q(id);
  Node* owner = s_.ownerOf(id); title_->setText(tr("Strip: %1").arg(q(st.name)) + (owner && owner->kind != Node::Patch ? tr("  (in %1)").arg(q(owner->name)) : QString()));
  const bool plays = st.type == StripType::Instrument || st.type == StripType::External;
  QHBoxLayout* h; auto* page = columns(tr("Strip"), h);
  { Form<Strip> f(s_, formColumn(page, h, tr("Strip")), key, get); f.text(tr("Name"), &Strip::name); f.figure(tr("Figure"), &Strip::icon); f.color(tr("Colour"), &Strip::color); if (st.type == StripType::Audio) f.check(tr("Protect against feedback"), &Strip::feedbackProtection); }
  { Form<Strip> f(s_, formColumn(page, h, tr("Signal")), key, get);
    if (st.type <= StripType::Aux && st.type != StripType::Instrument) { const bool audio = st.type != StripType::Aux, ext = st.type == StripType::External; auto* w = new QSpinBox; w->setRange(ext ? 0 : 1, 64); if (ext) w->setSpecialValueText(tr("None")); w->setValue(audio ? st.input + 1 : st.input); const QString t = audio ? tr("Input channel") : tr("Input bus"); f.put(t, w); connect(w, &QSpinBox::valueChanged, w, f.set<int>(t, [audio](Strip& x, int v) { x.input = audio ? v - 1 : v; }, true)); f.check(tr("Stereo input"), &Strip::inputStereo); }
    if (st.type != StripType::Master) {
      auto* o = new QComboBox; for (int i = 1; i <= 16; ++i) o->addItem(tr("Output %1-%2").arg(i * 2 - 1).arg(i * 2)); for (int i = 1; i <= 64; ++i) o->addItem(tr("Bus %1").arg(i)); o->setCurrentIndex(st.outputIsBus ? 15 + st.output : st.output / 2);
      if (st.type != StripType::Output) { f.put(tr("Output"), o); connect(o, &QComboBox::activated, o, f.set<int>(tr("Output"), [this](Strip& x, int v) { const std::string id = x.uid; x.outputIsBus = v >= 16; x.output = v >= 16 ? v - 15 : v * 2; if (v >= 16) addReturn(s_, id, v - 15); }, false)); } else { delete o; f.num(tr("First channel"), &Strip::output, 0, 62); }
      f.check(tr("Stereo output"), &Strip::outputStereo); f.check(tr("Pan both sides separately"), &Strip::stereoPan); if (st.stereoPan) f.real(tr("Width"), &Strip::width, -100, 100, 5, " %", 100, 0); } }
  if (plays) { Form<Strip> f(s_, formColumn(page, h, tr("Follows the player")), key, get); f.check(tr("Volume from controller 7"), &Strip::volumeCc); f.check(tr("Pan from controller 10"), &Strip::panCc); f.check(tr("Expression from controller 11"), &Strip::expressionCc);
    if (st.type == StripType::Instrument) { QStringList names{tr("Its own")}; std::vector<std::string> ids{""}; std::function<void(Node&)> walk = [&](Node& n) { for (auto& o : n.strips) if (o->uid != id && o->aliasOf.empty() && o->type == StripType::Instrument) { names << q(n.name + " / " + o->name); ids.push_back(o->uid); } for (auto& c : n.children) walk(*c); }; walk(s_.root());
      auto* w = new QComboBox; w->addItems(names); w->setCurrentIndex(std::max(0, int(std::find(ids.begin(), ids.end(), st.aliasOf) - ids.begin()) % int(ids.size()))); w->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon); w->setMinimumContentsLength(14); f.put(tr("Shares instrument"), w); connect(w, &QComboBox::activated, w, f.set<int>(tr("Shares instrument"), [ids](Strip& x, int v) { x.aliasOf = ids[v]; }, false)); } }
  h->addStretch();
  if (plays) {
    page = columns(tr("MIDI input"), h);
    { QStringList kb = s_.midiInputs(); QStringList ids = kb; for (auto& c : s_.layout().controls) if (c.type == ControlType::Keyboard || c.type == ControlType::MidiActivity) { kb.prepend(tr("Stage: %1").arg(q(c.name))); ids.prepend(q(c.uid)); }
      kb.prepend(tr("None")); ids.prepend("-");   // a name that no device has: the strip hears nothing
      Form<Strip> f(s_, formColumn(page, h, tr("From")), key, get); auto* w = new QComboBox; w->addItem(tr("All keyboards")); w->addItems(kb); int at = st.device.empty() ? 0 : int(ids.indexOf(q(st.device))) + 1; if (!at && !st.device.empty()) { w->addItem(tr("Absent: %1").arg(q(st.device))); ids << q(st.device); at = w->count() - 1; } w->setCurrentIndex(at); w->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon); w->setMinimumContentsLength(14);
      f.put(tr("Keyboard"), w); connect(w, &QComboBox::activated, w, f.set<int>(tr("Keyboard"), [ids](Strip& x, int v) { x.device = v ? ids[v - 1].toStdString() : ""; }, false)); f.pick(tr("Channel"), &Strip::channel, channelNames()); f.num(tr("Transpose"), &Strip::transpose, -48, 48, {}, tr(" st")); f.check(tr("Ignore the concert's tuning"), &Strip::ignoreTuning);
      f.put(tr("Velocity graph"), curveButton(tr("Velocity graph"), [get] { auto* x = get(); return x ? x->velocityCurve : Curve(); }, f.set<const Curve&>(tr("Velocity graph"), [](Strip& x, const Curve& c) { x.velocityCurve = c; }, true), page)); f.put(tr("Key to velocity"), curveButton(tr("Key to velocity"), [get] { auto* x = get(); return x ? x->noteCurve : Curve(); }, f.set<const Curve&>(tr("Key to velocity"), [](Strip& x, const Curve& c) { x.noteCurve = c; }, true), page)); }
    { Form<Strip> f(s_, formColumn(page, h, tr("Let through"), 180), key, get); f.check(tr("Pitch bend"), &Strip::filterBend, true); f.check(tr("Modulation"), &Strip::filterMod, true); f.check(tr("Sustain"), &Strip::filterSustain, true); f.check(tr("Expression"), &Strip::filterExpression, true); f.check(tr("Aftertouch"), &Strip::filterTouch, true); }
    { auto* fl = formColumn(page, h, tr("Controller changes"), 340); auto* box = new QWidget; auto* g = new QGridLayout(box); g->setContentsMargins(0, 0, 0, 0); g->setSpacing(4); int r = 0;
      auto edit = [this, get](size_t i, std::function<void(CcTransform&)> fn, const QString& k) { s_.edit(tr("Change a controller rule"), [&] { auto* x = get(); if (x && i < x->transforms.size()) fn(x->transforms[i]); }, k.isEmpty() ? k : QString("cct:%1:%2").arg(i).arg(k)); };
      for (size_t i = 0; i < st.transforms.size(); ++i, ++r) { const auto& t = st.transforms[i];
        auto spin = [&](int CcTransform::*m, int col) { struct S : QSpinBox { QString textFromValue(int v) const override { return v == -1 ? tr("Bend") : v == -2 ? tr("Touch") : QString::number(v); } }; auto* w = new S; w->setRange(-2, 127); w->setValue(t.*m); w->setFixedWidth(64); connect(w, &QSpinBox::valueChanged, w, [=](int v) { edit(i, [=](auto& x) { x.*m = v; }, QString::number(col)); }); g->addWidget(w, r, col); };
        spin(&CcTransform::in, 0); g->addWidget(new QLabel(tr("to")), r, 1); spin(&CcTransform::out, 2); auto* b = new QCheckBox(tr("Block")); b->setChecked(t.filter); connect(b, &QCheckBox::toggled, b, [=](bool v) { edit(i, [=](auto& x) { x.filter = v; }, {}); }); g->addWidget(b, r, 3);
        g->addWidget(curveButton(tr("Controller graph"), [get, i] { auto* x = get(); return x && i < x->transforms.size() ? x->transforms[i].curve : Curve(); }, [=](const Curve& c) { edit(i, [=](auto& x) { x.curve = c; }, "curve"); }, box), r, 4);
        auto* d = toolButton("minus", tr("Remove"), {}); connect(d, &QToolButton::clicked, this, [=, this] { s_.edit(tr("Remove a controller rule"), [&] { auto* x = get(); if (x && i < x->transforms.size()) x->transforms.erase(x->transforms.begin() + i); }); }); g->addWidget(d, r, 5); }
      auto* add = new QPushButton(tr("Add a rule")); connect(add, &QPushButton::clicked, this, [=, this] { s_.edit(tr("Add a controller rule"), [&] { if (auto* x = get()) x->transforms.push_back({1, 11}); }); }); g->addWidget(add, r, 0, 1, 4); fl->addRow(box); }
    h->addStretch();
    page = columns(tr("Layer"), h);
    { Form<Strip> f(s_, formColumn(page, h, tr("Keys")), key, get); f.check(tr("Plays"), &Strip::layerBypass, true); f.note(tr("Lowest key"), &Strip::keyLow); f.note(tr("Highest key"), &Strip::keyHigh);
      auto* both = new QWidget; auto* bh = new QHBoxLayout(both); bh->setContentsMargins(0, 0, 0, 0); bh->setSpacing(4); f.put(tr("Learn"), both);
      for (const bool high : {false, true}) { auto* b = new QPushButton(high ? tr("Highest") : tr("Lowest")); b->setObjectName(high ? "learnHigh" : "learnLow"); b->setCheckable(true); b->setWhatsThis(tr("Then play the key on your keyboard.")); bh->addWidget(b); connect(b, &QPushButton::toggled, this, [this, b, high](bool on) { if (on) if (auto* o = b->parentWidget()->findChild<QPushButton*>(high ? "learnLow" : "learnHigh")) o->setChecked(false); learnKey(on ? b : nullptr, high); }); }
      f.num(tr("Floating split below"), &Strip::floatLow, 0, 12); f.num(tr("Floating split above"), &Strip::floatHigh, 0, 12); bool above = false; if (owner) for (auto* n : pathTo(s_.root(), owner->uid)) if (n != owner) for (auto& o : n->strips) above |= o->type == StripType::Instrument || o->type == StripType::External;
      if (above) f.pick(tr("Keys of a strip above"), &Strip::keyOverride, {tr("Stay with that strip"), tr("Are taken by this one"), tr("Play both")}); }
    { Form<Strip> f(s_, formColumn(page, h, tr("Velocity")), key, get); f.num(tr("Softest"), &Strip::velLow, 1, 127); f.num(tr("Loudest"), &Strip::velHigh, 1, 127); f.num(tr("Offset at the softest"), &Strip::velLowOffset, -127, 127); f.num(tr("Offset at the loudest"), &Strip::velHighOffset, -127, 127); }
    { static std::unique_ptr<Strip> layer; auto* c = new QVBoxLayout; auto *copy = new QPushButton(tr("Copy layer")), *put = new QPushButton(tr("Paste layer")); copy->setObjectName("copyLayer"); put->setObjectName("pasteLayer"); put->setEnabled(bool(layer)); put->setWhatsThis(tr("Gives this strip the keys, floating splits and velocities that were copied.")); c->addWidget(copy); c->addWidget(put); c->addStretch(); h->addLayout(c);
      connect(copy, &QPushButton::clicked, this, [get, put] { if (auto* x = get()) { layer = cloneStrip(*x, false); put->setEnabled(true); } });
      connect(put, &QPushButton::clicked, this, [this, get] { if (layer) s_.edit(tr("Paste layer"), [&] { if (auto* x = get()) { const Strip& l = *layer; x->keyLow = l.keyLow; x->keyHigh = l.keyHigh; x->floatLow = l.floatLow; x->floatHigh = l.floatHigh; x->velLow = l.velLow; x->velHigh = l.velHigh; } }); }); }
    h->addStretch();
  }
  if (st.type == StripType::External) { page = columns(tr("MIDI output"), h); Form<Strip> f(s_, formColumn(page, h, tr("External instrument")), key, get); f.choice(tr("Port"), &Strip::midiOut, s_.midiOutputs(), tr("None")); f.pick(tr("Channel"), &Strip::midiOutChannel, channelNames().mid(1), 1); { const int base = counting().programs; auto* pr = new QSpinBox; pr->setRange(base - 1, base + 127); pr->setSpecialValueText(tr("None")); pr->setValue(st.program + base); f.put(tr("Program"), pr); connect(pr, &QSpinBox::valueChanged, pr, f.set<int>(tr("Program"), [base](Strip& x, int v) { x.program = v - base; }, true)); } f.num(tr("Bank, coarse"), &Strip::bankMsb, -1, 127, tr("None")); f.num(tr("Bank, fine"), &Strip::bankLsb, -1, 127, tr("None"));
    f.check(tr("Pass system exclusive data"), &Strip::filterSysEx, true);
    auto* row = new QWidget; auto* rl = new QHBoxLayout(row); rl->setContentsMargins(0, 0, 0, 0); rl->setSpacing(4); auto* pick = new QPushButton(st.midiFile.empty() ? tr("Choose...") : QFileInfo(q(st.midiFile)).fileName()); pick->setObjectName("midiFile"); pick->setToolTip(q(st.midiFile)); pick->setWhatsThis(tr("A MIDI file that goes to the instrument now and each time the patch is chosen.")); rl->addWidget(pick, 1);
    connect(pick, &QPushButton::clicked, this, [this, id] {
      const auto p = QFileDialog::getOpenFileName(this, tr("MIDI file"), {}, tr("MIDI files (*.mid *.midi *.smf)")); auto* x = findStrip(s_.root(), id); if (p.isEmpty() || !x) return;
      s_.edit(tr("Choose a MIDI file"), [&] { x->midiFile = p.toStdString(); }); QString e; if (auto* y = findStrip(s_.root(), id); y && !s_.sendMidiFile(*y, &e, true)) { auto* m = new QMessageBox(QMessageBox::Warning, tr("MIDI file"), tr("%1 was not sent.\n%2").arg(QFileInfo(p).fileName(), e), QMessageBox::Ok, window()); m->setAttribute(Qt::WA_DeleteOnClose); m->open(); } });
    if (!st.midiFile.empty()) { auto* no = new QPushButton(tr("None")); no->setObjectName("noMidiFile"); rl->addWidget(no); connect(no, &QPushButton::clicked, this, [this, id] { s_.edit(tr("Remove the MIDI file"), [&] { if (auto* x = findStrip(s_.root(), id)) x->midiFile.clear(); }); }); }
    f.put(tr("Send MIDI file"), row); h->addStretch(); }
  if (st.type != StripType::Master && st.type != StripType::Metronome) {
    page = columns(tr("Sends"), h); auto* box = new QWidget; auto* g = new QGridLayout(box); g->setSpacing(4); g->setContentsMargins(0, 0, 0, 0); int r = 0;
    for (size_t i = 0; i < st.sends.size(); ++i, ++r) { const auto& sd = st.sends[i]; auto edit = [this, get, i](std::function<void(Send&)> fn, const QString& k) { s_.edit(tr("Change a send"), [&] { auto* x = get(); if (x && i < x->sends.size()) fn(x->sends[i]); }, k.isEmpty() ? k : QString("send:%1:%2").arg(i).arg(k)); };
      auto* b = new QComboBox; for (int k = 1; k <= std::max(64, sd.bus); ++k) b->addItem(tr("Bus %1").arg(k)); b->setCurrentIndex(std::max(1, sd.bus) - 1); b->setAccessibleName(tr("Bus of the send")); connect(b, &QComboBox::activated, b, [=, this](int v) { edit([=, this](auto& x) { x.bus = v + 1; addReturn(s_, id, v + 1); }, {}); }); g->addWidget(b, r, 0);
      auto* lv = new ValueControl(ValueControl::FaderH, tr("Send level"), gainToPos(1)); lv->show01(gainToPos(sd.level)); lv->setMinimumWidth(160); connect(lv, &ValueControl::moved, lv, [=](float v) { edit([=](auto& x) { x.level = posToGain(v); }, "level"); }); g->addWidget(lv, r, 1);
      auto* m = new QComboBox; m->addItems({tr("After pan"), tr("After fader"), tr("Before fader")}); m->setCurrentIndex(int(sd.mode)); connect(m, &QComboBox::activated, m, [=](int v) { edit([=](auto& x) { x.mode = SendMode(v); }, {}); }); g->addWidget(m, r, 2);
      auto* mu = new QCheckBox(tr("Mute")); mu->setChecked(sd.mute); connect(mu, &QCheckBox::toggled, mu, [=](bool v) { edit([=](auto& x) { x.mute = v; }, {}); }); g->addWidget(mu, r, 3);
      auto* d = toolButton("minus", tr("Remove the send"), {}); connect(d, &QToolButton::clicked, this, [=, this] { s_.edit(tr("Remove a send"), [&] { auto* x = get(); if (x && i < x->sends.size()) x->sends.erase(x->sends.begin() + i); }); }); g->addWidget(d, r, 4); }
    if (st.sends.size() < 8) { auto* add = new QPushButton(tr("Add a send")); add->setObjectName("addSend"); connect(add, &QPushButton::clicked, this, [=, this] { s_.edit(tr("Add a send"), [&] { if (auto* x = get()) { Send n; n.bus = int(x->sends.size()) + 1; x->sends.push_back(n); addReturn(s_, id, n.bus); } }); }); g->addWidget(add, r, 0); }
    auto* c = new QVBoxLayout; c->addWidget(box); c->addStretch(); h->addLayout(c); h->addStretch();
  }
  auto* notes = new QPlainTextEdit(q(st.text)); notes->setObjectName(key + ":notes"); notes->setAccessibleName(tr("Notes")); notes->setPlaceholderText(tr("What this strip is for.")); notes->setTabChangesFocus(true); tabs->addTab(notes, tr("Notes"));
  connect(notes, &QPlainTextEdit::textChanged, this, [this, notes, get, key] { s_.edit(tr("Edit notes"), [&] { if (auto* x = get()) x->text = notes->toPlainText().toStdString(); }, key + ":text"); });
}

// ---------------------------------------------------------------- control, as seen from the selected level
void Inspector::controlPages() {
  const QString id = s_.controls().last(); auto* c = s_.control(id); if (!c) return nodePages();
  title_->setText(tr("%1: %2").arg(controlTypeName(c->type), q(c->name)) + (s_.node().kind == Node::Concert ? QString() : tr("  in %1").arg(q(s_.node().name))));
  mapping->show(id); tabs->addTab(mapping, tr("Mappings")); mapping->QWidget::show();
  QHBoxLayout* h; auto* page = columns(tr("Look here"), h); const std::string uid = id.toStdString(), level = s_.node().uid;
  auto get = [this, uid, level]() -> Attributes* { auto p = pathTo(s_.root(), level); return p.empty() ? nullptr : &p.back()->attributes[uid]; };
  const bool has = s_.node().attributes.count(uid); static Attributes blank; const bool concert = s_.node().kind == Node::Concert;
  auto peek = [this, uid, level, has]() -> Attributes* { auto p = pathTo(s_.root(), level); if (p.empty()) return nullptr; auto i = p.back()->attributes.find(uid); blank = {}; return i == p.back()->attributes.end() ? &blank : &i->second; };
  const QString key = "attr:" + id; Form<Attributes> f(s_, formColumn(page, h, tr("At this level")), key, peek);
  auto live = [&](const QString& name, auto fn, bool cont) { using V = std::decay_t<decltype(fn)>; return [this, get, name, fn = V(fn), cont, key](auto v) { s_.edit(tr("Change %1").arg(name.toLower()), [&] { if (auto* a = get()) { a->overrides = true; fn(*a, v); } }, cont ? key + ":" + name : QString()); }; };
  const Attributes now = *peek();
  auto* lb = new QLineEdit(q(now.label)); lb->setPlaceholderText(tr("Parameter name")); f.put(tr("Label"), lb); connect(lb, &QLineEdit::textEdited, lb, live(tr("Label"), [](Attributes& a, const QString& v) { a.label = v.toStdString(); }, true));
  f.put(tr("Colour"), colorButton(std::max(0, now.color), tr("Colour"), live(tr("Colour"), [](Attributes& a, int v) { a.color = v; }, false)));
  auto* hid = new QCheckBox(tr("Hidden")); hid->setChecked(now.hidden); f.put({}, hid, tr("Hidden")); connect(hid, &QCheckBox::toggled, hid, live(tr("Hidden"), [](Attributes& a, bool v) { a.hidden = v; }, false));
  if (c->type == ControlType::Background) { auto* b = new QPushButton(tr("Choose a picture...")); f.put(tr("Picture"), b); connect(b, &QPushButton::clicked, this, [this, get] { const auto p = QFileDialog::getOpenFileName(this, tr("Picture"), {}, pictureFilter()); if (!p.isEmpty()) s_.edit(tr("Change picture"), [&] { if (auto* a = get()) { a->overrides = true; a->image = p.toStdString(); } }); }); }
  if (has && !concert) { auto* b = new QPushButton(tr("Look as above again")); f.put({}, b, tr("Look as above again")); connect(b, &QPushButton::clicked, this, [this, uid, level] { s_.edit(tr("Clear the look"), [&] { pathTo(s_.root(), level).back()->attributes.erase(uid); }); }); }
  if (c->type == ControlType::Text) { auto* t = new QPlainTextEdit(q(now.text)); t->setPlaceholderText(tr("Text at this level")); t->setAccessibleName(tr("Text")); t->setTabChangesFocus(true); h->addWidget(t, 1); connect(t, &QPlainTextEdit::textChanged, this, [t, set = live(tr("Text"), [](Attributes& a, const QString& v) { a.text = v.toStdString(); }, true)] { set(t->toPlainText()); }); }
  { Form<ScreenControl> k(s_, formColumn(page, h, tr("Hardware moves it")), "ctl:" + id, [this, id] { return s_.control(id); }); k.pick(tr("When moved"), &ScreenControl::hwMove, {tr("As in settings"), tr("Jump to it"), tr("Catch the value first"), tr("Move by the same amount")}); }
  h->addStretch();
}

// ---------------------------------------------------------------- layout mode
LayoutInspector::LayoutInspector(Session& s, QWidget* parent) : QScrollArea(parent), s_(s) {
  setWidgetResizable(true); setMinimumWidth(240); setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff); later_.setSingleShot(true); connect(&later_, &QTimer::timeout, this, &LayoutInspector::rebuild);
  auto soon = [this] { later_.start(0); }; connect(&s, &Session::changed, this, soon); connect(&s, &Session::selectionChanged, this, soon); rebuild();
}
void LayoutInspector::rebuild() {
  const int scroll = verticalScrollBar()->value(); auto* fw = window()->focusWidget(); const QString focus = fw && isAncestorOf(fw) ? fw->objectName() : QString();
  auto* w = new QWidget; w->setObjectName("panel"); auto* v = new QVBoxLayout(w); v->setContentsMargins(10, 8, 10, 8); v->setSpacing(12);
  if (s_.controls().isEmpty()) {
    auto* f = formColumn(w, v, tr("Stage"), 0); auto& l = s_.layout(); Node* o = s_.layoutOwner();
    auto* from = new QLabel(tr("Layout of %1").arg(q(o->name))); from->setWordWrap(true); f->addRow(from);
    auto* a = new QComboBox; const std::pair<QString, float> r[] = {{"16 : 10", 1.6f}, {"16 : 9", 16 / 9.f}, {"4 : 3", 4 / 3.f}, {"3 : 2", 1.5f}, {"21 : 9", 21 / 9.f}, {tr("Upright 9 : 16"), 9 / 16.f}}; for (auto& [n, x] : r) a->addItem(n, x);
    for (int i = 0; i < a->count(); ++i) if (std::abs(a->itemData(i).toFloat() - l.width / l.height) < .01f) a->setCurrentIndex(i); a->setObjectName("aspect"); a->setAccessibleName(tr("Proportions")); f->addRow(tr("Proportions"), a);
    connect(a, &QComboBox::activated, this, [this, a](int i) { const float k = a->itemData(i).toFloat(); layout::aspect(s_, k >= 1 ? 1600 : 1000 * k, k >= 1 ? 1600 / k : 1000); });
    auto* hint = new QLabel(tr("Drag controls here from the palette below. Click one to see its settings; Shift+click or draw a frame to take several.")); hint->setProperty("role", "dim"); hint->setWordWrap(true); f->addRow(hint);
  } else if (auto* c = s_.control(s_.controls().last())) {
    const QString id = q(c->uid); auto get = [this, id] { return s_.control(id); }; const QString key = "ctl:" + id;
    auto sub = [this, id] { auto* x = s_.control(id); return x ? &x->hw : nullptr; };
    { Form<ScreenControl> f(s_, formColumn(w, v, controlTypeName(c->type), 0), key, get); if (s_.controls().size() > 1) { auto* l = new QLabel(tr("%1 controls taken; these are the settings of the last. Lift and stamp copies them.").arg(s_.controls().size())); l->setWordWrap(true); l->setProperty("role", "dim"); f.put({}, l, "many"); }
      f.text(tr("Name"), &ScreenControl::name); f.text(tr("Label"), &ScreenControl::label, tr("Parameter name")); f.color(tr("Colour"), &ScreenControl::color); f.color(tr("Text colour"), &ScreenControl::textColor); f.num(tr("Text lines"), &ScreenControl::lines, 0, 3); }
    { Form<ScreenControl> f(s_, formColumn(w, v, tr("Place"), 0), key, get); f.real(tr("Left"), &ScreenControl::x, -100, 4000, 1, {}, 1, 0); f.real(tr("Top"), &ScreenControl::y, -100, 4000, 1, {}, 1, 0); f.real(tr("Width"), &ScreenControl::w, 12, 4000, 1, {}, 1, 0); f.real(tr("Height"), &ScreenControl::h, 12, 4000, 1, {}, 1, 0); }
    const bool own = c->type == ControlType::Keyboard || c->type == ControlType::Selector || c->type == ControlType::Waveform || c->type == ControlType::Text || c->type == ControlType::Background;
    if (own) { Form<ScreenControl> f(s_, formColumn(w, v, tr("Content"), 0), key, get);
      if (c->type == ControlType::Keyboard) { f.num(tr("Keys"), &ScreenControl::keys, 12, 128); f.note(tr("First key"), &ScreenControl::lowKey); f.check(tr("Show layers over the keys"), &ScreenControl::showLayers); }
      if (c->type == ControlType::Keyboard || c->type == ControlType::MidiActivity) f.real(tr("Velocity feel"), &ScreenControl::velocitySensitivity, -100, 100, 5, " %", 100, 0);
      if (c->type == ControlType::Selector) { f.num(tr("Rows"), &ScreenControl::items, 1, 64); f.check(tr("Show sets"), &ScreenControl::viewSets); f.check(tr("Sets in their own column"), &ScreenControl::dualColumn); f.check(tr("Show markers of a playback"), &ScreenControl::markers); }
      if (c->type == ControlType::Waveform) f.check(tr("Hide the ruler"), &ScreenControl::hideRuler);
      if (c->type == ControlType::Text) { auto* t = new QPlainTextEdit(q(c->text)); t->setMaximumHeight(90); t->setTabChangesFocus(true); f.put(tr("Text"), t); connect(t, &QPlainTextEdit::textChanged, t, [t, set = f.set<QString>(tr("Text"), [](ScreenControl& x, QString v) { x.text = v.toStdString(); }, true)] { set(t->toPlainText()); }); f.num(tr("Size"), &ScreenControl::fontSize, 6, 300); f.pick(tr("Alignment"), &ScreenControl::align, {tr("Left"), tr("Centre"), tr("Right")}); }
      if (c->type == ControlType::Background) { f.pick(tr("Tone"), &ScreenControl::panel, {tr("Panel"), tr("Raised"), tr("Dark"), tr("Night"), tr("Clay"), tr("None"), tr("Clear")}); auto* b = new QPushButton(tr("Choose...")); f.put(tr("Picture"), b); connect(b, &QPushButton::clicked, this, [this, set = f.set<QString>(tr("Picture"), [](ScreenControl& x, QString v) { x.image = v.toStdString(); }, false)] { const auto p = QFileDialog::getOpenFileName(this, tr("Picture"), {}, pictureFilter()); if (!p.isEmpty()) set(p); }); f.check(tr("Stretch the picture"), &ScreenControl::stretch); } }
    if (c->type != ControlType::Text && c->type != ControlType::Background && c->type != ControlType::Selector) {
      auto* fl = formColumn(w, v, tr("Hardware"), 0); Form<Assignment> f(s_, fl, key, sub); auto* b = new QPushButton(tr("Learn from the hardware")); connect(b, &QPushButton::clicked, this, &LayoutInspector::learnClicked); fl->addRow(b);
      f.choice(tr("Device"), &Assignment::device, s_.midiInputs(), tr("All devices")); f.pick(tr("Channel"), &Assignment::channel, channelNames()); f.pick(tr("Message"), &Assignment::type, {tr("None"), tr("Controller"), tr("Key"), tr("Pitch bend"), tr("Aftertouch"), tr("Program")});
      if (c->hw.type == Assignment::Cc || (c->hw.type == Assignment::Note && c->type != ControlType::Keyboard) || c->hw.type == Assignment::Program) f.num(tr("Number"), &Assignment::number, 0, 127);
      if (c->type != ControlType::Keyboard) f.pick(tr("Sends"), &Assignment::mode, {tr("Positions"), tr("Steps, two's complement"), tr("Steps, sign bit"), tr("Steps, around 64"), tr("One value"), tr("On and off by turns"), tr("On while held")});
      { auto* t = new QComboBox; t->addItems({tr("By its kind"), tr("Always"), tr("Never")}); t->setCurrentIndex(c->hw.thruAlways ? 1 : c->hw.thruAuto ? 0 : 2); f.put(tr("Pass on to strips"), t); t->setWhatsThis(tr("By its kind: volume, pan, expression, sustain, modulation, pitch bend and aftertouch also reach the instruments. Other controllers only move this control."));
        connect(t, &QComboBox::activated, t, f.set<int>(tr("Pass on to strips"), [](Assignment& a, int i) { a.thruAlways = i == 1; a.thruAuto = i == 0; }, false)); }
       f.choice(tr("Send value to"), &Assignment::feedbackPort, s_.midiOutputs(), tr("Nowhere"));
      Form<ScreenControl> k(s_, fl, key, get); k.check(tr("Show the hardware value"), &ScreenControl::showHardware); k.pick(tr("When moved"), &ScreenControl::hwMove, {tr("As in settings"), tr("Jump to it"), tr("Catch the value first"), tr("Move by the same amount")});
    }
  }
  v->addStretch(); setWidget(w); verticalScrollBar()->setValue(scroll);
  if (!focus.isEmpty()) if (auto* x = findChild<QWidget*>(focus)) x->setFocus();
}

}  // namespace osg::ui
