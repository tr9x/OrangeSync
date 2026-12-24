// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "syncmanager.hpp"

#include "conditions.hpp"
#include "credentials.hpp"
#include "giomount.hpp"
#include "smburl.hpp"
#include "history.hpp"
#include "i18n.hpp"
#include "ignorematcher.hpp"
#include "netutil.hpp"

#include <QDir>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QThread>
#include <QtConcurrent>

namespace {

constexpr int kProbeTimeoutMs = 2500;

// Reachability is tracked per "host:port" because an SMB share (445) and an SSH server (22) on the same
// machine can be in different states.
QString hostKey(const SyncProfile& p)
{
    const QString host = p.effectiveHost();
    return host.isEmpty() ? QString() : host + QLatin1Char(':') + QString::number(p.probePort());
}

QStringList collectDirs(const QString& root, const QStringList& patterns)
{
    QStringList out;
    const IgnoreMatcher ig(patterns);
    QStringList stack{QString()};
    while (!stack.isEmpty() && out.size() < 60000) {
        const QString rel = stack.takeLast();
        const QString abs = rel.isEmpty() ? root : root + QLatin1Char('/') + rel;
        out << abs;
        const QFileInfoList subs = QDir(abs).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden | QDir::NoSymLinks);
        for (const QFileInfo& fi : subs) {
            if (fi.fileName() == QLatin1String(".orangesync-trash"))
                continue;
            const QString child = rel.isEmpty() ? fi.fileName() : rel + QLatin1Char('/') + fi.fileName();
            if (!ig.matches(child, true))
                stack << child;
        }
    }
    return out;
}

} // namespace

SyncManager::SyncManager(QObject* parent)
    : SyncController(parent)
{
    m_thread = new QThread(this);
    m_worker = new SyncWorker; // no parent: lives in the worker thread
    m_worker->moveToThread(m_thread);
    connect(m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    connect(m_worker, &SyncWorker::log, this, &SyncManager::onWorkerLog);
    connect(m_worker, &SyncWorker::planReady, this, &SyncManager::planReady);
    connect(m_worker, &SyncWorker::progress, this, &SyncManager::progress);
    connect(m_worker, &SyncWorker::askConflict, this, &SyncManager::conflictAsked);
    connect(m_worker, &SyncWorker::finished, this, &SyncManager::onWorkerFinished);
    m_thread->start();

    m_cond = new ConditionMonitor(this);
    connect(m_cond, &ConditionMonitor::updated, this, &SyncManager::releaseDeferred);
    m_cond->refresh();

    m_tick = new QTimer(this);
    m_tick->setInterval(15000);
    connect(m_tick, &QTimer::timeout, this, &SyncManager::onTick);
    m_tick->start();

    QSettings s;
    m_automationPaused = s.value(QStringLiteral("automationPaused"), false).toBool();
}

SyncManager::~SyncManager()
{
    m_queue.clear();
    if (m_worker)
        m_worker->requestCancel();
    m_thread->quit();
    m_thread->wait(8000);
}

void SyncManager::load()
{
    m_profiles.clear();
    QFile f(configDir() + QStringLiteral("/profiles.json"));
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonArray arr = QJsonDocument::fromJson(f.readAll()).object().value(QStringLiteral("profiles")).toArray();
        for (const QJsonValue& v : arr)
            m_profiles.append(SyncProfile::fromJson(v.toObject()));
    }
    syncWatchers();
    emit profilesChanged();
    QTimer::singleShot(1500, this, &SyncManager::onTick);
}

void SyncManager::save()
{
    QJsonArray arr;
    for (const SyncProfile& p : std::as_const(m_profiles))
        arr.append(p.toJson());
    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("profiles"), arr);
    QSaveFile f(configDir() + QStringLiteral("/profiles.json"));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
        f.commit();
    }
}

SyncProfile* SyncManager::findMutable(const QUuid& id)
{
    for (SyncProfile& p : m_profiles)
        if (p.id == id)
            return &p;
    return nullptr;
}

