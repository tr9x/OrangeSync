#pragma once

#include "profile.hpp"
#include "syncengine.hpp"
#include "util.hpp"

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QUuid>

class QFileSystemWatcher;
class QThread;

// Owns all profiles and orchestrates everything around them: job queue, scheduler, live watchers,
// host reachability, offline retry/backoff and the worker thread that does the heavy lifting.
class SyncManager : public QObject
{
    Q_OBJECT
public:
    enum class State { Idle, Scanning, Syncing, Paused };

    explicit SyncManager(QObject* parent = nullptr);
    ~SyncManager() override;

    void load();
    QString configDir() const;

    const QList<SyncProfile>& profiles() const { return m_profiles; }
    const SyncProfile* find(const QUuid& id) const;
    void addProfile(const SyncProfile& p);
    void updateProfile(const SyncProfile& p);
    void removeProfile(const QUuid& id);
    QUuid duplicateProfile(const QUuid& id);
    void setProfileEnabled(const QUuid& id, bool enabled);

    void syncNow(const QUuid& id);
    // Profile whose local folder is `path` or contains it (the deepest one wins); null when none does.
    QUuid profileForPath(const QString& path) const;
    // By id or by case-insensitive name.
    QUuid profileByName(const QString& nameOrId) const;
    // Like syncNow, but lifts the mass-deletion guard (used after the user confirmed a previewed plan).
    void syncNowForced(const QUuid& id);
    void syncAll();
    void preview(const QUuid& id);
    void cancelCurrent();
    void setTransferPaused(bool paused);
    bool transferPaused() const { return m_transferPaused; }
    void setAutomationPaused(bool paused);
    bool automationPaused() const { return m_automationPaused; }
    void answerConflict(SyncWorker::ConflictAnswer answer, bool applyToAll);

    State state() const;
    bool isBusy() const { return m_running; }
    QUuid currentProfile() const { return m_current.id; }
    bool currentIsPreview() const { return m_running && m_current.dry; }
    ProfileStatus statusOf(const QUuid& id) const;
    QString lastErrorOf(const QUuid& id) const { return m_lastError.value(id); }

signals:
    void profilesChanged();
    void statusChanged(const QUuid& id);
    void stateChanged();
    void automationChanged(bool paused);
    void jobFinished(const SyncResult& result);
    void progress(const QUuid& id, qint64 done, qint64 total, double bytesPerSec, qint64 etaSec,
                  const QString& file, int fileIndex, int fileCount);
    void planReady(const QUuid& id, const QList<PlanItem>& items, const PlanStats& stats);
    void conflictAsked(const QUuid& id, const PlanItem& item);
    void logMessage(const QDateTime& time, LogLevel level, const QString& profileName, const QString& text);
    void notifyRequested(const QString& title, const QString& text, bool isError);

private:
    class ConditionMonitor* m_cond = nullptr;
    QSet<QUuid> m_deferred;               // automatic runs postponed by a condition
    QHash<QUuid, QString> m_deferReason;  // last logged reason per profile (log once)

    struct Job
    {
        QUuid id;
        bool dry = false;
        bool interactive = false;
        bool retriedMount = false;
        bool forceDeletes = false;
    };
    struct Watch
    {
        QFileSystemWatcher* fsw = nullptr;
        QTimer* debounce = nullptr;
        bool dirty = false;
    };

    bool enqueue(const QUuid& id, bool dry, bool interactive, bool forceDeletes = false);
    void startNext();
    void launch(const Job& job);
    void handleUnavailable(const Job& job, const QString& message);
    void settleUnavailable(const Job& job, const QString& message);
    void finalize(const SyncResult& res, const Job& job);
    void onWorkerFinished(const SyncResult& res);
    void onWorkerLog(const QUuid& id, LogLevel level, const QString& text);
    void onTick();
    void probeHosts();
    void releaseDeferred();
    void applyBandwidthWindow();
    void setHostOnline(const QString& host, bool online);
    void retryPending();
    void save();
    SyncProfile* findMutable(const QUuid& id);
    void logEvent(LogLevel level, const QUuid& id, const QString& text);

    void syncWatchers();
    void createWatch(const SyncProfile& p);
    void removeWatch(const QUuid& id);
    void refreshWatchDirs(const QUuid& id);
    void onWatchEvent(const QUuid& id);
    void onDebounce(const QUuid& id);

    QList<SyncProfile> m_profiles;
    QList<Job> m_queue;
    Job m_current;
    bool m_running = false;
    bool m_transferPaused = false;
    bool m_automationPaused = false;

    QThread* m_thread = nullptr;
    SyncWorker* m_worker = nullptr;
    QTimer* m_tick = nullptr;

    QHash<QString, bool> m_hostOnline;
    QSet<QString> m_probing;
    QHash<QUuid, QString> m_lastError;
    QSet<QUuid> m_pending;                 // automatic jobs waiting for the remote to come back
    QSet<QUuid> m_offlineLogged;
    QSet<QUuid> m_guardNotified;           // mass-deletion warning already shown until the next success
    QHash<QUuid, QDateTime> m_retryAt;
    QHash<QUuid, int> m_backoffSec;
    QHash<QUuid, QDateTime> m_lastAutoRun;
    QHash<QUuid, QDate> m_lastDaily;
    QHash<QUuid, Watch> m_watch;
    QSet<QUuid> m_watchWarned;
};
