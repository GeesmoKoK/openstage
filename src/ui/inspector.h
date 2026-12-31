// Property pages: the edit-mode inspector (concert, set, patch, strip, control) and the layout-mode one.
#pragma once
#include <QScrollArea>
#include <QTimer>
#include <QWidget>
#include "session.h"

class QTabWidget; class QVBoxLayout; class QHBoxLayout; class QLabel;
class QPushButton;
namespace osg::ui {
class LibraryView; class MappingPanel;

class Inspector : public QWidget {
  Q_OBJECT
 public:
  explicit Inspector(Session&, QWidget* parent = nullptr);
  void rebuild();                        // also runs by itself after a change
  void openTab(const QString& title);
  LibraryView* library; MappingPanel* mapping; QTabWidget* tabs;
 private:
  void nodePages(); void stripPages(); void controlPages(); void learnKey(QPushButton*, bool high);
  QWidget* columns(const QString& tab, QHBoxLayout*& into);
  void transformPage();
  Session& s_; QTimer later_; QLabel* title_; QString built_;
};

class LayoutInspector : public QScrollArea {
  Q_OBJECT
 public:
  explicit LayoutInspector(Session&, QWidget* parent = nullptr);
  void rebuild();
 signals:
  void learnClicked();
 private:
  Session& s_; QTimer later_;
};

}  // namespace osg::ui
