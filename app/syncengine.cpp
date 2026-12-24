// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "syncengine.hpp"

#include "i18n.hpp"
#include "ignorematcher.hpp"
#include "mountinfo.hpp"
#include "smburl.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QThread>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <thread>
#include <vector>
#include <system_error>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

namespace {

constexpr qint64 kToleranceMs = 2000; // FAT / SMB timestamp tolerance
constexpr qint64 kChunk = 256 * 1024;
constexpr QLatin1String kTrashDir(".orangesync-trash");
constexpr QLatin1String kPartSuffix(".orangesync-part");
constexpr int kGuardMinCount = 10;                 // the deletion guard ignores tiny trees
constexpr qint64 kSpaceReserve = 64LL * 1024 * 1024; // keep this much free at the destination

bool isSmbFilesystem(const QString& fsType)
{
    return fsType == QLatin1String("cifs") || fsType == QLatin1String("smb3") || fsType == QLatin1String("smbfs")
           || fsType == QLatin1String("gvfs");
}

using K = PlanItem::Kind;
using D = PlanItem::Dir;

inline bool sameTime(qint64 a, qint64 b)
{
    return std::llabs(a - b) <= kToleranceMs;
}

inline QString joinPath(const QString& root, const QString& rel)
{
    return rel.isEmpty() ? root : root + QLatin1Char('/') + rel;
}

// Identifies the pair of folders a two-way snapshot describes (as written in the profile: stable across mounts).
QString snapshotPair(const SyncProfile& p)
{
    return QDir::cleanPath(p.localPath.trimmed()) + QLatin1Char('\n') + p.remotePath.trimmed() + QLatin1Char('\n')
           + p.targetFolderName();
}

// A snapshot of other folders must not be used: it would turn "never copied there" into "deleted there".
SnapMap loadSnapshot(const SyncProfile& p)
{
    SnapMap map;
    QFile f(snapshotFilePath(p.id));
    if (!f.open(QIODevice::ReadOnly))
        return map;
    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    const QString pair = root.value(QStringLiteral("pair")).toString();
    // Snapshots written before 2.0.3 have no "pair"; none of them was made with a folder added at the destination.
    if (pair.isEmpty() ? !p.targetFolderName().isEmpty() : pair != snapshotPair(p))
        return map;
    const QJsonObject entries = root.value(QStringLiteral("entries")).toObject();
    for (auto it = entries.begin(); it != entries.end(); ++it) {
        const QJsonArray a = it.value().toArray();
        if (a.size() < 5)
            continue;
        SnapEntry e;
        e.lsize = static_cast<qint64>(a.at(0).toDouble());
        e.lmtime = static_cast<qint64>(a.at(1).toDouble());
        e.rsize = static_cast<qint64>(a.at(2).toDouble());
        e.rmtime = static_cast<qint64>(a.at(3).toDouble());
        e.isDir = a.at(4).toInt() != 0;
        map.insert(it.key(), e);
    }
    return map;
}

bool saveSnapshot(const SyncProfile& p, const SnapMap& map)
{
    const QString path = snapshotFilePath(p.id);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QJsonObject entries;
    for (auto it = map.cbegin(); it != map.cend(); ++it) {
        const SnapEntry& e = it.value();
        entries.insert(it.key(), QJsonArray{static_cast<double>(e.lsize), static_cast<double>(e.lmtime),
                                            static_cast<double>(e.rsize), static_cast<double>(e.rmtime),
                                            e.isDir ? 1 : 0});
    }
    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("pair"), snapshotPair(p));
    root.insert(QStringLiteral("entries"), entries);
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
    return f.commit();
}

// Keeps the source's modification time on the copy. Set by path: GVfs (SMB shares) cannot open an existing
// file for writing, so going through an open QFile would silently leave the time of the copy.
void setModificationTime(const QString& path, qint64 mtimeMs)
{
    struct timespec times[2] {};
    times[0].tv_nsec = UTIME_OMIT; // access time: leave as it is
    times[1].tv_sec = time_t(mtimeMs / 1000);
    times[1].tv_nsec = long(mtimeMs % 1000) * 1000000L;
    if (times[1].tv_nsec < 0) { // times before 1970
        times[1].tv_sec -= 1;
        times[1].tv_nsec += 1000000000L;
    }
    ::utimensat(AT_FDCWD, QFile::encodeName(path).constData(), times, 0);
}

} // namespace

QString snapshotFilePath(const QUuid& id)
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/state/")
           + id.toString(QUuid::WithoutBraces) + QStringLiteral(".json");
}

SyncWorker::SyncWorker(QObject* parent)
    : QObject(parent)
{
}

void SyncWorker::requestCancel()
{
    m_cancel = true;
    m_paused = false;
    QMutexLocker lk(&m_askMutex);
    m_askCond.wakeAll();
}

void SyncWorker::setBandwidthLimit(double mbps)
{
    m_limitBps = mbps > 0.0 ? mbps * 1024.0 * 1024.0 : 0.0;
    QMutexLocker lock(&m_progMutex);
    m_throttleTimer.restart(); // measure the new rate from now on
    m_throttleBytes = 0;
}

void SyncWorker::setPaused(bool paused)
{
    m_paused = paused;
}

void SyncWorker::answerConflict(ConflictAnswer answer, bool applyToAll)
{
    QMutexLocker lk(&m_askMutex);
    m_answer = answer;
    m_answerReady = true;
    if (applyToAll)
        m_sticky = answer;
    m_askCond.wakeAll();
}

SyncWorker::ConflictAnswer SyncWorker::askUser(const PlanItem& item)
{
    QMutexLocker lk(&m_askMutex);
    if (m_sticky)
        return *m_sticky;
    m_answerReady = false;
    emit askConflict(m_id, item);
    while (!m_answerReady && !m_cancel.load())
        m_askCond.wait(&m_askMutex, 250);
    return m_answerReady ? m_answer : ConflictAnswer::Skip;
}

QString SyncWorker::lpath(const QString& rel) const { return joinPath(m_lroot, rel); }
QString SyncWorker::rpath(const QString& rel) const { return joinPath(m_rroot, rel); }