void SyncManager::addProfile(const SyncProfile& p)
{
    m_profiles.append(p);
    save();
    syncWatchers();
    emit profilesChanged();
    logEvent(LogLevel::Info, p.id, T("Profile created"));
}

void SyncManager::updateProfile(const SyncProfile& p)
{
    SyncProfile* cur = findMutable(p.id);
    if (!cur)
        return;
    SyncProfile updated = p;
    updated.lastSync = cur->lastSync;
    updated.lastFiles = cur->lastFiles;
    updated.lastBytes = cur->lastBytes;
    *cur = updated;
    removeWatch(p.id);
    m_lastError.remove(p.id);
    save();
    syncWatchers();
    emit profilesChanged();
    logEvent(LogLevel::Info, p.id, T("Profile updated"));
}

void SyncManager::removeProfile(const QUuid& id)
{
    for (qsizetype i = 0; i < m_profiles.size(); ++i) {
        if (m_profiles.at(i).id == id) {
            const QString name = m_profiles.at(i).name;
            m_profiles.removeAt(i);
            m_pending.remove(id);
            m_lastError.remove(id);
            m_guardNotified.remove(id);
            m_queue.removeIf([&](const Job& j) { return j.id == id; });
            removeWatch(id);
            QFile::remove(snapshotFilePath(id));
            Credentials::instance().deletePassword(id);
            History::remove(id);
            save();
            emit profilesChanged();
            emit logMessage(QDateTime::currentDateTime(), LogLevel::Info, name, T("Profile deleted"));
            return;
        }
    }
}

QUuid SyncManager::duplicateProfile(const QUuid& id)
{
    const SyncProfile* src = find(id);
    if (!src)
        return {};
    SyncProfile copy = *src;
    copy.id = QUuid::createUuid();
    copy.name = T("%1 (copy)").arg(src->name);
    copy.lastSync = QDateTime();
    copy.lastFiles = 0;
    copy.lastBytes = 0;
    addProfile(copy);
    if (!copy.username.isEmpty()) {
        const QUuid newId = copy.id;
        Credentials::instance().readPassword(id, [newId](bool ok, const QString& password) {
            if (ok)
                Credentials::instance().storePassword(newId, password);
        });
    }
    return copy.id;
}

void SyncManager::setProfileEnabled(const QUuid& id, bool enabled)
{
    SyncProfile* p = findMutable(id);
    if (!p || p->enabled == enabled)
        return;
    p->enabled = enabled;
    if (!enabled) {
        m_pending.remove(id);
        m_queue.removeIf([&](const Job& j) { return j.id == id && !j.dry; });
    }
    save();
    syncWatchers();
    emit statusChanged(id);
    emit profilesChanged();
    logEvent(LogLevel::Info, id, enabled ? T("Profile enabled") : T("Profile disabled"));
}

void SyncManager::logEvent(LogLevel level, const QUuid& id, const QString& text)
{
    const SyncProfile* p = find(id);
    emit logMessage(QDateTime::currentDateTime(), level, p ? p->name : QString(), text);
}

void SyncManager::onWorkerLog(const QUuid& id, LogLevel level, const QString& text)
{
    logEvent(level, id, text);
}

// ------------------------------------------------------------------ job control

