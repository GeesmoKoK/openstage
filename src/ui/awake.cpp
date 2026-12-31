#include "awake.h"
#include "session.h"
#include <QCoreApplication>
#ifdef Q_OS_WIN
#include <windows.h>
#elif defined(Q_OS_MACOS)
#include <IOKit/pwr_mgt/IOPMLib.h>
#elif defined(OPENSTAGE_DBUS)
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#endif

namespace osg::ui {
static bool wanted = false;
bool staysAwake() { return wanted; }

#if defined(OPENSTAGE_DBUS) && !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
static uint cookie = 0; static bool asking = false;
static QDBusMessage saver(const char* method) { return QDBusMessage::createMethodCall("org.freedesktop.ScreenSaver", "/org/freedesktop/ScreenSaver", "org.freedesktop.ScreenSaver", method); }
static void apply() {   // never waits for the desktop: MIDI is handled on this thread
  if (asking || wanted == (cookie != 0)) return;
  auto bus = QDBusConnection::sessionBus(); if (!bus.isConnected()) return;
  if (!wanted) { auto m = saver("UnInhibit"); m << cookie; bus.send(m); cookie = 0; return; }
  auto m = saver("Inhibit"); m << QString("OpenStage") << QObject::tr("A concert is being played"); asking = true;
  auto* w = new QDBusPendingCallWatcher(bus.asyncCall(m), QCoreApplication::instance());
  QObject::connect(w, &QDBusPendingCallWatcher::finished, w, [w] {
    QDBusPendingReply<uint> r = *w; w->deleteLater(); asking = false;
    if (r.isError()) { qWarning("The screen saver cannot be held off: %s", qPrintable(r.error().message())); return; }
    cookie = r.value(); apply();   // perhaps no longer wanted
  });
}
#elif defined(Q_OS_WIN)
static void apply() { SetThreadExecutionState(wanted ? ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED : ES_CONTINUOUS); }
#elif defined(Q_OS_MACOS)
static void apply() {
  static IOPMAssertionID id = kIOPMNullAssertionID;
  if (wanted && id == kIOPMNullAssertionID) IOPMAssertionCreateWithName(kIOPMAssertionTypeNoDisplaySleep, kIOPMAssertionLevelOn, CFSTR("OpenStage: a concert is being played"), &id);
  else if (!wanted && id != kIOPMNullAssertionID) { IOPMAssertionRelease(id); id = kIOPMNullAssertionID; }
}
#else
static void apply() {}
#endif
void keepAwake(bool on) { if (on == wanted) return; wanted = on; if (!Session::headless()) apply(); }
}  // namespace osg::ui
