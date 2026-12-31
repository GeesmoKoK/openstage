// Sounds and templates made here from the built-in processors, and the user's own patch folder.
#pragma once
#include <QWidget>
#include "session.h"

class QTreeWidget; class QTreeWidgetItem; class QLineEdit;
namespace osg::ui {

QStringList templateNames();
std::unique_ptr<ConcertDoc> makeTemplate(const QString& name);   // unknown name = the plain keyboard one
struct FactorySound { QString category, name; };
const std::vector<FactorySound>& factorySounds();
std::unique_ptr<Node> makeSound(int index);
QString userPatchDir();
bool saveSound(const Node&, const QString& name, QString* error);   // into My patches

// Load on double click: the strips of the selected patch are replaced; the second button adds a new patch.
class LibraryView : public QWidget {
  Q_OBJECT
 public:
  explicit LibraryView(Session&, QWidget* parent = nullptr);
  bool load(QTreeWidgetItem*, bool asNew);
  bool saveCurrent(const QString& name, QString* error);
  bool loadStrip(QTreeWidgetItem*);                    // only into the selected strip: its plug-ins, name and figure
  void refresh();
  QTreeWidget* tree;
 private:
  Session& s_; QLineEdit* find_;
};

}  // namespace osg::ui