bool SyncWorker::checkRemote(const QString& remote, QString& why)
{
    if (remote.isEmpty()) {
        why = T("Remote path is empty or invalid");
        return false;
    }
    // Right after connecting, GVfs can answer with a passing error for a folder that is there; ask again
    // before giving up. (This runs on the worker thread.)
    if (remote.contains(QLatin1String("/gvfs/"))) {
        for (int i = 0; i < 200 && !SmbUrl::answers(remote) && !m_cancel.load(); ++i)
            QThread::msleep(100);
    }
    const QFileInfo fi(remote);
    if (!fi.exists() || !fi.isDir()) {
        why = T("Remote folder is not available: %1").arg(remote);
        return false;
    }
    if (isUnmountedFstabMountPoint(remote)) {
        why = T("Remote share is not mounted (fstab mount point is empty): %1").arg(remote);
        return false;
    }
    return true;
}

// Scans both trees at the same time: on a network share the remote walk is dominated by latency, so
// running it next to the local walk roughly halves the time spent before the first copy.
bool SyncWorker::scanBoth(const IgnoreMatcher& ig, FsMap& L, FsMap& R, bool& incomplete, bool remoteMissing)
{
    bool incL = false;
    bool incR = false;
    bool okL = false;
    std::thread localScan([&] { okL = scan(m_lroot, ig, L, incL); });
    const bool okR = remoteMissing || scan(m_rroot, ig, R, incR);
    localScan.join();
    incomplete = incomplete || incL || incR;
    return okL && okR;
}

bool SyncWorker::scan(const QString& root, const IgnoreMatcher& ig, FsMap& out, bool& incomplete)
{
    QStringList stack{QString()};
    while (!stack.isEmpty()) {
        if (m_cancel.load())
            return false;
        const QString rel = stack.takeLast();
        const QDir dir(joinPath(root, rel));
        if (!dir.isReadable()) {
            incomplete = true;
            emit log(m_id, LogLevel::Warning, T("Cannot read folder: %1").arg(dir.absolutePath()));
            continue;
        }
        const QFileInfoList list = dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
        for (const QFileInfo& fi : list) {
            const QString childRel = rel.isEmpty() ? fi.fileName() : rel + QLatin1Char('/') + fi.fileName();
            // Our own bookkeeping is never synchronized.
            if (fi.fileName() == kTrashDir || fi.fileName().endsWith(kPartSuffix))
                continue;
            if (fi.isSymLink()) {
                emit log(m_id, LogLevel::Skipped, T("Symbolic link ignored: %1").arg(childRel));
                continue;
            }
            const bool isDir = fi.isDir();
            if (!isDir && !fi.isFile())
                continue;
            if (ig.matches(childRel, isDir))
                continue;
            out.insert(childRel, FsEntry{isDir ? 0 : fi.size(), fi.lastModified().toMSecsSinceEpoch(), isDir});
            if (isDir)
                stack.append(childRel);
        }
    }
    return true;
}

QByteArray SyncWorker::hashFile(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash h(QCryptographicHash::Sha256);
    QByteArray buf(kChunk, Qt::Uninitialized);
    while (!f.atEnd()) {
        if (m_cancel.load())
            return {};
        const qint64 n = f.read(buf.data(), buf.size());
        if (n <= 0)
            break;
        h.addData(QByteArrayView(buf.constData(), n));
    }
    return h.result();
}

bool SyncWorker::contentDiffers(const QString& rel, const FsEntry& l, const FsEntry& r, bool checksum)
{
    if (l.size != r.size)
        return true;
    if (sameTime(l.mtime, r.mtime))
        return false;
    if (!checksum)
        return true;
    const QByteArray a = hashFile(lpath(rel));
    const QByteArray b = hashFile(rpath(rel));
    return a.isEmpty() || b.isEmpty() || a != b;
}

