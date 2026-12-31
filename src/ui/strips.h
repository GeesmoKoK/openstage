// Channel strips of the selected patch, its set and the concert.
#pragma once
#include <QDialog>
#include <QMenu>
#include <QTimer>
#include <QWidget>
#include "look.h"
#include "session.h"

class QScrollArea; class QComboBox; class QSpinBox; class QHBoxLayout; class QLabel;
namespace osg::ui {

// One plug-in place: click opens the window, the left tab bypasses, the arrow or an empty place opens the menu; drag moves, Ctrl+drag copies.
class SlotButton : public QAbstractButton {
  Q_OBJECT
 public:
  SlotButton(Session&, std::string strip, int slot, const QString& role, QWidget* parent);
  const std::string strip; const int slot;     // as in Mapping; one past the end = empty place
  void fillMenu(QMenu&);
  void choose(const std::string& id, const QString& name);
  void bypass(); void clear(); void copy(); void paste(); void move(int by);
 signals:
  void openWindow(const QString& strip, int slot);
 protected:
  void paintEvent(QPaintEvent*) override;
  void mousePressEvent(QMouseEvent*) override;
  void mouseMoveEvent(QMouseEvent*) override;
  void mouseReleaseEvent(QMouseEvent*) override;
  void contextMenuEvent(QContextMenuEvent*) override;
  void keyPressEvent(QKeyEvent*) override;
  void dragEnterEvent(QDragEnterEvent*) override; void dropEvent(QDropEvent*) override;
  QSize sizeHint() const override { return {84, 20}; }
 private:
  void popup();
  Session& s_; QPoint press_;
};
// What foreign plug-ins can be replaced with here; "" when nothing comes close.
std::string substituteFor(const Slot&, bool instrument);
QString processorName(const std::string& id);
bool isMidiFx(const std::string& category);

void addReturns(Session&, Node&);   // the same for all strips of a node that has just arrived
void addReturn(Session&, const std::string& strip, int bus);   // inside an edit: a bus return in the concert, unless the strip already has one within reach

class StripsView : public QWidget {
  Q_OBJECT
 public:
  explicit StripsView(Session&, QWidget* parent = nullptr);
  void rebuild();
  void setLong(bool on) { long_ = on; rebuild(); }
  void setFlow(bool on) { flow_ = on; rebuild(); }
  bool flow() const { return flow_; }
  void addStrips(StripType, int count, bool alias = false);
  void addPlaybacks(const QStringList& files);      // one strip for each
  void openAddDialog();
  void removeSelected(); void duplicateSelected(); void copySelected(); void paste(bool alias = false);
  void moveStrip(const std::string& uid, const std::string& before);
  QWidget* column(const std::string& uid) const;
  void stepStrip(int by);                            // selects the one beside it, in the order shown
 signals:
  void openWindow(const QString& strip, int slot);
 protected:
  void dragEnterEvent(QDragEnterEvent*) override; void dropEvent(QDropEvent*) override;
 private:
  QWidget* makeColumn(Node&, Strip&);
  void refresh(); void meters(); void soloMarks();
  Session& s_; QScrollArea* area_; bool long_ = false, flow_ = false; QTimer later_; std::string shown_;
  struct Live { std::string uid; ValueControl *fader, *pan; Meter* meter; bool silenced; QToolButton *mute, *solo, *top; QLabel* db; QAbstractButton* name; };
  std::vector<Live> live_; std::map<std::string, float> tops_; bool blink_ = false;
};

}  // namespace osg::ui
