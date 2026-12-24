// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "profiledialog.hpp"

#include "credentials.hpp"
#include "giomount.hpp"
#include "i18n.hpp"
#include "mountinfo.hpp"
#include "netutil.hpp"
#include "smbbrowse.hpp"
#include "smburl.hpp"
#include "rsyncparse.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPlainTextEdit>
#include <QProcess>
#include <QStandardPaths>
#include <QPushButton>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTabWidget>
#include <QTimeEdit>
#include <QTimer>
#include <QVBoxLayout>

namespace {
const int kIntervalPresets[] = {1, 5, 15, 30, 60, 120, 360, 720, 1440};
}

ProfileDialog::ProfileDialog(const SyncProfile& profile, bool isNew, QWidget* parent)
    : QDialog(parent)
    , m_base(profile)
{
    setWindowTitle(isNew ? T("New profile") : T("Edit profile"));
    setMinimumSize(660, 540);
    setModal(true);

    auto* tabs = new QTabWidget(this);

    // ---- General ----
    auto* general = new QWidget;
    auto* gform = new QFormLayout(general);
    m_name = new QLineEdit(profile.name);
    m_name->setPlaceholderText(T("e.g. Documents -> Orange Pi"));
    m_name->setToolTip(T("A short name shown on the dashboard"));
    m_enabled = new QCheckBox(T("Profile is enabled"));
    m_enabled->setChecked(profile.enabled);

    m_local = new QLineEdit(profile.localPath);
    m_local->setPlaceholderText(QStringLiteral("/home/user/Documents"));
    m_local->setToolTip(T("Local source folder"));
    auto* browseLocal = new QPushButton(QIcon::fromTheme(QStringLiteral("document-open-folder")), T("Browse..."));
    auto* localRow = new QHBoxLayout;
    localRow->addWidget(m_local, 1);
    localRow->addWidget(browseLocal);

    m_backend = new QComboBox;
    m_backend->addItem(T("Network share (SMB / mounted folder)"), static_cast<int>(Backend::Mount));
    m_backend->addItem(T("rsync over SSH (Linux server, key login)"), static_cast<int>(Backend::RsyncSsh));
    m_backend->setCurrentIndex(m_backend->findData(static_cast<int>(profile.backend)));
    m_backend->setToolTip(T("SMB uses a mounted share; rsync over SSH talks to the server directly and is much faster for many small files"));

    m_remote = new QLineEdit(profile.remotePath);
    m_remote->setToolTip(T("Folder on the other computer - use \"Browse...\". The program connects by itself; nothing has to be mounted by hand."));
    auto* browseRemote = new QPushButton(QIcon::fromTheme(QStringLiteral("document-open-folder")), T("Browse..."));
    m_remoteRow = new QWidget;
    auto* remoteRow = new QHBoxLayout(m_remoteRow);
    remoteRow->setContentsMargins(0, 0, 0, 0);
    remoteRow->addWidget(m_remote, 1);
    remoteRow->addWidget(browseRemote);

    m_includeFolder = new QCheckBox(T("Copy the folder itself, not only its contents"));
    // A new profile starts with it on; a saved one keeps what it had.
    m_includeFolder->setChecked(profile.includeFolder || (isNew && profile.remotePath.isEmpty()));
    m_includeFolder->setToolTip(T("Creates a folder with the same name at the destination and puts the files inside it"));
    m_targetHint = new QLabel;
    m_targetHint->setWordWrap(true);
    m_targetHint->setTextFormat(Qt::PlainText);
    m_targetHint->setTextInteractionFlags(Qt::TextSelectableByMouse);

    m_host = new QLineEdit(profile.host);
    m_testBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("network-connect")), T("Test connection"));
    m_sshPort = new QSpinBox;
    m_sshPort->setRange(1, 65535);
    m_sshPort->setValue(profile.sshPort);
    m_sshPort->setToolTip(T("SSH port of the server"));
    m_connLabel = new QLabel;
    m_connLabel->setWordWrap(true);
    m_connLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_hostRow = new QWidget;
    auto* connRow = new QHBoxLayout(m_hostRow);
    connRow->setContentsMargins(0, 0, 0, 0);
    connRow->addWidget(m_host, 1);
    connRow->addWidget(m_sshPort);
    connRow->addWidget(m_testBtn);

    m_sshKey = new QLineEdit(profile.sshKeyPath);
    m_sshKey->setPlaceholderText(T("Default key / ssh-agent"));
    m_sshKey->setToolTip(T("Private key used for the login. Password login is not supported - copy your key with ssh-copy-id."));
    m_keyBrowse = new QPushButton(QIcon::fromTheme(QStringLiteral("document-open")), T("Browse..."));
    m_sshKeyRow = new QWidget;
    auto* keyRow = new QHBoxLayout(m_sshKeyRow);
    keyRow->setContentsMargins(0, 0, 0, 0);
    keyRow->addWidget(m_sshKey, 1);
    keyRow->addWidget(m_keyBrowse);

    m_user = new QLineEdit(profile.username);
    m_user->setToolTip(T("User name on the server"));
    m_password = new QLineEdit;
    m_password->setEchoMode(QLineEdit::Password);
    m_password->setToolTip(T("Stored in the KDE wallet (KWallet) - never in the profile file. Leave empty to keep the saved password."));
    m_forgetPassword = new QCheckBox(T("Remove the saved password from the wallet"));

    m_remoteLabel = new QLabel;
    m_hostLabel = new QLabel;

    m_gform = gform;
    gform->addRow(T("Name:"), m_name);
    gform->addRow(QString(), m_enabled);
    gform->addRow(T("Local folder:"), localRow);
    gform->addRow(T("Connection type:"), m_backend);
    gform->addRow(m_remoteLabel, m_remoteRow);
    gform->addRow(QString(), m_includeFolder);
    gform->addRow(QString(), m_targetHint);
    gform->addRow(m_hostLabel, m_hostRow);
    gform->addRow(T("SSH key:"), m_sshKeyRow);
    gform->addRow(T("User:"), m_user);
    gform->addRow(T("Password:"), m_password);
    gform->addRow(QString(), m_forgetPassword);
    gform->addRow(QString(), m_connLabel);
    tabs->addTab(general, T("General"));

    // ---- Synchronization ----
    auto* sync = new QWidget;
    auto* sform = new QFormLayout(sync);
    m_mode = new QComboBox;
    for (SyncMode m : {SyncMode::Mirror, SyncMode::Update, SyncMode::TwoWay})
        m_mode->addItem(modeLabel(m), static_cast<int>(m));
    m_mode->setCurrentIndex(m_mode->findData(static_cast<int>(profile.mode)));
    m_modeDesc = new QLabel;
    m_modeDesc->setWordWrap(true);
    m_conflict = new QComboBox;
    for (ConflictPolicy c : {ConflictPolicy::Newer, ConflictPolicy::Larger, ConflictPolicy::Ask, ConflictPolicy::KeepBoth})
        m_conflict->addItem(conflictLabel(c), static_cast<int>(c));
    m_conflict->setCurrentIndex(m_conflict->findData(static_cast<int>(profile.conflict)));
    m_conflict->setToolTip(T("What to do when a file changed on both sides (two-way mode)"));
    m_deleteExtra = new QCheckBox(T("Delete files at the destination that no longer exist in the source"));
    m_deleteExtra->setChecked(profile.deleteExtraneous);
    m_checksum = new QCheckBox(T("Compare content checksums when only timestamps differ (slower)"));
    m_checksum->setChecked(profile.checksum);
    m_bandwidth = new QDoubleSpinBox;
    m_bandwidth->setRange(0.0, 1000.0);
    m_bandwidth->setDecimals(1);
    m_bandwidth->setSingleStep(0.5);
    m_bandwidth->setSuffix(T(" MB/s"));
    m_bandwidth->setSpecialValueText(T("Unlimited"));
    m_bandwidth->setValue(profile.bandwidthMBps);
    m_bandwidth->setToolTip(T("Transfer speed limit - handy on Wi-Fi"));

    sform->addRow(T("Mode:"), m_mode);
    sform->addRow(QString(), m_modeDesc);
    sform->addRow(T("On conflict:"), m_conflict);
    sform->addRow(QString(), m_deleteExtra);
    sform->addRow(QString(), m_checksum);
    m_parallel = new QSpinBox;
    m_parallel->setRange(1, 16);
    m_parallel->setValue(profile.parallelTransfers);
    m_parallel->setToolTip(T("How many files are copied at the same time. Higher values speed up many small files on a network share; 1 = one file at a time."));
    sform->addRow(T("Speed limit:"), m_bandwidth);
    sform->addRow(T("Parallel transfers:"), m_parallel);
    tabs->addTab(sync, T("Synchronization"));

    // ---- Automation ----
    auto* autoTab = new QWidget;
    auto* aform = new QFormLayout(autoTab);
    m_schedule = new QComboBox;
    m_schedule->addItem(T("Manual only"), static_cast<int>(ScheduleKind::None));
    m_schedule->addItem(T("At a fixed interval"), static_cast<int>(ScheduleKind::Interval));
    m_schedule->addItem(T("Daily at a given time"), static_cast<int>(ScheduleKind::Daily));
    m_schedule->setCurrentIndex(m_schedule->findData(static_cast<int>(profile.schedule)));
    m_interval = new QComboBox;
    for (int minutes : kIntervalPresets)
        m_interval->addItem(intervalLabel(minutes), minutes);
    int idx = m_interval->findData(profile.intervalMinutes);
    if (idx < 0) {
        m_interval->addItem(intervalLabel(profile.intervalMinutes), profile.intervalMinutes);
        idx = m_interval->count() - 1;
    }
    m_interval->setCurrentIndex(idx);
    m_dailyTime = new QTimeEdit(profile.dailyTime);
    m_dailyTime->setDisplayFormat(QStringLiteral("HH:mm"));
    m_watch = new QCheckBox(T("Watch the source folder and synchronize after changes"));
    m_watch->setChecked(profile.liveWatch);
    m_debounce = new QSpinBox;
    m_debounce->setRange(1, 600);
    m_debounce->setSuffix(T(" s"));
    m_debounce->setValue(profile.debounceSeconds);
    m_debounce->setToolTip(T("Wait this long after the last change so half-written files are not copied"));

    aform->addRow(T("Schedule:"), m_schedule);
    aform->addRow(T("Interval:"), m_interval);
    aform->addRow(T("Time:"), m_dailyTime);
    aform->addRow(QString(), m_watch);
    aform->addRow(T("Quiet period:"), m_debounce);
    tabs->addTab(autoTab, T("Automation"));

    // ---- Safety ----
    auto* safety = new QWidget;
    auto* saform = new QFormLayout(safety);
    m_useTrash = new QCheckBox(T("Move deleted and overwritten files to a trash folder"));
    m_useTrash->setChecked(profile.useTrash);
    m_useTrash->setToolTip(T("Old versions stay in the hidden .orangesync-trash folder and can be restored manually"));
    m_trashDays = new QSpinBox;
    m_trashDays->setRange(0, 3650);
    m_trashDays->setSuffix(T(" days"));
    m_trashDays->setSpecialValueText(T("Keep forever"));
    m_trashDays->setValue(profile.trashRetentionDays);
    m_trashDays->setToolTip(T("Trash batches older than this are removed after a successful run"));
    m_guard = new QSpinBox;
    m_guard->setRange(0, 100);
    m_guard->setSuffix(QStringLiteral(" %"));
    m_guard->setSpecialValueText(T("Off"));
    m_guard->setValue(profile.deleteGuardPercent);
    m_guard->setToolTip(T("Automatic runs that would delete more than this share of the files are blocked until you confirm them in the preview"));
    m_smbCheck = new QCheckBox(T("Skip names that SMB shares cannot store and detect letter-case collisions"));
    m_smbCheck->setChecked(profile.smbNameCheck);
    m_smbCheck->setToolTip(T("Characters like : * ? \" < > | or a trailing dot would fail on a Samba share - such files are listed as skipped"));
    m_minAge = new QSpinBox;
    m_minAge->setRange(0, 3600);
    m_minAge->setSuffix(T(" s"));
    m_minAge->setSpecialValueText(T("Off"));
    m_minAge->setValue(profile.minAgeSeconds);
    m_minAge->setToolTip(T("Files modified more recently than this are left for the next run, so half-written files are not copied"));

    saform->addRow(QString(), m_useTrash);
    saform->addRow(T("Keep trash for:"), m_trashDays);
    saform->addRow(T("Mass deletion limit:"), m_guard);
    saform->addRow(QString(), m_smbCheck);
    saform->addRow(T("Minimum file age:"), m_minAge);
    tabs->addTab(safety, T("Safety"));

    // ---- Conditions ----
    auto* cond = new QWidget;
    auto* cl = new QVBoxLayout(cond);
    auto* netBox = new QGroupBox(T("Run automatic synchronization only when..."));
    auto* nform = new QFormLayout(netBox);
    m_ssids = new QPlainTextEdit(profile.allowedSsids.join(QLatin1Char('\n')));
    m_ssids->setMaximumHeight(80);
    m_ssids->setPlaceholderText(T("One Wi-Fi network name per line"));
    m_ssids->setToolTip(T("When connected to a Wi-Fi network that is not listed here, automatic runs are postponed. A wired connection is always allowed. Leave empty to allow every network."));
    m_metered = new QCheckBox(T("the connection is not metered"));
    m_onBattery = new QCheckBox(T("the computer is not running on battery"));
    m_minBattery = new QSpinBox;
    m_minBattery->setRange(0, 99);
    m_minBattery->setSuffix(QStringLiteral(" %"));
    m_minBattery->setSpecialValueText(T("Off"));
    m_minBattery->setValue(profile.minBatteryPercent);
    m_minBattery->setToolTip(T("While on battery, automatic runs are postponed below this charge level"));
    m_metered->setChecked(profile.skipOnMetered);
    m_onBattery->setChecked(profile.pauseOnBattery);
    nform->addRow(T("Allowed Wi-Fi networks:"), m_ssids);
    nform->addRow(QString(), m_metered);
    nform->addRow(QString(), m_onBattery);
    nform->addRow(T("Minimum battery level:"), m_minBattery);
    auto* condHint = new QLabel(T("Postponed runs start by themselves as soon as the conditions are met. \"Synchronize now\" always runs."));
    condHint->setWordWrap(true);

    auto* bwBox = new QGroupBox(T("Speed limit by time of day"));
    auto* bform = new QFormLayout(bwBox);
    m_bwSchedule = new QCheckBox(T("Use a different speed limit during a daily time window"));
    m_bwSchedule->setChecked(profile.bwScheduleEnabled);
    m_bwFrom = new QTimeEdit(profile.bwFrom);
    m_bwFrom->setDisplayFormat(QStringLiteral("HH:mm"));
    m_bwTo = new QTimeEdit(profile.bwTo);
    m_bwTo->setDisplayFormat(QStringLiteral("HH:mm"));
    m_bwLimit = new QDoubleSpinBox;
    m_bwLimit->setRange(0.0, 1000.0);
    m_bwLimit->setDecimals(1);
    m_bwLimit->setSingleStep(0.5);
    m_bwLimit->setSuffix(T(" MB/s"));
    m_bwLimit->setSpecialValueText(T("Unlimited"));
    m_bwLimit->setValue(profile.bwScheduledMBps);
    m_bwLimit->setToolTip(T("Outside the window the speed limit from the Synchronization tab applies"));
    bform->addRow(QString(), m_bwSchedule);
    bform->addRow(T("From:"), m_bwFrom);
    bform->addRow(T("To:"), m_bwTo);
    bform->addRow(T("Limit in the window:"), m_bwLimit);

    cl->addWidget(netBox);
    cl->addWidget(condHint);
    cl->addWidget(bwBox);
    cl->addStretch(1);
    tabs->addTab(cond, T("Conditions"));

    // ---- Filters ----
    auto* filters = new QWidget;
    auto* fl = new QVBoxLayout(filters);
    auto* hint = new QLabel(T("One pattern per line. Use * and ? as wildcards, a trailing / for folders, # for comments. A \".syncignore\" file in the local folder is read as well."));
    hint->setWordWrap(true);
    m_ignore = new QPlainTextEdit(profile.ignore.join(QLatin1Char('\n')));
    m_ignore->setToolTip(T("Files and folders matching these patterns are ignored on both sides"));
    auto* reset = new QPushButton(QIcon::fromTheme(QStringLiteral("edit-undo")), T("Restore defaults"));
    fl->addWidget(hint);
    fl->addWidget(m_ignore, 1);
    fl->addWidget(reset, 0, Qt::AlignLeft);
    tabs->addTab(filters, T("Exclusions"));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Save)->setText(T("Save"));
    buttons->button(QDialogButtonBox::Cancel)->setText(T("Cancel"));
    connect(buttons, &QDialogButtonBox::accepted, this, &ProfileDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* root = new QVBoxLayout(this);
    root->addWidget(tabs, 1);
    root->addWidget(buttons);

    connect(browseLocal, &QPushButton::clicked, this, &ProfileDialog::browseLocal);
    connect(browseRemote, &QPushButton::clicked, this, &ProfileDialog::browseRemote);
    connect(m_testBtn, &QPushButton::clicked, this, &ProfileDialog::testConnection);
    connect(m_bwSchedule, &QCheckBox::toggled, this, [this] { updateEnabledStates(); });
    connect(m_onBattery, &QCheckBox::toggled, this, [this] { updateEnabledStates(); });
    connect(m_backend, &QComboBox::currentIndexChanged, this, [this] { updateEnabledStates(); });
    connect(m_keyBrowse, &QPushButton::clicked, this, [this] {
        const QString start = m_sshKey->text().isEmpty() ? QDir::homePath() + QStringLiteral("/.ssh") : m_sshKey->text();
        const QString f = QFileDialog::getOpenFileName(this, T("Select the SSH private key"), start);
        if (!f.isEmpty())
            m_sshKey->setText(f);
    });
    connect(m_password, &QLineEdit::textChanged, this, [this] { updateEnabledStates(); });
    connect(reset, &QPushButton::clicked, this, [this] { m_ignore->setPlainText(SyncProfile::defaultIgnore().join(QLatin1Char('\n'))); });
    connect(m_mode, &QComboBox::currentIndexChanged, this, [this] { updateEnabledStates(); });
    connect(m_schedule, &QComboBox::currentIndexChanged, this, [this] { updateEnabledStates(); });
    connect(m_watch, &QCheckBox::toggled, this, [this] { updateEnabledStates(); });
    connect(m_useTrash, &QCheckBox::toggled, this, [this] { updateEnabledStates(); });
    connect(m_remote, &QLineEdit::textChanged, this, [this] { updateEnabledStates(); });
    connect(m_remote, &QLineEdit::textChanged, this, [this] { updateTargetHint(); });
    connect(m_local, &QLineEdit::textChanged, this, [this] { updateTargetHint(); });
    connect(m_includeFolder, &QCheckBox::toggled, this, [this] { updateTargetHint(); });
    connect(m_backend, &QComboBox::currentIndexChanged, this, [this] { updateTargetHint(); });
    connect(m_host, &QLineEdit::textChanged, this, [this] { updateTargetHint(); });
    connect(m_user, &QLineEdit::textChanged, this, [this] { updateTargetHint(); });
    updateTargetHint();
    updateEnabledStates();
}

