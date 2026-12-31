// Graph editor for curves and the layer editor (key and velocity ranges of a patch's strips).
#pragma once
#include <QDialog>
#include <QWidget>
#include "look.h"
#include "session.h"

namespace osg::ui {

class CurveEdit : public QWidget {       // drag points; double click adds or removes one; Delete removes the selected one
  Q_OBJECT
 public:
  explicit CurveEdit(QWidget* parent = nullptr);
  void set(const Curve& c) { c_ = c; at_ = -1; update(); }
  const Curve& curve() const { return c_; }
  QPointF pointAt(float x, float y) const;
  QSize sizeHint() const override { return {260, 240}; }
 int at() const { return at_; }
  void put(int i, float x, float y);                  // between its neighbours; the ends keep their input
  int unit = 127;                                     // how values are written: 0 to 127, or percent
 signals:
  void edited(const osg::Curve&); void picked();
 protected:
  void paintEvent(QPaintEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void mouseDoubleClickEvent(QMouseEvent*) override;
  void keyPressEvent(QKeyEvent*) override;
 private:
  QRectF box() const { return QRectF(rect()).adjusted(10, 10, -10, -10); }
  int hit(QPointF) const; void full();
  Curve c_; int at_ = -1;
};
// Non-modal window with shapes; every change is passed on at once.
QDialog* openCurve(QWidget* parent, const QString& title, const Curve&, std::function<void(const Curve&)>, int unit = 127);
QWidget* curveButton(const QString& name, std::function<Curve()> get, std::function<void(const Curve&)> set, QWidget* parent, int unit = 127);

class LayerEditor : public QWidget {
  Q_OBJECT
 public:
  explicit LayerEditor(Session&, QWidget* parent = nullptr);
  void setVelocity(bool v) { vel_ = v; update(); }
  QRectF barRect(int row) const;         // tests
  QSize sizeHint() const override;
 protected:
  void paintEvent(QPaintEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void mouseReleaseEvent(QMouseEvent*) override { grab_ = 0; }
  void keyPressEvent(QKeyEvent*) override;
 private:
  std::vector<Strip*> rows() const;
  Keys keys() const; double xOf(double v) const; int valueAt(double x) const;
  Session& s_; bool vel_ = false; int row_ = -1, grab_ = 0, from_ = 0, serial_ = 0; Strip start_;   // grab: 1 low end, 2 high end, 3 whole, 4 low split, 5 high split
};

}  // namespace osg::ui
