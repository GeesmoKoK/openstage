// How screen controls look: line figures in layout units.
#pragma once
#include <QPixmap>
#include "look.h"
#include "session.h"

namespace osg::ui {

struct ControlView {
  float value = 0; QString text, label; QColor color, textColor;
  bool hidden = false, toggle = false, mapped = false, wrap = false;   // wrap: text over several lines
  std::vector<int> held;
  struct Layer { QString name; QColor color; int lo, hi; }; std::vector<Layer> layers;
  struct Item { QString text, number; QColor color; std::string uid; bool current = false, set = false; }; std::vector<Item> items, sets;
  std::shared_ptr<const std::vector<float>> peaks; double pos = 0, length = 0, bar = 0; std::vector<double> marks;   // seconds; bar 0 = the ruler shows time
  float peak[2] = {}, hold[2] = {};
  QPixmap image;
};
void paintControl(QPainter&, const ScreenControl&, const ControlView&);
Keys keysOf(const ScreenControl&);
// Selector rows in layout units; the current one stays in sight.
int firstRow(const ScreenControl&, const std::vector<ControlView::Item>&);
QRectF rowRect(const ScreenControl&, int row, bool leftColumn);
ScreenControl defaultControl(ControlType);            // size and options of a new control
bool isMomentary(const ScreenControl&);
QPixmap picture(const std::string& file);              // of a PDF, its page now
int pdfPages(const std::string& file);                // 0 = not a PDF that can be shown
int& pdfPage(const std::string& file);                // from 0
QString pictureFilter();                              // for file dialogs
std::shared_ptr<const std::vector<float>> filePeaks(const std::string& file);   // null until read in the background

}  // namespace osg::ui
