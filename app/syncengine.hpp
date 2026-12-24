// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include "profile.hpp"
#include "util.hpp"

#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QMutex>
#include <QObject>
#include <QWaitCondition>

#include <atomic>
#include <functional>
#include <optional>

class IgnoreMatcher;

struct FsEntry
{
    qint64 size = 0;
    qint64 mtime = 0; // ms since epoch
    bool isDir = false;
};
using FsMap = QHash<QString, FsEntry>;

struct SnapEntry
{
    qint64 lsize = 0;
    qint64 lmtime = 0;
    qint64 rsize = 0;
    qint64 rmtime = 0;
    bool isDir = false;
};
using SnapMap = QHash<QString, SnapEntry>;

struct PlanItem
{
    enum class Kind { New, Update, Delete, MkDir, Conflict, Skip };
    enum class Dir { ToRemote, ToLocal, Both, None };

    QString rel;
    Kind kind = Kind::New;
    Dir dir = Dir::ToRemote;
    bool isDir = false;
    qint64 size = 0; // bytes that will be transferred
    qint64 lsize = 0;
    qint64 rsize = 0;
    qint64 lmtime = 0;
    qint64 rmtime = 0;
    QString reason;
};

struct PlanStats
{
    int newFiles = 0;
    int updated = 0;
    int deleted = 0;
    int dirs = 0;
    int conflicts = 0;
    int skipped = 0;
    int unchanged = 0;
    qint64 bytes = 0;
    bool guardTripped = false; // the plan deletes more than the profile's safety limit allows
    QString spaceProblem;      // non-empty when the destination lacks free space
};

struct SyncResult
{
    QUuid id;
    bool dryRun = false;
    bool ok = false;
    bool cancelled = false;
    bool remoteUnavailable = false;
    bool guardTripped = false;
    QString message;
    int copied = 0;
    int updated = 0;
    int deleted = 0;
    int skipped = 0;
    int errors = 0;
    qint64 bytes = 0;
    qint64 durationMs = 0;
};

QString snapshotFilePath(const QUuid& id);

// Lives in a dedicated worker thread; all slow work (scanning, hashing, copying) happens here.
class SyncWorker : public QObject
{
    Q_OBJECT
public:
    enum class ConflictAnswer { Local, Remote, Both, Skip };

    explicit SyncWorker(QObject* parent = nullptr);

    // Thread-safe controls, callable from the GUI thread while execute() is running.
    void requestCancel();
    void setPaused(bool paused);
    void answerConflict(ConflictAnswer answer, bool applyToAll);
    // Changes the speed limit of a running copy (MB/s, 0 = unlimited). Used by the daily bandwidth window.
    void setBandwidthLimit(double mbps);

public slots:
    void execute(const SyncProfile& profile, bool dryRun, bool interactive, bool forceDeletes = false);

signals:
    void log(const QUuid& id, LogLevel level, const QString& text);
    void planReady(const QUuid& id, const QList<PlanItem>& items, const PlanStats& stats);
    void progress(const QUuid& id, qint64 done, qint64 total, double bytesPerSec, qint64 etaSec,
                  const QString& file, int fileIndex, int fileCount);
    void askConflict(const QUuid& id, const PlanItem& item);
    void finished(const SyncResult& result);

private:
    bool checkRemote(const QString& remote, QString& why);
    // `remoteMissing`: a preview of a destination folder that the first run is going to create.
    bool scanBoth(const IgnoreMatcher& ig, FsMap& L, FsMap& R, bool& incomplete, bool remoteMissing = false);
    bool scan(const QString& root, const IgnoreMatcher& ig, FsMap& out, bool& incomplete);
    QList<PlanItem> buildPlan(const SyncProfile& p, const FsMap& L, const FsMap& R, const SnapMap& S,
                              bool deletionsAllowed, PlanStats& st);
    static void sortPlan(QList<PlanItem>& plan);
    bool contentDiffers(const QString& rel, const FsEntry& l, const FsEntry& r, bool checksum);
    QByteArray hashFile(const QString& path);
    void runPlan(const SyncProfile& p, const QList<PlanItem>& plan, SyncResult& res);
    QList<PlanItem> applyRenames(const SyncProfile& p, const QList<PlanItem>& plan, SyncResult& res);
    bool transfer(const QString& src, const QString& dst, qint64 mtimeMs, bool verify, const QString& shownName,
                  QString& err);
    bool copyFile(const QString& src, const QString& dst, qint64 mtimeMs, bool verify, QString& err);
    bool removePath(const QString& path, bool isDir, QString& err);
    ConflictAnswer askUser(const PlanItem& item);
    static QString conflictName(const QString& rel);
    static QString smbNameProblem(const QString& name);
    QList<PlanItem> filterSmbNames(FsMap& local);
    QString checkSpace(const QList<PlanItem>& plan) const;
    QString trashTargetFor(const QString& absPath) const;
    bool moveToTrash(const QString& absPath, QString& err);
    static void purgeTrash(const QString& root, int days);

    // rsync-over-SSH backend (rsyncbackend.cpp)
    void executeRsync(const SyncProfile& p, bool dryRun, bool forceDeletes);
    bool runProcess(const QString& program, const QStringList& args, const std::function<void(const QString&)>& onLine,
                    QString& errText, int& exitCode);
    bool runRemoteShell(const SyncProfile& p, const QString& command, QString& out);
    qint64 remoteFreeBytes(const SyncProfile& p);
    void purgeRemoteTrash(const SyncProfile& p);

    bool checkpoint();
    void throttle(qint64 justWritten);
    void emitProgress(bool force);
    QString lpath(const QString& rel) const;
    QString rpath(const QString& rel) const;

    std::atomic_bool m_cancel{false};
    std::atomic_bool m_paused{false};

    QMutex m_askMutex;
    QWaitCondition m_askCond;
    bool m_answerReady = false;
    ConflictAnswer m_answer = ConflictAnswer::Skip;
    std::optional<ConflictAnswer> m_sticky;

    QUuid m_id;
    QString m_lroot;
    QString m_rroot;
    bool m_interactive = false;
    bool m_useTrash = false;
    QString m_runStamp;
    qint64 m_minAgeMs = 0;
    qint64 m_nowMs = 0;

    qint64 m_total = 0;
    std::atomic<qint64> m_done{0};
    qint64 m_lastDone = 0;
    double m_speed = 0.0;
    std::atomic<int> m_fileIndex{0};
    int m_fileCount = 0;
    QString m_curFile;

    std::atomic<double> m_limitBps{0.0};
    std::atomic<qint64> m_throttleBytes{0};
    QMutex m_progMutex; // guards m_curFile, the timers and the speed estimate (several copy threads)
    QElapsedTimer m_throttleTimer;
    QElapsedTimer m_progTimer;
    QElapsedTimer m_runTimer;
};
