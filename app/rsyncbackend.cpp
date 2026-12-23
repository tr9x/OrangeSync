// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "syncengine.hpp"

#include "i18n.hpp"
#include "rsyncparse.hpp"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTemporaryFile>

#include <signal.h>
#include <sys/types.h>

namespace {

using K = PlanItem::Kind;
using D = PlanItem::Dir;

constexpr int kGuardMinCount = 10;
constexpr qint64 kSpaceReserve = 64LL * 1024 * 1024;

QString firstLines(const QString& text, int count = 4)
{
    const QStringList lines = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    return lines.mid(0, count).join(QStringLiteral(" | "));
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------
// Process helper: runs a program in the worker thread, streams stdout line by line (both \n and \r separate
// lines, so rsync's progress updates arrive too), honours cancel and pause (SIGSTOP / SIGCONT).
// ---------------------------------------------------------------------------------------------------------------
bool SyncWorker::runProcess(const QString& program, const QStringList& args,
                            const std::function<void(const QString&)>& onLine, QString& errText, int& exitCode)
{
    QProcess proc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C.UTF-8"));
    proc.setProcessEnvironment(env);
    proc.setProgram(program);
    proc.setArguments(args);
    proc.start(QIODevice::ReadOnly);
    if (!proc.waitForStarted(8000)) {
        errText = proc.errorString();
        exitCode = -1;
        return false;
    }

    QByteArray outBuf;
    QByteArray errBuf;
    bool stopped = false;

    const auto pump = [&]() {
        outBuf += proc.readAllStandardOutput();
        errBuf += proc.readAllStandardError();
        qsizetype start = 0;
        for (qsizetype i = 0; i < outBuf.size(); ++i) {
            const char c = outBuf.at(i);
            if (c == '\n' || c == '\r') {
                if (i > start)
                    onLine(QString::fromUtf8(outBuf.constData() + start, i - start));
                start = i + 1;
            }
        }
        outBuf.remove(0, start);
    };

    while (proc.state() != QProcess::NotRunning) {
        const auto pid = static_cast<pid_t>(proc.processId());
        if (m_cancel.load()) {
            if (stopped && pid > 0)
                ::kill(pid, SIGCONT);
            stopped = false;
            proc.terminate();
            if (!proc.waitForFinished(3000)) {
                proc.kill();
                proc.waitForFinished(2000);
            }
            break;
        }
        const bool wantPause = m_paused.load();
        if (pid > 0) {
            if (wantPause && !stopped) {
                ::kill(pid, SIGSTOP);
                stopped = true;
            } else if (!wantPause && stopped) {
                ::kill(pid, SIGCONT);
                stopped = false;
            }
        }
        proc.waitForReadyRead(150);
        pump();
    }
    proc.waitForFinished(2000);
    pump();
    if (!outBuf.isEmpty())
        onLine(QString::fromUtf8(outBuf));

    errText = QString::fromUtf8(errBuf).trimmed();
    exitCode = proc.exitStatus() == QProcess::NormalExit ? proc.exitCode() : -1;
    return true;
}

bool SyncWorker::runRemoteShell(const SyncProfile& p, const QString& command, QString& out)
{
    QString program;
    QStringList args;
    const QString target = Rsync::sshTarget(p);
    if (target.isEmpty()) {
        program = QStringLiteral("/bin/sh");
        args = {QStringLiteral("-c"), command};
    } else {
        program = QStringLiteral("ssh");
        args = Rsync::sshOptions(p);
        args << target << command;
    }
    QString err;
    int code = -1;
    out.clear();
    const bool started = runProcess(program, args, [&out](const QString& line) { out += line + QLatin1Char('\n'); }, err, code);
    return started && code == 0;
}

qint64 SyncWorker::remoteFreeBytes(const SyncProfile& p)
{
    const QString dir = QDir::cleanPath(p.remotePath.trimmed());
    // The destination may not exist yet (rsync creates it) - fall back to its parent folder.
    const QString command = QStringLiteral("df -Pk -- %1 2>/dev/null || df -Pk -- %2")
                                .arg(Rsync::shellQuote(dir), Rsync::shellQuote(dir + QStringLiteral("/..")));
    QString out;
    if (!runRemoteShell(p, command, out))
        return -1;
    const QStringList lines = out.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    if (lines.size() < 2)
        return -1;
    static const QRegularExpression ws(QStringLiteral("\\s+"));
    const QStringList cols = lines.last().split(ws, Qt::SkipEmptyParts);
    if (cols.size() < 4)
        return -1;
    bool ok = false;
    const qint64 kb = cols.at(3).toLongLong(&ok);
    return ok ? kb * 1024 : -1;
}

void SyncWorker::purgeRemoteTrash(const SyncProfile& p)
{
    if (p.trashRetentionDays <= 0)
        return;
    const QString trash = QDir::cleanPath(p.remotePath.trimmed()) + QStringLiteral("/.orangesync-trash");
    const QString command =
        QStringLiteral("find %1 -mindepth 1 -maxdepth 1 -type d -mtime +%2 -exec rm -rf -- {} + 2>/dev/null; "
                       "rmdir %1 2>/dev/null; true")
            .arg(Rsync::shellQuote(trash))
            .arg(p.trashRetentionDays);
    QString out;
    runRemoteShell(p, command, out);
}

// ---------------------------------------------------------------------------------------------------------------
// rsync backend: preview pass (rsync -n) -> safety checks -> real pass with live progress.
// ---------------------------------------------------------------------------------------------------------------
void SyncWorker::executeRsync(const SyncProfile& p, bool dryRun, bool forceDeletes)
{
    SyncResult res;
    res.id = p.id;
    res.dryRun = dryRun;

    const auto finish = [&]() {
        res.durationMs = m_runTimer.elapsed();
        emit finished(res);
    };
    const auto fail = [&](const QString& msg, bool unavailable) {
        res.ok = false;
        res.remoteUnavailable = unavailable;
        res.message = msg;
        if (!unavailable)
            emit log(p.id, LogLevel::Error, msg);
        finish();
    };
    const auto cancelled = [&]() {
        res.ok = false;
        res.cancelled = true;
        res.message = T("Cancelled by user");
        emit log(p.id, LogLevel::Warning, res.message);
        finish();
    };

    const QString target = Rsync::sshTarget(p);
    const bool viaSsh = !target.isEmpty();
    const QString remoteDir = QDir::cleanPath(p.remotePath.trimmed());

    if (p.mode == SyncMode::TwoWay) {
        fail(T("Two-way mode is not available with the rsync backend"), false);
        return;
    }
    if (m_lroot.isEmpty() || !QFileInfo(m_lroot).isDir()) {
        fail(T("Local folder does not exist: %1").arg(m_lroot), false);
        return;
    }
    if (p.remotePath.trimmed().isEmpty() || remoteDir == QLatin1String(".")) {
        fail(T("Remote path is empty or invalid"), false);
        return;
    }
    if (!viaSsh
        && (remoteDir == m_lroot || remoteDir.startsWith(m_lroot + QLatin1Char('/'))
            || m_lroot.startsWith(remoteDir + QLatin1Char('/')))) {
        fail(T("Local and remote folders must not overlap"), false);
        return;
    }
    const QString rsyncBin = QStandardPaths::findExecutable(QStringLiteral("rsync"));
    if (rsyncBin.isEmpty()) {
        fail(T("rsync is not installed (install the \"rsync\" package)"), false);
        return;
    }
    if (viaSsh && QStandardPaths::findExecutable(QStringLiteral("ssh")).isEmpty()) {
        fail(T("ssh is not installed (install the \"openssh\" package)"), false);
        return;
    }

    QTemporaryFile exclFile;
    if (!exclFile.open()) {
        fail(T("Cannot create a temporary file: %1").arg(exclFile.errorString()), false);
        return;
    }
    const auto writeExcludes = [&](const QStringList& extras) {
        exclFile.resize(0);
        exclFile.seek(0);
        exclFile.write(Rsync::excludeFileContent(p, extras).toUtf8());
        exclFile.flush();
    };

    emit log(p.id, LogLevel::Info, dryRun ? T("Scanning for changes...") : T("Synchronization started..."));

    // ---- pass 1: preview ----
    writeExcludes({});
    QStringList previewArgs = Rsync::commonArgs(p, exclFile.fileName(), m_runStamp, true);
    previewArgs << QStringLiteral("-n") << QStringLiteral("--stats") << QStringLiteral("--out-format=%i|%l|%n")
                << m_lroot + QLatin1Char('/') << Rsync::destination(p);

    QList<PlanItem> plan;
    QString statsText;
    QString err;
    int code = -1;
    const bool started = runProcess(
        rsyncBin, previewArgs,
        [&](const QString& line) {
            if (std::optional<PlanItem> it = Rsync::parseItemizedLine(line)) {
                switch (it->kind) {
                case K::New:
                case K::MkDir: it->reason = T("Only in source"); break;
                case K::Update: it->reason = T("Changed"); break;
                case K::Delete: it->reason = T("Not present in source"); break;
                default: break;
                }
                plan.append(*it);
            } else {
                statsText += line + QLatin1Char('\n');
            }
        },
        err, code);

    if (m_cancel.load()) {
        cancelled();
        return;
    }
    if (!started) {
        fail(T("Cannot start rsync: %1").arg(err), false);
        return;
    }
    if (code != 0 && code != 23 && code != 24) {
        if (Rsync::looksLikeConnectionFailure(err)) {
            fail(T("Cannot connect to %1 over SSH: %2").arg(p.host.trimmed(), firstLines(err, 2)), true);
        } else {
            fail(T("rsync failed: %1").arg(err.isEmpty() ? T("exit code %1").arg(code) : firstLines(err)), false);
        }
        return;
    }
    if (code == 23)
        emit log(p.id, LogLevel::Warning, T("Some files could not be read: %1").arg(firstLines(err, 2)));

    // ---- files modified moments ago are left for the next run ----
    QStringList settling;
    if (p.minAgeSeconds > 0) {
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        const qint64 minAgeMs = static_cast<qint64>(p.minAgeSeconds) * 1000;
        for (PlanItem& it : plan) {
            if ((it.kind != K::New && it.kind != K::Update) || it.isDir)
                continue;
            const QFileInfo fi(m_lroot + QLatin1Char('/') + it.rel);
            if (!fi.exists())
                continue;
            const qint64 age = nowMs - fi.lastModified().toMSecsSinceEpoch();
            if (age >= 0 && age < minAgeMs) {
                it.kind = K::Skip;
                it.dir = D::None;
                it.reason = T("Modified moments ago - will be copied next time");
                settling << Rsync::anchoredPattern(it.rel);
            }
        }
    }

    PlanStats st;
    for (const PlanItem& it : std::as_const(plan)) {
        switch (it.kind) {
        case K::New: ++st.newFiles; st.bytes += it.size; break;
        case K::Update: ++st.updated; st.bytes += it.size; break;
        case K::Delete: ++st.deleted; break;
        case K::MkDir: ++st.dirs; break;
        case K::Skip: ++st.skipped; break;
        case K::Conflict: ++st.conflicts; break;
        }
    }
    const qint64 fileCount = Rsync::parseFileCount(statsText);
    st.unchanged = static_cast<int>(
        qMax<qint64>(0, fileCount - st.newFiles - st.updated - st.dirs - st.skipped));

    // ---- mass-deletion guard ----
    bool withDelete = true;
    const qint64 destApprox = fileCount - st.newFiles - st.dirs + st.deleted;
    const qint64 denominator = qMax<qint64>(1, qMax(fileCount, destApprox));
    if (p.deleteGuardPercent > 0 && st.deleted >= kGuardMinCount
        && static_cast<qint64>(st.deleted) * 100 > denominator * p.deleteGuardPercent) {
        st.guardTripped = true;
        if (!dryRun && !forceDeletes) {
            const int blocked = st.deleted;
            plan.removeIf([](const PlanItem& i) { return i.kind == K::Delete; });
            st.deleted = 0;
            withDelete = false;
            res.guardTripped = true;
            res.message = T("Mass deletion blocked: %1 of %2 items (%3%) exceed the safety limit of %4%. Run a preview and confirm to proceed.")
                              .arg(blocked)
                              .arg(denominator)
                              .arg(static_cast<qint64>(blocked) * 100 / denominator)
                              .arg(p.deleteGuardPercent);
            emit log(p.id, LogLevel::Warning, res.message);
        }
    }
    sortPlan(plan);

    // ---- free space on the server ----
    if (st.bytes > 0) {
        const qint64 freeBytes = remoteFreeBytes(p);
        if (freeBytes >= 0 && st.bytes + kSpaceReserve > freeBytes) {
            st.spaceProblem = T("Not enough free space in %1: %2 needed, %3 available")
                                  .arg(remoteDir, humanSize(st.bytes), humanSize(freeBytes));
            if (!dryRun) {
                fail(st.spaceProblem, false);
                return;
            }
            emit log(p.id, LogLevel::Warning, st.spaceProblem);
        }
    }

    emit log(p.id, LogLevel::Info,
             T("Plan: %1 new, %2 updated, %3 deleted, %4 conflicts, %5 skipped, %6 unchanged")
                 .arg(st.newFiles + st.dirs)
                 .arg(st.updated)
                 .arg(st.deleted)
                 .arg(st.conflicts)
                 .arg(st.skipped)
                 .arg(st.unchanged));

    if (dryRun) {
        emit planReady(p.id, plan, st);
        res.ok = true;
        res.message = T("Preview ready: %1 items to process (%2)")
                          .arg(st.newFiles + st.updated + st.deleted + st.dirs)
                          .arg(humanSize(st.bytes));
        finish();
        return;
    }

    // ---- pass 2: the real transfer ----
    m_total = st.bytes;
    m_done = 0;
    m_fileIndex = 0;
    m_fileCount = st.newFiles + st.updated;
    m_curFile.clear();
    m_speed = 0.0;
    emit progress(m_id, 0, m_total, 0.0, -1, QString(), 0, m_fileCount);

    const int actionable = st.newFiles + st.updated + st.deleted + st.dirs;
    QString rerr;
    int rcode = 0;
    bool ran = true;
    if (actionable > 0) {
        writeExcludes(settling);
        QStringList runArgs = Rsync::commonArgs(p, exclFile.fileName(), m_runStamp, withDelete);
        runArgs << QStringLiteral("--info=progress2") << QStringLiteral("--out-format=%i|%l|%n")
                << m_lroot + QLatin1Char('/') << Rsync::destination(p);

        ran = runProcess(
            rsyncBin, runArgs,
            [&](const QString& line) {
                if (const std::optional<Rsync::Progress> pr = Rsync::parseProgress(line)) {
                    m_done = pr->done;
                    m_speed = pr->bytesPerSec;
                    emit progress(m_id, m_done, qMax(m_total, m_done.load()), m_speed, pr->etaSec, m_curFile, m_fileIndex,
                                  m_fileCount);
                    return;
                }
                const std::optional<PlanItem> it = Rsync::parseItemizedLine(line);
                if (!it)
                    return;
                switch (it->kind) {
                case K::New:
                    ++res.copied;
                    ++m_fileIndex;
                    m_curFile = it->rel;
                    emit log(m_id, LogLevel::Success, T("Copied to remote: %1 (%2)").arg(it->rel, humanSize(it->size)));
                    break;
                case K::Update:
                    ++res.updated;
                    ++m_fileIndex;
                    m_curFile = it->rel;
                    emit log(m_id, LogLevel::Success, T("Updated on remote: %1 (%2)").arg(it->rel, humanSize(it->size)));
                    break;
                case K::Delete:
                    ++res.deleted;
                    emit log(m_id, LogLevel::Success, T("Deleted on remote: %1").arg(it->rel));
                    break;
                case K::MkDir:
                    emit log(m_id, LogLevel::Success, T("Created folder: %1").arg(it->rel));
                    break;
                default: break;
                }
            },
            rerr, rcode);
    }

    res.bytes = m_done;
    res.skipped = st.skipped;
    if (m_cancel.load()) {
        cancelled();
        return;
    }
    if (!ran) {
        fail(T("Cannot start rsync: %1").arg(rerr), false);
        return;
    }
    if (rcode != 0 && rcode != 23 && rcode != 24) {
        if (Rsync::looksLikeConnectionFailure(rerr)) {
            res.remoteUnavailable = true;
            res.message = T("Connection to the remote share was lost");
            res.ok = false;
            finish();
            return;
        }
        ++res.errors;
        emit log(p.id, LogLevel::Error, T("rsync failed: %1").arg(rerr.isEmpty() ? T("exit code %1").arg(rcode) : firstLines(rerr)));
    } else if (rcode == 23) {
        ++res.errors;
        emit log(p.id, LogLevel::Error, T("Some files could not be transferred: %1").arg(firstLines(rerr)));
    } else if (rcode == 24) {
        emit log(p.id, LogLevel::Warning, T("Some source files vanished during the transfer"));
    }

    if (p.useTrash && res.errors == 0)
        purgeRemoteTrash(p);
    res.ok = res.errors == 0 && !res.guardTripped;

    const QString summary = T("Finished: %1 new, %2 updated, %3 deleted, %4 skipped, %5 errors - %6 in %7")
                                .arg(res.copied)
                                .arg(res.updated)
                                .arg(res.deleted)
                                .arg(res.skipped)
                                .arg(res.errors)
                                .arg(humanSize(res.bytes))
                                .arg(humanDuration(m_runTimer.elapsed() / 1000));
    if (!res.guardTripped)
        res.message = summary;
    emit log(p.id, res.ok ? LogLevel::Success : LogLevel::Warning, summary);
    finish();
}
