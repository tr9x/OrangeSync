// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
// SMB support. The address parsing is always tested. With a real server the whole way is tested as well:
// nothing mounted beforehand, the service connects by itself and synchronizes.
//   ORANGESYNC_TEST_SMB=smb://host/share  ORANGESYNC_TEST_SMB_USER=..  ORANGESYNC_TEST_SMB_PASSWORD=..
//   ORANGESYNC_TEST_SMB_DIR=<directory of that share on the server, to verify the result>
// Needs gvfs, gvfs-smb and a session with an unlocked wallet. Usage: smb_test /path/to/orangesyncd
#include "credentials.hpp"
#include "giomount.hpp"
#include "i18n.hpp"
#include "remotecontroller.hpp"
#include "smburl.hpp"
#include "wire.hpp"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QTimer>

#include <cstdio>
#include <functional>

namespace {
int failures = 0;

void check(bool ok, const char* what, const QString& extra = {})
{
    std::printf("%s %s %s\n", ok ? "ok  " : "FAIL", what, ok ? "" : extra.toUtf8().constData());
    std::fflush(stdout);
    if (!ok)
        ++failures;
}

bool waitFor(const std::function<bool()>& done, int ms = 30000)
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

void unmount(const QString& shareUrl)
{
    QProcess::execute(QStringLiteral("gio"), {QStringLiteral("mount"), QStringLiteral("-u"), shareUrl});
}

struct Mounted
{
    bool done = false;
    bool ok = false;
    QString detail;
};

Mounted mount(const QString& url, const QString& user, const QString& password)
{
    Mounted m;
    GioMounter mounter;
    QObject::connect(&mounter, &GioMounter::finished, &mounter, [&m](bool ok, const QString& d) {
        m = {true, ok, d};
    });
    mounter.mount(url, user, password);
    waitFor([&m] { return m.done; }, 40000);
    return m;
}

void parsing()
{
    const auto u = SmbUrl::parse(QStringLiteral("smb://WORKGROUP;ala@OrangePi.local/My%20Share/a/b/"));
    check(u && u->host == QLatin1String("orangepi.local") && u->user == QLatin1String("ala")
              && u->share == QLatin1String("My Share") && u->subdir == QLatin1String("a/b"),
          "address is split into server, user, share and folder");
    check(u && u->shareUrl() == QLatin1String("smb://orangepi.local/My%20Share"),
          "the mounted address has no user name");
    check(u && u->localPath().endsWith(QLatin1String("/gvfs/smb-share:server=orangepi.local,share=my%20share/a/b")),
          "expected GVfs folder");
    const auto server = SmbUrl::parse(QStringLiteral("smb://orangepi.local/"));
    check(server && server->share.isEmpty() && server->localPath().isEmpty(), "server address has no folder");
    check(!SmbUrl::parse(QStringLiteral("/mnt/x")) && !SmbUrl::parse(QStringLiteral("smb://h/s/../..")),
          "other paths and '..' are rejected");
}
} // namespace

