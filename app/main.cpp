#include "i18n.hpp"
#include "ipc.hpp"
#include "mainwindow.hpp"
#include "profile.hpp"
#include "syncengine.hpp"
#include "syncmanager.hpp"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QIcon>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMetaType>
#include <QSettings>
#include <QTimer>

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
    parser.process(app);

    QList<Ipc::Command> commands;
    if (parser.isSet(syncPath)) // made absolute here: the running instance has another working directory
        commands.append({Ipc::Command::Kind::SyncPath,
                         QDir::cleanPath(QDir::current().absoluteFilePath(parser.value(syncPath)))});
    if (parser.isSet(syncProfile))
        commands.append({Ipc::Command::Kind::SyncProfile, parser.value(syncProfile)});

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

    SyncManager manager;
    MainWindow window(&manager);
    QObject::connect(&server, &QLocalServer::newConnection, &window, [&server, &window] {
        while (QLocalSocket* s = server.nextPendingConnection()) {
            const auto read = [s, &window] {
                if (!s->canReadLine())
                    return;
                const QList<Ipc::Command> received = Ipc::decode(s->readAll());
                s->disconnectFromServer();
                for (const Ipc::Command& c : received)
                    window.handleCommand(c);
            };
            QObject::connect(s, &QLocalSocket::readyRead, &window, read);
            QObject::connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            read(); // the data may already be buffered
        }
    });

    manager.load();

    if (parser.isSet(minimized) || settings.value(QStringLiteral("startMinimized"), false).toBool())
        window.showMinimizedToTray();
    else
        window.show();

    // First run: offer the setup assistant once, when there is nothing configured yet.
    if (manager.profiles().isEmpty() && !settings.value(QStringLiteral("wizardShown"), false).toBool()) {
        settings.setValue(QStringLiteral("wizardShown"), true);
        QTimer::singleShot(0, &window, [&window] { window.runSetupWizard(); });
    }

    // Commands given to the first instance run once the profiles are loaded and the event loop is up.
    if (!commands.isEmpty())
        QTimer::singleShot(0, &window, [&window, commands] {
            for (const Ipc::Command& c : commands)
                window.handleCommand(c);
        });

    return app.exec();
}
