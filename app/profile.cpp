// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "profile.hpp"

#include "i18n.hpp"
#include "mountinfo.hpp"
#include "smburl.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QUrl>


QStringList SyncProfile::defaultIgnore()
{
    return {QStringLiteral(".git/"),          QStringLiteral(".svn/"),
            QStringLiteral("node_modules/"),  QStringLiteral(".cache/"),
            QStringLiteral(".Trash-*/"),      QStringLiteral("*.tmp"),
            QStringLiteral("*.part"),         QStringLiteral("*.orangesync-part"),
            QStringLiteral("*~"),             QStringLiteral("Thumbs.db"),
            QStringLiteral(".DS_Store")};
}

QJsonObject SyncProfile::toJson() const
{
    QJsonObject o;
    o.insert(QStringLiteral("id"), id.toString(QUuid::WithoutBraces));
    o.insert(QStringLiteral("name"), name);
    o.insert(QStringLiteral("localPath"), localPath);
    o.insert(QStringLiteral("remotePath"), remotePath);
    o.insert(QStringLiteral("host"), host);
    o.insert(QStringLiteral("enabled"), enabled);
    o.insert(QStringLiteral("includeFolder"), includeFolder);
    o.insert(QStringLiteral("backend"), static_cast<int>(backend));
    o.insert(QStringLiteral("username"), username);
    o.insert(QStringLiteral("sshPort"), sshPort);
    o.insert(QStringLiteral("sshKeyPath"), sshKeyPath);
    o.insert(QStringLiteral("mode"), static_cast<int>(mode));
    o.insert(QStringLiteral("conflict"), static_cast<int>(conflict));
    o.insert(QStringLiteral("deleteExtraneous"), deleteExtraneous);
    o.insert(QStringLiteral("checksum"), checksum);
    o.insert(QStringLiteral("bandwidthMBps"), bandwidthMBps);
    o.insert(QStringLiteral("ignore"), QJsonArray::fromStringList(ignore));
    o.insert(QStringLiteral("useTrash"), useTrash);
    o.insert(QStringLiteral("trashRetentionDays"), trashRetentionDays);
    o.insert(QStringLiteral("deleteGuardPercent"), deleteGuardPercent);
    o.insert(QStringLiteral("smbNameCheck"), smbNameCheck);
    o.insert(QStringLiteral("minAgeSeconds"), minAgeSeconds);
    o.insert(QStringLiteral("parallelTransfers"), parallelTransfers);
    o.insert(QStringLiteral("allowedSsids"), QJsonArray::fromStringList(allowedSsids));
    o.insert(QStringLiteral("skipOnMetered"), skipOnMetered);
    o.insert(QStringLiteral("pauseOnBattery"), pauseOnBattery);
    o.insert(QStringLiteral("minBatteryPercent"), minBatteryPercent);
    o.insert(QStringLiteral("bwScheduleEnabled"), bwScheduleEnabled);
    o.insert(QStringLiteral("bwFrom"), bwFrom.toString(QStringLiteral("HH:mm")));
    o.insert(QStringLiteral("bwTo"), bwTo.toString(QStringLiteral("HH:mm")));
    o.insert(QStringLiteral("bwScheduledMBps"), bwScheduledMBps);
    o.insert(QStringLiteral("schedule"), static_cast<int>(schedule));
    o.insert(QStringLiteral("intervalMinutes"), intervalMinutes);
    o.insert(QStringLiteral("dailyTime"), dailyTime.toString(QStringLiteral("HH:mm")));
    o.insert(QStringLiteral("liveWatch"), liveWatch);
    o.insert(QStringLiteral("debounceSeconds"), debounceSeconds);
    o.insert(QStringLiteral("lastSync"), lastSync.isValid() ? lastSync.toString(Qt::ISODate) : QString());
    o.insert(QStringLiteral("lastFiles"), static_cast<double>(lastFiles));
    o.insert(QStringLiteral("lastBytes"), static_cast<double>(lastBytes));
    return o;
}

