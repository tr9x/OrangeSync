// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
// Tests for the rsync/SSH backend: parsers (pure), then the full engine against
//   1) local rsync (profile without SSH host) and
//   2) a real SSH server when ORANGESYNC_TEST_SSH_PORT / _KEY (and optionally _HOST, _USER) are set.
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <QThread>

#include <iostream>
#include <thread>

#include "i18n.hpp"
#include "rsyncparse.hpp"
#include "syncengine.hpp"

static int fails = 0;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            std::cout << "FAIL [" << gLabel.toStdString() << "] line " << __LINE__ << ": " #c << std::endl;           \
            ++fails;                                                                                                   \
        }                                                                                                              \
    } while (0)

static QString gLabel = QStringLiteral("parsers");
static PlanStats gStats;
static QList<PlanItem> gPlan;

static void wr(const QString& p, const QByteArray& d, int mtimeOffsetSec = 0)
{
    QDir().mkpath(QFileInfo(p).absolutePath());
    QFile f(p);
    f.open(QIODevice::WriteOnly);
    f.write(d);
    f.close();
    if (mtimeOffsetSec) {
        f.open(QIODevice::ReadWrite);
        f.setFileTime(QDateTime::currentDateTime().addSecs(mtimeOffsetSec), QFileDevice::FileModificationTime);
    }
}
static QByteArray rd(const QString& p)
{
    QFile f(p);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("<missing>");
}
static QStringList trashFiles(const QString& root)
{
    QStringList out;
    QDirIterator it(root + "/.orangesync-trash", QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        out << it.next();
    return out;
}
static QByteArray trashContent(const QString& root, const QString& name)
{
    for (const QString& f : trashFiles(root))
        if (f.endsWith("/" + name))
            return rd(f);
    return "<none>";
}
static SyncResult run(const SyncProfile& p, bool dry = false, bool force = false)
{
    SyncWorker w;
    SyncResult r;
    QObject::connect(&w, &SyncWorker::finished, [&](const SyncResult& x) { r = x; });
    QObject::connect(&w, &SyncWorker::planReady, [&](const QUuid&, const QList<PlanItem>& pl, const PlanStats& st) {
        gPlan = pl;
        gStats = st;
    });
    w.execute(p, dry, false, force);
    return r;
}

static void parserTests()
{
    using Rsync::parseItemizedLine;
    auto a = parseItemizedLine(">f+++++++++|1234|dir/file name.txt");
    CHECK(a && a->kind == PlanItem::Kind::New && a->size == 1234 && a->rel == "dir/file name.txt" && !a->isDir);
    auto b = parseItemizedLine(">f.st......|10|a.txt");
    CHECK(b && b->kind == PlanItem::Kind::Update && b->size == 10);
    auto c = parseItemizedLine("cd+++++++++|0|newdir/");
    CHECK(c && c->kind == PlanItem::Kind::MkDir && c->isDir && c->rel == "newdir");
    CHECK(!parseItemizedLine(".d..t......|0|./"));
    CHECK(!parseItemizedLine("Number of files: 3"));
    auto d = parseItemizedLine("*deleting  |0|old/x.txt");
    CHECK(d && d->kind == PlanItem::Kind::Delete && !d->isDir && d->rel == "old/x.txt");
    auto e = parseItemizedLine("*deleting  |0|olddir/");
    CHECK(e && e->kind == PlanItem::Kind::Delete && e->isDir && e->rel == "olddir");
    auto f = parseItemizedLine("<f+++++++++|5|we|ird|name");
    CHECK(f && f->rel == "we|ird|name");

    auto p = Rsync::parseProgress("  1,234,567  45%   10.00MB/s    0:00:12 (xfr#3, to-chk=7/20)");
    CHECK(p && p->done == 1234567 && p->percent == 45 && p->etaSec == 12);
    CHECK(p && qAbs(p->bytesPerSec - 10.0 * 1024 * 1024) < 1);
    auto p2 = Rsync::parseProgress("        32,768   0%    0.00kB/s    1:02:03");
    CHECK(p2 && p2->done == 32768 && p2->etaSec == 3723);
    CHECK(!Rsync::parseProgress(">f+++++++++|1234|file"));

    CHECK(Rsync::parseFileCount("Number of files: 1,234 (reg: 1,000, dir: 234)\n") == 1234);
    CHECK(Rsync::parseFileCount("nothing") == -1);
    CHECK(Rsync::anchoredPattern("a*b/c[1].txt") == "/a\\*b/c\\[1].txt");
    CHECK(Rsync::shellQuote("it's") == "'it'\\''s'");
    CHECK(Rsync::looksLikeConnectionFailure("ssh: connect to host x port 22: Connection refused"));
    CHECK(Rsync::looksLikeConnectionFailure("ssh: Could not resolve hostname nope"));
    CHECK(!Rsync::looksLikeConnectionFailure("user@host: Permission denied (publickey)."));

    SyncProfile sp;
    sp.host = "orangepi";
    sp.username = "pi";
    sp.sshPort = 2200;
    sp.sshKeyPath = "/home/u/my key";
    sp.remotePath = "/srv/share/";
    sp.mode = SyncMode::Mirror;
    sp.deleteExtraneous = true;
    sp.bandwidthMBps = 2.0;
    sp.checksum = true;
    CHECK(Rsync::sshTarget(sp) == "pi@orangepi");
    CHECK(Rsync::destination(sp) == "pi@orangepi:/srv/share/");
    const QString cmd = Rsync::sshCommandLine(sp);
    CHECK(cmd.startsWith("ssh -p 2200") && cmd.contains("BatchMode=yes") && cmd.contains("\"/home/u/my key\""));
    const QStringList args = Rsync::commonArgs(sp, "/tmp/ex", "20260101-000000", true);
    CHECK(args.contains("--delete-after") && args.contains("--checksum") && args.contains("--bwlimit=2048"));
    CHECK(args.contains("--backup-dir=.orangesync-trash/20260101-000000") && args.contains("--exclude-from=/tmp/ex"));
    CHECK(!Rsync::commonArgs(sp, "/tmp/ex", "s", false).contains("--delete-after"));
    sp.mode = SyncMode::Update;
    CHECK(Rsync::commonArgs(sp, "/tmp/ex", "s", true).contains("--update"));
    CHECK(!Rsync::commonArgs(sp, "/tmp/ex", "s", true).contains("--delete-after"));
    sp.host.clear();
    CHECK(Rsync::destination(sp) == "/srv/share/" && Rsync::sshTarget(sp).isEmpty());
    const QString ex = Rsync::excludeFileContent(sp, {"/x"});
    CHECK(ex.contains(".orangesync-trash/") && ex.contains(".git/") && ex.contains("/x\n"));
}

static void suite(const SyncProfile& base, const QString& label, bool viaSsh)
{
    gLabel = label;
    QTemporaryDir td;
    const QString L = td.path() + "/L";
    const QString R = td.path() + "/R";
    const auto fresh = [&] {
        QDir(L).removeRecursively();
        QDir(R).removeRecursively();
        QDir().mkpath(L);
        QDir().mkpath(R);
    };
    SyncProfile s = base;
    s.name = "t";
    s.localPath = L;
    s.remotePath = R;
    s.mode = SyncMode::Mirror;
    s.deleteExtraneous = true;
    s.minAgeSeconds = 0;
    s.deleteGuardPercent = 0;
    s.useTrash = true;

    // preview does not touch anything, real run copies, ignore patterns are honoured
    fresh();
    wr(L + "/a.txt", "hello");
    wr(L + "/sub/b.txt", "world");
    wr(L + "/.git/config", "x");
    wr(L + "/x.tmp", "t");
    wr(L + "/node_modules/m/i.js", "j");
    auto d = run(s, true);
    CHECK(d.ok);
    CHECK(!QFile::exists(R + "/a.txt"));
    CHECK(gStats.newFiles == 2 && gStats.dirs == 1);
    CHECK(gStats.bytes == 10);
    auto r = run(s);
    CHECK(r.ok);
    CHECK(rd(R + "/a.txt") == "hello" && rd(R + "/sub/b.txt") == "world");
    CHECK(!QFile::exists(R + "/.git") && !QFile::exists(R + "/x.tmp") && !QFile::exists(R + "/node_modules"));
    CHECK(r.copied == 2);
    CHECK(!QDir(R + "/.orangesync-partial").exists());

    // the folder itself (2.0.3): the files land in <destination>/<local folder name>, created on the first run
    {
        SyncProfile f = s;
        f.includeFolder = true;
        wr(R + "/foreign.txt", "keep");
        auto fd = run(f, true);
        CHECK(fd.ok && !QDir(R + "/L").exists());
        auto fr = run(f);
        CHECK(fr.ok && rd(R + "/L/a.txt") == "hello" && rd(R + "/L/sub/b.txt") == "world");
        CHECK(rd(R + "/foreign.txt") == "keep"); // mirror stays inside its folder
        QDir(R + "/L").removeRecursively();
        QFile::remove(R + "/foreign.txt");
    }

    // idempotent
    r = run(s);
    CHECK(r.ok && r.copied == 0 && r.updated == 0);

    // update: the old version goes to the trash
    wr(L + "/a.txt", "hello2", +60);
    r = run(s);
    CHECK(r.ok && r.updated == 1 && rd(R + "/a.txt") == "hello2");
    CHECK(trashContent(R, "a.txt") == "hello");
    CHECK(gLabel == label);

    // mirror deletes (into the trash), trash folder itself is never mirrored away
    QFile::remove(L + "/sub/b.txt");
    r = run(s);
    CHECK(r.ok && r.deleted == 1 && !QFile::exists(R + "/sub/b.txt"));
    CHECK(trashContent(R, "b.txt") == "world");
    r = run(s);
    CHECK(r.ok && trashContent(R, "b.txt") == "world");

    // Update mode: never deletes, never overwrites a newer destination file
    s.mode = SyncMode::Update;
    wr(L + "/keep.txt", "k");
    wr(L + "/gone.txt", "g");
    run(s);
    QFile::remove(L + "/gone.txt");
    wr(R + "/a.txt", "remote-edit", +300);
    r = run(s);
    CHECK(r.ok && r.deleted == 0 && QFile::exists(R + "/gone.txt") && rd(R + "/a.txt") == "remote-edit");
    s.mode = SyncMode::Mirror;

    // trash disabled -> no trash folder at all
    fresh();
    s.useTrash = false;
    wr(L + "/a.txt", "1");
    run(s);
    wr(L + "/a.txt", "22", +60);
    run(s);
    CHECK(!QDir(R + "/.orangesync-trash").exists() && rd(R + "/a.txt") == "22");
    s.useTrash = true;

    // mass-deletion guard: preview warns, automatic run blocks, confirmed run deletes
    fresh();
    s.deleteGuardPercent = 30;
    for (int i = 0; i < 20; ++i)
        wr(L + QString("/f%1.txt").arg(i), "x");
    run(s);
    for (int i = 0; i < 15; ++i)
        QFile::remove(L + QString("/f%1.txt").arg(i));
    d = run(s, true);
    CHECK(d.ok && gStats.guardTripped && gStats.deleted == 15 && QFile::exists(R + "/f0.txt"));
    r = run(s);
    CHECK(r.guardTripped && !r.ok && r.deleted == 0 && QFile::exists(R + "/f0.txt"));
    r = run(s, false, true);
    CHECK(r.ok && r.deleted == 15 && !QFile::exists(R + "/f0.txt") && QFile::exists(R + "/f19.txt"));
    s.deleteGuardPercent = 0;

    // files modified moments ago wait for the next run
    fresh();
    s.minAgeSeconds = 10;
    wr(L + "/new.txt", "n");
    wr(L + "/old.txt", "o", -120);
    r = run(s);
    CHECK(r.ok && !QFile::exists(R + "/new.txt") && rd(R + "/old.txt") == "o" && r.skipped >= 1);
    s.minAgeSeconds = 0;
    r = run(s);
    CHECK(r.ok && rd(R + "/new.txt") == "n");

    // not enough free space -> refused before copying
    fresh();
    {
        QFile big(L + "/huge.bin");
        big.open(QIODevice::WriteOnly);
        if (big.resize(QStorageInfo(L).bytesAvailable() * 2 + (Q_INT64_C(1) << 30))) {
            big.close();
            run(s, true);
            CHECK(!gStats.spaceProblem.isEmpty());
            wr(L + "/small.txt", "s");
            r = run(s);
            CHECK(!r.ok && !r.remoteUnavailable && !QFile::exists(R + "/small.txt"));
        } else {
            std::cout << "(skipped free-space test)" << std::endl;
        }
    }

    // two-way is not offered by this backend
    fresh();
    s.mode = SyncMode::TwoWay;
    r = run(s);
    CHECK(!r.ok && !r.remoteUnavailable);
    s.mode = SyncMode::Mirror;

    // abort: stops quickly, leaves no half-written destination file
    fresh();
    s.bandwidthMBps = 0.5;
    wr(L + "/big.bin", QByteArray(2 * 1024 * 1024, 'b'), -120);
    {
        SyncWorker w;
        SyncResult res;
        QObject::connect(&w, &SyncWorker::finished, [&](const SyncResult& x) { res = x; });
        std::thread canceller([&] {
            QThread::msleep(1200);
            w.requestCancel();
        });
        QElapsedTimer t;
        t.start();
        w.execute(s, false, false, false);
        canceller.join();
        CHECK(res.cancelled && !res.ok);
        CHECK(t.elapsed() < 6000);
        CHECK(!QFile::exists(R + "/big.bin"));
    }

    // pause / resume: the transfer is stopped for a while and then completes correctly
    fresh();
    s.bandwidthMBps = 1.0;
    wr(L + "/big.bin", QByteArray(2 * 1024 * 1024, 'p'), -120);
    {
        SyncWorker w;
        SyncResult res;
        QObject::connect(&w, &SyncWorker::finished, [&](const SyncResult& x) { res = x; });
        std::thread pauser([&] {
            QThread::msleep(700);
            w.setPaused(true);
            QThread::msleep(1500);
            w.setPaused(false);
        });
        QElapsedTimer t;
        t.start();
        w.execute(s, false, false, false);
        pauser.join();
        CHECK(res.ok && QFileInfo(R + "/big.bin").size() == 2 * 1024 * 1024);
        CHECK(t.elapsed() >= 3200); // ~2 s of transfer + 1.5 s pause
    }
    s.bandwidthMBps = 0.0;

    if (viaSsh) {
        // server not reachable -> "unavailable" (retry later), not a hard error
        SyncProfile down = s;
        down.sshPort = 1;
        fresh();
        wr(L + "/a.txt", "a");
        r = run(down);
        CHECK(!r.ok && r.remoteUnavailable);
        // refused key -> a real error (retrying would not help)
        SyncProfile badKey = s;
        badKey.sshKeyPath = td.path() + "/does-not-exist";
        r = run(badKey);
        CHECK(!r.ok && !r.remoteUnavailable);
    }
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName("rsynctest");
    QStandardPaths::setTestModeEnabled(true);
    I18n::instance().setLanguage(I18n::Lang::EN);

    parserTests();

    if (QStandardPaths::findExecutable("rsync").isEmpty()) {
        std::cout << "rsync not installed - integration tests skipped" << std::endl;
    } else {
        SyncProfile local;
        local.backend = Backend::RsyncSsh; // no host: plain local rsync
        suite(local, "local rsync", false);

        const QByteArray port = qgetenv("ORANGESYNC_TEST_SSH_PORT");
        const QByteArray key = qgetenv("ORANGESYNC_TEST_SSH_KEY");
        if (!port.isEmpty() && !key.isEmpty()) {
            SyncProfile ssh;
            ssh.backend = Backend::RsyncSsh;
            ssh.host = qEnvironmentVariable("ORANGESYNC_TEST_SSH_HOST", "127.0.0.1");
            ssh.username = qEnvironmentVariable("ORANGESYNC_TEST_SSH_USER", "root");
            ssh.sshPort = port.toInt();
            ssh.sshKeyPath = QString::fromLocal8Bit(key);
            suite(ssh, "rsync over ssh", true);
        } else {
            std::cout << "(ssh integration skipped: set ORANGESYNC_TEST_SSH_PORT and ORANGESYNC_TEST_SSH_KEY)" << std::endl;
        }
    }
    std::cout << (fails ? "FAILED" : "ALL RSYNC TESTS PASSED") << " (" << fails << " failures)" << std::endl;
    return fails ? 1 : 0;
}
