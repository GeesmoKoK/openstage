#include <QApplication>
#include <QCommandLineParser>
#include <QTimer>
#include "ui/main_window.h"
#include "ui/look.h"
#include "ui/single.h"
#include <QMessageBox>

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  app.setOrganizationName("OpenStage"); app.setApplicationName("OpenStage"); app.setApplicationVersion(OPENSTAGE_VERSION); app.setDesktopFileName("openstage");
  QSettings::setDefaultFormat(QSettings::IniFormat);
  QCommandLineParser p; p.setApplicationDescription(QObject::tr("A host for playing keyboards, guitar and voice on stage.")); p.addHelpOption(); p.addVersionOption();
  p.addPositionalArgument("file", QObject::tr("Concert to open."), "[file]");
  p.addOptions({{"open", QObject::tr("Concert to open."), "file"}, {"template", QObject::tr("Start from a template."), "name"}, {"mode", QObject::tr("layout, edit, perform or full."), "mode"}, {"select", QObject::tr("Patch, set or strip to select."), "name"}, {"screenshot", QObject::tr("Write a picture of the window and quit."), "png"}, {"size", QObject::tr("Window size."), "WxH"}});
  p.addOption({"another", QObject::tr("Start even if OpenStage is running already.")});
  p.process(app);
  osg::ui::applyLook(app);
  osg::ui::Single single(osg::ui::dataDir());   // two copies would both answer the keyboard and write over each other's concert
  const bool one = !p.isSet("another") && !p.isSet("screenshot");
  if (one) if (const auto r = single.start(p.isSet("open") ? p.value("open") : p.positionalArguments().value(0)); r == osg::ui::Single::Handed) return 0;
    else if (r == osg::ui::Single::Silent && QMessageBox::question(nullptr, "OpenStage", QObject::tr("OpenStage is running already, but it does not answer. Start another one?")) != QMessageBox::Yes) return 0;
  osg::ui::Session s;
  osg::ui::MainWindow w(s);
  if (const auto z = p.value("size").split('x'); z.size() == 2 && z[0].toInt() > 0 && z[1].toInt() > 0) w.resize(z[0].toInt(), z[1].toInt());
  const QString shot = p.value("screenshot"), file = p.isSet("open") ? p.value("open") : p.positionalArguments().value(0);
  if (!shot.isEmpty()) qputenv("OPENSTAGE_NULL_AUDIO", "1");
  QString error; const bool audio = s.openAudio(&error); s.openMidi();
  if (!file.isEmpty()) { QString e; if (!shot.isEmpty()) { if (!s.open(file, &e)) { qCritical("%s", qPrintable(e)); return 1; } } else QTimer::singleShot(0, &w, [&, file] { w.openConcert(file); }); }
  else if (p.isSet("template")) s.create(p.value("template"));
  if (const auto name = p.value("select").toStdString(); !name.empty()) {
    std::function<bool(osg::Node&)> find = [&](osg::Node& n) { if (n.name == name) { s.selectNode(std::string(n.uid)); return true; } for (auto& t : n.strips) if (t->name == name) { s.selectNode(std::string(n.uid)); s.selectStrip(std::string(t->uid)); return true; } for (auto& c : n.children) if (find(*c)) return true; return false; };
    if (!find(s.root())) qWarning("Nothing is called %s", name.c_str());
  }
  const int mode = int(QStringList{"layout", "edit", "perform", "full"}.indexOf(p.value("mode"))); w.show();
  if (mode >= 0) w.setMode(osg::ui::MainWindow::Mode(mode));
  if (one) single.listen([&w](const QString& f) { w.openAsked(f); });
  if (!shot.isEmpty()) QTimer::singleShot(700, &w, [&] { app.exit(w.grab().save(shot) ? 0 : 1); });
  else {
    if (!audio) QTimer::singleShot(200, &w, [&w, error] { qWarning("%s", qPrintable(error)); w.action("settings")->trigger(); });
    if (s.recoverable()) w.offerRecovery();
    else if (file.isEmpty() && !p.isSet("template")) QTimer::singleShot(0, &w, [&] { w.startUp(QSettings().value("start", 0).toInt()); });
  }
  return app.exec();
}