QList<PlanItem> SyncWorker::buildPlan(const SyncProfile& p, const FsMap& L, const FsMap& R, const SnapMap& S,
                                      bool deletionsAllowed, PlanStats& st)
{
    QList<PlanItem> plan;
    m_nowMs = QDateTime::currentMSecsSinceEpoch();
    m_minAgeMs = static_cast<qint64>(p.minAgeSeconds) * 1000;

    auto base = [](const QString& rel, const FsEntry* l, const FsEntry* r) {
        PlanItem it;
        it.rel = rel;
        if (l) {
            it.lsize = l->size;
            it.lmtime = l->mtime;
        }
        if (r) {
            it.rsize = r->size;
            it.rmtime = r->mtime;
        }
        it.isDir = l ? l->isDir : (r ? r->isDir : false);
        return it;
    };
    auto add = [&](PlanItem it) {
        switch (it.kind) {
        case K::New: ++st.newFiles; st.bytes += it.size; break;
        case K::Update: ++st.updated; st.bytes += it.size; break;
        case K::Delete: ++st.deleted; break;
        case K::MkDir: ++st.dirs; break;
        case K::Conflict: ++st.conflicts; st.bytes += it.size; break;
        case K::Skip: ++st.skipped; break;
        }
        plan.append(std::move(it));
    };
    auto skipItem = [&](const QString& rel, const FsEntry* l, const FsEntry* r, const QString& reason) {
        PlanItem it = base(rel, l, r);
        it.kind = K::Skip;
        it.dir = D::None;
        it.reason = reason;
        add(std::move(it));
    };
    auto copyItem = [&](const QString& rel, const FsEntry* l, const FsEntry* r, bool toRemote, const QString& reason) {
        const FsEntry* src = toRemote ? l : r;
        if (!src->isDir && m_minAgeMs > 0) {
            const qint64 age = m_nowMs - src->mtime;
            if (age >= 0 && age < m_minAgeMs) {
                skipItem(rel, l, r, T("Modified moments ago - will be copied next time"));
                return;
            }
        }
        PlanItem it = base(rel, l, r);
        const FsEntry* dst = toRemote ? r : l;
        it.dir = toRemote ? D::ToRemote : D::ToLocal;
        it.reason = reason;
        if (src->isDir) {
            it.kind = K::MkDir;
            it.size = 0;
        } else {
            it.kind = dst ? K::Update : K::New;
            it.size = src->size;
        }
        add(std::move(it));
    };
    auto deleteItem = [&](const QString& rel, const FsEntry* l, const FsEntry* r, bool onRemote, const QString& reason) {
        PlanItem it = base(rel, l, r);
        it.kind = K::Delete;
        it.dir = onRemote ? D::ToRemote : D::ToLocal;
        it.reason = reason;
        add(std::move(it));
    };
    if (p.mode == SyncMode::Mirror || p.mode == SyncMode::Update) {
        QStringList keys = L.keys();
        keys.sort();
        for (const QString& rel : std::as_const(keys)) {
            if (m_cancel.load())
                return plan;
            const FsEntry l = L.value(rel);
            const auto rit = R.constFind(rel);
            if (rit == R.cend()) {
                copyItem(rel, &l, nullptr, true, T("Only in source"));
                continue;
            }
            const FsEntry r = rit.value();
            if (l.isDir != r.isDir) {
                skipItem(rel, &l, &r, T("Type mismatch (file vs. folder)"));
            } else if (l.isDir) {
                ++st.unchanged;
            } else if (!contentDiffers(rel, l, r, p.checksum)) {
                ++st.unchanged;
            } else if (p.mode == SyncMode::Mirror) {
                copyItem(rel, &l, &r, true, T("Changed"));
            } else {
                const qint64 d = l.mtime - r.mtime;
                if (d > kToleranceMs)
                    copyItem(rel, &l, &r, true, T("Source is newer"));
                else if (d >= -kToleranceMs)
                    copyItem(rel, &l, &r, true, T("Size differs"));
                else
                    skipItem(rel, &l, &r, T("Destination is newer - kept"));
            }
        }
        if (p.mode == SyncMode::Mirror && p.deleteExtraneous && deletionsAllowed) {
            QStringList rkeys = R.keys();
            rkeys.sort();
            for (const QString& rel : std::as_const(rkeys)) {
                if (!L.contains(rel)) {
                    const FsEntry r = R.value(rel);
                    deleteItem(rel, nullptr, &r, true, T("Not present in source"));
                }
            }
        }
        return plan;
    }

    // ---- Two-way ----
    QSet<QString> all;
    for (auto it = L.cbegin(); it != L.cend(); ++it)
        all.insert(it.key());
    for (auto it = R.cbegin(); it != R.cend(); ++it)
        all.insert(it.key());
    QStringList keys(all.begin(), all.end());
    keys.sort();

    for (const QString& rel : std::as_const(keys)) {
        if (m_cancel.load())
            return plan;
        const auto lit = L.constFind(rel);
        const auto rit = R.constFind(rel);
        const bool hasL = lit != L.cend();
        const bool hasR = rit != R.cend();
        const FsEntry l = hasL ? lit.value() : FsEntry{};
        const FsEntry r = hasR ? rit.value() : FsEntry{};
        const auto sit = S.constFind(rel);
        const bool hasS = sit != S.cend();
        const SnapEntry s = hasS ? sit.value() : SnapEntry{};

        const auto localUnchanged = [&](const FsEntry& e) {
            return hasS && (e.isDir || (e.size == s.lsize && sameTime(e.mtime, s.lmtime)));
        };
        const auto remoteUnchanged = [&](const FsEntry& e) {
            return hasS && (e.isDir || (e.size == s.rsize && sameTime(e.mtime, s.rmtime)));
        };

        if (hasL && hasR) {
            if (l.isDir != r.isDir) {
                skipItem(rel, &l, &r, T("Type mismatch (file vs. folder)"));
                continue;
            }
            if (l.isDir || !contentDiffers(rel, l, r, p.checksum)) {
                ++st.unchanged;
                continue;
            }
            const bool lch = !localUnchanged(l);
            const bool rch = !remoteUnchanged(r);
            if (lch && !rch) {
                copyItem(rel, &l, &r, true, T("Changed locally"));
            } else if (!lch && rch) {
                copyItem(rel, &l, &r, false, T("Changed on remote"));
            } else if (p.conflict == ConflictPolicy::Newer || p.conflict == ConflictPolicy::Larger) {
                bool localWins;
                if (p.conflict == ConflictPolicy::Newer) {
                    const qint64 d = l.mtime - r.mtime;
                    localWins = sameTime(l.mtime, r.mtime) ? l.size >= r.size : d > 0;
                } else {
                    localWins = l.size != r.size ? l.size > r.size : l.mtime >= r.mtime;
                }
                copyItem(rel, &l, &r, localWins,
                         localWins ? T("Conflict - local version wins") : T("Conflict - remote version wins"));
            } else {
                PlanItem it = base(rel, &l, &r);
                it.kind = K::Conflict;
                it.dir = D::Both;
                it.size = l.size + r.size;
                it.reason = T("Both sides changed");
                add(std::move(it));
            }
        } else if (hasL) {
            if (hasS && localUnchanged(l)) {
                if (deletionsAllowed)
                    deleteItem(rel, &l, nullptr, false, T("Deleted on remote"));
            } else if (hasS) {
                copyItem(rel, &l, nullptr, true, T("Modified locally after remote deletion"));
            } else {
                copyItem(rel, &l, nullptr, true, T("New on local"));
            }
        } else if (hasR) {
            if (hasS && remoteUnchanged(r)) {
                if (deletionsAllowed)
                    deleteItem(rel, nullptr, &r, true, T("Deleted on local"));
            } else if (hasS) {
                copyItem(rel, nullptr, &r, false, T("Modified on remote after local deletion"));
            } else {
                copyItem(rel, nullptr, &r, false, T("New on remote"));
            }
        }
    }
    return plan;
}

