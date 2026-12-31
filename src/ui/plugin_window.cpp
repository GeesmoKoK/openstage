#include "plugin_window.h"
#include <QAction>
#include <QDoubleSpinBox>
#include <QGuiApplication>
#include <QMimeData>
#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFontDatabase>
#include <QGridLayout>
#include <QGroupBox>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScrollArea>
#include <QSettings>
#include <QVBoxLayout>
#include <cmath>
#include <cstring>
#include "audio/plugin_editor.h"
#include "controls.h"
#include "live/processors.h"
#include "sonora/dsp_api.h"
#include "sonora/processor_registry.h"

namespace osg::ui {
using namespace theme;

QStringList valueNames(const std::string& id, const std::string& param) {
  const QString p = q(param), key = q(id) + "/" + p; auto t = [](const char* s) { return QObject::tr(s).split('|'); };
  if (param == "Group" && (id == "osg.playback" || id == "osg.loopback")) { QStringList l{QObject::tr("None")}; for (char c = 'A'; c <= 'Z'; ++c) l << QString(QChar(c)); return l; }
  static const QRegularExpression band("^B\\d ");
  if (id == "sonora.eq8" && p.contains(band)) { const QString k = p.mid(3); if (k == "Type") return t("Bell|Low shelf|High shelf|High-pass|Low-pass|Notch|Band-pass|All-pass"); if (k == "Slope") return t("6 dB|12 dB|18 dB|24 dB|36 dB|48 dB|72 dB|96 dB"); if (k == "Mode") return t("Stereo|Mid|Side|Left|Right"); if (k == "Dyn Mode") return t("Off|Compress|Expand"); return {}; }
  if (p.startsWith("Sync") && id.rfind("sonora.", 0) == 0) return t("Free|1/1|1/2|1/4|1/8|1/16|1/32|1/2 dotted|1/4 dotted|1/8 dotted|1/16 dotted|1/2 triplet|1/4 triplet|1/8 triplet|1/16 triplet");
  if (p.endsWith("Shape")) return id == "sonora.synth" ? t("Sine|Triangle|Saw|Square") : t("Sine|Triangle|Square|Saw");
  if (p.startsWith("Mod") && p.endsWith("Source")) return t("None|LFO 1|LFO 2|Filter envelope|Velocity|Mod wheel|Key|Amp envelope");
  if (p.startsWith("Mod") && p.endsWith("Dest")) return t("None|Pitch|Cutoff|Resonance|Level|Osc 1 wave|Osc 2 wave|Pan|Detune");
  static const QHash<QString, const char*> v{{"sonora.delay/Mode", "Stereo|Ping-pong|Tape"}, {"sonora.saturator/Type", "Soft|Hard|Tube|Fold|Sine|Rectify"}, {"sonora.comp/Style", "VCA|Opto|FET"}, {"sonora.comp/Detector", "Peak|RMS"}, {"sonora.gate/Mode", "Gate|Expander"}, {"sonora.deesser/Mode", "Wide band|Split"},
    {"sonora.rotary/Speed", "Stopped|Slow|Fast"}, {"sonora.piano/Type", "Piano|Electric"}, {"sonora.autotune/Key", "C|C#|D|D#|E|F|F#|G|G#|A|A#|B"}, {"sonora.autotune/Scale", "Chromatic|Major|Minor|Harmonic minor|Major pentatonic|Minor pentatonic|Dorian|Mixolydian|Blues|Own notes"},
    {"sonora.vocoder/Carrier", "Saw inside|Side chain|Noise"}, {"sonora.synth/Arp Mode", "Up|Down|Up and down|Random|As played"}, {"sonora.organ/Perc Harmonic", "2nd|3rd"}, {"sonora.organ/Perc Decay", "Fast|Slow"}, {"sonora.filter/Mode", "Low 12|Low 24|High 12|High 24|Band|Notch|Peak|All-pass|Ladder"},
    {"sonora.testtone/Waveform", "Sine|Square|Saw|Triangle|Sweep|White|Pink|Brown|Impulse|Silence"}, {"sonora.noisegen/Color", "White|Pink|Brown|Blue"}, {"sonora.metronome/Sound", "Click|Wood|Hat|Beep"}, {"sonora.spectrum/Channel", "Mid|Left|Right|Side"},
    {"osg.playback/Snap", "Off|Beat|Bar|Cycle|Marker"}, {"osg.playback/Play From", "Start|Where it stopped|Current marker|With the clock"}, {"osg.playback/Keys", "Off|Any key plays|Keys pick markers"}, {"osg.loopback/Mode", "Overdub|Replace"}, {"osg.loopback/Snap To", "Off|Beat|Bar|Loop"}, {"osg.loopback/On Select", "Nothing|Clear|Play|Record|Clear and record"}, {"osg.loopback/On Clock Start", "Nothing|Clear|Play|Record|Clear and record"}, {"osg.loopback/Play From", "Start|Where it stopped|As if never stopped"},
    {"osg.random/Event", "Velocity|Note|Timing|Pitch bend|Aftertouch|Controller"}, {"osg.random/Direction", "Both|Up|Down"}, {"osg.arp/Order", "Up|Down|Up and down|Down and up|Outside in|Random|As played|Chord"}, {"osg.velocity/Mode", "Compress|Add and scale|Range"}, {"osg.chord/Mode", "One chord|A chord per key"}, {"osg.arp/Start On", "The key|The next step"}, {"osg.arp/Latch Mode", "Start anew|Transpose|Add"}, {"osg.transpose/Root", "C|C#|D|D#|E|F|F#|G|G#|A|A#|B"}};
  const char* n = v.value(key); return n ? t(n) : QStringList();
}
QString valueText(const std::string& id, const sonora::ParamInfo& p, float v) {
  if (p.stepped) { const auto n = valueNames(id, p.name); const int i = int(std::lround(v - p.min)); if (i >= 0 && i < n.size()) return n[i]; if (p.max - p.min == 1) return v > p.min + .5f ? QObject::tr("On") : QObject::tr("Off"); }
  const QString u = q(p.unit ? p.unit : ""); if (u == "Hz" && v >= 1000) return QString::number(v / 1000, 'f', v < 10000 ? 2 : 1) + " kHz";
  const float span = p.max - p.min; return QString::number(v, 'f', p.stepped || span >= 500 ? 0 : span > 20 ? 1 : 2) + (u.isEmpty() ? "" : " " + u);
}
// Wide ranges that start above zero (Hz, ms) move logarithmically.
static bool isLog(const sonora::ParamInfo& p) { return p.min > 0 && p.max / p.min >= 50; }
static float toNorm(const sonora::ParamInfo& p, float v) { return std::clamp(isLog(p) ? std::log(v / p.min) / std::log(p.max / p.min) : (v - p.min) / std::max(1e-9f, p.max - p.min), 0.f, 1.f); }
static float fromNorm(const sonora::ParamInfo& p, float n) { const float v = isLog(p) ? p.min * std::pow(p.max / p.min, n) : p.min + n * (p.max - p.min); return p.stepped ? std::round(v) : v; }

namespace {
class EqGraph : public QWidget {        // the sum of the eight bands; drag a point = frequency and gain, wheel = Q, double click = on/off
 public:
  EqGraph(std::shared_ptr<sonora::Processor> p, std::function<void(int, float)> set) : p_(std::move(p)), set_(std::move(set)) { setMinimumHeight(190); setMinimumWidth(560); setAccessibleName(QObject::tr("Equaliser graph")); }
 protected:
  float g(int b, int k) const { return p_->getParam(3 + b * 11 + k); }
  double x(double f) const { return width() * std::log(f / 20) / std::log(1000.); }
  double y(double db) const { return height() * (.5 - db / 54); }
  double db(int b, double f) const {   // magnitude of the matching second-order section
    if (g(b, 0) < .5f) return 0;
    const int t = int(g(b, 1)); const double r = f / g(b, 2), Q = std::max(.1f, g(b, 4)), G = g(b, 3), r2 = r * r; static const int order[] = {1, 2, 3, 4, 6, 8, 12, 16};
    if (t == 3 || t == 4) return -10 * std::log10(1 + std::pow(t == 3 ? 1 / r : r, 2. * order[std::clamp(int(g(b, 5)), 0, 7)]));
    const double A = std::pow(10, G / 40), d = (1 - r2) * (1 - r2); auto ratio = [](double n, double m) { return 10 * std::log10(std::max(1e-9, n / m)); };
    if (t == 0) return ratio(d + std::pow(r * A / Q, 2), d + std::pow(r / A / Q, 2));
    if (t == 5) return ratio(d, d + r2 / Q / Q); if (t == 6) return ratio(r2 / Q / Q, d + r2 / Q / Q); if (t == 7) return 0;
    const double sa = std::sqrt(A), a = t == 1 ? 1 : A, c = t == 1 ? A : 1;     // shelves: H = A (s2 + sqrt(A)/Q s + A) / (A s2 + sqrt(A)/Q s + 1), mirrored for the high one
    const double n = std::pow(c - a * r2, 2) + A * r2 / Q / Q, m = std::pow(a - c * r2, 2) + A * r2 / Q / Q; (void)sa; return ratio(n, m) + (t == 1 || t == 2 ? 20 * std::log10(A) : 0);
  }
  void paintEvent(QPaintEvent*) override {
    QPainter p(this); p.fillRect(rect(), stage); p.setRenderHint(QPainter::Antialiasing); auto f = font(); f.setPixelSize(10); p.setFont(f);
    for (double k : {50., 100., 200., 500., 1000., 2000., 5000., 10000.}) { p.setPen(raised); p.drawLine(QPointF(x(k), 0), QPointF(x(k), height())); p.setPen(dim); p.drawText(QPointF(x(k) + 3, height() - 4), k < 1000 ? QString::number(k) : QString::number(k / 1000) + "k"); }
    for (int k = -18; k <= 18; k += 6) { p.setPen(k ? raised : dim); p.drawLine(QPointF(0, y(k)), QPointF(width(), y(k))); }
    QPolygonF l; for (int i = 0; i <= 300; ++i) { const double fr = 20 * std::pow(1000., i / 300.); double s = p_->getParam(0); for (int b = 0; b < 8; ++b) s += db(b, fr); l << QPointF(x(fr), y(std::clamp(s, -40., 40.))); }
    p.setPen(QPen(accent, 2)); p.drawPolyline(l);
    for (int b = 0; b < 8; ++b) { const bool lit = g(b, 0) > .5f; const QPointF c = point(b); p.setPen(QPen(lit ? text : dim, 1.5)); p.setBrush(b == grab_ ? accent : panel); p.drawRect(QRectF(c - QPointF(8, 8), QSizeF(16, 16))); p.drawText(QRectF(c - QPointF(8, 8), QSizeF(16, 16)), Qt::AlignCenter, QString::number(b + 1)); }
  }
  QPointF point(int b) const { const int t = int(g(b, 1)); return {x(g(b, 2)), y(t >= 3 ? 0 : g(b, 3))}; }
  int hit(QPointF q0) const { for (int b = 7; b >= 0; --b) if ((point(b) - q0).manhattanLength() < 14) return b; return -1; }
  void mousePressEvent(QMouseEvent* e) override { grab_ = hit(e->position()); update(); }
  void mouseMoveEvent(QMouseEvent* e) override { if (grab_ < 0) return; const int i = 3 + grab_ * 11; if (g(grab_, 0) < .5f) set_(i, 1); set_(i + 2, float(std::clamp(20 * std::pow(1000., e->position().x() / width()), 20., 20000.))); if (int(g(grab_, 1)) < 3) set_(i + 3, float(std::clamp((.5 - e->position().y() / height()) * 54, -24., 24.))); update(); }
  void mouseReleaseEvent(QMouseEvent*) override { grab_ = -1; update(); }
  void mouseDoubleClickEvent(QMouseEvent* e) override { if (const int b = hit(e->position()); b >= 0) set_(3 + b * 11, g(b, 0) > .5f ? 0 : 1); update(); }
  void wheelEvent(QWheelEvent* e) override { if (const int b = hit(e->position()); b >= 0) set_(3 + b * 11 + 4, std::clamp(g(b, 4) * float(std::pow(1.1, e->angleDelta().y() / 120.)), .1f, 18.f)); update(); }
 private:
  std::shared_ptr<sonora::Processor> p_; std::function<void(int, float)> set_; int grab_ = -1;
};
class DynGraph : public QWidget {        // level in -> level out for compressor, gate and limiter
 public:
  DynGraph(std::string id, std::shared_ptr<sonora::Processor> p) : id_(std::move(id)), p_(std::move(p)) { setFixedSize(180, 180); setAccessibleName(QObject::tr("Level graph")); }
 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter p(this); p.fillRect(rect(), stage); p.setRenderHint(QPainter::Antialiasing); p.setPen(raised); for (int i = 1; i < 6; ++i) { p.drawLine(QPointF(i * 30, 0), QPointF(i * 30, 180)); p.drawLine(QPointF(0, i * 30), QPointF(180, i * 30)); } p.drawLine(0, 180, 180, 0);
    auto v = [&](int i) { return p_->getParam(i); }; QPolygonF l;
    for (int i = 0; i <= 180; ++i) { const float in = i / 3.f - 60; float out = in;
      if (id_ == "sonora.comp") { const float k = std::max(.01f, v(4)), o = in - v(0), s = 1 / std::max(1.f, v(1)) - 1; out += (o <= -k / 2 ? 0 : o >= k / 2 ? s * o : s * (o + k / 2) * (o + k / 2) / (2 * k)) + v(5) + v(14); }
      else if (id_ == "sonora.gate") { if (in < v(0)) out = std::max(in - v(1), v(11) > .5f ? v(0) - (v(0) - in) * v(5) : -200.f); }
      else out = std::min(in + v(0), v(1)) + v(5);
      l << QPointF(i, -out * 3); }
    p.setPen(QPen(accent, 2)); p.drawPolyline(l);
  }
 private:
  std::string id_; std::shared_ptr<sonora::Processor> p_;
};
// The file or loop of a playback or loopback with the playhead; a click goes there, the menu edits the markers.
class WaveView : public QWidget {
 public:
  WaveView(Session& s, std::string strip, int slot, std::shared_ptr<sonora::Processor> p) : s_(s), strip_(std::move(strip)), slot_(slot), p_(std::move(p)), file_(dynamic_cast<PlaybackApi*>(p_.get())), loop_(dynamic_cast<LoopbackApi*>(p_.get())) {
    setObjectName("waveform"); setMinimumSize(480, 150); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed); setAccessibleName(tr("Waveform")); if (file_) setWhatsThis(tr("Click to go to a place in the file. Right click to add, rename or remove markers."));
  }
 protected:
  QSize sizeHint() const override { return {560, 150}; }
  void paintEvent(QPaintEvent*) override {
    QPainter p(this); p.setRenderHint(QPainter::Antialiasing); const double len = file_ ? file_->length() : loop_->length(), at = file_ ? file_->position() : loop_->position();
    ScreenControl c = defaultControl(ControlType::Waveform); c.x = c.y = 0; c.w = float(width()); c.h = float(height() - 38); ControlView v; v.color = accent; v.textColor = text; v.pos = len > 0 ? std::clamp(at / len, 0., 1.) : 0; v.length = len; const double bar = file_ ? file_->barSeconds() : loop_->barSeconds(); v.bar = bar;
    if (file_) { v.peaks = filePeaks(file_->filePath()); v.text = QFileInfo(q(file_->filePath())).fileName(); } else { if (len > 0) v.peaks = std::make_shared<const std::vector<float>>(loop_->peaks()); v.text = tr("Nothing recorded"); }
    const auto marks = file_ ? file_->markers() : decltype(file_->markers()){}; for (auto& m : marks) v.marks.push_back(len > 0 ? m.second / len : 0);
    paintControl(p, c, v); auto f = font(); f.setPixelSize(11); p.setFont(f); p.setPen(on); const QFontMetrics fm(f);
    for (size_t i = 0; i < marks.size(); ++i) { const double x = v.marks[i] * width(), to = i + 1 < marks.size() ? v.marks[i + 1] * width() : width(); p.drawText(QRectF(x + 2, height() - 36, to - x - 4, 16), Qt::AlignVCenter | Qt::AlignLeft, fm.elidedText(q(marks[i].first), Qt::ElideRight, int(to - x - 4))); }
    static const char* states[] = {QT_TR_NOOP("Empty"), QT_TR_NOOP("Waiting"), QT_TR_NOOP("Recording"), QT_TR_NOOP("Playing"), QT_TR_NOOP("Overdubbing"), QT_TR_NOOP("Stopped")};
    p.setPen(text); p.drawText(QRectF(2, height() - 19, width() - 4, 18), Qt::AlignVCenter | Qt::AlignLeft, (bar > 0 && len > 0 ? tr("Bar %1 of %2").arg(int(at / bar) + 1).arg(int(std::ceil(len / bar - 1e-6))) + "   " : QString()) + tr("%1 of %2").arg(time(at), time(len))); p.setPen(dim); p.drawText(QRectF(2, height() - 19, width() - 4, 18), Qt::AlignVCenter | Qt::AlignRight, (loop_ ? QObject::tr(states[loop_->state()]) + "   " : QString()) + tr("%1 BPM").arg(s_.engine.tempo(), 0, 'f', 1));
  }
  void mousePressEvent(QMouseEvent* e) override {
    if (e->button() != Qt::LeftButton) return;
    named_ = file_ && e->position().y() >= height() - 38 && e->position().y() < height() - 19;   // the row of names: to the start of that marker
    if (!named_) return go(e->position().x());
    const double t = place(e->position().x()); const auto marks = file_->markers(); for (size_t i = marks.size(); i-- > 0;) if (marks[i].second <= t) { file_->locate(marks[i].second); update(); break; }
  }
  void mouseMoveEvent(QMouseEvent* e) override { if (!named_ && e->buttons() & Qt::LeftButton) go(e->position().x()); }
  void contextMenuEvent(QContextMenuEvent* e) override {
    if (!file_ || file_->length() <= 0) return;
    double t = place(e->pos().x()); const auto marks = file_->markers(); int near = -1; for (size_t i = 0; i < marks.size(); ++i) if (marks[i].second <= t) near = int(i);   // the closest one to the left
    auto val = [&](const char* name) { for (int i = 0; i < p_->paramCount(); ++i) if (const auto k = p_->paramInfo(i); !std::strcmp(k.name, name)) return p_->getParam(k.id); return 0.f; };
    if (val("Sync") > .5f) { const double tempo = val("File Tempo"), beat = 60 / std::max(1., tempo > 0 ? tempo : s_.engine.tempo()); t = std::floor(t / beat + 1e-6) * beat; }
    auto* m = new QMenu(this); m->setObjectName("markerMenu"); m->setAttribute(Qt::WA_DeleteOnClose);
    m->addAction(tr("Add marker"), this, [=, this] { auto k = marks; k.push_back({tr("Marker %1").arg(marks.size() + 1).toStdString(), t}); put(tr("Add a marker"), k); });
    auto* r = m->addAction(tr("Rename marker..."), this, [=, this] { auto* in = new QInputDialog(this); in->setAttribute(Qt::WA_DeleteOnClose); in->setWindowTitle(tr("Rename marker")); in->setLabelText(tr("Name:")); in->setTextValue(q(marks[size_t(near)].first)); connect(in, &QInputDialog::textValueSelected, this, [=, this](const QString& n) { auto k = marks; k[size_t(near)].first = n.trimmed().toStdString(); put(tr("Rename a marker"), k); }); in->open(); });
    auto* d = m->addAction(tr("Remove marker"), this, [=, this] { auto k = marks; k.erase(k.begin() + near); put(tr("Remove a marker"), k); }); auto* all = m->addAction(tr("Remove all markers"), this, [this] { put(tr("Remove all markers"), {}); });
    r->setEnabled(near >= 0); d->setEnabled(near >= 0); all->setEnabled(!marks.empty()); m->popup(e->globalPos());
  }
 private:
  static QString time(double s) { const int t = int(s * 10); return QString("%1:%2.%3").arg(t / 600).arg(t / 10 % 60, 2, 10, QChar('0')).arg(t % 10); }
  double place(double x) const { return std::clamp(x / std::max(1, width()), 0., 1.) * file_->length(); }
  void go(double x) { if (file_ && file_->length() > 0) { file_->locate(place(x)); update(); } }
  void put(const QString& name, const std::vector<std::pair<std::string, double>>& m) {
    auto state = [this] { Bytes b(p_->saveState(nullptr, 0)); p_->saveState(b.data(), b.size()); return b; };
    if (auto* y = s_.slot(strip_, slot_)) y->state = state();   // so that undo has something to come back to
    s_.edit(name, [&] { file_->setMarkers(m); if (auto* y = s_.slot(strip_, slot_)) y->state = state(); });
  }
  bool named_ = false; Session& s_; const std::string strip_; const int slot_; std::shared_ptr<sonora::Processor> p_; PlaybackApi* file_; LoopbackApi* loop_;
};
bool pressOnly(const std::string& id, const QString& n) { return id == "osg.playback" ? n == "Next Marker" || n == "Previous Marker" || n == "Return To Start" : (id == "osg.loopback" && n == "Clear") || (id == "osg.arp" && (n == "Clear" || n == "Delete Last")); }
}  // namespace

