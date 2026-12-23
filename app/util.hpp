// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include <QDateTime>
#include <QLocale>
#include <QString>

enum class LogLevel { Info, Success, Skipped, Warning, Error };

inline QString humanSize(qint64 bytes)
{
    if (bytes < 1024)
        return QStringLiteral("%1 B").arg(bytes);
    static const char* const units[] = {"KB", "MB", "GB", "TB", "PB"};
    double v = static_cast<double>(bytes);
    int i = -1;
    while (v >= 1024.0 && i < 4) {
        v /= 1024.0;
        ++i;
    }
    return QStringLiteral("%1 %2").arg(v, 0, 'f', v < 10.0 ? 2 : 1).arg(QLatin1String(units[i]));
}

inline QString humanDuration(qint64 secs)
{
    if (secs < 0)
        return QStringLiteral("--:--");
    const qint64 h = secs / 3600;
    const qint64 m = (secs % 3600) / 60;
    const qint64 s = secs % 60;
    const QChar zero = QLatin1Char('0');
    if (h > 0)
        return QStringLiteral("%1:%2:%3").arg(h).arg(m, 2, 10, zero).arg(s, 2, 10, zero);
    return QStringLiteral("%1:%2").arg(m, 2, 10, zero).arg(s, 2, 10, zero);
}

inline QString humanDate(const QDateTime& dt)
{
    return dt.isValid() ? QLocale().toString(dt, QLocale::ShortFormat) : QStringLiteral("-");
}