int main(int argc, char* argv[])
{
    QTemporaryDir home;
    const QString server = qEnvironmentVariable("ORANGESYNC_TEST_SMB");
    if (server.isEmpty()) {
        QCoreApplication app(argc, argv);
        parsing();
        std::printf("no SMB server given - connection tests skipped\n%s\n", failures ? "FAILED" : "ALL PASSED");
        return failures ? 1 : 0;
    }
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(home.filePath(QStringLiteral("config"))));

    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("orangesync"));
    QCoreApplication::setApplicationName(QStringLiteral("orangesync"));
    QCoreApplication::setApplicationVersion(QStringLiteral(PROJECT_VERSION));
    qRegisterMetaType<SyncResult>("SyncResult");
    I18n::instance().setLanguage(I18n::Lang::EN);
    parsing();

    const QString user = qEnvironmentVariable("ORANGESYNC_TEST_SMB_USER");
    const QString password = qEnvironmentVariable("ORANGESYNC_TEST_SMB_PASSWORD");
    const QString serverDir = qEnvironmentVariable("ORANGESYNC_TEST_SMB_DIR");
    const SmbUrl url = *SmbUrl::parse(server);
    unmount(url.shareUrl());

    Mounted m = mount(server, user, QStringLiteral("wrong-password"));
    check(m.done && !m.ok && m.detail.contains(QLatin1String("password")), "a wrong password is reported", m.detail);
    m = mount(server, QString(), QString());
    check(m.done && !m.ok, "guest access is refused with a message", m.detail);

    QStringList shares;
    {
        GioMounter lister;
        QObject::connect(&lister, &GioMounter::sharesListed, &lister,
                         [&shares](const QStringList& s) { shares = s; });
        lister.listShares(url.serverUrl(), user, password);
        waitFor([&shares] { return !shares.isEmpty(); });
    }
    check(shares.contains(url.share, Qt::CaseInsensitive), "the shares of the server are listed",
          shares.join(QLatin1Char(',')));

    QString withUser = url.shareUrl();
    withUser.insert(6, user + QLatin1Char('@'));
    m = mount(withUser, QString(), password);
    check(m.ok, "a user name inside the address works", m.detail);
    m = mount(server, user, password);
    check(m.ok, "connecting again when already connected succeeds", m.detail);
    check(!url.mountDir().isEmpty() && QFileInfo(url.localPath()).isDir(), "the folder of the share is found",
          url.localPath());
    check(url.urlForLocalPath(url.mountDir() + QStringLiteral("/x/Zdjęcia 100%"))
              == url.shareUrl().replace(QStringLiteral("%20"), QStringLiteral(" ")) + QStringLiteral("/x/Zdjęcia 100%25")
              || SmbUrl::parse(url.urlForLocalPath(url.mountDir() + QStringLiteral("/x/Zdjęcia 100%")))->subdir
                     == QStringLiteral("x/Zdjęcia 100%"),
          "a chosen folder becomes an address and back");

    // A folder for this run, created through the mounted share like the folder dialog would.
    const QString folder = QStringLiteral("osync test ążź %1").arg(QCoreApplication::applicationPid());
    check(QDir(url.mountDir()).mkdir(folder), "a folder can be created on the share");
    SmbUrl target = url;
    target.subdir = folder;
    const QString targetAddress = url.urlForLocalPath(url.mountDir() + QLatin1Char('/') + folder);
    // The profile copies the folder itself, so everything lands in "<chosen folder>/local" on the server.
    const QString chosenOnServer = serverDir + QLatin1Char('/') + folder;
    const QString onServer = chosenOnServer + QStringLiteral("/local");
    unmount(url.shareUrl());
    check(waitFor([&] { return url.mountDir().isEmpty(); }, 5000), "nothing is mounted before the test");

    const QString local = home.filePath(QStringLiteral("local"));
    write(local + QStringLiteral("/a.txt"), "alpha");
    write(local + QStringLiteral("/podkatalog/zażółć.txt"), "beta");
    // Files that are clearly older than the copy, so a lost modification time cannot go unnoticed.
    const QDateTime old = QDateTime::currentDateTime().addDays(-3);
    for (const QString& name : {QStringLiteral("/a.txt"), QStringLiteral("/podkatalog/zażółć.txt")}) {
        QFile f(local + name);
        if (f.open(QIODevice::ReadWrite))
            f.setFileTime(old, QFileDevice::FileModificationTime);
    }

    SyncProfile profile;
    profile.name = QStringLiteral("SMB");
    profile.localPath = local;
    profile.remotePath = targetAddress;
    profile.includeFolder = true;
    profile.username = user;
    profile.mode = SyncMode::Mirror;
    profile.deleteExtraneous = true;
    profile.minAgeSeconds = 0;
    bool stored = false;
    bool storedOk = false;
    Credentials::instance().storePassword(profile.id, password, [&](bool ok, const QString&) {
        stored = true;
        storedOk = ok;
    });
    waitFor([&] { return stored; });
    check(storedOk, "the password is stored in the wallet");

    QStringList log;
    QList<SyncResult> results;
    QList<PlanItem> plan;
    RemoteController client(nullptr, QDBusConnection::sessionBus(), QString(), QString::fromLocal8Bit(argv[1]));
    QObject::connect(&client, &SyncController::logMessage, &client,
                     [&log](const QDateTime&, LogLevel, const QString&, const QString& text) { log << text; });
    QObject::connect(&client, &SyncController::jobFinished, &client, [&results](const SyncResult& r) { results << r; });
    QObject::connect(&client, &SyncController::planReady, &client,
                     [&plan](const QUuid&, const QList<PlanItem>& items, const PlanStats&) { plan = items; });
    client.start();
    check(waitFor([&] { return client.isConnected(); }), "the service is running");
    client.addProfile(profile);

    client.preview(profile.id);
    check(waitFor([&] { return !results.isEmpty(); }, 60000) && results.last().ok && !plan.isEmpty(),
          "a preview connects by itself", log.join(QLatin1Char('\n')));

    unmount(url.shareUrl());
    results.clear();
    client.syncNow(profile.id);
    check(waitFor([&] { return !results.isEmpty(); }, 60000) && results.last().ok,
          "synchronization connects by itself", log.join(QLatin1Char('\n')));
    check(read(onServer + QStringLiteral("/a.txt")) == "alpha"
              && read(onServer + QStringLiteral("/podkatalog/zażółć.txt")) == "beta",
          "the files are on the server");
    check(qAbs(QFileInfo(onServer + QStringLiteral("/a.txt")).lastModified().secsTo(old)) <= 2,
          "the modification time is kept on the server");

    results.clear();
    client.syncNow(profile.id);
    check(waitFor([&] { return !results.isEmpty(); }) && results.last().ok && results.last().copied == 0
              && results.last().updated == 0,
          "a second run finds nothing to do (modification times are kept)");

    write(local + QStringLiteral("/a.txt"), "alpha changed");
    QFile::remove(local + QStringLiteral("/podkatalog/zażółć.txt"));
    results.clear();
    client.syncNow(profile.id);
    check(waitFor([&] { return !results.isEmpty(); }) && results.last().ok, "a run with changes succeeds",
          log.join(QLatin1Char('\n')));
    check(read(onServer + QStringLiteral("/a.txt")) == "alpha changed"
              && !QFile::exists(onServer + QStringLiteral("/podkatalog/zażółć.txt")),
          "update and deletion arrive on the server");

    SyncProfile missing = profile;
    missing.remotePath = targetAddress + QStringLiteral("/no-such-folder");
    client.updateProfile(missing);
    results.clear();
    client.syncNow(profile.id);
    check(waitFor([&] { return !results.isEmpty(); }) && !results.last().ok
              // The service speaks the language of the user's settings.
              && (results.last().message.contains(QLatin1String("does not exist on the share"))
                  || results.last().message.contains(QLatin1String("nie istnieje w udziale"))),
          "a missing folder is named", results.isEmpty() ? QString() : results.last().message);
    check(!QFile::exists(chosenOnServer + QStringLiteral("/no-such-folder")), "and is not created silently");

    missing.remotePath = url.serverUrl();
    client.updateProfile(missing);
    results.clear();
    client.syncNow(profile.id);
    check(waitFor([&] { return !results.isEmpty(); }) && (results.last().message.contains(QLatin1String("Browse"))
                                                          || results.last().message.contains(QString::fromUtf8("Przeglądaj"))),
          "an address without a folder says what to do", results.isEmpty() ? QString() : results.last().message);

    client.removeProfile(profile.id);
    waitFor([&] { return client.profiles().isEmpty(); });
    client.stopService();
    unmount(url.shareUrl());
    QDir(chosenOnServer).removeRecursively();

    std::printf(failures ? "%d FAILED\n" : "ALL PASSED\n", failures);
    return failures ? 1 : 0;
}