QString ProfileDialog::modeDescription(SyncMode m) const
{
    switch (m) {
    case SyncMode::Mirror:
        return T("The destination becomes an exact copy of the source. Optionally removes extra files at the destination.");
    case SyncMode::Update:
        return T("Copies new and modified files from the source. Never deletes anything and never overwrites a newer destination file.");
    case SyncMode::TwoWay:
        return T("Changes are propagated in both directions. Deletions are detected from the previous run; conflicts follow the chosen policy.");
    }
    return {};
}

bool ProfileDialog::isSsh() const
{
    return static_cast<Backend>(m_backend->currentData().toInt()) == Backend::RsyncSsh;
}

void ProfileDialog::updateTargetHint()
{
    const SyncProfile p = profile();
    const bool known = !p.remotePath.isEmpty() && !m_local->text().trimmed().isEmpty();
    m_targetHint->setText(known ? T("Files will go to: %1").arg(p.remoteDisplay()) : QString());
}

void ProfileDialog::updateEnabledStates()
{
    const bool ssh = isSsh();

    // Two-way needs a shared file system view; rsync only offers the one-way modes.
    if (auto* model = qobject_cast<QStandardItemModel*>(m_mode->model())) {
        if (QStandardItem* it = model->item(m_mode->findData(static_cast<int>(SyncMode::TwoWay)))) {
            it->setEnabled(!ssh);
            it->setToolTip(ssh ? T("Two-way mode is not available with rsync over SSH") : QString());
        }
    }
    if (ssh && static_cast<SyncMode>(m_mode->currentData().toInt()) == SyncMode::TwoWay)
        m_mode->setCurrentIndex(m_mode->findData(static_cast<int>(SyncMode::Update)));

    const auto mode = static_cast<SyncMode>(m_mode->currentData().toInt());
    m_modeDesc->setText(modeDescription(mode));
    m_deleteExtra->setEnabled(mode == SyncMode::Mirror);
    m_conflict->setEnabled(mode == SyncMode::TwoWay);
    const auto sched = static_cast<ScheduleKind>(m_schedule->currentData().toInt());
    m_interval->setEnabled(sched == ScheduleKind::Interval);
    m_dailyTime->setEnabled(sched == ScheduleKind::Daily);
    m_debounce->setEnabled(m_watch->isChecked());
    m_trashDays->setEnabled(m_useTrash->isChecked());
    m_smbCheck->setEnabled(!ssh);
    m_bwFrom->setEnabled(m_bwSchedule->isChecked());
    m_bwTo->setEnabled(m_bwSchedule->isChecked());
    m_bwLimit->setEnabled(m_bwSchedule->isChecked());
    m_minBattery->setEnabled(!m_onBattery->isChecked()); // "never on battery" already covers every level
    m_parallel->setEnabled(!ssh); // rsync manages its own single stream

    m_sshPort->setVisible(ssh);
    if (auto* b = m_remoteRow->findChild<QPushButton*>()) {
        b->setVisible(!ssh); // a file dialog cannot browse an SSH server
        b->setToolTip(T("Connects to the other computer and lets you choose the folder there"));
    }
    m_keyBrowse->setVisible(ssh);

    m_remoteLabel->setText(ssh ? T("Remote folder (on the server):") : T("Remote folder:"));
    m_hostLabel->setText(ssh ? T("SSH host / port:") : T("SMB host:"));
    m_remote->setPlaceholderText(ssh ? QStringLiteral("/srv/backup/documents")
                                     : QStringLiteral("smb://orangepi5b/share/backup  |  /mnt/orangepi/share"));
    m_host->setPlaceholderText(ssh ? QStringLiteral("orangepi5b.local") : T("Detected automatically"));
    m_host->setToolTip(ssh ? T("Name or address of the SSH server")
                           : T("Host used for the Online/Offline check (TCP port 445). Leave empty to detect it."));
    m_remote->setToolTip(ssh ? T("Absolute folder path on the SSH server") : T("Folder on the other computer - use \"Browse...\". The program connects by itself; nothing has to be mounted by hand."));
    m_user->setPlaceholderText(ssh ? QStringLiteral("orangepi") : T("Empty = guest access"));

    m_gform->setRowVisible(m_sshKeyRow, ssh);
    m_gform->setRowVisible(m_password, !ssh);
    m_gform->setRowVisible(m_forgetPassword, !ssh);
    // The "forget" option only makes sense when no new password is being typed.
    m_forgetPassword->setEnabled(m_password->text().isEmpty());
    if (!m_password->text().isEmpty())
        m_forgetPassword->setChecked(false);
}

