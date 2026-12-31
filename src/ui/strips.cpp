#include "strips.h"
#include "library.h"
#include <QFileInfo>
#include <QInputDialog>
#include <QMessageBox>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDialogButtonBox>
#include <QDrag>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include "format/concert_file.h"
#include <QLineEdit>
#include <QMimeData>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QStyle>
#include <QWidgetAction>
#include "audio/plugin_scanner.h"
#include "sonora/processor_registry.h"

namespace osg::ui {
using namespace theme;
static constexpr const char *kSlotMime = "application/x-openstage-slot", *kStripMime = "application/x-openstage-strip";
static Slot slotClip; static bool haveSlot = false;
static std::unique_ptr<Strip> stripClip;

bool isMidiFx(const std::string& c) { return c.rfind("MIDI", 0) == 0; }
QString processorName(const std::string& id) { auto* d = sonora::ProcessorRegistry::find(id); if (!d) return {}; const QString n = q(d->displayName); const int i = n.indexOf(" ("); return i > 0 ? n.left(i) : n; }
std::string substituteFor(const Slot& s, bool instrument) {
  if (const auto near = suggestSubstitute(s.name); !near.empty()) if (auto* d = sonora::ProcessorRegistry::find(near); d && d->isInstrument == instrument) return near;
  const QString n = q(s.name).toLower();
  using Table = std::vector<std::pair<const char*, const char*>>;
  static const Table fx{{"eq", "sonora.eq8"}, {"comp", "sonora.comp"}, {"limit", "sonora.limiter"}, {"gate", "sonora.gate"}, {"expander", "sonora.gate"}, {"ess", "sonora.deesser"}, {"chorus", "sonora.chorus"}, {"ensemble", "sonora.chorus"},
    {"flang", "sonora.flanger"}, {"phas", "sonora.phaser"}, {"trem", "sonora.tremolo"}, {"rotor", "sonora.rotary"}, {"rotary", "sonora.rotary"}, {"echo", "sonora.delay"}, {"delay", "sonora.delay"}, {"verb", "sonora.reverb"}, {"space", "sonora.convreverb"}, {"tune", "sonora.autotune"}, {"pitch", "sonora.pitch"},
    {"harmon", "sonora.harmonizer"}, {"bit", "sonora.bitcrusher"}, {"dist", "sonora.saturator"}, {"drive", "sonora.tube"}, {"fuzz", "sonora.saturator"}, {"amp", "sonora.tube"}, {"pedal", "sonora.tube"}, {"filter", "sonora.filter"}, {"wah", "sonora.filter"}, {"gain", "sonora.utility"}, {"direction", "sonora.imager"}, {"loop", "osg.loopback"}, {"play", "osg.playback"},
    {"arp", "osg.arp"}, {"chord", "osg.chord"}, {"transpos", "osg.transpose"}, {"velocity", "osg.velocity"}, {"repeater", "osg.noterepeat"}, {"random", "osg.random"}, {"modifier", "osg.modifier"}, {"modulator", "osg.modifier"}, {"script", "osg.script"}};
  static const Table inst{{"piano", "sonora.piano"}, {"organ", "sonora.organ"}, {"b3", "sonora.organ"}, {"fm", "sonora.fm"}, {"drum", "sonora.drums"}, {"sampler", "sonora.sampler"}, {"playback", "osg.playback"}, {"", "sonora.synth"}};
  for (auto& [k, id] : instrument ? inst : fx) if (n.contains(QLatin1String(k)) && sonora::ProcessorRegistry::find(id)) return id;
  return {};
}

SlotButton::SlotButton(Session& s, std::string st, int sl, const QString& role, QWidget* parent) : QAbstractButton(parent), strip(std::move(st)), slot(sl), s_(s) {
  setFocusPolicy(Qt::TabFocus); setAcceptDrops(true); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed); setFixedHeight(20);
  auto* x = s.slot(strip, slot); const bool empty = !x || (x->id.empty() && x->name.empty());
  setObjectName(QString("slot:%1:%2").arg(q(strip)).arg(slot)); setAccessibleName(empty ? tr("%1: empty").arg(role) : tr("%1: %2").arg(role, q(x->name)));
  const QString bad = s.slotProblem(strip, slot); setToolTip(!bad.isEmpty() ? bad : empty ? role : x->id == "foreign" ? tr("%1 cannot run here. Its settings are kept; the menu offers a substitute.").arg(q(x->name)) : role + ": " + q(x->name)); setWhatsThis(tr("Click to open, left tab to bypass, right side for the menu. Drag to move, Ctrl+drag to copy."));
}
void SlotButton::paintEvent(QPaintEvent*) {
  QPainter p(this); const QRect r = rect().adjusted(0, 0, -1, -2); auto* x = s_.slot(strip, slot); const bool empty = !x || (x->id.empty() && x->name.empty());
  if (empty) { p.setPen(QPen(hasFocus() || underMouse() ? accent : QColor(0x3b, 0x4c, 0x47), 1, Qt::DashLine)); p.drawRect(r); p.setPen(dim); p.drawText(r, Qt::AlignCenter, slot == -1 ? tr("Instrument") : slot >= 100 ? tr("MIDI FX") : tr("Effect")); return; }
  const bool foreign = x->id == "foreign" || !s_.slotProblem(strip, slot).isEmpty(), off = x->bypass; p.fillRect(r, off || foreign ? stage : raised); p.fillRect(QRect(0, 0, 4, r.height() + 1), foreign ? warn : off ? QColor(0x4a, 0x55, 0x50) : on);
  if (foreign) { p.setPen(QPen(warn, 1, Qt::DashLine)); p.drawRect(r); } else if (hasFocus()) { p.setPen(accent); p.drawRect(r); }
  auto f = font(); f.setPixelSize(11); f.setStrikeOut(off); p.setFont(f); p.setPen(foreign ? warn : off ? dim : theme::text); p.drawText(r.adjusted(8, 0, -12, 0), Qt::AlignVCenter, QFontMetrics(f).elidedText(q(x->name), Qt::ElideRight, r.width() - 20));
  p.setPen(dim); const int m = r.width() - 8, y = r.height() / 2; p.drawLine(m - 3, y - 1, m, y + 2); p.drawLine(m, y + 2, m + 3, y - 1);
}
void SlotButton::choose(const std::string& id, const QString& name) {
  int where = slot;
  s_.captureStates(); s_.edit(tr("Insert %1").arg(name), [&] {
    Strip* st = findStrip(s_.root(), strip); if (!st) return; Slot n; n.id = id; n.name = name.toStdString();
    if (const Slot* old = s_.slot(strip, slot); old && old->id == "foreign") n.state = old->state;   // the original block stays in the file
    if (slot < 0) { st->instrument = n; return; }
    auto& v = slot >= 100 ? st->midiFx : st->audioFx; const size_t i = slot % 100;
    if (i < v.size()) v[i] = n; else { v.push_back(n); where = slot / 100 * 100 + int(v.size()) - 1; }
  });
  emit openWindow(q(strip), where);
}
void SlotButton::bypass() { if (s_.slot(strip, slot)) s_.edit(tr("Bypass"), [&] { auto* x = s_.slot(strip, slot); x->bypass = !x->bypass; }); Mapping m; m.kind = Mapping::Plugin; m.strip = strip; m.slot = slot; m.paramId = -1; s_.touch(m); }
void SlotButton::clear() {
  if (!s_.slot(strip, slot)) return;
  s_.captureStates(); s_.edit(tr("Remove %1").arg(q(s_.slot(strip, slot)->name)), [&] { Strip* st = findStrip(s_.root(), strip); if (slot < 0) st->instrument = {}; else { auto& v = slot >= 100 ? st->midiFx : st->audioFx; v.erase(v.begin() + slot % 100); s_.shiftSlots(strip, slot, -1, slot); } });
}
void SlotButton::copy() { if (s_.slot(strip, slot)) { s_.captureAll(); slotClip = *s_.slot(strip, slot); haveSlot = true; } }
void SlotButton::paste() { if (!haveSlot) return; s_.captureStates(); s_.edit(tr("Paste %1").arg(q(slotClip.name)), [&] { Strip* st = findStrip(s_.root(), strip); if (slot < 0) { st->instrument = slotClip; return; } auto& v = slot >= 100 ? st->midiFx : st->audioFx; const size_t i = slot % 100; if (i < v.size()) v[i] = slotClip; else v.push_back(slotClip); }); }
void SlotButton::move(int by) { s_.moveSlot(strip, slot, strip, slot + by, false); }
void SlotButton::fillMenu(QMenu& m) {
  auto* x = s_.slot(strip, slot); const bool full = x && !(x->id.empty() && x->name.empty());
  auto act = [&](QMenu& to, const QString& t, auto fn, bool enabled = true) { auto* a = to.addAction(t); a->setEnabled(enabled); connect(a, &QAction::triggered, this, fn); return a; };
  if (full && x->id == "foreign") { const auto sub = substituteFor(*x, slot < 0); act(m, sub.empty() ? tr("%1 cannot run here").arg(q(x->name)) : tr("Use %1 instead").arg(processorName(sub)), [=, this] { choose(sub, processorName(sub)); }, !sub.empty()); m.addSeparator(); }
  if (full) { if (x->id != "foreign") act(m, tr("Open window"), [this] { emit openWindow(q(strip), slot); }); act(m, x->bypass ? tr("Turn on") : tr("Bypass"), [this] { bypass(); }); act(m, tr("Copy"), [this] { copy(); }); }
  act(m, tr("Paste"), [this] { paste(); }, haveSlot);
  if (full) { if (slot >= 0) { auto* st = findStrip(s_.root(), strip); const int n = int((slot >= 100 ? st->midiFx : st->audioFx).size()); act(m, tr("Move up"), [this] { move(-1); }, slot % 100 > 0); act(m, tr("Move down"), [this] { move(1); }, slot % 100 < n - 1); } act(m, tr("Remove"), [this] { clear(); }); }
  m.addSeparator(); auto* field = new QLineEdit; field->setObjectName("findPlugin"); field->setPlaceholderText(tr("Find a plug-in")); field->setAccessibleName(tr("Find a plug-in")); field->setClearButtonEnabled(true); auto* top = new QWidgetAction(&m); top->setDefaultWidget(field); m.addAction(top);
  QMap<QString, QMenu*> cats; std::vector<std::pair<QString, std::string>> all;
  for (auto& d : sonora::ProcessorRegistry::list()) {
    if (d.id.rfind("vst3:", 0) == 0 || (slot < 0 ? !d.isInstrument : slot >= 100 ? !isMidiFx(d.category) : d.isInstrument || isMidiFx(d.category))) continue;
    QMenu* to = &m; if (slot >= 0 && slot < 100) { auto*& c = cats[q(d.category)]; if (!c) c = m.addMenu(q(d.category)); to = c; }
    const std::string id = d.id; const QString n = processorName(id); all.push_back({n, id}); auto* a = act(*to, n, [=, this] { choose(id, n); }); a->setCheckable(true); a->setChecked(full && x->id == id);
  }
  if (slot < 100) { auto* v = m.addMenu(tr("VST3")); QMap<QString, QMenu*> makers;
    for (auto& p : tram::PluginScanner::instance().plugins()) if (p.instrument == (slot < 0)) { const QString maker = p.vendor.empty() ? tr("Other") : q(p.vendor); auto*& k = makers[maker]; if (!k) k = v->addMenu(maker); const std::string id = "vst3:" + p.uid; const QString n = q(p.name); all.push_back({n, id}); act(*k, n, [=, this] { choose(id, n); }); }
    if (v->isEmpty()) v->addAction(tr("None found. Scan from Settings."))->setEnabled(false); }
  // While something is typed the menu is a flat list of what matches.
  const auto usual = m.actions(); auto hits = std::make_shared<std::vector<QAction*>>();
  connect(field, &QLineEdit::textChanged, &m, [this, &m, usual, hits, all, top](const QString& t) {
    for (auto* a : *hits) delete a; hits->clear(); const QString want = t.trimmed(); for (auto* a : usual) if (a != top) a->setVisible(want.isEmpty()); if (want.isEmpty()) return;
    for (auto& [n, id] : all) if (n.contains(want, Qt::CaseInsensitive) && hits->size() < 24) { auto* a = m.addAction(n + (id.rfind("vst3:", 0) ? QString() : "  VST3")); connect(a, &QAction::triggered, this, [this, id, n] { choose(id, n); }); hits->push_back(a); }
    if (hits->empty()) { auto* a = m.addAction(tr("Nothing found")); a->setEnabled(false); hits->push_back(a); }
  });
  connect(field, &QLineEdit::returnPressed, &m, [&m, hits] { if (!hits->empty() && hits->front()->isEnabled()) { auto* a = hits->front(); m.close(); a->trigger(); } });
  connect(&m, &QMenu::aboutToShow, field, [field] { QTimer::singleShot(0, field, [field] { field->setFocus(); }); });
}
void SlotButton::popup() { auto* m = new QMenu(this); m->setAttribute(Qt::WA_DeleteOnClose); fillMenu(*m); m->popup(mapToGlobal(QPoint(0, height()))); }
void SlotButton::mousePressEvent(QMouseEvent* e) { press_ = e->pos(); s_.selectStrip(strip); }
void SlotButton::mouseMoveEvent(QMouseEvent* e) {
  if (!(e->buttons() & Qt::LeftButton) || (e->pos() - press_).manhattanLength() < QApplication::startDragDistance() || !s_.slot(strip, slot)) return;
  auto* d = new QDrag(this); auto* m = new QMimeData; m->setData(kSlotMime, (q(strip) + "\n" + QString::number(slot)).toUtf8()); d->setMimeData(m); d->setPixmap(grab()); press_ = {-1000, -1000}; d->exec(Qt::CopyAction | Qt::MoveAction, Qt::MoveAction);
}
void SlotButton::mouseReleaseEvent(QMouseEvent* e) {
  if (e->button() != Qt::LeftButton || !rect().contains(e->pos()) || press_.x() < 0) return;
  auto* x = s_.slot(strip, slot);
  if (!x || (x->id.empty() && x->name.empty()) || e->pos().x() > width() - 16) popup(); else if (e->pos().x() < 10) bypass(); else if (x->id == "foreign") popup(); else emit openWindow(q(strip), slot);
}
void SlotButton::contextMenuEvent(QContextMenuEvent*) { popup(); }
void SlotButton::keyPressEvent(QKeyEvent* e) {
  auto* x = s_.slot(strip, slot); const bool full = x && !x->id.empty();
  if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter || e->key() == Qt::Key_Space) { if (full && x->id != "foreign" && e->key() != Qt::Key_Space) emit openWindow(q(strip), slot); else popup(); }
  else if (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) clear(); else QAbstractButton::keyPressEvent(e);
}
void SlotButton::dragEnterEvent(QDragEnterEvent* e) {
  if (auto* x = s_.slot(strip, slot); x && x->id == "osg.playback" && audioFiles(e->mimeData()).size() == 1) return e->acceptProposedAction();
  const auto p = QString::fromUtf8(e->mimeData()->data(kSlotMime)).split('\n'); if (p.size() != 2) return;
  const int from = p[1].toInt(); if ((from < 0) == (slot < 0) && (from >= 100) == (slot >= 100)) { e->setDropAction(e->modifiers() & Qt::ControlModifier ? Qt::CopyAction : Qt::MoveAction); e->accept(); }
}
void SlotButton::dropEvent(QDropEvent* e) {
  if (const auto f = audioFiles(e->mimeData()); f.size() == 1) { e->acceptProposedAction(); s_.edit(tr("Load %1").arg(QFileInfo(f[0]).fileName()), [&] { if (auto* y = s_.slot(strip, slot)) y->file = f[0].toStdString(); }); return; }
  const auto p = QString::fromUtf8(e->mimeData()->data(kSlotMime)).split('\n'); if (p.size() != 2) return; e->accept(); s_.moveSlot(p[0].toStdString(), p[1].toInt(), strip, slot, e->modifiers() & Qt::ControlModifier); }