PluginWindow::PluginWindow(Session& s, const QString& strip, int slot, QWidget* parent) : QWidget(parent, Qt::Tool), s_(s), strip_(strip), slot_(slot) { setAttribute(Qt::WA_DeleteOnClose); setObjectName("pluginWindow"); build(); }
PluginWindow::~PluginWindow() { if (native_) native_->close(); }
bool PluginWindow::alive() const { auto* x = s_.slot(strip_.toStdString(), slot_); return x && x->id == id_; }
QString PluginWindow::presetDir() const { QString k = q(id_); k.replace(QRegularExpression("[^A-Za-z0-9._-]"), "_"); return dataDir("presets/" + k); }
static QString presetName(const QString& name) { QString n = name.trimmed(); n.remove(QRegularExpression("[/\\\\:*?\"<>|]")); return n; }
QStringList PluginWindow::presets() const { QStringList l; for (auto& f : QDir(presetDir()).entryInfoList({"*.json"}, QDir::Files, QDir::Name)) l << f.completeBaseName(); return l; }

QWidget* PluginWindow::paramWidget(const sonora::ParamInfo& pi, const QString& shown, bool drawbar) {
  auto* w = new QWidget; auto* v = new QVBoxLayout(w); v->setContentsMargins(2, 0, 2, 0); v->setSpacing(1); const int id = pi.id; const std::string st = strip_.toStdString(); const QString full = QString::fromUtf8(pi.name); auto proc = proc_;
  auto title = [&] { auto* l = new QLabel(shown); l->setAlignment(Qt::AlignCenter); auto f = l->font(); f.setPixelSize(11); l->setFont(f); l->setProperty("role", "dim"); return l; };
  const auto names = pi.stepped ? valueNames(id_, pi.name) : QStringList(); const QString on = QString("param:%1").arg(id);
  if (!names.isEmpty()) {
    auto* c = new QComboBox; c->addItems(names); c->setAccessibleName(full); c->setObjectName(on); v->addWidget(c); v->addWidget(title()); v->addStretch(); connect(c, &QComboBox::activated, this, [=, this](int i) { turn(id, pi.min + i); }); live_.push_back([=] { if (!c->view()->isVisible()) c->setCurrentIndex(int(std::lround(proc->getParam(id) - pi.min))); });
  } else if (pressOnly(id_, full)) {   // an action, not a setting: nothing for the document to keep
    auto* b = new QPushButton(shown); b->setAccessibleName(full); b->setObjectName(on); b->setFocusPolicy(Qt::TabFocus); v->addWidget(b); v->addStretch(); connect(b, &QPushButton::clicked, this, [=, this] { proc->setParam(id, pi.max); Mapping m; m.kind = Mapping::Plugin; m.strip = st; m.slot = slot_; m.paramId = id; s_.touch(m); });
  } else if (pi.stepped && pi.max - pi.min == 1) {
    auto* b = new QPushButton(shown); b->setCheckable(true); b->setAccessibleName(full); b->setObjectName(on); b->setFocusPolicy(Qt::TabFocus); v->addWidget(b); v->addStretch(); connect(b, &QPushButton::clicked, this, [=, this](bool x) { turn(id, x ? pi.max : pi.min); }); live_.push_back([=] { b->setChecked(proc->getParam(id) > pi.min + .5f); });
  } else {
    auto* k = new ValueControl(drawbar ? ValueControl::FaderV : pi.min < 0 && pi.max == -pi.min ? ValueControl::Centre : ValueControl::Knob, full, toNorm(pi, pi.def)); k->setObjectName(on); if (drawbar) k->setFixedHeight(150); else k->setFixedSize(46, 46);
    struct Value : QLabel { std::function<void()> type; void mousePressEvent(QMouseEvent*) override { type(); } };
    auto* t = new Value; t->setObjectName(QString("value:%1").arg(id)); t->setCursor(Qt::IBeamCursor); t->setToolTip(tr("Click to type a value")); t->setAlignment(Qt::AlignCenter);
    t->type = [=, this] {
      if (w->findChild<QDoubleSpinBox*>()) return; auto* s = new QDoubleSpinBox(w); s->setObjectName(QString("type:%1").arg(id)); s->setAccessibleName(full); s->setButtonSymbols(QAbstractSpinBox::NoButtons); s->setAlignment(Qt::AlignCenter); s->setDecimals(pi.stepped ? 0 : 2); s->setRange(pi.min, pi.max); const double was = proc->getParam(id); s->setValue(was); const double shown = s->value();
      s->setGeometry(0, t->y() - 4, w->width(), t->height() + 8); s->show(); s->setFocus(); s->selectAll(); auto over = std::make_shared<bool>(false);
      auto close = [=, this](bool take) { if (std::exchange(*over, true)) return; if (take && s->value() != shown) turn(id, float(s->value())); s->hide(); s->deleteLater(); k->setFocus(); };
      connect(s, &QDoubleSpinBox::editingFinished, this, [close] { close(true); }); auto* esc = new QAction(s); esc->setShortcut(Qt::Key_Escape); esc->setShortcutContext(Qt::WidgetWithChildrenShortcut); s->addAction(esc); connect(esc, &QAction::triggered, this, [close] { close(false); });
    };
    auto* enter = new QAction(k); enter->setShortcuts({QKeySequence(Qt::Key_Return), QKeySequence(Qt::Key_Enter)}); enter->setShortcutContext(Qt::WidgetShortcut); k->addAction(enter); connect(enter, &QAction::triggered, t, t->type); auto f = t->font(); f.setPixelSize(11); t->setFont(f); v->addWidget(title()); v->addWidget(k, 0, Qt::AlignHCenter); v->addWidget(t); v->addStretch(); w->setMinimumWidth(drawbar ? 48 : 74);
    connect(k, &ValueControl::moved, this, [=, this](float n) { turn(id, fromNorm(pi, n)); t->setText(valueText(id_, pi, fromNorm(pi, n))); }); live_.push_back([=, this] { const float x = proc->getParam(id); k->show01(toNorm(pi, x)); t->setText(valueText(id_, pi, x)); });
  }
  return w;
}
static std::pair<std::string, QJsonObject> copied;   // plug-in and its settings
void PluginWindow::build() {
  const std::string st = strip_.toStdString(); auto* x = s_.slot(st, slot_); auto* strip = findStrip(s_.root(), st); if (!x || !strip) return;
  id_ = x->id; proc_ = s_.engine.processor(st, slot_); setWindowTitle(q(x->name) + " - " + q(strip->name));
  auto* v = new QVBoxLayout(this); v->setContentsMargins(0, 0, 0, 0); v->setSpacing(0); auto* head = new QWidget; head->setObjectName("bar"); auto* h = new QHBoxLayout(head); h->setContentsMargins(8, 5, 8, 5); h->setSpacing(5);
  power_ = toolButton("stop", tr("On"), tr("Turns the plug-in off without removing it."), true); power_->setText(tr("On")); power_->setToolButtonStyle(Qt::ToolButtonTextOnly); h->addWidget(power_);
  connect(power_, &QToolButton::clicked, this, [this, st](bool on) { s_.edit(tr("Bypass"), [&] { if (auto* y = s_.slot(st, slot_)) y->bypass = !on; }); Mapping m; m.kind = Mapping::Plugin; m.strip = st; m.slot = slot_; m.paramId = -1; s_.touch(m); });
  preset_ = new QComboBox; preset_->setMinimumWidth(170); preset_->setAccessibleName(tr("Preset")); h->addWidget(preset_); auto fill = [this] { const QSignalBlocker b(preset_); preset_->clear(); preset_->addItem(tr("Own settings")); preset_->addItems(presets()); if (auto* y = s_.slot(strip_.toStdString(), slot_)) preset_->setCurrentIndex(std::max(0, preset_->findText(q(y->preset)))); }; fill();
  connect(preset_, &QComboBox::activated, this, [this](int i) { if (i) loadPreset(preset_->currentText()); });
  for (const int by : {-1, 1}) { auto* b = new QToolButton; b->setArrowType(by < 0 ? Qt::LeftArrow : Qt::RightArrow); b->setObjectName(by < 0 ? "previousPreset" : "nextPreset"); b->setAccessibleName(by < 0 ? tr("Previous preset") : tr("Next preset")); b->setToolTip(b->accessibleName()); h->addWidget(b);
    connect(b, &QToolButton::clicked, this, [this, by] { const int n = preset_->count() - 1, i = preset_->currentIndex(); if (n < 1) return; const int to = i < 1 ? (by > 0 ? 1 : n) : std::clamp(i + by, 1, n); if (to != i) { preset_->setCurrentIndex(to); loadPreset(preset_->currentText()); } }); }
  auto* more = toolButton("folder", tr("Preset menu"), tr("Save, import or return to the default settings.")); more->setPopupMode(QToolButton::InstantPopup); auto* m = new QMenu(more); more->setMenu(m); h->addWidget(more);
  m->addAction(tr("Save preset..."), this, [this, fill] { auto* in = new QInputDialog(this); in->setAttribute(Qt::WA_DeleteOnClose); in->setWindowTitle(tr("Save preset")); in->setLabelText(tr("Name:")); connect(in, &QInputDialog::textValueSelected, this, [this, fill](const QString& n) {
    if (!presets().contains(presetName(n), Qt::CaseInsensitive)) { savePreset(n); return fill(); }
    auto* ask = new QMessageBox(QMessageBox::Question, tr("Save preset"), tr("There is a preset %1 already. Replace it?").arg(presetName(n)), QMessageBox::Yes | QMessageBox::Cancel, this); ask->setObjectName("replacePreset"); ask->setAttribute(Qt::WA_DeleteOnClose); connect(ask, &QMessageBox::finished, this, [this, fill, n](int r) { if (r == QMessageBox::Yes) { savePreset(n); fill(); } }); ask->open(); }); in->open(); });
  auto* gone = m->addAction(tr("Delete preset"), this, [this, fill] { const QString n = preset_->currentText(); if (preset_->currentIndex() < 1) return; auto* ask = new QMessageBox(QMessageBox::Question, tr("Delete preset"), tr("Delete the preset %1? The sound stays as it is.").arg(n), QMessageBox::Yes | QMessageBox::Cancel, this); ask->setAttribute(Qt::WA_DeleteOnClose); connect(ask, &QMessageBox::finished, this, [this, fill, n](int r) { if (r == QMessageBox::Yes) { QFile::remove(presetDir() + "/" + n + ".json"); fill(); } }); ask->open(); });
  m->addSeparator(); m->addAction(tr("Copy settings"), this, [this] { copied = {id_, settings()}; }); auto* put = m->addAction(tr("Paste settings"), this, [this] { if (copied.first == id_) apply(copied.second, tr("Paste settings")); });
  connect(m, &QMenu::aboutToShow, this, [this, gone, put] { gone->setEnabled(preset_->currentIndex() > 0); put->setEnabled(copied.first == id_); }); m->addSeparator();
  m->addAction(tr("Default settings"), this, [this, st] { if (!proc_) return; auto* own = dynamic_cast<EditedAware*>(proc_.get()); const bool hosted = own && own->ownsState(); if (auto* y = s_.slot(st, slot_); y && hosted) for (int i = 0; i < proc_->paramCount(); ++i) { const int id = proc_->paramInfo(i).id; y->params.try_emplace(id, proc_->getParam(id)); }   /* for undo */ s_.edit(tr("Default settings"), [&] { for (int i = 0; i < proc_->paramCount(); ++i) { const auto p = proc_->paramInfo(i); proc_->setParam(p.id, p.def); if (auto* y = s_.slot(st, slot_); y && hosted) y->params[p.id] = p.def; } if (auto* y = s_.slot(st, slot_)) { if (!hosted) y->params.clear(); y->preset.clear(); } }); });
  if (id_.rfind("vst3:", 0) == 0) m->addAction(tr("Import .vstpreset..."), this, [this] { const auto f = QFileDialog::getOpenFileName(this, {}, {}, tr("VST3 presets (*.vstpreset)")); if (!f.isEmpty()) openPresetFile(f); });
  h->addStretch(); v->addWidget(head);
  if (!proc_) { auto* l = new QLabel(tr("This plug-in is not running. It may be missing on this computer; its settings are kept.")); l->setContentsMargins(16, 24, 16, 24); v->addWidget(l); return; }
  auto* body = new QWidget; auto* bv = new QVBoxLayout(body); bv->setContentsMargins(10, 8, 10, 10); bv->setSpacing(8);
  if (id_.rfind("vst3:", 0) == 0) { auto* b = new QPushButton(tr("Open the plug-in's own window")); b->setObjectName("native"); connect(b, &QPushButton::clicked, this, &PluginWindow::nativeEditor); bv->addWidget(b, 0, Qt::AlignLeft); }
  auto* raw = proc_.get();
  if (dynamic_cast<sonora::dsp::SampleLoadable*>(raw) || dynamic_cast<sonora::dsp::IRLoadable*>(raw) || dynamic_cast<PlaybackApi*>(raw)) {
    auto* row = new QHBoxLayout; auto* b = new QPushButton(tr("Load a file...")); file_ = new QLabel; setAcceptDrops(true); auto* none = new QPushButton(tr("Remove file")); none->setObjectName("removeFile"); row->addWidget(b); row->addWidget(none); row->addWidget(file_, 1); bv->addLayout(row); const bool sampler = id_ == "sonora.sampler";
    connect(b, &QPushButton::clicked, this, [this, sampler] { const auto f = QFileDialog::getOpenFileName(this, {}, sampler ? QSettings().value("sampler/dir").toString() : QString(), sampler ? tr("Samples (*.sfz *.sf2 *.wav)") : tr("Audio (*.wav *.aif *.aiff *.flac *.mp3 *.ogg)")); if (!f.isEmpty()) loadFile(f); });
    connect(none, &QPushButton::clicked, this, [this, st] { s_.edit(tr("Remove file"), [&] { if (auto* y = s_.slot(st, slot_)) y->file.clear(); }); });
    live_.push_back([this, st, none] { if (auto* y = s_.slot(st, slot_)) none->setEnabled(!y->file.empty()); });
    live_.push_back([this, st] { if (auto* y = s_.slot(st, slot_)) file_->setText(y->file.empty() ? tr("No file") : QFileInfo(q(y->file)).fileName()); });
  }
  if (dynamic_cast<PlaybackApi*>(raw) || dynamic_cast<LoopbackApi*>(raw)) { auto* w = new WaveView(s_, st, slot_, proc_); bv->addWidget(w); live_.push_back([w] { w->update(); }); }
  if (auto* lp = dynamic_cast<LoopbackApi*>(raw)) {
    auto* row = new QHBoxLayout; auto *out = new QPushButton(tr("Export loop...")), *in = new QPushButton(tr("Import loop...")); out->setObjectName("loopExport"); in->setObjectName("loopImport"); row->addWidget(out); row->addWidget(in); row->addStretch(); bv->addLayout(row);
    live_.push_back([lp, out] { const auto s = lp->state(); out->setEnabled(s == LoopbackApi::Playing || s == LoopbackApi::Stopped); });
    auto ask = [this, proc = proc_, lp](bool save) {
      auto* d = new QFileDialog(this, save ? tr("Export loop") : tr("Import loop"), QSettings().value("loop/dir").toString(), save ? tr("WAV (*.wav)") : tr("Audio (*.wav *.aif *.aiff *.flac *.mp3 *.ogg)")); d->setAttribute(Qt::WA_DeleteOnClose); if (save) { d->setAcceptMode(QFileDialog::AcceptSave); d->setDefaultSuffix("wav"); } else d->setFileMode(QFileDialog::ExistingFile);
      connect(d, &QFileDialog::fileSelected, this, [this, proc, lp, save](const QString& f) { QSettings().setValue("loop/dir", QFileInfo(f).absolutePath()); std::string e; if (save ? saveLoop(*lp, f.toStdString(), s_.engine.settings().recordBits, &e) : loadLoop(*lp, f.toStdString(), &e)) return; auto* m = new QMessageBox(QMessageBox::Warning, save ? tr("Export loop") : tr("Import loop"), q(e), QMessageBox::Ok, this); m->setAttribute(Qt::WA_DeleteOnClose); m->open(); });
      d->open(); };
    connect(out, &QPushButton::clicked, this, [ask] { ask(true); }); connect(in, &QPushButton::clicked, this, [ask] { ask(false); });
  }
  if (auto* sc = dynamic_cast<ScriptApi*>(raw)) {
    auto* e = new QPlainTextEdit(q(sc->script())); e->setObjectName("script"); e->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont)); e->setMinimumSize(520, 240); e->setAccessibleName(tr("Script")); bv->addWidget(e, 1); auto* run = new QPushButton(tr("Run script")); auto* err = new QLabel; err->setProperty("role", "warn"); auto* row = new QHBoxLayout; row->addWidget(run); row->addWidget(err, 1); bv->addLayout(row); log_ = new QPlainTextEdit; log_->setReadOnly(true); log_->setMaximumHeight(80); log_->setMaximumBlockCount(500); bv->addWidget(log_);
    connect(run, &QPushButton::clicked, this, [this, e, sc, st] { const auto t = e->toPlainText().toStdString(); s_.edit(tr("Change script"), [&] { if (auto* y = s_.slot(st, slot_)) y->state.assign(t.begin(), t.end()); }); sc->setScript(t); });
    live_.push_back([this, sc, err] { err->setText(sc->compiling() ? tr("Reading the script...") : q(sc->error())); if (const auto t = sc->takeLog(); !t.empty()) log_->appendPlainText(q(t).trimmed()); });
  }
  if (auto* ch = dynamic_cast<ChordApi*>(raw)) {   // learn: the key that starts it, then the notes of the chord, then the button again
    auto* row = new QHBoxLayout; auto* learn = new QPushButton(tr("Learn a chord")); learn->setCheckable(true); learn->setObjectName("chordLearn"); auto* clear = new QPushButton(tr("Clear")); clear->setObjectName("chordClear"); auto* say = new QLabel; say->setObjectName("chordText"); say->setWordWrap(true); row->addWidget(learn); row->addWidget(clear); row->addWidget(say, 1); bv->addLayout(row);
    struct Heard { std::vector<int> notes; uint64_t seen = 0; }; auto h = std::make_shared<Heard>(); auto proc = proc_; auto multi = [proc] { return proc->getParam(0) > .5f; };
    auto take = [this, h] { const size_t fresh = std::min<size_t>(s_.midiTotal - h->seen, s_.midiLog.size()); h->seen = s_.midiTotal; for (auto l = s_.midiLog.end() - long(fresh); l != s_.midiLog.end(); ++l) if ((l->msg.status & 0xf0) == 0x90 && l->msg.d2 && h->notes.size() < 9 && (h->notes.empty() || std::find(h->notes.begin() + 1, h->notes.end(), l->msg.d1) == h->notes.end())) h->notes.push_back(l->msg.d1); };
    auto keep = [this, st, proc](const QString& name, std::function<void()> fn) { auto state = [proc] { Bytes b(proc->saveState(nullptr, 0)); proc->saveState(b.data(), b.size()); return b; }; if (auto* y = s_.slot(st, slot_)) y->state = state(); s_.edit(name, [&] { fn(); if (auto* y = s_.slot(st, slot_)) y->state = state(); }); };
    auto notes = [this, st, proc](const std::vector<int>& o) { for (int i = 0; i < 8; ++i) { const float v = i < int(o.size()) && std::abs(o[size_t(i)]) <= 36 ? float(o[size_t(i)]) : -37.f; proc->setParam(4 + i, v); if (auto* y = s_.slot(st, slot_)) y->params[4 + i] = v; } };
    connect(learn, &QPushButton::toggled, this, [=, this](bool on) {
      if (on) { h->notes.clear(); h->seen = s_.midiTotal; return; }
      take(); if (h->notes.size() < 2) return; std::vector<int> o; for (size_t i = 1; i < h->notes.size(); ++i) o.push_back(h->notes[i] - h->notes[0]);
      keep(tr("Learn a chord"), [&] { if (multi()) ch->setChord(h->notes[0], o); else notes(o); });
    });
    connect(clear, &QPushButton::clicked, this, [=] { keep(tr("Clear the chords"), [&] { if (multi()) for (int k = 0; k < 128; ++k) ch->setChord(k, {0}); else notes({0}); }); });
    live_.push_back([=] {
      QStringList l; if (learn->isChecked()) { take(); for (size_t i = 1; i < h->notes.size(); ++i) l << noteName(h->notes[i]); say->setText(h->notes.empty() ? tr("Play the key that will start the chord.") : tr("%1 starts: %2. Play the notes, then press the button again.").arg(noteName(h->notes[0]), l.join(' '))); return; }
      if (multi()) for (int k = 0; k < 128; ++k) if (const auto c = ch->chord(k); c != std::vector<int>{0}) { QStringList n; for (int o : c) n << noteName(k + o); l << noteName(k) + ": " + n.join(' '); }
      say->setText(l.join("   "));
    });
  }
  auto set = [this, st](int id, float val) { turn(id, val); };
  if (id_ == "sonora.eq8") { auto* g = new EqGraph(proc_, set); bv->addWidget(g); live_.push_back([g] { g->update(); }); }
  // Parameters that share a first word three times over (or a numbered word twice) make a group.
  std::map<QString, int> count; const int n = proc_->paramCount(); auto word = [](const QString& t) { const int i = t.indexOf(' '); return i > 0 ? t.left(i) : QString(); };
  for (int i = 0; i < n; ++i) ++count[word(QString::fromUtf8(proc_->paramInfo(i).name))];
  std::vector<std::pair<QString, std::vector<sonora::ParamInfo>>> groups{{tr("Transport"), {}}, {tr("Main"), {}}};   // the buttons of a player come first, in one row
  static const QStringList transport{"Return To Start", "Play", "Record", "Cycle", "Reverse", "Fade", "Previous Marker", "Next Marker", "Undo", "Clear"}; const bool player = id_ == "osg.playback" || id_ == "osg.loopback";
  for (int i = 0; i < std::min(n, 400); ++i) { const auto p = proc_->paramInfo(i); const QString w = word(QString::fromUtf8(p.name)); const bool grp = !w.isEmpty() && count[w] >= (w.back().isDigit() ? 2 : 3); const QString g = player && transport.contains(QString::fromUtf8(p.name)) ? tr("Transport") : grp ? w : tr("Main"); auto it = std::find_if(groups.begin(), groups.end(), [&](auto& k) { return k.first == g; }); if (it == groups.end()) { groups.push_back({g, {}}); it = groups.end() - 1; } it->second.push_back(p); }
  std::sort(groups[0].second.begin(), groups[0].second.end(), [](auto& a, auto& b) { return transport.indexOf(QString::fromUtf8(a.name)) < transport.indexOf(QString::fromUtf8(b.name)); });
  auto* flow = new QGridLayout; flow->setSpacing(8); int row = 0, col = 0; const bool many = groups.size() > 6;
  if (id_ == "sonora.comp" || id_ == "sonora.gate" || id_ == "sonora.limiter") { auto* g = new DynGraph(id_, proc_); flow->addWidget(g, 0, 0, Qt::AlignTop); live_.push_back([g] { g->update(); }); col = 1; }
  for (auto& [name, ps] : groups) {
    if (ps.empty()) continue;
    auto* box = new QGroupBox(name); auto* g = new QGridLayout(box); g->setSpacing(6); g->setContentsMargins(6, 10, 6, 4); const bool bars = name == "Drawbar"; const int per = bars ? 9 : many ? 6 : 8; int k = 0;
    for (auto& p : ps) { const QString full = QString::fromUtf8(p.name); g->addWidget(paramWidget(p, name == tr("Main") || name == tr("Transport") ? full : full.mid(name.size() + 1), bars), k / per, k % per); ++k; }
    if (player && name == tr("Transport")) for (const bool metro : {false, true}) {   // the program's own, at hand where a song is started
      auto* b = new QPushButton(metro ? tr("Metronome") : tr("Count in")); b->setObjectName(metro ? "pbMetronome" : "pbCountIn"); b->setCheckable(true); g->addWidget(b, k / per, k % per); ++k;
      connect(b, &QPushButton::clicked, this, [this, metro](bool on) { if (metro) { if (s_.engine.metronomeOn() != on) s_.engine.perform(Action::Metronome); } else { s_.engine.settings().countIn = on; s_.storeSettings(); } });
      live_.push_back([this, b, metro] { b->setChecked(metro ? s_.engine.metronomeOn() : s_.engine.settings().countIn); });
    }
    g->setColumnStretch(per, 1); const bool wide = int(ps.size()) > per || !many; flow->addWidget(box, row, col, 1, wide && many ? 2 : 1); if (many && !wide && col == 0) col = 1; else { col = 0; ++row; }
  }
  bv->addLayout(flow); bv->addStretch(); auto* sc = new QScrollArea; sc->setWidget(body); sc->setWidgetResizable(true); v->addWidget(sc, 1);
  const QSize want = body->sizeHint(); resize(std::clamp(want.width() + 24, 340, 1000), std::clamp(want.height() + head->sizeHint().height() + 12, 160, 700));
  connect(&s_, &Session::tick, this, &PluginWindow::refresh); refresh();
}
void PluginWindow::refresh() {
  if (!alive()) { close(); return; }
  if (auto p = s_.engine.processor(strip_.toStdString(), slot_); p && p != proc_) { // the engine made a new instance: draw the window again on it
    proc_ = p; live_.clear(); s_.disconnect(this); log_ = nullptr; file_ = nullptr; auto* old = layout(); while (auto* i = old->takeAt(0)) { if (i->widget()) { i->widget()->hide(); i->widget()->deleteLater(); } delete i; } delete old; build(); return; }
  power_->setChecked(!s_.slot(strip_.toStdString(), slot_)->bypass); if (isVisible()) for (auto& f : live_) f();
}
void PluginWindow::nativeEditor() {
  if (native_) return native_->raise();
  auto p = std::dynamic_pointer_cast<tram::Vst3Processor>(proc_); QString err; if (p) native_ = tram::PluginEditor::open(p, windowTitle(), this, &err);
  if (!native_) { auto* m = new QMessageBox(QMessageBox::Information, windowTitle(), err.isEmpty() ? tr("This plug-in has no window of its own. The controls below work.") : err, QMessageBox::Ok, this); m->setAttribute(Qt::WA_DeleteOnClose); m->open(); }
}
void PluginWindow::dragEnterEvent(QDragEnterEvent* e) { if (file_ && audioFiles(e->mimeData()).size() == 1) e->acceptProposedAction(); }
void PluginWindow::dropEvent(QDropEvent* e) { if (const auto f = audioFiles(e->mimeData()); file_ && f.size() == 1) { e->acceptProposedAction(); loadFile(f[0]); } }
void PluginWindow::loadFile(const QString& f) { s_.edit(tr("Load %1").arg(QFileInfo(f).fileName()), [&] { if (auto* y = s_.slot(strip_.toStdString(), slot_)) y->file = f.toStdString(); }); }
QJsonObject PluginWindow::settings() {
  QJsonObject o, ps; auto* y = s_.slot(strip_.toStdString(), slot_); if (!y) return o; s_.captureAll(); for (auto& [k, v] : y->params) ps[QString::number(k)] = v;
  o["params"] = ps; o["file"] = q(y->file); o["preset"] = q(y->preset); o["state"] = QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(y->state.data()), qsizetype(y->state.size())).toBase64()); return o;
}
void PluginWindow::turn(int id, float v) { const auto st = strip_.toStdString(); if (QGuiApplication::keyboardModifiers() & Qt::ShiftModifier) s_.setGroupParam(st, slot_, id, v); else s_.setParam(st, slot_, id, v); }   // Shift: the whole group
bool PluginWindow::savePreset(const QString& name) {
  const QString n = presetName(name); auto* y = s_.slot(strip_.toStdString(), slot_); if (n.isEmpty() || n.startsWith('.') || !y) return false;
  auto o = settings(); o.remove("preset");
  QSaveFile f(presetDir() + "/" + n + ".json"); if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(o).toJson()) < 0 || !f.commit()) return false;
  y->preset = n.toStdString(); return true;
}
void PluginWindow::loadPreset(const QString& name) {
  QFile f(presetDir() + "/" + name + ".json"); if (!f.open(QIODevice::ReadOnly)) return; auto o = QJsonDocument::fromJson(f.readAll()).object(); o["preset"] = name; apply(o, tr("Preset %1").arg(name));
}
void PluginWindow::apply(const QJsonObject& o, const QString& title) {
  const QByteArray state = QByteArray::fromBase64(o["state"].toString().toLatin1());
  s_.captureStates(); s_.edit(title, [&] {
    auto* y = s_.slot(strip_.toStdString(), slot_); if (!y) return; y->params.clear(); y->preset = o["preset"].toString().toStdString(); y->file = o["file"].toString().toStdString(); y->state.assign(state.begin(), state.end());
    if (proc_ && id_.rfind("vst3:", 0) != 0) for (int i = 0; i < proc_->paramCount(); ++i) { const auto p = proc_->paramInfo(i); proc_->setParam(p.id, p.def); }
    const auto ps = o["params"].toObject(); for (auto i = ps.begin(); i != ps.end(); ++i) { const float val = float(i.value().toDouble()); y->params[i.key().toInt()] = val; if (proc_) proc_->setParam(i.key().toInt(), val); }
    if (proc_ && !state.isEmpty()) proc_->loadState(y->state.data(), y->state.size());
  });
}
void PluginWindow::openPresetFile(const QString& path) { QFile f(path); if (!f.open(QIODevice::ReadOnly) || !proc_) return; const auto b = f.readAll(); s_.captureStates(); s_.edit(tr("Preset %1").arg(QFileInfo(path).completeBaseName()), [&] { if (proc_->loadState(reinterpret_cast<const uint8_t*>(b.constData()), size_t(b.size()))) if (auto* y = s_.slot(strip_.toStdString(), slot_)) { y->state.assign(b.begin(), b.end()); y->params.clear(); y->preset = QFileInfo(path).completeBaseName().toStdString(); } }); }

}  // namespace osg::ui
