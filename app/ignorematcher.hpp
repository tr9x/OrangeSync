// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include <QList>
#include <QRegularExpression>
#include <QStringList>

// gitignore-like exclusion rules:
//   "name"     matches any path segment called "name" (wildcards * ? [] allowed)
//   "dir/"     matches directories only
//   "/a/b"     or "a/b" matches a path relative to the profile root
class IgnoreMatcher
{
public:
    explicit IgnoreMatcher(const QStringList& patterns);
    bool matches(const QString& relPath, bool isDir) const;

private:
    struct Rule
    {
        QRegularExpression re;
        bool dirOnly = false;
        bool hasSlash = false;
    };
    QList<Rule> m_rules;
};
