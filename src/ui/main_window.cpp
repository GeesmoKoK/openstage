#include "main_window.h"
#include <QCloseEvent>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFile>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabBar>
#include <QStandardPaths>
#include "format/concert_file.h"
#include "form.h"
#include "inspector.h"
#include "library.h"
#include "mapping.h"
#include "palette.h"
#include "patch_list.h"
#include "shortcuts.h"
#include "strips.h"
#include "windows.h"
#include "workspace.h"
#include "awake.h"
#ifdef Q_OS_LINUX
#include <unistd.h>
#endif

namespace osg::ui {
using namespace theme;

MainWindow::MainWindow(Session& s, QWidget* parent) : QMainWindow(parent), s_(s) {
  resize(1440, 900); setMinimumSize(900, 560); setWindowIcon(icon("stage", accent)); setContextMenuPolicy(Qt::NoContextMenu);
  shortcuts = new Shortcuts(this); stage = new Workspace(s); patches = new PatchList(s); strips = new StripsView(s); inspector = new Inspector(s); layoutInspector = new LayoutInspector(s); palette = new Palette(s);
  connect(&s_, &Session::midiFilesHeld, this, &MainWindow::askMidiFiles);
  makeActions(); makeMenus();
  scroll_ = new QScrollArea; scroll_->setWidget(stage); scroll_->setWidgetResizable(true); scroll_->setAlignment(Qt::AlignCenter); scroll_->setFocusPolicy(Qt::NoFocus);
  middle_ = new QWidget; auto* mv = new QVBoxLayout(middle_); mv->setContentsMargins(0, 0, 0, 0); mv->setSpacing(0); tabs_ = new QTabBar; tabs_->addTab(tr("Workspace")); tabs_->addTab(tr("Assignments and mappings")); tabs_->setDrawBase(false); tabs_->setExpanding(false); tabs_->setFocusPolicy(Qt::TabFocus); table_ = new AssignmentTable(s); table_->hide(); mv->addWidget(tabs_); mv->addWidget(scroll_, 1); mv->addWidget(table_, 1);
  connect(tabs_, &QTabBar::currentChanged, this, [this] { arrange(); });
  left_ = new QStackedWidget; left_->addWidget(patches); left_->addWidget(layoutInspector); bottom_ = new QStackedWidget; bottom_->addWidget(inspector); bottom_->addWidget(palette);
  down_ = new QSplitter(Qt::Vertical); down_->addWidget(middle_); down_->addWidget(bottom_); down_->setStretchFactor(0, 1); down_->setSizes({520, 290}); down_->setChildrenCollapsible(false);
  across_ = new QSplitter; across_->addWidget(left_); across_->addWidget(down_); across_->addWidget(strips); across_->setStretchFactor(1, 1); across_->setSizes({250, 900, 300}); across_->setChildrenCollapsible(false);
  auto* c = new QWidget; auto* v = new QVBoxLayout(c); v->setContentsMargins(0, 0, 0, 0); v->setSpacing(0); bar_ = makeBar(); v->addWidget(bar_); alert_ = new QLabel; alert_->setObjectName("alert"); alert_->setTextFormat(Qt::PlainText); alert_->setWordWrap(true); alert_->setProperty("role", "warn"); alert_->setMargin(8); alert_->setAccessibleName(tr("Warning")); alert_->hide(); v->addWidget(alert_); v->addWidget(across_, 1); help_ = new QLabel; help_->setObjectName("help"); help_->setFixedHeight(24); v->addWidget(help_); setCentralWidget(c);
  palette->addTools({action("alignLeft"), action("alignCentre"), action("alignRight"), action("alignTop"), action("alignMiddle"), action("alignBottom"), action("spreadAcross"), action("spreadDown"), nullptr, action("group"), action("ungroup"), action("lift"), action("stamp"), nullptr, action("learn"), action("duplicate"), action("delete")});
  connect(palette->zoom, &QComboBox::activated, this, [this] { const double z = palette->zoom->currentData().toDouble(); scroll_->setWidgetResizable(z == 0); if (z > 0) stage->resize(QSize(int(s_.layout().width * z) + 16, int(s_.layout().height * z) + 16)); });
  connect(strips, &StripsView::openWindow, this, [this](const QString& st, int i) { QTimer::singleShot(0, this, [=, this] { openPlugin(st, i); }); }); connect(layoutInspector, &LayoutInspector::learnClicked, this, [this] { action("learn")->trigger(); });
  connect(stage, &Workspace::menuWanted, this, [this](const QPoint& p) { auto* m = new QMenu(this); m->setAttribute(Qt::WA_DeleteOnClose); if (mode_ == LayoutMode) for (auto* id : {"duplicate", "delete", "group", "ungroup", "keepGroup", "lift", "stamp", "learn"}) m->addAction(action(id)); else { m->addAction(action("learn")); m->addAction(action("saveValues")); m->addAction(tr("Back to the saved value"), this, [this] { for (auto& c : s_.controls()) s_.engine.resetControl(c.toStdString()); }); } m->popup(p); });
  connect(&s, &Session::fileChanged, this, &MainWindow::refreshTitle); connect(&s, &Session::tick, this, &MainWindow::refreshBar); connect(&s, &Session::liveChanged, this, &MainWindow::refreshTitle);
  connect(&s, &Session::uiAction, this, [this](int a, float v) { if (Action(a) == Action::ImagePage) stage->turnPages(0, v); else if (Action(a) == Action::NextPage || Action(a) == Action::PrevPage) stage->turnPages(Action(a) == Action::NextPage ? 1 : -1, 0); else if (Action(a) == Action::Tuner) showTuner(!(tuner_ && tuner_->isVisible())); else if (Action(a) == Action::ShowPlugin && v > .5f) for (auto& st : s_.livePath().back()->strips) if (!st->instrument.id.empty()) { openPlugin(q(st->uid), -1); break; } });
  qApp->installEventFilter(this); shortcuts->use(QSettings().value("shortcuts").toString()); setMode(EditMode); refreshTitle();
}

// ---------------------------------------------------------------- actions
QAction* MainWindow::action(const QString& id) const { return acts_.value(id); }
void MainWindow::makeActions() {
  const QHash<QString, QString> shortText{{"modePerform", tr("Perform")}, {"learn", tr("Learn")}}; QString group; auto add = [&](const char* id, const QString& text, QString keys, auto fn, const QString& ic = {}, const QString& help = {}) {
#ifndef Q_OS_MACOS
    keys.replace("Ctrl+Meta+Shift+S", "Alt+Ctrl+E").replace("Ctrl+Meta+", "Alt+Ctrl+").replace("Meta+", "Alt+Shift+");   // the desktop takes the Super and Windows keys for itself
#endif
    auto* a = new QAction(text, this); a->setObjectName(id); a->setProperty("group", group); if (!keys.isEmpty()) a->setShortcut(QKeySequence(keys, QKeySequence::PortableText)); if (!ic.isEmpty()) a->setIcon(icon(ic)); a->setWhatsThis(help.isEmpty() ? QString(text).remove('&') : help); a->setIconVisibleInMenu(false); a->setIconText(shortText.value(id, QString(text).remove('&')));
    connect(a, &QAction::triggered, this, fn); acts_[id] = a; shortcuts->add(a); addAction(a); return a; };
  auto check = [&](const char* id, const QString& text, const QString& keys, bool on, auto fn, const QString& ic = {}, const QString& help = {}) { auto* a = add(id, text, keys, fn, ic, help); a->setCheckable(true); a->setChecked(on); return a; };
  group = tr("File");
  add("new", tr("&New..."), "Ctrl+N", [this] { newDialog(); }); add("open", tr("&Open..."), "Ctrl+O", [this] { guard([this] { const auto p = chooseBundle(tr("Open concert"), "concert"); if (!p.isEmpty()) openConcert(p); }); }); add("save", tr("&Save"), "Ctrl+S", [this] { save(false); }); add("saveAs", tr("Save &as..."), "Ctrl+Shift+S", [this] { save(true); });
  add("revert", tr("Re&vert to the saved file"), "", [this] {
    if (s_.path().isEmpty() || !s_.dirty()) return;
    auto* m = new QMessageBox(QMessageBox::Warning, tr("Revert"), tr("Everything changed in %1 since it was last saved will be lost.").arg(s_.title()), QMessageBox::Discard | QMessageBox::Cancel, this); m->setObjectName("revert"); m->setAttribute(Qt::WA_DeleteOnClose);
    connect(m, &QMessageBox::finished, this, [this](int r) { if (r == QMessageBox::Discard) openConcert(s_.path()); }); m->open(); });
  add("importPatch", tr("&Import patch or set..."), "Ctrl+I", [this] { const auto p = chooseBundle(tr("Import patch or set"), "patch"); QString e; if (!p.isEmpty() && !patches->importFile(p, &e)) tell(tr("Import"), e); }); add("exportPatch", tr("&Export patch or set..."), "Ctrl+E", [this] { saveWhere(tr("Export %1").arg(q(s_.node().name)), q(s_.node().name), "patch", [this](const QString& f, QString* e) { return patches->exportFile(f, e); }); });
  add("importLayout", tr("Import layout..."), "Ctrl+Meta+O", [this] { const auto p = chooseBundle(tr("Import layout"), "layout"); QString e; int lost = 0; if (p.isEmpty()) return; if (!layout::importFile(s_, p, &e, &lost)) tell(tr("Import layout"), e); else if (lost) tell(tr("Import layout"), tr("%1 mapped controls have no counterpart in this layout, so their mappings are out of reach. Undo brings the previous layout back.").arg(lost)); }); add("exportLayout", tr("Export layout..."), "Ctrl+Meta+Shift+S", [this] { saveWhere(tr("Export layout"), s_.title(), "layout", [this](const QString& f, QString* e) { std::string err; const bool ok = writeLayout(s_.layout(), f.toStdString(), &err); if (!ok) *e = q(err); return ok; }); });
  add("settings", tr("Se&ttings..."), "Ctrl+,", [this] { auto* d = new SettingsDialog(s_, this); connect(d, &SettingsDialog::viewChanged, this, [this] { arrange(); }); d->open(); }); add("shortcutsWindow", tr("S&hortcuts..."), "Alt+Ctrl+K", [this] { (new ShortcutsDialog(*shortcuts, this))->open(); }); add("quit", tr("&Quit"), "Ctrl+Q", [this] { close(); });
  group = tr("Edit");
  add("undo", tr("&Undo"), "Ctrl+Z", [this] { s_.undo(); }); add("redo", tr("&Redo"), "Ctrl+Shift+Z", [this] { s_.redo(); });
  auto onLayout = [this] { return mode_ == LayoutMode; }; auto onStrip = [this] { return s_.focus() == Session::OnStrip; };
  add("copy", tr("&Copy"), "Ctrl+C", [=, this] { if (onLayout()) { layout::copy(s_); } else if (onStrip()) strips->copySelected(); else patches->copy(); clipStrip_ = onStrip(); });
  add("cut", tr("C&ut"), "Ctrl+X", [=, this] { action("copy")->trigger(); action("delete")->trigger(); });
  add("paste", tr("&Paste"), "Ctrl+V", [=, this] { if (onLayout()) { layout::paste(s_); } else if (clipStrip_) strips->paste(); else patches->paste(); });
  add("pasteAlias", tr("Paste as a&lias"), "Shift+Ctrl+V", [=, this] { if (!onLayout() && clipStrip_) strips->paste(true); }, "", tr("Pastes a strip that plays the instrument of the copied one, which is loaded only once."));
  add("duplicate", tr("&Duplicate"), "Ctrl+D", [=, this] { if (onLayout()) layout::duplicate(s_); else if (onStrip()) strips->duplicateSelected(); else patches->duplicate(); }, "copy"); add("delete", tr("De&lete"), "Del", [=, this] { if (onLayout()) layout::remove(s_); else if (onStrip()) strips->removeSelected(); else if (s_.focus() == Session::OnNode) patches->remove(); }, "trash");
  add("selectAll", tr("Select &all"), "Ctrl+A", [=, this] { if (onLayout()) { QStringList l; for (auto& c : s_.layout().controls) l << q(c.uid); s_.selectControls(l); } else patches->tree->selectAll(); }); add("rename", tr("Re&name"), "Shift+Return", [this] { patches->rename(); }); add("find", tr("&Find a patch"), "Ctrl+F", [this] { patches->find->setFocus(); patches->find->selectAll(); });
  group = tr("Concert");
  add("newPatch", tr("New &patch"), "Alt+Ctrl+N", [this] { patches->addPatch(); }, "patch"); add("newSet", tr("New &set"), "Alt+Ctrl+S", [this] { patches->addSet(); }, "folder"); add("setFromSelection", tr("Set from the se&lection"), "Alt+Shift+Ctrl+S", [this] { patches->setFromSelection(); }); add("moveAgain", tr("&Move to the last place again"), "", [this] { patches->repeatMove(); });
  add("combine", tr("Com&bine the selected patches"), "", [this] { patches->combine(); });
  add("skip", tr("S&kip in the list"), "", [this] { patches->setSkip(!s_.node().skip); }); add("numberPatches", tr("Number all patches in &order"), "", [this] { patches->sortPrograms(); });
  add("audioStrip", tr("New &audio strip"), "Alt+Ctrl+A", [this] { strips->addStrips(StripType::Audio, 1); }); add("instrumentStrip", tr("New &instrument strip"), "Alt+Ctrl+I", [this] { strips->addStrips(StripType::Instrument, 1); }); add("addStrips", tr("Add s&trips..."), "", [this] { strips->openAddDialog(); }, "plus"); add("sounds", tr("Sound li&brary"), "Alt+Ctrl+L", [this] { setMode(EditMode); s_.selectNode(std::string(s_.node().uid)); inspector->show(); bottom_->show(); inspector->openTab(tr("Sounds")); }, "sounds", tr("Ready sounds and your own patches."));
  add("metronomeStrip", tr("Metronome s&trip"), "", [this] {
    std::string id; for (auto& x : s_.root().strips) if (x->type == StripType::Metronome) id = x->uid;
    if (id.empty()) s_.edit(tr("Add the metronome strip"), [&] { auto x = std::make_unique<Strip>(); id = x->uid = newUid(); x->type = StripType::Metronome; x->name = tr("Metronome").toStdString(); x->icon = "metro"; const auto& m = s_.doc().metronome; x->gain = m.gain; x->output = m.output; s_.root().strips.push_back(std::move(x)); });
    s_.selectNode(s_.root().uid); s_.selectStrip(id); }, {}, tr("Shows the clicks as a strip of the concert, with a level that a control can move."));
  add("saveValues", tr("Keep the controls' present &values"), "", [this] { s_.edit(tr("Save control values"), [&] { s_.engine.saveControls(); }); }, {}, tr("The values of all controls become the ones the patch starts with.")); add("compare", tr("&Compare with the saved patch"), "Meta+C", [this] { s_.engine.perform(Action::ComparePatch); });
  group = tr("Layout");
  const std::tuple<const char*, QString, const char*> al[] = {{"alignLeft", tr("Align left"), "al"}, {"alignCentre", tr("Align centres"), "ac"}, {"alignRight", tr("Align right"), "ar"}, {"alignTop", tr("Align top"), "at"}, {"alignMiddle", tr("Align middles"), "am"}, {"alignBottom", tr("Align bottom"), "ab"}, {"spreadAcross", tr("Spread across"), "dh"}, {"spreadDown", tr("Spread down"), "dv"}};
  for (auto& [id, t, how] : al) add(id, t, "", [this, h = QString(how)] { layout::align(s_, h); }, how);
  add("group", tr("&Group"), "Shift+Ctrl+G", [this] { layout::group(s_); }, "group"); add("ungroup", tr("&Ungroup"), "Alt+Ctrl+G", [this] { layout::ungroup(s_); }, "minus"); add("lift", tr("&Lift settings"), "Alt+Ctrl+C", [this] { layout::lift(s_); }, "lift", tr("Takes the look and options of the selected control, to stamp them on others.")); add("stamp", tr("&Stamp settings"), "Alt+Ctrl+V", [this] { layout::stamp(s_); }, "stamp");
  check("learn", tr("L&earn"), "Ctrl+L", false, [this](bool on) { learn(on); }, "learn", tr("Layout: ties the selected control to the next thing you move on your hardware. Edit: maps it to the next parameter you touch."));
  add("keepGroup", tr("&Keep as my group..."), "", [this] { auto* in = new QInputDialog(this); in->setAttribute(Qt::WA_DeleteOnClose); in->setWindowTitle(tr("My groups")); in->setLabelText(tr("Name of the group:")); connect(in, &QInputDialog::textValueSelected, this, [this](const QString& n) { QString e; if (!palette->keepGroup(n, &e)) tell(tr("My groups"), e); }); in->open(); });
  group = tr("View");
  const std::tuple<const char*, QString, const char*, const char*, QString> md[] = {{"modeLayout", tr("&Layout"), "Ctrl+1", "layout", tr("Build the stage: place controls and tie them to your hardware.")}, {"modeEdit", tr("&Edit"), "Ctrl+2", "edit", tr("Make patches: strips, sounds and what the controls do.")}, {"modePerform", tr("&Perform in window"), "Ctrl+3", "perform", tr("Only the stage, in this window.")}, {"modeFull", tr("Perform &full screen"), "Ctrl+4", "full", tr("Only the stage, on the whole screen. Esc comes back.")}};
  int k = 0; for (auto& [id, t, keys, ic, h] : md) { const int m = k++; check(id, t, keys, false, [this, m] { setMode(Mode(m)); }, ic, h); }
  check("showInspector", tr("&Inspectors"), "Ctrl+5", true, [this] { arrange(); }); check("showStrips", tr("&Channel strips"), "Ctrl+6", true, [this] { arrange(); }); check("showStage", tr("&Workspace"), "Ctrl+7", true, [this] { arrange(); }); check("signalFlow", tr("&Signal flow strips"), "Alt+Ctrl+F", false, [this](bool on) { strips->findChild<QToolButton*>("flowButton")->setChecked(on); }); check("longFaders", tr("L&ong faders"), "", false, [this](bool on) { strips->findChild<QToolButton*>("longFaders")->setChecked(on); });
  connect(strips->findChild<QToolButton*>("flowButton"), &QToolButton::toggled, action("signalFlow"), &QAction::setChecked); connect(strips->findChild<QToolButton*>("longFaders"), &QToolButton::toggled, action("longFaders"), &QAction::setChecked);
  add("showWorkspace", tr("Select the &workspace tab"), "Shift+Ctrl+W", [this] { if (mode_ != EditMode) setMode(EditMode); tabs_->setCurrentIndex(0); }); add("showMappings", tr("Select the &assignments and mappings tab"), "Shift+Ctrl+M", [this] { if (mode_ != EditMode) setMode(EditMode); if (!action("showStage")->isChecked()) action("showStage")->trigger(); tabs_->setCurrentIndex(1); });
  check("midiMonitor", tr("&MIDI monitor"), "Alt+Ctrl+M", false, [this](bool on) { if (!monitor_) { monitor_ = new MidiMonitor(s_, this); monitor_->installEventFilter(this); } monitor_->setVisible(on); if (on) monitor_->raise(); }); check("tuner", tr("&Tuner"), "Ctrl+T", false, [this](bool on) { showTuner(on); }, "tuner", tr("Opens the tuner and silences the outputs."));
  check("musicalTyping", tr("Musical &typing"), "Ctrl+K", false, [this](bool on) { endTyping(); if (on) help_->setText(tr("A to K play the white keys, W to O the black ones. Z and X change the octave, C and V the velocity, Tab holds.")); }, "keys", tr("Plays notes with the letters of the computer keyboard. Z and X change the octave, C and V the velocity, Tab holds."));
  add("pluginWindow", tr("Show or hide the plug-in &window"), "V", [this] { bool any = false; for (auto& w : plugins_) if (w && w->isVisible()) { any = true; w->close(); } if (any) return; if (auto* st = s_.strip()) { if (!st->instrument.id.empty()) openPlugin(q(st->uid), -1); else if (!st->audioFx.empty()) openPlugin(q(st->uid), 0); } });
  group = tr("Perform");
  add("nextPatch", tr("&Next patch"), "Ctrl+Down", [this] { patches->step(1); }); add("prevPatch", tr("&Previous patch"), "Ctrl+Up", [this] { patches->step(-1); }); add("nextSet", tr("Next s&et"), "Ctrl+Right", [this] { patches->stepSet(1); }); add("prevSet", tr("Previous se&t"), "Ctrl+Left", [this] { patches->stepSet(-1); });
  check("play", tr("P&lay or stop"), "Space", false, [this] { s_.engine.perform(Action::PlayStop); }, "play", tr("Starts and stops the transport, playbacks and synced effects.")); check("record", tr("&Record"), "Meta+R", false, [this] { recordError_.clear(); s_.engine.perform(Action::Record); }, "record", tr("Records what goes to the outputs into a file.")); check("metronome", tr("&Metronome"), "Meta+K", false, [this] { s_.engine.perform(Action::Metronome); }, "metro", tr("Clicks at the concert's tempo."));
  add("tap", tr("&Tap tempo"), "Meta+T", [this] { s_.engine.perform(Action::TapTempo); }, "tap", tr("Press in time to set the tempo.")); check("masterMute", tr("Master m&ute"), "Meta+M", false, [this] { s_.engine.perform(Action::MasterMute); }, "mute", tr("Silences everything without stopping it.")); add("panic", tr("Pani&c"), "Meta+P", [this] { s_.engine.perform(Action::Panic); }, "panic", tr("Ends every sounding note at once."));
  group = tr("Help"); add("about", tr("&About OpenStage"), "", [this] { showAbout(this); });
  connect(&s_, &Session::selectionChanged, this, [this] { if (action("learn")->isChecked()) learn(true); });
}
void MainWindow::makeMenus() {
  auto menu = [this](const QString& t, std::initializer_list<const char*> ids) { auto* m = menuBar()->addMenu(t); for (auto* i : ids) *i ? m->addAction(action(i)) : (void)m->addSeparator(); return m; };
  auto* f = menu(tr("&File"), {"new", "open"}); auto* r = f->addMenu(tr("Open &recent")); connect(r, &QMenu::aboutToShow, this, [this, r] { r->clear(); for (auto& p : s_.recent()) r->addAction(QFileInfo(p).completeBaseName(), this, [this, p] { guard([this, p] { openConcert(p); }); })->setToolTip(p); if (r->isEmpty()) r->addAction(tr("Nothing yet"))->setEnabled(false); });
  for (auto* i : {"", "save", "saveAs", "revert", "", "importPatch", "exportPatch", "importLayout", "exportLayout", "", "settings", "shortcutsWindow", "", "quit"}) if (*i) f->addAction(action(i)); else f->addSeparator();
  auto* e = menu(tr("&Edit"), {"undo", "redo", "", "cut", "copy", "paste", "pasteAlias", "duplicate", "delete", "selectAll", "", "rename", "find"}); connect(e, &QMenu::aboutToShow, this, [this] { const auto u = s_.undoName(), d = s_.redoName(); action("undo")->setText(u.isEmpty() ? tr("&Undo") : tr("&Undo: %1").arg(u)); action("redo")->setText(d.isEmpty() ? tr("&Redo") : tr("&Redo: %1").arg(d)); });
  menu(tr("&Concert"), {"newPatch", "newSet", "setFromSelection", "combine", "moveAgain", "skip", "numberPatches", "", "audioStrip", "instrumentStrip", "addStrips", "metronomeStrip", "sounds", "", "saveValues", "compare"}); menu(tr("&Layout"), {"group", "ungroup", "keepGroup", "", "alignLeft", "alignCentre", "alignRight", "alignTop", "alignMiddle", "alignBottom", "spreadAcross", "spreadDown", "", "lift", "stamp", "", "learn"});
  menu(tr("&View"), {"modeLayout", "modeEdit", "modePerform", "modeFull", "", "showInspector", "showStrips", "showStage", "signalFlow", "longFaders", "", "showWorkspace", "showMappings", "", "musicalTyping", "pluginWindow", "midiMonitor", "tuner"}); menu(tr("&Perform"), {"prevPatch", "nextPatch", "prevSet", "nextSet", "", "play", "record", "metronome", "tap", "", "masterMute", "panic"}); menu(tr("&Help"), {"about"});
}

// ---------------------------------------------------------------- toolbar
QWidget* MainWindow::makeBar() {
  auto* w = new QWidget; w->setObjectName("bar"); w->setFixedHeight(48); auto* h = new QHBoxLayout(w); h->setContentsMargins(8, 4, 10, 4); h->setSpacing(4);
  auto btn = [&](const char* id, bool text = false) { auto* b = new QToolButton; b->setDefaultAction(action(id)); b->setIconSize({20, 20}); b->setMinimumSize(34, 32); b->setFocusPolicy(Qt::TabFocus); b->setToolButtonStyle(text ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly); const QString n = QString(action(id)->text()).remove('&'), k = action(id)->shortcut().toString(QKeySequence::NativeText); b->setAccessibleName(n); b->setToolTip(k.isEmpty() ? n : n + "  (" + k + ")"); h->addWidget(b); return b; };
  btn("modeLayout", true); btn("modeEdit", true); btn("modePerform", true); btn("modeFull"); h->addSpacing(12);
  auto* box = new QWidget; box->setWhatsThis(tr("Processor load, memory in use, and a mark that lights up when MIDI arrives.")); auto* bl = new QHBoxLayout(box); bl->setContentsMargins(0, 0, 0, 0); bl->setSpacing(6); lamp_ = new QWidget; lamp_->setObjectName("lamp"); lamp_->setAttribute(Qt::WA_StyledBackground); lamp_->setFixedSize(9, 9); lamp_->setAccessibleName(tr("MIDI activity")); load_ = new QLabel; load_->setProperty("role", "dim"); load_->setFixedWidth(118); bl->addWidget(lamp_); bl->addWidget(load_); h->addWidget(box); h->addSpacing(8);
  tempo_ = new QDoubleSpinBox; tempo_->setRange(20, 400); tempo_->setDecimals(1); tempo_->setSuffix(tr(" bpm")); tempo_->setFixedWidth(86); tempo_->setKeyboardTracking(false); tempo_->setAccessibleName(tr("Tempo")); tempo_->setFocusPolicy(Qt::ClickFocus); tempo_->setWhatsThis(tr("Tempo of the concert. A patch or set can have its own.")); connect(tempo_, &QDoubleSpinBox::valueChanged, this, [this](double v) { s_.engine.setTempo(v); }); h->addWidget(tempo_);
  for (auto* i : {"tap", "metronome", "play", "record"}) btn(i); h->addSpacing(8);
  struct Elided : QLabel { void paintEvent(QPaintEvent*) override { if (width() > 60) { QPainter p(this); p.setPen(theme::text); p.drawText(rect(), Qt::AlignCenter, fontMetrics().elidedText(text(), Qt::ElideRight, width())); } } };
  now_ = new Elided; now_->setAlignment(Qt::AlignCenter); now_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); now_->setTextFormat(Qt::PlainText); auto f = now_->font(); f.setPixelSize(17); f.setBold(true); now_->setFont(f); now_->setAccessibleName(tr("Sounding patch")); h->addWidget(now_, 1); h->addSpacing(8);
  for (auto* i : {"tuner", "panic", "masterMute"}) btn(i); h->addSpacing(6); auto* mv = new QVBoxLayout; mv->setSpacing(2); mv->setContentsMargins(0, 0, 0, 0); master_ = new ValueControl(ValueControl::FaderH, tr("Master level"), gainToPos(1)); master_->setMinimumWidth(150); master_->setMaximumWidth(150); master_->setFixedHeight(24); master_->setWhatsThis(tr("Level of the whole concert. Double click returns to 0 dB.")); meter_ = new Meter(true); meter_->setFixedWidth(150); mv->addWidget(master_); mv->addWidget(meter_); h->addLayout(mv);
  connect(master_, &ValueControl::moved, this, [this](float v) { s_.setMaster(posToGain(v)); }); return w;
}
void MainWindow::refreshBar() {
  auto& e = s_.engine; static int n = 0; if (n++ % 15 == 0) { double mb = 0;
#ifdef Q_OS_LINUX
    QFile f("/proc/self/statm"); if (f.open(QIODevice::ReadOnly)) mb = f.readAll().split(' ').value(1).toDouble() * double(sysconf(_SC_PAGESIZE)) / 1048576;
#endif
    load_->setText(mb > 0 ? tr("CPU %1 %  %2 MB").arg(std::lround(e.cpu() * 100)).arg(std::lround(mb)) : tr("CPU %1 %").arg(std::lround(e.cpu() * 100))); }
  const uint32_t x = e.driver() ? e.driver()->xrunCount() : 0; if (x > dropouts_) dropoutAt_ = s_.now(); dropouts_ = x;
  const bool drops = x && s_.now() - dropoutAt_ < 10000; if (drops) load_->setText(tr("Dropouts: %1").arg(x));
  if (const QString role = drops ? "warn" : "dim"; load_->property("role") != role) { load_->setProperty("role", role); load_->style()->unpolish(load_); load_->style()->polish(load_); load_->setToolTip(x ? tr("The sound broke up %1 times since the audio device was opened. A larger buffer helps.").arg(x) : QString()); }
  if (const auto r = e.lastError(); r != recordError_) { recordError_ = r; if (!r.empty() && !e.recording()) recordErrorAt_ = s_.now(); }
  if (s_.now() >= missingLook_) { missingLook_ = s_.now() + 1000; const QString m = Session::headless() && s_.midiInputs().isEmpty() ? s_.missing({"-"}) : s_.missing(s_.midiInputs()); if (m != missing_) { missing_ = m; missingAt_ = s_.now(); } }   // said once, for a while
  QStringList loud; for (auto* n : s_.livePath()) for (auto& x : n->strips) if (e.feedbackMuted(x->uid)) loud << q(x->name);
  const QString why = !s_.audioProblem().isEmpty() ? tr("No sound: %1. OpenStage keeps trying to open the device.").arg(s_.audioProblem()) : !loud.isEmpty() ? tr("Feedback: %1 is silent until it stops.").arg(loud.join(", ")) : s_.now() - recordErrorAt_ < 20000 ? tr("Nothing is being recorded: %1").arg(q(recordError_)) : !s_.audioNote().isEmpty() ? s_.audioNote() : s_.now() - missingAt_ < 15000 ? missing_ : QString();
  if (why != alert_->text()) alert_->setText(why); alert_->setVisible(!why.isEmpty());
  const bool lit = s_.now() - s_.lastMidi < 150; if (lamp_->property("lit").toBool() != lit || !lamp_->property("lit").isValid()) { lamp_->setProperty("lit", lit); lamp_->setStyleSheet("#lamp{background:" + (lit ? on : raised).name() + ";}"); }
  if (!tempo_->hasFocus() && std::abs(tempo_->value() - e.tempo()) > .05) { const QSignalBlocker b(tempo_); tempo_->setValue(e.tempo()); }
  auto set = [&](const char* id, bool v) { auto* a = action(id); if (a->isChecked() != v) a->setChecked(v); }; set("play", e.playing()); set("record", e.recording()); set("metronome", e.metronomeOn()); set("masterMute", e.masterMute()); set("tuner", tuner_ && tuner_->isVisible());
  master_->show01(gainToPos(s_.master())); float p[2] = {}; e.masterMeter(p); meter_->set(p[0], p[1]);
}
void MainWindow::refreshTitle() {
  setWindowTitle(s_.title() + (s_.dirty() ? " *" : "") + " - OpenStage"); auto p = pathTo(s_.root(), s_.engine.currentPatch()); const QString pend = q(s_.engine.pendingPatch()); QString t = p.empty() ? tr("No patch") : q(p.back()->name);
  if (!pend.isEmpty()) if (auto n = pathTo(s_.root(), pend.toStdString()); !n.empty()) t += tr("  then %1").arg(q(n.back()->name)); now_->setText(t); action("undo")->setEnabled(!s_.undoName().isEmpty()); action("redo")->setEnabled(!s_.redoName().isEmpty());
}