// ---------------------------------------------------------------- strip columns
namespace {
class NameTag : public QAbstractButton {   // foot of a strip: select, rename with a double click, drag to reorder
 public:
  NameTag(Session& s, const Strip& st, QWidget* parent) : QAbstractButton(parent), s_(s), uid_(st.uid) { setObjectName("nameTag"); setText(q(st.name)); setFixedHeight(24); setFocusPolicy(Qt::StrongFocus); setAccessibleName(QObject::tr("Strip %1").arg(q(st.name))); setToolTip(QObject::tr("Click selects, double click renames, drag reorders")); }
  void rename() {
    auto* s = findStrip(s_.root(), uid_); if (!s) return;
    auto* e = new QLineEdit(q(s->name), this); e->setObjectName("rename"); e->setGeometry(rect()); e->selectAll(); e->show(); e->setFocus();
    connect(e, &QLineEdit::editingFinished, this, [this, e] { if (e->isHidden()) return; e->hide(); e->deleteLater(); if (const auto t = e->text().trimmed(); !t.isEmpty()) s_.edit(QObject::tr("Rename strip"), [&] { if (auto* x = findStrip(s_.root(), uid_)) x->name = t.toStdString(); }); });
  }
 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter p(this); auto* s = findStrip(s_.root(), uid_); if (!s) return;
    const bool sel = s_.strip() == s; const QColor c = swatch(s->color); p.fillRect(rect(), sel ? c : QColor(c.red(), c.green(), c.blue(), 70)); if (hasFocus()) { p.setPen(accent); p.drawRect(rect().adjusted(0, 0, -1, -1)); }
    auto f = font(); f.setPixelSize(11); f.setBold(sel); p.setFont(f); p.setPen(sel ? line : theme::text); p.drawText(rect().adjusted(4, 0, -4, 0), Qt::AlignCenter, QFontMetrics(f).elidedText(q(s->name), Qt::ElideRight, width() - (tuned ? 26 : 8)));
    if (tuned) { p.setRenderHint(QPainter::Antialiasing); p.setPen(QPen(sel ? line : accent, 1.5)); QPainterPath f(QPointF(5, 5)); f.lineTo(5, 10); f.cubicTo(5, 14, 11, 14, 11, 10); f.lineTo(11, 5); f.moveTo(8, 13); f.lineTo(8, 19); p.drawPath(f); }   // a fork: the tuner hears this one
  }
  void mousePressEvent(QMouseEvent* e) override { press_ = e->pos(); s_.selectStrip(uid_); }
  void mouseDoubleClickEvent(QMouseEvent*) override { rename(); }
  void keyPressEvent(QKeyEvent* e) override { if (e->key() == Qt::Key_F2) rename(); else if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Space) s_.selectStrip(uid_); else if (e->key() == Qt::Key_Left || e->key() == Qt::Key_Right) beside(e->key() == Qt::Key_Right ? 1 : -1); else QAbstractButton::keyPressEvent(e); }
  void mouseMoveEvent(QMouseEvent* e) override { if (!(e->buttons() & Qt::LeftButton) || (e->pos() - press_).manhattanLength() < 10) return; auto* d = new QDrag(this); auto* m = new QMimeData; m->setData(kStripMime, QByteArray::fromStdString(uid_)); d->setMimeData(m); d->setPixmap(grab()); d->exec(Qt::MoveAction); }
 public:
  bool tuned = false; std::function<void(int)> beside;
 private:
  Session& s_; std::string uid_; QPoint press_;
};
class Column : public QWidget {
 public:
  Column(StripsView* v, Session& s, std::string uid) : v_(v), s_(s), uid_(std::move(uid)) { setAcceptDrops(true); setFixedWidth(94); }
 protected:
  void paintEvent(QPaintEvent*) override { QPainter p(this); auto* s = findStrip(s_.root(), uid_); const bool sel = s && s_.strip() == s; p.fillRect(rect(), sel ? QColor(0x22, 0x2f, 0x2c) : panel); p.fillRect(QRect(width() - 1, 0, 1, height()), line); if (sel) p.fillRect(QRect(0, 0, width() - 1, 2), accent); }
  void mousePressEvent(QMouseEvent*) override { s_.selectStrip(uid_); if (auto* n = findChild<QAbstractButton*>("nameTag")) n->setFocus(); }
  void contextMenuEvent(QContextMenuEvent* e) override {
    s_.selectStrip(uid_); auto* m = new QMenu(this); m->setAttribute(Qt::WA_DeleteOnClose);
    m->addAction(QObject::tr("Copy strip"), v_, [v = v_] { v->copySelected(); }); m->addAction(QObject::tr("Paste strip"), v_, [v = v_] { v->paste(); })->setEnabled(bool(stripClip)); m->addAction(QObject::tr("Duplicate"), v_, [v = v_] { v->duplicateSelected(); });
    m->addAction(QObject::tr("Save strip as a sound..."), v_, [this] {
      auto* in = new QInputDialog(window()); in->setAttribute(Qt::WA_DeleteOnClose); in->setWindowTitle(QObject::tr("Save strip")); in->setLabelText(QObject::tr("Name in your library:")); in->setTextValue(q(s_.strip()->name));
      QObject::connect(in, &QInputDialog::textValueSelected, v_, [v = v_, &s = s_, id = uid_](const QString& n) { s.captureAll(); auto* x = findStrip(s.root(), id); if (!x) return; Node one; one.uid = newUid(); one.name = n.trimmed().toStdString(); one.icon = x->icon; one.strips.push_back(cloneStrip(*x, true)); QString e;
        if (!saveSound(one, n, &e)) { auto* m = new QMessageBox(QMessageBox::Warning, QObject::tr("Save strip"), e, QMessageBox::Ok, v->window()); m->setAttribute(Qt::WA_DeleteOnClose); m->open(); } for (auto* l : v->window()->findChildren<LibraryView*>()) l->refresh(); }); in->open(); });
    m->addSeparator(); m->addAction(QObject::tr("Delete strip"), v_, [v = v_] { v->removeSelected(); }); m->popup(e->globalPos());
  }
  void dragEnterEvent(QDragEnterEvent* e) override { if (e->mimeData()->hasFormat(kStripMime)) e->acceptProposedAction(); }
  void dropEvent(QDropEvent* e) override { e->acceptProposedAction(); v_->moveStrip(e->mimeData()->data(kStripMime).toStdString(), uid_); }
 private:
  StripsView* v_; Session& s_; std::string uid_;
};
QToolButton* letter(const QString& t, const QString& name, const QColor& lit, QWidget* parent) {
  auto* b = new QToolButton(parent); b->setText(t); b->setCheckable(true); b->setAccessibleName(name); b->setToolTip(name); b->setFocusPolicy(Qt::TabFocus); b->setFixedSize(34, 20);
  b->setStyleSheet(QString("QToolButton{padding:0;min-height:0;} QToolButton:checked{background:%1;color:%2;border-color:%1;} QToolButton[silenced=\"true\"]{color:%1;border:1px dashed %1;}").arg(lit.name(), line.name())); return b;
}
}  // namespace