void ProfileDialog::browseLocal()
{
    const QString dir = QFileDialog::getExistingDirectory(this, T("Select the local folder"), m_local->text());
    if (!dir.isEmpty())
        m_local->setText(dir);
}

void ProfileDialog::withPassword(std::function<void(const QString&)> use)
{
    if (!m_password->text().isEmpty() || m_forgetPassword->isChecked()) {
        use(m_password->text());
        return;
    }
    Credentials::instance().readPassword(m_base.id, [guard = QPointer<ProfileDialog>(this), use](bool ok, const QString& saved) {
        if (guard)
            use(ok ? saved : QString());
    });
}

void ProfileDialog::browseRemote()
{
    const QString text = m_remote->text().trimmed();
    // A folder that is already part of this computer's file system (/mnt/...) uses the normal dialog.
    if (!text.isEmpty() && !text.startsWith(QLatin1String("smb://"), Qt::CaseInsensitive)) {
        const QString dir = QFileDialog::getExistingDirectory(this, T("Select the remote folder (mounted share)"), text);
        if (!dir.isEmpty())
            m_remote->setText(dir);
        return;
    }
    withPassword([this, text](const QString& password) {
        const SmbBrowse::Request request{text, m_host->text(), m_user->text().trimmed(), password};
        SmbBrowse::pickFolder(
            this, request, [this](const QString& status) { m_connLabel->setText(status); },
            [this](const QString& address) { m_remote->setText(address); });
    });
}