void SyncWorker::sortPlan(QList<PlanItem>& plan)
{
    const auto rank = [](const PlanItem& i) {
        switch (i.kind) {
        case K::MkDir: return 0;
        case K::New:
        case K::Update:
        case K::Conflict: return 1;
        case K::Delete: return i.isDir ? 3 : 2;
        case K::Skip: return 4;
        }
        return 5;
    };
    std::stable_sort(plan.begin(), plan.end(), [&](const PlanItem& a, const PlanItem& b) {
        const int ra = rank(a);
        const int rb = rank(b);
        if (ra != rb)
            return ra < rb;
        if (ra == 3)
            return a.rel.size() > b.rel.size(); // deepest folders first
        return a.rel < b.rel;
    });
}

bool SyncWorker::checkpoint()
{
    if (m_cancel.load())
        return false;
    if (m_paused.load()) {
        while (m_paused.load() && !m_cancel.load())
            QThread::msleep(100);
        QMutexLocker lock(&m_progMutex);
        m_throttleTimer.restart();
        m_throttleBytes = 0;
        m_progTimer.restart();
        m_lastDone = m_done.load();
        m_speed = 0.0;
    }
    return !m_cancel.load();
}

void SyncWorker::throttle(qint64 justWritten)
{
    const double limit = m_limitBps.load();
    if (limit <= 0.0)
        return;
    const double expected = static_cast<double>(m_throttleBytes.fetch_add(justWritten) + justWritten) / limit;
    while (!m_cancel.load() && !m_paused.load()) {
        double elapsed;
        {
            QMutexLocker lock(&m_progMutex);
            elapsed = static_cast<double>(m_throttleTimer.elapsed()) / 1000.0;
        }
        if (elapsed >= expected)
            break;
        QThread::msleep(20);
    }
}

void SyncWorker::emitProgress(bool force)
{
    QMutexLocker lock(&m_progMutex);
    if (!m_progTimer.isValid())
        m_progTimer.start();
    const qint64 ms = m_progTimer.elapsed();
    if (!force && ms < 150)
        return;
    if (ms >= 100) {
        const qint64 doneNow = m_done.load();
        const double inst = static_cast<double>(doneNow - m_lastDone) * 1000.0 / static_cast<double>(ms);
        m_speed = m_speed <= 0.0 ? inst : 0.7 * m_speed + 0.3 * inst;
        m_lastDone = doneNow;
        m_progTimer.restart();
    }
    const qint64 done = m_done.load();
    const qint64 total = std::max(m_total, done);
    const qint64 eta = m_speed > 1.0 ? static_cast<qint64>(static_cast<double>(total - done) / m_speed) : -1;
    emit progress(m_id, done, total, m_speed, eta, m_curFile, m_fileIndex.load(), m_fileCount);
}

bool SyncWorker::copyFile(const QString& src, const QString& dst, qint64 mtimeMs, bool verify, QString& err)
{
    QFile in(src);
    if (!in.open(QIODevice::ReadOnly)) {
        err = in.errorString();
        return false;
    }
    const qint64 srcSize = in.size();
    const QString dstDir = QFileInfo(dst).absolutePath();
    if (!QDir().mkpath(dstDir)) {
        err = T("Cannot create folder %1").arg(dstDir);
        return false;
    }
    const QString tmp = dst + QStringLiteral(".orangesync-part");
    QFile out(tmp);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        err = out.errorString();
        return false;
    }

    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray buf(kChunk, Qt::Uninitialized);
    bool ok = true;
    while (!in.atEnd()) {
        if (!checkpoint()) {
            err = T("Cancelled by user");
            ok = false;
            break;
        }
        const qint64 n = in.read(buf.data(), buf.size());
        if (n < 0) {
            err = in.errorString();
            ok = false;
            break;
        }
        if (n == 0)
            break;
        if (out.write(buf.constData(), n) != n) {
            err = out.errorString();
            ok = false;
            break;
        }
        if (verify)
            hash.addData(QByteArrayView(buf.constData(), n));
        m_done += n;
        emitProgress(false);
        throttle(n);
    }
    if (ok && !out.flush()) {
        err = out.errorString();
        ok = false;
    }
    out.close();
    if (!ok) {
        QFile::remove(tmp);
        return false;
    }

    {
        // The source must not have been modified while we were reading it.
        const QFileInfo after(src);
        if (after.size() != srcSize || std::llabs(after.lastModified().toMSecsSinceEpoch() - mtimeMs) > kToleranceMs) {
            QFile::remove(tmp);
            err = T("Source file changed during the transfer - it will be copied again next time");
            return false;
        }
    }

    setModificationTime(tmp, mtimeMs);

    if (m_useTrash && QFileInfo::exists(dst)) {
        QString trashErr;
        if (!moveToTrash(dst, trashErr)) {
            QFile::remove(tmp);
            err = T("Cannot move the old version to the trash: %1").arg(trashErr);
            return false;
        }
    }

    std::error_code ec;
    std::filesystem::rename(std::filesystem::path(tmp.toStdString()), std::filesystem::path(dst.toStdString()), ec);
    if (ec) {
        err = QString::fromStdString(ec.message());
        QFile::remove(tmp);
        return false;
    }

    if (QFileInfo(dst).size() != srcSize) {
        err = T("Verification failed: size mismatch");
        return false;
    }
    if (verify && hashFile(dst) != hash.result()) {
        err = T("Verification failed: checksum mismatch");
        return false;
    }
    // A network file system may finish closing the file after the time was set, which overwrites it.
    if (std::llabs(QFileInfo(dst).lastModified().toMSecsSinceEpoch() - mtimeMs) > kToleranceMs)
        setModificationTime(dst, mtimeMs);
    return true;
}

bool SyncWorker::transfer(const QString& src, const QString& dst, qint64 mtimeMs, bool verify,
                          const QString& shownName, QString& err)
{
    ++m_fileIndex;
    {
        QMutexLocker lock(&m_progMutex);
        m_curFile = shownName;
    }
    emitProgress(true);
    const bool ok = copyFile(src, dst, mtimeMs, verify, err);
    emitProgress(true);
    return ok;
}

bool SyncWorker::removePath(const QString& path, bool isDir, QString& err)
{
    if (isDir) {
        if (QDir().rmdir(path))
            return true;
        err = T("Cannot remove folder");
        return false;
    }
    if (m_useTrash)
        return moveToTrash(path, err);
    QFile f(path);
    if (f.remove())
        return true;
    err = f.errorString();
    return false;
}

