#include "look.h"
#include "live/live_engine.h"
#include <QMenu>
#include <QMouseEvent>
#include <QSettings>
#include <QStyle>
#include <QWheelEvent>
#include <cmath>
#include <clocale>
#include <functional>
#include "session.h"

namespace osg::ui {
using namespace theme;

void applyLook(QApplication& app) {
  app.setStyle("Fusion"); QLocale::setDefault(QLocale::c()); std::setlocale(LC_NUMERIC, "C");   // Qt takes the system's decimal comma, files and readouts use a point
  QPalette p;
  p.setColor(QPalette::Window, bg); p.setColor(QPalette::Base, stage); p.setColor(QPalette::AlternateBase, panel);
  p.setColor(QPalette::Button, raised); p.setColor(QPalette::Highlight, accent); p.setColor(QPalette::HighlightedText, line);
  for (auto r : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::ToolTipText, QPalette::BrightText}) p.setColor(r, text);
  p.setColor(QPalette::PlaceholderText, dim); p.setColor(QPalette::ToolTipBase, raised); p.setColor(QPalette::Link, accent);
  for (auto r : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) p.setColor(QPalette::Disabled, r, QColor(0x5d, 0x68, 0x61));
  app.setPalette(p);
  auto f = app.font(); f.setPixelSize(12); app.setFont(f);
  const QString arrow = dataDir("look") + "/arrow.png"; { QPixmap m(18, 18); m.fill(Qt::transparent); QPainter a(&m); a.setRenderHint(QPainter::Antialiasing); a.setPen(QPen(dim, 2)); a.drawPolyline(QPolygonF{QPointF(3, 6), QPointF(9, 12), QPointF(15, 6)}); a.end(); m.save(arrow); }   // style sheets only take files
  QString css = R"(
* { outline: none; }
QWidget { color: @text; }
QToolTip { background: @raised; color: @text; border: 1px solid @accent; padding: 3px; }
QMenuBar { background: @bg; } QMenuBar::item { padding: 4px 9px; } QMenuBar::item:selected { background: @raised; }
QMenu { background: @panel; border: 1px solid @line; padding: 3px 0; } QMenu::item { padding: 4px 26px 4px 24px; }
QMenu::item:selected { background: @accent; color: @line; } QMenu::item:disabled { color: #5d6861; }
QMenu::separator { height: 1px; background: @raised; margin: 3px 8px; }
QPushButton, QToolButton { background: @raised; border: 1px solid @line; padding: 3px 8px; min-height: 18px; }
QToolButton { padding: 2px 3px; } QToolButton::menu-indicator { image: none; }
QPushButton:hover, QToolButton:hover { border-color: @dim; }
QPushButton:pressed, QToolButton:pressed { background: @stage; }
QPushButton:checked, QToolButton:checked { background: @stage; border-color: @accent; color: @accent; }
QPushButton:focus, QToolButton:focus, QCheckBox:focus { border: 1px solid @accent; }
QPushButton:disabled, QToolButton:disabled { background: @panel; color: #5d6861; }
QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox, QPlainTextEdit, QKeySequenceEdit { background: @stage; border: 1px solid @raised; padding: 2px 5px; min-height: 18px;
  selection-background-color: @accent; selection-color: @line; }
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus, QPlainTextEdit:focus { border-color: @accent; }
QLineEdit:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled, QComboBox:disabled { color: #5d6861; background: @panel; }
QSpinBox::up-button, QDoubleSpinBox::up-button, QSpinBox::down-button, QDoubleSpinBox::down-button { width: 0; border: none; }
QComboBox::drop-down { width: 16px; border: none; } QComboBox::down-arrow { width: 9px; height: 9px; image: url(@arrow); }
QComboBox QAbstractItemView { background: @panel; border: 1px solid @line; }
QCheckBox { spacing: 6px; border: 1px solid transparent; padding: 1px; }
QCheckBox::indicator { width: 11px; height: 11px; border: 1px solid @dim; background: @stage; } QCheckBox::indicator:checked { background: @accent; border-color: @accent; }
QTabWidget::pane { border: none; border-top: 1px solid @raised; background: @panel; } QTabBar { background: @bg; }
QTabBar::tab { background: @bg; color: @dim; padding: 5px 12px; border: none; border-bottom: 2px solid transparent; }
QTabBar::tab:selected { color: @text; border-bottom: 2px solid @accent; } QTabBar::tab:hover { color: @text; } QTabBar::tab:focus { color: @accent; }
QTreeView, QListView, QTableView, QTreeWidget, QListWidget, QTableWidget { background: @panel; border: none; alternate-background-color: #1f2b28; }
QTreeView::item, QListView::item { padding: 2px; } QTreeView::item:selected, QListView::item:selected, QTableView::item:selected { background: #3a3d2c; color: @text; }
QTreeView:focus, QListView:focus { border: 1px solid @raised; }
QHeaderView::section { background: @bg; color: @dim; border: none; padding: 4px 6px; }
QScrollBar { background: @bg; border: none; } QScrollBar:vertical { width: 9px; } QScrollBar:horizontal { height: 9px; }
QScrollBar::handle { background: #3b4c47; min-width: 24px; min-height: 24px; } QScrollBar::handle:hover { background: @dim; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; } QScrollBar::add-page, QScrollBar::sub-page { background: none; }
QScrollArea, QStackedWidget { border: none; background: transparent; } QSplitter::handle { background: @line; }
QSplitter::handle:horizontal { width: 4px; } QSplitter::handle:vertical { height: 4px; }
QGroupBox { border: 1px solid @raised; margin-top: 9px; padding: 8px 6px 4px 6px; } QGroupBox::title { subcontrol-origin: margin; left: 7px; color: @accent; }
QLabel[role="head"] { color: @accent; font-weight: 600; } QLabel[role="dim"] { color: @dim; } QLabel[role="warn"] { color: @warn; }
#bar { background: @panel; border-bottom: 1px solid @line; } #help { background: @bg; color: @dim; border-top: 1px solid @raised; padding: 3px 8px; }
#panel { background: @panel; }
)";
  for (auto [n, c] : {std::pair{"@text", text}, {"@raised", raised}, {"@accent", accent}, {"@line", line}, {"@bg", bg}, {"@panel", panel}, {"@stage", stage},
                      {"@dim", dim}, {"@warn", warn}})
    css.replace(n, c.name());
  css.replace("@arrow", "\"" + arrow + "\"");
  app.setStyleSheet(css);
}

QColor swatch(int i) {
  static const QColor c[kSwatches] = {{0x8b, 0x95, 0x8c}, {0xd2, 0xa2, 0x4c}, {0x79, 0xb8, 0x9a}, {0x6d, 0x93, 0xb8}, {0xd8, 0x6a, 0x4a}, {0xb9, 0x87, 0xb0},
                                      {0xa9, 0xb8, 0x5a}, {0x5f, 0xb3, 0xb3}, {0xd9, 0x8c, 0x7a}, {0x8a, 0x82, 0xc4}, {0xc9, 0xbf, 0xa0}, {0x5f, 0x7a, 0x6a}};
  return c[i < 0 ? 0 : i % kSwatches];
}
QStringList swatchNames() {
  return {QObject::tr("Neutral"), QObject::tr("Brass"), QObject::tr("Moss"), QObject::tr("Slate blue"), QObject::tr("Rust"), QObject::tr("Heather"), QObject::tr("Lichen"),
          QObject::tr("Teal"), QObject::tr("Clay"), QObject::tr("Iris"), QObject::tr("Sand"), QObject::tr("Pine")};
}

// 16 x 16 line figures: M x y, L x y, O cx cy r (circle), R x y w h, F (fill what follows)
static const QHash<QString, const char*>& shapes() {
  static const QHash<QString, const char*> s{
      {"keys", "R 1 3 14 10 M 5.5 8 L 5.5 13 M 10.5 8 L 10.5 13 F R 4 3 3 5 R 9 3 3 5"},
      {"organ", "M 2 13 L 14 13 M 3 13 L 3 6 M 5.5 13 L 5.5 3 M 8 13 L 8 5 M 10.5 13 L 10.5 3 M 13 13 L 13 7"},
      {"synth", "R 1 2 14 12 O 4.5 5.5 1.5 O 8.5 5.5 1.5 O 12 5.5 1.2 M 1 9 L 15 9 M 5 9 L 5 14 M 8 9 L 8 14 M 11 9 L 11 14"},
      {"guitar", "O 5 11 3.5 O 5 11 1 M 7.5 8.5 L 14 2 M 12 2 L 14 4"},
      {"bass", "O 4.5 11.5 3 M 6.5 9.5 L 14 2 M 11.5 2.5 L 13.5 4.5 M 10 4 L 12 6"},
      {"voice", "O 8 5 3 M 8 8 L 8 14 M 5 14 L 11 14 M 5.5 4 L 10.5 4 M 5.5 6 L 10.5 6"},
      {"drums", "R 2 6 12 7 M 2 9 L 14 9 M 3 1 L 8 5 M 13 1 L 8 5"},
      {"strings", "M 3 14 L 13 2 M 5 3 L 13 11 M 3 5 L 11 13"},
      {"brass", "M 1 8 L 10 8 L 15 3 L 15 13 L 10 8 M 4 8 L 4 12 M 6.5 8 L 6.5 12"},
      {"bell", "M 3 12 L 13 12 L 11 9 L 11 5 L 8 2 L 5 5 L 5 9 L 3 12 M 7 14 L 9 14"},
      {"wave", "M 1 8 L 3 4 L 5 12 L 7 2 L 9 14 L 11 5 L 13 10 L 15 8"},
      {"speaker", "R 3 1 10 14 O 8 10 3 O 8 4 1.2"},
      {"plug", "M 5 1 L 5 5 M 11 1 L 11 5 R 3 5 10 5 M 8 10 L 8 15"},
      {"click", "M 4 14 L 12 14 L 9.5 2 L 6.5 2 L 4 14 M 8 11 L 13 4"},
      {"folder", "M 1 13 L 1 3 L 6 3 L 8 5 L 15 5 L 15 13 L 1 13"},
      {"patch", "R 3 2 10 12 M 5 5 L 11 5 M 5 8 L 11 8 M 5 11 L 9 11"},
      {"stage", "M 1 4 L 15 4 M 3 4 L 1 13 L 15 13 L 13 4 M 8 4 L 8 1"},
      {"layout", "R 1 2 14 12 R 3.5 4.5 4 3 R 9.5 4.5 3 7 R 3.5 9.5 4 2"},
      {"edit", "M 3 13 L 4 10 L 11 3 L 13 5 L 6 12 L 3 13 M 9 13 L 14 13"},
      {"perform", "R 1 3 14 9 M 5 15 L 11 15 M 8 12 L 8 15"},
      {"full", "M 1 5 L 1 1 L 5 1 M 11 1 L 15 1 L 15 5 M 15 11 L 15 15 L 11 15 M 5 15 L 1 15 L 1 11"},
      {"play", "F M 4 2 L 13 8 L 4 14 L 4 2"}, {"stop", "F R 3 3 10 10"}, {"record", "F O 8 8 5"},
      {"tap", "O 8 12 2 M 3 12 L 1.5 12 M 14.5 12 L 13 12 M 8 2 L 8 8 M 5.5 5.5 L 8 8 L 10.5 5.5"},
      {"metro", "M 3 14 L 13 14 L 10 2 L 6 2 L 3 14 M 8 11 L 12 3 M 4 11 L 12 11"},
      {"tuner", "M 1 12 L 3 6 L 8 3 L 13 6 L 15 12 M 8 13 L 10 6 O 8 13 1"},
      {"panic", "M 5 1 L 11 1 L 15 5 L 15 11 L 11 15 L 5 15 L 1 11 L 1 5 L 5 1 M 8 4 L 8 9 F O 8 12 1"},
      {"mute", "M 1 6 L 4 6 L 8 2 L 8 14 L 4 10 L 1 10 L 1 6 M 11 6 L 15 10 M 15 6 L 11 10"},
      {"plus", "M 8 3 L 8 13 M 3 8 L 13 8"}, {"minus", "M 3 8 L 13 8"}, {"search", "O 7 7 4.5 M 10.5 10.5 L 14.5 14.5"},
      {"flow", "R 1 2 4 4 R 11 2 4 4 R 6 10 4 4 M 5 4 L 11 4 M 13 6 L 13 12 L 10 12 M 3 6 L 3 12 L 6 12"},
      {"tall", "M 4 2 L 4 14 M 8 2 L 8 14 M 12 2 L 12 14 M 2 5 L 6 5 M 6 10 L 10 10 M 10 7 L 14 7"},
      {"learn", "O 8 8 6 O 8 8 2.5 M 8 0 L 8 4 M 8 12 L 8 16 M 0 8 L 4 8 M 12 8 L 16 8"},
      {"sounds", "M 2 14 L 2 2 M 5 14 L 5 2 M 8 14 L 8 2 M 11 3 L 14 13"},
      {"al", "M 2 1 L 2 15 R 4 3 9 3 R 4 9 5 3"}, {"ac", "M 8 1 L 8 15 R 3 3 10 3 R 5 9 6 3"}, {"ar", "M 14 1 L 14 15 R 3 3 9 3 R 7 9 5 3"},
      {"at", "M 1 2 L 15 2 R 3 4 3 9 R 9 4 3 5"}, {"am", "M 1 8 L 15 8 R 3 3 3 10 R 9 5 3 6"}, {"ab", "M 1 14 L 15 14 R 3 3 3 9 R 9 7 3 5"},
      {"dh", "M 1 1 L 1 15 M 15 1 L 15 15 R 6 4 4 8"}, {"dv", "M 1 1 L 15 1 M 1 15 L 15 15 R 4 6 8 4"},
      {"lift", "R 5 2 6 5 M 1 14 L 15 14 M 8 14 L 8 9 M 6 11 L 8 9 L 10 11"}, {"stamp", "R 5 9 6 5 M 8 1 L 8 7 M 6 5 L 8 7 L 10 5"},
      {"group", "R 1 1 14 14 R 4 4 4 4 R 8 8 4 4"}, {"copy", "R 2 2 8 9 R 6 5 8 9"}, {"trash", "M 2 4 L 14 4 M 4 4 L 5 14 L 11 14 L 12 4 M 6 4 L 6 2 L 10 2 L 10 4"},
      {"aspect", "R 1 4 14 8 M 4 10 L 12 6"}, {"color", "R 2 2 12 12 F R 5 5 6 6"}};
  return s;
}

QStringList stripIcons() { return {"keys", "organ", "synth", "guitar", "bass", "voice", "drums", "strings", "brass", "bell", "wave", "speaker", "plug", "click"}; }

void drawIcon(QPainter& p, const QString& name, const QRectF& r, const QColor& c) {
  const char* d = shapes().value(name, shapes()["patch"]);
  p.save();
  p.setRenderHint(QPainter::Antialiasing);
  const double k = std::min(r.width(), r.height()) / 16;
  p.translate(r.center() - QPointF(8, 8) * k); p.scale(k, k);
  p.setPen(QPen(c, 1.3, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin)); p.setBrush(Qt::NoBrush);
  const auto t = QString::fromLatin1(d).split(' ');
  auto n = [&](int i) { return t[i].toDouble(); };
  QPainterPath path; bool fill = false;
  auto flush = [&] { if (fill) p.setBrush(c); p.drawPath(path); path = {}; };
  for (int i = 0; i < t.size();) {
    const QChar k0 = t[i][0];
    if (k0 == 'M') { path.moveTo(n(i + 1), n(i + 2)); i += 3; }
    else if (k0 == 'L') { path.lineTo(n(i + 1), n(i + 2)); i += 3; }
    else if (k0 == 'O') { path.addEllipse(QPointF(n(i + 1), n(i + 2)), n(i + 3), n(i + 3)); i += 4; }
    else if (k0 == 'R') { path.addRect(n(i + 1), n(i + 2), n(i + 3), n(i + 4)); i += 5; }
    else { flush(); fill = true; ++i; }
  }
  flush();
  p.restore();
}

QIcon icon(const QString& name, const QColor& c, const QColor& onColor) {
  QIcon out;
  auto pix = [&](const QColor& col) { QPixmap m(36, 36); m.fill(Qt::transparent); QPainter p(&m); drawIcon(p, name, QRectF(2, 2, 32, 32), col); p.end(); m.setDevicePixelRatio(2); return m; };
  out.addPixmap(pix(c)); out.addPixmap(pix(onColor), QIcon::Normal, QIcon::On); out.addPixmap(pix(QColor(0x4a, 0x55, 0x50)), QIcon::Disabled);
  return out;
}

Counting& counting() { static Counting c{QSettings().value("midi/middleC", 3).toInt() == 4 ? 4 : 3, QSettings().value("midi/programs", 1).toInt() == 0 ? 0 : 1}; return c; }
QString noteName(int n) {
  static const char* k[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  return n < 0 ? QString("-") : QString(k[n % 12]) + QString::number(n / 12 - 5 + counting().middleC);
}
QString dbText(float g) { return g < 1e-4f ? QString("-inf") : QString::number(std::round(200 * std::log10(g)) / 10 + 0.0, 'f', 1); }

ValueControl::ValueControl(Style s, const QString& name, float reset, QWidget* parent) : QAbstractSlider(parent), style_(s), reset_(reset) {
  setRange(0, 10000); setSingleStep(100); setPageStep(500);
  setOrientation(s == FaderH ? Qt::Horizontal : Qt::Vertical);
  setFocusPolicy(Qt::TabFocus); setAccessibleName(name); setToolTip(name);
  setSizePolicy(s == FaderH ? QSizePolicy::Expanding : QSizePolicy::Fixed, s == FaderV ? QSizePolicy::Expanding : QSizePolicy::Fixed);
  connect(this, &QAbstractSlider::valueChanged, this, [this](int v) { emit moved(v / 10000.f); });
}
void ValueControl::show01(float v) { if (isSliderDown()) return; const QSignalBlocker b(this); setValue(std::lround(v * 10000)); update(); }
QSize ValueControl::sizeHint() const { return style_ == FaderV ? QSize(34, 120) : style_ == FaderH ? QSize(110, 22) : QSize(38, 38); }
void ValueControl::mousePressEvent(QMouseEvent* e) {
  if (e->button() != Qt::LeftButton) return;
  if (e->modifiers() & Qt::AltModifier) { setValue(std::lround(reset_ * 10000)); return; }
  setSliderDown(true); press_ = e->position(); start_ = value();
}
void ValueControl::mouseMoveEvent(QMouseEvent* e) {
  if (!isSliderDown()) return;
  const auto d = e->position() - press_;
  const double len = style_ == FaderV ? height() - 24 : style_ == FaderH ? width() - 14 : 130;
  setValue(std::lround(start_ + (style_ == FaderH ? d.x() : -d.y()) / std::max(20., len) * 10000 * (e->modifiers() & Qt::ShiftModifier ? 0.15 : 1)));
}
void ValueControl::mouseDoubleClickEvent(QMouseEvent*) { setValue(std::lround(reset_ * 10000)); }
void ValueControl::wheelEvent(QWheelEvent* e) { setValue(value() + e->angleDelta().y() * (e->modifiers() & Qt::ShiftModifier ? 0.1 : 0.8)); e->accept(); }
void ValueControl::paintEvent(QPaintEvent*) {
  QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
  const float v = value01(); const QColor c = isEnabled() ? accent : dim, edge = hasFocus() ? accent : dim;
  if (style_ == FaderV) {
    const double top = 12, h = height() - 24, y = top + h * (1 - v), x = width() / 2.;
    p.setPen(QPen(raised, 3)); p.drawLine(QPointF(x, top), QPointF(x, top + h));
    p.setPen(QPen(c, 3)); p.drawLine(QPointF(x, y), QPointF(x, top + h));
    p.setPen(QPen(QColor(0x3b, 0x4c, 0x47), 1)); for (float g : {2.f, 1.f, 0.5f, 0.1f, 0.01f}) { const double t = top + h * (1 - gainToPos(g)); p.drawLine(QPointF(x + 8, t), QPointF(x + 13, t)); }
    p.setPen(QPen(hasFocus() ? accent : text, 1.4)); p.setBrush(raised); p.drawRect(QRectF(x - 10, y - 6, 20, 12)); p.drawLine(QPointF(x - 6, y), QPointF(x + 6, y));
  } else if (style_ == FaderH) {
    const double w = width() - 14, x = 7 + w * v, y = height() / 2.;
    p.setPen(QPen(raised, 3)); p.drawLine(QPointF(7, y), QPointF(7 + w, y)); p.setPen(QPen(c, 3)); p.drawLine(QPointF(7, y), QPointF(x, y));
    p.setPen(QPen(hasFocus() ? accent : text, 1.4)); p.setBrush(raised); p.drawRect(QRectF(x - 5, y - 8, 10, 16)); p.drawLine(QPointF(x, y - 4), QPointF(x, y + 4));
  } else {
    const double s = std::min(width(), height()) - 6; const QRectF r((width() - s) / 2, (height() - s) / 2, s, s);
    p.setPen(QPen(raised, 3, Qt::SolidLine, Qt::FlatCap)); p.drawArc(r, -45 * 16, 270 * 16);
    p.setPen(QPen(c, 3, Qt::SolidLine, Qt::FlatCap));
    if (style_ == Centre) p.drawArc(r, 90 * 16, -int((v - 0.5) * 270 * 16)); else p.drawArc(r, 225 * 16, -int(v * 270 * 16));
    if (!text_.isEmpty()) { auto f = font(); f.setPixelSize(9); p.setFont(f); p.setPen(text); p.drawText(r, Qt::AlignCenter, text_); }
    else { const double a = (225 - v * 270) * M_PI / 180; const QPointF u(std::cos(a), -std::sin(a)); p.setPen(QPen(edge == accent ? accent : text, 1.6)); p.drawLine(r.center() + u * s * 0.12, r.center() + u * s * 0.36); }
  }
}

Meter::Meter(bool h, QWidget* parent) : QWidget(parent), h_(h) { h ? setFixedHeight(10) : setFixedWidth(12); setAccessibleName(tr("Level meter")); }
void Meter::set(float l, float r) {
  bool dirty = false; const float in[2] = {gainToPos(l), gainToPos(r)};
  for (int i = 0; i < 2; ++i) {
    const float v = std::max(in[i], v_[i] - 0.03f), h = std::max(v, hold_[i] - 0.006f);
    dirty |= v != v_[i] || h != hold_[i]; v_[i] = v; hold_[i] = h;
  }
  if (dirty) update();
}
void paintMeter(QPainter& p, const QRectF& r, bool h, float v, float hold) {
  p.fillRect(r, stage);
  auto part = [&](float a, float b, const QColor& c) {
    b = std::min(b, v); if (b <= a) return;
    p.fillRect(h ? QRectF(r.left() + a * r.width(), r.top(), (b - a) * r.width(), r.height()) : QRectF(r.left(), r.bottom() - b * r.height(), r.width(), (b - a) * r.height()), c);
  };
  part(0, 0.7f, on); part(0.7f, 0.8f, accent); part(0.8f, 1, warn);
  if (hold > 0.02f) { const double t = 1.5; p.fillRect(h ? QRectF(r.left() + hold * r.width() - t, r.top(), t, r.height()) : QRectF(r.left(), r.bottom() - hold * r.height(), r.width(), t), hold > 0.8f ? warn : text); }
}
void Meter::paintEvent(QPaintEvent*) {
  QPainter p(this);
  for (int i = 0; i < 2; ++i) paintMeter(p, h_ ? QRectF(0, i * (height() / 2.), width(), height() / 2. - 1) : QRectF(i * (width() / 2.), 0, width() / 2. - 1, height()), h_, v_[i], hold_[i]);
}

QToolButton* toolButton(const QString& ic, const QString& name, const QString& help, bool checkable, QWidget* parent) {
  auto* b = new QToolButton(parent);
  b->setIcon(icon(ic)); b->setIconSize({18, 18}); b->setCheckable(checkable); b->setAccessibleName(name); b->setToolTip(name); b->setWhatsThis(help); b->setFocusPolicy(Qt::TabFocus);
  return b;
}
static QPixmap chip(int c) { QPixmap m(28, 14); m.fill(swatch(c)); return m; }
QToolButton* colorButton(int color, const QString& name, std::function<void(int)> picked, QWidget* parent) {
  auto* b = toolButton("color", name, QObject::tr("Pick one of the twelve stage colours."), false, parent);
  b->setIcon(chip(color)); b->setIconSize({28, 14}); b->setPopupMode(QToolButton::InstantPopup);
  auto* m = new QMenu(b); const auto names = swatchNames();
  for (int i = 0; i < kSwatches; ++i) QObject::connect(m->addAction(chip(i), names[i]), &QAction::triggered, b, [=] { b->setIcon(chip(i)); picked(i); });
  b->setMenu(m); return b;
}
QToolButton* iconButton(const QString& now, const QString& name, std::function<void(QString)> picked, QWidget* parent) {
  auto* b = toolButton(now.isEmpty() ? "patch" : now, name, QObject::tr("Pick the figure shown with the name."), false, parent);
  b->setPopupMode(QToolButton::InstantPopup); auto* m = new QMenu(b);
  for (auto& n : stripIcons()) QObject::connect(m->addAction(icon(n), n), &QAction::triggered, b, [=] { b->setIcon(icon(n)); picked(n); });
  b->setMenu(m); return b;
}

static int whites(int from, int to) { int n = 0; for (int i = from; i < to; ++i) n += !Keys::black(i); return n; }
QRectF Keys::rect(int note) const {
  const double w = area.width() / std::max(1, whites(low, low + count));
  const double x = area.left() + w * whites(low, note);
  return black(note) ? QRectF(x - w * 0.3, area.top(), w * 0.6, area.height() * 0.62) : QRectF(x, area.top(), w, area.height());
}
int Keys::at(const QPointF& p) const {
  if (!area.contains(p)) return -1;
  for (bool b : {true, false}) for (int i = low; i < low + count; ++i) if (black(i) == b && rect(i).contains(p)) return i;
  return -1;
}
void Keys::paint(QPainter& p, const std::vector<int>& held) const {
  auto isHeld = [&](int n) { return std::find(held.begin(), held.end(), n) != held.end(); };
  p.save(); p.setClipRect(area.adjusted(-1, -1, 1, 1), Qt::IntersectClip);
  for (int i = low; i < low + count; ++i) if (!black(i)) { const auto r = rect(i); p.fillRect(r, isHeld(i) ? accent : QColor(0xd9, 0xd3, 0xc3)); p.fillRect(QRectF(r.right() - 1, r.top(), 1, r.height()), line); }
  for (int i = low; i < low + count; ++i) if (black(i)) { p.fillRect(rect(i), isHeld(i) ? accent : line); }
  p.restore();
}

}  // namespace osg::ui