SyncProfile SyncProfile::fromJson(const QJsonObject& o)
{
    SyncProfile p;
    const QUuid parsed = QUuid::fromString(o.value(QStringLiteral("id")).toString());
    if (!parsed.isNull())
        p.id = parsed;
    p.name = o.value(QStringLiteral("name")).toString();
    p.localPath = o.value(QStringLiteral("localPath")).toString();
    p.remotePath = o.value(QStringLiteral("remotePath")).toString();
    p.host = o.value(QStringLiteral("host")).toString();
    p.enabled = o.value(QStringLiteral("enabled")).toBool(true);
    p.includeFolder = o.value(QStringLiteral("includeFolder")).toBool(false);
    p.backend = static_cast<Backend>(qBound(0, o.value(QStringLiteral("backend")).toInt(0), 1));
    p.username = o.value(QStringLiteral("username")).toString();
    p.sshPort = qBound(1, o.value(QStringLiteral("sshPort")).toInt(22), 65535);
    p.sshKeyPath = o.value(QStringLiteral("sshKeyPath")).toString();
    p.mode = static_cast<SyncMode>(qBound(0, o.value(QStringLiteral("mode")).toInt(1), 2));
    p.conflict = static_cast<ConflictPolicy>(qBound(0, o.value(QStringLiteral("conflict")).toInt(0), 3));
    p.deleteExtraneous = o.value(QStringLiteral("deleteExtraneous")).toBool(true);
    p.checksum = o.value(QStringLiteral("checksum")).toBool(false);
    p.bandwidthMBps = qMax(0.0, o.value(QStringLiteral("bandwidthMBps")).toDouble(0.0));
    if (o.contains(QStringLiteral("ignore"))) {
        p.ignore.clear();
        const QJsonArray arr = o.value(QStringLiteral("ignore")).toArray();
        for (const QJsonValue& v : arr)
            p.ignore << v.toString();
    }
    p.useTrash = o.value(QStringLiteral("useTrash")).toBool(true);
    p.trashRetentionDays = qBound(0, o.value(QStringLiteral("trashRetentionDays")).toInt(30), 3650);
    p.deleteGuardPercent = qBound(0, o.value(QStringLiteral("deleteGuardPercent")).toInt(30), 100);
    p.smbNameCheck = o.value(QStringLiteral("smbNameCheck")).toBool(true);
    p.parallelTransfers = qBound(1, o.value(QStringLiteral("parallelTransfers")).toInt(4), 16);
    p.minAgeSeconds = qBound(0, o.value(QStringLiteral("minAgeSeconds")).toInt(5), 3600);
    for (const QJsonValue& v : o.value(QStringLiteral("allowedSsids")).toArray()) {
        const QString s = v.toString().trimmed();
        if (!s.isEmpty())
            p.allowedSsids << s;
    }
    p.skipOnMetered = o.value(QStringLiteral("skipOnMetered")).toBool(false);
    p.pauseOnBattery = o.value(QStringLiteral("pauseOnBattery")).toBool(false);
    p.minBatteryPercent = qBound(0, o.value(QStringLiteral("minBatteryPercent")).toInt(0), 99);
    p.bwScheduleEnabled = o.value(QStringLiteral("bwScheduleEnabled")).toBool(false);
    {
        const QTime from = QTime::fromString(o.value(QStringLiteral("bwFrom")).toString(), QStringLiteral("HH:mm"));
        const QTime to = QTime::fromString(o.value(QStringLiteral("bwTo")).toString(), QStringLiteral("HH:mm"));
        if (from.isValid())
            p.bwFrom = from;
        if (to.isValid())
            p.bwTo = to;
    }
    p.bwScheduledMBps = qBound(0.0, o.value(QStringLiteral("bwScheduledMBps")).toDouble(1.0), 1000.0);
    p.schedule = static_cast<ScheduleKind>(qBound(0, o.value(QStringLiteral("schedule")).toInt(0), 2));
    p.intervalMinutes = qBound(1, o.value(QStringLiteral("intervalMinutes")).toInt(15), 10080);
    const QTime t = QTime::fromString(o.value(QStringLiteral("dailyTime")).toString(), QStringLiteral("HH:mm"));
    p.dailyTime = t.isValid() ? t : QTime(3, 0);
    p.liveWatch = o.value(QStringLiteral("liveWatch")).toBool(false);
    p.debounceSeconds = qBound(1, o.value(QStringLiteral("debounceSeconds")).toInt(8), 600);
    p.lastSync = QDateTime::fromString(o.value(QStringLiteral("lastSync")).toString(), Qt::ISODate);
    p.lastFiles = static_cast<qint64>(o.value(QStringLiteral("lastFiles")).toDouble());
    p.lastBytes = static_cast<qint64>(o.value(QStringLiteral("lastBytes")).toDouble());
    return p;
}

