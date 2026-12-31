// The model as JSON: compares two versions of an object and holds what the file format itself cannot (openstage.json).
#pragma once
#include <QByteArray>
#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <type_traits>
#include "model/concert.h"

namespace osg::extra {

using json = nlohmann::json;

// One list of fields per struct: name, member, smallest and largest accepted value. A visitor writes, reads or clamps them.
template <class F> void fields(Slot& s, F&& f) {
  f("id", s.id); f("name", s.name); f("preset", s.preset); f("bypass", s.bypass); f("params", s.params, -1e9, 1e9); f("state", s.state);
  f("file", s.file); f("sidechain", s.sidechain);
}
template <class F> void fields(Send& s, F&& f) { f("bus", s.bus, 0, 4096); f("level", s.level, 0, 16); f("mute", s.mute); f("mode", s.mode, 0, 2); }
template <class F> void fields(CcTransform& s, F&& f) { f("in", s.in, -2, 127); f("out", s.out, -2, 127); f("filter", s.filter); f("curve", s.curve); }
template <class F> void fields(Strip& s, F&& f) {
  f("uid", s.uid); f("name", s.name); f("inst", s.instId); f("type", s.type, 0, (int)StripType::Metronome); f("aliasOf", s.aliasOf); f("color", s.color, 0, 255);
  f("icon", s.icon); f("gain", s.gain, 0, 16); f("pan", s.pan, -1, 1); f("stereoPan", s.stereoPan); f("width", s.width, -1, 2); f("mute", s.mute); f("solo", s.solo);
  f("input", s.input, -1, 4096); f("inputStereo", s.inputStereo); f("output", s.output, -1, 4096); f("outputIsBus", s.outputIsBus); f("outputStereo", s.outputStereo);
  f("feedbackProtection", s.feedbackProtection); f("instrument", s.instrument); f("midiFx", s.midiFx); f("audioFx", s.audioFx); f("sends", s.sends);
  f("device", s.device); f("channel", s.channel, 0, 16); f("filterBend", s.filterBend); f("filterMod", s.filterMod); f("filterSustain", s.filterSustain);
  f("filterExpression", s.filterExpression); f("filterTouch", s.filterTouch); f("ignoreTuning", s.ignoreTuning); f("transpose", s.transpose, -127, 127);
  f("transforms", s.transforms); f("velocityCurve", s.velocityCurve); f("noteCurve", s.noteCurve); f("keyLow", s.keyLow, 0, 127); f("keyHigh", s.keyHigh, 0, 127);
  f("floatLow", s.floatLow, 0, 127); f("floatHigh", s.floatHigh, 0, 127); f("velLow", s.velLow, 0, 127); f("velHigh", s.velHigh, 0, 127);
  f("velLowOffset", s.velLowOffset, -127, 127); f("velHighOffset", s.velHighOffset, -127, 127); f("keyOverride", s.keyOverride, 0, 2); f("layerBypass", s.layerBypass);
  f("volumeCc", s.volumeCc); f("panCc", s.panCc); f("expressionCc", s.expressionCc); f("midiOut", s.midiOut); f("midiOutChannel", s.midiOutChannel, 0, 16);
  f("program", s.program, -1, 127); f("bankMsb", s.bankMsb, -1, 127); f("bankLsb", s.bankLsb, -1, 127); f("filterSysEx", s.filterSysEx); f("midiFile", s.midiFile); f("text", s.text); f("lent", s.lent);
}
template <class F> void fields(Mapping& s, F&& f) {
  f("kind", s.kind, 0, 3); f("strip", s.strip); f("param", s.param, 0, (int)StripParam::Program); f("index", s.index, 0, 4096); f("slot", s.slot, -1, 4096);
  f("paramId", s.paramId); f("action", s.action, 0, (int)Action::Count - 1); f("min", s.min, -1e9, 1e9); f("max", s.max, -1e9, 1e9); f("curve", s.curve);
  f("saved", s.saved, 0, 1); f("hasSaved", s.hasSaved); f("onPatch", s.onPatch, 0, 3); f("useVelocity", s.useVelocity); f("step", s.step, 0, 3); f("stepSize", s.stepSize, 0, 1);
}
template <class F> void fields(Assignment& s, F&& f) {
  f("device", s.device); f("channel", s.channel, 0, 16); f("type", s.type, 0, 5); f("number", s.number, 0, 16383); f("mode", s.mode, 0, 6);
  f("thruAuto", s.thruAuto); f("thruAlways", s.thruAlways); f("feedbackPort", s.feedbackPort);
}
template <class F> void fields(ScreenControl& s, F&& f) {
  f("name", s.name); f("type", s.type, 0, (int)ControlType::Count - 1); f("x", s.x, -1e5, 1e5); f("y", s.y, -1e5, 1e5); f("w", s.w, 0, 1e5); f("h", s.h, 0, 1e5);
  f("group", s.group); f("hw", s.hw); f("hwMove", s.hwMove, 0, 3); f("color", s.color, 0, 255); f("textColor", s.textColor, 0, 255); f("label", s.label);
  f("lines", s.lines, 0, 3); f("keys", s.keys, 1, 128); f("lowKey", s.lowKey, 0, 127); f("showLayers", s.showLayers); f("showHardware", s.showHardware); f("sensitivity", s.velocitySensitivity, -1, 1);
  f("viewSets", s.viewSets); f("dualColumn", s.dualColumn); f("markers", s.markers); f("items", s.items, 1, 512); f("hideRuler", s.hideRuler); f("text", s.text);
  f("fontSize", s.fontSize, 1, 1000); f("align", s.align, 0, 2); f("image", s.image); f("panel", s.panel, 0, 255); f("stretch", s.stretch);
}
template <class F> void fields(Attributes& s, F&& f) {
  f("overrides", s.overrides); f("label", s.label); f("color", s.color, -1, 255); f("text", s.text); f("image", s.image); f("hidden", s.hidden);
}
template <class F> void fields(InputTransform& s, F&& f) { f("device", s.device); f("channel", s.channel, 0, 16); f("cc", s.cc, 0, 127); f("to", s.to, -1, 127); }
template <class F> void fields(Node& s, F&& f) {
  f("name", s.name); f("icon", s.icon); f("color", s.color, 0, 255); f("skip", s.skip); f("expanded", s.expanded); f("mappings", s.mappings);
  f("attributes", s.attributes); f("inputTransforms", s.inputTransforms); f("hasTempo", s.hasTempo); f("tempo", s.tempo, 1, 1000);
  f("hasSignature", s.hasSignature); f("sigNum", s.sigNum, 1, 99); f("sigDen", s.sigDen, 1, 64); f("hasTuning", s.hasTuning); f("tuningMode", s.tuningMode, 0, 255);
  f("rootKey", s.rootKey, 0, 11); f("tuning", s.tuning, -1200, 1200); f("transpose", s.transpose, -127, 127); f("hasProgram", s.hasProgram);
  f("program", s.program, 0, 127); f("hasBank", s.hasBank); f("bank", s.bank, 0, 16383); f("defer", s.defer); f("instantSilence", s.instantSilence); f("text", s.text);
}
template <class F> void fields(ConcertDoc& d, F&& f) {
  auto& m = d.metronome;
  f("programChannel", d.programChannel, -1, 16); f("programDevice", d.programDevice); f("panLaw", d.panLaw, 0, 255); f("passUnmapped", d.passUnmapped);
  f("sendUnusedPrograms", d.sendUnusedPrograms); f("masterTuning", d.masterTuning, -1200, 1200); f("clickBar", m.bar); f("clickGroup", m.group);
  f("clickBeat", m.beat); f("clickDivision", m.division); f("barNote", m.barNote, 0, 127); f("groupNote", m.groupNote, 0, 127); f("beatNote", m.beatNote, 0, 127);
  f("divNote", m.divNote, 0, 127); f("barVel", m.barVel, 0, 127); f("groupVel", m.groupVel, 0, 127); f("beatVel", m.beatVel, 0, 127); f("divVel", m.divVel, 0, 127);
  f("divisionValue", m.divisionValue, 1, 64); f("clickGain", m.gain, 0, 16); f("clickPoly", m.poly); f("clickOutput", m.output, 0, 4096);
}

template <class T> concept Struct = requires(T& t) { fields(t, [](const char*, auto&, double = 0, double = 0) {}); };
inline bool ownBlock(const Bytes& b) { return b.size() > 148 && b[0] == 'U' && b[1] == 'C' && b[2] == 'u' && b[3] == 'A'; }  // a plug-in of the file format

template <class T> json enc(const T& v);
template <class A, class B> json enc(const std::pair<A, B>& p) { return json::array({enc(p.first), enc(p.second)}); }
template <class T> json enc(const T& v) {
  if constexpr (std::is_enum_v<T>) return (int)v;
  else if constexpr (std::is_same_v<T, Bytes>) return QByteArray((const char*)v.data(), (qsizetype)v.size()).toBase64().toStdString();
  else if constexpr (std::is_same_v<T, std::map<int, float>>) { json j = json::object(); for (auto& [k, x] : v) j[std::to_string(k)] = x; return j; }
  else if constexpr (requires { typename T::mapped_type; }) { json j = json::object(); for (auto& [k, x] : v) j[k] = enc(x); return j; }
  else if constexpr (Struct<T>) {
    json j = json::object();
    fields(const_cast<T&>(v), [&](const char* k, auto& x, double = 0, double = 0) {
      if constexpr (std::is_same_v<std::decay_t<decltype(x)>, Bytes>) if (x.empty() || ownBlock(x)) return;   // lives in the .cst
      j[k] = enc(x);
    });
    return j;
  }
  else if constexpr (std::is_arithmetic_v<T> || std::is_same_v<T, std::string>) return v;
  else { json j = json::array(); for (auto& x : v) j.push_back(enc(x)); return j; }
}

// Reads over what is there. Wrong types are ignored; numbers are clamped.
template <class T> void dec(const json& j, T& v, double lo = 0, double hi = 0) {
  if constexpr (std::is_same_v<T, bool>) { if (j.is_boolean()) v = j.get<bool>(); }
  else if constexpr (std::is_enum_v<T> || std::is_arithmetic_v<T>) {
    if (!j.is_number()) return;
    double d = j.get<double>(); if (!std::isfinite(d)) return;
    if (lo != hi) d = std::clamp(d, lo, hi); else d = std::clamp(d, -2147483647.0, 2147483647.0);
    if constexpr (std::is_enum_v<T>) v = (T)(int)d; else v = (T)d;
  }
  else if constexpr (std::is_same_v<T, std::string>) { if (j.is_string()) v = j.get<std::string>(); }
  else if constexpr (std::is_same_v<T, Bytes>) { if (j.is_string()) { const auto b = QByteArray::fromBase64(QByteArray::fromStdString(j.get<std::string>())); v.assign(b.begin(), b.end()); } }
  else if constexpr (std::is_same_v<T, std::map<int, float>>) {
    if (!j.is_object()) return;
    v.clear(); for (auto& [k, x] : j.items()) { float f = 0; dec(x, f, lo, hi); v[std::atoi(k.c_str())] = f; }
  }
  else if constexpr (requires { typename T::mapped_type; }) {
    if (!j.is_object()) return;
    T old; old.swap(v); for (auto& [k, x] : j.items()) { auto& e = v[k]; if (auto o = old.find(k); o != old.end()) e = std::move(o->second); dec(x, e, lo, hi); }
  }
  else if constexpr (Struct<T>) {
    if (!j.is_object()) return;
    fields(v, [&](const char* k, auto& x, double a = 0, double b = 0) { if (auto i = j.find(k); i != j.end()) dec(*i, x, a, b); });
  }
  else if constexpr (std::is_same_v<T, std::pair<float, float>>) { if (j.is_array() && j.size() == 2) { dec(j[0], v.first, 0, 1); dec(j[1], v.second, -4, 4); } }
  else if constexpr (std::is_same_v<T, std::vector<Mapping>>) {             // give each one the archive it had
    if (!j.is_array()) return;
    T old; old.swap(v);
    for (auto& x : j) {
      Mapping m; dec(x, m); const json now = enc(m);
      for (auto& o : old) if (!o.raw.empty() && enc(o) == now) { m.raw = std::move(o.raw); o.raw.clear(); break; }
      v.push_back(std::move(m));
    }
  }
  else {
    if (!j.is_array()) return;
    if constexpr (requires { v.resize(1); }) v.resize(j.size());            // elements keep what the JSON leaves out: a slot its block
    for (size_t n = 0; n < v.size() && n < j.size(); ++n) dec(j[n], v[n], lo, hi);
  }
}
template <class T> void clampAll(T& v) { dec(enc(v), v); }

// JSON merge patch from a to b. Numbers that only differ by rounding count as equal.
inline bool same(const json& a, const json& b) {
  if (a.is_number() && b.is_number()) { const double x = a.get<double>(), y = b.get<double>(); return std::abs(x - y) <= 1e-5 * std::max(1.0, std::abs(y)); }
  if (a.type() != b.type() || a.size() != b.size()) return false;
  if (a.is_array()) { for (size_t n = 0; n < a.size(); ++n) if (!same(a[n], b[n])) return false; return true; }
  if (a.is_object()) { for (auto& [k, x] : a.items()) if (auto i = b.find(k); i == b.end() || !same(x, *i)) return false; return true; }
  return a == b;
}
inline json diff(const json& a, const json& b) {
  if (!a.is_object() || !b.is_object()) return b;
  json r = json::object();
  for (auto& [k, x] : b.items()) if (auto i = a.find(k); i == a.end()) r[k] = x; else if (!same(*i, x)) r[k] = diff(*i, x);
  for (auto& [k, x] : a.items()) if (!b.contains(k)) r[k] = nullptr;
  return r;
}

}  // namespace osg::extra
