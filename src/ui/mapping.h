// What a screen control does: the list of its mappings at a level, and the browser of everything that can be mapped.
#pragma once
#include <QCheckBox>
#include <QLabel>
#include <QWidget>
#include "session.h"

class QTreeWidget; class QTreeWidgetItem; class QLineEdit; class QPushButton; class QListWidget; class QFormLayout;
namespace osg::ui {

class MappingBrowser : public QWidget {
  Q_OBJECT
 public:
  explicit MappingBrowser(Session&, QWidget* parent = nullptr);
  void fill();
  QTreeWidget* tree; QLineEdit* find;
 signals:
  void picked(const osg::Mapping&);
 private:
  void filter();
  Session& s_; QString shown_;
};

class MappingPanel : public QWidget {
  Q_OBJECT
 public:
  MappingPanel(Session&, QWidget* parent = nullptr);
  void show(const QString& control);
  void assign(const Mapping&);           // to the selected row, or as a new one
  void setLearning(bool);                // the next parameter the user touches is assigned
  bool learning() const;
  QListWidget* list; QCheckBox* own; QPushButton* learn; MappingBrowser* browser;
 private:
  void fillList(); void fillForm();
  std::vector<Mapping>* edited();        // entry of the shown level, null when inherited
  void change(const QString& name, std::function<void(Mapping&)>, bool continuous = false);
  Session& s_; QString control_; QWidget* form_ = nullptr; QWidget* formBox_; QLabel* level_;
};

}  // namespace osg::ui
