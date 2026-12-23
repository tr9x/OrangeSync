// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include <QHash>
#include <QObject>
#include <QString>

#include <atomic>

// Runtime PL/EN translator. The English text itself is the lookup key, so every
// user-visible string is written as T("English text") and translated on demand.
class I18n : public QObject
{
    Q_OBJECT
public:
    enum class Lang { PL = 0, EN = 1 };

    static I18n& instance();

    Lang language() const { return static_cast<Lang>(m_lang.load()); }
    void setLanguage(Lang lang);
    QString translate(const QString& english) const;

signals:
    void languageChanged();

private:
    explicit I18n(QObject* parent = nullptr);

    std::atomic<int> m_lang{static_cast<int>(Lang::EN)};
    QHash<QString, QString> m_pl;
};

inline QString T(const QString& english) { return I18n::instance().translate(english); }
inline QString T(const char* english) { return I18n::instance().translate(QString::fromUtf8(english)); }