StripsView::StripsView(Session& s, QWidget* parent) : QWidget(parent), s_(s) {
  setObjectName("panel"); setAttribute(Qt::WA_StyledBackground); setMinimumWidth(210); setAcceptDrops(true); auto* v = new QVBoxLayout(this); v->setContentsMargins(0, 0, 0, 0); v->setSpacing(0);
  auto* bar = new QHBoxLayout; bar->setContentsMargins(6, 4, 6, 4); bar->setSpacing(4); auto* t = new QLabel(tr("Channel strips")); t->setProperty("role", "head"); bar->addWidget(t); bar->addStretch();
  auto* tall = toolButton("tall", tr("Long faders"), tr("Hides the plug-ins to leave room for the faders."), true); auto* flow = toolButton("flow", tr("Signal flow"), tr("Also shows the strips of the set and the concert this patch runs through."), true); auto* add = toolButton("plus", tr("Add strips"), tr("Adds audio, instrument, external or bus strips to the selected level."));
  tall->setObjectName("longFaders"); flow->setObjectName("flowButton"); add->setObjectName("addStrip");
  for (auto* b : {tall, flow, add}) bar->addWidget(b);
  v->addLayout(bar); area_ = new QScrollArea; area_->setWidgetResizable(true); area_->setAccessibleName(tr("Channel strips")); v->addWidget(area_, 1);
  connect(tall, &QToolButton::toggled, this, &StripsView::setLong); connect(flow, &QToolButton::toggled, this, &StripsView::setFlow); connect(add, &QToolButton::clicked, this, &StripsView::openAddDialog);
  later_.setSingleShot(true); connect(&later_, &QTimer::timeout, this, &StripsView::rebuild);
  connect(&s, &Session::changed, this, [this] { later_.start(0); }); connect(&s, &Session::tweaked, this, &StripsView::refresh); connect(&s, &Session::tick, this, &StripsView::meters);
  connect(&s, &Session::selectionChanged, this, [this] { if (shown_ != s_.node().uid) later_.start(0); else for (auto* w : area_->findChildren<QWidget*>()) w->update(); });
  rebuild();
}
QWidget* StripsView::column(const std::string& uid) const { return area_->findChild<QWidget*>("strip:" + q(uid)); }
void addReturn(Session& s, const std::string& strip, int bus) {
  if (bus < 1) return;
  auto* owner = s.ownerOf(strip); if (!owner) return;
  for (auto* n : pathTo(s.root(), owner->uid)) for (auto& x : n->strips) if (x->type == StripType::Aux && x->input == bus) return;
  auto a = std::make_unique<Strip>(); a->uid = newUid(); a->type = StripType::Aux; a->input = bus; a->name = QObject::tr("Bus %1").arg(bus).toStdString(); a->icon = "wave"; a->color = 1 + bus % (kSwatches - 1);
  s.root().strips.push_back(std::move(a));
}
void addReturns(Session& s, Node& n) { for (size_t i = 0; i < n.strips.size(); ++i) for (const int b : busesOf(*n.strips[i])) addReturn(s, std::string(n.strips[i]->uid), b); for (auto& c : n.children) addReturns(s, *c); }
static QString inputText(const Strip& s) {
  switch (s.type) {
    case StripType::Audio: return s.inputStereo ? QObject::tr("In %1-%2").arg(s.input + 1).arg(s.input + 2) : QObject::tr("In %1").arg(s.input + 1);
    case StripType::Aux: return QObject::tr("Bus %1").arg(s.input);
    case StripType::External: return s.midiOut.empty() ? QObject::tr("No port") : q(s.midiOut);
    default: return {};
  }
}
QWidget* StripsView::makeColumn(Node&, Strip& st) {
  auto* c = new Column(this, s_, st.uid); c->setObjectName("strip:" + q(st.uid)); c->setAccessibleName(tr("Strip %1").arg(q(st.name)));
  auto* v = new QVBoxLayout(c); v->setContentsMargins(5, 6, 6, 3); v->setSpacing(3); const std::string id = st.uid; const bool master = st.type == StripType::Master;
  auto slotBtn = [&](int i, const QString& role) { auto* b = new SlotButton(s_, id, i, role, c); connect(b, &SlotButton::openWindow, this, &StripsView::openWindow); v->addWidget(b); };
  auto small = [&](const QString& t) { auto* l = new QLabel(t); auto f = l->font(); f.setPixelSize(10); l->setFont(f); l->setProperty("role", "dim"); l->setAlignment(Qt::AlignCenter); l->setFixedHeight(16); v->addWidget(l); };
  auto flat = [&](const QString& t, const QString& name, std::function<void(QMenu*, Strip&)> fill) {   // a slot with a menu that is made when it opens
    auto* b = new QToolButton; b->setText(t); b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed); b->setFixedHeight(20); b->setStyleSheet("QToolButton{padding:0;min-height:0;font-size:11px;}"); b->setPopupMode(QToolButton::InstantPopup); b->setAccessibleName(name); b->setToolTip(name); b->setFocusPolicy(Qt::TabFocus);
    auto* m = new QMenu(b); b->setMenu(m); connect(m, &QMenu::aboutToShow, this, [this, m, id, fill] { m->clear(); if (auto* x = findStrip(s_.root(), id)) fill(m, *x); }); return b;
  };
  auto put = [this, id](QMenu* m, const QString& t, const QString& step, std::function<void(Strip&)> fn, bool now = false) { auto* a = m->addAction(t, this, [=, this] { s_.edit(step, [&] { if (auto* y = findStrip(s_.root(), id)) fn(*y); }); }); a->setCheckable(now); a->setChecked(now); };
  if (!long_) {
    if (st.type == StripType::Audio || st.type == StripType::Aux || st.type == StripType::External) {
      v->addWidget(flat(inputText(st), tr("Input"), [this, put](QMenu* m, Strip& now) {
        auto* x = &now; auto put1 = [&](const QString& t, std::function<void(Strip&)> fn) { put(m, t, tr("Change input"), fn); };
        if (x->type == StripType::Audio) { const int n = std::max(2, s_.engine.driver() ? s_.engine.driver()->inputChannels() : 2); for (int i = 0; i < n; ++i) put1(tr("Input %1").arg(i + 1), [i](Strip& y) { y.input = i; y.inputStereo = false; }); m->addSeparator(); for (int i = 0; i + 1 < n; i += 2) put1(tr("Inputs %1-%2").arg(i + 1).arg(i + 2), [i](Strip& y) { y.input = i; y.inputStereo = true; }); }
        else if (x->type == StripType::Aux) for (int i = 1; i <= 64; ++i) put1(tr("Bus %1").arg(i), [i](Strip& y) { y.input = i; });
        else { put1(tr("None"), [](Strip& y) { y.midiOut.clear(); }); for (auto& p : s_.midiOutputs()) put1(p, [p](Strip& y) { y.midiOut = p.toStdString(); });
          auto* in = m->addMenu(tr("Comes back on")); in->setObjectName("extInput"); const int now1 = x->inputStereo ? -2 - x->input : x->input, n = std::max(2, s_.engine.driver() ? s_.engine.driver()->inputChannels() : 2);
          put(in, tr("No input"), tr("Change input"), [](Strip& y) { y.input = -1; }, x->input < 0); for (int i = 0; i < n; ++i) put(in, tr("Input %1").arg(i + 1), tr("Change input"), [i](Strip& y) { y.input = i; y.inputStereo = false; }, now1 == i); for (int i = 0; i + 1 < n; i += 2) put(in, tr("Inputs %1-%2").arg(i + 1).arg(i + 2), tr("Change input"), [i](Strip& y) { y.input = i; y.inputStereo = true; }, x->input >= 0 && now1 == -2 - i); }
      }));
    } else small(st.type == StripType::Instrument ? (st.aliasOf.empty() ? tr("Instrument") : tr("Shared")) : master ? tr("Master") : st.type == StripType::Output ? tr("Out %1-%2").arg(st.output + 1).arg(st.output + 2) : tr("Metronome"));
    if (st.type == StripType::Instrument || st.type == StripType::External) for (int i = 0; i <= int(st.midiFx.size()); ++i) slotBtn(100 + i, tr("MIDI effect"));
    if (st.type == StripType::Instrument) slotBtn(-1, tr("Instrument"));
    if (!master) { v->addSpacing(3); for (int i = 0; i <= int(st.audioFx.size()); ++i) slotBtn(i, tr("Audio effect")); v->addSpacing(3); }
    for (size_t i = 0; i < st.sends.size(); ++i) {
      auto* row = new QWidget; auto* h = new QHBoxLayout(row); h->setContentsMargins(0, 0, 0, 0); h->setSpacing(2); auto* l = flat(st.sends[i].bus > 0 ? tr("Bus %1").arg(st.sends[i].bus) : tr("No send"), tr("Send %1").arg(i + 1), [this, put, id, i](QMenu* m, Strip& x) {
        if (i >= x.sends.size()) return; const Send now = x.sends[i]; auto on = [&](const QString& t, std::function<void(Send&)> fn, bool is) { put(m, t, tr("Change send"), [=](Strip& y) { if (i < y.sends.size()) fn(y.sends[i]); }, is); };
        put(m, tr("Remove the send"), tr("Remove a send"), [i](Strip& y) { if (i < y.sends.size()) y.sends.erase(y.sends.begin() + long(i)); }); on(tr("Mute"), [](Send& s) { s.mute = !s.mute; }, now.mute); m->addSeparator();
        on(tr("After pan"), [](Send& s) { s.mode = SendMode::PostPan; }, now.mode == SendMode::PostPan); on(tr("After fader"), [](Send& s) { s.mode = SendMode::PostFader; }, now.mode == SendMode::PostFader); on(tr("Before fader"), [](Send& s) { s.mode = SendMode::PreFader; }, now.mode == SendMode::PreFader); m->addSeparator();
        for (int b = 1; b <= 64; ++b) on(tr("Bus %1").arg(b), [this, id, b](Send& s) { s.bus = b; addReturn(s_, id, b); }, now.bus == b); });
      l->setObjectName(QString("send:%1").arg(i)); h->addWidget(l, 1);
      auto* k = new ValueControl(ValueControl::Knob, tr("Send to bus %1").arg(st.sends[i].bus), gainToPos(1)); k->setFixedSize(24, 24); k->show01(gainToPos(st.sends[i].level)); h->addWidget(k); v->addWidget(row);
      connect(k, &ValueControl::moved, this, [this, id, i](float x) { s_.edit(tr("Change send"), [&] { auto* y = findStrip(s_.root(), id); if (y && i < y->sends.size()) y->sends[i].level = posToGain(x); }, QString("sendk:%1:%2").arg(q(id)).arg(i)); Mapping m; m.strip = id; m.param = StripParam::SendLevel; m.index = int(i); s_.touch(m); });
    }
    if (!master && st.type != StripType::Metronome && st.sends.size() < 8) {
      auto* b = flat(tr("Send"), tr("Add a send"), [this, put, id](QMenu* m, Strip&) { for (int k = 1; k <= 64; ++k) put(m, tr("Bus %1").arg(k), tr("Add a send"), [this, id, k](Strip& y) { if (y.sends.size() < 8) { Send n; n.bus = k; y.sends.push_back(n); addReturn(s_, id, k); } }); });
      b->setObjectName("addSend"); v->addWidget(b);
    }
    if (!master && st.type != StripType::Output) {
      auto* b = flat(st.outputIsBus ? tr("to Bus %1").arg(st.output) : tr("to Out %1-%2").arg(st.output + 1).arg(st.output + 2), tr("Output"), [this, put, id](QMenu* m, Strip& x) {
        for (int i = 0; i < 16; ++i) put(m, tr("Output %1-%2").arg(i * 2 + 1).arg(i * 2 + 2), tr("Change output"), [i](Strip& y) { y.outputIsBus = false; y.output = i * 2; }, !x.outputIsBus && x.output / 2 == i);
        auto* sub = m->addMenu(tr("Bus")); for (int k = 1; k <= 64; ++k) put(sub, tr("Bus %1").arg(k), tr("Change output"), [this, id, k](Strip& y) { y.outputIsBus = true; y.output = k; addReturn(s_, id, k); }, x.outputIsBus && x.output == k); });
      b->setObjectName("output"); v->addWidget(b);
    }
    v->addStretch(1);
  }
  Live l{}; l.uid = id; auto* mid = new QHBoxLayout; mid->setSpacing(4);
  auto* fig = iconButton(st.icon.empty() ? QString(st.type == StripType::Audio ? "voice" : st.type == StripType::Instrument ? "keys" : "speaker") : q(st.icon), tr("Figure of the strip"), [this, id](QString n) { s_.edit(tr("Change figure"), [&] { if (auto* x = findStrip(s_.root(), id)) x->icon = n.toStdString(); }); }, c); fig->setFixedSize(32, 28);
  l.pan = new ValueControl(ValueControl::Centre, tr("Pan"), .5f, c); l.pan->setFixedSize(36, 36); mid->addWidget(fig); mid->addWidget(l.pan); if (master) l.pan->hide(); v->addLayout(mid);
  l.db = new QLabel; l.db->setAlignment(Qt::AlignCenter); auto f = l.db->font(); f.setPixelSize(11); l.db->setFont(f); auto* row2 = new QHBoxLayout; row2->setSpacing(2); row2->addWidget(l.db);
  l.top = new QToolButton; l.top->setObjectName("topLevel"); l.top->setAutoRaise(true); l.top->setFont(f); l.top->setAccessibleName(tr("Highest level")); l.top->setWhatsThis(tr("The highest level that the strip has reached. Click to start again.")); row2->addWidget(l.top); v->addLayout(row2);
  l.top->setText(dbText(tops_[id])); connect(l.top, &QToolButton::clicked, this, [this, id, b = l.top] { tops_[id] = 0; b->setText(dbText(0)); });
  auto* fr = new QHBoxLayout; fr->setSpacing(4); l.fader = new ValueControl(ValueControl::FaderV, tr("Volume"), gainToPos(1)); l.fader->setMinimumHeight(110); l.fader->setFixedWidth(44); l.meter = new Meter; fr->addStretch(); fr->addWidget(l.fader); fr->addWidget(l.meter); fr->addStretch(); v->addLayout(fr, long_ ? 1 : 0);
  auto* ms = new QHBoxLayout; ms->setSpacing(4); l.mute = letter("M", tr("Mute"), theme::mute, c); l.solo = letter("S", tr("Solo"), theme::solo, c); ms->addWidget(l.mute); ms->addWidget(l.solo); if (master || st.type == StripType::Output) l.solo->hide(); v->addLayout(ms);
  l.name = new NameTag(s_, st, c); static_cast<NameTag*>(l.name)->beside = [this](int by) { stepStrip(by); }; v->addWidget(l.name);
  connect(l.fader, &ValueControl::moved, this, [this, id](float x) { s_.setGain(id, posToGain(x)); }); connect(l.pan, &ValueControl::moved, this, [this, id](float x) { s_.setPan(id, x * 2 - 1); });
  auto flip = [this, id](bool Strip::*m, StripParam p, const QString& t) { return [=, this](bool on) { s_.edit(t, [&] { if (auto* x = findStrip(s_.root(), id)) x->*m = on; }, "flip:" + t + q(id)); Mapping k; k.strip = id; k.param = p; s_.touch(k); }; };
  connect(l.mute, &QToolButton::clicked, this, flip(&Strip::mute, StripParam::Mute, tr("Mute"))); connect(l.solo, &QToolButton::clicked, this, [this, id, plain = flip(&Strip::solo, StripParam::Solo, tr("Solo"))](bool on) {
    if (!(QApplication::keyboardModifiers() & Qt::AltModifier)) return plain(on);
    s_.edit(tr("Solo only this strip"), [&] { std::function<void(Node&)> walk = [&](Node& n) { for (auto& x : n.strips) x->solo = x->uid == id; for (auto& k : n.children) walk(*k); }; walk(s_.root()); });
  });
  live_.push_back(l); return c;
}
void StripsView::stepStrip(int by) {
  int at = -1; for (size_t i = 0; i < live_.size(); ++i) if (s_.strip() && live_[i].uid == s_.strip()->uid) at = int(i);
  if (at < 0 || at + by < 0 || at + by >= int(live_.size())) return;
  const Live& l = live_[size_t(at + by)]; s_.selectStrip(l.uid); area_->ensureWidgetVisible(l.name); l.name->setFocus();
}
void StripsView::rebuild() {
  later_.stop(); shown_ = s_.node().uid;
  const int x = area_->horizontalScrollBar()->value(); live_.clear(); auto* w = new QWidget; auto* h = new QHBoxLayout(w); h->setContentsMargins(0, 0, 0, 0); h->setSpacing(0);
  auto path = s_.nodePath(); std::reverse(path.begin(), path.end());
  for (auto* n : path) {
    if (n != &s_.node() && !flow_) break;
    if (n->strips.empty()) continue;
    auto* g = new QWidget; auto* gv = new QVBoxLayout(g); gv->setContentsMargins(0, 0, 4, 0); gv->setSpacing(0); auto* t = new QLabel; t->setText(t->fontMetrics().elidedText(q(n->name), Qt::ElideRight, 94 * int(n->strips.size()) - 14)); t->setToolTip(q(n->name)); t->setProperty("role", "dim"); t->setContentsMargins(6, 2, 6, 2); gv->addWidget(t);
    auto* row = new QHBoxLayout; row->setSpacing(0); for (auto& st : n->strips) row->addWidget(makeColumn(*n, *st)); gv->addLayout(row, 1); h->addWidget(g);
  }
  if (live_.empty()) { auto* t = new QLabel(tr("No strips at this level.\nUse + to add one.")); t->setProperty("role", "dim"); t->setAlignment(Qt::AlignCenter); h->addWidget(t, 1); }
  h->addStretch(1); area_->setWidget(w); area_->horizontalScrollBar()->setValue(x); refresh();
}
void StripsView::refresh() {
  for (auto& l : live_) if (auto* s = findStrip(s_.root(), l.uid)) { l.fader->show01(gainToPos(s->gain)); l.pan->show01((s->pan + 1) / 2); l.db->setText(dbText(s->gain)); l.mute->setChecked(s->mute); l.solo->setChecked(s->solo); l.name->setText(q(s->name)); l.name->update(); }
  soloMarks();
}
void StripsView::soloMarks() {   // the mute buttons of what a solo silences blink
  const auto path = s_.livePath(); bool any = false; for (auto* n : path) for (auto& s : n->strips) any |= s->solo && s->type <= StripType::Aux;
  const bool lit = any && (s_.now() / 400) % 2; if (lit == blink_ && !any) return;
  blink_ = lit;
  for (auto& l : live_) { const auto* s = any ? findStrip(s_.root(), l.uid) : nullptr; l.silenced = s && !s->solo && s->type < StripType::Aux; const bool now = l.silenced && lit;
    if (l.mute->property("silenced").toBool() != now) { l.mute->setProperty("silenced", now); l.mute->style()->unpolish(l.mute); l.mute->style()->polish(l.mute); } l.mute->setToolTip(l.silenced ? tr("Mute (silent now: another strip is on solo)") : tr("Mute")); }
}
void StripsView::meters() { if (!isVisible()) return; soloMarks(); const auto fork = s_.engine.tunedStrip(); for (auto& l : live_) if (auto* n = static_cast<NameTag*>(l.name); n->tuned != (l.uid == fork)) { n->tuned = !n->tuned; n->setAccessibleDescription(n->tuned ? tr("The tuner hears this strip") : QString()); n->update(); } for (auto& l : live_) { float p[2] = {}; const auto* s = findStrip(s_.root(), l.uid); if (s && s->type == StripType::Master) s_.engine.masterMeter(p); else s_.engine.stripMeter(l.uid, p); l.meter->set(p[0], p[1]); if (const float t = std::max(p[0], p[1]); t > tops_[l.uid]) { tops_[l.uid] = t; l.top->setText(dbText(t)); } } }