// A real connection: logs in to the share and checks that the chosen folder is there.
void ProfileDialog::connectShare()
{
    const QString address = m_remote->text().trimmed();
    const auto url = SmbUrl::parse(address);
    if (!url || url->share.isEmpty()) {
        m_connLabel->setText(T("Choose the folder on the other computer with \"Browse...\" first."));
        return;
    }
    m_testBtn->setEnabled(false);
    m_connLabel->setText(T("Connecting to %1 ...").arg(url->shareUrl()));
    withPassword([this, address, url = *url](const QString& password) {
        auto* mounter = new GioMounter(this);
        connect(mounter, &GioMounter::finished, this, [this, mounter, url](bool ok, const QString& detail) {
            mounter->deleteLater();
            m_testBtn->setEnabled(true);
            if (!ok)
                m_connLabel->setText(T("Cannot connect to the share: %1").arg(detail));
            else if (!QFileInfo(url.localPath()).isDir())
                m_connLabel->setText(T("The folder \"%1\" does not exist on the share \"%2\".").arg(url.subdir, url.share));
            else
                m_connLabel->setText(T("Connected - the folder is ready for synchronization."));
        });
        mounter->mount(address, m_user->text().trimmed(), password);
    });
}

void ProfileDialog::testConnection()
{
    SyncProfile tmp = profile();
    if (tmp.backend == Backend::RsyncSsh) {
        testSsh(tmp);
        return;
    }
    if (tmp.remoteIsSmbUrl()) {
        connectShare();
        return;
    }
    const QString host = tmp.effectiveHost();
    if (host.isEmpty()) {
        m_connLabel->setText(T("No host to test - enter the SMB host name or use an smb:// address."));
        return;
    }
    m_testBtn->setEnabled(false);
    m_connLabel->setText(T("Testing %1:445 ...").arg(host));
    NetUtil::probeTcp(this, host, 445, 3000, [this, host, tmp](bool ok) {
        m_testBtn->setEnabled(true);
        QString text = ok ? T("%1 is reachable (SMB port 445 open).").arg(host)
                          : T("%1 is NOT reachable on SMB port 445.").arg(host);
        const QString remote = tmp.resolvedRemotePath();
        if (!remote.isEmpty()) {
            const MountInfo mi = queryMount(remote);
            if (mi.mounted)
                text += QStringLiteral("\n") + T("Mounted: %1 (%2)").arg(mi.device, mi.fsType);
            else
                text += QStringLiteral("\n") + T("The remote path is not on a mounted network share.");
        }
        m_connLabel->setText(text);
    });
}

