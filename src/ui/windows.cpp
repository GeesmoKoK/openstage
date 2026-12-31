#include "windows.h"
#include <QAbstractTableModel>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QFileInfo>
#include <QScrollBar>
#include <QSpinBox>
#include <QStyle>
#include <QSortFilterProxyModel>
#include <QTabBar>
#include <QTabWidget>
#include <QTableView>
#include <QTableWidget>
#include <QTextStream>
#include <QVBoxLayout>
#include <cmath>
#include "audio/plugin_scanner.h"

namespace osg::ui {
using namespace theme;

// ---------------------------------------------------------------- tuner
TunerWindow::TunerWindow(Session& s, QWidget* parent) : QWidget(parent, Qt::Window), s_(s) {
  setWindowTitle(tr("Tuner")); resize(620, 330); setMinimumSize(360, 220); setAccessibleName(tr("Tuner")); auto* h = new QHBoxLayout; auto* v = new QVBoxLayout(this); v->addStretch(); v->addLayout(h); h->addWidget(new QLabel(tr("Listen to"))); input_ = new QComboBox; input_->addItem(tr("First audio strip of the patch")); for (int i = 1, n = std::max(8, QSettings().value("audio/inputs", 2).toInt()); i <= n; ++i) input_->addItem(tr("Input %1").arg(i)); h->addWidget(input_); h->addStretch(); auto* esc = new QLabel(tr("What it listens to is silent meanwhile. Esc closes it.")); esc->setProperty("role", "dim"); h->addWidget(esc);
  input_->setCurrentIndex(QSettings().value("tuner/source", 0).toInt()); connect(input_, &QComboBox::activated, this, [this](int i) { QSettings().setValue("tuner/source", i); s_.engine.setTuner(true, i - 1); }); connect(&s, &Session::tick, this, [this] { if (isVisible()) showReading(s_.engine.tuner()); });
}
void TunerWindow::showReading(const TunerReading& r) { r_ = r; if (r.valid) shown_ += (r.cents - shown_) * .4f; update(); }
void TunerWindow::showEvent(QShowEvent*) { s_.engine.setTuner(true, input_->currentIndex() - 1); }
void TunerWindow::hideEvent(QHideEvent*) { s_.engine.setTuner(false, input_->currentIndex() - 1); }
void TunerWindow::keyPressEvent(QKeyEvent* e) { if (e->key() == Qt::Key_Escape) close(); else QWidget::keyPressEvent(e); }
void TunerWindow::paintEvent(QPaintEvent*) {   // a straight ruler of cents with a sliding mark; the note stands above it
  QPainter p(this); p.fillRect(rect(), stage); p.setRenderHint(QPainter::Antialiasing); const double w = width(), h = height() - 44, y = h * .72, k = (w - 60) / 100; auto x = [&](double c) { return w / 2 + c * k; }; const bool good = r_.valid && std::fabs(shown_) < 3; const QColor c = !r_.valid ? dim : good ? on : accent;
  p.fillRect(QRectF(x(-3), y - 26, 6 * k, 52), QColor(on.red(), on.green(), on.blue(), good ? 120 : 40)); auto f = font(); f.setPixelSize(12); p.setFont(f);
  for (int i = -50; i <= 50; i += 5) { p.setPen(QPen(i % 10 ? raised : dim, i % 10 ? 1.5 : 2)); p.drawLine(QPointF(x(i), y - (i % 10 ? 8 : 16)), QPointF(x(i), y + (i % 10 ? 8 : 16))); if (i % 20 == 10 || !i) { p.setPen(dim); p.drawText(QRectF(x(i) - 24, y + 22, 48, 16), Qt::AlignCenter, (i > 0 ? "+" : "") + QString::number(i)); } }
  if (r_.valid) { p.setPen(QPen(c, 4)); p.drawLine(QPointF(x(shown_), y - 32), QPointF(x(shown_), y + 20)); }
  f.setPixelSize(int(h * .4)); f.setBold(true); p.setFont(f); p.setPen(c); p.drawText(QRectF(0, h * .04, w, h * .46), Qt::AlignCenter, r_.valid ? noteName(r_.note) : QString("-")); f.setPixelSize(13); f.setBold(false); p.setFont(f); p.setPen(dim); if (r_.valid) p.drawText(QRectF(w - 190, 12, 176, 20), Qt::AlignRight, tr("%1 Hz   %2 cents").arg(r_.hz, 0, 'f', 1).arg(shown_, 0, 'f', 0));
}

// ---------------------------------------------------------------- MIDI monitor
class MidiMonitor::Model : public QAbstractTableModel {
 public:
  std::deque<Session::MidiLine> v;
  int rowCount(const QModelIndex& p = {}) const override { return p.isValid() ? 0 : int(v.size()); } int columnCount(const QModelIndex& = {}) const override { return 6; }
  QVariant headerData(int s, Qt::Orientation o, int r) const override { static const QStringList h{QObject::tr("Time"), QObject::tr("Port"), QObject::tr("Channel"), QObject::tr("Message"), QObject::tr("Bytes"), QObject::tr("Used")}; return o == Qt::Horizontal && r == Qt::DisplayRole ? h[s] : QVariant(); }
  QVariant data(const QModelIndex& i, int r) const override {
    const auto& l = v[i.row()]; if (r == Qt::UserRole) return l.msg.status >= 0xf0 ? 0xf0 : l.msg.status & 0xf0; if (r == Qt::ForegroundRole) return l.used ? theme::text : theme::dim; if (r != Qt::DisplayRole) return {};
    switch (i.column()) { case 0: return QString::number(l.ms / 1000., 'f', 3); case 1: return q(l.msg.port); case 2: return l.msg.status < 0xf0 ? QString::number((l.msg.status & 15) + 1) : QString(); case 3: return describe(l.msg); case 4: return QString("%1 %2 %3").arg(l.msg.status, 2, 16, QChar('0')).arg(l.msg.d1, 2, 16, QChar('0')).arg(l.msg.d2, 2, 16, QChar('0')).toUpper(); default: return l.used ? QObject::tr("Yes") : QObject::tr("No"); }
  }
  void add(const std::vector<Session::MidiLine>& n) { if (n.empty()) return; beginInsertRows({}, int(v.size()), int(v.size() + n.size()) - 1); v.insert(v.end(), n.begin(), n.end()); endInsertRows(); if (const int over = int(v.size()) - 5000; over > 0) { beginRemoveRows({}, 0, over - 1); v.erase(v.begin(), v.begin() + over); endRemoveRows(); } }
  void clear() { beginResetModel(); v.clear(); endResetModel(); }
};
class MidiMonitor::Filter : public QSortFilterProxyModel {
 public:
  int kind = 0; QString text; void apply() { invalidateFilter(); }
  bool filterAcceptsRow(int r, const QModelIndex& p) const override { static const int st[] = {0, 0x90, 0xb0, 0xe0, 0xd0, 0xc0, 0xf0}; const auto i = sourceModel()->index(r, 0, p); const int s = i.data(Qt::UserRole).toInt(); if (kind && s != st[kind] && !(kind == 1 && s == 0x80) && !(kind == 4 && s == 0xa0)) return false; if (text.isEmpty()) return true; for (int c = 1; c < 5; ++c) if (i.siblingAtColumn(c).data().toString().contains(text, Qt::CaseInsensitive)) return true; return false; }
};
QString MidiMonitor::describe(const MidiIn& m) {
  switch (m.status & 0xf0) { case 0x80: return tr("Key up %1, speed %2").arg(noteName(m.d1)).arg(m.d2); case 0x90: return m.d2 ? tr("Key down %1, velocity %2").arg(noteName(m.d1)).arg(m.d2) : tr("Key up %1").arg(noteName(m.d1)); case 0xa0: return tr("Key pressure %1: %2").arg(noteName(m.d1)).arg(m.d2); case 0xb0: return tr("Controller %1: %2").arg(m.d1).arg(m.d2); case 0xc0: return tr("Program %1").arg(m.d1 + counting().programs); case 0xd0: return tr("Channel pressure: %1").arg(m.d1); case 0xe0: return tr("Pitch bend: %1").arg((m.d1 | m.d2 << 7) - 8192);
    default: return m.status == 0xf8 ? tr("Clock") : m.status == 0xfa ? tr("Start") : m.status == 0xfb ? tr("Continue") : m.status == 0xfc ? tr("Stop") : tr("System"); }
}
MidiMonitor::MidiMonitor(Session& s, QWidget* parent) : QWidget(parent, Qt::Window), s_(s) {
  setWindowTitle(tr("MIDI monitor")); resize(760, 420); auto* v = new QVBoxLayout(this); auto* row = new QHBoxLayout; find = new QLineEdit; find->setPlaceholderText(tr("Find")); find->setClearButtonEnabled(true); find->setAccessibleName(tr("Find in messages")); kind = new QComboBox; kind->addItems({tr("Everything"), tr("Keys"), tr("Controllers"), tr("Pitch bend"), tr("Pressure"), tr("Program changes"), tr("System")}); kind->setAccessibleName(tr("Kind of message")); pause = new QPushButton(tr("Pause")); pause->setCheckable(true); auto* clear = new QPushButton(tr("Clear")); auto* out = new QPushButton(tr("Export..."));
  row->addWidget(find, 1); for (QWidget* w : {static_cast<QWidget*>(kind), static_cast<QWidget*>(pause), static_cast<QWidget*>(clear), static_cast<QWidget*>(out)}) row->addWidget(w); v->addLayout(row);
  model_ = new Model; model_->setParent(this); filter_ = new Filter; filter_->setParent(this); filter_->setSourceModel(model_); model_->add({s.midiLog.begin(), s.midiLog.end()}); table = new QTableView; table->setModel(filter_); table->verticalHeader()->hide(); table->verticalHeader()->setDefaultSectionSize(22); table->setSelectionBehavior(QAbstractItemView::SelectRows); table->setShowGrid(false); table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch); table->setColumnWidth(0, 80); table->setColumnWidth(1, 190); table->setColumnWidth(2, 66); table->setColumnWidth(4, 80); table->setColumnWidth(5, 50); table->setAccessibleName(tr("Messages")); v->addWidget(table, 1);
  connect(find, &QLineEdit::textChanged, this, [this](const QString& t) { filter_->text = t; filter_->apply(); }); connect(kind, &QComboBox::activated, this, [this](int i) { filter_->kind = i; filter_->apply(); }); connect(clear, &QPushButton::clicked, this, [this] { model_->clear(); });
  connect(out, &QPushButton::clicked, this, [this] { const auto f = QFileDialog::getSaveFileName(this, tr("Export messages"), "midi.csv", tr("Tables (*.csv)")); if (!f.isEmpty() && !exportTo(f)) QMessageBox::warning(this, windowTitle(), tr("The file could not be written.")); });
  connect(&s, &Session::tick, this, [this, seen = s.midiTotal]() mutable {
    const size_t fresh = std::min<size_t>(s_.midiTotal - seen, s_.midiLog.size()); seen = s_.midiTotal; if (pause->isChecked() || !fresh) return;
    const std::vector<Session::MidiLine> n(s_.midiLog.end() - fresh, s_.midiLog.end()); const bool end = table->verticalScrollBar()->value() >= table->verticalScrollBar()->maximum() - 2; model_->add(n); if (end) table->scrollToBottom(); });
}
int MidiMonitor::rows() const { return filter_->rowCount(); }
bool MidiMonitor::exportTo(const QString& file) const {
  QSaveFile f(file); if (!f.open(QIODevice::WriteOnly)) return false; QTextStream o(&f); for (int r = -1; r < filter_->rowCount(); ++r) { QStringList l; for (int c = 0; c < 6; ++c) l << '"' + (r < 0 ? model_->headerData(c, Qt::Horizontal, Qt::DisplayRole).toString() : filter_->index(r, c).data().toString()).replace('"', "\"\"") + '"'; o << l.join(',') << "\n"; } o.flush(); return f.commit();
}

