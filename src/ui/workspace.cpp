#include "workspace.h"
#include <QContextMenuEvent>
#include <QDrag>
#include <QFileInfo>
#include <QMouseEvent>
#include <cmath>

namespace osg::ui {
using namespace theme;

static std::vector<ScreenControl> dragged;     // controls travelling inside the program
QMimeData* Workspace::mimeFor(const std::vector<ScreenControl>& c) { dragged = c; auto* m = new QMimeData; m->setData(layout::kMime, "1"); return m; }

Workspace::Workspace(Session& s, QWidget* parent) : QWidget(parent), s_(s) {
  setMouseTracking(true); setFocusPolicy(Qt::StrongFocus); setAccessibleName(tr("Stage")); setMinimumSize(240, 150);
  auto refresh = [this] { seen_.clear(); update(); };
  connect(&s, &Session::changed, this, refresh); connect(&s, &Session::tweaked, this, refresh); connect(&s, &Session::liveChanged, this, refresh);
  connect(&s, &Session::selectionChanged, this, [this, refresh] { refresh(); auto* c = s_.controls().isEmpty() ? nullptr : s_.control(s_.controls().last()); setAccessibleDescription(c ? q(c->name) : QString()); });
  connect(&s, &Session::tick, this, &Workspace::tick);
}
double Workspace::scale() const { const auto& l = s_.layout(); return std::min((width() - 16) / std::max(1.f, l.width), (height() - 16) / std::max(1.f, l.height)); }
QRectF Workspace::toScreen(const QRectF& r) const {
  const auto& l = s_.layout(); const double k = scale(); const QPointF o((width() - l.width * k) / 2, (height() - l.height * k) / 2);
  return {o + r.topLeft() * k, r.size() * k};
}
QPointF Workspace::toLayout(const QPointF& p) const { return (p - toScreen({0, 0, 0, 0}).topLeft()) / scale(); }
QRectF Workspace::screenRect(const QString& id) const { auto* c = s_.control(id); return c ? toScreen({c->x, c->y, c->w, c->h}) : QRectF(); }
QString Workspace::controlAt(const QPointF& p) const {
  const auto& v = s_.layout().controls;
  for (bool back : {false, true})
    for (auto i = v.rbegin(); i != v.rend(); ++i)
      if ((i->type == ControlType::Background) == back && !(back && mode_ == PerformMode) && QRectF(i->x, i->y, i->w, i->h).contains(p)) return q(i->uid);
  return {};
}

std::vector<std::string> Workspace::pdfs() const {   // on the stage now, in layout order
  std::vector<std::string> out; const auto path = s_.nodePath();
  for (auto& c : s_.layout().controls) if (c.type == ControlType::Background) {
    std::string f = c.image; for (auto* n : path) if (auto i = n->attributes.find(c.uid); i != n->attributes.end() && (n == path.front() || i->second.overrides) && !i->second.image.empty()) f = i->second.image;
    if (pdfPages(f) > 0 && std::find(out.begin(), out.end(), f) == out.end()) out.push_back(f);
  }
  return out;
}
void Workspace::turnPages(int by, float to) { for (auto& f : pdfs()) { const int last = pdfPages(f) - 1; pdfPage(f) = std::clamp(by ? pdfPage(f) + by : int(std::lround(to * float(last))), 0, last); } update(); }   // ponytail: all PDFs turn together; an object number in Mapping::index if somebody needs two
ControlView Workspace::view(const ScreenControl& c) const {
  ControlView v; const auto path = s_.nodePath(); const auto& e = s_.engine;
  v.color = c.color ? swatch(c.color) : accent; v.textColor = c.textColor ? swatch(c.textColor) : text;
  v.label = q(c.label); v.image = {}; std::string image = c.image; bool named = !c.label.empty(); QString words = q(c.text);
  for (auto* n : path)
    if (auto i = n->attributes.find(c.uid); i != n->attributes.end() && (n == path.front() || i->second.overrides)) {
      const auto& a = i->second;
      if (!a.label.empty()) { v.label = q(a.label); named = true; }
      if (a.color >= 0) v.color = swatch(a.color);
      if (!a.text.empty()) words = q(a.text);
      if (!a.image.empty()) image = a.image;
      v.hidden = a.hidden;
    }
  const auto* maps = effectiveMappings(path, c.uid); const Mapping* m = maps && !maps->empty() ? &maps->front() : nullptr;
  v.mapped = m;
  v.value = e.controlValue(c.uid); if (c.showHardware) if (const float hw = e.hardwareValue(c.uid); hw >= 0) v.value = hw;
  v.text = c.type == ControlType::Smart && !m ? QString() : q(e.controlText(c.uid));
  if (m && m->kind == Mapping::DoAction && m->action == Action::ImagePage) for (auto& f : pdfs()) { const int n = pdfPages(f); v.value = n > 1 ? float(pdfPage(f)) / float(n - 1) : 0; v.text = tr("Page %1 of %2").arg(pdfPage(f) + 1).arg(n); break; }
  v.wrap = m && m->kind == Mapping::DoAction && m->action == Action::PatchNotes;
  if (!named) { const QString target = q(e.controlTarget(c.uid)); v.label = !target.isEmpty() ? target : m ? s_.mappingName(*m) : q(c.name); }
  switch (c.type) {
    case ControlType::Text: v.text = words; break;
    case ControlType::Background: if (!image.empty()) { v.image = picture(image); } break;
    case ControlType::MidiActivity: v.value = e.midiActive(c.hw.device, c.hw.channel); v.color = on; break;
    case ControlType::Smart:
      if (m && m->kind == Mapping::DoAction) v.toggle = true;
      else if (m && m->kind == Mapping::Plugin) { v.toggle = m->paramId == -1; if (auto p = e.processor(m->strip, m->slot)) for (int i = 0; i < p->paramCount(); ++i) if (auto k = p->paramInfo(i); k.id == m->paramId) v.toggle = k.stepped && k.max - k.min == 1; }
      else if (m) v.toggle = m->param == StripParam::Mute || m->param == StripParam::Solo;
      if (v.toggle) v.text = v.label;
      break;
    case ControlType::MeterV: case ControlType::MeterH: case ControlType::Vu: {
      const Strip* st = m && m->kind == Mapping::Strip ? findStrip(s_.root(), m->strip) : nullptr;
      if (st && st->type != StripType::Master) e.stripMeter(st->uid, v.peak); else if (!m || st) e.masterMeter(v.peak); else v.peak[0] = v.peak[1] = posToGain(v.value);
      auto& s = seen_[c.uid];
      for (int i = 0; i < 2; ++i) { v.peak[i] = std::max(gainToPos(v.peak[i]), s.peak[i] - 0.03f); v.hold[i] = std::max(v.peak[i], s.hold[i] - 0.006f); }
      break;
    }
    case ControlType::Keyboard: {
      v.held = e.heldNotes(c.uid);
      for (auto* n : path) for (auto& st : n->strips) if (st->type == StripType::Instrument || st->type == StripType::External) v.layers.push_back({q(st->name), swatch(st->color), st->keyLow, st->keyHigh});
      break;
    }
    case ControlType::Waveform:
      if (m && m->kind == Mapping::Plugin) if (auto i = e.playback(m->strip, m->slot); i.valid) {
        v.peaks = filePeaks(i.file); v.pos = i.length > 0 ? i.position / i.length : 0; v.length = i.length; v.bar = i.bar; for (auto& k : i.markers) v.marks.push_back(i.length > 0 ? k.second / i.length : 0);
        v.text = QFileInfo(q(i.file)).fileName();
      }
      break;
    case ControlType::Selector: {
      const std::string now = e.currentPatch(); int n = 0;
      if (m && m->kind == Mapping::DoAction && m->action == Action::ImagePage) {   // a table of contents for the PDF
        for (auto& f : pdfs()) { const int all = pdfPages(f); for (int i = 0; i < all; ++i) v.items.push_back({tr("Page %1").arg(i + 1), QString::number(i + 1), v.color, "@" + std::to_string(all > 1 ? double(i) / (all - 1) : 0), i == pdfPage(f), false}); break; }
        break;
      }
      if (c.markers && m && m->kind == Mapping::Plugin) {
        const auto i = e.playback(m->strip, m->slot);
        for (auto& k : i.markers) v.items.push_back({q(k.first), QString::number(++n), v.color, "@" + std::to_string(k.second / std::max(1e-9, i.length)), i.position >= k.second && (n == int(i.markers.size()) || i.position < i.markers[n].second), false});
        break;
      }
      const auto live = s_.livePath(); const Node* set = live.size() > 2 ? live[1] : nullptr;
      std::function<void(const Node&, int)> walk = [&](const Node& k, int inherited) {
        if (k.skip) return;
        const int col = k.color ? k.color : inherited; const bool inSet = k.kind == Node::Set && &k == set;
        if (k.kind == Node::Set) (c.dualColumn ? v.sets : v.items).push_back({q(k.name), {}, swatch(col), k.uid, c.dualColumn && inSet, true});
        if (k.kind == Node::Set && !c.dualColumn && !c.viewSets) v.items.pop_back();
        if (k.kind == Node::Patch) { ++n; v.items.push_back({q(k.name), QString::number(k.hasProgram ? k.program + counting().programs : n), swatch(col), k.uid, k.uid == now, false}); }
        for (auto& ch : k.children) { if (c.dualColumn && k.kind == Node::Set && !inSet) { if (!ch->skip) ++n; continue; } walk(*ch, col); }
      };
      walk(s_.root(), 0); break;
    }
    default: break;
  }
  return v;
}

static int rowNow(const ControlView& v) { for (size_t i = 0; i < v.items.size(); ++i) if (v.items[i].current) return int(i); return -1; }
void Workspace::tick() {
  if (!isVisible()) return;
  if (learning_) update();
  for (auto& c : s_.layout().controls) {
    auto i = seen_.find(c.uid); if (i == seen_.end()) continue;
    auto& s = i->second; bool dirty = false;
    switch (c.type) {
      case ControlType::Text: case ControlType::Background: continue;
      case ControlType::Selector: if (!c.markers) continue; dirty = rowNow(view(c)) != s.row; break;
      case ControlType::Keyboard: dirty = s_.engine.heldNotes(c.uid) != s.held; break;
      case ControlType::MeterV: case ControlType::MeterH: case ControlType::Vu: { const auto v = view(c); dirty = std::fabs(v.peak[0] - s.peak[0]) + std::fabs(v.peak[1] - s.peak[1]) + std::fabs(v.hold[0] - s.hold[0]) + std::fabs(v.hold[1] - s.hold[1]) > 1e-4; break; }
      case ControlType::Waveform: { const auto v = view(c); dirty = v.pos != s.pos || (v.peaks != nullptr) != (s.value > 0); break; }
      case ControlType::MidiActivity: dirty = s_.engine.midiActive(c.hw.device, c.hw.channel) != (s.value > 0); break;
      default: dirty = s_.engine.controlValue(c.uid) != s.value || q(s_.engine.controlText(c.uid)) != s.text;
    }
    if (dirty) update(toScreen({c.x, c.y, c.w, c.h}).toAlignedRect().adjusted(-3, -3, 3, 3));
  }
}

void Workspace::paintEvent(QPaintEvent* ev) {
  QPainter p(this); p.fillRect(ev->rect(), line); p.setRenderHint(QPainter::Antialiasing);
  const auto& l = s_.layout(); const QRectF board = toScreen({0, 0, l.width, l.height}); const double k = scale();
  p.fillRect(board, bg); p.save(); p.setClipRect(board.adjusted(-1, -1, 1, 1), Qt::IntersectClip); p.translate(board.topLeft()); p.scale(k, k);
  const QRectF dirty((QPointF(ev->rect().topLeft()) - board.topLeft()) / k, QSizeF(ev->rect().size()) / k);
  for (bool back : {true, false}) for (auto& c : l.controls) {
    const QRectF r(c.x, c.y, c.w, c.h);
    if ((c.type == ControlType::Background) != back || !dirty.intersects(r.adjusted(-4, -4, 4, 4))) continue;
    const auto v = view(c);
    seen_[c.uid] = {c.type == ControlType::Waveform ? float(v.peaks != nullptr) : v.value, q(s_.engine.controlText(c.uid)), v.held, {v.peak[0], v.peak[1]}, {v.hold[0], v.hold[1]}, v.pos, c.type == ControlType::Selector ? rowNow(v) : -1};
    if (v.hidden && mode_ != LayoutMode) continue;
    if (v.hidden) p.setOpacity(0.35);
    paintControl(p, c, v); p.setOpacity(1);
  }
  p.restore();
  if (mode_ == PerformMode) return;
  p.setBrush(Qt::NoBrush);
  for (auto& id : s_.controls()) { const QRectF r = screenRect(id); if (r.isNull()) continue; const bool lit = learning_ && (s_.now() / 350) % 2; p.setPen(QPen(lit ? warn : accent, learning_ ? 2.5 : 1.5, learning_ ? Qt::DashLine : Qt::SolidLine)); p.drawRect(r.adjusted(-2, -2, 2, 2)); }
  if (mode_ == LayoutMode && !s_.controls().isEmpty()) {
    const QRectF r = toScreen(selectionRect()); p.setPen(QPen(line, 1)); p.setBrush(accent);
    for (int i = 0; i < 8; ++i) { static const double fx[] = {0, .5, 1, 1, 1, .5, 0, 0}, fy[] = {0, 0, 0, .5, 1, 1, 1, .5}; p.drawRect(QRectF(r.left() + r.width() * fx[i] - 4, r.top() + r.height() * fy[i] - 4, 8, 8)); }
  }
  p.setPen(QPen(on, 1)); for (auto& g : guides_) p.drawLine(toScreen(QRectF(g.p1(), QSizeF())).topLeft(), toScreen(QRectF(g.p2(), QSizeF())).topLeft());
  if (drag_ == Band) { p.setPen(QPen(accent, 1, Qt::DashLine)); p.setBrush(QColor(accent.red(), accent.green(), accent.blue(), 30)); p.drawRect(toScreen(QRectF(start_, band_).normalized())); }
  if (learning_) { const QString t = s_.controls().isEmpty() ? tr("Learning: pick a control, then move a knob, fader or key on your hardware") : tr("Learning %1: move it on your hardware").arg(q(s_.control(s_.controls().last()) ? s_.control(s_.controls().last())->name : ""));
    const QRectF r(8, 8, fontMetrics().horizontalAdvance(t) + 24, 26); p.fillRect(r, warn); p.setPen(line); p.drawText(r, Qt::AlignCenter, t); }
}

// ---------------------------------------------------------------- playing
void Workspace::note(const std::string& kb, int n, int vel) { s_.engine.midi({kb, uint8_t(vel ? 0x90 : 0x80), uint8_t(n), uint8_t(vel)}); }
void Workspace::playPress(const ScreenControl& c, QPointF p, Qt::KeyboardModifiers mods) {
  const float h = std::max(1.f, c.h), fy = 1 - float(p.y() - c.y) / h;
  startValue_ = s_.engine.controlValue(c.uid);
  if (mods & Qt::AltModifier) { s_.engine.resetControl(c.uid); drag_ = None; return; }
  switch (c.type) {
    case ControlType::Keyboard: { const auto k = keysOf(c); note_ = k.at(p); if (note_ >= 0) note(c.uid, note_, std::clamp(int(40 + 87 * (p.y() - k.area.top()) / k.rect(note_).height()), 1, 127)); break; }
    case ControlType::Selector: {
      const auto v = view(c);
      for (bool left : {true, false}) { const auto& items = left ? v.sets : v.items; const int first = firstRow(c, items);
        for (int i = 0; i < c.items && first + i < int(items.size()); ++i) if (rowRect(c, i, left).contains(p)) {
          const auto& it = items[first + i];
          if (it.uid[0] == '@') { s_.engine.setControl(c.uid, std::stof(it.uid.substr(1))); return; }
          auto path = pathTo(s_.root(), it.uid); if (path.empty()) return;
          const auto ps = patches(*path.back()); if (!ps.empty()) s_.selectNode(std::string(ps[0]->uid)); return; } }
      break;
    }
    case ControlType::DrumPad: s_.engine.setControl(c.uid, 1, std::clamp(1 - std::fabs(fy - .5f), .3f, 1.f)); break;
    case ControlType::Button: case ControlType::FootSwitch: case ControlType::Sustain: s_.engine.setControl(c.uid, isMomentary(c) ? 1.f : startValue_ >= .5f ? 0.f : 1.f); break;
    case ControlType::Smart: if (view(c).toggle) { s_.engine.setControl(c.uid, startValue_ >= .5f ? 0.f : 1.f); drag_ = None; } break;
    case ControlType::Waveform: s_.engine.setControl(c.uid, std::clamp(float((p.x() - c.x) / c.w), 0.f, 1.f)); break;
    default: break;
  }
}
void Workspace::playMove(const ScreenControl& c, QPointF p, Qt::KeyboardModifiers mods) {
  const double fine = mods & Qt::ShiftModifier ? .15 : 1; float v = startValue_;
  switch (c.type) {
    case ControlType::Keyboard: { const int n = keysOf(c).at(p); if (n == note_) return; if (note_ >= 0) note(c.uid, note_, 0); note_ = n; if (n >= 0) note(c.uid, n, 90); return; }
    case ControlType::Knob: case ControlType::DirectionalKnob: case ControlType::Smart: v += float((start_.y() - p.y() + (p.x() - start_.x()) * .5) * scale() / 160 * fine); break;
    case ControlType::FaderV: case ControlType::ModWheel: case ControlType::PitchWheel: case ControlType::FootPedal: v += float((start_.y() - p.y()) / std::max(20.f, c.h * .7f) * fine); break;
    case ControlType::Drawbar: v += float((p.y() - start_.y()) / std::max(20.f, c.h * .8f) * fine); break;
    case ControlType::FaderH: v += float((p.x() - start_.x()) / std::max(20.f, c.w - 28) * fine); break;
    case ControlType::Waveform: v = float((p.x() - c.x) / c.w); break;
    default: return;
  }
  s_.engine.setControl(c.uid, std::clamp(v, 0.f, 1.f));
  if (auto* m = effectiveMappings(s_.nodePath(), c.uid); m && !m->empty()) s_.touch(m->front());
}

void Workspace::select(const QString& hit, bool add) {
  QStringList l = add ? s_.controls() : QStringList();
  if (!hit.isEmpty()) {
    QStringList with{hit};
    if (auto* c = s_.control(hit); c && mode_ == LayoutMode && !c->group.empty()) for (auto& o : s_.layout().controls) if (o.group == c->group && q(o.uid) != hit) with.prepend(q(o.uid));
    if (add && l.contains(hit)) for (auto& w : with) l.removeAll(w); else for (auto& w : with) { l.removeAll(w); l << w; }
  }
  s_.selectControls(l);
}
QRectF Workspace::selectionRect() const { QRectF r; for (auto& id : s_.controls()) if (auto* c = s_.control(id)) r |= QRectF(c->x, c->y, c->w, c->h); return r; }
int Workspace::handleAt(QPointF p) const {
  if (s_.controls().isEmpty()) return -1;
  const QRectF r = selectionRect(); const double t = 7 / scale();
  static const double fx[] = {0, .5, 1, 1, 1, .5, 0, 0}, fy[] = {0, 0, 0, .5, 1, 1, 1, .5};
  for (int i = 0; i < 8; ++i) if (QRectF(r.left() + r.width() * fx[i] - t, r.top() + r.height() * fy[i] - t, 2 * t, 2 * t).contains(p)) return i;
  return -1;
}
void Workspace::mousePressEvent(QMouseEvent* e) {
  if (e->button() != Qt::LeftButton) return;
  start_ = band_ = toLayout(e->position()); const bool add = e->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier); const QString hit = controlAt(start_);
  if (mode_ == LayoutMode) {
    handle_ = handleAt(start_); ++serial_;
    late_ = handle_ < 0 && add && s_.controls().contains(hit) ? hit : QString();   // taken out of the selection only if it is not dragged
    alone_ = {}; if (auto* c = s_.control(hit); c && handle_ < 0 && e->modifiers() == Qt::ControlModifier && !c->group.empty()) alone_ = hit;   // dragged with Ctrl: this one without its group
    if (handle_ < 0 && late_.isEmpty() && (hit.isEmpty() || add || !s_.controls().contains(hit))) select(hit, add);
    if (handle_ < 0 && hit.isEmpty()) { drag_ = Band; return; }
    if (handle_ < 0 && (e->modifiers() & Qt::AltModifier)) layout::duplicate(s_, 0);
    drag_ = handle_ >= 0 ? Resize : Move; startRect_ = selectionRect(); startRects_.clear();
    for (auto& id : s_.controls()) if (auto* c = s_.control(id)) startRects_[c->uid] = {c->x, c->y, c->w, c->h};
    return;
  }
  if (mode_ == EditMode) select(hit, false);
  if (hit.isEmpty()) return;
  active_ = hit; drag_ = Play;
  if (auto* c = s_.control(hit)) { const auto copy = *c; playPress(copy, start_, e->modifiers()); }
  update();
}
void Workspace::mouseMoveEvent(QMouseEvent* e) {
  const QPointF p = toLayout(e->position());
  if (drag_ == None) {
    if (mode_ == LayoutMode) { static const Qt::CursorShape sh[] = {Qt::SizeFDiagCursor, Qt::SizeVerCursor, Qt::SizeBDiagCursor, Qt::SizeHorCursor}; const int h = handleAt(p); setCursor(h >= 0 ? sh[h % 4] : Qt::ArrowCursor); }
    else setCursor(Qt::ArrowCursor);
    if (auto* c = s_.control(controlAt(p)); c && mode_ != PerformMode) setToolTip(q(c->name)); else setToolTip({});
    return;
  }
  if (drag_ == Play) { if (auto* c = s_.control(active_)) { const auto copy = *c; playMove(copy, p, e->modifiers()); } return; }
  if (drag_ == Band) { band_ = p; update(); return; }
  QPointF d = p - start_; guides_.clear();
  if ((d * scale()).manhattanLength() < 3 && !s_.undoName().startsWith(tr("Move"))) return;
  if (!alone_.isEmpty()) { s_.selectControls({alone_}); alone_.clear(); startRect_ = selectionRect(); startRects_.clear(); for (auto& id : s_.controls()) if (auto* c = s_.control(id)) startRects_[c->uid] = {c->x, c->y, c->w, c->h}; }
  const auto& l = s_.layout(); QRectF to = startRect_;
  late_.clear();
  const bool line = drag_ == Move && (e->modifiers() & Qt::ShiftModifier), flat = std::fabs(d.x()) >= std::fabs(d.y()); if (line) (flat ? d.ry() : d.rx()) = 0;   // along one axis
  if (drag_ == Move) to.translate(d);
  else {
    if (handle_ == 0 || handle_ >= 6) to.setLeft(std::min(to.right() - 12, to.left() + d.x())); if (handle_ >= 2 && handle_ <= 4) to.setRight(std::max(to.left() + 12, to.right() + d.x()));
    if (handle_ <= 2) to.setTop(std::min(to.bottom() - 12, to.top() + d.y())); if (handle_ >= 4 && handle_ <= 6) to.setBottom(std::max(to.top() + 12, to.bottom() + d.y()));
  }
  if (!(e->modifiers() & Qt::ControlModifier)) {   // snap to the edges and centres of the other controls and of the board
    std::vector<double> xs{0, l.width / 2, l.width}, ys{0, l.height / 2, l.height};
    for (auto& c : l.controls) if (!startRects_.count(c.uid) && c.type != ControlType::Background) { for (double f : {0., .5, 1.}) { xs.push_back(c.x + c.w * f); ys.push_back(c.y + c.h * f); } }
    auto best = [&](const std::vector<double>& at, std::initializer_list<double> mine, double& off, double& where) { double b = 6 / scale(); bool ok = false; for (double m : mine) for (double a : at) if (std::fabs(a - m) < b) { b = std::fabs(a - m); off = a - m; where = a; ok = true; } return ok; };
    double off = 0, at = 0;
    if (drag_ == Move) {
      if ((!line || flat) && best(xs, {to.left(), to.center().x(), to.right()}, off, at)) { to.translate(off, 0); guides_.push_back({at, 0, at, l.height}); }
      if ((!line || !flat) && best(ys, {to.top(), to.center().y(), to.bottom()}, off, at)) { to.translate(0, off); guides_.push_back({0, at, l.width, at}); }
    } else {
      const bool left = handle_ == 0 || handle_ >= 6, right = handle_ >= 2 && handle_ <= 4, top = handle_ <= 2, bottom = handle_ >= 4 && handle_ <= 6;
      if ((left || right) && best(xs, {left ? to.left() : to.right()}, off, at)) { left ? to.setLeft(at) : to.setRight(at); guides_.push_back({at, 0, at, l.height}); }
      if ((top || bottom) && best(ys, {top ? to.top() : to.bottom()}, off, at)) { top ? to.setTop(at) : to.setBottom(at); guides_.push_back({0, at, l.width, at}); }
    }
  }
  if (drag_ == Resize && (e->modifiers() & Qt::ShiftModifier) && startRect_.height() > 0) to.setHeight(to.width() * startRect_.height() / startRect_.width());
  if (drag_ == Move) { to.moveLeft(std::clamp(to.left(), 0., std::max(0., l.width - to.width()))); to.moveTop(std::clamp(to.top(), 0., std::max(0., l.height - to.height()))); }
  const double kx = to.width() / startRect_.width(), ky = to.height() / startRect_.height();
  s_.edit(drag_ == Move ? tr("Move controls") : tr("Resize controls"), [&] {
    for (auto& c : s_.layout().controls) if (auto i = startRects_.find(c.uid); i != startRects_.end()) {
      const QRectF& r = i->second; c.x = float(to.left() + (r.left() - startRect_.left()) * kx); c.y = float(to.top() + (r.top() - startRect_.top()) * ky); c.w = float(r.width() * kx); c.h = float(r.height() * ky); }
  }, QString("#drag%1").arg(serial_));
}
void Workspace::mouseReleaseEvent(QMouseEvent*) {
  if (drag_ == Play) if (auto* c = s_.control(active_)) {
    const auto id = c->uid;
    if (c->type == ControlType::Keyboard && note_ >= 0) note(id, note_, 0);
    else if (c->type == ControlType::PitchWheel) s_.engine.setControl(id, .5f);
    else if (c->type == ControlType::DrumPad || ((c->type == ControlType::Button || c->type == ControlType::FootSwitch || c->type == ControlType::Sustain) && isMomentary(*c))) s_.engine.setControl(id, 0);
    note_ = -1;
  }
  if (drag_ == Move && !late_.isEmpty()) select(late_, true);
  late_.clear();
  if (drag_ == Band) { QStringList l; const QRectF r = QRectF(start_, band_).normalized(); if (r.width() > 3) { for (auto& c : s_.layout().controls) if (c.type != ControlType::Background && r.intersects({c.x, c.y, c.w, c.h})) l << q(c.uid); s_.selectControls(l); } }
  drag_ = None; guides_.clear(); update();
}
void Workspace::wheelEvent(QWheelEvent* e) {
  auto* c = s_.control(controlAt(toLayout(e->position())));
  if (mode_ == LayoutMode || !c || c->type == ControlType::Keyboard || c->type == ControlType::Selector || c->type == ControlType::Background) { e->ignore(); return; }
  s_.engine.setControl(c->uid, std::clamp(s_.engine.controlValue(c->uid) + e->angleDelta().y() / 120.f * (e->modifiers() & Qt::ShiftModifier ? .005f : .03f), 0.f, 1.f)); update();
}
void Workspace::contextMenuEvent(QContextMenuEvent* e) {
  if (mode_ == PerformMode) return;
  const QString hit = controlAt(toLayout(e->pos())); if (!s_.controls().contains(hit)) select(hit, false);
  emit menuWanted(e->globalPos());
}
void Workspace::keyPressEvent(QKeyEvent* e) {
  const int dx = (e->key() == Qt::Key_Right) - (e->key() == Qt::Key_Left), dy = (e->key() == Qt::Key_Down) - (e->key() == Qt::Key_Up);
  if (mode_ == PerformMode || (!dx && !dy) || e->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) { QWidget::keyPressEvent(e); return; }
  if (mode_ == LayoutMode) {
    const float k = e->modifiers() & Qt::ShiftModifier ? 10 : 1;
    if (!s_.controls().isEmpty()) s_.edit(tr("Nudge controls"), [&] { for (auto& id : s_.controls()) if (auto* c = s_.control(id)) { c->x += dx * k; c->y += dy * k; } }, "nudge");
    return;
  }
  const auto& v = s_.layout().controls; if (v.empty()) return;
  int at = -1; for (size_t i = 0; i < v.size(); ++i) if (s_.controls().contains(q(v[i].uid))) at = int(i);
  if (dx) s_.selectControls({q(v[(at + dx + int(v.size()) * 2) % v.size()].uid)});
  else if (at >= 0) { s_.engine.setControl(v[at].uid, std::clamp(s_.engine.controlValue(v[at].uid) - dy * (e->modifiers() & Qt::ShiftModifier ? .1f : .01f), 0.f, 1.f)); update(); }
}
void Workspace::dragEnterEvent(QDragEnterEvent* e) { if (e->mimeData()->hasFormat(layout::kMime)) e->acceptProposedAction(); }
void Workspace::dropEvent(QDropEvent* e) { if (!e->mimeData()->hasFormat(layout::kMime)) return; layout::add(s_, dragged, toLayout(e->position())); setFocus(); e->acceptProposedAction(); }

}  // namespace osg::ui