void StripsView::addStrips(StripType t, int count, bool alias) {
  std::string first, shared; if (alias && s_.strip() && s_.strip()->type == StripType::Instrument) shared = s_.strip()->aliasOf.empty() ? s_.strip()->uid : s_.strip()->aliasOf;
  const QString names[] = {tr("Audio"), tr("Instrument"), tr("External"), tr("Bus"), tr("Output"), tr("Master"), tr("Metronome")}; static const char* figures[] = {"voice", "synth", "plug", "wave", "speaker", "speaker", "metro"};
  s_.edit(count == 1 ? tr("Add a strip") : tr("Add %1 strips").arg(count), [&] {
    Node& n = s_.node(); int have = 0; for (auto& s : n.strips) have += s->type == t;
    for (int i = 0; i < count; ++i) {
      auto s = std::make_unique<Strip>(); s->uid = newUid(); s->type = t; s->name = names[int(t)].toStdString() + (have + i ? " " + std::to_string(have + i + 1) : ""); s->icon = figures[int(t)]; s->color = 1 + (have + i) % (kSwatches - 1);
      if (t == StripType::Instrument) { if (!shared.empty()) s->aliasOf = shared; else { s->instrument.id = "sonora.synth"; s->instrument.name = processorName("sonora.synth").toStdString(); } }
      if (t == StripType::Audio) { s->input = i; s->inputStereo = false; }
      if (t == StripType::Aux) s->input = have + i + 1;
      if (t == StripType::Output) s->output = (have + i) * 2;
      if (first.empty()) first = s->uid;
      n.strips.push_back(std::move(s));
    }
  });
  s_.selectStrip(first);
}
void StripsView::addPlaybacks(const QStringList& files) {
  if (files.isEmpty()) return; std::string first;
  s_.edit(files.size() == 1 ? tr("Add a strip") : tr("Add %1 strips").arg(files.size()), [&] {
    for (auto& f : files) { auto s = std::make_unique<Strip>(); s->uid = newUid(); s->type = StripType::Instrument; s->name = QFileInfo(f).completeBaseName().toStdString(); s->icon = "wave"; s->color = 1 + int(s_.node().strips.size()) % (kSwatches - 1); s->instrument.id = "osg.playback"; s->instrument.name = processorName("osg.playback").toStdString(); s->instrument.file = f.toStdString(); if (first.empty()) first = s->uid; s_.node().strips.push_back(std::move(s)); }
  });
  s_.selectStrip(first);
}
void StripsView::dragEnterEvent(QDragEnterEvent* e) { if (!audioFiles(e->mimeData()).isEmpty()) e->acceptProposedAction(); }
void StripsView::dropEvent(QDropEvent* e) { e->acceptProposedAction(); addPlaybacks(audioFiles(e->mimeData())); }
void StripsView::openAddDialog() {
  auto* d = new QDialog(window()); d->setObjectName("addStripDialog"); d->setAttribute(Qt::WA_DeleteOnClose); d->setWindowTitle(tr("Add strips")); auto* f = new QFormLayout(d); f->setSpacing(8);
  auto* t = new QComboBox; t->addItems({tr("Audio input"), tr("Software instrument"), tr("External instrument"), tr("Bus return")}); t->setCurrentIndex(1); auto* n = new QSpinBox; n->setRange(1, 16); auto* a = new QCheckBox(tr("Share the instrument of the selected strip")); a->setEnabled(s_.strip() && s_.strip()->type == StripType::Instrument);
  f->addRow(tr("Kind"), t); f->addRow(tr("How many"), n); f->addRow(a); auto* w = new QLabel(tr("They are added to %1.").arg(q(s_.node().name))); w->setProperty("role", "dim"); f->addRow(w);
  auto* b = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel); b->button(QDialogButtonBox::Ok)->setText(tr("Add")); f->addRow(b);
  connect(b, &QDialogButtonBox::rejected, d, &QDialog::reject); connect(b, &QDialogButtonBox::accepted, d, &QDialog::accept); connect(d, &QDialog::accepted, this, [=, this] { addStrips(StripType(t->currentIndex()), n->value(), a->isChecked()); }); d->open();
}
void StripsView::removeSelected() {
  Strip* s = s_.strip(); if (!s || s->type == StripType::Master) return;
  const std::string id = s->uid; s_.captureAll();
  s_.edit(tr("Delete strip"), [&] {
    keepShared(s_.root(), {id});
    if (auto* n = s_.ownerOf(id)) std::erase_if(n->strips, [&](auto& x) { return x->uid == id; });
    std::function<void(Node&)> walk = [&](Node& n) { for (auto& [_, v] : n.mappings) std::erase_if(v, [&](auto& m) { return m.kind <= Mapping::Plugin && m.strip == id; }); for (auto& c : n.children) walk(*c); };
    walk(s_.root());
  });
}
void StripsView::copySelected() { if (s_.strip()) { s_.captureAll(); stripClip = cloneStrip(*s_.strip(), false); if (auto* o = findStrip(s_.root(), stripClip->aliasOf); o && !stripClip->aliasOf.empty()) stripClip->instrument = o->instrument; } }
void StripsView::paste(bool alias) {
  if (!stripClip) return;
  std::string id; const std::string owner = stripClip->aliasOf.empty() ? stripClip->uid : stripClip->aliasOf;
  alias = alias && stripClip->type == StripType::Instrument && findStrip(s_.root(), owner);   // the original may be gone: then a copy
  s_.edit(alias ? tr("Paste as alias") : tr("Paste strip"), [&] { auto c = cloneStrip(*stripClip, true); id = c->uid; if (alias) c->aliasOf = owner; else if (!c->aliasOf.empty() && !findStrip(s_.root(), c->aliasOf)) c->aliasOf.clear(); if (!c->aliasOf.empty()) c->instrument = {}; Node& n = s_.node(); size_t at = n.strips.size(); for (size_t i = 0; i < n.strips.size(); ++i) if (n.strips[i].get() == s_.strip()) at = i + 1; n.strips.insert(n.strips.begin() + at, std::move(c)); for (const int b : busesOf(*findStrip(s_.root(), id))) addReturn(s_, id, b); });
  s_.selectStrip(id);
}
void StripsView::duplicateSelected() { if (!s_.strip()) return; auto keep = std::move(stripClip); copySelected(); paste(); stripClip = std::move(keep); }
void StripsView::moveStrip(const std::string& uid, const std::string& before) {
  if (uid == before || s_.ownerOf(uid) != s_.ownerOf(before)) return;   // those of the levels above are only shown here
  for (auto& i : {uid, before}) if (auto* x = findStrip(s_.root(), i); !x || x->type == StripType::Master || x->type == StripType::Metronome) return;
  s_.edit(tr("Move strip"), [&] {
    Node *a = s_.ownerOf(uid), *b = s_.ownerOf(before); if (!a || !b) return;
    size_t i = 0, j = 0; while (a->strips[i]->uid != uid) ++i; while (b->strips[j]->uid != before) ++j;
    auto s = std::move(a->strips[i]); a->strips.erase(a->strips.begin() + i);   // to the right of the target when it came from the left: the place it was dropped on
    b->strips.insert(b->strips.begin() + j, std::move(s));
  });
}

}  // namespace osg::ui