bool SyncProfile::remoteIsSmbUrl() const
{
    return remotePath.trimmed().startsWith(QLatin1String("smb://"), Qt::CaseInsensitive);
}

QString SyncProfile::targetFolderName() const
{
    // Empty for "/" - there is no folder name to add then.
    return includeFolder ? QFileInfo(QDir::cleanPath(localPath.trimmed())).fileName() : QString();
}

QString SyncProfile::resolvedRemotePath() const
{
    const QString base = remoteBaseDir();
    const QString name = targetFolderName();
    return base.isEmpty() || name.isEmpty() ? base : QDir::cleanPath(base + QLatin1Char('/') + name);
}

QString SyncProfile::remoteBaseDir() const
{
    const QString r = remotePath.trimmed();
    if (r.isEmpty())
        return {};
    if (backend == Backend::RsyncSsh)
        return QDir::cleanPath(r); // a path on the SSH server (or a local folder when no host is set)
    if (remoteIsSmbUrl()) {
        const auto url = SmbUrl::parse(r);
        return url ? url->localPath() : QString();
    }
    return QDir::cleanPath(r);
}

double SyncProfile::effectiveBandwidth(const QTime& t) const
{
    if (!bwScheduleEnabled || bwFrom == bwTo)
        return bandwidthMBps;
    const bool inside = bwFrom < bwTo ? (t >= bwFrom && t < bwTo)
                                      : (t >= bwFrom || t < bwTo); // window crossing midnight
    return inside ? bwScheduledMBps : bandwidthMBps;
}

QStringList SyncProfile::effectiveIgnore() const
{
    QStringList all = ignore;
    QFile f(QDir(localPath).filePath(QStringLiteral(".syncignore")));
    if (f.exists() && f.size() <= 256 * 1024 && f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        const QStringList lines = QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'));
        for (const QString& line : lines) {
            const QString t = line.trimmed();
            if (!t.isEmpty() && !t.startsWith(QLatin1Char('#')))
                all << t;
        }
    }
    return all;
}

QString SyncProfile::remoteDisplay() const
{
    QString path = remotePath.trimmed();
    const QString name = targetFolderName();
    if (!name.isEmpty() && !path.isEmpty())
        path += (path.endsWith(QLatin1Char('/')) ? QString() : QStringLiteral("/")) + name;
    if (backend != Backend::RsyncSsh)
        return path;
    const QString h = host.trimmed();
    if (h.isEmpty())
        return path;
    const QString u = username.trimmed();
    return (u.isEmpty() ? h : u + QLatin1Char('@') + h) + QLatin1Char(':') + path;
}

QString SyncProfile::effectiveHost() const
{
    if (!host.trimmed().isEmpty())
        return host.trimmed();
    if (backend == Backend::RsyncSsh)
        return {};
    if (remoteIsSmbUrl())
        return QUrl(remotePath.trimmed()).host();
    return queryMount(resolvedRemotePath()).host;
}

QString modeLabel(SyncMode m)
{
    switch (m) {
    case SyncMode::Mirror: return T("Mirror (one-way)");
    case SyncMode::Update: return T("Update (one-way, safe)");
    case SyncMode::TwoWay: return T("Two-way");
    }
    return {};
}

QString conflictLabel(ConflictPolicy c)
{
    switch (c) {
    case ConflictPolicy::Newer: return T("Newer file wins");
    case ConflictPolicy::Larger: return T("Larger file wins");
    case ConflictPolicy::Ask: return T("Ask me");
    case ConflictPolicy::KeepBoth: return T("Keep both (with suffix)");
    }
    return {};
}

QString intervalLabel(int minutes)
{
    if (minutes >= 60 && minutes % 60 == 0)
        return T("%1 h").arg(minutes / 60);
    return T("%1 min").arg(minutes);
}

QString scheduleSummary(const SyncProfile& p)
{
    QStringList parts;
    if (p.schedule == ScheduleKind::Interval)
        parts << T("Every %1").arg(intervalLabel(p.intervalMinutes));
    else if (p.schedule == ScheduleKind::Daily)
        parts << T("Daily at %1").arg(p.dailyTime.toString(QStringLiteral("HH:mm")));
    if (p.liveWatch)
        parts << T("Live watch (%1 s)").arg(p.debounceSeconds);
    if (parts.isEmpty())
        parts << T("Manual only");
    return parts.join(QStringLiteral(" \u2022 "));
}
