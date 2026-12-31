// Shared look: style sheet, colours, line icons and the few widgets drawn by hand.
#pragma once
#include <QAbstractSlider>
#include <QApplication>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QToolButton>
#include <functional>
#include "theme.h"

namespace osg::ui {

void applyLook(QApplication&);
inline constexpr int kSwatches = 12;
QColor swatch(int index);                 // colours of strips, patches and controls; 0 = neutral
QStringList swatchNames();
QStringList stripIcons();                 // names a strip or patch can use
void drawIcon(QPainter&, const QString& name, const QRectF&, const QColor&);
QIcon icon(const QString& name, const QColor& = theme::text, const QColor& on = theme::accent);
struct Counting { int middleC = 3, programs = 1; };   // how note 60 and the first program are written
Counting& counting();                     // from the settings
QString noteName(int note);               // C3 = 60, or C4
QString dbText(float gain);

// A knob or fader as a line figure. Drag, wheel, arrows; Shift = fine; Alt+click or double click = reset.
class ValueControl : public QAbstractSlider {
  Q_OBJECT
 public:
  enum Style { Knob, Centre, FaderV, FaderH };
  ValueControl(Style, const QString& name, float reset, QWidget* parent = nullptr);
  void show01(float v);                   // from the model: no signal
  float value01() const { return value() / 10000.f; }
  void setText(const QString& t) { if (text_ != t) { text_ = t; update(); } }
  QSize sizeHint() const override;
 signals:
  void moved(float v);
 protected:
  void paintEvent(QPaintEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void mouseReleaseEvent(QMouseEvent*) override { setSliderDown(false); }
  void mouseDoubleClickEvent(QMouseEvent*) override;
  void wheelEvent(QWheelEvent*) override;
 private:
  Style style_; float reset_, start_ = 0; QPointF press_; QString text_;
};

class Meter : public QWidget {
  Q_OBJECT
 public:
  explicit Meter(bool horizontal = false, QWidget* parent = nullptr);
  void set(float l, float r);             // linear peaks; falls by itself
 protected:
  void paintEvent(QPaintEvent*) override;
 private:
  bool h_; float v_[2] = {}, hold_[2] = {};
};
void paintMeter(QPainter&, const QRectF&, bool horizontal, float peakPos, float holdPos);

QToolButton* toolButton(const QString& icon, const QString& name, const QString& help, bool checkable = false, QWidget* parent = nullptr);
QToolButton* colorButton(int color, const QString& name, std::function<void(int)> picked, QWidget* parent = nullptr);
QToolButton* iconButton(const QString& now, const QString& name, std::function<void(QString)> picked, QWidget* parent = nullptr);

// Piano geometry shared by the screen keyboard and the layer editor.
struct Keys {
  QRectF area; int low = 21, count = 88;
  static bool black(int note) { return (0x54a >> (note % 12)) & 1; }
  QRectF rect(int note) const;
  int at(const QPointF&) const;           // -1 = outside
  void paint(QPainter&, const std::vector<int>& held) const;
};

}  // namespace osg::ui
