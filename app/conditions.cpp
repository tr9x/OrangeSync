// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "conditions.hpp"

#include "i18n.hpp"

#include <QDir>
#include <QFile>
#include <QNetworkInformation>
#include <QProcess>
#include <QTimer>

namespace {
QString readSysfsText(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    return QString::fromUtf8(f.readAll()).trimmed();
}
} // namespace

ConditionMonitor::ConditionMonitor(QObject* parent, const QString& powerSupplyRoot, const QString& nmcliProgram)
    : QObject(parent)
    , m_powerRoot(powerSupplyRoot)
    , m_nmcli(nmcliProgram)
{
    // The NetworkManager backend reports metered connections; without it the connection counts as unmetered.
    if (QNetworkInformation::instance() == nullptr)
        QNetworkInformation::loadBackendByFeatures(QNetworkInformation::Feature::Metered);
}

ConditionMonitor::~ConditionMonitor()
{
    // A refresh may still be running when the program quits.
    if (m_proc) {
        m_proc->disconnect(this);
        m_proc->kill();
        m_proc->waitForFinished(500);
    }
}

bool ConditionMonitor::hasConditions(const SyncProfile& p)
{
    return !p.allowedSsids.isEmpty() || p.skipOnMetered || p.pauseOnBattery || p.minBatteryPercent > 0;
}

// nmcli -t output: "yes:MyNetwork" / "no:Other". Colons and backslashes inside the SSID are escaped with '\'.
QString ConditionMonitor::parseActiveSsid(const QByteArray& out)
{
    const QStringList lines = QString::fromUtf8(out).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString& line : lines) {
        if (!line.startsWith(QLatin1String("yes:")))
            continue;
        QString ssid;
        bool escape = false;
        for (const QChar ch : QStringView(line).mid(4)) {
            if (escape) {
                ssid += ch;
                escape = false;
            } else if (ch == QLatin1Char('\\')) {
                escape = true;
            } else {
                ssid += ch;
            }
        }
        return ssid;
    }
    return {};
}

ConditionMonitor::Snapshot ConditionMonitor::readPower(const QString& root)
{
    Snapshot s;
    s.known = true;
    bool mainsOnline = false;
    int sum = 0;
    int count = 0;
    const QDir dir(root);
    const QStringList supplies = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& name : supplies) {
        const QString base = dir.filePath(name);
        const QString type = readSysfsText(base + QStringLiteral("/type"));
        if (type.compare(QLatin1String("Battery"), Qt::CaseInsensitive) == 0) {
            // Peripheral batteries (mouse, headset) report scope "Device" - they say nothing about the computer.
            if (readSysfsText(base + QStringLiteral("/scope")).compare(QLatin1String("Device"), Qt::CaseInsensitive) == 0)
                continue;
            bool ok = false;
            const int cap = readSysfsText(base + QStringLiteral("/capacity")).toInt(&ok);
            if (ok) {
                sum += qBound(0, cap, 100);
                ++count;
            }
            s.hasBattery = true;
        } else if (!type.isEmpty() && readSysfsText(base + QStringLiteral("/online")) == QLatin1String("1")) {
            mainsOnline = true; // Mains, USB, USB_PD ...
        }
    }
    if (count > 0)
        s.batteryPercent = sum / count;
    s.onBattery = s.hasBattery && !mainsOnline;
    return s;
}

void ConditionMonitor::refresh()
{
    if (m_proc)
        return; // a refresh is already running
    m_proc = new QProcess(this);
    m_proc->setProcessChannelMode(QProcess::SeparateChannels);
    auto* timer = new QTimer(m_proc);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, m_proc, [this] {
        if (m_proc)
            m_proc->kill();
    });
    connect(m_proc, &QProcess::finished, this, [this](int code, QProcess::ExitStatus) {
        const QString ssid = code == 0 ? parseActiveSsid(m_proc->readAllStandardOutput()) : QString();
        m_proc->deleteLater();
        m_proc = nullptr;
        finishRefresh(ssid);
    });
    connect(m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart && m_proc) {
            m_proc->deleteLater();
            m_proc = nullptr;
            finishRefresh(QString()); // no NetworkManager: SSID rules cannot restrict anything
        }
    });
    m_proc->start(m_nmcli, {QStringLiteral("-t"), QStringLiteral("-f"), QStringLiteral("ACTIVE,SSID"),
                            QStringLiteral("dev"), QStringLiteral("wifi")});
    m_proc->closeWriteChannel();
    timer->start(5000);
}

void ConditionMonitor::finishRefresh(const QString& ssid)
{
    Snapshot s = readPower(m_powerRoot);
    s.ssid = ssid;
    if (QNetworkInformation* ni = QNetworkInformation::instance();
        ni && ni->supports(QNetworkInformation::Feature::Metered))
        s.metered = ni->isMetered();
    const bool changed = !m_snap.known || s.ssid != m_snap.ssid || s.metered != m_snap.metered
                         || s.onBattery != m_snap.onBattery || s.batteryPercent != m_snap.batteryPercent;
    m_snap = s;
    if (changed)
        emit updated();
}

QString ConditionMonitor::blockReason(const SyncProfile& p, const Snapshot& s)
{
    if (!hasConditions(p))
        return {};
    if (!s.known)
        return T("checking the network and power state");
    if (!p.allowedSsids.isEmpty() && !s.ssid.isEmpty() && !p.allowedSsids.contains(s.ssid, Qt::CaseSensitive))
        return T("connected to the Wi-Fi network \"%1\", which is not on the allowed list").arg(s.ssid);
    if (p.skipOnMetered && s.metered)
        return T("the connection is metered");
    if (p.pauseOnBattery && s.onBattery)
        return T("the computer is running on battery");
    if (p.minBatteryPercent > 0 && s.onBattery && s.batteryPercent < p.minBatteryPercent)
        return T("the battery is at %1% (minimum %2%)").arg(s.batteryPercent).arg(p.minBatteryPercent);
    return {};
}
