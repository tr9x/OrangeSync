// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "dbusservice.hpp"

#include "i18n.hpp"
#include "notifier.hpp"
#include "wire.hpp"

#include <QCoreApplication>
#include <QDBusMessage>
#include <QJsonObject>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

namespace {
constexpr int kLogBacklog = 1000;
QString str(const char* s) { return QString::fromLatin1(s); }
} // namespace

DaemonService::DaemonService(SyncManager& manager, const QDBusConnection& bus, QObject* parent)
    : QObject(parent)
    , m_mgr(manager)
    , m_bus(bus)
    , m_notifier(new Notifier(this, bus))
{
    m_watcher.setConnection(m_bus);
    m_watcher.setWatchMode(QDBusServiceWatcher::WatchForUnregistration);
    connect(&m_watcher, &QDBusServiceWatcher::serviceUnregistered, this, &DaemonService::onClientGone);

    connect(&m_mgr, &SyncController::profilesChanged, this, [this] { emit ProfilesChanged(snapshot(false)); });
    const auto state = [this] { emit StateChanged(Wire::toBytes(stateObject())); };
    connect(&m_mgr, &SyncController::stateChanged, this, state);
    connect(&m_mgr, &SyncController::statusChanged, this, state);
    connect(&m_mgr, &SyncController::automationChanged, this, &DaemonService::AutomationChanged);
    connect(&m_mgr, &SyncController::jobFinished, this, [this](const SyncResult& r) {
        m_pendingConflict.reset();
        // A finished run changes "last synchronization" and the counters stored in the profile.
        if (!r.dryRun)
            emit ProfilesChanged(snapshot(false));
        emit StateChanged(Wire::toBytes(stateObject()));
        emit JobFinished(Wire::toBytes(Wire::result(r)));
    });
    connect(&m_mgr, &SyncController::progress, this,
            [this](const QUuid& id, qint64 done, qint64 total, double bps, qint64 eta, const QString& file,
                   int index, int count) {
                emit Progress(id.toString(), done, total, bps, eta, file, index, count);
            });
    connect(&m_mgr, &SyncController::planReady, this,
            [this](const QUuid& id, const QList<PlanItem>& items, const PlanStats& stats) {
                emit PlanReady(id.toString(), Wire::plan(items, stats));
            });
    connect(&m_mgr, &SyncController::logMessage, this,
            [this](const QDateTime& time, LogLevel level, const QString& profile, const QString& text) {
                const qlonglong ms = time.toMSecsSinceEpoch();
                m_log.append(QJsonObject{{str("t"), ms}, {str("l"), static_cast<int>(level)},
                                         {str("p"), profile}, {str("m"), text}});
                while (m_log.size() > kLogBacklog)
                    m_log.removeFirst();
                emit LogMessage(ms, static_cast<int>(level), profile, text);
            });
    connect(&m_mgr, &SyncController::conflictAsked, this, &DaemonService::onConflict);
    connect(&m_mgr, &SyncController::notifyRequested, this, &DaemonService::notify);
    connect(m_notifier, &Notifier::actionInvoked, this, [this](const QString& key) {
        launchGui(key == QLatin1String("log") ? QStringList{str("--show-log")} : QStringList{});
    });
}

// The activation token set by the notifier is inherited by the child, so the window can be raised.
void DaemonService::launchGui(const QStringList& args) const
{
    // Under systemd a plain child would stay in the service's cgroup and be killed whenever the service
    // stops or restarts; give the window a scope of its own.
    if (qEnvironmentVariableIsSet("INVOCATION_ID")) {
        const QString run = QStandardPaths::findExecutable(str("systemd-run"));
        if (!run.isEmpty()
            && QProcess::startDetached(run, QStringList{str("--user"), str("--scope"), str("--collect"), str("--quiet"),
                                                        str("--"), m_guiProgram} + args))
            return;
    }
    QProcess::startDetached(m_guiProgram, args);
}

bool DaemonService::registerOnBus(const QString& service)
{
    // The object first: a client may call us the moment the name appears.
    return m_bus.isConnected()
           && m_bus.registerObject(str(Wire::kPath), this, QDBusConnection::ExportScriptableContents)
           && m_bus.registerService(service);
}

QJsonObject DaemonService::stateObject() const
{
    QJsonObject statuses;
    QJsonObject errors;
    for (const SyncProfile& p : m_mgr.profiles()) {
        statuses.insert(p.id.toString(), static_cast<int>(m_mgr.statusOf(p.id)));
        const QString e = m_mgr.lastErrorOf(p.id);
        if (!e.isEmpty())
            errors.insert(p.id.toString(), e);
    }
    return {{str("statuses"), statuses},
            {str("errors"), errors},
            {str("state"), static_cast<int>(m_mgr.state())},
            {str("busy"), m_mgr.isBusy()},
            {str("current"), m_mgr.currentProfile().toString()},
            {str("preview"), m_mgr.currentIsPreview()},
            {str("transferPaused"), m_mgr.transferPaused()},
            {str("automationPaused"), m_mgr.automationPaused()}};
}

QByteArray DaemonService::snapshot(bool withLog) const
{
    QJsonObject o = stateObject();
    QJsonArray profiles;
    for (const SyncProfile& p : m_mgr.profiles())
        profiles.append(p.toJson());
    o.insert(str("profiles"), profiles);
    o.insert(str("version"), Version());
    if (withLog)
        o.insert(str("log"), m_log);
    return Wire::toBytes(o);
}

