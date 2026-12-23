// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "remotecontroller.hpp"

#include "i18n.hpp"
#include "wire.hpp"

#include <QCoreApplication>
#include <QDBusConnectionInterface>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QJsonArray>
#include <QProcess>
#include <QTimer>
#include <QVersionNumber>

namespace {
constexpr int kMaxFailures = 5;
QString str(const char* s) { return QString::fromLatin1(s); }
} // namespace

RemoteController::RemoteController(QObject* parent, const QDBusConnection& bus, const QString& service,
                                   const QString& daemonProgram)
    : SyncController(parent)
    , m_bus(bus)
    , m_service(service.isEmpty() ? str(Wire::kService) : service)
    , m_daemonProgram(daemonProgram.isEmpty()
                          ? QCoreApplication::applicationDirPath() + QStringLiteral("/orangesyncd")
                          : daemonProgram)
{
}

void RemoteController::start()
{
    if (!m_bus.isConnected()) {
        report(LogLevel::Error, T("No D-Bus session bus - the background service cannot be reached."));
        return;
    }
    const QString path = str(Wire::kPath);
    const QString iface = str(Wire::kInterface);
    const auto on = [&](const char* signal, const char* slot) {
        m_bus.connect(m_service, path, iface, str(signal), this, slot);
    };
    on("ProfilesChanged", SLOT(onProfilesChanged(QByteArray)));
    on("StateChanged", SLOT(onStateChanged(QByteArray)));
    on("AutomationChanged", SLOT(onAutomationChanged(bool)));
    on("JobFinished", SLOT(onJobFinished(QByteArray)));
    on("Progress", SLOT(onProgress(QString,qlonglong,qlonglong,double,qlonglong,QString,int,int)));
    on("PlanReady", SLOT(onPlanReady(QString,QByteArray)));
    on("ConflictAsked", SLOT(onConflictAsked(QString,QByteArray)));
    on("LogMessage", SLOT(onLogMessage(qlonglong,int,QString,QString)));
    on("NotificationRequested", SLOT(onNotificationRequested(QString,QString,bool)));

    m_watcher.setConnection(m_bus);
    m_watcher.setWatchMode(QDBusServiceWatcher::WatchForOwnerChange);
    m_watcher.addWatchedService(m_service);
    connect(&m_watcher, &QDBusServiceWatcher::serviceRegistered, this, [this] { attach(); });
    connect(&m_watcher, &QDBusServiceWatcher::serviceUnregistered, this, [this] {
        const bool was = m_attached;
        m_attached = false;
        m_attaching = false;
        m_state = State::Idle;
        m_busy = false;
        m_current = QUuid();
        m_statuses.clear();
        if (was) {
            emit connectionChanged(false);
            emit stateChanged();
        }
        if (!m_stopped) {
            report(LogLevel::Warning, T("The background service stopped - restarting it."));
            QTimer::singleShot(1500, this, [this] { ensureService(); });
        }
    });
    ensureService();
}

void RemoteController::ensureService()
{
    if (m_stopped || m_attached)
        return;
    if (m_bus.interface()->isServiceRegistered(m_service).value()) {
        attach();
        return;
    }
    if (m_failures >= kMaxFailures) {
        report(LogLevel::Error,
               T("The background service could not be started. Check \"journalctl --user -u orangesyncd\"."));
        return;
    }
    ++m_failures;
    // D-Bus activation first (it goes through systemd); a build directory has no activation file.
    QDBusMessage msg = QDBusMessage::createMethodCall(str("org.freedesktop.DBus"), str("/org/freedesktop/DBus"),
                                                      str("org.freedesktop.DBus"), str("StartServiceByName"));
    msg << m_service << 0u;
    auto* w = new QDBusPendingCallWatcher(m_bus.asyncCall(msg, 10000), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher* watcher) {
        const bool failed = watcher->isError();
        watcher->deleteLater();
        if (failed)
            spawnDaemon();
    });
    // If nothing has appeared after a while, try again.
    QTimer::singleShot(6000, this, [this] { ensureService(); });
}

void RemoteController::spawnDaemon()
{
    if (!m_stopped && !QProcess::startDetached(m_daemonProgram, {}))
        report(LogLevel::Error, T("Cannot start %1").arg(m_daemonProgram));
}