// ---------------------------------------------------------------- modes
void MainWindow::setMode(Mode m) {
  if (mode_ != FullMode && m == FullMode) before_ = mode_;
  if (m == FullMode && mode_ != FullMode) maximized_ = isMaximized();
  if (m != LayoutMode && mode_ == LayoutMode && action("learn")->isChecked()) learn(false);
  if (m >= PerformMode && mode_ < PerformMode) s_.autosave(); s_.onStage = m >= PerformMode;
  const bool wasFull = mode_ == FullMode; mode_ = m; int k = 0; for (auto* id : {"modeLayout", "modeEdit", "modePerform", "modeFull"}) action(id)->setChecked(k++ == int(m));
  stage->setMode(m == LayoutMode ? Workspace::LayoutMode : m == EditMode ? Workspace::EditMode : Workspace::PerformMode); arrange();
  if (m == FullMode) { showFullScreen(); if (QSettings().value("view/hidePointer").toBool()) stage->setCursor(Qt::BlankCursor); } else if (wasFull) { stage->unsetCursor(); maximized_ ? showMaximized() : showNormal(); }
  for (auto* id : {"cut", "paste", "pasteAlias", "duplicate", "delete", "rename", "newPatch", "newSet", "setFromSelection", "combine", "moveAgain", "numberPatches", "skip", "audioStrip", "instrumentStrip", "addStrips", "metronomeStrip"}) action(id)->setEnabled(m < PerformMode);   // one wrong key must not take the patch away on stage
  if (m >= PerformMode) stage->setFocus();
}
void MainWindow::arrange() {
  const bool edit = mode_ == EditMode, lay = mode_ == LayoutMode, work = edit || lay, ins = action("showInspector")->isChecked(), st = action("showStage")->isChecked() || !work;
  left_->setCurrentIndex(lay); bottom_->setCurrentIndex(lay); left_->setVisible(edit || (lay && ins)); bottom_->setVisible(lay || (edit && (ins || !st))); strips->setVisible(edit && action("showStrips")->isChecked()); middle_->setVisible(st); tabs_->setVisible(edit); scroll_->setVisible(!edit || !tabs_->currentIndex()); table_->setVisible(edit && tabs_->currentIndex()); if (!lay && !scroll_->widgetResizable()) { palette->zoom->setCurrentIndex(0); scroll_->setWidgetResizable(true); }
  if (!leave_) {   // full screen without a keyboard at hand
    leave_ = new QToolButton(this); leave_->setObjectName("leaveFull"); leave_->setText(QString(QChar(0x2715))); leave_->setAccessibleName(tr("Leave full screen")); leave_->setToolTip(tr("Leave full screen")); leave_->setFocusPolicy(Qt::NoFocus); leave_->setCursor(Qt::ArrowCursor); leave_->setGeometry(10, 10, 36, 36);
    leave_->setStyleSheet("QToolButton{border-radius:18px;padding:0;min-height:0;}"); connect(leave_, &QToolButton::clicked, this, [this] { setMode(before_); });
  }
  leave_->setVisible(mode_ == FullMode); leave_->raise();
  keepAwake(mode_ >= PerformMode && QSettings().value("view/awake", true).toBool());
  bar_->setVisible(mode_ != FullMode); menuBar()->setVisible(mode_ != FullMode); help_->setVisible(mode_ != FullMode && QSettings().value("view/help", true).toBool());
}
void MainWindow::endTyping() { for (int n : std::as_const(typed_)) s_.engine.midi({typeTo_, 0x80, uint8_t(n), 0}); if (!typed_.isEmpty() || !typeTo_.empty()) s_.engine.midi({typeTo_, 0xb0, 64, 0}); typed_.clear(); typeTo_.clear(); }
bool MainWindow::typeNotes(QKeyEvent* k) {
  static const QString keys = "AWSEDFTGYHUJKOLP"; const bool down = k->type() != QEvent::KeyRelease; const int key = k->key(), at = key > 0 && key < 128 ? int(keys.indexOf(QChar(key))) : -1;
  if (k->modifiers() & ~Qt::ShiftModifier && down) return false;
  if (at < 0 && !QString("ZXCV").contains(QChar(key & 0xffff)) && key != Qt::Key_Tab) return false;
  if (key > 127 && key != Qt::Key_Tab) return false;
  if (k->type() == QEvent::ShortcutOverride || k->isAutoRepeat()) return true;
  if (typeTo_.empty()) { typeTo_ = "Musical typing"; for (auto& c : s_.layout().controls) if (c.type == ControlType::Keyboard) { typeTo_ = c.uid; break; } }   // as if played on the keyboard of the stage
  if (key == Qt::Key_Tab) s_.engine.midi({typeTo_, 0xb0, 64, uint8_t(down ? 127 : 0)});
  else if (at >= 0) { if (down) { const int n = 60 + 12 * typeOctave_ + at; if (n < 128 && n >= 0 && !typed_.contains(key)) { typed_[key] = n; s_.engine.midi({typeTo_, 0x90, uint8_t(n), uint8_t(typeVelocity_)}); } } else if (typed_.contains(key)) s_.engine.midi({typeTo_, 0x80, uint8_t(typed_.take(key)), 0}); }
  else if (down) { if (key == Qt::Key_Z || key == Qt::Key_X) typeOctave_ = std::clamp(typeOctave_ + (key == Qt::Key_X ? 1 : -1), -5, 4); else typeVelocity_ = std::clamp(typeVelocity_ + (key == Qt::Key_V ? 10 : -10), 10, 127); help_->setText(tr("Musical typing: from %1, velocity %2").arg(noteName(60 + 12 * typeOctave_)).arg(typeVelocity_)); }
  return true;
}
bool MainWindow::eventFilter(QObject* o, QEvent* e) {
  // Names come from files of other people: a label or tool tip is markup only where the program says so.
  if (e->type() == QEvent::Polish) if (auto* l = qobject_cast<QLabel*>(o); l && l->textFormat() == Qt::AutoText) l->setTextFormat(Qt::PlainText);
  if (const auto t = e->type(); (t == QEvent::KeyPress || t == QEvent::KeyRelease || t == QEvent::ShortcutOverride) && o->isWidgetType() && action("musicalTyping")->isChecked()) {
    auto text = [](QWidget* f) { return f && (f->inherits("QLineEdit") || f->inherits("QAbstractSpinBox") || f->inherits("QPlainTextEdit") || f->inherits("QTextEdit") || f->inherits("QKeySequenceEdit") || f->inherits("QMenu") || f->window()->inherits("QDialog")); }; const bool writes = text(static_cast<QWidget*>(o)) || text(QApplication::focusWidget()) || (o == stage && patches->naming());
    if ((!writes || t == QEvent::KeyRelease) && typeNotes(static_cast<QKeyEvent*>(e))) { e->accept(); return true; }
  } else if (t == QEvent::ApplicationDeactivate) endTyping();
  if (e->type() == QEvent::Enter && o->isWidgetType()) setHelp(static_cast<QWidget*>(o));
  else if (e->type() == QEvent::ShortcutOverride && o->isWidgetType()) {   // a button reached with Tab keeps the space bar
    auto* k = static_cast<QKeyEvent*>(e); if (o == stage && mode_ >= PerformMode && patches->naming() && !(k->modifiers() & ~Qt::ShiftModifier)) { e->accept(); return true; }
    if (k->key() == Qt::Key_Space && !k->modifiers() && (qobject_cast<QAbstractButton*>(o) || qobject_cast<QComboBox*>(o))) { e->accept(); return true; }
  } else if (e->type() == QEvent::Close && o == monitor_) action("midiMonitor")->setChecked(false);
  else if (e->type() == QEvent::KeyPress && o == stage && mode_ >= PerformMode) {
    auto* k = static_cast<QKeyEvent*>(e); if (k->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) return false;
    if (patches->typeName(*k) || patches->typeNumber(k->text())) return true;
    switch (k->key()) { case Qt::Key_Escape: setMode(mode_ == FullMode ? before_ : EditMode); return true; case Qt::Key_Down: case Qt::Key_Right: case Qt::Key_PageDown: k->key() == Qt::Key_Right ? patches->stepSet(1) : patches->step(1); return true; case Qt::Key_Up: case Qt::Key_PageUp: patches->step(-1); return true; case Qt::Key_Left: patches->stepSet(-1); return true; case Qt::Key_P: s_.engine.perform(Action::Panic); return true; case Qt::Key_M: s_.engine.perform(Action::MasterMute); return true; default: break; }
  }
  return QMainWindow::eventFilter(o, e);
}
void MainWindow::setHelp(QWidget* w) {
  for (; w; w = w->parentWidget()) { QString t = w->whatsThis(), n; if (auto* b = qobject_cast<QToolButton*>(w); b && b->defaultAction()) { t = b->defaultAction()->whatsThis(); n = b->accessibleName(); } if (!t.isEmpty()) { help_->setText(n.isEmpty() || n == t ? t : n + ": " + t); return; } if (w->isWindow()) break; }
  help_->setText(mode_ == LayoutMode ? tr("Drag controls in from below, then tie them to your hardware with Learn.") : mode_ == EditMode ? tr("Pick a patch on the left, change its strips on the right, click a control on the stage to map it.") : tr("Arrows change patch and set, F and a name finds a patch, P is panic, M mutes, Esc goes back."));
}