// Real login test: runs "ssh ... true" and then "command -v rsync" on the server, so a wrong key, a
// changed host key or a missing rsync package is reported before the first synchronization.
void ProfileDialog::testSsh(const SyncProfile& tmp)
{
    if (tmp.host.trimmed().isEmpty()) {
        m_connLabel->setText(T("Enter the SSH host first."));
        return;
    }
    if (QStandardPaths::findExecutable(QStringLiteral("ssh")).isEmpty()) {
        m_connLabel->setText(T("ssh is not installed (install the \"openssh\" package)"));
        return;
    }
    m_testBtn->setEnabled(false);
    m_connLabel->setText(T("Connecting to %1 over SSH ...").arg(tmp.host.trimmed()));

    auto* proc = new QProcess(this);
    proc->setProcessChannelMode(QProcess::MergedChannels);
    QStringList args = Rsync::sshOptions(tmp);
    args << Rsync::sshTarget(tmp)
         << QStringLiteral("echo orangesync-ok; command -v rsync >/dev/null 2>&1 && echo rsync-ok || echo rsync-missing");
    auto* timer = new QTimer(proc);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, proc, [proc] { proc->kill(); });
    connect(proc, &QProcess::finished, this, [this, proc](int code, QProcess::ExitStatus) {
        const QString out = QString::fromUtf8(proc->readAll()).trimmed();
        proc->deleteLater();
        m_testBtn->setEnabled(true);
        if (code == 0 && out.contains(QLatin1String("orangesync-ok"))) {
            m_connLabel->setText(out.contains(QLatin1String("rsync-ok"))
                                     ? T("Connection OK - key login works and rsync is installed on the server.")
                                     : T("Login works, but rsync is missing on the server (install the \"rsync\" package there)."));
        } else {
            m_connLabel->setText(T("SSH login failed: %1").arg(out.isEmpty() ? T("exit code %1").arg(code) : out));
        }
    });
    connect(proc, &QProcess::errorOccurred, this, [this, proc](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            proc->deleteLater();
            m_testBtn->setEnabled(true);
            m_connLabel->setText(T("ssh is not installed (install the \"openssh\" package)"));
        }
    });
    proc->start(QStringLiteral("ssh"), args);
    proc->closeWriteChannel();
    timer->start(20000);
}

