// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include "controller.hpp"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusServiceWatcher>
#include <QHash>

#include <functional>

// The GUI's side of the background service: a cached copy of its state, updated by D-Bus signals, and
// asynchronous method calls. Nothing here blocks the user interface.
class RemoteController : public SyncController
{
    Q_OBJECT
public:
    explicit RemoteController(QObject* parent = nullptr,
                              const QDBusConnection& bus = QDBusConnection::sessionBus(),
                              const QString& service = QString(), const QString& daemonProgram = QString());

    // Connects to the service, starting it (D-Bus activation, then the program itself) when needed.
    void start();
    bool isConnected() const override { return m_attached; }
    void setLanguage(const QString& code) override;
    // Stops the service; it is not restarted afterwards.
    void stopService() override;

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
    State state() const override { return m_state; }
    bool isBusy() const override { return m_busy; }
    QUuid currentProfile() const override { return m_current; }
    bool currentIsPreview() const override { return m_preview; }
    ProfileStatus statusOf(const QUuid& id) const override;
    QString lastErrorOf(const QUuid& id) const override { return m_errors.value(id); }

private slots:
    // D-Bus signal handlers (QDBusConnection only accepts string-based connections).
    void onProfilesChanged(const QByteArray& snapshot);
    void onStateChanged(const QByteArray& state);
    void onAutomationChanged(bool paused);
    void onJobFinished(const QByteArray& result);
    void onProgress(const QString& id, qlonglong done, qlonglong total, double bytesPerSec, qlonglong etaSec,
                    const QString& file, int fileIndex, int fileCount);
    void onPlanReady(const QString& id, const QByteArray& plan);
    void onConflictAsked(const QString& id, const QByteArray& item);
    void onLogMessage(qlonglong msecs, int level, const QString& profile, const QString& text);
    void onNotificationRequested(const QString& title, const QString& text, bool isError);

private:
    void ensureService();
    void spawnDaemon();
    void attach();
    void applyState(const QJsonObject& o);
    void applySnapshot(const QJsonObject& o);
    // Sends a command. Without a service it is refused (and said so), never stored for later: a delayed
    // "synchronize with deletions" would act on folders the user has not seen.
    bool call(const QString& method, const QVariantList& args = {});
    void send(const QString& method, const QVariantList& args);
    void report(LogLevel level, const QString& text);
    void replaceOutdatedService();

    QDBusConnection m_bus;
    QString m_service;
    QString m_daemonProgram;
    QDBusServiceWatcher m_watcher;
    bool m_attached = false;
    bool m_attaching = false;
    bool m_stopped = false;
    bool m_upgradeTried = false;
    bool m_upgradePending = false; // an older service is still busy
    int m_failures = 0;

    QList<SyncProfile> m_profiles;
    QHash<QUuid, ProfileStatus> m_statuses;
    QHash<QUuid, QString> m_errors;
    State m_state = State::Idle;
    bool m_busy = false;
    bool m_preview = false;
    bool m_transferPaused = false;
    bool m_automationPaused = false;
    QUuid m_current;
};
