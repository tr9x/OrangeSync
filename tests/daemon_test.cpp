// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
// End-to-end test of the background service: the real orangesyncd on a private D-Bus session bus, driven
// through RemoteController exactly like the window does it.
// Usage (ctest does this): dbus-run-session -- daemon_test /path/to/orangesyncd
#include "i18n.hpp"
#include "remotecontroller.hpp"
#include "wire.hpp"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QTemporaryDir>
#include <QTimer>

#include <csignal>
#include <cstdio>
#include <functional>

namespace {
int failures = 0;

void check(bool ok, const char* what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    std::fflush(stdout);
    if (!ok)
        ++failures;
}

bool waitFor(const std::function<bool()>& done, int ms = 15000)
{
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < ms) {
        QEventLoop loop;
        QTimer::singleShot(25, &loop, &QEventLoop::quit);
        loop.exec();
    }
    return done();
}

void write(const QString& path, const QByteArray& data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly))
        f.write(data);
}

QByteArray read(const QString& path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

bool serviceRegistered()
{
    return QDBusConnection::sessionBus().interface()->isServiceRegistered(QString::fromLatin1(Wire::kService)).value();
}
} // namespace

int main(int argc, char* argv[])
{
    QTemporaryDir home;
    // Set before the application exists: the service inherits this environment.
    qputenv("HOME", QFile::encodeName(home.path()));
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(home.filePath(QStringLiteral("config"))));
    qputenv("XDG_DATA_HOME", QFile::encodeName(home.filePath(QStringLiteral("data"))));

    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("orangesync"));
    QCoreApplication::setApplicationName(QStringLiteral("orangesync"));
    QCoreApplication::setApplicationVersion(QStringLiteral(PROJECT_VERSION));
    qRegisterMetaType<SyncResult>("SyncResult");
    I18n::instance().setLanguage(I18n::Lang::EN);
    if (argc < 2) {
        std::fputs("usage: daemon_test <orangesyncd>\n", stderr);
        return 2;
    }
    const QString daemon = QString::fromLocal8Bit(argv[1]);

    const QString local = home.filePath(QStringLiteral("local"));
    const QString remote = home.filePath(QStringLiteral("remote"));
    write(local + QStringLiteral("/a.txt"), "alpha");
    write(local + QStringLiteral("/sub/b.txt"), "beta");
    QDir().mkpath(remote);

    SyncProfile profile;
    profile.name = QStringLiteral("Test");
    profile.localPath = local;
    profile.remotePath = remote;
    profile.mode = SyncMode::Update;
    profile.minAgeSeconds = 0;

    QStringList log;
    QList<SyncResult> results;
    QList<PlanItem> plan;
    const auto observe = [&](RemoteController& c) {
        QObject::connect(&c, &SyncController::logMessage, &c,
                         [&log](const QDateTime&, LogLevel, const QString&, const QString& text) { log << text; });
        QObject::connect(&c, &SyncController::jobFinished, &c, [&results](const SyncResult& r) { results << r; });
        QObject::connect(&c, &SyncController::planReady, &c,
                         [&plan](const QUuid&, const QList<PlanItem>& items, const PlanStats&) { plan = items; });
    };

    {
        RemoteController client(nullptr, QDBusConnection::sessionBus(), QString(), daemon);
        observe(client);
        client.start();
        check(waitFor([&] { return client.isConnected(); }), "the client starts the service and attaches");
        check(serviceRegistered(), "the service owns its bus name");
        check(client.profiles().isEmpty(), "a fresh service has no profiles");

        client.addProfile(profile);
        check(waitFor([&] { return client.statusOf(profile.id) != ProfileStatus::Disabled && client.find(profile.id); }),
              "the profile is visible");

        client.preview(profile.id);
        check(waitFor([&] { return !plan.isEmpty(); }), "a preview returns a plan over D-Bus");
        check(!QFile::exists(remote + QStringLiteral("/a.txt")), "the preview copies nothing");

        results.clear();
        client.syncNow(profile.id);
        check(waitFor([&] { return !results.isEmpty() && !results.last().dryRun; }), "the run finishes");
        check(!results.isEmpty() && results.last().ok, "the run succeeds");
        check(read(remote + QStringLiteral("/sub/b.txt")) == "beta", "files are on the other side");
        check(waitFor([&] { const SyncProfile* p = client.find(profile.id); return p && p->lastSync.isValid(); }),
              "the last synchronization time reaches the client");
        check(!log.isEmpty(), "log lines are forwarded");

        client.setAutomationPaused(true);
        check(client.automationPaused(), "automation can be paused");
    }

    // The window is gone, the service is not.
    check(serviceRegistered(), "the service keeps running without a client");
    write(local + QStringLiteral("/later.txt"), "later");
    QDBusMessage sync = QDBusMessage::createMethodCall(
        QString::fromLatin1(Wire::kService), QString::fromLatin1(Wire::kPath), QString::fromLatin1(Wire::kInterface),
        QStringLiteral("SyncPath"));
    sync << local;
    check(QDBusConnection::sessionBus().call(sync).type() != QDBusMessage::ErrorMessage, "SyncPath is accepted");
    check(waitFor([&] { return read(remote + QStringLiteral("/later.txt")) == "later"; }),
          "SyncPath synchronizes without a window");

    {
        log.clear();
        RemoteController client(nullptr, QDBusConnection::sessionBus(), QString(), daemon);
        observe(client);
        client.start();
        check(waitFor([&] { return client.isConnected(); }), "a second client attaches");
        check(client.profiles().size() == 1, "it receives the profiles");
        check(client.automationPaused(), "it receives the automation state");
        check(!log.isEmpty(), "it receives the log written while it was away");

        // A crashed or killed service is started again.
        const uint pid = QDBusConnection::sessionBus().interface()->servicePid(QString::fromLatin1(Wire::kService)).value();
        check(pid > 1 && ::kill(static_cast<pid_t>(pid), SIGKILL) == 0, "the service process is killed");
        check(waitFor([&] { return !client.isConnected(); }), "the client notices a killed service");
        check(waitFor([&] { return client.isConnected(); }), "and starts it again");
        check(client.profiles().size() == 1, "profiles survived the restart");

        const auto servicePid = [] {
            return QDBusConnection::sessionBus().interface()->servicePid(QString::fromLatin1(Wire::kService)).value();
        };

        // A newer service is left alone.
        const uint running = servicePid();
        QCoreApplication::setApplicationVersion(QStringLiteral("1.0.0"));
        {
            RemoteController old(nullptr, QDBusConnection::sessionBus(), QString(), daemon);
            old.start();
            check(waitFor([&] { return old.isConnected(); }) && servicePid() == running, "an older window keeps a newer service");
        }

        // An older one is replaced, but only after its running synchronization has finished.
        client.setAutomationPaused(false);
        client.setAutomationPaused(true);
        SyncProfile slow = *client.find(profile.id);
        slow.bandwidthMBps = 1.0;
        client.updateProfile(slow);
        write(local + QStringLiteral("/big.bin"), QByteArray(5 * 1024 * 1024, 'x'));
        client.syncNow(profile.id);
        check(waitFor([&] { return client.isBusy(); }), "a slow run is in progress");
        QCoreApplication::setApplicationVersion(QStringLiteral("9.9.9"));
        {
            RemoteController newer(nullptr, QDBusConnection::sessionBus(), QString(), daemon);
            newer.start();
            check(waitFor([&] { return newer.isConnected(); }) && newer.isBusy() && servicePid() == running,
                  "a busy older service is not interrupted");
            check(waitFor([&] { const uint now = servicePid(); return now > 1 && now != running; }, 30000),
                  "it is replaced once it is idle");
            check(QFileInfo(remote + QStringLiteral("/big.bin")).size() == 5 * 1024 * 1024, "the run was completed");
            waitFor([&] { return newer.isConnected(); });
        }
        QCoreApplication::setApplicationVersion(QStringLiteral(PROJECT_VERSION));
        waitFor([&] { return client.isConnected(); });

        // Commands given while the service is away are refused, not replayed later.
        write(local + QStringLiteral("/refused.txt"), "no");
        ::kill(static_cast<pid_t>(servicePid()), SIGKILL);
        check(waitFor([&] { return !client.isConnected(); }), "the service is gone again");
        log.clear();
        client.syncNowForced(profile.id);
        client.removeProfile(profile.id);
        check(client.profiles().size() == 1, "a refused removal does not change the list");
        check(!log.filter(QStringLiteral("not carried out")).isEmpty(), "the refusal is reported");
        check(waitFor([&] { return client.isConnected(); }), "the service returns");
        waitFor([] { return false; }, 2500);
        check(!QFile::exists(remote + QStringLiteral("/refused.txt")) && client.profiles().size() == 1,
              "nothing was replayed");

        client.removeProfile(profile.id);
        check(waitFor([&] { return client.profiles().isEmpty(); }), "a profile can be removed");

        client.stopService();
        check(waitFor([&] { return !serviceRegistered(); }), "stopService stops the service");
        waitFor([] { return false; }, 2500);
        check(!serviceRegistered(), "and it stays stopped");
    }

    std::printf(failures ? "%d FAILED\n" : "ALL PASSED\n", failures);
    return failures ? 1 : 0;
}