// ---------------------------------------------------------------- learning
void MainWindow::learn(bool on) {
  action("learn")->setChecked(on);
  if (mode_ == LayoutMode) { stage->setLearning(on); if (on) armLearn(); else s_.engine.learn(nullptr); return; }
  stage->setLearning(false); s_.engine.learn(nullptr);
  if (on && s_.focus() == Session::OnControl) { inspector->openTab(tr("Mappings")); inspector->mapping->setLearning(true); help_->setText(tr("Now move a fader or a plug-in parameter: the control takes it over.")); } else if (!on) inspector->mapping->setLearning(false);
}
void MainWindow::armLearn() {
  s_.engine.learn([this](const Assignment& a, const MidiIn&) {
    if (!stage->learning()) return;
    if (!s_.controls().isEmpty()) { const auto also = s_.assignHardware(s_.controls().last(), a); help_->setText(also.isEmpty() ? tr("Learned. Pick the next control, or press Learn again to stop.") : tr("Learned. %1 listens to the same thing.").arg(also)); }
    QTimer::singleShot(400, this, [this] { if (stage->learning()) armLearn(); });    // the rest of the same movement is let go
  });
}

// ---------------------------------------------------------------- windows
PluginWindow* MainWindow::openPlugin(const QString& strip, int slot) {
  plugins_.removeIf([](auto& p) { return !p; }); for (auto& p : plugins_) if (p->matches(strip, slot) && p->alive()) { p->show(); p->raise(); p->activateWindow(); return p; }
  auto* x = s_.slot(strip.toStdString(), slot); if (!x || x->id.empty() || x->id == "foreign") return nullptr;
  auto* w = new PluginWindow(s_, strip, slot, QSettings().value("view/onTop", true).toBool() ? this : nullptr); plugins_ << w; w->show(); if (x->id.rfind("vst3:", 0) == 0 && !Session::headless()) w->nativeEditor(); return w;
}
void MainWindow::showTuner(bool on) { if (!tuner_) tuner_ = new TunerWindow(s_, this); tuner_->setVisible(on); if (on) { tuner_->raise(); tuner_->activateWindow(); } action("tuner")->setChecked(on); }
void MainWindow::tell(const QString& t, const QString& text) { auto* m = new QMessageBox(QMessageBox::Warning, t, text, QMessageBox::Ok, this); m->setAttribute(Qt::WA_DeleteOnClose); m->open(); }

