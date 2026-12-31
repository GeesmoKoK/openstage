#include "editors.h"
#include <QPointer>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPushButton>
#include <QLabel>
#include <QSpinBox>
#include <QToolTip>
#include <cmath>

namespace osg::ui {
using namespace theme;

CurveEdit::CurveEdit(QWidget* parent) : QWidget(parent) { setMinimumSize(180, 160); setFocusPolicy(Qt::StrongFocus); setAccessibleName(tr("Graph")); setWhatsThis(tr("Input runs left to right, output bottom to top. Double click adds or removes a point.")); }
QPointF CurveEdit::pointAt(float x, float y) const { const auto b = box(); return {b.left() + x * b.width(), b.bottom() - y * b.height()}; }
int CurveEdit::hit(QPointF p) const { for (size_t i = 0; i < c_.size(); ++i) if (QLineF(pointAt(c_[i].first, c_[i].second), p).length() < 9) return int(i); return -1; }
void CurveEdit::full() { if (c_.size() < 2) c_ = {{0, 0}, {1, 1}}; }
void CurveEdit::paintEvent(QPaintEvent*) {
  QPainter p(this); p.setRenderHint(QPainter::Antialiasing); const auto b = box(); p.fillRect(b, stage);
  p.setPen(QPen(raised, 1)); for (int i = 0; i <= 4; ++i) { p.drawLine(pointAt(i / 4.f, 0), pointAt(i / 4.f, 1)); p.drawLine(pointAt(0, i / 4.f), pointAt(1, i / 4.f)); }
  QPolygonF l; for (int i = 0; i <= 200; ++i) l << pointAt(i / 200.f, evalCurve(c_, i / 200.f));
  p.setPen(QPen(accent, 2)); p.drawPolyline(l);
  for (size_t i = 0; i < c_.size(); ++i) { p.setPen(QPen(text, 1.5)); p.setBrush(int(i) == at_ ? accent : raised); p.drawRect(QRectF(pointAt(c_[i].first, c_[i].second) - QPointF(4, 4), QSizeF(8, 8))); }
  if (at_ >= 0 && at_ < int(c_.size())) {   // what the point turns into what
    const auto n = [this](float v) { return QString::number(std::lround(v * unit)); }; const QString t = n(c_[at_].first) + QString::fromUtf8(" \u2192 ") + n(c_[at_].second) + (unit == 100 ? " %" : ""); const QPointF a = pointAt(c_[at_].first, c_[at_].second); const double w = fontMetrics().horizontalAdvance(t) + 8, hh = fontMetrics().height() + 2;
    const QRectF r(std::clamp(a.x() + 8, b.left(), b.right() - w), std::clamp(a.y() - hh - 6, b.top(), b.bottom() - hh), w, hh); p.fillRect(r, raised); p.setPen(text); p.drawText(r, Qt::AlignCenter, t);
  }
  if (hasFocus()) { p.setBrush(Qt::NoBrush); p.setPen(QPen(accent, 1)); p.drawRect(b.adjusted(-3, -3, 3, 3)); }
}
void CurveEdit::mousePressEvent(QMouseEvent* e) { full(); at_ = hit(e->position()); update(); emit picked(); }
void CurveEdit::put(int i, float x, float y) {
  full(); if (i < 0 || i >= int(c_.size())) return;
  if (i == 0) x = 0; else if (i == int(c_.size()) - 1) x = 1; else x = std::clamp(x, c_[i - 1].first, c_[i + 1].first);
  c_[i] = {x, std::clamp(y, 0.f, 1.f)}; update(); emit edited(c_); emit picked();
}
void CurveEdit::mouseMoveEvent(QMouseEvent* e) {
  if (at_ < 0 || !(e->buttons() & Qt::LeftButton)) return;
  const auto b = box(); const float x = std::clamp(float((e->position().x() - b.left()) / b.width()), 0.f, 1.f), y = std::clamp(float((b.bottom() - e->position().y()) / b.height()), 0.f, 1.f);
  put(at_, x, y);
}
void CurveEdit::mouseDoubleClickEvent(QMouseEvent* e) {
  full(); const int i = hit(e->position()); const auto b = box();
  if (i > 0 && i < int(c_.size()) - 1) c_.erase(c_.begin() + i);
  else if (i < 0) { c_.push_back({std::clamp(float((e->position().x() - b.left()) / b.width()), 0.f, 1.f), std::clamp(float((b.bottom() - e->position().y()) / b.height()), 0.f, 1.f)}); std::sort(c_.begin(), c_.end()); }
  at_ = -1; update(); emit edited(c_); emit picked();
}
void CurveEdit::keyPressEvent(QKeyEvent* e) {
  full(); const int n = int(c_.size());
  if (e->key() == Qt::Key_Left || e->key() == Qt::Key_Right) at_ = (at_ + (e->key() == Qt::Key_Right ? 1 : n - 1) + (at_ < 0)) % n;
  else if (at_ >= 0 && (e->key() == Qt::Key_Up || e->key() == Qt::Key_Down)) put(at_, c_[at_].first, c_[at_].second + (e->key() == Qt::Key_Up ? 1.f : -1.f) * (e->modifiers() & Qt::ShiftModifier ? 10 : 1) / unit);
  else if (at_ > 0 && at_ < n - 1 && (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace)) { c_.erase(c_.begin() + at_); at_ = -1; emit edited(c_); }
  else return QWidget::keyPressEvent(e);
  update(); emit picked();
}
QDialog* openCurve(QWidget* parent, const QString& title, const Curve& c, std::function<void(const Curve&)> set, int unit) {
  auto* d = new QDialog(parent); d->setAttribute(Qt::WA_DeleteOnClose); d->setWindowTitle(title); d->resize(380, 400);
  auto* v = new QVBoxLayout(d); auto* e = new CurveEdit; e->unit = unit; e->set(c); v->addWidget(e, 1);
  auto* nums = new QHBoxLayout; QSpinBox* n[2]; const QString names[] = {QObject::tr("Input"), QObject::tr("Output")}; for (int k = 0; k < 2; ++k) { n[k] = new QSpinBox; n[k]->setRange(0, unit); n[k]->setSuffix(unit == 100 ? " %" : QString()); n[k]->setEnabled(false); n[k]->setAccessibleName(names[k]); n[k]->setObjectName(k ? "curveOut" : "curveIn"); nums->addWidget(new QLabel(names[k])); nums->addWidget(n[k]); } nums->addStretch(); v->addLayout(nums);
  QObject::connect(e, &CurveEdit::picked, d, [e, a = n[0], b = n[1], unit] { const int i = e->at(), last = int(e->curve().size()) - 1; const bool on = i >= 0 && i <= last; a->setEnabled(on && i > 0 && i < last); b->setEnabled(on); if (!on) return; const QSignalBlocker x(a), y(b); a->setValue(int(std::lround(e->curve()[i].first * unit))); b->setValue(int(std::lround(e->curve()[i].second * unit))); });
  QObject::connect(n[0], &QSpinBox::valueChanged, e, [e, unit](int v) { if (e->at() >= 0) e->put(e->at(), float(v) / unit, e->curve()[e->at()].second); }); QObject::connect(n[1], &QSpinBox::valueChanged, e, [e, unit](int v) { if (e->at() >= 0) e->put(e->at(), e->curve()[e->at()].first, float(v) / unit); }); auto* row = new QHBoxLayout; v->addLayout(row);
  const std::pair<QString, std::function<float(float)>> shapes[] = {{QObject::tr("Straight"), nullptr}, {QObject::tr("Inverted"), [](float x) { return 1 - x; }}, {QObject::tr("Soft"), [](float x) { return std::sqrt(x); }}, {QObject::tr("Hard"), [](float x) { return x * x; }},
                                                                 {QObject::tr("S shape"), [](float x) { return x * x * (3 - 2 * x); }}, {QObject::tr("Switch"), [](float x) { return x < .5f ? 0.f : 1.f; }}};
  for (auto& [name, f] : shapes) { auto* b = new QPushButton(name); b->setAutoDefault(false); row->addWidget(b);
    QObject::connect(b, &QPushButton::clicked, d, [=, f = f] { Curve n; if (f) for (int i = 0; i <= 8; ++i) n.push_back({i / 8.f, f(i / 8.f)}); e->set(n); emit e->picked(); set(n); }); }
  QObject::connect(e, &CurveEdit::edited, d, set); d->show(); return d;
}
QWidget* curveButton(const QString& name, std::function<Curve()> get, std::function<void(const Curve&)> set, QWidget* parent, int unit) {
  class B : public QToolButton { public: std::function<Curve()> get; void paintEvent(QPaintEvent* e) override { QToolButton::paintEvent(e); QPainter p(this); p.setRenderHint(QPainter::Antialiasing); const QRectF b = QRectF(rect()).adjusted(8, 5, -8, -5); const Curve c = get();
      QPolygonF l; for (int i = 0; i <= 40; ++i) l << QPointF(b.left() + b.width() * i / 40, b.bottom() - b.height() * evalCurve(c, i / 40.f)); p.setPen(QPen(isEnabled() ? accent : dim, 1.5)); p.drawPolyline(l); } };
  auto* b = new B; b->setParent(parent); b->get = get; b->setFixedSize(64, 26); b->setToolTip(name); b->setAccessibleName(name); b->setFocusPolicy(Qt::TabFocus);
  QObject::connect(b, &QToolButton::clicked, b, [=] { openCurve(b->window(), name, get(), [=, p = QPointer<QWidget>(b)](const Curve& c) { set(c); if (p) p->update(); }, unit); }); return b;
}

// ---------------------------------------------------------------- layers
static constexpr int kName = 120, kRow = 26, kKeys = 52;
LayerEditor::LayerEditor(Session& s, QWidget* parent) : QWidget(parent), s_(s) {
  setFocusPolicy(Qt::StrongFocus); setAccessibleName(tr("Layers")); setMouseTracking(true);
  setWhatsThis(tr("Drag the ends of a bar to set its range, the middle to move it. Alt+drag an end for a floating split."));
  connect(&s, &Session::changed, this, [this] { updateGeometry(); update(); }); connect(&s, &Session::tweaked, this, qOverload<>(&QWidget::update)); connect(&s, &Session::selectionChanged, this, [this] { updateGeometry(); update(); });
}
std::vector<Strip*> LayerEditor::rows() const { std::vector<Strip*> v; for (auto* n : s_.nodePath()) for (auto& s : n->strips) if (s->type == StripType::Instrument || s->type == StripType::External) v.push_back(s.get()); return v; }
QSize LayerEditor::sizeHint() const { return {600, kKeys + 8 + kRow * std::max(3, int(rows().size()))}; }
Keys LayerEditor::keys() const { return {QRectF(kName, 0, std::max(200, width() - kName - 6), kKeys - 6), 21, 88}; }
double LayerEditor::xOf(double v) const { const auto a = keys().area; return a.left() + v / 128 * a.width(); }
int LayerEditor::valueAt(double x) const {
  const auto k = keys(); if (vel_) return std::clamp(int((x - k.area.left()) / k.area.width() * 128), 1, 127);
  if (x <= k.area.left()) return 0; if (x >= k.area.right() - 1) return 127;
  return std::max(0, k.at({x, k.area.top() + 4}));
}
QRectF LayerEditor::barRect(int row) const {
  const auto r = rows(); if (row < 0 || row >= int(r.size())) return {};
  const Strip& s = *r[row]; const auto k = keys(); const double y = kKeys + row * kRow + 3;
  if (vel_) return {xOf(s.velLow), y, xOf(s.velHigh + 1) - xOf(s.velLow), kRow - 6};
  const double a = s.keyLow <= k.low ? k.area.left() : k.rect(std::min(s.keyLow, 108)).left(), b = s.keyHigh >= 108 ? k.area.right() : k.rect(std::max(s.keyHigh, k.low)).right();
  return {a, y, std::max(6., b - a), kRow - 6.};
}
void LayerEditor::paintEvent(QPaintEvent*) {
  QPainter p(this); p.setRenderHint(QPainter::Antialiasing); const auto k = keys(); const auto rs = rows();
  if (vel_) { p.fillRect(k.area, stage); QLinearGradient g(k.area.topLeft(), k.area.topRight()); g.setColorAt(0, stage); g.setColorAt(1, accent); p.setPen(Qt::NoPen); p.setBrush(g); p.drawPolygon(QPolygonF{k.area.bottomLeft(), k.area.bottomRight(), k.area.topRight()}); p.setPen(dim); for (int v : {1, 32, 64, 96}) p.drawText(QPointF(xOf(v) + 3, 14), QString::number(v)); }
  else { k.paint(p, s_.engine.heldNotes("")); }
  if (rs.empty()) { p.setPen(dim); p.drawText(QRectF(0, kKeys, width(), kRow * 2), Qt::AlignCenter, tr("This patch has no instrument strips. Add one with the + button over the channel strips.")); }
  for (int i = 0; i < int(rs.size()); ++i) {
    const Strip& s = *rs[i]; const QRectF b = barRect(i); const QColor c = s.layerBypass ? raised : swatch(s.color); const bool sel = s_.strip() == rs[i];
    if (i % 2 == 0) p.fillRect(QRectF(0, kKeys + i * kRow, width(), kRow), QColor(0x1f, 0x2b, 0x28));
    p.setPen(sel ? accent : s.layerBypass ? dim : text); p.drawText(QRectF(6, kKeys + i * kRow, kName - 12, kRow), Qt::AlignVCenter, fontMetrics().elidedText(q(s.name), Qt::ElideRight, kName - 14));
    p.fillRect(b, QColor(c.red(), c.green(), c.blue(), 100)); p.setPen(QPen(sel ? accent : c, 1.2)); p.setBrush(Qt::NoBrush); p.drawRect(b);
    p.fillRect(QRectF(b.left(), b.top(), 4, b.height()), c); p.fillRect(QRectF(b.right() - 4, b.top(), 4, b.height()), c);
    if (!vel_) { const double w = k.area.width() / 88;   // floating splits, drawn as stepped lines outside the bar
      p.setPen(QPen(c, 1.5, Qt::DotLine)); if (s.floatLow) p.drawLine(QPointF(b.left() - s.floatLow * w, b.center().y()), QPointF(b.left(), b.center().y())); if (s.floatHigh) p.drawLine(QPointF(b.right(), b.center().y()), QPointF(b.right() + s.floatHigh * w, b.center().y())); }
    p.setPen(text); const QString t = vel_ ? QString("%1 - %2").arg(s.velLow).arg(s.velHigh) : noteName(s.keyLow) + " - " + noteName(s.keyHigh); if (b.width() > 70) p.drawText(b, Qt::AlignCenter, t);
  }
  if (hasFocus()) { p.setPen(QPen(accent, 1)); p.setBrush(Qt::NoBrush); p.drawRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5)); }
}
void LayerEditor::mousePressEvent(QMouseEvent* e) {
  const auto rs = rows(); row_ = int((e->position().y() - kKeys) / kRow); grab_ = 0; ++serial_;
  if (e->position().y() < kKeys || row_ >= int(rs.size())) return;
  start_ = *rs[row_]; from_ = valueAt(e->position().x()); const QRectF b = barRect(row_); const double x = e->position().x();
  const bool alt = e->modifiers() & Qt::AltModifier; const bool low = std::fabs(x - b.left()) < 8, high = std::fabs(x - b.right()) < 8;
  grab_ = low ? (alt && !vel_ ? 4 : 1) : high ? (alt && !vel_ ? 5 : 2) : b.contains(e->position()) ? 3 : 0;
}
void LayerEditor::mouseMoveEvent(QMouseEvent* e) {
  if (!grab_) { const int r = int((e->position().y() - kKeys) / kRow); const auto b = barRect(r); const bool end = e->position().y() > kKeys && !b.isNull() && (std::fabs(e->position().x() - b.left()) < 8 || std::fabs(e->position().x() - b.right()) < 8); setCursor(end ? Qt::SizeHorCursor : Qt::ArrowCursor); return; }
  const int v = valueAt(e->position().x()), d = v - from_;
  s_.edit(tr("Change layer range"), [&] {
    Strip* s = findStrip(s_.root(), start_.uid); if (!s) return;
    int &lo = vel_ ? s->velLow : s->keyLow, &hi = vel_ ? s->velHigh : s->keyHigh; const int l0 = vel_ ? start_.velLow : start_.keyLow, h0 = vel_ ? start_.velHigh : start_.keyHigh, least = vel_ ? 1 : 0;
    if (grab_ == 1) lo = std::clamp(v, least, hi); else if (grab_ == 2) hi = std::clamp(v, lo, 127);
    else if (grab_ == 3) { const int m = std::clamp(d, least - l0, 127 - h0); lo = l0 + m; hi = h0 + m; }
    else if (grab_ == 4) s->floatLow = std::clamp(start_.floatLow - d, 0, 12); else s->floatHigh = std::clamp(start_.floatHigh + d, 0, 12);
  }, QString("#layer%1").arg(serial_));
  update();
}
void LayerEditor::keyPressEvent(QKeyEvent* e) {
  const auto rs = rows(); if (rs.empty()) return QWidget::keyPressEvent(e);
  int at = 0; for (size_t i = 0; i < rs.size(); ++i) if (rs[i] == s_.strip()) at = int(i);
  const int dx = (e->key() == Qt::Key_Right) - (e->key() == Qt::Key_Left);
  if (e->key() == Qt::Key_Up || e->key() == Qt::Key_Down) { row_ = std::clamp((row_ < 0 ? at : row_) + (e->key() == Qt::Key_Down ? 1 : -1), 0, int(rs.size()) - 1); start_ = *rs[row_]; update(); return; }
  if (!dx) return QWidget::keyPressEvent(e);
  const std::string id = rs[std::clamp(row_ < 0 ? at : row_, 0, int(rs.size()) - 1)]->uid; const bool high = e->modifiers() & Qt::ShiftModifier;
  s_.edit(tr("Change layer range"), [&] { Strip* s = findStrip(s_.root(), id); int &lo = vel_ ? s->velLow : s->keyLow, &hi = vel_ ? s->velHigh : s->keyHigh; if (high) hi = std::clamp(hi + dx, lo, 127); else lo = std::clamp(lo + dx, vel_ ? 1 : 0, hi); }, "layerkeys:" + q(id));
}

}  // namespace osg::ui
