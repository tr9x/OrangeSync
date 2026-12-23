// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "pages.hpp"

#include "i18n.hpp"
#include "controller.hpp"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFont>
#include <QGroupBox>
#include <QIcon>
#include <QLabel>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTextStream>
#include <QUrl>
#include <QVBoxLayout>

namespace {

QString autostartFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
           + QStringLiteral("/autostart/orangesync.desktop");
}

bool writeAutostart(bool enable)
{
    const QString path = autostartFile();
    if (!enable)
        return !QFile::exists(path) || QFile::remove(path);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return false;
    QTextStream out(&f);
    out << "[Desktop Entry]\n"
        << "Type=Application\n"
        << "Name=OrangeSync\n"
        << "Exec=orangesync --minimized\n"
        << "Icon=orangesync\n"
        << "Terminal=false\n"
        << "X-KDE-autostart-after=panel\n";
    return true;
}

} // namespace

SettingsPage::SettingsPage(SyncController* mgr, QWidget* parent)
    : QWidget(parent)
    , m_mgr(mgr)
{
    m_title = new QLabel;
    QFont tf = m_title->font();
    tf.setBold(true);
    tf.setPointSizeF(tf.pointSizeF() * 1.5);
    m_title->setFont(tf);

    QSettings s;
    m_generalBox = new QGroupBox;
    m_closeToTray = new QCheckBox;
    m_closeToTray->setChecked(s.value(QStringLiteral("closeToTray"), true).toBool());
    m_startMinimized = new QCheckBox;
    m_startMinimized->setChecked(s.value(QStringLiteral("startMinimized"), false).toBool());
    m_autostart = new QCheckBox;
    m_autostart->setChecked(QFile::exists(autostartFile()));
    m_notifications = new QCheckBox;
    m_notifications->setChecked(s.value(QStringLiteral("notifications"), true).toBool());
    auto* gl = new QVBoxLayout(m_generalBox);
    gl->addWidget(m_closeToTray);
    gl->addWidget(m_startMinimized);
    gl->addWidget(m_autostart);
    gl->addWidget(m_notifications);

    m_service = new QCheckBox;
    m_service->setEnabled(false); // until systemd has told us the current state
    gl->addWidget(m_service);

    m_autoBox = new QGroupBox;
    m_pauseAuto = new QCheckBox;
    m_pauseAuto->setChecked(m_mgr->automationPaused());
    auto* al = new QVBoxLayout(m_autoBox);
    al->addWidget(m_pauseAuto);

    m_dataBox = new QGroupBox;
    m_pathLabel = new QLabel;
    m_pathLabel->setWordWrap(true);
    m_pathLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_openFolder = new QPushButton(QIcon::fromTheme(QStringLiteral("folder-open")), QString());
    auto* dl = new QVBoxLayout(m_dataBox);
    dl->addWidget(m_pathLabel);
    dl->addWidget(m_openFolder, 0, Qt::AlignLeft);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(20, 16, 20, 12);
    root->setSpacing(12);
    root->addWidget(m_title);
    root->addWidget(m_generalBox);
    root->addWidget(m_autoBox);
    root->addWidget(m_dataBox);
    root->addStretch(1);

    connect(m_closeToTray, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue(QStringLiteral("closeToTray"), on); });
    connect(m_startMinimized, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue(QStringLiteral("startMinimized"), on); });
    connect(m_notifications, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue(QStringLiteral("notifications"), on); });
    connect(m_autostart, &QCheckBox::toggled, this, [this](bool on) {
        if (!writeAutostart(on)) {
            QSignalBlocker b(m_autostart);
            m_autostart->setChecked(!on);
        }
    });
    connect(m_service, &QCheckBox::clicked, this, [this](bool on) {
        m_service->setEnabled(false);
        querySystemctl({on ? QStringLiteral("enable") : QStringLiteral("disable"), QStringLiteral("orangesyncd.service")});
    });
    connect(m_pauseAuto, &QCheckBox::toggled, m_mgr, &SyncController::setAutomationPaused);
    connect(m_mgr, &SyncController::automationChanged, this, [this](bool paused) {
        QSignalBlocker b(m_pauseAuto);
        m_pauseAuto->setChecked(paused);
    });
    connect(m_openFolder, &QPushButton::clicked, this, [this] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(m_mgr->configDir()));
    });
    connect(&I18n::instance(), &I18n::languageChanged, this, &SettingsPage::retranslateUi);

    retranslateUi();
    refreshServiceState();
}

// Enables or disables the user unit, then reads the state back.
void SettingsPage::querySystemctl(const QStringList& args)
{
    auto* p = new QProcess(this);
    connect(p, &QProcess::finished, this, [this, p] {
        p->deleteLater();
        refreshServiceState();
    });
    connect(p, &QProcess::errorOccurred, p, [p](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            p->deleteLater();
    });
    p->start(QStringLiteral("systemctl"), QStringList{QStringLiteral("--user")} + args);
}

void SettingsPage::refreshServiceState()
{
    auto* p = new QProcess(this);
    connect(p, &QProcess::finished, this, [this, p] {
        p->deleteLater();
        const QByteArray state = p->readAllStandardOutput().trimmed();
        m_serviceAvailable = state == "enabled" || state == "disabled";
        m_service->setChecked(state == "enabled");
        m_service->setEnabled(m_serviceAvailable);
        retranslateUi();
    });
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart)
            return;
        p->deleteLater();
        m_serviceAvailable = false;
        retranslateUi();
    });
    p->start(QStringLiteral("systemctl"),
             {QStringLiteral("--user"), QStringLiteral("is-enabled"), QStringLiteral("orangesyncd.service")});
}

void SettingsPage::retranslateUi()
{
    m_title->setText(T("Settings"));
    m_generalBox->setTitle(T("Application"));
    m_closeToTray->setText(T("Keep running in the system tray when the window is closed"));
    m_closeToTray->setToolTip(T("Synchronization continues in the background service either way"));
    m_service->setText(T("Start the synchronization service at login (works without the window)"));
    m_service->setToolTip(m_serviceAvailable ? T("Enables the systemd user unit orangesyncd.service")
                                             : T("Available after installing the package (systemd user unit)"));
    m_startMinimized->setText(T("Start minimized to the tray"));
    m_autostart->setText(T("Start automatically when the Plasma session starts"));
    m_autostart->setToolTip(T("Creates ~/.config/autostart/orangesync.desktop"));
    m_notifications->setText(T("Show desktop notifications"));
    m_notifications->setToolTip(T("Notify about finished large synchronizations and connection errors"));
    m_autoBox->setTitle(T("Automation"));
    m_pauseAuto->setText(T("Pause all automatic synchronization (schedules and live watchers)"));
    m_dataBox->setTitle(T("Data"));
    m_pathLabel->setText(T("Profiles and state are stored in: %1").arg(m_mgr->configDir()));
    m_openFolder->setText(T("Open folder"));
}
