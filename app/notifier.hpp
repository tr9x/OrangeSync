// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include <QDBusConnection>
#include <QObject>
#include <QString>
#include <QStringList>

// Desktop notifications through org.freedesktop.Notifications (the service Plasma implements), with
// action buttons. When no notification server is reachable, send() returns false so the caller can fall
// back to the tray balloon.
class Notifier : public QObject
{
    Q_OBJECT
public:
    explicit Notifier(QObject* parent = nullptr, const QDBusConnection& bus = QDBusConnection::sessionBus(),
                      const QString& service = QStringLiteral("org.freedesktop.Notifications"));

    // `actions` alternates key and visible label: {"default", "Open", "log", "Show log"}.
    bool send(const QString& title, const QString& body, bool isError, const QStringList& actions);

signals:
    void actionInvoked(const QString& key);

private slots:
    void onActionInvoked(uint id, const QString& key);
    void onActivationToken(uint id, const QString& token);
    void onClosed(uint id, uint reason);

private:
    QDBusConnection m_bus;
    QString m_service;
    QList<uint> m_ids;        // our notifications that are still open
    uint m_statusId = 0;      // the last non-error one is replaced, so they do not pile up
};
