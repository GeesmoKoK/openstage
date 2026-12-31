#include "ui/strips.h"
#include "patch_list.h"
#include <QFileInfo>
#include <QDropEvent>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QStyledItemDelegate>
#include "format/concert_file.h"
#include "look.h"

namespace osg::ui {
static QStringList roots(Session&, const QStringList&);
using namespace theme;
static constexpr int kUid = Qt::UserRole, kColor = Qt::UserRole + 1, kSkip = Qt::UserRole + 2, kLive = Qt::UserRole + 3, kTwice = Qt::UserRole + 4;
static std::vector<std::unique_ptr<Node>> clip;
const Node* sameProgram(Node& root, const Node& n) {
  if (n.hasProgram && n.kind == Node::Patch) for (auto* o : patches(root, true)) if (o->uid != n.uid && o->hasProgram && o->program == n.program && o->hasBank == n.hasBank && (!n.hasBank || o->bank == n.bank)) return o;
  return nullptr;
}

namespace {
class Row : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;
  QSize sizeHint(const QStyleOptionViewItem& o, const QModelIndex& i) const override { return {QStyledItemDelegate::sizeHint(o, i).width(), row}; }
  void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override {
    QStyleOptionViewItem k(o); initStyleOption(&k, i); const QModelIndex a = i.siblingAtColumn(0); const bool skip = a.data(kSkip).toBool(); k.palette.setColor(QPalette::Text, skip ? QColor(0x5d, 0x68, 0x61) : i.column() ? i.data(kTwice).toBool() ? warn : dim : text); k.font.setItalic(skip); k.widget->style()->drawControl(QStyle::CE_ItemViewItem, &k, p, k.widget);
    if (i.column() == 0) { p->fillRect(QRect(o.rect.left() - 2, o.rect.top() + 3, a.data(kLive).toBool() ? 6 : 3, o.rect.height() - 6), swatch(a.data(kColor).toInt())); }
  }
  void setModelData(QWidget* e, QAbstractItemModel* m, const QModelIndex& i) const override { if (auto* l = qobject_cast<QLineEdit*>(e); l && (i.column() || !l->text().trimmed().isEmpty())) m->setData(i, l->text().trimmed()); }
};
}  // namespace

void PatchTree::dropEvent(QDropEvent* e) {
  auto* t = itemAt(e->position().toPoint()); QStringList ids; for (auto* i : selectedItems()) ids << i->data(0, kUid).toString();
  const bool copy = e->modifiers() & Qt::AltModifier;
  e->setDropAction(Qt::IgnoreAction); e->accept();   // the model moves, the tree is rebuilt from it
  if (ids.isEmpty()) return;
  const auto pos = dropIndicatorPosition(); emit moved(ids, t ? t->data(0, kUid).toString() : QString(), !t || pos == OnItem || pos == OnViewport ? 0 : pos == AboveItem ? -1 : 1, copy);
}

