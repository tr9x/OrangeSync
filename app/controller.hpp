// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include "profile.hpp"
#include "syncengine.hpp"
#include "util.hpp"

#include <QDateTime>
#include <QList>
#include <QObject>
#include <QUuid>

// What the user interface needs from "the thing that synchronizes". SyncManager implements it inside the
// background service; RemoteController implements it in the GUI by talking to that service over D-Bus.
class SyncController : public QObject
{
    Q_OBJECT
public:
    enum class State { Idle, Scanning, Syncing, Paused };

    using QObject::QObject;

    // Folder that holds profiles.json (the same for the GUI and the service).
    QString configDir() const;

    // False while a remote implementation has not reached the service yet.
    virtual bool isConnected() const { return true; }
    // Tells the service which language to use for its messages.
    virtual void setLanguage(const QString&) {}
    // Stops the background service (a no-op for the in-process implementation).
    virtual void stopService() {}

    virtual const QList<SyncProfile>& profiles() const = 0;
    const SyncProfile* find(const QUuid& id) const;
    // Profile whose local folder is `path` or contains it (the deepest one wins); null when none does.
    QUuid profileForPath(const QString& path) const;
    // By id or by case-insensitive name.
    QUuid profileByName(const QString& nameOrId) const;

    virtual void addProfile(const SyncProfile& p) = 0;
    virtual void updateProfile(const SyncProfile& p) = 0;
    virtual void removeProfile(const QUuid& id) = 0;
    // Returns the id of the copy when it is known synchronously, otherwise a null id.
    virtual QUuid duplicateProfile(const QUuid& id) = 0;
    virtual void setProfileEnabled(const QUuid& id, bool enabled) = 0;

    virtual void syncNow(const QUuid& id) = 0;
    // Like syncNow, but lifts the mass-deletion guard (used after the user confirmed a previewed plan).
    virtual void syncNowForced(const QUuid& id) = 0;
    virtual void syncAll() = 0;
    virtual void preview(const QUuid& id) = 0;
    virtual void cancelCurrent() = 0;
    virtual void setTransferPaused(bool paused) = 0;
    virtual bool transferPaused() const = 0;
    virtual void setAutomationPaused(bool paused) = 0;
    virtual bool automationPaused() const = 0;
    virtual void answerConflict(SyncWorker::ConflictAnswer answer, bool applyToAll) = 0;

    virtual State state() const = 0;
    virtual bool isBusy() const = 0;
    virtual QUuid currentProfile() const = 0;
    virtual bool currentIsPreview() const = 0;
    virtual ProfileStatus statusOf(const QUuid& id) const = 0;
    virtual QString lastErrorOf(const QUuid& id) const = 0;

signals:
    void connectionChanged(bool connected);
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
};