bool SyncManager::enqueue(const QUuid& id, bool dry, bool interactive, bool forceDeletes)
{
    if (!find(id))
        return false;
    if (m_running && m_current.id == id && m_current.dry == dry)
        return false;
    if (!dry && !interactive) {
        // Automatic runs wait for their conditions (Wi-Fi network, metered link, battery); manual runs never do.
        const SyncProfile* p = find(id);
        const QString why = ConditionMonitor::blockReason(*p, m_cond->snapshot());
        if (!why.isEmpty()) {
            m_deferred.insert(id);
            if (m_cond->snapshot().known && m_deferReason.value(id) != why) {
                m_deferReason.insert(id, why);
                logEvent(LogLevel::Info, id, T("Postponed: %1").arg(why));
            }
            return false;
        }
        if (m_deferReason.contains(id))
            logEvent(LogLevel::Info, id, T("Conditions are met again - starting the postponed run"));
        m_deferred.remove(id);
        m_deferReason.remove(id);
    }
    for (Job& j : m_queue) {
        if (j.id == id && j.dry == dry) {
            if (forceDeletes)
                j.forceDeletes = true; // upgrade the already queued job
            return false;
        }
    }
    Job job;
    job.id = id;
    job.dry = dry;
    job.interactive = interactive;
    job.forceDeletes = forceDeletes;
    m_queue.append(job);
    emit statusChanged(id);
    QTimer::singleShot(0, this, &SyncManager::startNext);
    return true;
}

void SyncManager::syncNow(const QUuid& id)
{
    const SyncProfile* p = find(id);
    if (!p)
        return;
    if (!p->enabled) {
        logEvent(LogLevel::Warning, id, T("Profile is disabled - enable it first"));
        return;
    }
    enqueue(id, false, true);
}

void SyncManager::syncNowForced(const QUuid& id)
{
    const SyncProfile* p = find(id);
    if (!p || !p->enabled)
        return;
    enqueue(id, false, true, true);
}

void SyncManager::syncAll()
{
    for (const SyncProfile& p : std::as_const(m_profiles))
        if (p.enabled)
            enqueue(p.id, false, true);
}

void SyncManager::preview(const QUuid& id)
{
    enqueue(id, true, true);
}

void SyncManager::cancelCurrent()
{
    m_queue.clear();
    if (m_running)
        m_worker->requestCancel();
    emit stateChanged();
}

void SyncManager::setTransferPaused(bool paused)
{
    if (!m_running)
        return;
    m_transferPaused = paused;
    m_worker->setPaused(paused);
    emit statusChanged(m_current.id);
    emit stateChanged();
    logEvent(LogLevel::Info, m_current.id, paused ? T("Transfer paused") : T("Transfer resumed"));
}

void SyncManager::setAutomationPaused(bool paused)
{
    if (m_automationPaused == paused)
        return;
    m_automationPaused = paused;
    QSettings().setValue(QStringLiteral("automationPaused"), paused);
    emit automationChanged(paused);
    emit stateChanged();
    logEvent(LogLevel::Info, QUuid(), paused ? T("Automation paused") : T("Automation resumed"));
}

void SyncManager::answerConflict(SyncWorker::ConflictAnswer answer, bool applyToAll)
{
    m_worker->answerConflict(answer, applyToAll);
}

SyncManager::State SyncManager::state() const
{
    if (!m_running)
        return State::Idle;
    if (m_transferPaused)
        return State::Paused;
    return m_current.dry ? State::Scanning : State::Syncing;
}

ProfileStatus SyncManager::statusOf(const QUuid& id) const
{
    const SyncProfile* p = find(id);
    if (!p)
        return ProfileStatus::Ready;
    if (!p->enabled)
        return ProfileStatus::Disabled;
    if (m_running && m_current.id == id) {
        if (m_transferPaused)
            return ProfileStatus::Paused;
        return m_current.dry ? ProfileStatus::Scanning : ProfileStatus::Syncing;
    }
    for (const Job& j : m_queue)
        if (j.id == id)
            return ProfileStatus::Queued;
    if (m_lastError.contains(id))
        return ProfileStatus::Error;
    const QString key = hostKey(*p);
    if (m_pending.contains(id))
        return ProfileStatus::Offline;
    if (!key.isEmpty() && m_hostOnline.contains(key))
        return m_hostOnline.value(key) ? ProfileStatus::Online : ProfileStatus::Offline;
    return ProfileStatus::Ready;
}

