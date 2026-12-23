// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "ignorematcher.hpp"

IgnoreMatcher::IgnoreMatcher(const QStringList& patterns)
{
    for (QString p : patterns) {
        p = p.trimmed();
        if (p.isEmpty() || p.startsWith(QLatin1Char('#')))
            continue;
        Rule r;
        r.dirOnly = p.endsWith(QLatin1Char('/'));
        if (r.dirOnly)
            p.chop(1);
        bool anchored = false;
        if (p.startsWith(QLatin1Char('/'))) {
            p.remove(0, 1);
            anchored = true;
        }
        if (p.isEmpty())
            continue;
        r.hasSlash = anchored || p.contains(QLatin1Char('/'));
        r.re = QRegularExpression(QRegularExpression::wildcardToRegularExpression(p));
        if (r.re.isValid())
            m_rules.append(r);
    }
}

bool IgnoreMatcher::matches(const QString& relPath, bool isDir) const
{
    if (m_rules.isEmpty())
        return false;
    const QStringList seg = relPath.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const Rule& r : m_rules) {
        if (r.hasSlash) {
            QString acc;
            for (int i = 0; i < seg.size(); ++i) {
                if (i > 0)
                    acc += QLatin1Char('/');
                acc += seg.at(i);
                const bool last = (i == seg.size() - 1);
                if (r.dirOnly && last && !isDir)
                    break;
                if (r.re.match(acc).hasMatch())
                    return true;
            }
        } else {
            for (int i = 0; i < seg.size(); ++i) {
                const bool last = (i == seg.size() - 1);
                if (r.dirOnly && last && !isDir)
                    continue;
                if (r.re.match(seg.at(i)).hasMatch())
                    return true;
            }
        }
    }
    return false;
}