QString ProfileDialog::password() const
{
    return m_password->text();
}

bool ProfileDialog::clearSavedPassword() const
{
    return m_forgetPassword->isChecked() && m_password->text().isEmpty();
}

SyncProfile ProfileDialog::profile() const
{
    SyncProfile p = m_base;
    p.name = m_name->text().trimmed();
    p.enabled = m_enabled->isChecked();
    p.includeFolder = m_includeFolder->isChecked();
    p.localPath = QDir::cleanPath(m_local->text().trimmed());
    p.remotePath = m_remote->text().trimmed();
    p.backend = static_cast<Backend>(m_backend->currentData().toInt());
    p.host = m_host->text().trimmed();
    p.sshPort = m_sshPort->value();
    p.sshKeyPath = p.backend == Backend::RsyncSsh ? m_sshKey->text().trimmed() : m_base.sshKeyPath;
    p.username = m_user->text().trimmed();
    p.mode = static_cast<SyncMode>(m_mode->currentData().toInt());
    p.conflict = static_cast<ConflictPolicy>(m_conflict->currentData().toInt());
    p.deleteExtraneous = m_deleteExtra->isChecked();
    p.checksum = m_checksum->isChecked();
    p.bandwidthMBps = m_bandwidth->value();
    p.parallelTransfers = m_parallel->value();
    p.schedule = static_cast<ScheduleKind>(m_schedule->currentData().toInt());
    p.intervalMinutes = m_interval->currentData().toInt();
    p.dailyTime = m_dailyTime->time();
    p.liveWatch = m_watch->isChecked();
    p.debounceSeconds = m_debounce->value();
    p.useTrash = m_useTrash->isChecked();
    p.trashRetentionDays = m_trashDays->value();
    p.deleteGuardPercent = m_guard->value();
    p.smbNameCheck = m_smbCheck->isChecked();
    p.minAgeSeconds = m_minAge->value();
    p.allowedSsids.clear();
    for (const QString& line : m_ssids->toPlainText().split(QLatin1Char('\n'), Qt::SkipEmptyParts))
        if (!line.trimmed().isEmpty())
            p.allowedSsids << line.trimmed();
    p.skipOnMetered = m_metered->isChecked();
    p.pauseOnBattery = m_onBattery->isChecked();
    p.minBatteryPercent = m_minBattery->value();
    p.bwScheduleEnabled = m_bwSchedule->isChecked();
    p.bwFrom = m_bwFrom->time();
    p.bwTo = m_bwTo->time();
    p.bwScheduledMBps = m_bwLimit->value();
    p.ignore = m_ignore->toPlainText().split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    return p;
}