void SyncManager::startNext()
{
    if (m_running || m_queue.isEmpty())
        return;
    m_current = m_queue.takeFirst();
    const SyncProfile* p = find(m_current.id);
    if (!p) {
        startNext();
        return;
    }
    m_running = true;
    m_transferPaused = false;
    emit statusChanged(m_current.id);
    emit stateChanged();

    const Job job = m_current;
    if (p->backend == Backend::Mount && p->remoteIsSmbUrl()) {
        const auto url = SmbUrl::parse(p->remotePath);
        if (url && url->share.isEmpty()) {
            settleUnavailable(job, T("The address %1 does not name a folder on the server - open the profile and "
                                     "choose it with \"Browse...\".").arg(p->remotePath));
            return;
        }
    }
    const QString host = p->effectiveHost();
    if (host.isEmpty()) {
        launch(job);
        return;
    }
    const quint16 port = p->probePort();
    const bool ssh = p->backend == Backend::RsyncSsh;
    const QString key = hostKey(*p);
    NetUtil::probeTcp(this, host, port, kProbeTimeoutMs, [this, job, host, port, ssh, key](bool ok) {
        setHostOnline(key, ok);
        if (!m_running || m_current.id != job.id || m_current.dry != job.dry)
            return;
        if (ok)
            launch(job);
        else
            handleUnavailable(job, (ssh ? T("Host %1 is not reachable (SSH port %2)") : T("Host %1 is not reachable (SMB port %2)"))
                                       .arg(host)
                                       .arg(port));
    });
}

void SyncManager::launch(const Job& job)
{
    const SyncProfile* p = find(job.id);
    if (!p) {
        m_running = false;
        emit stateChanged();
        startNext();
        return;
    }
    // Connect first: looking for a folder on a share that is not mounted yet would make the file system
    // remember "does not exist" for a moment, and the run right after connecting would fail.
    if (p->backend == Backend::Mount && p->remoteIsSmbUrl() && !job.retriedMount) {
        const auto url = SmbUrl::parse(p->remotePath);
        if (url && url->mountDir().isEmpty()) {
            handleUnavailable(job, T("Remote folder is not available: %1").arg(p->remotePath));
            return;
        }
    }
    m_worker->setPaused(false);
    SyncWorker* w = m_worker;
    SyncProfile copy = *p;
    copy.bandwidthMBps = p->effectiveBandwidth(QTime::currentTime());
    const bool dry = job.dry;
    const bool interactive = job.interactive;
    const bool force = job.forceDeletes;
    QMetaObject::invokeMethod(w, [w, copy, dry, interactive, force] { w->execute(copy, dry, interactive, force); },
                              Qt::QueuedConnection);
}

void SyncManager::onWorkerFinished(const SyncResult& res)
{
    const Job job = m_current;
    if (res.remoteUnavailable) {
        handleUnavailable(job, res.message);
        return;
    }
    SyncProfile* p = findMutable(res.id);
    if (p && !res.cancelled) {
        if (res.ok) {
            m_lastError.remove(res.id);
            if (!res.dryRun)
                m_guardNotified.remove(res.id);
            if (!res.dryRun) {
                p->lastSync = QDateTime::currentDateTime();
                p->lastFiles = res.copied + res.updated + res.deleted;
                p->lastBytes = res.bytes;
                m_pending.remove(res.id);
                m_offlineLogged.remove(res.id);
                m_backoffSec.remove(res.id);
                m_retryAt.remove(res.id);
                save();
            }
        } else {
            m_lastError.insert(res.id, res.message);
        }
    }

    if (!res.dryRun && p && !res.remoteUnavailable)
        History::append(p->id, p->name, res);

    if (!res.dryRun && p) {
        const qint64 files = res.copied + res.updated + res.deleted;
        if (!res.ok && !res.cancelled) {
            if (!res.guardTripped) {
                emit notifyRequested(T("Synchronization failed: %1").arg(p->name), res.message, true);
            } else if (!m_guardNotified.contains(res.id)) {
                m_guardNotified.insert(res.id); // tell the user once, not on every scheduled run
                emit notifyRequested(T("Mass deletion blocked: %1").arg(p->name), res.message, true);
            }
        } else if (res.ok && (files >= 25 || res.bytes >= 100LL * 1024 * 1024)) {
            emit notifyRequested(T("Synchronization finished: %1").arg(p->name),
                                 T("%1 files, %2").arg(files).arg(humanSize(res.bytes)), false);
        }
    }
    finalize(res, job);
}