// ---------------------------------------------------------------- assignments and mappings
AssignmentTable::AssignmentTable(Session& s, QWidget* parent) : QWidget(parent), s_(s) {
  auto* v = new QVBoxLayout(this); v->setContentsMargins(0, 0, 0, 0); table = new QTableWidget(0, 5); auto* bar = new QHBoxLayout; bar->setContentsMargins(8, 6, 8, 6); assign = new QPushButton(tr("Assign")); assign->setCheckable(true); assign->setObjectName("assign"); assign->setWhatsThis(tr("Then move the hardware for the chosen row.")); auto* gone = new QPushButton(tr("Remove")); gone->setObjectName("unassign"); gone->setWhatsThis(tr("Removes the mapping of the chosen row, or its hardware when it has no mapping.")); bar->addWidget(assign); bar->addWidget(gone); bar->addStretch(); v->addLayout(bar); v->addWidget(table);
  auto* del = new QAction(this); del->setShortcuts({QKeySequence(Qt::Key_Delete), QKeySequence(Qt::Key_Backspace)}); del->setShortcutContext(Qt::WidgetWithChildrenShortcut); table->addAction(del); connect(del, &QAction::triggered, this, &AssignmentTable::removeRow); connect(gone, &QPushButton::clicked, this, &AssignmentTable::removeRow);
  connect(assign, &QPushButton::toggled, this, [this](bool on) {
    auto* i = table->item(table->currentRow(), 1); if (!on || !i) { if (on) assign->setChecked(false); s_.engine.learn(nullptr); return; }
    s_.engine.learn([this, id = i->data(Qt::UserRole).toString()](const Assignment& a, const MidiIn&) { if (!assign->isChecked()) return; assign->setChecked(false); s_.assignHardware(id, a); });
  });
  setWhatsThis(tr("Every control with the hardware that moves it and what it does here. Click a row to change its mapping below."));
  table->setHorizontalHeaderLabels({"", tr("Hardware"), tr("Control"), tr("Mapped to"), tr("Set in")}); table->verticalHeader()->hide(); table->verticalHeader()->setDefaultSectionSize(24); table->setEditTriggers(QAbstractItemView::NoEditTriggers); table->setSelectionBehavior(QAbstractItemView::SelectRows); table->setSelectionMode(QAbstractItemView::SingleSelection); table->setShowGrid(false); table->setAccessibleName(tr("Assignments and mappings"));
  auto* h = table->horizontalHeader(); h->setSectionResizeMode(0, QHeaderView::Fixed); table->setColumnWidth(0, 24); for (int i = 1; i < 5; ++i) h->setSectionResizeMode(i, QHeaderView::Stretch); h->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  connect(table, &QTableWidget::cellClicked, this, [this](int r, int) { if (auto* i = table->item(r, 1)) s_.selectControls({i->data(Qt::UserRole).toString()}); });
  connect(&s, &Session::changed, this, [this] { if (isVisible()) fill(); }); connect(&s, &Session::selectionChanged, this, [this] { if (isVisible()) fill(); });
  connect(&s, &Session::tick, this, [this] {
    const size_t fresh = std::min<size_t>(s_.midiTotal - seen_, s_.midiLog.size()); seen_ = s_.midiTotal; if (!isVisible()) return;
    for (auto l = s_.midiLog.end() - long(fresh); l != s_.midiLog.end(); ++l) for (auto& [a, when] : rows_) {
      static const int st[] = {-1, 0xb0, 0x90, 0xe0, 0xd0, 0xc0}; const int is = l->msg.status & 0xf0;
      if ((is == 0x80 ? 0x90 : is) == st[int(a.type)] && (!a.channel || a.channel == (l->msg.status & 15) + 1) && (a.device.empty() || a.device == l->msg.port) && (a.type == Assignment::PitchBend || a.type == Assignment::Aftertouch || a.number == l->msg.d1)) when = s_.now();
    }
    for (int r = 0; r < int(rows_.size()); ++r) { const QString dot = s_.now() - rows_[size_t(r)].second < 400 ? QString(QChar(0x25cf)) : QString(); if (auto* i = table->item(r, 0); i && i->text() != dot) i->setText(dot); }
  });
}
void AssignmentTable::showEvent(QShowEvent*) { fill(); }
void AssignmentTable::hideEvent(QHideEvent*) { assign->setChecked(false); }
void AssignmentTable::removeRow() {
  const int r = table->currentRow(); auto* i = table->item(r, 1); if (!i) return; const auto id = i->data(Qt::UserRole).toString().toStdString(); size_t k = 0; for (int x = r - 1; x >= 0 && table->item(x, 1)->data(Qt::UserRole) == i->data(Qt::UserRole); --x) ++k;
  Node* from = nullptr; const auto* maps = effectiveMappings(s_.nodePath(), id, &from); const bool mapped = maps && k < maps->size() && from;
  s_.edit(mapped ? tr("Remove mapping") : tr("Remove assignment"), [&] { if (mapped) { auto& v = from->mappings[id]; if (k < v.size()) v.erase(v.begin() + long(k)); if (v.empty()) from->mappings.erase(id); } else if (auto* c = s_.control(q(id))) c->hw = {}; });
}
void AssignmentTable::fill() {
  const auto path = s_.nodePath(); const int at = table->verticalScrollBar()->value(); table->setRowCount(0); rows_.clear();
  for (auto& c : s_.layout().controls) {
    Node* from = nullptr; const auto* maps = effectiveMappings(path, c.uid, &from); const auto& a = c.hw; if (a.type == Assignment::None && (!maps || maps->empty())) continue;
    const QString what[] = {QString(), tr("Controller %1").arg(a.number), c.type == ControlType::Keyboard ? tr("All keys") : tr("Key %1").arg(noteName(a.number)), tr("Pitch bend"), tr("Aftertouch"), tr("Program %1").arg(a.number + counting().programs)};
    const QString hw = a.type == Assignment::None ? tr("Not assigned") : tr("%1, %2, %3").arg(what[int(a.type)], a.device.empty() ? tr("all devices") : q(a.device), a.channel ? tr("channel %1").arg(a.channel) : tr("all channels"));
    for (size_t k = 0; k < std::max<size_t>(1, maps ? maps->size() : 0); ++k) {
      const int r = table->rowCount(); table->insertRow(r); const bool is = maps && k < maps->size(); const QString cells[] = {{}, hw, q(c.name), is ? s_.mappingName((*maps)[k]) : tr("Not mapped"), is && from ? q(from->name) : QString()};
      for (int i = 0; i < 5; ++i) { auto* t = new QTableWidgetItem(cells[i]); t->setToolTip(cells[i]); t->setData(Qt::UserRole, q(c.uid)); if (!i) { t->setForeground(theme::accent); t->setTextAlignment(Qt::AlignCenter); } table->setItem(r, i, t); }
      rows_.push_back({a, -1000}); if (s_.controls().contains(q(c.uid)) && !k) table->selectRow(r);
    }
  }
  table->verticalScrollBar()->setValue(at);
}

