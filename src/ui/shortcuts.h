// Keyboard shortcuts of the program's actions: named sets, import and export, conflicts.
#pragma once
#include <QAction>
#include <QDialog>
#include <QKeySequence>

class QTreeWidget; class QKeySequenceEdit; class QLabel; class QComboBox; class QPushButton; class QLineEdit;
namespace osg::ui {

// Actions carry objectName = id, property "key" = own shortcut, property "group" = menu name.
class Shortcuts : public QObject {
  Q_OBJECT
 public:
  explicit Shortcuts(QObject* parent) : QObject(parent) {}
  void add(QAction*);
  const QList<QAction*>& actions() const { return actions_; }
  QStringList sets() const;                    // the first is the built-in one
  QString current() const { return set_; }
  void use(const QString& set);                // applies it; unknown name = built-in
  bool assign(QAction*, const QKeySequence&);  // on the built-in set this starts the set "My shortcuts"
  QAction* conflict(const QKeySequence&, const QAction* except) const;
  bool importSet(const QString& file, QString* error);
  bool exportSet(const QString& file) const;
  void remove(const QString& set);
  void duplicate(const QString& name);
  static QKeySequence own(const QAction* a) { return a->property("key").value<QKeySequence>(); }
 private:
  bool apply(const QByteArray& json);
  void store();
  QList<QAction*> actions_; QString set_;
};

class ShortcutsDialog : public QDialog {
  Q_OBJECT
 public:
  ShortcutsDialog(Shortcuts&, QWidget* parent);
  QTreeWidget* tree; QKeySequenceEdit* key; QLabel* note; QPushButton* assign; QComboBox* sets;
 private:
  void fill(); void check();
  Shortcuts& s_; QLineEdit* find_;
};

}  // namespace osg::ui
