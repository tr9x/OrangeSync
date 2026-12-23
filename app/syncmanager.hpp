// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include "controller.hpp"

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
class SyncManager : public SyncController
{
    Q_OBJECT
public:
    explicit SyncManager(QObject* parent = nullptr);
    ~SyncManager() override;

    void load();

    const QList<SyncProfile>& profiles() const override { return m_profiles; }
    void addProfile(const SyncProfile& p) override;
    void updateProfile(const SyncProfile& p) override;
    void removeProfile(const QUuid& id) override;
    QUuid duplicateProfile(const QUuid& id) override;
    void setProfileEnabled(const QUuid& id, bool enabled) override;

    void syncNow(const QUuid& id) override;
    void syncNowForced(const QUuid& id) override;
    void syncAll() override;
    void preview(const QUuid& id) override;
    void cancelCurrent() override;
    void setTransferPaused(bool paused) override;
    bool transferPaused() const override { return m_transferPaused; }
    void setAutomationPaused(bool paused) override;
    bool automationPaused() const override { return m_automationPaused; }
    void answerConflict(SyncWorker::ConflictAnswer answer, bool applyToAll) override;

    State state() const override;
    bool isBusy() const override { return m_running; }
    QUuid currentProfile() const override { return m_current.id; }
    bool currentIsPreview() const override { return m_running && m_current.dry; }
    ProfileStatus statusOf(const QUuid& id) const override;
    QString lastErrorOf(const QUuid& id) const override { return m_lastError.value(id); }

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
