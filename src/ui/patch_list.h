// The concert as a tree: sets and patches, with drag and drop, colours, program numbers and search.
#pragma once
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QTimer>
#include <functional>
#include <QTreeWidget>
#include "session.h"

class QLineEdit; class QMenu;
namespace osg::ui {

class PatchTree : public QTreeWidget {
  Q_OBJECT
 public:
  using QTreeWidget::QTreeWidget;
 signals:
  void moved(const QStringList& ids, const QString& target, int where, bool copy);   // where: -1 before, 0 into, 1 after
 protected:
  void dropEvent(QDropEvent*) override;
  void keyPressEvent(QKeyEvent* e) override { if (!number || !number(e->text())) QTreeWidget::keyPressEvent(e); }
 public:
  std::function<bool(const QString&)> number;
};

const Node* sameProgram(Node& root, const Node&);      // another patch with the same program number and bank
class PatchList : public QWidget {
  Q_OBJECT
 public:
  explicit PatchList(Session&, QWidget* parent = nullptr);
  PatchTree* tree; QLineEdit* find;
  void walkTo(const std::string& id);
  void rebuild(); QStringList selected() const; void fillMenu(QMenu&);
  void addPatch(); void addSet(); void setFromSelection(); void copy(); void paste(); void duplicate(); void remove(); void rename(); void setSkip(bool); void setColor(int); void clearProgram();
  void sortPrograms();                    // numbers follow the list order
  void moveTo(const QStringList& ids, const QString& target, int where); void repeatMove();
  void combine();                         // one new patch with the strips of the selected ones
  bool typeNumber(const QString& key);    // digits typed one after the other choose a patch by its number
  bool typeName(const QKeyEvent&);        // F, then the first letters of a name; Return ends it
  bool naming() const { return naming_ && typed_.elapsed() < 2500; }
  void step(int patches); void stepSet(int sets);
  bool importFile(const QString& path, QString* error); bool exportFile(const QString& path, QString* error);
 private:
  void refresh(); QTreeWidgetItem* item(const QString& uid) const; void insert(std::vector<std::unique_ptr<Node>>, const QString& name);
  Session& s_; QTimer later_; bool filling_ = false; bool naming_ = false; QString lastTarget_, digits_, letters_; QElapsedTimer typed_; int lastWhere_ = 1;
};

}  // namespace osg::ui
