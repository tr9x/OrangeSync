// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include <QDate>
#include <QDateTime>
#include <QList>
#include <QString>
#include <QUuid>

struct SyncResult;

// One finished (non-dry) run, kept per profile as a JSON-lines file in the application data folder.
struct HistoryEntry
{
    QUuid profileId;
    QString profileName;
    QDateTime time;
    bool ok = false;
    bool cancelled = false;
    int copied = 0;
    int updated = 0;
    int deleted = 0;
    int skipped = 0;
    int errors = 0;
    qint64 bytes = 0;
    qint64 durationMs = 0;
    QString message;
};

struct HistoryDay
{
    QDate day;
    qint64 bytes = 0;
    int runs = 0;
    int failedRuns = 0;
};

namespace History {

QString directory();
QString filePath(const QUuid& profileId);

// Appends one run and trims the file to the newest `keep` entries.
void append(const QUuid& profileId, const QString& profileName, const SyncResult& result, int keep = 500,
            const QDateTime& when = QDateTime::currentDateTime());
// Oldest first. A damaged line is skipped, never fatal.
QList<HistoryEntry> load(const QUuid& profileId);
void remove(const QUuid& profileId);

// One bucket per calendar day for the `days` days ending at `today` (oldest first, empty days included).
QList<HistoryDay> perDay(const QList<HistoryEntry>& entries, int days, const QDate& today = QDate::currentDate());

} // namespace History
