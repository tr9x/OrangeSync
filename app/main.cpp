// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "i18n.hpp"
#include "ipc.hpp"
#include "mainwindow.hpp"
#include "profile.hpp"
#include "remotecontroller.hpp"
#include "syncengine.hpp"
#include "wire.hpp"

#include <QApplication>
#include <QCommandLineParser>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDir>
#include <QIcon>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMetaType>
#include <QSettings>
#include <QTimer>

#include <memory>
#include <utility>

namespace {

// Hands synchronization requests straight to the service (D-Bus activation starts it), so the Dolphin menu
// works without opening a window. False when the service cannot be reached this way.
bool forwardToService(const QList<Ipc::Command>& commands)
{
    for (const Ipc::Command& c : commands) {
        const QString method = c.kind == Ipc::Command::Kind::SyncPath ? QStringLiteral("SyncPath")
                                                                      : QStringLiteral("SyncByName");
        QDBusMessage msg = QDBusMessage::createMethodCall(
            QString::fromLatin1(Wire::kService), QString::fromLatin1(Wire::kPath),
            QString::fromLatin1(Wire::kInterface), method);
        msg << c.argument;
        if (QDBusConnection::sessionBus().call(msg, QDBus::Block, 10000).type() == QDBusMessage::ErrorMessage)
            return false;
    }
    return true;
}

} // namespace

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("orangesync"));
    QCoreApplication::setApplicationName(QStringLiteral("orangesync"));
    QCoreApplication::setApplicationVersion(QStringLiteral(PROJECT_VERSION));
    QGuiApplication::setDesktopFileName(QStringLiteral("orangesync"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("OrangeSync"));
    QApplication::setQuitOnLastWindowClosed(false);

    QIcon icon = QIcon::fromTheme(QStringLiteral("orangesync"));
    if (icon.isNull())
        icon = QIcon(QStringLiteral(":/icons/orangesync.svg"));
    QApplication::setWindowIcon(icon);

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("LAN folder synchronization with Samba/SMB servers"));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption minimized(QStringLiteral("minimized"), QStringLiteral("Start minimized to the system tray"));
    parser.addOption(minimized);
    QCommandLineOption syncPath(QStringLiteral("sync-path"),
                                QStringLiteral("Synchronize the profile that covers <folder>"), QStringLiteral("folder"));
    parser.addOption(syncPath);
    QCommandLineOption syncProfile(QStringLiteral("sync-profile"), QStringLiteral("Synchronize the profile <name>"),
                                   QStringLiteral("name"));
    parser.addOption(syncProfile);
    QCommandLineOption showLog(QStringLiteral("show-log"), QStringLiteral("Open the window on the log page"));
    parser.addOption(showLog);
    parser.process(app);

    QList<Ipc::Command> commands;
    if (parser.isSet(syncPath)) // made absolute here: the running instance has another working directory
        commands.append({Ipc::Command::Kind::SyncPath,
                         QDir::cleanPath(QDir::current().absoluteFilePath(parser.value(syncPath)))});
    if (parser.isSet(syncProfile))
        commands.append({Ipc::Command::Kind::SyncProfile, parser.value(syncProfile)});
    const bool onlySync = !commands.isEmpty() && !parser.isSet(showLog);
    if (parser.isSet(showLog))
        commands.append({Ipc::Command::Kind::ShowLog, qEnvironmentVariable("XDG_ACTIVATION_TOKEN")});

    // Single instance: a second launch hands its commands to the running one (or just raises its window).
    const QString serverName = QStringLiteral("orangesync-single-instance");
    {
        QLocalSocket probe;
        probe.connectToServer(serverName);
        if (probe.waitForConnected(300)) {
            QByteArray payload;
            for (const Ipc::Command& c : std::as_const(commands))
                payload += Ipc::encode(c);
            if (payload.isEmpty())
                payload = Ipc::encode({Ipc::Command::Kind::Show, qEnvironmentVariable("XDG_ACTIVATION_TOKEN")});
            probe.write(payload);
            probe.flush();
            probe.waitForBytesWritten(300);
            probe.waitForDisconnected(1000); // the server closes once it has read everything
            return 0;
        }
    }
    if (onlySync && forwardToService(commands))
        return 0;
    QLocalServer::removeServer(serverName);
    QLocalServer server;
    server.listen(serverName);

    qRegisterMetaType<SyncProfile>("SyncProfile");
    qRegisterMetaType<SyncResult>("SyncResult");
    qRegisterMetaType<PlanItem>("PlanItem");
    qRegisterMetaType<PlanStats>("PlanStats");
    qRegisterMetaType<QList<PlanItem>>("QList<PlanItem>");
    qRegisterMetaType<LogLevel>("LogLevel");

    QSettings settings;
    I18n::instance().setLanguage(settings.value(QStringLiteral("language"), QStringLiteral("pl")).toString()
                                         == QLatin1String("en")
                                     ? I18n::Lang::EN
                                     : I18n::Lang::PL);

    RemoteController controller;
    MainWindow window(&controller);

    // Synchronization requests need the profile list, so they wait until the service has answered.
    const auto waiting = std::make_shared<QList<Ipc::Command>>();
    const auto dispatch = [&controller, &window, waiting](const Ipc::Command& c) {
        using Kind = Ipc::Command::Kind;
        if (!controller.isConnected() && (c.kind == Kind::SyncPath || c.kind == Kind::SyncProfile))
            waiting->append(c);
        else
            window.handleCommand(c);
    };
    QObject::connect(&server, &QLocalServer::newConnection, &window, [&server, &window, dispatch] {
        while (QLocalSocket* s = server.nextPendingConnection()) {
            const auto read = [s, dispatch] {
                if (!s->canReadLine())
                    return;
                const QList<Ipc::Command> received = Ipc::decode(s->readAll());
                s->disconnectFromServer();
                for (const Ipc::Command& c : received)
                    dispatch(c);
            };
            QObject::connect(s, &QLocalSocket::readyRead, &window, read);
            QObject::connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            read(); // the data may already be buffered
        }
    });

    QObject::connect(&controller, &SyncController::connectionChanged, &window,
                     [&controller, &window, waiting, first = true](bool connected) mutable {
        if (!connected)
            return;
        // First run: offer the setup assistant once, when there is nothing configured yet.
        QSettings s;
        if (first && controller.profiles().isEmpty() && !s.value(QStringLiteral("wizardShown"), false).toBool()) {
            s.setValue(QStringLiteral("wizardShown"), true);
            QTimer::singleShot(0, &window, [&window] { window.runSetupWizard(); });
        }
        first = false;
        const QList<Ipc::Command> due = std::exchange(*waiting, {});
        for (const Ipc::Command& c : due)
            window.handleCommand(c);
    });

    const bool hidden = parser.isSet(minimized) || settings.value(QStringLiteral("startMinimized"), false).toBool();
    if (hidden)
        window.showMinimizedToTray();
    else
        window.show();

    controller.start();
    if (!commands.isEmpty())
        QTimer::singleShot(0, &window, [commands, dispatch] {
            for (const Ipc::Command& c : commands)
                dispatch(c);
        });

    return app.exec();
}