void SyncManager::handleUnavailable(const Job& job, const QString& message)
{
    const SyncProfile* p = find(job.id);
    if (p && !job.retriedMount && p->backend == Backend::Mount && p->remoteIsSmbUrl()) {
        logEvent(LogLevel::Info, job.id, T("Trying to mount %1 with gio...").arg(p->remotePath));
        const QString url = p->remotePath.trimmed();
        const QString user = p->username.trimmed().isEmpty() && SmbUrl::parse(url) ? SmbUrl::parse(url)->user
                                                                                    : p->username.trimmed();
        const auto startMount = [this, job, url, user](const QString& password) {
            auto* mounter = new GioMounter(this);
            connect(mounter, &GioMounter::finished, this,
                    [this, job, mounter](bool ok, const QString& detail) {
                        mounter->deleteLater();
                        if (ok) {
                            Job retry = job;
                            retry.retriedMount = true;
                            m_running = false;
                            m_queue.prepend(retry);
                            emit stateChanged();
                            startNext();
                        } else {
                            settleUnavailable(job, T("Cannot connect to the share: %1").arg(detail));
                        }
                    });
            mounter->mount(url, user, password);
        };
        if (user.isEmpty()) {
            startMount(QString());
        } else {
            Credentials::instance().readPassword(job.id, [startMount](bool ok, const QString& password) {
                startMount(ok ? password : QString());
            });
        }
        return;
    }
    // Connected, yet the folder is still missing: it is not on the share.
    if (p && p->backend == Backend::Mount && p->remoteIsSmbUrl()) {
        const auto url = SmbUrl::parse(p->remotePath);
        if (url && !url->mountDir().isEmpty() && !QFileInfo(url->localPath()).isDir()) {
            settleUnavailable(job, T("The folder \"%1\" does not exist on the share \"%2\".").arg(url->subdir, url->share));
            return;
        }
    }
    settleUnavailable(job, message);
}

void SyncManager::settleUnavailable(const Job& job, const QString& message)
{
    const bool manual = job.interactive;
    SyncResult res;
    res.id = job.id;
    res.dryRun = job.dry;
    res.remoteUnavailable = true;
    res.message = message;

    if (!job.dry) {
        m_pending.insert(job.id);
        const int next = qMin(600, m_backoffSec.value(job.id, 15) * 2);
        m_backoffSec.insert(job.id, next);
        m_retryAt.insert(job.id, QDateTime::currentDateTime().addSecs(next));
    }
    if (manual || !m_offlineLogged.contains(job.id)) {
        m_offlineLogged.insert(job.id);
        logEvent(LogLevel::Warning, job.id,
                 job.dry ? message : T("%1 - will retry automatically when the remote is back").arg(message));
        const SyncProfile* p = find(job.id);
        emit notifyRequested(T("Remote unavailable"), p ? QStringLiteral("%1: %2").arg(p->name, message) : message,
                             true);
    }
    finalize(res, job);
}

void SyncManager::finalize(const SyncResult& res, const Job& job)
{
    m_running = false;
    m_transferPaused = false;

    const auto wit = m_watch.find(job.id);
    if (wit != m_watch.end() && wit->dirty) {
        wit->dirty = false;
        const SyncProfile* p = find(job.id);
        if (p && p->mode != SyncMode::TwoWay)
            wit->debounce->start(qMax(1, p->debounceSeconds) * 1000);
    }

    emit jobFinished(res);
    emit statusChanged(job.id);
    emit stateChanged();
    QTimer::singleShot(0, this, &SyncManager::startNext);
}

