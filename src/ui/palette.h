// Under the stage in layout mode: controls to drag in, ready groups, the user's own groups, and the arranging tools.
#pragma once
#include <QWidget>
#include "workspace.h"

class QTabWidget; class QListWidget; class QComboBox; class QHBoxLayout;
namespace osg::ui {

class Palette : public QWidget {
  Q_OBJECT
 public:
  explicit Palette(Session&, QWidget* parent = nullptr);
  bool keepGroup(const QString& name, QString* error);   // the selected controls as an own group
  void addTools(const QList<class QAction*>&);
  QTabWidget* tabs; QComboBox* zoom;
 private:
  QListWidget* page(const QString& title); void put(QListWidget*, const QString& name, std::vector<ScreenControl>); void own();
  Session& s_; QListWidget* own_; QHBoxLayout* bar_; std::vector<std::vector<ScreenControl>> items_;
};
QPixmap controlPicture(const std::vector<ScreenControl>&, QSize);

}  // namespace osg::ui
