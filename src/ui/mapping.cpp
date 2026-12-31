#include "mapping.h"
#include "format/mapping.h"
#include <QHBoxLayout>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QTreeWidget>
#include "editors.h"
#include "form.h"
#include "sonora/processor_registry.h"

namespace osg::ui {
using namespace theme;
static constexpr int kMapRole = Qt::UserRole;

MappingBrowser::MappingBrowser(Session& s, QWidget* parent) : QWidget(parent), s_(s) {
  auto* v = new QVBoxLayout(this); v->setContentsMargins(0, 0, 0, 0); v->setSpacing(4);
  find = new QLineEdit; find->setPlaceholderText(tr("Find a parameter or action")); find->setClearButtonEnabled(true); find->setAccessibleName(find->placeholderText());
  tree = new QTreeWidget; tree->setHeaderHidden(true); tree->setIndentation(14); tree->setAccessibleName(tr("Things to map")); v->addWidget(find); v->addWidget(tree, 1);
  setWhatsThis(tr("Double click a parameter or action to let the selected control drive it."));
  connect(find, &QLineEdit::textChanged, this, &MappingBrowser::filter);
  connect(tree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* i) { if (i->data(0, kMapRole).isValid()) emit picked(i->data(0, kMapRole).value<Mapping>()); });
}
void MappingBrowser::fill() {
  QString now;   // a long tree is only built again when what it lists has changed
  for (auto* n : s_.nodePath()) for (auto& st : n->strips) { now += q(st->uid + st->name) + QString::number(st->sends.size()); for (auto* v : {&st->audioFx, &st->midiFx}) for (auto& sl : *v) now += "|" + q(sl.id); now += "|" + q(st->instrument.id); }
  if (now == shown_ && tree->topLevelItemCount()) return;
  shown_ = now;
  const QString text = find->text(); tree->clear();
  auto branch = [&](auto* parent, const QString& t, const QString& ic) { auto* i = new QTreeWidgetItem(parent, {t}); i->setIcon(0, icon(ic, dim)); return i; };
  auto leaf = [&](QTreeWidgetItem* p, const QString& t, const Mapping& m) { auto* i = new QTreeWidgetItem(p, {t}); i->setData(0, kMapRole, QVariant::fromValue(m)); };
  auto* acts = branch(tree, tr("Actions"), "click");
  for (int a = 1; a < int(Action::Count); ++a) { if (Action(a) == Action::SmartTab) continue;   // nothing here has pages of its own
    Mapping m; m.kind = Mapping::DoAction; m.action = Action(a); leaf(acts, actionName(m.action), m); }
  auto* strips = branch(tree, tr("Channel strips"), "tall"); auto* plugs = branch(tree, tr("Plug-ins"), "plug");
  auto path = s_.nodePath(); std::reverse(path.begin(), path.end());
  for (auto* n : path) for (auto& st : n->strips) {
    auto* b = branch(strips, q(st->name), st->icon.empty() ? "speaker" : q(st->icon)); Mapping m; m.strip = st->uid;
    for (auto p : {StripParam::Volume, StripParam::Pan, StripParam::Mute, StripParam::Solo, StripParam::Expression}) { m.param = p; leaf(b, paramName(p), m); }
    m.param = StripParam::SendLevel; for (size_t i = 0; i < st->sends.size(); ++i) { m.index = int(i); leaf(b, tr("Send %1 to bus %2").arg(i + 1).arg(st->sends[i].bus), m); }
    if (st->type == StripType::Instrument || st->type == StripType::External) { auto* c = branch(b, tr("MIDI controllers"), "keys"); m.param = StripParam::MidiCc; for (int i = 0; i < 128; ++i) { m.index = i; leaf(c, tr("Controller %1").arg(i), m); } }
    if (st->type == StripType::External) { m.param = StripParam::Program; m.index = 0; leaf(b, paramName(m.param), m); }
    auto plug = [&](const Slot& sl, int index) {
      if (sl.id.empty() || sl.id == "foreign") return;
      auto p = s_.engine.processor(st->uid, index); std::shared_ptr<sonora::Processor> mine; if (!p) mine = p = sonora::ProcessorRegistry::create(sl.id); if (!p) return;
      auto* pb = branch(plugs, q(st->name) + " / " + q(sl.name), "plug"); Mapping k; k.kind = Mapping::Plugin; k.strip = st->uid; k.slot = index; k.paramId = format::kBypassParam; leaf(pb, tr("Bypass"), k);
      for (int i = 0; i < p->paramCount(); ++i) { const auto pi = p->paramInfo(i); k.paramId = pi.id; leaf(pb, QString::fromUtf8(pi.name), k); }
    };
    plug(st->instrument, -1); for (size_t i = 0; i < st->audioFx.size(); ++i) plug(st->audioFx[i], int(i)); for (size_t i = 0; i < st->midiFx.size(); ++i) plug(st->midiFx[i], 100 + int(i));
  }
  auto* all = branch(tree, tr("All strips"), "group"); Mapping m; m.kind = Mapping::AllStrips; for (auto p : {StripParam::Volume, StripParam::Pan, StripParam::Mute, StripParam::Solo, StripParam::Expression}) { m.param = p; leaf(all, paramName(p), m); }
  auto* cc = branch(all, tr("MIDI controllers"), "keys"); m.param = StripParam::MidiCc; for (int i = 0; i < 128; ++i) { m.index = i; leaf(cc, tr("Controller %1").arg(i), m); }
  if (!text.isEmpty()) filter();
}
void MappingBrowser::filter() {
  const auto words = find->text().split(' ', Qt::SkipEmptyParts);
  std::function<bool(QTreeWidgetItem*, const QString&)> walk = [&](QTreeWidgetItem* i, const QString& above) {
    const QString full = above + " " + i->text(0); bool any = i->childCount() == 0 && std::all_of(words.begin(), words.end(), [&](auto& w) { return full.contains(w, Qt::CaseInsensitive); });
    for (int k = 0; k < i->childCount(); ++k) any |= walk(i->child(k), full);
    i->setHidden(!any); if (i->childCount()) i->setExpanded(!words.isEmpty() && any); return any;
  };
  for (int i = 0; i < tree->topLevelItemCount(); ++i) walk(tree->topLevelItem(i), {});
}

