#include "controls.h"
#include <QMutex>
#include <QThreadPool>
#include <cmath>
#include "audio_file.h"

#ifdef OPENSTAGE_PDF
#include <QPdfDocument>
#endif

namespace osg::ui {
using namespace theme;
namespace {
const QColor track{0x33, 0x44, 0x40};
void label(QPainter& p, const QRectF& r, const QString& t, const QColor& c, double px, int flags = Qt::AlignCenter, bool bold = false) {
  auto f = p.font(); f.setBold(bold); f.setPixelSize(std::max(6, int(px)));
  const double w = QFontMetricsF(f).horizontalAdvance(t);
  if (w > r.width() && w < r.width() * 1.35) f.setPixelSize(std::max(6, int(px * r.width() / w)));
  p.setFont(f); p.setPen(c);
  p.drawText(r, flags | Qt::TextSingleLine, QFontMetricsF(f).elidedText(t, Qt::ElideRight, r.width()));
}
QPen pen(const QColor& c, double w, Qt::PenCapStyle cap = Qt::FlatCap) { return QPen(c, w, Qt::SolidLine, cap, Qt::MiterJoin); }
}  // namespace

Keys keysOf(const ScreenControl& c) {
  const double top = c.showLayers ? c.h * 0.22 : 0;
  return {QRectF(c.x, c.y + top, c.w, c.h - top), c.lowKey, c.keys};
}
bool isMomentary(const ScreenControl& c) { return c.hw.mode == Assignment::Momentary || c.type == ControlType::DrumPad || c.type == ControlType::Sustain; }

static double rowH(const ScreenControl& c) { return c.h / std::max(1, c.items); }
int firstRow(const ScreenControl& c, const std::vector<ControlView::Item>& v) {
  int cur = 0; for (size_t i = 0; i < v.size(); ++i) if (v[i].current) cur = int(i);
  return std::clamp(cur - c.items / 2, 0, std::max(0, int(v.size()) - c.items));
}
QRectF rowRect(const ScreenControl& c, int row, bool left) {
  const double w = c.dualColumn ? c.w / 2 : c.w;
  return {c.x + (c.dualColumn && !left ? w : 0), c.y + row * rowH(c), w, rowH(c)};
}

ScreenControl defaultControl(ControlType t) {
  ScreenControl c; c.type = t; c.uid = newUid(); c.name = controlTypeName(t).toStdString();
  auto size = [&](float w, float h) { c.w = w; c.h = h; };
  switch (t) {
    case ControlType::FaderV: case ControlType::Drawbar: size(80, 300); break;
    case ControlType::MeterV: size(44, 300); break;
    case ControlType::FaderH: size(300, 90); break; case ControlType::MeterH: case ControlType::Progress: size(300, 44); break;
    case ControlType::Vu: size(220, 150); break; case ControlType::ParamText: size(320, 100); break; case ControlType::Waveform: size(480, 160); break;
    case ControlType::Selector: size(320, 400); break; case ControlType::Text: size(320, 120); c.text = "Text"; break; case ControlType::Background: size(480, 320); break;
    case ControlType::Keyboard: size(1100, 220); c.hw.type = Assignment::Note; break;
    case ControlType::ModWheel: size(80, 220); c.hw.type = Assignment::Cc; c.hw.number = 1; break;
    case ControlType::PitchWheel: size(80, 220); c.hw.type = Assignment::PitchBend; break;
    case ControlType::Sustain: size(160, 90); c.hw.type = Assignment::Cc; c.hw.number = 64; break;
    case ControlType::FootPedal: size(160, 90); c.hw.type = Assignment::Cc; c.hw.number = 11; break;
    case ControlType::FootSwitch: size(120, 150); break; case ControlType::MidiActivity: size(50, 50); break;
    case ControlType::Button: size(150, 80); break; case ControlType::DrumPad: size(150, 150); break; case ControlType::Smart: size(150, 170); break;
    default: size(110, 140);
  }
  return c;
}

static bool isPdf(const std::string& f) { return q(f).endsWith(".pdf", Qt::CaseInsensitive); }
int& pdfPage(const std::string& file) { static std::map<std::string, int> at; return at[file]; }
#ifdef OPENSTAGE_PDF
static QPdfDocument* pdf(const std::string& f) {
  static auto& open = *new std::map<std::string, QPdfDocument*>;   // never closed: the library must not outlive the program object
  auto [i, fresh] = open.try_emplace(f); if (fresh) { auto* d = new QPdfDocument; if (d->load(q(f)) == QPdfDocument::Error::None) i->second = d; else delete d; } return i->second;
}
int pdfPages(const std::string& f) { auto* d = isPdf(f) ? pdf(f) : nullptr; return d ? d->pageCount() : 0; }
QString pictureFilter() { return QObject::tr("Pictures and PDF (*.png *.jpg *.jpeg *.webp *.pdf)"); }
#else
int pdfPages(const std::string&) { return 0; }
QString pictureFilter() { return QObject::tr("Pictures (*.png *.jpg *.jpeg *.webp)"); }
#endif
QPixmap picture(const std::string& file) {
  static std::map<std::string, std::pair<int, QPixmap>> cache; const int page = isPdf(file) ? pdfPage(file) : 0;
  auto [i, fresh] = cache.try_emplace(file); if (!fresh && i->second.first == page) return i->second.second;
  i->second.first = page;
#ifdef OPENSTAGE_PDF
  if (pdfPages(file) > page) { auto* d = pdf(file); const QImage im = d->render(page, d->pagePointSize(page).scaled(2000, 2000, Qt::KeepAspectRatio).toSize()); QImage paper(im.size(), QImage::Format_RGB32); paper.fill(Qt::white); { QPainter p(&paper); p.drawImage(0, 0, im); } return i->second.second = QPixmap::fromImage(paper); }
#endif
  return i->second.second = QPixmap(q(file));
}
std::shared_ptr<const std::vector<float>> filePeaks(const std::string& file) {
  static QMutex mx; static std::map<std::string, std::shared_ptr<const std::vector<float>>> cache;
  if (file.empty()) return nullptr;
  QMutexLocker l(&mx);
  if (auto i = cache.find(file); i != cache.end()) return i->second;
  cache[file] = nullptr;
  QThreadPool::globalInstance()->start([file] {
    auto out = std::make_shared<std::vector<float>>(600, 0.f);
    if (auto d = sonora::openAudioFile(file); d && d->frames > 0 && d->channels > 0) {
      std::vector<float> b(4096 * d->channels); int64_t at = 0;
      while (const size_t n = d->read(b.data(), 4096)) {
        for (size_t i = 0; i < n; ++i) { auto& v = (*out)[std::min<int64_t>(599, (at + int64_t(i)) * 600 / d->frames)]; for (int c = 0; c < d->channels; ++c) v = std::max(v, std::fabs(b[i * d->channels + c])); }
        at += int64_t(n);
      }
    }
    QMutexLocker g(&mx); cache[file] = out;
  });
  return nullptr;
}

void paintControl(QPainter& p, const ScreenControl& c, const ControlView& v) {
  const QRectF r(c.x, c.y, c.w, c.h);
  const float val = std::clamp(v.value, 0.f, 1.f); const bool lit = val >= 0.5f; const QColor col = v.color;
  p.save(); p.setClipRect(r.adjusted(-2, -2, 2, 2), Qt::IntersectClip);
  // captions under the figure: the name, then the value
  const double cap = std::min(20., std::max(14., c.h * 0.15));
  auto captions = [&](bool wantValue) -> QRectF {
    int n = std::min(c.lines, wantValue ? 2 : 1); while (n > 0 && c.h - n * cap * 1.2 < c.h * 0.45) --n;
    const double y = r.bottom() - n * cap * 1.2;
    if (n > 0) label(p, {r.left(), y, r.width(), cap * 1.2}, v.label, v.textColor, cap * 0.92);
    if (n > 1) label(p, {r.left(), y + cap * 1.2, r.width(), cap * 1.2}, v.text, dim, cap * 0.88);
    return {r.left(), r.top(), r.width(), y - r.top() - (n ? 4 : 0)};
  };
  auto knob = [&](const QRectF& a, bool centre) {
    const double s = std::min(a.width(), a.height()) * 0.86, w = std::max(3., s * 0.07); const QRectF k(a.center().x() - s / 2, a.center().y() - s * 0.46, s, s); const QRectF in = k.adjusted(w, w, -w, -w);
    p.setBrush(Qt::NoBrush); p.setPen(pen(track, w)); p.drawArc(in, -45 * 16, 270 * 16);
    p.setPen(pen(col, w)); if (centre) p.drawArc(in, 90 * 16, -int((val - 0.5) * 270 * 16)); else p.drawArc(in, 225 * 16, -int(val * 270 * 16));
    const double t = (225 - val * 270) * M_PI / 180; const QPointF u(std::cos(t), -std::sin(t));
    p.setPen(pen(text, std::max(2., s * 0.035))); p.drawEllipse(k.center(), s * 0.24, s * 0.24); p.drawLine(k.center() + u * s * 0.24, k.center() + u * s * 0.38);
    if (centre) p.drawLine(QPointF(k.center().x(), k.top()), QPointF(k.center().x(), k.top() + w * 0.8));
  };
  auto button = [&](const QRectF& a, const QString& t) {
    const QRectF b = a.adjusted(3, 3, -3, -3);
    p.setPen(pen(lit ? col : track, 2.5)); p.setBrush(lit ? QColor(col.red(), col.green(), col.blue(), 60) : panel); p.drawRect(b);
    const bool low = b.height() < 40;   // no room for a lamp above the name: it goes to the side
    p.fillRect(low ? QRectF(b.left() + 4, b.top() + 4, 4, b.height() - 8) : QRectF(b.left() + 8, b.top() + 8, b.width() - 16, 5), lit ? col : track);
    label(p, low ? b.adjusted(11, 1, -4, -1) : b.adjusted(8, 14, -8, -4), t, lit ? text : v.textColor, low ? b.height() * 0.62 : std::min(24., b.height() * 0.3));
  };
  auto upright = [&](const QRectF& a, bool centre) {   // wheels
    const QRectF b = a.adjusted(a.width() * 0.2, 4, -a.width() * 0.2, -4); const double y = b.bottom() - 10 - val * (b.height() - 20);
    p.setPen(pen(track, 2)); p.setBrush(stage); p.drawRect(b);
    p.setPen(pen(track, 1.5)); for (int i = 1; i < 12; ++i) { const double t = b.top() + b.height() * i / 12; p.drawLine(QPointF(b.left() + 7, t), QPointF(b.right() - 7, t)); }
    if (centre) p.fillRect(QRectF(b.left() - 6, b.center().y() - 1, 5, 2), dim);
    const double from = centre ? b.center().y() : b.bottom() - 10; p.fillRect(QRectF(b.left() - 5, std::min(from, y), 3, std::fabs(from - y)), col);
    p.setPen(pen(text, 2.5)); p.setBrush(raised); p.drawRect(QRectF(b.left() - 3, y - 9, b.width() + 6, 18)); p.setPen(pen(col, 2.5)); p.drawLine(QPointF(b.left() + 5, y), QPointF(b.right() - 5, y));
  };
  switch (c.type) {
    case ControlType::Knob: knob(captions(true), false); break;
    case ControlType::DirectionalKnob: knob(captions(true), true); break;
    case ControlType::Smart: if (v.toggle) button(captions(false), v.text); else knob(captions(true), false); break;
    case ControlType::FaderV: {
      const auto a = captions(true); const double x = a.center().x(), t = a.top() + 14, h = a.height() - 28, y = t + h * (1 - val), w = std::min(44., a.width() * 0.6);
      p.setPen(pen(track, 5)); p.drawLine(QPointF(x, t), QPointF(x, t + h)); p.setPen(pen(col, 5)); p.drawLine(QPointF(x, y), QPointF(x, t + h));
      p.setPen(pen(track, 1.5)); for (int i = 0; i <= 10; ++i) { const double k = t + h * i / 10, l = i % 5 ? 5 : 9; p.drawLine(QPointF(x + w / 2 + 3, k), QPointF(x + w / 2 + 3 + l, k)); }
      p.setPen(pen(text, 2.5)); p.setBrush(raised); p.drawRect(QRectF(x - w / 2, y - 12, w, 24)); p.setPen(pen(col, 2.5)); p.drawLine(QPointF(x - w / 2 + 6, y), QPointF(x + w / 2 - 6, y)); break;
    }
    case ControlType::FaderH: {
      const auto a = captions(true); const double y = a.center().y(), l = a.left() + 14, w = a.width() - 28, x = l + w * val, h = std::min(40., a.height() * 0.7);
      p.setPen(pen(track, 5)); p.drawLine(QPointF(l, y), QPointF(l + w, y)); p.setPen(pen(col, 5)); p.drawLine(QPointF(l, y), QPointF(x, y));
      p.setPen(pen(text, 2.5)); p.setBrush(raised); p.drawRect(QRectF(x - 12, y - h / 2, 24, h)); p.setPen(pen(col, 2.5)); p.drawLine(QPointF(x, y - h / 2 + 6), QPointF(x, y + h / 2 - 6)); break;
    }
    case ControlType::Drawbar: {
      const auto a = captions(false); const double w = a.width() * 0.5, x = a.center().x() - w / 2, len = (a.height() - 40) * val, n = std::lround(val * 8);
      p.setPen(pen(track, 1.5)); for (int i = 0; i <= 8; ++i) { const double y = a.top() + 18 + (a.height() - 40) * i / 8; p.drawLine(QPointF(a.left() + 4, y), QPointF(a.right() - 4, y)); }
      p.fillRect(QRectF(x, a.top(), w, len + 18), QColor(col.red(), col.green(), col.blue(), 70)); p.setPen(pen(col, 2)); p.setBrush(Qt::NoBrush); p.drawRect(QRectF(x, a.top(), w, len + 18));
      p.setPen(pen(text, 2.5)); p.setBrush(raised); const QRectF tab(a.left() + 5, a.top() + len + 4, a.width() - 10, 28); p.drawRect(tab); label(p, tab, QString::number(n), text, 18, Qt::AlignCenter, true); break;
    }
    case ControlType::Button: button(r, c.lines < 1 && c.label.empty() ? QString() : v.label.isEmpty() ? v.text : v.label); break;
    case ControlType::DrumPad: {
      const QRectF b = r.adjusted(4, 4, -4, -4); p.setPen(pen(val > 0 ? col : track, 3)); p.setBrush(val > 0 ? QColor(col.red(), col.green(), col.blue(), 50 + int(val * 150)) : panel); p.drawRect(b);
      const double k = std::min(b.width(), b.height()) * 0.18; p.setPen(pen(col, 2.5)); p.drawLine(b.topLeft() + QPointF(9, 9 + k), b.topLeft() + QPointF(9, 9)); p.drawLine(b.topLeft() + QPointF(9, 9), b.topLeft() + QPointF(9 + k, 9));
      label(p, b.adjusted(8, 0, -8, -8), v.label, v.textColor, std::min(22., b.height() * 0.16), Qt::AlignHCenter | Qt::AlignBottom); break;
    }
    case ControlType::FootSwitch: {
      const auto a = captions(false); const double s = std::min(a.width(), a.height()) * 0.8; const QPointF m = a.center();
      p.setPen(pen(lit ? col : dim, 3)); p.setBrush(lit ? QColor(col.red(), col.green(), col.blue(), 60) : panel); QPolygonF hex; for (int i = 0; i < 6; ++i) hex << m + QPointF(std::cos(i * M_PI / 3), std::sin(i * M_PI / 3)) * s / 2; p.drawPolygon(hex);
      p.setPen(pen(text, 2.5)); p.drawEllipse(m, s * 0.22, s * 0.22); if (lit) { p.setBrush(col); p.setPen(Qt::NoPen); p.drawEllipse(m, s * 0.12, s * 0.12); } break;
    }
    case ControlType::Sustain: case ControlType::FootPedal: {
      const auto a = captions(false); const double tilt = (c.type == ControlType::Sustain ? (lit ? 0. : 1.) : 1. - val) * a.height() * 0.42, b = a.bottom() - 7, l = a.left() + a.width() * 0.12, e = a.right() - a.width() * 0.12;
      p.setPen(pen(track, 3)); p.drawLine(QPointF(l, b), QPointF(e, b));
      p.setPen(pen(text, 2.5)); p.setBrush(lit && c.type == ControlType::Sustain ? QColor(col.red(), col.green(), col.blue(), 90) : raised);
      p.drawPolygon(QPolygonF{{l, b - 5}, {e, b - 5 - tilt}, {e, b - 17 - tilt}, {l, b - 14}});
      if (c.type == ControlType::FootPedal) p.fillRect(QRectF(l, a.top() + 2, (e - l) * val, 4), col);
      break;
    }
    case ControlType::ModWheel: upright(captions(false), false); break;
    case ControlType::PitchWheel: upright(captions(false), true); break;
    case ControlType::MeterV: case ControlType::MeterH: {
      const bool h = c.type == ControlType::MeterH; const QRectF b = r.adjusted(2, 2, -2, -2);
      for (int i = 0; i < 2; ++i) paintMeter(p, h ? QRectF(b.left(), b.top() + i * b.height() / 2, b.width(), b.height() / 2 - 2) : QRectF(b.left() + i * b.width() / 2, b.top(), b.width() / 2 - 2, b.height()), h, v.peak[i], v.hold[i]); break;
    }
    case ControlType::Vu: {
      const auto a = captions(false); const double pk = std::max(v.peak[0], v.peak[1]), R = std::min(a.width() / 1.5, a.height() * 0.95); const QPointF o(a.center().x(), a.bottom() - 4);
      p.setPen(pen(track, 2)); p.setBrush(stage); p.drawRect(a.adjusted(1, 1, -1, -1));
      const QRectF arc(o.x() - R * 0.85, o.y() - R * 0.85, R * 1.7, R * 1.7); p.setBrush(Qt::NoBrush); p.setPen(pen(dim, 2.5)); p.drawArc(arc, 64 * 16, 76 * 16); p.setPen(pen(warn, 5)); p.drawArc(arc, 40 * 16, 24 * 16);
      for (int i = 0; i <= 10; ++i) { const double t = (140 - i * 10) * M_PI / 180; const QPointF u(std::cos(t), -std::sin(t)); p.setPen(pen(i > 7 ? warn : dim, 2)); p.drawLine(o + u * R * 0.85, o + u * R * (i % 5 ? 0.79 : 0.74)); }
      const double t = (140 - pk * 100) * M_PI / 180; p.setPen(pen(col, 3)); p.drawLine(o, o + QPointF(std::cos(t), -std::sin(t)) * R * 0.82); break;
    }
    case ControlType::MidiActivity: { const double s = std::min(c.w, c.h) * 0.6; p.setPen(pen(lit ? on : track, 2.5)); p.setBrush(lit ? on : stage); p.translate(r.center()); p.rotate(45); p.drawRect(QRectF(-s * .4, -s * .4, s * .8, s * .8)); break; }
    case ControlType::ParamText: {
      p.setPen(pen(track, 2)); p.setBrush(stage); p.drawRect(r.adjusted(1, 1, -1, -1)); p.fillRect(QRectF(r.left() + 1, r.top() + 1, 5, r.height() - 2), col);
      const bool two = c.lines > 1 && c.h > 50 && !v.label.isEmpty(); const double h = two ? c.h * 0.3 : 0;
      if (two) label(p, {r.left() + 16, r.top() + 6, r.width() - 24, h}, v.label, dim, h * 0.6, Qt::AlignLeft | Qt::AlignVCenter);
      if (v.wrap) {   // the largest letters with which all of it fits
        const QRectF box(r.left() + 16, r.top() + h + 6, r.width() - 24, r.height() - h - 12); auto f = p.font(); int px = 40;
        for (;; --px) { f.setPixelSize(px); const auto need = QFontMetricsF(f).boundingRect(box, Qt::AlignLeft | Qt::TextWordWrap, v.text); if (px <= 11 || (need.height() <= box.height() && need.width() <= box.width())) break; }
        p.save(); p.setClipRect(box); p.setFont(f); p.setPen(v.textColor); p.drawText(box, Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, v.text); p.restore(); break;
      }
      label(p, {r.left() + 16, r.top() + h, r.width() - 24, r.height() - h}, v.text, v.textColor, std::min(64., (r.height() - h) * 0.52), Qt::AlignLeft | Qt::AlignVCenter, true); break;
    }
    case ControlType::Progress: p.setPen(pen(track, 2)); p.setBrush(stage); p.drawRect(r.adjusted(1, 1, -1, -1)); p.fillRect(QRectF(r.left() + 5, r.top() + 5, (r.width() - 10) * val, r.height() - 10), QColor(col.red(), col.green(), col.blue(), 150));
      label(p, r.adjusted(12, 0, -12, 0), v.text, v.textColor, std::min(22., c.h * 0.5), Qt::AlignRight | Qt::AlignVCenter); break;
    case ControlType::Waveform: {
      p.fillRect(r, stage); const double ruler = c.hideRuler ? 0 : std::min(22., c.h * 0.16); const QRectF a = r.adjusted(0, ruler, 0, 0);
      p.setPen(pen(track, 1.5));
      if (ruler > 0 && v.length > 0) {   // bars when the file follows the concert, else time; at the right what is left
        const bool bars = v.bar > 0; const double n = v.length / (bars ? v.bar : 1), px = ruler * .72, least = px * 4; double step = 1;
        if (bars) while (step * r.width() / n < least) step *= 2; else for (double k : {1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 1800, 3600}) if ((step = k) * r.width() / n >= least) break;
        auto clock = [](double s) { const int k = int(s); return QString("%1:%2").arg(k / 60).arg(k % 60, 2, 10, QChar('0')); };
        for (double k = 0; k < n; k += step) { const double x = r.left() + r.width() * k / n; p.setPen(pen(track, 1.5)); p.drawLine(QPointF(x, r.top()), QPointF(x, r.top() + ruler)); if (x + least < r.right() - px * 3.4) label(p, {x + 3, r.top(), least - 4, ruler}, bars ? QString::number(int(k) + 1) : clock(k), dim, px, Qt::AlignLeft | Qt::AlignVCenter); }
        label(p, {r.right() - px * 3.4, r.top(), px * 3.4 - 3, ruler}, "-" + clock(std::ceil(v.length * (1 - v.pos))), text, px, Qt::AlignRight | Qt::AlignVCenter);
      } else if (ruler > 0) for (int i = 0; i <= 32; ++i) { const double x = r.left() + r.width() * i / 32; p.drawLine(QPointF(x, r.top() + (i % 4 ? ruler * .6 : 0)), QPointF(x, r.top() + ruler)); }
      if (v.peaks) { const auto& k = *v.peaks; const double w = a.width() / k.size(); for (size_t i = 0; i < k.size(); ++i) { const double h = std::max(1., a.height() * 0.46 * k[i]); p.fillRect(QRectF(a.left() + i * w, a.center().y() - h, std::max(.8, w * .7), 2 * h), double(i) / k.size() < v.pos ? col : QColor(0x55, 0x66, 0x60)); } }
      else label(p, a, v.text.isEmpty() ? QObject::tr("No playback file") : v.text, dim, std::min(20., c.h * 0.14));
      for (double m : v.marks) p.fillRect(QRectF(r.left() + m * r.width() - 1, r.top(), 2, r.height()), on);
      p.fillRect(QRectF(r.left() + v.pos * r.width() - 1, r.top(), 2.5, r.height()), text); break;
    }
    case ControlType::Selector: {
      p.setPen(pen(track, 2)); p.setBrush(stage); p.drawRect(r.adjusted(1, 1, -1, -1));
      auto column = [&](const std::vector<ControlView::Item>& items, bool left) {
        const int first = firstRow(c, items);
        for (int i = 0; i < c.items && first + i < int(items.size()); ++i) {
          const auto& it = items[first + i]; const QRectF row = rowRect(c, i, left).adjusted(4, 2, -4, -1); const double px = std::min(26., row.height() * 0.56);
          if (it.current) p.fillRect(row, QColor(it.color.red(), it.color.green(), it.color.blue(), 75));
          p.fillRect(QRectF(row.left(), row.top() + 1, it.current ? 7 : 3, row.height() - 2), it.color);
          const double nw = it.set ? 0 : px * 2.1; if (nw > 0) label(p, {row.left() + 12, row.top(), nw - 6, row.height()}, it.number, dim, px * 0.8, Qt::AlignRight | Qt::AlignVCenter);
          label(p, {row.left() + 18 + nw, row.top(), row.width() - 26 - nw, row.height()}, it.text, it.set && !it.current ? dim : text, px, Qt::AlignLeft | Qt::AlignVCenter);
        }
      };
      if (c.dualColumn) column(v.sets, true);
      column(v.items, false); break;
    }
    case ControlType::Text: { auto f = p.font(); f.setPixelSize(std::max(4, c.fontSize)); p.setFont(f); p.setPen(v.textColor); p.drawText(r.adjusted(4, 2, -4, -2), (c.align == 1 ? Qt::AlignHCenter : c.align == 2 ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignTop | Qt::TextWordWrap, v.text); break; }
    case ControlType::Background: {
      static const QColor tones[] = {panel, raised, stage, {0x24, 0x2f, 0x3a}, {0x35, 0x2b, 0x25}};
      if (c.panel < 6) p.fillRect(r, tones[std::clamp(c.panel, 0, 4)]);
      if (c.panel < 6) { p.setPen(pen(track, 1.5)); p.setBrush(Qt::NoBrush); p.drawRect(r.adjusted(1, 1, -1, -1)); }
      if (!v.image.isNull()) { const QSizeF s = c.stretch ? r.size() : QSizeF(v.image.size()).scaled(r.size(), Qt::KeepAspectRatio); p.setRenderHint(QPainter::SmoothPixmapTransform); p.drawPixmap(QRectF(r.center() - QPointF(s.width() / 2, s.height() / 2), s), v.image, v.image.rect()); }
      break;
    }
    case ControlType::Keyboard: {
      const Keys k = keysOf(c);
      if (c.showLayers) { const double top = k.area.top() - c.y, h = std::min(16., (top - 4) / std::max<size_t>(1, v.layers.size())); double y = c.y;
        for (auto& l : v.layers) { const int lo = std::max(l.lo, k.low), hi = std::min(l.hi, k.low + k.count - 1); if (hi < lo) continue; const QRectF b(k.rect(lo).left(), y, k.rect(hi).right() - k.rect(lo).left(), h - 2);
          p.fillRect(b, QColor(l.color.red(), l.color.green(), l.color.blue(), 90)); p.fillRect(QRectF(b.left(), b.top(), 3, b.height()), l.color); if (h > 11) label(p, b.adjusted(9, 0, -4, 0), l.name, text, h * 0.72, Qt::AlignLeft | Qt::AlignVCenter); y += h; } }
      k.paint(p, v.held); for (int n = k.low; n < k.low + k.count; ++n) if (n % 12 == 0) label(p, {k.rect(n).left(), k.area.bottom() - 18, k.rect(n).width(), 16}, noteName(n), QColor(0x6a, 0x66, 0x58), std::min(13., k.rect(n).width() * 0.5)); break;
    }
    default: break;
  }
  p.restore();
}

}  // namespace osg::ui