QString SyncWorker::conflictName(const QString& rel)
{
    const qsizetype slash = rel.lastIndexOf(QLatin1Char('/'));
    const QString dir = slash >= 0 ? rel.left(slash + 1) : QString();
    const QString file = slash >= 0 ? rel.mid(slash + 1) : rel;
    const QFileInfo fi(file);
    const QString ts = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    QString name = dir + fi.completeBaseName() + QStringLiteral(".conflict-") + ts;
    if (!fi.suffix().isEmpty())
        name += QLatin1Char('.') + fi.suffix();
    return name;
}

QString SyncWorker::smbNameProblem(const QString& name)
{
    static const QString forbidden = QStringLiteral("<>:\"|?*\\");
    for (const QChar ch : name) {
        if (ch.unicode() < 32)
            return T("Contains a control character (not allowed on SMB shares)");
        if (forbidden.contains(ch))
            return T("Contains the character \"%1\" (not allowed on SMB shares)").arg(QString(ch));
    }
    if (name.endsWith(QLatin1Char(' ')) || name.endsWith(QLatin1Char('.')))
        return T("Name ends with a space or a dot (not allowed on SMB shares)");
    static const QSet<QString> reserved = [] {
        QSet<QString> s{QStringLiteral("CON"), QStringLiteral("PRN"), QStringLiteral("AUX"), QStringLiteral("NUL")};
        for (int i = 1; i <= 9; ++i) {
            s.insert(QStringLiteral("COM%1").arg(i));
            s.insert(QStringLiteral("LPT%1").arg(i));
        }
        return s;
    }();
    if (reserved.contains(name.section(QLatin1Char('.'), 0, 0).toUpper()))
        return T("Reserved Windows device name (not allowed on SMB shares)");
    if (name.toUtf8().size() > 255)
        return T("Name is longer than 255 bytes");
    return {};
}

// Removes entries a SMB share cannot store (and children of removed folders) from the local map and
// returns "skip" plan items describing them, so the preview and the log explain what was left out.
QList<PlanItem> SyncWorker::filterSmbNames(FsMap& local)
{
    QList<PlanItem> skips;
    QStringList keys = local.keys();
    keys.sort();
    QSet<QString> excludedDirs;
    QHash<QString, QString> seen; // lower-case path -> first spelling
    QStringList remove;

    for (const QString& rel : std::as_const(keys)) {
        bool underExcluded = false;
        for (qsizetype pos = rel.indexOf(QLatin1Char('/')); pos >= 0; pos = rel.indexOf(QLatin1Char('/'), pos + 1)) {
            if (excludedDirs.contains(rel.left(pos))) {
                underExcluded = true;
                break;
            }
        }
        if (underExcluded) {
            remove << rel;
            continue;
        }
        const FsEntry e = local.value(rel);
        QString reason = smbNameProblem(rel.section(QLatin1Char('/'), -1));
        if (reason.isEmpty()) {
            const QString lower = rel.toLower();
            const auto found = seen.constFind(lower);
            if (found != seen.cend())
                reason = T("Differs only by letter case from \"%1\" (case-insensitive share)").arg(found.value());
            else
                seen.insert(lower, rel);
        }
        if (reason.isEmpty())
            continue;
        remove << rel;
        if (e.isDir)
            excludedDirs.insert(rel);
        PlanItem item;
        item.rel = rel;
        item.kind = K::Skip;
        item.dir = D::None;
        item.isDir = e.isDir;
        item.lsize = e.size;
        item.lmtime = e.mtime;
        item.reason = reason;
        skips.append(std::move(item));
    }
    for (const QString& rel : std::as_const(remove))
        local.remove(rel);
    return skips;
}

QString SyncWorker::checkSpace(const QList<PlanItem>& plan) const
{
    qint64 toRemote = 0;
    qint64 toLocal = 0;
    for (const PlanItem& it : plan) {
        if (it.kind == K::New || it.kind == K::Update) {
            (it.dir == D::ToRemote ? toRemote : toLocal) += it.size;
        } else if (it.kind == K::Conflict) {
            toLocal += it.rsize;
            toRemote += it.lsize + it.rsize;
        }
    }
    const auto check = [](const QString& root, qint64 need) -> QString {
        if (need <= 0)
            return {};
        // statvfs() on the folder itself, not QStorageInfo: that one asks the mount point, and for GVfs
        // the mount point is the common FUSE directory, which always reports 0 B. No size = unknown.
        struct statvfs fs {};
        if (::statvfs(QFile::encodeName(root).constData(), &fs) != 0 || fs.f_blocks == 0)
            return {};
        const qint64 avail = qint64(fs.f_bavail) * qint64(fs.f_frsize);
        if (need + kSpaceReserve > avail)
            return T("Not enough free space in %1: %2 needed, %3 available").arg(root, humanSize(need), humanSize(avail));
        return {};
    };
    QString problem = check(m_rroot, toRemote);
    if (problem.isEmpty())
        problem = check(m_lroot, toLocal);
    return problem;
}

QString SyncWorker::trashTargetFor(const QString& absPath) const
{
    for (const QString& root : {m_lroot, m_rroot}) {
        if (absPath.startsWith(root + QLatin1Char('/')))
            return root + QLatin1Char('/') + kTrashDir + QLatin1Char('/') + m_runStamp + QLatin1Char('/')
                   + absPath.mid(root.size() + 1);
    }
    return {};
}

bool SyncWorker::moveToTrash(const QString& absPath, QString& err)
{
    const QString target = trashTargetFor(absPath);
    if (target.isEmpty()) {
        err = T("Path is outside of the synchronized folders");
        return false;
    }
    QString finalPath = target;
    for (int i = 1; QFileInfo::exists(finalPath); ++i)
        finalPath = target + QStringLiteral(".%1").arg(i);
    if (!QDir().mkpath(QFileInfo(finalPath).absolutePath())) {
        err = T("Cannot create the trash folder");
        return false;
    }
    std::error_code ec;
    std::filesystem::rename(std::filesystem::path(absPath.toStdString()), std::filesystem::path(finalPath.toStdString()), ec);
    if (ec) {
        err = QString::fromStdString(ec.message());
        return false;
    }
    return true;
}

