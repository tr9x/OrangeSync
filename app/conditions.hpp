// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include "profile.hpp"

#include <QObject>
#include <QString>

class QProcess;

// State of the machine that automatic runs depend on: the active Wi-Fi network, a metered connection and
// the battery. The snapshot is refreshed asynchronously (nmcli runs as a subprocess), so the GUI never waits.
class ConditionMonitor : public QObject
{
    Q_OBJECT
public:
    struct Snapshot
    {
        bool known = false;        // false until the first refresh finished
        QString ssid;              // empty = not on Wi-Fi (wired or offline)
        bool metered = false;
        bool hasBattery = false;
        bool onBattery = false;    // a battery exists and no mains supply is online
        int batteryPercent = 100;
    };

    // `powerSupplyRoot` and `nmcliProgram` can be replaced for tests.
    explicit ConditionMonitor(QObject* parent = nullptr,
                              const QString& powerSupplyRoot = QStringLiteral("/sys/class/power_supply"),
                              const QString& nmcliProgram = QStringLiteral("nmcli"));

    ~ConditionMonitor() override;

    void refresh();
    const Snapshot& snapshot() const { return m_snap; }

    // Empty string = the profile may run now; otherwise a human-readable reason to postpone.
    static QString blockReason(const SyncProfile& p, const Snapshot& s);
    static bool hasConditions(const SyncProfile& p);

    // Pure helpers, exposed for tests.
    static QString parseActiveSsid(const QByteArray& nmcliOutput);
    static Snapshot readPower(const QString& powerSupplyRoot);

signals:
    void updated();

private:
    void finishRefresh(const QString& ssid);

    QString m_powerRoot;
    QString m_nmcli;
    Snapshot m_snap;
    QProcess* m_proc = nullptr;
};
