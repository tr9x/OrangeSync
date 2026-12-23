// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "conditions.hpp"
#include "i18n.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QEventLoop>
#include <QTemporaryDir>
#include <QTimer>
#include <iostream>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::cout << "FAIL line " << __LINE__ << ": " #c << std::endl; ++fails; } } while (0)

// Waits until the monitor reports an update (or the timeout expires); returns true on update.
static bool waitUpdated(ConditionMonitor& m, int ms)
{
    QEventLoop loop;
    bool got = false;
    QObject::connect(&m, &ConditionMonitor::updated, &loop, [&] { got = true; loop.quit(); });
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
    return got;
}

static void put(const QString& path, const QByteArray& data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    f.open(QIODevice::WriteOnly);
    f.write(data);
}

static void supply(const QString& root, const QString& name, const QByteArray& type, const QByteArray& key, const QByteArray& value,
                   const QByteArray& scope = {})
{
    put(root + "/" + name + "/type", type + "\n");
    put(root + "/" + name + "/" + key, value + "\n");
    if (!scope.isEmpty())
        put(root + "/" + name + "/scope", scope + "\n");
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName("conditionstest");
    I18n::instance().setLanguage(I18n::Lang::EN);

    // ---- nmcli parsing
    CHECK(ConditionMonitor::parseActiveSsid("no:Other\nyes:HomeNet\nno:Third\n") == "HomeNet");
    CHECK(ConditionMonitor::parseActiveSsid("no:A\nno:B\n").isEmpty());
    CHECK(ConditionMonitor::parseActiveSsid("yes:My\\:Net\\\\x\n") == "My:Net\\x");
    CHECK(ConditionMonitor::parseActiveSsid("").isEmpty());

    // ---- power supply parsing
    {
        QTemporaryDir td;
        supply(td.path(), "BAT0", "Battery", "capacity", "42");
        supply(td.path(), "AC", "Mains", "online", "0");
        supply(td.path(), "hid-mouse", "Battery", "capacity", "5", "Device"); // peripheral: ignored
        auto s = ConditionMonitor::readPower(td.path());
        CHECK(s.hasBattery && s.onBattery && s.batteryPercent == 42);
        put(td.path() + "/AC/online", "1\n");
        s = ConditionMonitor::readPower(td.path());
        CHECK(s.hasBattery && !s.onBattery && s.batteryPercent == 42);
        QTemporaryDir desktop; // no battery at all
        supply(desktop.path(), "AC", "Mains", "online", "1");
        s = ConditionMonitor::readPower(desktop.path());
        CHECK(!s.hasBattery && !s.onBattery);
        QTemporaryDir empty;
        s = ConditionMonitor::readPower(empty.path());
        CHECK(!s.hasBattery && !s.onBattery && s.known);
    }

    // ---- decision logic
    {
        SyncProfile p;
        ConditionMonitor::Snapshot s;
        CHECK(ConditionMonitor::blockReason(p, s).isEmpty()); // no conditions -> never blocks, even when unknown
        p.allowedSsids = {"Home", "Office"};
        CHECK(!ConditionMonitor::blockReason(p, s).isEmpty()); // unknown state
        s.known = true;
        s.ssid = "Home";
        CHECK(ConditionMonitor::blockReason(p, s).isEmpty());
        s.ssid = "CoffeeShop";
        CHECK(ConditionMonitor::blockReason(p, s).contains("CoffeeShop"));
        s.ssid.clear(); // wired
        CHECK(ConditionMonitor::blockReason(p, s).isEmpty());
        p = SyncProfile();
        p.skipOnMetered = true;
        s.metered = true;
        CHECK(!ConditionMonitor::blockReason(p, s).isEmpty());
        s.metered = false;
        CHECK(ConditionMonitor::blockReason(p, s).isEmpty());
        p = SyncProfile();
        p.pauseOnBattery = true;
        s.hasBattery = true;
        s.onBattery = true;
        CHECK(!ConditionMonitor::blockReason(p, s).isEmpty());
        s.onBattery = false;
        CHECK(ConditionMonitor::blockReason(p, s).isEmpty());
        p = SyncProfile();
        p.minBatteryPercent = 30;
        s.onBattery = true;
        s.batteryPercent = 20;
        CHECK(ConditionMonitor::blockReason(p, s).contains("20"));
        s.batteryPercent = 50;
        CHECK(ConditionMonitor::blockReason(p, s).isEmpty());
        s.onBattery = false;
        s.batteryPercent = 5; // on mains power a low battery does not matter
        CHECK(ConditionMonitor::blockReason(p, s).isEmpty());
    }

    // ---- bandwidth window
    {
        SyncProfile p;
        p.bandwidthMBps = 10.0;
        CHECK(p.effectiveBandwidth(QTime(12, 0)) == 10.0); // disabled
        p.bwScheduleEnabled = true;
        p.bwFrom = QTime(8, 0);
        p.bwTo = QTime(22, 0);
        p.bwScheduledMBps = 1.5;
        CHECK(p.effectiveBandwidth(QTime(8, 0)) == 1.5);
        CHECK(p.effectiveBandwidth(QTime(21, 59)) == 1.5);
        CHECK(p.effectiveBandwidth(QTime(22, 0)) == 10.0);
        CHECK(p.effectiveBandwidth(QTime(3, 0)) == 10.0);
        p.bwFrom = QTime(22, 0); // crossing midnight
        p.bwTo = QTime(6, 0);
        p.bwScheduledMBps = 0.0;
        CHECK(p.effectiveBandwidth(QTime(23, 30)) == 0.0);
        CHECK(p.effectiveBandwidth(QTime(5, 59)) == 0.0);
        CHECK(p.effectiveBandwidth(QTime(12, 0)) == 10.0);
        // JSON round trip
        const SyncProfile q = SyncProfile::fromJson(p.toJson());
        CHECK(q.bwScheduleEnabled && q.bwFrom == QTime(22, 0) && q.bwTo == QTime(6, 0) && q.bwScheduledMBps == 0.0);
        SyncProfile c;
        c.allowedSsids = {"A", "B C"};
        c.skipOnMetered = true;
        c.pauseOnBattery = true;
        c.minBatteryPercent = 25;
        const SyncProfile c2 = SyncProfile::fromJson(c.toJson());
        CHECK(c2.allowedSsids == c.allowedSsids && c2.skipOnMetered && c2.pauseOnBattery && c2.minBatteryPercent == 25);
        const SyncProfile old = SyncProfile::fromJson(QJsonObject{}); // profile from an older version
        CHECK(old.allowedSsids.isEmpty() && !old.skipOnMetered && !old.bwScheduleEnabled);
    }

    // ---- .syncignore
    {
        QTemporaryDir td;
        SyncProfile p;
        p.localPath = td.path();
        p.ignore = {"*.tmp"};
        CHECK(p.effectiveIgnore() == QStringList{"*.tmp"});
        put(td.path() + "/.syncignore", "# comment\n\n  build/  \n*.log\r\n");
        const QStringList e = p.effectiveIgnore();
        CHECK(e.contains("*.tmp") && e.contains("build/") && e.contains("*.log") && e.size() == 3);
    }

    // ---- full refresh with a fake nmcli and a fake sysfs
    {
        QTemporaryDir td;
        supply(td.path() + "/ps", "BAT0", "Battery", "capacity", "77");
        supply(td.path() + "/ps", "AC", "Mains", "online", "0");
        const QString fake = td.path() + "/nmcli";
        put(fake, "#!/bin/sh\necho 'no:Other'\necho 'yes:Lab\\:5G'\n");
        QFile::setPermissions(fake, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        ConditionMonitor m(nullptr, td.path() + "/ps", fake);
        CHECK(!m.snapshot().known);
        m.refresh();
        m.refresh(); // second call while running is ignored
        CHECK(waitUpdated(m, 5000));
        CHECK(m.snapshot().known && m.snapshot().ssid == "Lab:5G" && m.snapshot().onBattery && m.snapshot().batteryPercent == 77);
        // missing nmcli -> known, no SSID, no crash
        ConditionMonitor m2(nullptr, td.path() + "/ps", td.path() + "/does-not-exist");
        m2.refresh();
        CHECK(waitUpdated(m2, 5000));
        CHECK(m2.snapshot().known && m2.snapshot().ssid.isEmpty());
    }

    std::cout << (fails ? "FAILED" : "ALL CONDITION TESTS PASSED") << " (" << fails << " failures)" << std::endl;
    return fails ? 1 : 0;
}
