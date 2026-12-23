// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include "syncmanager.hpp"

#include <QDBusConnection>
#include <QDBusContext>
#include <QDBusServiceWatcher>
#include <QJsonArray>

#include <optional>

class Notifier;

// The D-Bus face of the background service: exports SyncManager as org.orangesync.Daemon1.
class DaemonService : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.orangesync.Daemon1")
public:
    DaemonService(SyncManager& manager, const QDBusConnection& bus, QObject* parent = nullptr);

    // False when another instance already owns the name (or the bus is unusable).
    bool registerOnBus(const QString& service);
    int clientCount() const { return static_cast<int>(m_clients.size()); }
    // Program started by the buttons of a notification.
    void setGuiProgram(const QString& program) { m_guiProgram = program; }

public slots:
    // A GUI announces itself and receives the current state plus the recent log.
    Q_SCRIPTABLE QByteArray Attach();
    Q_SCRIPTABLE QString Version() const;
    Q_SCRIPTABLE void AddProfile(const QByteArray& profile);
    Q_SCRIPTABLE void UpdateProfile(const QByteArray& profile);
    Q_SCRIPTABLE void RemoveProfile(const QString& id);
    Q_SCRIPTABLE void DuplicateProfile(const QString& id);
    Q_SCRIPTABLE void SetProfileEnabled(const QString& id, bool enabled);
    Q_SCRIPTABLE void SyncNow(const QString& id);
    Q_SCRIPTABLE void SyncNowForced(const QString& id);
    Q_SCRIPTABLE void SyncAll();
    Q_SCRIPTABLE void Preview(const QString& id);
    Q_SCRIPTABLE void Cancel();
    Q_SCRIPTABLE void SetTransferPaused(bool paused);
    Q_SCRIPTABLE void SetAutomationPaused(bool paused);
    Q_SCRIPTABLE void AnswerConflict(int answer, bool applyToAll);
    Q_SCRIPTABLE void SetLanguage(const QString& code);
    // Command line / Dolphin menu without a running window.
    Q_SCRIPTABLE void SyncPath(const QString& path);
    Q_SCRIPTABLE void SyncByName(const QString& name);
    Q_SCRIPTABLE void Quit();

signals:
    Q_SCRIPTABLE void ProfilesChanged(const QByteArray& snapshot);
    Q_SCRIPTABLE void StateChanged(const QByteArray& state);
    Q_SCRIPTABLE void AutomationChanged(bool paused);
    Q_SCRIPTABLE void JobFinished(const QByteArray& result);
    Q_SCRIPTABLE void Progress(const QString& id, qlonglong done, qlonglong total, double bytesPerSec,
                               qlonglong etaSec, const QString& file, int fileIndex, int fileCount);
    Q_SCRIPTABLE void PlanReady(const QString& id, const QByteArray& plan);
    Q_SCRIPTABLE void ConflictAsked(const QString& id, const QByteArray& item);
    Q_SCRIPTABLE void LogMessage(qlonglong msecs, int level, const QString& profile, const QString& text);
    // Only emitted when no notification server is reachable, so the GUI can use its tray instead.
    Q_SCRIPTABLE void NotificationRequested(const QString& title, const QString& text, bool isError);

private:
    QJsonObject stateObject() const;
    void launchGui(const QStringList& args) const;
    QByteArray snapshot(bool withLog) const;
    void notify(const QString& title, const QString& text, bool isError);
    void command(const QUuid& id, const QString& missingMessage);
    void onClientGone(const QString& name);
    void onConflict(const QUuid& id, const PlanItem& item);

    SyncManager& m_mgr;
    QDBusConnection m_bus;
    QDBusServiceWatcher m_watcher;
    QStringList m_clients;
    QJsonArray m_log; // ring buffer replayed to a GUI that attaches later
    Notifier* m_notifier = nullptr;
    QString m_guiProgram = QStringLiteral("orangesync");
    std::optional<std::pair<QUuid, PlanItem>> m_pendingConflict;
};