void RemoteController::attach()
{
    if (m_attached || m_attaching || m_stopped)
        return;
    m_attaching = true;
    const QDBusMessage msg = QDBusMessage::createMethodCall(m_service, str(Wire::kPath), str(Wire::kInterface),
                                                            str("Attach"));
    auto* w = new QDBusPendingCallWatcher(m_bus.asyncCall(msg, 15000), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher* watcher) {
        const QDBusPendingReply<QByteArray> reply = *watcher;
        watcher->deleteLater();
        m_attaching = false;
        if (reply.isError()) {
            report(LogLevel::Warning, T("The background service does not answer: %1").arg(reply.error().message()));
            QTimer::singleShot(3000, this, [this] { ensureService(); });
            return;
        }
        const QJsonObject o = Wire::fromBytes(reply.value());
        // After a package upgrade the old service may still be running. Replace it once, but never a newer
        // one, and never in the middle of a synchronization.
        const bool older = QVersionNumber::fromString(o.value(str("version")).toString())
                           < QVersionNumber::fromString(QCoreApplication::applicationVersion());
        m_upgradePending = older && !m_upgradeTried;
        if (m_upgradePending && !o.value(str("busy")).toBool()) {
            replaceOutdatedService();
            return;
        }
        m_failures = 0;
        m_attached = true;
        const QJsonArray log = o.value(str("log")).toArray();
        for (const QJsonValue& v : log) {
            const QJsonObject e = v.toObject();
            emit logMessage(QDateTime::fromMSecsSinceEpoch(e.value(str("t")).toInteger()),
                            static_cast<LogLevel>(e.value(str("l")).toInt()), e.value(str("p")).toString(),
                            e.value(str("m")).toString());
        }
        applySnapshot(o);
        emit connectionChanged(true);
    });
}

void RemoteController::applyState(const QJsonObject& o)
{
    m_statuses.clear();
    const QJsonObject statuses = o.value(str("statuses")).toObject();
    for (auto it = statuses.begin(); it != statuses.end(); ++it)
        m_statuses.insert(QUuid::fromString(it.key()), static_cast<ProfileStatus>(it.value().toInt()));
    m_errors.clear();
    const QJsonObject errors = o.value(str("errors")).toObject();
    for (auto it = errors.begin(); it != errors.end(); ++it)
        m_errors.insert(QUuid::fromString(it.key()), it.value().toString());
    m_state = static_cast<State>(qBound(0, o.value(str("state")).toInt(), static_cast<int>(State::Paused)));
    m_busy = o.value(str("busy")).toBool();
    m_current = QUuid::fromString(o.value(str("current")).toString());
    m_preview = o.value(str("preview")).toBool();
    m_transferPaused = o.value(str("transferPaused")).toBool();
    const bool paused = o.value(str("automationPaused")).toBool();
    if (paused != m_automationPaused) {
        m_automationPaused = paused;
        emit automationChanged(paused);
    }
}

void RemoteController::applySnapshot(const QJsonObject& o)
{
    m_profiles.clear();
    const QJsonArray profiles = o.value(str("profiles")).toArray();
    for (const QJsonValue& v : profiles)
        m_profiles.append(SyncProfile::fromJson(v.toObject()));
    applyState(o);
    emit profilesChanged();
    emit stateChanged();
}

void RemoteController::onProfilesChanged(const QByteArray& data)
{
    if (m_attached)
        applySnapshot(Wire::fromBytes(data));
}

void RemoteController::onStateChanged(const QByteArray& data)
{
    if (!m_attached)
        return;
    const auto before = m_statuses;
    applyState(Wire::fromBytes(data));
    for (const SyncProfile& p : std::as_const(m_profiles))
        if (before.value(p.id, ProfileStatus::Ready) != m_statuses.value(p.id, ProfileStatus::Ready))
            emit statusChanged(p.id);
    emit stateChanged();
    if (m_upgradePending && !m_busy)
        replaceOutdatedService();
}

void RemoteController::replaceOutdatedService()
{
    m_upgradeTried = true;
    m_upgradePending = false;
    send(str("Quit"), {}); // the watcher sees it leave and starts the new one
}

void RemoteController::onAutomationChanged(bool paused)
{
    if (paused == m_automationPaused)
        return;
    m_automationPaused = paused;
    emit automationChanged(paused);
}

void RemoteController::onJobFinished(const QByteArray& data)
{
    if (m_attached)
        emit jobFinished(Wire::result(Wire::fromBytes(data)));
}

void RemoteController::onProgress(const QString& id, qlonglong done, qlonglong total, double bytesPerSec,
                                  qlonglong etaSec, const QString& file, int fileIndex, int fileCount)
{
    if (m_attached)
        emit progress(QUuid::fromString(id), done, total, bytesPerSec, etaSec, file, fileIndex, fileCount);
}

void RemoteController::onPlanReady(const QString& id, const QByteArray& data)
{
    QList<PlanItem> items;
    PlanStats stats;
    if (m_attached && Wire::plan(data, items, stats))
        emit planReady(QUuid::fromString(id), items, stats);
}

void RemoteController::onConflictAsked(const QString& id, const QByteArray& data)
{
    if (m_attached)
        emit conflictAsked(QUuid::fromString(id), Wire::item(Wire::fromBytes(data)));
}

