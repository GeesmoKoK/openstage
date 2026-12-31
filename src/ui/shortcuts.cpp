#include "shortcuts.h"
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QTreeWidget>
#include "look.h"
#include "session.h"

namespace osg::ui {
static QString setFile(const QString& n) { return dataDir("shortcuts") + "/" + n + ".json"; }
static QString builtIn() { return QObject::tr("OpenStage"); }

static QString unused(const QString& n) { QString s = n; for (int i = 2; s == builtIn() || QFileInfo::exists(setFile(s)); ++i) s = n + " " + QString::number(i); return s; }   // no set is written over by another

void Shortcuts::add(QAction* a) { actions_ << a; a->setProperty("key", QVariant::fromValue(a->shortcut())); }
QStringList Shortcuts::sets() const {
  QStringList l{builtIn()};
  for (auto& f : QDir(dataDir("shortcuts")).entryInfoList({"*.json"}, QDir::Files, QDir::Name)) if (f.completeBaseName() != builtIn()) l << f.completeBaseName();
  return l;
}
bool Shortcuts::apply(const QByteArray& json) {
  QJsonParseError e; const auto d = QJsonDocument::fromJson(json, &e);
  if (!d.isObject()) return false;
  const auto o = d.object();
  for (auto* a : actions_) a->setShortcut(o.contains(a->objectName()) ? QKeySequence(o[a->objectName()].toString(), QKeySequence::PortableText) : own(a));
  return true;
}
void Shortcuts::use(const QString& set) {
  QFile f(setFile(set));
  if (set != builtIn() && f.open(QIODevice::ReadOnly) && apply(f.readAll())) set_ = set;
  else { set_ = builtIn(); for (auto* a : actions_) a->setShortcut(own(a)); }
  QSettings().setValue("shortcuts", set_);
}
static QByteArray toJson(const QList<QAction*>& l) {
  QJsonObject o; for (auto* a : l) if (a->shortcut() != Shortcuts::own(a)) o[a->objectName()] = a->shortcut().toString(QKeySequence::PortableText);
  return QJsonDocument(o).toJson();
}
void Shortcuts::store() { QSaveFile f(setFile(set_)); if (f.open(QIODevice::WriteOnly)) { f.write(toJson(actions_)); f.commit(); } QSettings().setValue("shortcuts", set_); }
void Shortcuts::duplicate(const QString& n) { QString c = QString(n).remove('/').remove('\\').trimmed(); if (c.isEmpty() || c.startsWith('.') || c == builtIn()) return; set_ = unused(c); store(); }
bool Shortcuts::assign(QAction* a, const QKeySequence& k) {
  if (!a) return false;
  if (set_ == builtIn() || set_.isEmpty()) set_ = unused(tr("My shortcuts"));
  if (auto* c = k.isEmpty() ? nullptr : conflict(k, a)) c->setShortcut({});
  a->setShortcut(k); store(); return true;
}
QAction* Shortcuts::conflict(const QKeySequence& k, const QAction* except) const {
  for (auto* a : actions_) if (a != except && !k.isEmpty() && a->shortcut() == k) return a;
  return nullptr;
}
bool Shortcuts::importSet(const QString& file, QString* error) {
  QFile f(file);
  if (!f.open(QIODevice::ReadOnly) || !apply(f.readAll())) { if (error) *error = tr("This file holds no shortcut set."); return false; }
  set_ = unused(QFileInfo(file).completeBaseName());
  store(); return true;
}
bool Shortcuts::exportSet(const QString& file) const { QSaveFile f(file); return f.open(QIODevice::WriteOnly) && f.write(toJson(actions_)) >= 0 && f.commit(); }
void Shortcuts::remove(const QString& s) { if (s == builtIn()) return; QFile::remove(setFile(s)); if (s == set_) use(builtIn()); }

ShortcutsDialog::ShortcutsDialog(Shortcuts& s, QWidget* parent) : QDialog(parent), s_(s) {
  setWindowTitle(tr("Shortcuts")); resize(620, 520); setAttribute(Qt::WA_DeleteOnClose);
  auto* v = new QVBoxLayout(this);
  auto* top = new QHBoxLayout; sets = new QComboBox; sets->setAccessibleName(tr("Shortcut set")); sets->setMinimumWidth(180);
  top->addWidget(new QLabel(tr("Set"))); top->addWidget(sets);
  auto button = [&](QBoxLayout* l, const QString& t, auto fn) { auto* b = new QPushButton(t); b->setAutoDefault(false); l->addWidget(b); connect(b, &QPushButton::clicked, this, fn); return b; };
  button(top, tr("Duplicate..."), [this] { bool ok = false; const auto n = QInputDialog::getText(this, tr("Shortcuts"), tr("Name of the new set:"), QLineEdit::Normal, {}, &ok); if (ok) { s_.duplicate(n); fill(); } });
  button(top, tr("Delete"), [this] { s_.remove(sets->currentText()); fill(); });
  button(top, tr("Import..."), [this] { const auto f = QFileDialog::getOpenFileName(this, {}, {}, tr("Shortcut sets (*.json)")); QString e; if (!f.isEmpty() && !s_.importSet(f, &e)) QMessageBox::warning(this, windowTitle(), e); fill(); });
  button(top, tr("Export..."), [this] { const auto f = QFileDialog::getSaveFileName(this, {}, s_.current() + ".json", tr("Shortcut sets (*.json)")); if (!f.isEmpty() && !s_.exportSet(f)) QMessageBox::warning(this, windowTitle(), tr("The file could not be written.")); });
  top->addStretch(); v->addLayout(top);
  find_ = new QLineEdit; find_->setPlaceholderText(tr("Find a command or a key")); find_->setClearButtonEnabled(true); v->addWidget(find_);
  tree = new QTreeWidget; tree->setHeaderLabels({tr("Command"), tr("Keys")}); tree->header()->setSectionResizeMode(0, QHeaderView::Stretch); tree->header()->setStretchLastSection(false); tree->header()->resizeSection(1, 190); v->addWidget(tree, 1);
  auto* row = new QHBoxLayout; key = new QKeySequenceEdit; key->setAccessibleName(tr("New keys")); key->setMaximumSequenceLength(1);
  row->addWidget(new QLabel(tr("New keys"))); row->addWidget(key, 1);
  assign = button(row, tr("Assign"), [this] { if (auto* i = tree->currentItem(); i && i->parent()) { s_.assign(i->data(0, Qt::UserRole).value<QAction*>(), key->keySequence()); fill(); } });
  button(row, tr("Clear"), [this] { if (auto* i = tree->currentItem(); i && i->parent()) { s_.assign(i->data(0, Qt::UserRole).value<QAction*>(), {}); fill(); } });
  button(row, tr("Default"), [this] { if (auto* i = tree->currentItem(); i && i->parent()) { auto* a = i->data(0, Qt::UserRole).value<QAction*>(); s_.assign(a, Shortcuts::own(a)); fill(); } });
  v->addLayout(row); note = new QLabel; note->setProperty("role", "warn"); note->setMinimumHeight(18); v->addWidget(note);
  connect(tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* i) { if (i && i->parent()) key->setKeySequence(i->data(0, Qt::UserRole).value<QAction*>()->shortcut()); check(); });
  connect(key, &QKeySequenceEdit::keySequenceChanged, this, &ShortcutsDialog::check);
  connect(find_, &QLineEdit::textChanged, this, &ShortcutsDialog::fill);
  connect(sets, &QComboBox::activated, this, [this] { s_.use(sets->currentText()); fill(); });
  fill();
}
void ShortcutsDialog::check() {
  auto* i = tree->currentItem(); auto* a = i && i->parent() ? i->data(0, Qt::UserRole).value<QAction*>() : nullptr;
  assign->setEnabled(a);
  auto* c = a ? s_.conflict(key->keySequence(), a) : nullptr;
  note->setText(c ? tr("Already used by \"%1\". Assigning takes it away from there.").arg(QString(c->text()).remove('&')) : QString());
}
void ShortcutsDialog::fill() {
  auto* now = tree->currentItem() && tree->currentItem()->parent() ? tree->currentItem()->data(0, Qt::UserRole).value<QAction*>() : nullptr;
  tree->clear(); QHash<QString, QTreeWidgetItem*> groups; const QString t = find_->text();
  for (auto* a : s_.actions()) {
    const QString name = QString(a->text()).remove('&'), keys = a->shortcut().toString(QKeySequence::NativeText), g = a->property("group").toString();
    if (!t.isEmpty() && !name.contains(t, Qt::CaseInsensitive) && !keys.contains(t, Qt::CaseInsensitive)) continue;
    auto*& p = groups[g]; if (!p) { p = new QTreeWidgetItem(tree, {g}); p->setExpanded(true); }
    auto* i = new QTreeWidgetItem(p, {name, keys}); i->setData(0, Qt::UserRole, QVariant::fromValue(a));
    if (a == now) tree->setCurrentItem(i);
  }
  const QSignalBlocker b(sets); sets->clear(); sets->addItems(s_.sets()); sets->setCurrentText(s_.current()); check();
}

}  // namespace osg::ui