void SyncWorker::purgeTrash(const QString& root, int days)
{
    if (days <= 0)
        return;
    const QDir trash(root + QLatin1Char('/') + kTrashDir);
    if (!trash.exists())
        return;
    const QDateTime limit = QDateTime::currentDateTime().addDays(-days);
    const QStringList batches = trash.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& name : batches) {
        const QDateTime stamp = QDateTime::fromString(name, QStringLiteral("yyyyMMdd-HHmmss"));
        if (stamp.isValid() && stamp < limit)
            QDir(trash.filePath(name)).removeRecursively();
    }
    QDir().rmdir(trash.path()); // only succeeds when empty
}

// Mirror mode only: a file that appears at a new path while a file with the same size and the exact same
// modification time disappears from the old path was moved - rename it on the remote instead of uploading
// it again and deleting the old copy. Ambiguous matches are left to the normal copy + delete.
QList<PlanItem> SyncWorker::applyRenames(const SyncProfile& p, const QList<PlanItem>& plan, SyncResult& res)
{
    if (p.mode != SyncMode::Mirror || !p.deleteExtraneous)
        return plan;
    constexpr qint64 kMinSize = 64 * 1024;
    const auto key = [](qint64 size, qint64 mtime) { return QStringLiteral("%1/%2").arg(size).arg(mtime); };
    QHash<QString, QList<qsizetype>> news;
    QHash<QString, QList<qsizetype>> dels;
    for (qsizetype i = 0; i < plan.size(); ++i) {
        const PlanItem& it = plan[i];
        if (it.isDir || it.dir != D::ToRemote)
            continue;
        if (it.kind == K::New && it.lsize >= kMinSize)
            news[key(it.lsize, it.lmtime)].append(i);
        else if (it.kind == K::Delete && it.rsize >= kMinSize)
            dels[key(it.rsize, it.rmtime)].append(i);
    }
    QSet<qsizetype> drop;
    for (auto it = news.cbegin(); it != news.cend(); ++it) {
        const QList<qsizetype> d = dels.value(it.key());
        if (it.value().size() != 1 || d.size() != 1 || m_cancel.load())
            continue;
        const PlanItem& n = plan[it.value().first()];
        const PlanItem& o = plan[d.first()];
        const QFileInfo lsrc(lpath(n.rel));
        const QFileInfo rold(rpath(o.rel));
        const QString dst = rpath(n.rel);
        // Re-check everything that was learned during the scan; anything unexpected falls back to copy + delete.
        if (!lsrc.isFile() || lsrc.size() != n.lsize || lsrc.lastModified().toMSecsSinceEpoch() != n.lmtime
            || !rold.isFile() || rold.size() != o.rsize || rold.lastModified().toMSecsSinceEpoch() != o.rmtime
            || QFileInfo::exists(dst))
            continue;
        if (p.checksum) {
            const QByteArray a = hashFile(lsrc.absoluteFilePath());
            const QByteArray b = hashFile(rold.absoluteFilePath());
            if (a.isEmpty() || a != b)
                continue;
        }
        if (!QDir().mkpath(QFileInfo(dst).absolutePath()))
            continue;
        std::error_code ec;
        std::filesystem::rename(std::filesystem::path(rold.absoluteFilePath().toStdString()),
                                std::filesystem::path(dst.toStdString()), ec);
        if (ec)
            continue;
        ++res.copied;
        emit log(m_id, LogLevel::Success, T("Moved on remote (no re-upload): %1 -> %2").arg(o.rel, n.rel));
        drop.insert(it.value().first());
        drop.insert(d.first());
    }
    if (drop.isEmpty())
        return plan;
    QList<PlanItem> out;
    out.reserve(plan.size() - drop.size());
    for (qsizetype i = 0; i < plan.size(); ++i)
        if (!drop.contains(i))
            out.append(plan[i]);
    return out;
}