// ------------------------------------------------------------------ scheduler / link state

void SyncManager::releaseDeferred()
{
    if (m_automationPaused)
        return;
    const QList<QUuid> ids(m_deferred.begin(), m_deferred.end());
    for (const QUuid& id : ids) {
        const SyncProfile* p = find(id);
        if (!p || !p->enabled) {
            m_deferred.remove(id);
            m_deferReason.remove(id);
            continue;
        }
        if (ConditionMonitor::blockReason(*p, m_cond->snapshot()).isEmpty())
            enqueue(id, false, false); // clears the deferral itself
    }
}

// Applies the daily speed window to a copy that is already running.
void SyncManager::applyBandwidthWindow()
{
    if (!m_running || m_current.dry)
        return;
    const SyncProfile* p = find(m_current.id);
    if (p && p->backend == Backend::Mount && p->bwScheduleEnabled)
        m_worker->setBandwidthLimit(p->effectiveBandwidth(QTime::currentTime()));
}

void SyncManager::onTick()
{
    m_cond->refresh();
    applyBandwidthWindow();
    releaseDeferred();
    probeHosts();
    if (m_automationPaused)
        return;

    const QDateTime now = QDateTime::currentDateTime();
    for (const SyncProfile& p : std::as_const(m_profiles)) {
        if (!p.enabled)
            continue;
        if (p.schedule == ScheduleKind::Interval) {
            const QDateTime last = m_lastAutoRun.value(p.id, p.lastSync);
            if (!last.isValid() || last.secsTo(now) >= static_cast<qint64>(p.intervalMinutes) * 60) {
                m_lastAutoRun.insert(p.id, now);
                enqueue(p.id, false, false);
            }
        } else if (p.schedule == ScheduleKind::Daily) {
            const QDateTime due(now.date(), p.dailyTime);
            if (now >= due && (!p.lastSync.isValid() || p.lastSync < due) && m_lastDaily.value(p.id) != now.date()) {
                m_lastDaily.insert(p.id, now.date());
                enqueue(p.id, false, false);
            }
        }
    }
    retryPending();
}

void SyncManager::probeHosts()
{
    QHash<QString, QPair<QString, quint16>> targets; // key -> (host, port)
    for (const SyncProfile& p : std::as_const(m_profiles)) {
        if (!p.enabled)
            continue;
        const QString key = hostKey(p);
        if (!key.isEmpty())
            targets.insert(key, {p.effectiveHost(), p.probePort()});
    }
    for (auto it = targets.cbegin(); it != targets.cend(); ++it) {
        const QString key = it.key();
        if (m_probing.contains(key))
            continue;
        m_probing.insert(key);
        NetUtil::probeTcp(this, it.value().first, it.value().second, kProbeTimeoutMs, [this, key](bool ok) {
            m_probing.remove(key);
            setHostOnline(key, ok);
        });
    }
}

void SyncManager::setHostOnline(const QString& key, bool online)
{
    const bool known = m_hostOnline.contains(key);
    const bool previous = m_hostOnline.value(key, false);
    m_hostOnline.insert(key, online);
    if (known && previous == online)
        return;
    for (const SyncProfile& p : std::as_const(m_profiles)) {
        if (hostKey(p) != key)
            continue;
        emit statusChanged(p.id);
        if (online && known && !previous && m_pending.contains(p.id) && !m_automationPaused) {
            m_retryAt.remove(p.id);
            enqueue(p.id, false, false);
        }
    }
}

void SyncManager::retryPending()
{
    const QDateTime now = QDateTime::currentDateTime();
    const QList<QUuid> ids(m_pending.begin(), m_pending.end());
    for (const QUuid& id : ids) {
        const SyncProfile* p = find(id);
        if (!p || !p->enabled) {
            m_pending.remove(id);
            continue;
        }
        const QDateTime at = m_retryAt.value(id);
        if (!at.isValid() || at <= now) {
            m_retryAt.insert(id, now.addSecs(m_backoffSec.value(id, 30)));
            enqueue(id, false, false);
        }
    }
}

