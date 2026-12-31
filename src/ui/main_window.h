// The program window: toolbar, menus and shortcuts, and the arrangement of the areas in each mode.
#pragma once
#include <QMainWindow>
#include "plugin_window.h"
#include "session.h"

class QAction;

class QStackedWidget; class QSplitter; class QLabel; class QDoubleSpinBox; class QScrollArea;
class QTabBar;
namespace osg::ui {
class AssignmentTable;
class Workspace; class PatchList; class StripsView; class Inspector; class LayoutInspector; class Palette; class Shortcuts; class ValueControl; class Meter; class TunerWindow; class MidiMonitor;

class MainWindow : public QMainWindow {
  Q_OBJECT
 public:
  enum Mode { LayoutMode, EditMode, PerformMode, FullMode };
  MainWindow(Session&, QWidget* parent = nullptr);
  void setMode(Mode); Mode mode() const { return mode_; }
  QAction* action(const QString& id) const;
  PluginWindow* openPlugin(const QString& strip, int slot);
  void startUp(int choice);                             // the setting "When the program starts"
  void openAsked(const QString& path);                   // by a second start of the program; "" = only come to the front
  bool openConcert(const QString& path);                 // tells the user when it fails
  void offerRecovery(); void newDialog(); void showTuner(bool on);
  Workspace* stage; PatchList* patches; StripsView* strips; Inspector* inspector; LayoutInspector* layoutInspector; Palette* palette; Shortcuts* shortcuts;
 protected:
  bool eventFilter(QObject*, QEvent*) override; void closeEvent(QCloseEvent*) override;
 private:
  void makeActions(); void makeMenus(); QWidget* makeBar(); void arrange(); void refreshBar(); void refreshTitle(); void setHelp(QWidget*);
  bool typeNotes(QKeyEvent*); void endTyping();          // musical typing
  void learn(bool on); void armLearn(); void askMidiFiles();
  void guard(std::function<void()> then);                // offers to save first
  void save(bool as, std::function<void()> then = {}); void saveWhere(const QString& title, const QString& name, const QString& ext, std::function<bool(const QString&, QString*)> write, std::function<void()> then = {});
  QString chooseBundle(const QString& title, const QString& ext); void tell(const QString& title, const QString& text);
  Session& s_; Mode mode_ = EditMode, before_ = EditMode; QString missing_; qint64 missingAt_ = -20000, missingLook_ = 0; uint32_t dropouts_ = 0; qint64 dropoutAt_ = -100000; std::string recordError_; qint64 recordErrorAt_ = -100000; QHash<int, int> typed_; int typeOctave_ = 0, typeVelocity_ = 90; std::string typeTo_; bool sure_ = false, maximized_ = false, clipStrip_ = false;
  QToolButton* leave_ = nullptr;   // on screen in full screen only
  QHash<QString, QAction*> acts_; QWidget* bar_; QScrollArea* scroll_; QTabBar* tabs_; AssignmentTable* table_; QWidget* middle_; QStackedWidget *left_, *bottom_; QSplitter *across_, *down_; QLabel *help_, *alert_, *load_, *now_; QWidget* lamp_; QDoubleSpinBox* tempo_; ValueControl* master_; Meter* meter_;
  QList<QPointer<PluginWindow>> plugins_; TunerWindow* tuner_ = nullptr; MidiMonitor* monitor_ = nullptr;
};

}  // namespace osg::ui
