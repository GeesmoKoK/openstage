#include <algorithm>
#include <functional>
#include <set>
#include "format/concert_file.h"
#include "workspace.h"

namespace osg::ui::layout {

static std::vector<ScreenControl*> picked(Session& s) { std::vector<ScreenControl*> v; for (auto& id : s.controls()) if (auto* c = s.control(id)) v.push_back(c); return v; }

void add(Session& s, std::vector<ScreenControl> v, QPointF at) {
  if (v.empty()) return;
  QRectF r; for (auto& c : v) r |= QRectF(c.x, c.y, c.w, c.h);
  auto& l = s.layout(); QPointF to = at - QPointF(r.width(), r.height()) / 2;
  to.setX(std::clamp(to.x(), 0., std::max(0., l.width - r.width()))); to.setY(std::clamp(to.y(), 0., std::max(0., l.height - r.height())));
  const std::string g = v.size() > 1 ? newUid() : ""; QStringList ids;
  for (auto& c : v) {
    c.uid = newUid(); c.group = g; c.x += float(to.x() - r.left()); c.y += float(to.y() - r.top()); ids << q(c.uid);
    const std::string base = c.name; int n = 1; auto taken = [&](const std::string& t) { return std::any_of(l.controls.begin(), l.controls.end(), [&](auto& o) { return o.name == t; }) || std::any_of(v.begin(), v.end(), [&](auto& o) { return &o != &c && o.name == t; }); };
    while (taken(c.name)) c.name = base + " " + std::to_string(++n);
  }
  s.edit(QObject::tr("Add %1").arg(v.size() == 1 ? q(v[0].name) : QObject::tr("group")), [&] { for (auto& c : v) s.layout().controls.push_back(c); });
  s.selectControls(ids);
}

void align(Session& s, const QString& how) {
  auto v = picked(s); if (v.size() < 2) return;
  QRectF r; for (auto* c : v) r |= QRectF(c->x, c->y, c->w, c->h);
  s.edit(QObject::tr("Align controls"), [&] {
    if (how == "dh" || how == "dv") {
      const bool h = how == "dh"; float ScreenControl::*pos = h ? &ScreenControl::x : &ScreenControl::y, ScreenControl::*len = h ? &ScreenControl::w : &ScreenControl::h;
      std::sort(v.begin(), v.end(), [&](auto* a, auto* b) { return a->*pos < b->*pos; });
      float used = 0; for (auto* c : v) used += c->*len;
      const float gap = (float(h ? r.width() : r.height()) - used) / (v.size() - 1); float at = float(h ? r.left() : r.top());
      for (auto* c : v) { c->*pos = at; at += c->*len + gap; }
      return;
    }
    for (auto* c : v) {
      if (how == "al") c->x = float(r.left()); else if (how == "ar") c->x = float(r.right()) - c->w; else if (how == "ac") c->x = float(r.center().x()) - c->w / 2;
      else if (how == "at") c->y = float(r.top()); else if (how == "ab") c->y = float(r.bottom()) - c->h; else if (how == "am") c->y = float(r.center().y()) - c->h / 2;
    }
  });
}
void group(Session& s) { if (picked(s).size() > 1) s.edit(QObject::tr("Group controls"), [&] { const auto g = newUid(); for (auto* c : picked(s)) c->group = g; }); }
void ungroup(Session& s) { if (!picked(s).empty()) s.edit(QObject::tr("Ungroup controls"), [&] { for (auto* c : picked(s)) c->group.clear(); }); }
void duplicate(Session& s, float shift) {
  std::vector<ScreenControl> v; QRectF r; for (auto* c : picked(s)) { v.push_back(*c); r |= QRectF(c->x, c->y, c->w, c->h); }
  for (auto& c : v) c.hw.type = c.type == ControlType::Keyboard ? c.hw.type : Assignment::None;   // two controls on one knob is never wanted
  add(s, v, r.center() + QPointF(shift, shift));
}
void remove(Session& s) {
  const auto ids = s.controls(); if (ids.isEmpty()) return;
  s.edit(QObject::tr("Delete controls"), [&] { std::erase_if(s.layout().controls, [&](auto& c) { return ids.contains(q(c.uid)); }); });
}
static std::optional<ScreenControl> lifted;
void lift(Session& s) { if (auto v = picked(s); !v.empty()) lifted = *v.back(); }
bool canStamp() { return lifted.has_value(); }
void stamp(Session& s) {
  if (!lifted || picked(s).empty()) return;
  s.edit(QObject::tr("Stamp settings"), [&] {
    for (auto* c : picked(s)) { ScreenControl n = *lifted; n.uid = c->uid; n.name = c->name; n.group = c->group; n.x = c->x; n.y = c->y; n.type = c->type; n.hw = c->hw; n.label = c->label; n.text = c->text; if (c->type == ControlType::Keyboard && lifted->type != c->type) { n.keys = c->keys; n.lowKey = c->lowKey; } *c = n; }
  });
}
void aspect(Session& s, float w, float h) {
  s.edit(QObject::tr("Change stage proportions"), [&] { auto& l = s.layout(); const float kx = w / l.width, ky = h / l.height; for (auto& c : l.controls) { c.x *= kx; c.w *= kx; c.y *= ky; c.h *= ky; } l.width = w; l.height = h; });
}
static std::vector<ScreenControl> clip;
void copy(Session& s) { if (auto v = picked(s); !v.empty()) { clip.clear(); for (auto* c : v) clip.push_back(*c); } }
void paste(Session& s) {
  auto v = clip; QRectF r; for (auto& c : v) r |= QRectF(c.x, c.y, c.w, c.h);
  for (auto& c : v) if (c.type != ControlType::Keyboard) for (auto& o : s.layout().controls) if (o.hw.type == c.hw.type && o.hw.number == c.hw.number && o.hw.channel == c.hw.channel && o.hw.device == c.hw.device) { c.hw.type = Assignment::None; break; }   // two controls on one knob is never wanted
  add(s, v, r.center() + QPointF(30, 30));
}
bool importFile(Session& s, const QString& path, QString* error, int* lost) {
  Layout in; std::string err;
  if (!readLayout(path.toStdString(), in, &err)) { if (error) *error = q(err); return false; }
  s.edit(QObject::tr("Import layout"), [&] {
    auto& l = s.layout();
    std::set<std::string> used; std::set<size_t> met;   // mappings stay with controls of the same name, then with the next one of the same type
    for (const bool named : {true, false}) for (size_t i = 0; i < in.controls.size(); ++i) for (auto& o : l.controls) {
      auto& c = in.controls[i]; if (used.count(o.uid) || met.count(i) || o.type != c.type || (named && o.name != c.name)) continue;
      c.uid = o.uid; used.insert(o.uid); met.insert(i); break;
    }
    if (lost) { std::set<std::string> gone; std::function<void(Node&)> walk = [&](Node& n) { for (auto& o : l.controls) if (auto m = n.mappings.find(o.uid); !used.count(o.uid) && m != n.mappings.end() && !m->second.empty()) gone.insert(o.uid); for (auto& k : n.children) walk(*k); }; walk(s.root()); *lost = int(gone.size()); }
    l = in;
  });
  return true;
}

std::vector<std::vector<ScreenControl>> readyGroups(QStringList* names) {
  std::vector<std::vector<ScreenControl>> out;
  auto row = [&](const QString& title, ControlType t, int n, int perRow, float w, float h, float gap) {
    std::vector<ScreenControl> v; for (int i = 0; i < n; ++i) { auto c = defaultControl(t); c.w = w; c.h = h; c.x = (i % perRow) * (w + gap); c.y = (i / perRow) * (h + gap); c.name += " " + std::to_string(i + 1); v.push_back(c); }
    out.push_back(v); if (names) *names << title;
  };
  row(QObject::tr("8 knobs"), ControlType::Knob, 8, 8, 110, 140, 14); row(QObject::tr("8 faders"), ControlType::FaderV, 8, 8, 80, 300, 14); row(QObject::tr("9 drawbars"), ControlType::Drawbar, 9, 9, 66, 300, 10);
  row(QObject::tr("16 pads"), ControlType::DrumPad, 16, 4, 140, 140, 12); row(QObject::tr("4 switches"), ControlType::FootSwitch, 4, 4, 120, 150, 24); row(QObject::tr("8 buttons"), ControlType::Button, 8, 4, 150, 80, 12);
  std::vector<ScreenControl> k{defaultControl(ControlType::PitchWheel), defaultControl(ControlType::ModWheel), defaultControl(ControlType::Keyboard)}; k[1].x = 90; k[2].x = 190; k[2].w = 1000; out.push_back(k); if (names) *names << QObject::tr("Keyboard with wheels");
  return out;
}

}  // namespace osg::ui::layout