PatchList::PatchList(Session& s, QWidget* parent) : QWidget(parent), s_(s) {
  setObjectName("panel"); setAttribute(Qt::WA_StyledBackground); setMinimumWidth(200); auto* v = new QVBoxLayout(this); v->setContentsMargins(0, 0, 0, 0); v->setSpacing(0); auto* bar = new QHBoxLayout; bar->setContentsMargins(8, 4, 6, 4); bar->setSpacing(4); auto* t = new QLabel(tr("Patches")); t->setProperty("role", "head"); bar->addWidget(t); bar->addStretch();
  auto* np = toolButton("patch", tr("New patch"), tr("Adds a patch after the selected one.")); auto* ns = toolButton("folder", tr("New set"), tr("Adds a set to hold patches.")); np->setObjectName("newPatch"); bar->addWidget(np); bar->addWidget(ns); v->addLayout(bar);
  find = new QLineEdit; find->setPlaceholderText(tr("Find a patch")); find->setClearButtonEnabled(true); find->setAccessibleName(find->placeholderText()); auto* fb = new QHBoxLayout; fb->setContentsMargins(6, 0, 6, 5); fb->addWidget(find); v->addLayout(fb);
  tree = new PatchTree; tree->setColumnCount(2); tree->setHeaderLabels({tr("Name"), tr("No.")}); tree->header()->hide(); tree->header()->setStretchLastSection(false); tree->header()->setSectionResizeMode(0, QHeaderView::Stretch); tree->header()->setSectionResizeMode(1, QHeaderView::Fixed); tree->header()->resizeSection(1, 40);
  tree->setItemDelegate(new Row(tree)); tree->setSelectionMode(QAbstractItemView::ExtendedSelection); tree->setDragDropMode(QAbstractItemView::InternalMove); tree->setIndentation(15); tree->setIconSize({14, 14}); tree->setEditTriggers(QAbstractItemView::EditKeyPressed); tree->setContextMenuPolicy(Qt::CustomContextMenu); tree->setAccessibleName(tr("Patch list")); tree->setUniformRowHeights(true); v->addWidget(tree, 1);
  setWhatsThis(tr("Click plays a patch, double click renames it, drag puts it elsewhere. The second column is the program number."));
  later_.setSingleShot(true); connect(&later_, &QTimer::timeout, this, &PatchList::rebuild); connect(&s, &Session::changed, this, [this] { later_.start(0); }); connect(&s, &Session::tweaked, this, &PatchList::refresh); connect(&s, &Session::liveChanged, this, &PatchList::refresh);
  connect(&s, &Session::selectionChanged, this, [this] { if (filling_ || later_.isActive()) return; const auto id = q(s_.node().uid); if (selected().contains(id)) return; filling_ = true; tree->clearSelection(); if (auto* i = item(id)) { tree->setCurrentItem(i); tree->scrollToItem(i); } filling_ = false; s_.selectNodes(selected()); });
  connect(np, &QToolButton::clicked, this, &PatchList::addPatch); connect(ns, &QToolButton::clicked, this, &PatchList::addSet); tree->number = [this](const QString& k) { return typeNumber(k); };
  connect(tree, &PatchTree::moved, this, [this](const QStringList& ids, const QString& target, int where, bool copied) {
    if (!copied) return moveTo(ids, target, where);
    const auto r = roots(s_, ids); if (r.isEmpty()) return;
    s_.captureAll(); std::vector<std::unique_ptr<Node>> v; for (auto& i : r) v.push_back(cloneNode(*pathTo(s_.root(), i.toStdString()).back(), true));
    std::string anchor = target.isEmpty() ? s_.root().uid : target.toStdString(); auto p = pathTo(s_.root(), anchor);
    if (where < 0 && p.size() > 1) { auto& c = p[p.size() - 2]->children; for (size_t i = 0; i < c.size(); ++i) if (c[i]->uid == anchor) { anchor = i ? c[i - 1]->uid : p[p.size() - 2]->uid; break; } }
    s_.selectNode(anchor); insert(std::move(v), tr("Copy"));
  });
  connect(tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* i) { if (!filling_ && i) { filling_ = true; s_.selectNode(i->data(0, kUid).toString().toStdString()); filling_ = false; } });
  connect(tree, &QTreeWidget::itemSelectionChanged, this, [this] { if (!filling_) s_.selectNodes(selected()); });
  connect(tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* i) { if (s_.focus() != Session::OnNode || q(s_.node().uid) != i->data(0, kUid).toString()) { filling_ = true; s_.selectNode(i->data(0, kUid).toString().toStdString()); filling_ = false; } });
  connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* i, int c) { auto p = pathTo(s_.root(), i->data(0, kUid).toString().toStdString()); if (!c || (!p.empty() && p.back()->kind == Node::Patch)) tree->editItem(i, c); }   /* program changes choose patches, not sets */);
  connect(tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* i, int c) {
    if (filling_) return;
    const auto id = i->data(0, kUid).toString().toStdString(); const QString t = i->text(c);
    s_.edit(c ? tr("Change program number") : tr("Rename"), [&] { auto p = pathTo(s_.root(), id); if (p.empty()) return; Node& n = *p.back(); if (!c) n.name = t.toStdString(); else if (n.kind == Node::Patch) { bool ok; const int k = t.toInt(&ok); const int no = k - counting().programs; n.hasProgram = ok && no >= 0 && no < 128; if (n.hasProgram) n.program = no; } });
  });
  auto fold = [this](QTreeWidgetItem* i, bool on) { if (filling_ || !find->text().isEmpty()) return; auto p = pathTo(s_.root(), i->data(0, kUid).toString().toStdString()); if (!p.empty()) p.back()->expanded = on; };
  connect(tree, &QTreeWidget::itemExpanded, this, [fold](QTreeWidgetItem* i) { fold(i, true); }); connect(tree, &QTreeWidget::itemCollapsed, this, [fold](QTreeWidgetItem* i) { fold(i, false); });
  connect(tree, &QWidget::customContextMenuRequested, this, [this](const QPoint& p) { auto* m = new QMenu(this); m->setAttribute(Qt::WA_DeleteOnClose); fillMenu(*m); m->popup(tree->viewport()->mapToGlobal(p)); });
  connect(find, &QLineEdit::textChanged, this, &PatchList::rebuild); rebuild();
}
void PatchList::rebuild() {
  later_.stop(); filling_ = true; const auto was = selected(); const QString text = find->text(); tree->clear();
  std::function<QTreeWidgetItem*(const Node&, int)> make = [&](const Node& n, int inherited) -> QTreeWidgetItem* {
    const int c = n.color ? n.color : inherited; std::vector<QTreeWidgetItem*> kids; for (auto& k : n.children) if (auto* i = make(*k, c)) kids.push_back(i);
    if (!text.isEmpty() && kids.empty() && !q(n.name).contains(text, Qt::CaseInsensitive)) return nullptr;
    auto* i = new QTreeWidgetItem; i->setData(0, kUid, q(n.uid)); i->setData(0, kColor, c); i->setData(0, kSkip, n.skip); i->setText(0, q(n.name)); i->setText(1, n.hasProgram && n.kind == Node::Patch ? QString::number(n.program + counting().programs) : QString()); i->setIcon(0, icon(!n.icon.empty() ? q(n.icon) : n.kind == Node::Concert ? "stage" : n.kind == Node::Set ? "folder" : "patch", dim)); i->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
    auto fl = i->flags() | Qt::ItemIsEditable; if (n.kind == Node::Concert) fl &= ~Qt::ItemIsDragEnabled; i->setFlags(fl); for (auto* k : kids) i->addChild(k); return i;
  };
  auto* top = make(s_.root(), 0); if (!top) { filling_ = false; return; } tree->addTopLevelItem(top);
  std::function<void(QTreeWidgetItem*, const Node&)> open = [&](QTreeWidgetItem* i, const Node& n) { i->setExpanded(!text.isEmpty() || n.expanded || n.kind == Node::Concert); for (int k = 0; k < i->childCount(); ++k) if (auto p = pathTo(s_.root(), i->child(k)->data(0, kUid).toString().toStdString()); !p.empty()) open(i->child(k), *p.back()); }; open(top, s_.root());
  const auto id = q(s_.node().uid); if (auto* i = item(id)) { tree->setCurrentItem(i); if (was.contains(id)) for (auto& w : was) if (auto* k = item(w)) k->setSelected(true); }
  filling_ = false; refresh(); s_.selectNodes(selected());
}
void PatchList::refresh() {
  filling_ = true; const QString live = q(s_.engine.currentPatch());
  for (QTreeWidgetItemIterator i(tree); *i; ++i) { auto p = pathTo(s_.root(), (*i)->data(0, kUid).toString().toStdString()); if (p.empty()) continue; const Node& n = *p.back(); if ((*i)->text(0) != q(n.name)) (*i)->setText(0, q(n.name)); const QString no = n.hasProgram && n.kind == Node::Patch ? QString::number(n.program + counting().programs) : QString(); if ((*i)->text(1) != no) (*i)->setText(1, no); const Node* o = sameProgram(s_.root(), n); (*i)->setData(1, kTwice, o != nullptr); (*i)->setToolTip(1, o ? tr("%1 has the same number").arg(q(o->name)) : QString()); (*i)->setData(0, kLive, (*i)->data(0, kUid).toString() == live); }
  filling_ = false;
}
QTreeWidgetItem* PatchList::item(const QString& id) const { for (QTreeWidgetItemIterator i(tree); *i; ++i) if ((*i)->data(0, kUid).toString() == id) return *i; return nullptr; }
QStringList PatchList::selected() const { QStringList l; for (QTreeWidgetItemIterator i(tree); *i; ++i) if ((*i)->isSelected()) l << (*i)->data(0, kUid).toString(); return l; }