void SyncWorker::runPlan(const SyncProfile& p, const QList<PlanItem>& planIn, SyncResult& res)
{
    const QList<PlanItem> plan = applyRenames(p, planIn, res);
    m_limitBps = p.bandwidthMBps * 1024.0 * 1024.0;
    m_throttleTimer.start();
    m_throttleBytes = 0;
    m_total = 0;
    m_fileCount = 0;
    for (const PlanItem& it : plan) {
        if (it.kind == K::New || it.kind == K::Update) {
            m_total += it.size;
            ++m_fileCount;
        } else if (it.kind == K::Conflict) {
            m_total += it.lsize + it.rsize;
            ++m_fileCount;
        }
    }
    m_done = 0;
    m_lastDone = 0;
    m_fileIndex = 0;
    m_speed = 0.0;
    emitProgress(true);

    // Copies one file; safe to call from several threads at once (counters are guarded by resMutex).
    QMutex resMutex;
    const auto copyItem = [&](const PlanItem& it) {
        const bool toRemote = it.dir == D::ToRemote;
        const QString src = toRemote ? lpath(it.rel) : rpath(it.rel);
        const QString dst = toRemote ? rpath(it.rel) : lpath(it.rel);
        const qint64 mt = toRemote ? it.lmtime : it.rmtime;
        QString err;
        const bool ok = transfer(src, dst, mt, p.checksum, it.rel, err);
        {
            QMutexLocker lock(&resMutex);
            if (ok) {
                if (it.kind == K::New)
                    ++res.copied;
                else
                    ++res.updated;
            } else if (!m_cancel.load()) {
                ++res.errors;
            }
        }
        if (ok) {
            if (it.kind == K::New)
                emit log(m_id, LogLevel::Success,
                         (toRemote ? T("Copied to remote: %1 (%2)") : T("Copied to local: %1 (%2)"))
                             .arg(it.rel, humanSize(it.size)));
            else
                emit log(m_id, LogLevel::Success,
                         (toRemote ? T("Updated on remote: %1 (%2)") : T("Updated on local: %1 (%2)"))
                             .arg(it.rel, humanSize(it.size)));
        } else if (!m_cancel.load()) {
            emit log(m_id, LogLevel::Error, T("Error: %1 - %2").arg(it.rel, err));
        }
    };
    const auto isCopy = [](const PlanItem& it) { return it.kind == K::New || it.kind == K::Update; };
    const int workers = std::max(1, p.parallelTransfers);

    // Runs plan[from, to) with several worker threads. A failing copy on an unreachable remote stops the batch.
    const auto copyBatch = [&](qsizetype from, qsizetype to) {
        std::atomic<qsizetype> next{from};
        std::atomic_bool stop{false};
        const auto work = [&] {
            for (;;) {
                const qsizetype idx = next.fetch_add(1);
                if (idx >= to || stop.load() || !checkpoint())
                    return;
                const int errorsBefore = [&] { QMutexLocker l(&resMutex); return res.errors; }();
                copyItem(plan[idx]);
                QMutexLocker l(&resMutex);
                if (res.errors > errorsBefore && !QFileInfo(m_rroot).isDir()) {
                    res.remoteUnavailable = true;
                    stop = true;
                }
            }
        };
        std::vector<std::thread> threads;
        const int n = static_cast<int>(std::min<qsizetype>(workers, to - from));
        for (int t = 1; t < n; ++t)
            threads.emplace_back(work);
        work();
        for (std::thread& t : threads)
            t.join();
    };

    for (qsizetype i = 0; i < plan.size(); ++i) {
        const PlanItem& it = plan[i];
        if (!checkpoint())
            break;
        if (workers > 1 && isCopy(it)) {
            qsizetype j = i;
            while (j < plan.size() && isCopy(plan[j]))
                ++j;
            if (j - i >= 2) {
                copyBatch(i, j);
                if (res.remoteUnavailable || m_cancel.load())
                    break;
                i = j - 1;
                continue;
            }
        }
        const int errorsBefore = res.errors;
        const bool toRemote = it.dir == D::ToRemote;

        switch (it.kind) {
        case K::Skip:
            ++res.skipped;
            emit log(m_id, LogLevel::Skipped, T("Skipped: %1 (%2)").arg(it.rel, it.reason));
            break;

        case K::MkDir: {
            const QString path = toRemote ? rpath(it.rel) : lpath(it.rel);
            if (QDir().mkpath(path)) {
                emit log(m_id, LogLevel::Success, T("Created folder: %1").arg(it.rel));
            } else {
                ++res.errors;
                emit log(m_id, LogLevel::Error, T("Cannot create folder: %1").arg(it.rel));
            }
            break;
        }

        case K::New:
        case K::Update:
            copyItem(it);
            break;

        case K::Delete: {
            const QString path = toRemote ? rpath(it.rel) : lpath(it.rel);
            QString err;
            if (removePath(path, it.isDir, err)) {
                ++res.deleted;
                emit log(m_id, LogLevel::Success,
                         (toRemote ? T("Deleted on remote: %1") : T("Deleted on local: %1")).arg(it.rel));
            } else if (it.isDir && QDir(path).exists()) {
                ++res.skipped;
                emit log(m_id, LogLevel::Warning,
                         T("Folder kept (not empty - contains ignored or new files): %1").arg(it.rel));
            } else {
                ++res.errors;
                emit log(m_id, LogLevel::Error, T("Error: %1 - %2").arg(it.rel, err));
            }
            break;
        }

        case K::Conflict: {
            const ConflictAnswer ans = (m_interactive && p.conflict == ConflictPolicy::Ask) ? askUser(it)
                                                                                           : ConflictAnswer::Both;
            if (m_cancel.load())
                break;
            QString err;
            bool ok = true;
            switch (ans) {
            case ConflictAnswer::Skip:
                ++res.skipped;
                emit log(m_id, LogLevel::Skipped, T("Conflict skipped: %1").arg(it.rel));
                continue;
            case ConflictAnswer::Local:
                ok = transfer(lpath(it.rel), rpath(it.rel), it.lmtime, p.checksum, it.rel, err);
                break;
            case ConflictAnswer::Remote:
                ok = transfer(rpath(it.rel), lpath(it.rel), it.rmtime, p.checksum, it.rel, err);
                break;
            case ConflictAnswer::Both: {
                const QString crel = conflictName(it.rel);
                ok = transfer(rpath(it.rel), lpath(crel), it.rmtime, p.checksum, crel, err)
                     && transfer(lpath(it.rel), rpath(it.rel), it.lmtime, p.checksum, it.rel, err)
                     && transfer(lpath(crel), rpath(crel), it.rmtime, p.checksum, crel, err);
                break;
            }
            }
            if (ok) {
                ++res.updated;
                emit log(m_id, LogLevel::Success, T("Conflict resolved: %1").arg(it.rel));
            } else if (!m_cancel.load()) {
                ++res.errors;
                emit log(m_id, LogLevel::Error, T("Error: %1 - %2").arg(it.rel, err));
            }
            break;
        }
        }

        if (res.errors > errorsBefore && !QFileInfo(m_rroot).isDir()) {
            res.remoteUnavailable = true;
            break;
        }
    }
    emitProgress(true);
}