void RemoteController::onLogMessage(qlonglong msecs, int level, const QString& profile, const QString& text)
{
    // Before the snapshot arrives the same lines are part of its backlog.
    if (m_attached)
        emit logMessage(QDateTime::fromMSecsSinceEpoch(msecs), static_cast<LogLevel>(level), profile, text);
}

void RemoteController::onNotificationRequested(const QString& title, const QString& text, bool isError)
{
    emit notifyRequested(title, text, isError);
}

ProfileStatus RemoteController::statusOf(const QUuid& id) const
{
    const SyncProfile* p = find(id);
    if (p && !p->enabled)
        return ProfileStatus::Disabled;
    return m_statuses.value(id, ProfileStatus::Ready);
}

bool RemoteController::call(const QString& method, const QVariantList& args)
{
    if (m_attached) {
        send(method, args);
        return true;
    }
    const QString text = T("Not connected to the background service - the command was not carried out.");
    report(LogLevel::Error, text);
    emit notifyRequested(QStringLiteral("OrangeSync"), text, true);
    return false;
}

void RemoteController::send(const QString& method, const QVariantList& args)
{
    QDBusMessage msg = QDBusMessage::createMethodCall(m_service, str(Wire::kPath), str(Wire::kInterface), method);
    msg.setArguments(args);
    auto* w = new QDBusPendingCallWatcher(m_bus.asyncCall(msg), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [this, method](QDBusPendingCallWatcher* watcher) {
        if (watcher->isError() && method != QLatin1String("Quit"))
            report(LogLevel::Error, T("The background service rejected %1: %2").arg(method, watcher->error().message()));
        watcher->deleteLater();
    });
}

void RemoteController::report(LogLevel level, const QString& text)
{
    emit logMessage(QDateTime::currentDateTime(), level, QString(), text);
}

// Accepted profile changes are applied to the cache at once, so the pages react immediately; the service
// confirms with ProfilesChanged.
void RemoteController::addProfile(const SyncProfile& p)
{
    if (!call(str("AddProfile"), {Wire::toBytes(p.toJson())}))
        return;
    m_profiles.append(p);
    emit profilesChanged();
}

void RemoteController::updateProfile(const SyncProfile& p)
{
    if (!call(str("UpdateProfile"), {Wire::toBytes(p.toJson())}))
        return;
    for (SyncProfile& existing : m_profiles)
        if (existing.id == p.id)
            existing = p;
    emit profilesChanged();
}

void RemoteController::removeProfile(const QUuid& id)
{
    if (!call(str("RemoveProfile"), {id.toString()}))
        return;
    m_profiles.removeIf([&](const SyncProfile& p) { return p.id == id; });
    emit profilesChanged();
}

QUuid RemoteController::duplicateProfile(const QUuid& id)
{
    call(str("DuplicateProfile"), {id.toString()});
    return {};
}

void RemoteController::setProfileEnabled(const QUuid& id, bool enabled)
{
    if (call(str("SetProfileEnabled"), {id.toString(), enabled}))
        for (SyncProfile& p : m_profiles)
            if (p.id == id)
                p.enabled = enabled;
    emit profilesChanged(); // on refusal this puts the check box back
}

void RemoteController::syncNow(const QUuid& id) { call(str("SyncNow"), {id.toString()}); }
void RemoteController::syncNowForced(const QUuid& id) { call(str("SyncNowForced"), {id.toString()}); }
void RemoteController::syncAll() { call(str("SyncAll")); }
void RemoteController::preview(const QUuid& id) { call(str("Preview"), {id.toString()}); }
void RemoteController::cancelCurrent() { call(str("Cancel")); }
void RemoteController::setTransferPaused(bool paused) { call(str("SetTransferPaused"), {paused}); }

void RemoteController::setAutomationPaused(bool paused)
{
    if (paused == m_automationPaused)
        return;
    if (!call(str("SetAutomationPaused"), {paused})) {
        emit automationChanged(m_automationPaused); // put the toggles back
        return;
    }
    m_automationPaused = paused;
    emit automationChanged(paused);
    emit stateChanged();
}

void RemoteController::answerConflict(SyncWorker::ConflictAnswer answer, bool applyToAll)
{
    call(str("AnswerConflict"), {static_cast<int>(answer), applyToAll});
}

void RemoteController::setLanguage(const QString& code)
{
    if (m_attached) // a freshly started service reads the setting itself
        send(str("SetLanguage"), {code});
}

void RemoteController::stopService()
{
    m_stopped = true;
    // Blocking on purpose: the window usually quits right after this, so the request must be out first.
    m_bus.call(QDBusMessage::createMethodCall(m_service, str(Wire::kPath), str(Wire::kInterface), str("Quit")),
               QDBus::Block, 3000);
}