// ---------------------------------------------------------------- files
void MainWindow::startUp(int choice) {
  if (choice == 0) return newDialog();
  if (choice != 2 && !s_.recent().isEmpty() && openConcert(s_.recent().first()) && choice == 3) setMode(FullMode);
}
void MainWindow::askMidiFiles() {   // the answer holds for exactly the files that are shown
  const auto held = s_.heldMidiFiles(); QStringList l, keys; for (auto& h : held) { keys << h.key; l << tr("%1, to %2").arg(h.name, h.port.isEmpty() ? tr("no port") : h.port); }
  if (auto* was = findChild<QMessageBox*>("midiFiles")) { if (was->property("keys").toStringList() == keys) return; was->disconnect(this); delete was; }   // about another concert
  if (held.empty()) return;
  auto* m = new QMessageBox(QMessageBox::Question, tr("MIDI files"), tr("This concert sends MIDI files to your instruments. They can change the settings and sounds that an instrument has stored. Send them only if you trust where the concert comes from.") + "\n\n" + QStringList(l.mid(0, 12)).join("\n") + (l.size() > 12 ? "\n" + tr("and %1 more, listed under the details").arg(l.size() - 12) : QString()), QMessageBox::NoButton, this);
  m->setObjectName("midiFiles"); m->setProperty("keys", keys); m->setTextFormat(Qt::PlainText); m->setAttribute(Qt::WA_DeleteOnClose); if (l.size() > 12) m->setDetailedText(l.join("\n")); auto* yes = m->addButton(tr("Send them"), QMessageBox::AcceptRole); auto* no = m->addButton(tr("Do not send"), QMessageBox::RejectRole); m->setDefaultButton(no); m->setEscapeButton(no);
  connect(m, &QMessageBox::finished, this, [this, m, yes, keys] { s_.answerMidiFiles(keys, m->clickedButton() == yes); }); m->open();
}
void MainWindow::openAsked(const QString& p) {
  if (isMinimized()) setWindowState(windowState() & ~Qt::WindowMinimized); raise(); activateWindow();
  if (!p.isEmpty() && (s_.path().isEmpty() || QFileInfo(p).canonicalFilePath() != QFileInfo(s_.path()).canonicalFilePath())) guard([this, p] { openConcert(p); });
}
bool MainWindow::openConcert(const QString& p) {
  QString e; if (!s_.open(p, &e)) { tell(tr("Open concert"), tr("%1 could not be opened.\n%2").arg(QFileInfo(p).fileName(), e)); return false; }
  askMidiFiles(); if (s_.doc().damaged) tell(tr("Open concert"), tr("A part of this concert is damaged: built-in instruments and effects, their files and some mappings could not be read. Use a backup if you have one. Saving keeps what is left of that part inside the concert."));
  if (const auto n = s_.doc().warnings.size()) help_->setText(tr("%1 things could not be brought over. See the last tab of the concert's inspector.").arg(n)); return true;
}
QString MainWindow::chooseBundle(const QString& title, const QString& ext) {   // concerts and patches are folders; a plain file of the same kind is accepted too
  QFileDialog d(this, title, QSettings().value("dir", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).toString()); d.setOption(QFileDialog::DontUseNativeDialog); d.setFileMode(QFileDialog::Directory); d.setOption(QFileDialog::ShowDirsOnly, false); d.setNameFilter("*." + ext); d.setLabelText(QFileDialog::Accept, tr("Open"));
  if (!d.exec() || d.selectedFiles().isEmpty()) return {}; const QString p = d.selectedFiles().first(); QSettings().setValue("dir", QFileInfo(p).absolutePath()); if (!p.endsWith("." + ext)) { tell(title, tr("Choose something that ends in .%1").arg(ext)); return {}; } return p;
}
void MainWindow::saveWhere(const QString& title, const QString& name, const QString& ext, std::function<bool(const QString&, QString*)> write, std::function<void()> then) {
  auto* d = new QDialog(this); d->setObjectName("saveDialog"); d->setAttribute(Qt::WA_DeleteOnClose); d->setWindowTitle(title); d->resize(460, 0); auto* f = new QFormLayout(d); auto* n = new QLineEdit(name); n->setObjectName("name"); auto* dir = new QPushButton(QSettings().value("dir", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).toString()); dir->setObjectName("dir"); dir->setAutoDefault(false); f->addRow(tr("Name"), n); f->addRow(tr("Folder"), dir); auto* note = new QLabel; note->setProperty("role", "warn"); note->setWordWrap(true); f->addRow(note); auto* b = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel); f->addRow(b);
  auto file = [=] { QString x = n->text().trimmed(); if (x.endsWith("." + ext)) x.chop(ext.size() + 1); return x.isEmpty() || x.contains('/') || x.startsWith('.') ? QString() : dir->text() + "/" + x + "." + ext; };
  auto look = [=] { const auto p = file(); b->button(QDialogButtonBox::Save)->setEnabled(!p.isEmpty()); const bool there = !p.isEmpty() && QFileInfo::exists(p); b->button(QDialogButtonBox::Save)->setText(there ? tr("Replace") : tr("Save")); note->setText(there ? tr("There is already one with this name. It will be replaced.") : QString()); }; look();
  connect(n, &QLineEdit::textChanged, d, look); connect(dir, &QPushButton::clicked, d, [=] { const auto x = QFileDialog::getExistingDirectory(d, tr("Folder"), dir->text()); if (!x.isEmpty()) { dir->setText(x); look(); } }); connect(b, &QDialogButtonBox::rejected, d, &QDialog::reject);
  connect(b, &QDialogButtonBox::accepted, d, [=] { QString e; if (!write(file(), &e)) { note->setText(e.isEmpty() ? tr("It could not be written.") : e); return; } QSettings().setValue("dir", dir->text()); d->accept(); if (then) then(); }); d->open();
}
void MainWindow::save(bool as, std::function<void()> then) {
  if (as || s_.path().isEmpty()) return saveWhere(tr("Save concert"), s_.title(), "concert", [this](const QString& p, QString* e) { return s_.save(p, e); }, then);
  QString e; if (!s_.save({}, &e)) tell(tr("Save concert"), e); else { help_->setText(tr("Saved.")); if (then) then(); }
}
void MainWindow::guard(std::function<void()> then) {
  if (!s_.dirty()) return then(); auto* m = new QMessageBox(QMessageBox::Question, tr("Unsaved changes"), tr("%1 has changes that are not saved.").arg(s_.title()), QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, this); m->setObjectName("unsaved"); m->setAttribute(Qt::WA_DeleteOnClose);
  connect(m, &QMessageBox::finished, this, [this, then](int r) { if (r == QMessageBox::Save) save(false, then); else if (r == QMessageBox::Discard) then(); }); m->open();
}
void MainWindow::closeEvent(QCloseEvent* e) {
  if (!sure_ && s_.dirty()) { e->ignore(); guard([this] { sure_ = true; close(); }); return; } if (!s_.recoverable()) s_.discardRecovery(); for (auto& p : plugins_) if (p) p->close(); e->accept();
}
void MainWindow::newDialog() {
  auto* d = new QDialog(this); d->setObjectName("newDialog"); d->setAttribute(Qt::WA_DeleteOnClose); d->setWindowTitle(tr("New concert")); d->resize(560, 330); auto* v = new QVBoxLayout(d); auto* h = new QHBoxLayout; auto* l = new QListWidget; l->setMaximumWidth(190); l->addItems(templateNames()); l->setAccessibleName(tr("Templates")); auto* pic = new QLabel; pic->setAlignment(Qt::AlignCenter); auto* text = new QLabel; text->setWordWrap(true); auto* r = new QVBoxLayout; r->addWidget(pic, 1); r->addWidget(text); h->addWidget(l); h->addLayout(r, 1); v->addLayout(h, 1); auto* b = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel); b->button(QDialogButtonBox::Ok)->setText(tr("Create")); v->addWidget(b);
  const QStringList about{tr("Eight patches for one keyboard: pianos, organ, pads, strings, brass, a split and a lead."), tr("Four guitar chains, foot switches for patch, tuner and tap, and a pedal."), tr("Four voice chains with the same foot controls."), tr("Drawbars on the stage and two keyboards on two MIDI channels."), tr("One empty patch and a small stage, to build your own.")};
  connect(l, &QListWidget::currentRowChanged, d, [=](int i) { pic->setPixmap(controlPicture(makeTemplate(templateNames()[i])->root->layout.controls, {330, 200})); text->setText(about[i]); }); l->setCurrentRow(0); connect(l, &QListWidget::itemActivated, d, &QDialog::accept); connect(b, &QDialogButtonBox::rejected, d, &QDialog::reject); connect(b, &QDialogButtonBox::accepted, d, &QDialog::accept);
  connect(d, &QDialog::accepted, this, [=, this] { const auto n = templateNames()[l->currentRow()]; guard([this, n] { s_.create(n); }); }); d->open();
}
void MainWindow::offerRecovery() {
  const auto r = s_.recoverable(); if (!r) return; auto* m = new QMessageBox(QMessageBox::Question, tr("Unfinished concert"), tr("OpenStage did not close well last time. %1 was kept with its last changes.").arg(r->original.isEmpty() ? tr("The concert") : QFileInfo(r->original).completeBaseName()), QMessageBox::NoButton, this); m->setObjectName("recovery"); m->setAttribute(Qt::WA_DeleteOnClose);
  auto* yes = m->addButton(tr("Bring it back"), QMessageBox::AcceptRole); auto* no = m->addButton(tr("Throw it away"), QMessageBox::DestructiveRole); m->addButton(tr("Later"), QMessageBox::RejectRole); connect(m, &QMessageBox::buttonClicked, this, [=, this](QAbstractButton* b) { if (b == yes) { QString e; if (!s_.recover(&e)) tell(tr("Unfinished concert"), e); } else if (b == no) s_.discardRecovery(); }); m->open();
}

}  // namespace osg::ui
