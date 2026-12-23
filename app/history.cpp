// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "history.hpp"

#include "syncengine.hpp"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

namespace History {

QString directory()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/history");
}

QString filePath(const QUuid& profileId)
{
    return directory() + QLatin1Char('/') + profileId.toString(QUuid::WithoutBraces) + QStringLiteral(".jsonl");
}

static HistoryEntry fromJson(const QUuid& id, const QJsonObject& o)
{
    HistoryEntry e;
    e.profileId = id;
    e.profileName = o.value(QStringLiteral("name")).toString();
    e.time = QDateTime::fromString(o.value(QStringLiteral("time")).toString(), Qt::ISODate);
    e.ok = o.value(QStringLiteral("ok")).toBool();
    e.cancelled = o.value(QStringLiteral("cancelled")).toBool();
    e.copied = o.value(QStringLiteral("copied")).toInt();
    e.updated = o.value(QStringLiteral("updated")).toInt();
    e.deleted = o.value(QStringLiteral("deleted")).toInt();
    e.skipped = o.value(QStringLiteral("skipped")).toInt();
    e.errors = o.value(QStringLiteral("errors")).toInt();
    e.bytes = static_cast<qint64>(o.value(QStringLiteral("bytes")).toDouble());
    e.durationMs = static_cast<qint64>(o.value(QStringLiteral("durationMs")).toDouble());
    e.message = o.value(QStringLiteral("message")).toString();
    return e;
}

QList<HistoryEntry> load(const QUuid& profileId)
{
    QList<HistoryEntry> out;
    QFile f(filePath(profileId));
    if (!f.open(QIODevice::ReadOnly))
        return out;
    while (!f.atEnd()) {
        const QByteArray line = f.readLine().trimmed();
        if (line.isEmpty())
            continue;
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(line, &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject())
            continue;
        const HistoryEntry e = fromJson(profileId, doc.object());
        if (e.time.isValid())
            out.append(e);
    }
    return out;
}

static QJsonObject toJson(const HistoryEntry& e)
{
    QJsonObject o;
    o.insert(QStringLiteral("time"), e.time.toString(Qt::ISODate));
    o.insert(QStringLiteral("name"), e.profileName);
    o.insert(QStringLiteral("ok"), e.ok);
    o.insert(QStringLiteral("cancelled"), e.cancelled);
    o.insert(QStringLiteral("copied"), e.copied);
    o.insert(QStringLiteral("updated"), e.updated);
    o.insert(QStringLiteral("deleted"), e.deleted);
    o.insert(QStringLiteral("skipped"), e.skipped);
    o.insert(QStringLiteral("errors"), e.errors);
    o.insert(QStringLiteral("bytes"), static_cast<double>(e.bytes));
    o.insert(QStringLiteral("durationMs"), static_cast<double>(e.durationMs));
    o.insert(QStringLiteral("message"), e.message.left(500));
    return o;
}

void append(const QUuid& profileId, const QString& profileName, const SyncResult& r, int keep, const QDateTime& when)
{
    if (!QDir().mkpath(directory()))
        return;
    HistoryEntry e;
    e.profileId = profileId;
    e.profileName = profileName;
    e.time = when;
    e.ok = r.ok;
    e.cancelled = r.cancelled;
    e.copied = r.copied;
    e.updated = r.updated;
    e.deleted = r.deleted;
    e.skipped = r.skipped;
    e.errors = r.errors;
    e.bytes = r.bytes;
    e.durationMs = r.durationMs;
    e.message = r.message;

    QFile f(filePath(profileId));
    if (f.open(QIODevice::Append)) {
        f.write(QJsonDocument(toJson(e)).toJson(QJsonDocument::Compact));
        f.write("\n");
        f.close();
    }

    // Trim only when the file has clearly outgrown the limit, so most appends stay cheap.
    if (f.size() > 64 * 1024) {
        const QList<HistoryEntry> all = load(profileId);
        if (all.size() > keep + 50) {
            QSaveFile out(filePath(profileId));
            if (out.open(QIODevice::WriteOnly)) {
                for (qsizetype i = all.size() - keep; i < all.size(); ++i) {
                    out.write(QJsonDocument(toJson(all[i])).toJson(QJsonDocument::Compact));
                    out.write("\n");
                }
                out.commit();
            }
        }
    }
}

void remove(const QUuid& profileId)
{
    QFile::remove(filePath(profileId));
}

QList<HistoryDay> perDay(const QList<HistoryEntry>& entries, int days, const QDate& today)
{
    QList<HistoryDay> out;
    days = qMax(1, days);
    for (int i = days - 1; i >= 0; --i) {
        HistoryDay d;
        d.day = today.addDays(-i);
        out.append(d);
    }
    for (const HistoryEntry& e : entries) {
        const qint64 idx = e.time.date().daysTo(today);
        if (idx < 0 || idx >= days)
            continue;
        HistoryDay& d = out[days - 1 - static_cast<int>(idx)];
        d.bytes += e.bytes;
        ++d.runs;
        if (!e.ok && !e.cancelled)
            ++d.failedRuns;
    }
    return out;
}

} // namespace History