QByteArray DaemonService::Attach()
{
    if (calledFromDBus()) {
        const QString client = message().service();
        if (!m_clients.contains(client)) {
            m_clients << client;
            m_watcher.addWatchedService(client);
        }
        if (m_pendingConflict) { // ask the new window too, after it has received its snapshot
            const auto pending = *m_pendingConflict;
            QTimer::singleShot(200, this, [this, pending] {
                if (m_pendingConflict)
                    emit ConflictAsked(pending.first.toString(), Wire::toBytes(Wire::item(pending.second)));
            });
        }
    }
    return snapshot(true);
}

void DaemonService::onClientGone(const QString& name)
{
    m_clients.removeAll(name);
    m_watcher.removeWatchedService(name);
    if (m_clients.isEmpty() && m_pendingConflict) {
        m_pendingConflict.reset();
        m_mgr.answerConflict(SyncWorker::ConflictAnswer::Both, false);
    }
}

void DaemonService::onConflict(const QUuid& id, const PlanItem& item)
{
    // Nobody to ask: keeping both versions is the only choice that cannot lose data.
    if (m_clients.isEmpty()) {
        m_mgr.answerConflict(SyncWorker::ConflictAnswer::Both, false);
        return;
    }
    m_pendingConflict = std::make_pair(id, item);
    emit ConflictAsked(id.toString(), Wire::toBytes(Wire::item(item)));
}

QString DaemonService::Version() const
{
    return QCoreApplication::applicationVersion();
}

void DaemonService::AddProfile(const QByteArray& data)
{
    const QJsonObject o = Wire::fromBytes(data);
    if (o.isEmpty())
        return;
    const SyncProfile p = SyncProfile::fromJson(o);
    if (!m_mgr.find(p.id))
        m_mgr.addProfile(p);
}

void DaemonService::UpdateProfile(const QByteArray& data)
{
    const QJsonObject o = Wire::fromBytes(data);
    if (o.isEmpty())
        return;
    const SyncProfile p = SyncProfile::fromJson(o);
    if (m_mgr.find(p.id))
        m_mgr.updateProfile(p);
}

void DaemonService::RemoveProfile(const QString& id) { m_mgr.removeProfile(QUuid::fromString(id)); }
void DaemonService::DuplicateProfile(const QString& id) { m_mgr.duplicateProfile(QUuid::fromString(id)); }

void DaemonService::SetProfileEnabled(const QString& id, bool enabled)
{
    m_mgr.setProfileEnabled(QUuid::fromString(id), enabled);
}

void DaemonService::SyncNow(const QString& id) { m_mgr.syncNow(QUuid::fromString(id)); }
void DaemonService::SyncNowForced(const QString& id) { m_mgr.syncNowForced(QUuid::fromString(id)); }
void DaemonService::SyncAll() { m_mgr.syncAll(); }
void DaemonService::Preview(const QString& id) { m_mgr.preview(QUuid::fromString(id)); }

void DaemonService::Cancel()
{
    m_pendingConflict.reset();
    m_mgr.cancelCurrent();
}

void DaemonService::SetTransferPaused(bool paused) { m_mgr.setTransferPaused(paused); }
void DaemonService::SetAutomationPaused(bool paused) { m_mgr.setAutomationPaused(paused); }

void DaemonService::AnswerConflict(int answer, bool applyToAll)
{
    if (!m_pendingConflict || answer < 0 || answer > static_cast<int>(SyncWorker::ConflictAnswer::Skip))
        return; // already answered (or never asked)
    m_pendingConflict.reset();
    m_mgr.answerConflict(static_cast<SyncWorker::ConflictAnswer>(answer), applyToAll);
}

void DaemonService::SetLanguage(const QString& code)
{
    I18n::instance().setLanguage(code == QLatin1String("en") ? I18n::Lang::EN : I18n::Lang::PL);
    emit StateChanged(Wire::toBytes(stateObject()));
}

void DaemonService::notify(const QString& title, const QString& text, bool isError)
{
    if (!QSettings().value(str("notifications"), true).toBool())
        return;
    QStringList actions{str("default"), T("Open")};
    if (isError)
        actions << str("log") << T("Show log");
    if (!m_notifier->send(title, text, isError, actions))
        emit NotificationRequested(title, text, isError);
}

void DaemonService::command(const QUuid& id, const QString& missingMessage)
{
    const SyncProfile* p = m_mgr.find(id);
    if (!p) {
        notify(str("OrangeSync"), missingMessage, true);
        return;
    }
    if (p->enabled)
        notify(str("OrangeSync"), T("Synchronization requested: %1").arg(p->name), false);
    else
        notify(str("OrangeSync"), T("Profile \"%1\" is disabled").arg(p->name), true);
    m_mgr.syncNow(id);
}

void DaemonService::SyncPath(const QString& path)
{
    command(m_mgr.profileForPath(path), T("No OrangeSync profile covers this folder: %1").arg(path));
}

void DaemonService::SyncByName(const QString& name)
{
    command(m_mgr.profileByName(name), T("There is no profile named \"%1\"").arg(name));
}

void DaemonService::Quit()
{
    // Reply first, then leave.
    QTimer::singleShot(100, qApp, &QCoreApplication::quit);
}