// ------------------------------------------------------------------ live watchers

void SyncManager::syncWatchers()
{
    for (auto it = m_watch.begin(); it != m_watch.end();) {
        const SyncProfile* p = find(it.key());
        if (!p || !p->enabled || !p->liveWatch) {
            it->fsw->deleteLater();
            it->debounce->deleteLater();
            it = m_watch.erase(it);
        } else {
            ++it;
        }
    }
    for (const SyncProfile& p : std::as_const(m_profiles)) {
        if (!p.enabled || !p.liveWatch)
            continue;
        if (!m_watch.contains(p.id))
            createWatch(p);
        else
            m_watch[p.id].debounce->setInterval(qMax(1, p.debounceSeconds) * 1000);
    }
}

void SyncManager::createWatch(const SyncProfile& p)
{
    Watch w;
    w.fsw = new QFileSystemWatcher(this);
    w.debounce = new QTimer(this);
    w.debounce->setSingleShot(true);
    w.debounce->setInterval(qMax(1, p.debounceSeconds) * 1000);
    const QUuid id = p.id;
    connect(w.fsw, &QFileSystemWatcher::directoryChanged, this, [this, id](const QString&) { onWatchEvent(id); });
    connect(w.debounce, &QTimer::timeout, this, [this, id] { onDebounce(id); });
    m_watch.insert(id, w);
    refreshWatchDirs(id);
}

void SyncManager::removeWatch(const QUuid& id)
{
    const auto it = m_watch.find(id);
    if (it == m_watch.end())
        return;
    it->fsw->deleteLater();
    it->debounce->deleteLater();
    m_watch.erase(it);
    m_watchWarned.remove(id);
}

void SyncManager::refreshWatchDirs(const QUuid& id)
{
    const SyncProfile* p = find(id);
    if (!p || !m_watch.contains(id))
        return;
    const QString root = QDir::cleanPath(p->localPath);
    const QStringList patterns = p->ignore;
    auto* fw = new QFutureWatcher<QStringList>(this);
    connect(fw, &QFutureWatcher<QStringList>::finished, this, [this, id, fw] {
        const QStringList dirs = fw->result();
        fw->deleteLater();
        const auto it = m_watch.find(id);
        if (it == m_watch.end())
            return;
        const QStringList existing = it->fsw->directories();
        const QSet<QString> have(existing.begin(), existing.end());
        QStringList fresh;
        for (const QString& d : dirs)
            if (!have.contains(d))
                fresh << d;
        if (fresh.isEmpty())
            return;
        const QStringList failed = it->fsw->addPaths(fresh);
        if (!failed.isEmpty() && !m_watchWarned.contains(id)) {
            m_watchWarned.insert(id);
            logEvent(LogLevel::Warning, id,
                     T("Could not watch %1 folders (inotify limit reached?)").arg(failed.size()));
        }
    });
    fw->setFuture(QtConcurrent::run(&collectDirs, root, patterns));
}

void SyncManager::onWatchEvent(const QUuid& id)
{
    const auto it = m_watch.find(id);
    const SyncProfile* p = find(id);
    if (it == m_watch.end() || !p)
        return;
    if (m_running && m_current.id == id && !m_current.dry) {
        // Changes caused by our own two-way pulls must not retrigger a run; source changes do.
        if (p->mode != SyncMode::TwoWay)
            it->dirty = true;
        return;
    }
    it->debounce->start(qMax(1, p->debounceSeconds) * 1000);
}

void SyncManager::onDebounce(const QUuid& id)
{
    refreshWatchDirs(id);
    if (m_automationPaused)
        return;
    const SyncProfile* p = find(id);
    if (p && p->enabled) {
        logEvent(LogLevel::Info, id, T("Changes detected in the source folder"));
        enqueue(id, false, false);
    }
}
