// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
// orangesyncd - the background service: owns the profiles, the scheduler, the watchers and the engine.
#include "dbusservice.hpp"
#include "i18n.hpp"
#include "syncengine.hpp"
#include "syncmanager.hpp"
#include "wire.hpp"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QSocketNotifier>

#include <csignal>
#include <cstdio>
#include <sys/socket.h>
#include <unistd.h>

namespace {
int signalFds[2] = {-1, -1};

void onUnixSignal(int)
{
    const char byte = 1;
    [[maybe_unused]] const auto written = ::write(signalFds[0], &byte, sizeof(byte));
}
} // namespace

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);
    // Same names as the GUI, so both use the same profiles, settings, state and history.
    QCoreApplication::setOrganizationName(QStringLiteral("orangesync"));
    QCoreApplication::setApplicationName(QStringLiteral("orangesync"));
    QCoreApplication::setApplicationVersion(QStringLiteral(PROJECT_VERSION));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("OrangeSync background synchronization service"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.process(app);

    qRegisterMetaType<SyncProfile>("SyncProfile");
    qRegisterMetaType<SyncResult>("SyncResult");
    qRegisterMetaType<PlanItem>("PlanItem");
    qRegisterMetaType<PlanStats>("PlanStats");
    qRegisterMetaType<QList<PlanItem>>("QList<PlanItem>");
    qRegisterMetaType<LogLevel>("LogLevel");

    I18n::instance().setLanguage(QSettings().value(QStringLiteral("language"), QStringLiteral("pl")).toString()
                                         == QLatin1String("en")
                                     ? I18n::Lang::EN
                                     : I18n::Lang::PL);

    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, signalFds) != 0) {
        std::fputs("orangesyncd: cannot create the signal socket\n", stderr);
        return 1;
    }
    QSocketNotifier notifier(signalFds[1], QSocketNotifier::Read);
    QObject::connect(&notifier, &QSocketNotifier::activated, &app, &QCoreApplication::quit);
    std::signal(SIGTERM, onUnixSignal);
    std::signal(SIGINT, onUnixSignal);

    SyncManager manager;
    DaemonService service(manager, QDBusConnection::sessionBus());
    const QString sibling = QCoreApplication::applicationDirPath() + QStringLiteral("/orangesync");
    if (QFileInfo(sibling).isExecutable())
        service.setGuiProgram(sibling);
    // Profiles are loaded before the name appears, so the first client never sees an empty list.
    manager.load();
    if (!service.registerOnBus(QString::fromLatin1(Wire::kService))) {
        std::fputs("orangesyncd: already running, or no D-Bus session bus\n", stderr);
        return 0;
    }
    // Do not linger after the session ends when nobody stops us (no systemd): leave when the bus goes away.
    // (QDBusConnection only offers string-based signal connections.)
    QDBusConnection::sessionBus().connect(QString(), QStringLiteral("/org/freedesktop/DBus/Local"),
                                          QStringLiteral("org.freedesktop.DBus.Local"), QStringLiteral("Disconnected"),
                                          &app, SLOT(quit()));
    return app.exec();
}