void SyncWorker::execute(const SyncProfile& p, bool dryRun, bool interactive, bool forceDeletes)
{
    m_cancel = false;
    m_paused = false;
    {
        QMutexLocker lk(&m_askMutex);
        m_sticky.reset();
        m_answerReady = false;
    }
    m_id = p.id;
    m_interactive = interactive;
    m_useTrash = p.useTrash;
    m_runStamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    m_runTimer.start();
    m_progTimer.invalidate();
    m_total = m_lastDone = 0;
    m_done = 0;
    m_speed = 0.0;
    m_fileIndex = m_fileCount = 0;
    m_curFile.clear();
    m_limitBps = 0.0;
    m_lroot = QDir::cleanPath(p.localPath.trimmed());
    m_rroot = p.resolvedRemotePath();

    if (p.backend == Backend::RsyncSsh) {
        executeRsync(p, dryRun, forceDeletes);
        return;
    }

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

    if (m_lroot.isEmpty() || !QFileInfo(m_lroot).isDir()) {
        fail(T("Local folder does not exist: %1").arg(m_lroot), false);
        return;
    }
    // The chosen folder has to exist; the folder added inside it (includeFolder) is created by the program.
    QString why;
    if (!checkRemote(p.remoteBaseDir(), why)) {
        fail(why, true);
        return;
    }
    if (m_lroot == m_rroot || m_rroot.startsWith(m_lroot + QLatin1Char('/'))
        || m_lroot.startsWith(m_rroot + QLatin1Char('/'))) {
        fail(T("Local and remote folders must not overlap"), false);
        return;
    }

    bool targetMissing = false;
    if (!p.targetFolderName().isEmpty()) {
        if (m_rroot.contains(QLatin1String("/gvfs/"))) {
            for (int i = 0; i < 200 && !SmbUrl::answers(m_rroot) && !m_cancel.load(); ++i)
                QThread::msleep(100);
        }
        const QFileInfo target(m_rroot);
        if (target.exists() && !target.isDir()) {
            fail(T("Cannot create folder %1").arg(m_rroot), false);
            return;
        }
        if (!target.exists()) {
            if (dryRun) {
                targetMissing = true;
            } else if (!QDir().mkdir(m_rroot) && !QFileInfo(m_rroot).isDir()) {
                fail(T("Cannot create folder %1").arg(m_rroot), false);
                return;
            }
        }
    }

    emit log(p.id, LogLevel::Info, dryRun ? T("Scanning for changes...") : T("Synchronization started..."));

    const IgnoreMatcher ig(p.effectiveIgnore());
    FsMap L;
    FsMap R;
    bool incomplete = false;
    if (!scanBoth(ig, L, R, incomplete, targetMissing)) {
        cancelled();
        return;
    }

    QList<PlanItem> nameSkips;
    if (p.smbNameCheck && (p.remoteIsSmbUrl() || isSmbFilesystem(queryMount(m_rroot).fsType)))
        nameSkips = filterSmbNames(L);

    bool deletionsAllowed = true;
    if (incomplete) {
        deletionsAllowed = false;
        emit log(p.id, LogLevel::Warning, T("Some folders could not be read - deletions are disabled for this run"));
    } else if (L.isEmpty() != R.isEmpty()) {
        deletionsAllowed = false;
        emit log(p.id, LogLevel::Warning,
                 T("One side is completely empty - deletions are disabled for this run (safety measure)"));
    }

    SnapMap snapshot;
    if (p.mode == SyncMode::TwoWay)
        snapshot = loadSnapshot(p);

    PlanStats st;
    QList<PlanItem> plan = buildPlan(p, L, R, snapshot, deletionsAllowed, st);
    if (m_cancel.load()) {
        cancelled();
        return;
    }
    for (PlanItem& skipped : nameSkips) {
        plan.append(std::move(skipped));
        ++st.skipped;
    }

    // Safety net: refuse to delete a large share of the tree unless the user explicitly confirmed it.
    const qint64 denominator = qMax<qint64>(1, qMax(L.size(), R.size()));
    if (p.deleteGuardPercent > 0 && st.deleted >= kGuardMinCount
        && static_cast<qint64>(st.deleted) * 100 > denominator * p.deleteGuardPercent) {
        st.guardTripped = true;
        if (!dryRun && !forceDeletes) {
            const int blocked = st.deleted;
            plan.removeIf([](const PlanItem& i) { return i.kind == K::Delete; });
            st.deleted = 0;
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

    const QString spaceProblem = checkSpace(plan);
    if (!spaceProblem.isEmpty()) {
        st.spaceProblem = spaceProblem;
        if (!dryRun) {
            fail(spaceProblem, false);
            return;
        }
        emit log(p.id, LogLevel::Warning, spaceProblem);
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
                          .arg(st.newFiles + st.updated + st.deleted + st.dirs + st.conflicts)
                          .arg(humanSize(st.bytes));
        finish();
        return;
    }

    runPlan(p, plan, res);

    if (m_cancel.load()) {
        res.bytes = m_done.load();
        cancelled();
        return;
    }
    res.bytes = m_done.load();
    if (res.remoteUnavailable) {
        res.ok = false;
        res.message = T("Connection to the remote share was lost");
        finish();
        return;
    }
    if (p.useTrash)
        for (const QString& root : {m_lroot, m_rroot})
            purgeTrash(root, p.trashRetentionDays);
    res.ok = res.errors == 0 && !res.guardTripped;

    if (p.mode == SyncMode::TwoWay && res.ok) {
        FsMap L2;
        FsMap R2;
        bool inc2 = false;
        if (scanBoth(ig, L2, R2, inc2) && !inc2) {
            SnapMap fresh;
            for (auto it = L2.cbegin(); it != L2.cend(); ++it) {
                const auto rit = R2.constFind(it.key());
                if (rit == R2.cend())
                    continue;
                const FsEntry& l = it.value();
                const FsEntry& r = rit.value();
                if (l.isDir != r.isDir)
                    continue;
                if (!l.isDir && (l.size != r.size || !sameTime(l.mtime, r.mtime)))
                    continue;
                fresh.insert(it.key(), SnapEntry{l.size, l.mtime, r.size, r.mtime, l.isDir});
            }
            saveSnapshot(p, fresh);
        }
    }

    const QString summary = T("Finished: %1 new, %2 updated, %3 deleted, %4 skipped, %5 errors - %6 in %7")
                      .arg(res.copied)
                      .arg(res.updated)
                      .arg(res.deleted)
                      .arg(res.skipped)
                      .arg(res.errors)
                      .arg(humanSize(res.bytes))
                      .arg(humanDuration(m_runTimer.elapsed() / 1000));
    if (!res.guardTripped)
        res.message = summary; // otherwise keep the "mass deletion blocked" explanation as the result
    emit log(p.id, res.ok ? LogLevel::Success : LogLevel::Warning, summary);
    finish();
}
