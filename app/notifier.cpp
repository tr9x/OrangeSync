// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "notifier.hpp"

#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QVariantMap>

namespace {
const QString kPath = QStringLiteral("/org/freedesktop/Notifications");
const QString kInterface = QStringLiteral("org.freedesktop.Notifications");
} // namespace

Notifier::Notifier(QObject* parent, const QDBusConnection& bus, const QString& service)
    : QObject(parent)
    , m_bus(bus)
    , m_service(service)
{
    if (!m_bus.isConnected())
        return;
    // QtDBus offers no pointer-to-member overload for bus signals; SLOT() is the only API here.
    m_bus.connect(m_service, kPath, kInterface, QStringLiteral("ActionInvoked"), this,
                  SLOT(onActionInvoked(uint,QString)));
    m_bus.connect(m_service, kPath, kInterface, QStringLiteral("ActivationToken"), this,
                  SLOT(onActivationToken(uint,QString)));
    m_bus.connect(m_service, kPath, kInterface, QStringLiteral("NotificationClosed"), this,
                  SLOT(onClosed(uint,uint)));
}

bool Notifier::send(const QString& title, const QString& body, bool isError, const QStringList& actions)
{
    if (!m_bus.isConnected() || !m_bus.interface() || !m_bus.interface()->isServiceRegistered(m_service).value())
        return false;

    QVariantMap hints;
    hints.insert(QStringLiteral("desktop-entry"), QStringLiteral("orangesync"));
    hints.insert(QStringLiteral("urgency"), QVariant::fromValue(static_cast<uchar>(isError ? 2 : 1)));
    hints.insert(QStringLiteral("category"),
                 isError ? QStringLiteral("transfer.error") : QStringLiteral("transfer.complete"));

    QDBusMessage msg = QDBusMessage::createMethodCall(m_service, kPath, kInterface, QStringLiteral("Notify"));
    // The body may contain markup on servers that support it, so file names are escaped.
    msg << QStringLiteral("OrangeSync") << (isError ? 0u : m_statusId) << QStringLiteral("orangesync") << title
        << body.toHtmlEscaped() << actions << hints << (isError ? 0 : 8000);

    auto* watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(msg, 5000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, isError](QDBusPendingCallWatcher* w) {
        const QDBusPendingReply<uint> reply = *w;
        w->deleteLater();
        if (reply.isError())
            return;
        const uint id = reply.value();
        if (!m_ids.contains(id))
            m_ids.append(id);
        if (!isError)
            m_statusId = id;
    });
    return true;
}

void Notifier::onActionInvoked(uint id, const QString& key)
{
    // The signal is broadcast to every application; react only to our own notifications.
    if (m_ids.contains(id))
        emit actionInvoked(key);
}

void Notifier::onActivationToken(uint id, const QString& token)
{
    // Sent just before ActionInvoked; Qt's Wayland platform picks it up on the next requestActivate().
    if (m_ids.contains(id))
        qputenv("XDG_ACTIVATION_TOKEN", token.toUtf8());
}

void Notifier::onClosed(uint id, uint)
{
    m_ids.removeAll(id);
    if (m_statusId == id)
        m_statusId = 0;
}