void ProfileDialog::accept()
{
    const SyncProfile p = profile();
    QString problem;
    if (p.name.isEmpty()) {
        problem = T("Please enter a profile name.");
    } else if (p.localPath.isEmpty() || !QFileInfo(p.localPath).isDir()) {
        problem = T("The local folder does not exist.");
    } else if (p.backend == Backend::RsyncSsh) {
        if (p.host.isEmpty())
            problem = T("Enter the SSH host.");
        else if (!p.remotePath.startsWith(QLatin1Char('/')))
            problem = T("The remote folder on the server must be an absolute path (starting with /).");
        else if (p.mode == SyncMode::TwoWay)
            problem = T("Two-way mode is not available with rsync over SSH");
    } else if (p.resolvedRemotePath().isEmpty()) {
        problem = T("Choose the folder on the other computer with \"Browse...\" (an address needs a shared folder: smb://computer/share).");
    } else if (p.localPath == p.resolvedRemotePath()
               || p.resolvedRemotePath().startsWith(p.localPath + QLatin1Char('/'))
               || p.localPath.startsWith(p.resolvedRemotePath() + QLatin1Char('/'))) {
        problem = T("Local and remote folders must not overlap.");
    }
    if (!problem.isEmpty()) {
        QMessageBox::warning(this, T("Invalid profile"), problem);
        return;
    }
    QDialog::accept();
}