// ---------------------------------------------------------------- settings
static QFormLayout* page(QTabWidget* t, const QString& name) { auto* w = new QWidget; auto* f = new QFormLayout(w); f->setContentsMargins(16, 14, 16, 14); f->setVerticalSpacing(9); f->setHorizontalSpacing(16); f->setFieldGrowthPolicy(QFormLayout::FieldsStayAtSizeHint); t->addTab(w, name); return f; }
SettingsDialog::SettingsDialog(Session& s, QWidget* parent) : QDialog(parent), s_(s) {
  setWindowTitle(tr("Settings")); setAttribute(Qt::WA_DeleteOnClose); resize(620, 460); auto* v = new QVBoxLayout(this); tabs = new QTabWidget; tabs->setDocumentMode(true); tabs->tabBar()->setDrawBase(false); v->addWidget(tabs, 1); auto* b = new QDialogButtonBox(QDialogButtonBox::Close); connect(b, &QDialogButtonBox::rejected, this, &QDialog::close); v->addWidget(b); auto& e = s_.engine.settings();
  auto real = [&](QFormLayout* f, const QString& t, double val, double lo, double hi, const QString& suf, auto set) { auto* w = new QDoubleSpinBox; w->setRange(lo, hi); w->setDecimals(1); w->setSuffix(suf); w->setValue(val); w->setAccessibleName(t); f->addRow(t, w); connect(w, &QDoubleSpinBox::valueChanged, this, [=, this](double x) { set(x); s_.storeSettings(); }); };
  auto pick = [&](QFormLayout* f, const QString& t, const QStringList& n, int now, auto set) { auto* w = new QComboBox; w->addItems(n); w->setCurrentIndex(now); w->setAccessibleName(t); f->addRow(t, w); connect(w, &QComboBox::activated, this, [=, this](int x) { set(x); s_.storeSettings(); }); return w; };
  auto tick = [&](QFormLayout* f, const QString& t, bool now, auto set) { auto* w = new QCheckBox(t); w->setChecked(now); f->addRow(w); connect(w, &QCheckBox::toggled, this, [=, this](bool x) { set(x); s_.storeSettings(); emit viewChanged(); }); return w; };
  auto key = [](const char* k) { return [k](auto x) { QSettings().setValue(k, x); }; };
  auto* g = page(tabs, tr("General")); pick(g, tr("When the program starts"), {tr("Offer the templates"), tr("Open the last concert"), tr("Start empty"), tr("Open the last concert in full screen")}, QSettings().value("start", 0).toInt(), key("start"));
  pick(g, tr("On a new patch, controls"), {tr("Keep their value"), tr("Go back to the saved value"), tr("Match the hardware")}, std::max(0, int(e.onPatch) - 1), [this](int x) { s_.engine.settings().onPatch = OnPatch(x + 1); }); pick(g, tr("When hardware moves, controls"), {tr("Follow the control's own setting"), tr("Jump to it"), tr("Wait until it passes the value"), tr("Move by the same amount")}, int(e.hwMove), [this](int x) { s_.engine.settings().hwMove = HwMove(x); });
  real(g, tr("Fade out the previous patch after"), e.silencePreviousSec, 0, 60, tr(" s"), [this](double x) { s_.engine.settings().silencePreviousSec = x; }); real(g, tr("Tuning of all instruments"), e.tuningCents, -100, 100, tr(" cents"), [this](double x) { s_.engine.settings().tuningCents = x; s_.engine.changed(); });
  audioPage();
  auto* r = page(tabs, tr("Recording")); auto* dir = new QPushButton(q(e.recordDir)); dir->setAccessibleName(tr("Folder")); r->addRow(tr("Folder"), dir); connect(dir, &QPushButton::clicked, this, [this, dir] { const auto d = QFileDialog::getExistingDirectory(this, tr("Folder for recordings"), dir->text()); if (!d.isEmpty()) { dir->setText(d); s_.engine.settings().recordDir = d.toStdString(); s_.storeSettings(); } });
  { QStringList outs; for (int i = 0; i < 32; ++i) outs << tr("Outputs %1 and %2").arg(2 * i + 1).arg(2 * i + 2); pick(r, tr("Record from"), outs, e.recordOut, [this](int x) { s_.engine.settings().recordOut = x; }); }
  pick(r, tr("Resolution"), {tr("16 bit"), tr("24 bit"), tr("32 bit")}, std::clamp(e.recordBits / 8 - 2, 0, 2), [this](int x) { s_.engine.settings().recordBits = 16 + x * 8; }); tick(r, tr("Count in one bar"), e.countIn, [this](bool x) { s_.engine.settings().countIn = x; });
  midiPage();
  auto* w = page(tabs, tr("View")); tick(w, tr("Show the help line at the foot of the window"), QSettings().value("view/help", true).toBool(), key("view/help")); tick(w, tr("Keep the screen on while performing"), QSettings().value("view/awake", true).toBool(), key("view/awake")); tick(w, tr("Hide the pointer in full screen"), QSettings().value("view/hidePointer", false).toBool(), key("view/hidePointer")); tick(w, tr("Keep plug-in windows on top"), QSettings().value("view/onTop", true).toBool(), key("view/onTop"));
  auto* sm = page(tabs, tr("Sampler")); auto* folder = new QPushButton(QSettings().value("sampler/dir", tr("Not chosen")).toString()); sm->addRow(tr("Look for samples in"), folder); connect(folder, &QPushButton::clicked, this, [this, folder] { const auto d = QFileDialog::getExistingDirectory(this, tr("Folder with samples")); if (!d.isEmpty()) { folder->setText(d); QSettings().setValue("sampler/dir", d); } }); auto* note = new QLabel(tr("The file chooser of the sampler starts there. Samples are read into memory when a patch is loaded.")); note->setProperty("role", "dim"); note->setWordWrap(true); sm->addRow(note);
}
void SettingsDialog::audioPage() {
  auto* f = page(tabs, tr("Audio")); QSettings st; auto *in = new QComboBox, *out = new QComboBox, *rate = new QComboBox, *buf = new QComboBox; in->addItem(tr("System default"), ""); out->addItem(tr("System default"), "");
  if (!Session::headless()) if (auto d = s_.engine.driver() ? nullptr : sonora::DriverRegistry::create("rtaudio"); auto* k = s_.engine.driver() ? s_.engine.driver() : d.get()) for (auto& i : k->listDevices()) { if (i.inChannels) in->addItem(q(i.name), q(i.id)); if (i.outChannels) out->addItem(q(i.name), q(i.id)); }
  for (auto [box, id] : {std::pair{in, "audio/input"}, {out, "audio/output"}}) if (const auto k = st.value(id).toString(); box->findData(k) < 0 && !k.isEmpty()) { const auto n = st.value(QString(id) + "Name").toString(); box->addItem(tr("%1 (not connected)").arg(n.isEmpty() ? k : n), k); box->setItemData(box->count() - 1, n, Qt::UserRole + 1); }
  in->setObjectName("audioIn"); out->setObjectName("audioOut");
  for (int r : {44100, 48000, 88200, 96000}) rate->addItem(tr("%1 Hz").arg(r), r);
  for (int b : {32, 64, 128, 256, 512, 1024}) buf->addItem(tr("%1 samples").arg(b), b);
  in->setCurrentIndex(std::max(0, in->findData(st.value("audio/input").toString()))); out->setCurrentIndex(std::max(0, out->findData(st.value("audio/output").toString()))); rate->setCurrentIndex(std::max(0, rate->findData(st.value("audio/rate", 48000)))); buf->setCurrentIndex(std::max(0, buf->findData(st.value("audio/buffer", 128))));
  auto *ni = new QSpinBox, *no = new QSpinBox; ni->setRange(0, 64); no->setRange(2, 64); for (auto* n : {ni, no}) n->setToolTip(tr("At least this many are opened, and more when a strip of the concert uses them.")); ni->setValue(st.value("audio/inputs", 2).toInt()); no->setValue(st.value("audio/outputs", 2).toInt());
  f->addRow(tr("Output"), out); f->addRow(tr("Input"), in); f->addRow(tr("Output channels"), no); f->addRow(tr("Input channels"), ni); f->addRow(tr("Sample rate"), rate); f->addRow(tr("Buffer"), buf); auto* go = new QPushButton(tr("Apply")); go->setObjectName("applyAudio"); auto* state = new QLabel; state->setWordWrap(true); state->setObjectName("audioState"); f->addRow(go, state);
  auto tell = [this, state](const QString& err) { auto* d = s_.engine.driver(); state->setProperty("role", err.isEmpty() ? "dim" : "warn"); state->setText(!err.isEmpty() ? err : d && d->isRunning() ? tr("Running at %1 Hz, %2 samples, %3 ms out").arg(d->sampleRate()).arg(d->bufferSize()).arg(1000. * (d->outputLatencyFrames() ? d->outputLatencyFrames() : d->bufferSize()) / std::max(1, d->sampleRate()), 0, 'f', 1) : tr("Not running")); state->style()->polish(state); }; tell({});
  connect(go, &QPushButton::clicked, this, [=, this] { QSettings k; k.setValue("audio/input", in->currentData()); k.setValue("audio/output", out->currentData()); for (auto [box, id] : {std::pair{in, "audio/inputName"}, {out, "audio/outputName"}}) { const auto n = box->currentData(Qt::UserRole + 1); k.setValue(id, n.isValid() ? n.toString() : box->currentText()); } k.setValue("audio/rate", rate->currentData()); k.setValue("audio/buffer", buf->currentData()); k.setValue("audio/inputs", ni->value()); k.setValue("audio/outputs", no->value()); s_.engine.closeAudio(); QString e; s_.openAudio(&e); tell(e); });
  auto& sc = tram::PluginScanner::instance(); auto* scan = new QPushButton(tr("Look for VST3 plug-ins")); auto* found = new QLabel(tr("%1 known, %2 set aside").arg(sc.plugins().size()).arg(sc.blocked().size())); f->addRow(scan, found);
  connect(scan, &QPushButton::clicked, this, [found] { found->setText(tr("Looking...")); tram::PluginScanner::instance().scan(); }); connect(&sc, &tram::PluginScanner::progress, found, [found](const QString& p, int i, int n) { found->setText(tr("%1 of %2: %3").arg(i + 1).arg(n).arg(QFileInfo(p).completeBaseName())); }); connect(&sc, &tram::PluginScanner::finished, found, [found] { auto& k = tram::PluginScanner::instance(); found->setText(tr("%1 known, %2 set aside").arg(k.plugins().size()).arg(k.blocked().size())); });
}
void SettingsDialog::midiPage() {
  auto* w = new QWidget; auto* v = new QVBoxLayout(w); v->setContentsMargins(16, 14, 16, 14); v->addWidget(new QLabel(tr("Devices to listen to"))); auto* l = new QListWidget; l->setAccessibleName(tr("MIDI inputs")); v->addWidget(l, 1); auto off = QSettings().value("midi/disabled").toStringList(); auto names = s_.midiInputs(); for (auto& o : off) if (!names.contains(o)) names << o;
  for (auto& n : names) { auto* i = new QListWidgetItem(n, l); i->setFlags(i->flags() | Qt::ItemIsUserCheckable); i->setCheckState(off.contains(n) ? Qt::Unchecked : Qt::Checked); } if (names.isEmpty()) { auto* i = new QListWidgetItem(tr("No MIDI device is connected."), l); i->setFlags(Qt::NoItemFlags); }
  connect(l, &QListWidget::itemChanged, this, [l] { QStringList no; for (int i = 0; i < l->count(); ++i) if (l->item(i)->checkState() == Qt::Unchecked) no << l->item(i)->text(); QSettings().setValue("midi/disabled", no); }); auto* t = new QLabel(tr("A device plugged in later is found within a few seconds.")); t->setProperty("role", "dim"); v->addWidget(t);
  auto* f = new QFormLayout; v->addLayout(f); auto pick = [&](const QString& name, const QString& id, const QStringList& items, int now, std::function<void(int)> set) { auto* c = new QComboBox; c->addItems(items); c->setCurrentIndex(now); c->setAccessibleName(name); c->setObjectName(id); f->addRow(name, c); connect(c, &QComboBox::activated, this, [this, set](int i) { set(i); emit s_.changed(); }); };
  pick(tr("Middle C is written"), "middleC", {"C3", "C4"}, counting().middleC - 3, [](int i) { counting().middleC = 3 + i; QSettings().setValue("midi/middleC", 3 + i); });
  pick(tr("Programs are counted"), "programs", {tr("From 0 to 127"), tr("From 1 to 128")}, counting().programs, [this](int i) { counting().programs = s_.engine.settings().programBase = i; QSettings().setValue("midi/programs", i); });
  auto tick = [&](const QString& name, const QString& id, const QString& key, std::function<void(bool)> set) { auto* c = new QCheckBox(name); c->setObjectName(id); c->setChecked(QSettings().value(key, true).toBool()); f->addRow(QString(), c); connect(c, &QCheckBox::toggled, this, [key, set](bool on) { QSettings().setValue(key, on); if (set) set(on); }); };
  tick(tr("Follow MIDI clock, start and stop from devices"), "clockIn", "midi/clockIn", [this](bool on) { s_.engine.setMidiClockIn(on); }); tick(tr("Warn when a MIDI device is missing"), "midiWarn", "midi/warn", {});
  { auto* c = new QCheckBox(tr("A program change of the present patch brings it back as saved")); c->setObjectName("reload"); c->setChecked(s_.engine.settings().reload); f->addRow(QString(), c); connect(c, &QCheckBox::toggled, this, [this](bool on) { QSettings().setValue("midi/reload", on); s_.engine.settings().reload = on; }); }
  tabs->addTab(w, tr("MIDI"));
}
void showAbout(QWidget* parent) {
  auto* m = new QMessageBox(parent); m->setAttribute(Qt::WA_DeleteOnClose); m->setWindowTitle(QObject::tr("About OpenStage")); QPixmap px(64, 64); px.fill(Qt::transparent); { QPainter p(&px); drawIcon(p, "stage", {2, 2, 60, 60}, accent); } m->setIconPixmap(px);
  m->setText(QObject::tr("<b>OpenStage %1</b><br>A host for playing keyboards, guitar and voice on stage.").arg(QCoreApplication::applicationVersion())); m->setInformativeText(QObject::tr("Free software. Built with Qt, the VST3 SDK, RtAudio and RtMidi; their licences are in THIRD-PARTY.md. All sounds, figures and texts are our own.")); m->open();
  for (auto* l : m->findChildren<QLabel*>()) l->setTextFormat(Qt::RichText);   // our own text
}

}  // namespace osg::ui