// ---------------------------------------------------------------- commands
static Node* parentOf(Session& s, const std::string& id) { auto p = pathTo(s.root(), id); return p.size() > 1 ? p[p.size() - 2] : nullptr; }
static std::unique_ptr<Node> take(Session& s, const std::string& id) { Node* p = parentOf(s, id); if (!p) return nullptr; for (auto i = p->children.begin(); i != p->children.end(); ++i) if ((*i)->uid == id) { auto n = std::move(*i); p->children.erase(i); return n; } return nullptr; }
// Selected nodes without those that travel inside a selected set.
static QStringList roots(Session& s, const QStringList& ids) { QStringList out; for (auto& i : ids) { auto p = pathTo(s.root(), i.toStdString()); if (p.size() < 2) continue; bool inside = false; for (size_t k = 1; k + 1 < p.size(); ++k) inside |= ids.contains(q(p[k]->uid)); if (!inside) out << i; } return out; }

void PatchList::insert(std::vector<std::unique_ptr<Node>> v, const QString& name) {
  if (v.empty()) return;
  std::string anchor = s_.node().uid, made;     // each one goes after the one before
  s_.edit(name, [&] {
    std::function<void(Node&)> renumber = [&](Node& k) { if (sameProgram(s_.root(), k)) k.hasProgram = false; for (auto& c : k.children) renumber(*c); };   // a copy does not take the number of the original
    for (auto& n : v) { settleShared(*n, &s_.root()); renumber(*n); auto p = pathTo(s_.root(), anchor); Node* at = p.back(); Node* parent = at; size_t pos = at->children.size();
      while (parent->kind == Node::Patch || (parent->kind == Node::Set && (n->kind == Node::Set || parent->uid == made))) { Node* up = p[p.size() - 2]; for (size_t i = 0; i < up->children.size(); ++i) if (up->children[i].get() == parent) pos = i + 1; parent = up; p.pop_back(); }
      anchor = made = n->uid; settleReturns(*n, p); Node& here = *n; parent->children.insert(parent->children.begin() + pos, std::move(n)); addReturns(s_, here); }
  });
  s_.selectNode(anchor);
}
static std::unique_ptr<Node> fresh(Node::Kind k, const QString& name) { auto n = std::make_unique<Node>(); n->kind = k; n->uid = newUid(); n->name = name.toStdString(); return n; }
void PatchList::addPatch() { std::vector<std::unique_ptr<Node>> v; v.push_back(fresh(Node::Patch, tr("New Patch"))); insert(std::move(v), tr("New patch")); }
void PatchList::addSet() { std::vector<std::unique_ptr<Node>> v; v.push_back(fresh(Node::Set, tr("New Set"))); insert(std::move(v), tr("New set")); }
void PatchList::setFromSelection() {
  QStringList ids; for (auto& i : roots(s_, selected())) if (auto p = pathTo(s_.root(), i.toStdString()); p.back()->kind == Node::Patch) ids << i;
  if (ids.isEmpty()) return addSet();
  std::string made;
  s_.edit(tr("Set from the selection"), [&] { auto n = fresh(Node::Set, tr("New Set")); made = n->uid; Node& r = s_.root(); auto p = pathTo(r, ids[0].toStdString()); size_t pos = 0; for (size_t i = 0; i < r.children.size(); ++i) if (r.children[i].get() == p[1]) pos = i + (p.size() > 2); const Node* before = pos < r.children.size() ? r.children[pos].get() : nullptr;
    for (auto& i : ids) n->children.push_back(take(s_, i.toStdString())); if (before) { pos = r.children.size(); for (size_t i = 0; i < r.children.size(); ++i) if (r.children[i].get() == before) pos = i; } r.children.insert(r.children.begin() + std::min(pos, r.children.size()), std::move(n)); });
  s_.selectNode(made);
}
void PatchList::combine() {
  std::vector<Node*> from; for (auto& i : roots(s_, selected())) if (auto* n = pathTo(s_.root(), i.toStdString()).back(); n->kind == Node::Patch) from.push_back(n);
  if (from.size() < 2) return;
  s_.captureAll(); auto whole = [&](Node& n) { auto c = cloneNode(n, false); lendReturns(*c, s_.root()); return cloneNode(*c, true); }; auto made = whole(*from[0]); QStringList names{q(from[0]->name)}; made->hasProgram = false;
  for (size_t i = 1; i < from.size(); ++i) {
    auto c = whole(*from[i]); names << q(from[i]->name);
    for (auto& s : c->strips) made->strips.push_back(std::move(s));
    for (auto& [id, m] : c->mappings) { auto& to = made->mappings[id]; to.insert(to.end(), m.begin(), m.end()); }
  }
  made->name = names.join(" + ").toStdString(); s_.selectNode(from.back()->uid);
  std::vector<std::unique_ptr<Node>> v; v.push_back(std::move(made)); insert(std::move(v), tr("Combine patches"));
}
bool PatchList::typeName(const QKeyEvent& e) {
  if (!naming()) { if (e.key() != Qt::Key_F) return false; naming_ = true; letters_.clear(); typed_.restart(); return true; }
  auto matches = [&] { std::vector<Node*> v; for (auto* p : patches(s_.root())) if (!letters_.isEmpty() && q(p->name).startsWith(letters_, Qt::CaseInsensitive)) v.push_back(p); return v; };   // a patch on the way is not played
  if (e.key() != Qt::Key_Escape && (e.key() == Qt::Key_Return || e.key() == Qt::Key_Enter)) if (const auto v = matches(); v.size() > 1) s_.selectNode(std::string(v[0]->uid));
  if (e.key() == Qt::Key_Return || e.key() == Qt::Key_Enter || e.key() == Qt::Key_Escape) { naming_ = false; return true; }
  if (e.key() == Qt::Key_Backspace) letters_.chop(1); else if (!e.text().isEmpty() && e.text()[0].isPrint()) letters_ += e.text(); else return false;
  typed_.restart(); if (letters_.isEmpty()) return true;
  if (const auto v = matches(); v.size() == 1) s_.selectNode(std::string(v[0]->uid));
  return true;
}
bool PatchList::typeNumber(const QString& k) {
  if (k.size() != 1 || k[0] < '0' || k[0] > '9') return false;
  if (!typed_.isValid() || typed_.elapsed() > 1200) digits_.clear();
  typed_.restart(); digits_ = (digits_ + k).right(3); const int n = digits_.toInt();
  auto go = [this](int k) { for (auto* p : patches(s_.root())) if (p->hasProgram && p->program + counting().programs == k) { s_.selectNode(std::string(p->uid)); break; } };
  bool longer = false; for (auto* p : patches(s_.root())) if (const int k = p->program + counting().programs; p->hasProgram && n > 0) longer |= k / 10 == n || k / 100 == n;
  if (longer) QTimer::singleShot(700, this, [this, go, n, now = digits_] { if (digits_ == now && typed_.elapsed() >= 690) go(n); });   // 1 may become 12
  else go(n);
  return true;
}
void PatchList::copy() { auto ids = roots(s_, selected()); if (ids.isEmpty()) return; s_.captureAll(); clip.clear(); for (auto& i : ids) { clip.push_back(cloneNode(*pathTo(s_.root(), i.toStdString()).back(), false)); lendReturns(*clip.back(), s_.root()); lendInstruments(*clip.back(), s_.root()); } }
void PatchList::paste() { std::vector<std::unique_ptr<Node>> v; for (auto& n : clip) v.push_back(cloneNode(*n, true)); insert(std::move(v), tr("Paste")); }
void PatchList::duplicate() { auto ids = roots(s_, selected()); std::vector<std::unique_ptr<Node>> v; s_.captureAll(); for (auto& i : ids) { v.push_back(cloneNode(*pathTo(s_.root(), i.toStdString()).back(), true)); v.back()->name += tr(" copy").toStdString(); } insert(std::move(v), tr("Duplicate")); }
void PatchList::remove() {
  const auto ids = roots(s_, selected()); if (ids.isEmpty()) return;
  s_.captureAll(); auto ps = patches(s_.root(), true); std::string next; bool passed = false; auto gone = [&](Node* n) { for (auto* k : pathTo(s_.root(), n->uid)) if (ids.contains(q(k->uid))) return true; return false; };
  for (auto* n : ps) { if (gone(n)) passed = true; else { if (passed) { next = n->uid; break; } next = n->uid; } }
  s_.edit(ids.size() == 1 ? tr("Delete %1").arg(q(pathTo(s_.root(), ids[0].toStdString()).back()->name)) : tr("Delete %1 items").arg(ids.size()), [&] { std::vector<std::string> v; for (auto& i : ids) v.push_back(i.toStdString()); keepShared(s_.root(), v); for (auto& i : v) take(s_, i); });
  s_.selectNode(next.empty() ? s_.root().uid : next);
}
void PatchList::rename() { if (auto* i = tree->currentItem()) { tree->setFocus(); tree->editItem(i, 0); } }
void PatchList::setSkip(bool on) { const auto ids = selected(); s_.edit(on ? tr("Skip") : tr("Do not skip"), [&] { for (auto& i : ids) if (auto p = pathTo(s_.root(), i.toStdString()); p.size() > 1) p.back()->skip = on; }); }
void PatchList::setColor(int c) { const auto ids = selected(); s_.edit(tr("Change colour"), [&] { for (auto& i : ids) if (auto p = pathTo(s_.root(), i.toStdString()); p.size() > 1) p.back()->color = c; }); }
void PatchList::clearProgram() { const auto ids = selected(); s_.edit(tr("Clear program numbers"), [&] { for (auto& i : ids) if (auto p = pathTo(s_.root(), i.toStdString()); !p.empty()) p.back()->hasProgram = false; }); }
void PatchList::sortPrograms() { s_.edit(tr("Number the patches in order"), [&] { int k = 0; for (auto* n : patches(s_.root(), true)) { n->hasProgram = k < 128; if (n->hasProgram) n->program = k++; } }); }
void PatchList::moveTo(const QStringList& list, const QString& target, int where) {
  const auto ids = roots(s_, list); if (ids.isEmpty() || ids.contains(target)) return;
  const std::string to = target.isEmpty() ? s_.root().uid : target.toStdString(); auto tp = pathTo(s_.root(), to); if (tp.empty()) return;
  for (auto& i : ids) for (auto* n : tp) if (n->uid == i.toStdString()) return;     // not into itself
  lastTarget_ = q(to); lastWhere_ = where;
  s_.edit(tr("Move"), [&] {
    std::vector<std::unique_ptr<Node>> v; for (auto& i : ids) v.push_back(take(s_, i.toStdString()));
    std::string anchor = to; int side = where;
    for (auto& n : v) {
      auto p = pathTo(s_.root(), anchor); Node* t = p.back(); const bool set = n->kind == Node::Set; Node* parent; size_t pos;
      if (t->kind == Node::Concert || (side == 0 && t->kind == Node::Set && !set)) { parent = t; pos = side < 0 ? 0 : t->children.size(); }
      else { if (set && p.size() > 2) { t = p[1]; p.resize(2); } parent = p[p.size() - 2]; pos = 0; while (parent->children[pos].get() != t) ++pos; if (side >= 0) ++pos; }
      anchor = n->uid; side = 1; parent->children.insert(parent->children.begin() + pos, std::move(n));
    }
  });
}
void PatchList::repeatMove() { if (!lastTarget_.isEmpty()) moveTo(selected(), lastTarget_, lastWhere_); }
// The selected screen control stays selected, so that patches can be compared.
void PatchList::walkTo(const std::string& id) { const auto was = s_.focus() == Session::OnControl ? s_.controls() : QStringList(); s_.selectNode(id); QStringList c; for (auto& i : was) if (s_.control(i)) c << i; if (!c.isEmpty()) s_.selectControls(c); }
// From a skipped one too: the next that is not skipped.
void PatchList::step(int by) {
  const auto ps = patches(s_.root()), all = patches(s_.root(), true); if (ps.empty()) return; const auto now = s_.engine.currentPatch(); int at = -1; for (size_t i = 0; i < all.size(); ++i) if (all[i]->uid == now) at = int(i);
  if (at < 0) return walkTo(std::string(ps[0]->uid));
  for (int i = at + by; i >= 0 && i < int(all.size()); i += by) if (std::find(ps.begin(), ps.end(), all[size_t(i)]) != ps.end()) return walkTo(std::string(all[size_t(i)]->uid));
}
void PatchList::stepSet(int by) {
  const auto live = s_.livePath(); const auto& c = s_.root().children; int at = -1; for (size_t i = 0; i < c.size(); ++i) if (live.size() > 1 && live[1] == c[i].get()) at = int(i);
  auto to = [&](int i) { const auto ps = patches(*c[size_t(i)]); if (ps.empty()) return false; walkTo(std::string(ps[0]->uid)); return true; };
  for (int i = at < 0 ? 0 : at + by; i >= 0 && i < int(c.size()); i += by) if (c[size_t(i)]->kind == Node::Set && to(i)) return;
  if (at >= 0) to(at);   // the last one: back to its first patch
}
bool PatchList::importFile(const QString& path, QString* error) { std::string err; auto n = readPatch(path.toStdString(), &err); if (!n) { if (error) *error = err.empty() ? tr("The patch could not be read.") : q(err); return false; } std::vector<std::unique_ptr<Node>> v; v.push_back(cloneNode(*n, true)); if (auto& c = v[0]->children; std::any_of(c.begin(), c.end(), [](auto& k) { return k->kind == Node::Set; })) { auto all = std::move(c); v = std::move(all); } insert(std::move(v), tr("Import %1").arg(q(n->name))); return true; }
bool PatchList::exportFile(const QString& path, QString* error) {
  s_.captureAll(); std::string err; const auto ids = roots(s_, selected()); std::unique_ptr<Node> many;
  if (ids.size() > 1) {   // several: together in a set, each with the returns it plays through; taken apart again when a set is among them
    many = fresh(Node::Set, QFileInfo(path).completeBaseName());
    for (auto& i : ids) { Node& n = *pathTo(s_.root(), i.toStdString()).back(); many->children.push_back(cloneNode(n, false)); lendReturns(*many->children.back(), s_.root()); }
    lendInstruments(*many, s_.root()); settleShared(*many, nullptr);
  }
  const bool ok = writePatch(many ? *many : s_.node().kind == Node::Concert ? s_.node() : *standalone(s_.node(), s_.root()), path.toStdString(), &err); if (!ok && error) *error = err.empty() ? tr("The patch could not be written.") : q(err); return ok;
}
void PatchList::fillMenu(QMenu& m) {
  auto act = [&](const QString& t, auto fn) { return m.addAction(t, this, fn); };
  act(tr("New patch"), [this] { addPatch(); }); act(tr("New set"), [this] { addSet(); }); act(tr("Set from the selection"), [this] { setFromSelection(); }); act(tr("Combine into one patch"), [this] { combine(); })->setEnabled(selected().size() > 1); m.addSeparator();
  act(tr("Copy"), [this] { copy(); }); act(tr("Paste"), [this] { paste(); })->setEnabled(!clip.empty()); act(tr("Duplicate"), [this] { duplicate(); }); act(tr("Move to the last place again"), [this] { repeatMove(); })->setEnabled(!lastTarget_.isEmpty()); m.addSeparator();
  act(tr("Rename"), [this] { rename(); }); auto* k = act(tr("Skip in the list"), [this] { setSkip(!s_.node().skip); }); k->setCheckable(true); k->setChecked(s_.node().skip);
  auto* c = m.addMenu(tr("Colour")); const auto names = swatchNames(); for (int i = 0; i < kSwatches; ++i) { QPixmap px(14, 14); px.fill(swatch(i)); c->addAction(px, i ? names[i] : tr("As the set"), this, [this, i] { setColor(i); }); }
  act(tr("Clear the program number"), [this] { clearProgram(); }); act(tr("Number all patches in order"), [this] { sortPrograms(); }); m.addSeparator(); act(tr("Delete"), [this] { remove(); });
}

}  // namespace osg::ui
