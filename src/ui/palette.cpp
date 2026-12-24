#include "palette.h"
#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QRegularExpression>
#include <QTabBar>
#include <QTabWidget>
#include "format/concert_file.h"

namespace osg::ui {

QPixmap controlPicture(const std::vector<ScreenControl>& v, QSize size) {
  QPixmap m(size * 2); m.fill(Qt::transparent); QRectF r; for (auto& c : v) r |= QRectF(c.x, c.y, c.w, c.h);
  QPainter p(&m); p.setRenderHint(QPainter::Antialiasing); const double k = std::min(m.width() / r.width(), m.height() / r.height()) * .94; p.translate(m.width() / 2., m.height() / 2.); p.scale(k, k); p.translate(-r.center());
  for (auto c : v) { ControlView w; w.color = c.color ? swatch(c.color) : theme::accent; w.textColor = theme::text; w.value = .62f; c.lines = 0; w.peak[0] = .7f; w.peak[1] = .6f; if (c.type == ControlType::Text) { w.text = QObject::tr("Text"); c.fontSize = 60; } if (c.type == ControlType::ParamText) w.text = "-6.0"; if (c.type == ControlType::Selector) { c.items = 5; for (int i = 0; i < 5; ++i) w.items.push_back({QObject::tr("Patch %1").arg(i + 1), QString::number(i + 1), swatch(1 + i), "", i == 1, false}); } if (c.type == ControlType::Waveform) { auto pk = std::make_shared<std::vector<float>>(40); for (int i = 0; i < 40; ++i) (*pk)[i] = .3f + .6f * std::fabs(std::sin(i * .7f) * std::sin(i * .21f)); w.peaks = pk; w.pos = .4; } paintControl(p, c, w); }
  p.end(); m.setDevicePixelRatio(2); return m;
}

namespace {
class List : public QListWidget {
 public:
  std::function<std::vector<ScreenControl>(int)> get;
 protected:
  QStringList mimeTypes() const override { return {layout::kMime}; }
  QMimeData* mimeData(const QList<QListWidgetItem*>& l) const override { return l.isEmpty() ? nullptr : Workspace::mimeFor(get(l[0]->data(Qt::UserRole).toInt())); }
};
}  // namespace

Palette::Palette(Session& s, QWidget* parent) : QWidget(parent), s_(s) {
  setObjectName("panel"); setAttribute(Qt::WA_StyledBackground); auto* v = new QVBoxLayout(this); v->setContentsMargins(0, 0, 0, 0); v->setSpacing(0); bar_ = new QHBoxLayout; bar_->setContentsMargins(8, 4, 8, 4); bar_->setSpacing(3); auto* t = new QLabel(tr("Screen controls")); t->setProperty("role", "head"); bar_->addWidget(t); bar_->addSpacing(10); bar_->addStretch();
  zoom = new QComboBox; zoom->setAccessibleName(tr("Zoom")); zoom->addItem(tr("Fit"), 0.); for (int z : {50, 75, 100, 150, 200}) zoom->addItem(QString("%1 %").arg(z), z / 100.); bar_->addWidget(new QLabel(tr("Zoom"))); bar_->addWidget(zoom); v->addLayout(bar_);
  tabs = new QTabWidget; tabs->setDocumentMode(true); tabs->tabBar()->setDrawBase(false); v->addWidget(tabs, 1); setWhatsThis(tr("Drag a control onto the stage, or double click to put it in the middle."));
  auto* panel = page(tr("Panel")); auto* shelf = page(tr("Shelf")); auto* groups = page(tr("Groups")); own_ = page(tr("My groups"));
  for (int i = 0; i < int(ControlType::Count); ++i) { auto c = defaultControl(ControlType(i)); put(i >= int(ControlType::Keyboard) ? shelf : panel, controlTypeName(c.type), {c}); }
  QStringList names; auto ready = layout::readyGroups(&names); for (size_t i = 0; i < ready.size(); ++i) put(groups, names[int(i)], ready[i]); own();
}
QListWidget* Palette::page(const QString& title) {
  auto* l = new List; l->setViewMode(QListView::IconMode); l->setIconSize({72, 52}); l->setGridSize({104, 84}); l->setResizeMode(QListView::Adjust); l->setMovement(QListView::Static); l->setDragEnabled(true); l->setDragDropMode(QAbstractItemView::DragOnly); l->setWordWrap(true); l->setAccessibleName(title); l->get = [this](int i) { return items_[i]; };
  connect(l, &QListWidget::itemActivated, this, [this](QListWidgetItem* i) { const auto& y = s_.layout(); layout::add(s_, items_[i->data(Qt::UserRole).toInt()], {y.width / 2, y.height / 2}); }); tabs->addTab(l, title); return l;
}
void Palette::put(QListWidget* l, const QString& name, std::vector<ScreenControl> v) { auto* i = new QListWidgetItem(QIcon(controlPicture(v, {72, 52})), name, l); i->setData(Qt::UserRole, int(items_.size())); i->setToolTip(name); items_.push_back(std::move(v)); }
void Palette::own() { own_->clear(); for (auto& f : QDir(dataDir("groups")).entryInfoList({"*.layout"}, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) { Layout l; std::string e; if (readLayout(f.filePath().toStdString(), l, &e) && !l.controls.empty()) put(own_, f.completeBaseName(), l.controls); } }
bool Palette::keepGroup(const QString& name, QString* error) {
  QString n = name.trimmed(); n.remove(QRegularExpression("[/\\\\:*?\"<>|]")); Layout l; for (auto& id : s_.controls()) if (auto* c = s_.control(id)) l.controls.push_back(*c);
  if (n.isEmpty() || n.startsWith('.') || l.controls.empty()) { if (error) *error = tr("Take some controls and give the group a name."); return false; }
  float x = 1e9f, y = 1e9f; for (auto& c : l.controls) { x = std::min(x, c.x); y = std::min(y, c.y); } for (auto& c : l.controls) { c.x -= x; c.y -= y; }
  std::string e; const bool ok = writeLayout(l, (dataDir("groups") + "/" + n + ".layout").toStdString(), &e); if (!ok && error) *error = q(e); own(); return ok;
}
void Palette::addTools(const QList<QAction*>& l) { int at = 2; for (auto* a : l) { if (!a) { bar_->insertSpacing(at++, 8); continue; } auto* b = new QToolButton; b->setDefaultAction(a); b->setIconSize({18, 18}); b->setToolButtonStyle(Qt::ToolButtonIconOnly); b->setFocusPolicy(Qt::TabFocus); b->setAccessibleName(QString(a->text()).remove('&')); bar_->insertWidget(at++, b); } }

}  // namespace osg::ui