MappingPanel::MappingPanel(Session& s, QWidget* parent) : QWidget(parent), s_(s) {
  auto* h = new QHBoxLayout(this); h->setContentsMargins(pad, pad, pad, pad); h->setSpacing(12);
  auto* left = new QVBoxLayout; left->setSpacing(4); level_ = new QLabel; level_->setProperty("role", "dim"); level_->setWordWrap(true);
  own = new QCheckBox(tr("Own mappings at this level")); own->setWhatsThis(tr("When on, this patch or set replaces what the level above maps to the control."));
  list = new QListWidget; list->setAccessibleName(tr("Mappings of the control")); list->setMaximumWidth(260); list->setMinimumWidth(200);
  auto* row = new QHBoxLayout; row->setSpacing(4); learn = new QPushButton(tr("Learn")); learn->setCheckable(true); learn->setWhatsThis(tr("Then move any fader or plug-in parameter on screen: the control takes it over."));
  auto* add = toolButton("plus", tr("Add a mapping"), tr("One control can drive several things at once.")); auto* del = toolButton("minus", tr("Remove the mapping"), {});
  row->addWidget(learn, 1); row->addWidget(add); row->addWidget(del);
  left->addWidget(own); left->addWidget(level_); left->addWidget(list, 1); left->addLayout(row); h->addLayout(left);
  formBox_ = new QWidget; formBox_->setLayout(new QVBoxLayout); formBox_->layout()->setContentsMargins(0, 0, 0, 0); auto* sc = new QScrollArea; sc->setWidget(formBox_); sc->setWidgetResizable(true); sc->setMinimumWidth(250); h->addWidget(sc, 1);
  browser = new MappingBrowser(s); browser->setMinimumWidth(220); h->addWidget(browser, 1);
  connect(browser, &MappingBrowser::picked, this, &MappingPanel::assign);
  connect(list, &QListWidget::currentRowChanged, this, &MappingPanel::fillForm);
  connect(own, &QCheckBox::clicked, this, [this](bool on) {
    s_.edit(on ? tr("Give the control its own mappings") : tr("Use the mappings of the level above"), [&] { Node& n = s_.node(); const auto id = control_.toStdString();
      if (!on) n.mappings.erase(id); else { const auto* e = effectiveMappings(s_.nodePath(), id); n.mappings[id] = e ? *e : std::vector<Mapping>(); } });
  });
  connect(add, &QToolButton::clicked, this, [this] { s_.edit(tr("Add a mapping"), [&] { auto& v = s_.node().mappings[control_.toStdString()]; if (auto* e = effectiveMappings(s_.nodePath(), control_.toStdString()); v.empty() && e) v = *e; Mapping m; m.kind = Mapping::DoAction; v.push_back(m); }); fillList(); list->setCurrentRow(list->count() - 1); });
  connect(del, &QToolButton::clicked, this, [this] { const int r = list->currentRow(); const auto id = control_.toStdString(); if (const auto* e = effectiveMappings(s_.nodePath(), id); e && r >= 0 && r < int(e->size())) s_.edit(tr("Remove a mapping"), [&] { auto v = *e; v.erase(v.begin() + r); s_.node().mappings[id] = v; }); fillList(); });
  connect(&s, &Session::touched, this, [this](const Mapping& m) { if (learn->isChecked() && isVisible()) { learn->setChecked(false); assign(m); } });
}
void MappingPanel::setLearning(bool on) { learn->setChecked(on); }
bool MappingPanel::learning() const { return learn->isChecked(); }
void MappingPanel::show(const QString& c) { const bool same = c == control_; control_ = c; const int r = same ? list->currentRow() : 0; browser->fill(); fillList(); if (list->count()) list->setCurrentRow(std::clamp(r, 0, list->count() - 1)); }
std::vector<Mapping>* MappingPanel::edited() { auto& m = s_.node().mappings; auto i = m.find(control_.toStdString()); return i == m.end() ? nullptr : &i->second; }
void MappingPanel::fillList() {
  Node* from = nullptr; const auto* v = effectiveMappings(s_.nodePath(), control_.toStdString(), &from); const bool mine = from == &s_.node();
  { const QSignalBlocker b(list); const int r = list->currentRow(); list->clear(); if (v) for (auto& m : *v) list->addItem(s_.mappingName(m)); list->setCurrentRow(std::min(r < 0 ? 0 : r, list->count() - 1)); }
  { const QSignalBlocker b(own); own->setChecked(mine); own->setVisible(s_.node().kind != Node::Concert); }
  level_->setText(!v ? tr("Nothing mapped yet. Pick something on the right, or use Learn.") : mine ? tr("Set in %1").arg(q(s_.node().name)) : tr("Comes from %1. A change here makes it this level's own.").arg(q(from->name)));
  fillForm();
}
void MappingPanel::assign(const Mapping& m) {
  const int r = std::max(0, list->currentRow()); const auto id = control_.toStdString();
  s_.edit(tr("Map %1").arg(s_.mappingName(m)), [&] {
    const auto* e = effectiveMappings(s_.nodePath(), id); auto v = e ? *e : std::vector<Mapping>();
    if (v.empty()) v.push_back(m); else { auto& t = v[std::min<size_t>(r, v.size() - 1)]; t.kind = m.kind; t.strip = m.strip; t.param = m.param; t.index = m.index; t.slot = m.slot; t.paramId = m.paramId; t.action = m.action; t.step = 0; t.raw.clear(); t.hasSaved = false; }
    s_.node().mappings[id] = v;
  });
}
void MappingPanel::change(const QString& name, std::function<void(Mapping&)> fn, bool continuous) {
  const int r = list->currentRow(); const auto id = control_.toStdString();
  s_.edit(name, [&] { const auto* e = effectiveMappings(s_.nodePath(), id); if (!e || r < 0 || r >= int(e->size())) return; auto v = *e; fn(v[r]); s_.node().mappings[id] = v; }, continuous ? QString("map:%1:%2:%3").arg(control_).arg(r).arg(name) : QString());
}
void MappingPanel::fillForm() {
  if (form_) { form_->hide(); form_->deleteLater(); }
  form_ = new QWidget; formBox_->layout()->addWidget(form_); auto* l = new QFormLayout(form_); l->setContentsMargins(0, 0, 0, 0); l->setVerticalSpacing(4); l->setFieldGrowthPolicy(QFormLayout::FieldsStayAtSizeHint);
  const auto* v = effectiveMappings(s_.nodePath(), control_.toStdString()); const int r = list->currentRow();
  if (!v || r < 0 || r >= int(v->size())) return;
  const Mapping m = (*v)[r];
  auto percent = [&](const QString& name, float val, auto set) { auto* w = new QDoubleSpinBox; w->setRange(0, 100); w->setDecimals(1); w->setSuffix(" %"); w->setValue(val * 100); w->setAccessibleName(name); w->setObjectName("map:" + name); w->setFixedWidth(90); connect(w, &QDoubleSpinBox::valueChanged, this, [=, this](double x) { change(name, [=](Mapping& k) { set(k, float(x / 100)); }, true); }); return w; };
  auto tick = [&](const QString& name, bool val, auto set) { auto* w = new QCheckBox(name); w->setChecked(val); w->setObjectName("map:" + name); connect(w, &QCheckBox::toggled, this, [=, this](bool x) { change(name, [=](Mapping& k) { set(k, x); }); }); return w; };
  auto* head = new QLabel(s_.mappingName(m)); head->setProperty("role", "head"); head->setWordWrap(true); l->addRow(head);
  const bool program = m.kind == Mapping::Strip && m.param == StripParam::Program;   // written as programs, not as a part of the range
  auto edge = [&](const QString& name, float val, std::function<void(Mapping&, float)> set) -> QWidget* {
    if (!program) return percent(name, val, set);
    const int base = counting().programs; auto* w = new QSpinBox; w->setRange(base, base + 127); w->setValue(int(std::lround(val * 127)) + base); w->setAccessibleName(name); w->setObjectName("map:" + name); w->setFixedWidth(90); connect(w, &QSpinBox::valueChanged, this, [=, this](int x) { change(name, [=](Mapping& k) { set(k, float(x - base) / 127); }, true); }); return w; };
  auto* range = new QWidget; auto* rl = new QHBoxLayout(range); rl->setContentsMargins(0, 0, 0, 0); rl->addWidget(edge(tr("Lowest value"), m.min, [](Mapping& k, float x) { k.min = x; })); rl->addWidget(new QLabel(tr("to"))); rl->addWidget(edge(tr("Highest value"), m.max, [](Mapping& k, float x) { k.max = x; })); l->addRow(tr("Range"), range);
  if (m.kind != Mapping::DoAction || m.action == Action::Tempo || m.action == Action::MasterTuning) {
    auto* box = new QWidget; auto* bl = new QHBoxLayout(box); bl->setContentsMargins(0, 0, 0, 0); auto* w = new QComboBox; w->addItems({tr("Sets the value"), tr("One step up"), tr("One step down"), tr("One step up, then from the start")}); w->setCurrentIndex(m.step); w->setObjectName("map:step"); w->setAccessibleName(tr("Each press")); w->setMinimumWidth(160); bl->addWidget(w);
    connect(w, &QComboBox::activated, this, [this](int i) { change(tr("Change what a press does"), [=](Mapping& k) { k.step = i; }); });
    if (m.step) { auto* by = percent(tr("Size of a step"), m.stepSize, [](Mapping& k, float x) { k.stepSize = x; }); by->setSpecialValueText(tr("Smallest")); bl->addWidget(by); }
    l->addRow(tr("Each press"), box);
  }
  auto* shape = new QWidget; auto* sl = new QHBoxLayout(shape); sl->setContentsMargins(0, 0, 0, 0);
  sl->addWidget(curveButton(tr("Graph"), [this, r] { const auto* e = effectiveMappings(s_.nodePath(), control_.toStdString()); return e && r < int(e->size()) ? (*e)[r].curve : Curve(); }, [&s = s_, r, m, id = control_.toStdString(), at = s_.node().uid](const Curve& c) {   // the window may stay open while something else is selected
    const auto path = pathTo(s.root(), at); const auto* e = path.empty() ? nullptr : effectiveMappings(path, id); if (!e || r >= int(e->size())) return;
    if (auto& k = (*e)[r]; k.kind != m.kind || k.strip != m.strip || k.param != m.param || k.index != m.index || k.slot != m.slot || k.paramId != m.paramId || k.action != m.action) return;
    s.edit(tr("Change graph"), [&] { auto v = *e; v[r].curve = c; path.back()->mappings[id] = v; }, QString("graph:%1:%2:%3").arg(q(at), q(id)).arg(r));
  }, shape, 100));
  auto* inv = new QPushButton(tr("Invert")); inv->setCheckable(true); inv->setChecked(m.min > m.max); sl->addWidget(inv); connect(inv, &QPushButton::clicked, this, [this] { change(tr("Invert the range"), [](Mapping& k) { std::swap(k.min, k.max); }); }); l->addRow(tr("Graph"), shape);
  auto* saved = new QWidget; auto* vl = new QHBoxLayout(saved); vl->setContentsMargins(0, 0, 0, 0); auto* has = tick(tr("Saved value"), m.hasSaved, [this](Mapping& k, bool x) { k.hasSaved = x; if (x) k.saved = s_.engine.controlValue(control_.toStdString()); }); has->setText({}); has->setAccessibleName(tr("Saved value")); vl->addWidget(has);
  auto* sv = percent(tr("Saved value amount"), m.saved, [](Mapping& k, float x) { k.saved = x; k.hasSaved = true; }); sv->setEnabled(m.hasSaved); vl->addWidget(sv); l->addRow(tr("Saved value"), saved);
  auto* op = new QComboBox; op->addItems({tr("As in settings"), tr("Keep the value"), tr("Back to saved value"), tr("Match the hardware")}); op->setCurrentIndex(int(m.onPatch)); op->setAccessibleName(tr("On patch change")); op->setMinimumWidth(160); connect(op, &QComboBox::activated, this, [this](int i) { change(tr("Change what a new patch does"), [=](Mapping& k) { k.onPatch = OnPatch(i); }); }); l->addRow(tr("New patch"), op);
  l->addRow(tick(tr("Follow note velocity"), m.useVelocity, [](Mapping& k, bool x) { k.useVelocity = x; }));
}

}  // namespace osg::ui
