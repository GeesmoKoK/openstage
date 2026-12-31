// The stage: shows the layout, plays it with the mouse and, in layout mode, edits it.
#pragma once
#include <QMimeData>
#include <QWidget>
#include "controls.h"

namespace osg::ui {

class Workspace : public QWidget {
  Q_OBJECT
 public:
  enum Mode { LayoutMode, EditMode, PerformMode };
  explicit Workspace(Session&, QWidget* parent = nullptr);
  void setMode(Mode m) { mode_ = m; drag_ = None; setAcceptDrops(m == LayoutMode); update(); }
  void setLearning(bool on) { learning_ = on; update(); }
  bool learning() const { return learning_; }
  QRectF toScreen(const QRectF& layoutRect) const;
  QPointF toLayout(const QPointF&) const;
  QRectF screenRect(const QString& control) const;     // tests, tool tips
  QString controlAt(const QPointF& layoutPos) const;
  ControlView view(const ScreenControl&) const;
  std::vector<std::string> pdfs() const;
  void turnPages(int by, float to);                    // by pages, or with 0 to a place from 0 to 1
  static QMimeData* mimeFor(const std::vector<ScreenControl>&);
  QSize sizeHint() const override { return {800, 500}; }
 signals:
  void menuWanted(const QPoint& global);
 protected:
  void paintEvent(QPaintEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void mouseReleaseEvent(QMouseEvent*) override;
  void wheelEvent(QWheelEvent*) override;
  void contextMenuEvent(QContextMenuEvent*) override;
  void keyPressEvent(QKeyEvent*) override;
  void dragEnterEvent(QDragEnterEvent*) override;
  void dropEvent(QDropEvent*) override;
 private:
  enum Drag { None, Play, Move, Resize, Band };
  double scale() const;
  void tick();
  void playPress(const ScreenControl&, QPointF, Qt::KeyboardModifiers);
  void playMove(const ScreenControl&, QPointF, Qt::KeyboardModifiers);
  void note(const std::string& keyboard, int n, int velocity);
  void select(const QString& hit, bool add);
  QRectF selectionRect() const;
  int handleAt(QPointF layoutPos) const;               // 0..7 clockwise from the top left, -1 none
  Session& s_;
  Mode mode_ = EditMode;
  Drag drag_ = None;
  bool learning_ = false;
  QString active_, late_, alone_; int handle_ = -1, note_ = -1, serial_ = 0; float startValue_ = 0;
  QPointF start_, band_; QRectF startRect_; std::map<std::string, QRectF> startRects_;
  std::vector<QLineF> guides_;
  struct Seen { float value = -1; QString text; std::vector<int> held; float peak[2] = {}, hold[2] = {}; double pos = -1; int row = -1; };
  mutable std::map<std::string, Seen> seen_;
};

// Layout commands on the selected controls.
namespace layout {
inline constexpr const char* kMime = "application/x-openstage-controls";
void add(Session&, std::vector<ScreenControl>, QPointF centre);
void align(Session&, const QString& how);              // al ac ar at am ab dh dv
void group(Session&); void ungroup(Session&);
void duplicate(Session& s, float shift = 30); void remove(Session&);
void lift(Session&); void stamp(Session&); bool canStamp();   // settings without place and name
void aspect(Session&, float width, float height);
bool importFile(Session&, const QString& path, QString* error, int* lost = nullptr);   // lost: mapped controls that have no place in it
void copy(Session&); void paste(Session&);
std::vector<std::vector<ScreenControl>> readyGroups(QStringList* names);
}  // namespace layout

}  // namespace osg::ui
