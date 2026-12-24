// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "wizard.hpp"

#include "i18n.hpp"
#include "giomount.hpp"
#include "netutil.hpp"
#include "smbbrowse.hpp"
#include "smburl.hpp"
#include "rsyncparse.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>

namespace {
// QWizardPage::registerField is protected; this thin subclass exposes it.
class Page : public QWizardPage
{
public:
    using QWizardPage::QWizardPage;
    using QWizardPage::registerField;
};

QLabel* wrapped(const QString& text)
{
    auto* l = new QLabel(text);
    l->setWordWrap(true);
    return l;
}
} // namespace

SetupWizard::SetupWizard(QWidget* parent)
    : QWizard(parent)
{
    setWindowTitle(T("OrangeSync - first-time setup"));
    setWizardStyle(QWizard::ModernStyle);
    setMinimumSize(640, 480);
    setOption(QWizard::NoCancelButtonOnLastPage, false);
    setButtonText(QWizard::NextButton, T("Next >"));
    setButtonText(QWizard::BackButton, T("< Back"));
    setButtonText(QWizard::CancelButton, T("Cancel"));
    setButtonText(QWizard::FinishButton, T("Create profile"));

    setPage(PageType, buildTypePage());
    setPage(PageServer, buildServerPage());
    setPage(PageFolders, buildFoldersPage());
    setPage(PageOptions, buildOptionsPage());
    setPage(PageSummary, buildSummaryPage());

    connect(this, &QWizard::currentIdChanged, this, [this](int id) {
        switch (id) {
        case PageServer: prepareServerPage(); break;
        case PageFolders: prepareFoldersPage(); break;
        case PageSummary: prepareSummaryPage(); break;
        default: break;
        }
    });
}

bool SetupWizard::isSsh() const
{
    return m_ssh->isChecked();
}

QWizardPage* SetupWizard::buildTypePage()
{
    auto* page = new QWizardPage;
    page->setTitle(T("How do you connect to your server?"));
    page->setSubTitle(T("You can change everything later in the profile settings."));
    m_smb = new QRadioButton(T("Samba / SMB share (a shared folder on another computer)"));
    m_ssh = new QRadioButton(T("rsync over SSH (fast, needs an SSH key login)"));
    m_smb->setChecked(true);
    auto* smbHint = wrapped(T("Works with any Samba or Windows share, e.g. the default setup of an Orange Pi 5B. Supports all modes including two-way."));
    auto* sshHint = wrapped(T("Talks to a Linux server directly and is much faster with many small files. Mirror and Update modes only; the server needs rsync and key-based login."));
    smbHint->setIndent(24);
    sshHint->setIndent(24);
    auto* l = new QVBoxLayout(page);
    l->addWidget(m_smb);
    l->addWidget(smbHint);
    l->addSpacing(12);
    l->addWidget(m_ssh);
    l->addWidget(sshHint);
    l->addStretch(1);
    return page;
}

QWizardPage* SetupWizard::buildServerPage()
{
    auto* page = new Page;
    page->setTitle(T("Server"));
    m_host = new QLineEdit;
    m_host->setPlaceholderText(QStringLiteral("orangepi5b.local"));
    m_port = new QSpinBox;
    m_port->setRange(1, 65535);
    m_port->setValue(22);
    m_user = new QLineEdit;
    m_password = new QLineEdit;
    m_password->setEchoMode(QLineEdit::Password);
    m_password->setToolTip(T("Stored in the KDE wallet (KWallet) - never in the profile file. Leave empty to keep the saved password."));
    m_key = new QLineEdit;
    m_key->setPlaceholderText(T("Default key / ssh-agent"));
    m_passwordLabel = new QLabel(T("Password:"));
    m_keyLabel = new QLabel(T("SSH key:"));
    m_serverHint = wrapped({});
    m_testBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("network-connect")), T("Test connection"));
    m_testResult = wrapped({});
    m_testResult->setTextInteractionFlags(Qt::TextSelectableByMouse);

    page->registerField(QStringLiteral("host*"), m_host);

    auto* form = new QFormLayout;
    m_serverForm = form;
    form->addRow(T("Host name or address:"), m_host);
    form->addRow(T("SSH port:"), m_port);
    form->addRow(T("User:"), m_user);
    form->addRow(m_passwordLabel, m_password);
    form->addRow(m_keyLabel, m_key);
    auto* l = new QVBoxLayout(page);
    l->addWidget(m_serverHint);
    l->addLayout(form);
    l->addWidget(m_testBtn, 0, Qt::AlignLeft);
    l->addWidget(m_testResult);
    l->addStretch(1);
    connect(m_testBtn, &QPushButton::clicked, this, &SetupWizard::runTest);
    return page;
}

void SetupWizard::prepareServerPage()
{
    const bool ssh = isSsh();
    m_serverHint->setText(ssh ? T("Enter the SSH server. Make sure you can log in with a key (ssh-copy-id user@host).")
                              : T("Enter the address of the server that hosts the share. The password is saved in the KDE wallet."));
    m_serverForm->setRowVisible(m_port, ssh);
    m_serverForm->setRowVisible(m_password, !ssh);
    m_serverForm->setRowVisible(m_key, ssh);
    m_testResult->clear();
}

void SetupWizard::runTest()
{
    const QString host = m_host->text().trimmed();
    if (host.isEmpty()) {
        m_testResult->setText(isSsh() ? T("Enter the SSH host first.") : T("Enter the server address first."));
        return;
    }
    if (!isSsh()) {
        // A real login, not just an open port: list the shared folders of the server.
        m_testBtn->setEnabled(false);
        const QString address = QStringLiteral("smb://%1/").arg(host);
        m_testResult->setText(T("Connecting to %1 ...").arg(address));
        auto* lister = new GioMounter(this);
        connect(lister, &GioMounter::finished, this, [this, lister](bool, const QString& detail) {
            lister->deleteLater();
            m_testBtn->setEnabled(true);
            m_testResult->setText(T("Cannot connect to the share: %1").arg(detail));
        });
        connect(lister, &GioMounter::sharesListed, this, [this, lister](const QStringList& shares) {
            lister->deleteLater();
            m_testBtn->setEnabled(true);
            m_testResult->setText(shares.isEmpty()
                                      ? T("The server offers no shared folders.")
                                      : T("Connected. Shared folders: %1").arg(shares.join(QStringLiteral(", "))));
        });
        lister->listShares(address, m_user->text().trimmed(), m_password->text());
        return;
    }
    if (QStandardPaths::findExecutable(QStringLiteral("ssh")).isEmpty()) {
        m_testResult->setText(T("ssh is not installed (install the \"openssh\" package)"));
        return;
    }
    SyncProfile tmp;
    tmp.backend = Backend::RsyncSsh;
    tmp.host = host;
    tmp.sshPort = m_port->value();
    tmp.username = m_user->text().trimmed();
    tmp.sshKeyPath = m_key->text().trimmed();

    m_testBtn->setEnabled(false);
    m_testResult->setText(T("Connecting to %1 over SSH ...").arg(host));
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
        if (code == 0 && out.contains(QLatin1String("orangesync-ok")))
            m_testResult->setText(out.contains(QLatin1String("rsync-ok"))
                                      ? T("Connection OK - key login works and rsync is installed on the server.")
                                      : T("Login works, but rsync is missing on the server (install the \"rsync\" package there)."));
        else
            m_testResult->setText(T("SSH login failed: %1").arg(out.isEmpty() ? T("exit code %1").arg(code) : out));
    });
    connect(proc, &QProcess::errorOccurred, this, [this, proc](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            proc->deleteLater();
            m_testBtn->setEnabled(true);
            m_testResult->setText(T("ssh is not installed (install the \"openssh\" package)"));
        }
    });
    proc->start(QStringLiteral("ssh"), args);
    proc->closeWriteChannel();
    timer->start(20000);
}

QWizardPage* SetupWizard::buildFoldersPage()
{
    auto* page = new Page;
    page->setTitle(T("Folders"));
    m_name = new QLineEdit;
    m_local = new QLineEdit;
    m_local->setPlaceholderText(QStringLiteral("/home/user/Documents"));
    auto* browse = new QPushButton(QIcon::fromTheme(QStringLiteral("document-open-folder")), T("Browse..."));
    m_remote = new QLineEdit;
    m_remoteHint = wrapped({});
    page->registerField(QStringLiteral("local*"), m_local);
    page->registerField(QStringLiteral("remote*"), m_remote);
    page->registerField(QStringLiteral("name*"), m_name);

    auto* localRow = new QHBoxLayout;
    localRow->addWidget(m_local, 1);
    localRow->addWidget(browse);
    m_remoteBrowse = new QPushButton(QIcon::fromTheme(QStringLiteral("folder-remote")), T("Browse..."));
    m_remoteBrowse->setToolTip(T("Connects to the other computer and lets you choose the folder there"));
    m_remoteStatus = wrapped({});
    m_remoteStatus->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* remoteRow = new QHBoxLayout;
    remoteRow->addWidget(m_remote, 1);
    remoteRow->addWidget(m_remoteBrowse);
    auto* form = new QFormLayout;
    form->addRow(T("Profile name:"), m_name);
    form->addRow(T("Local folder:"), localRow);
    form->addRow(T("Remote folder:"), remoteRow);
    m_includeFolder = new QCheckBox(T("Copy the folder itself, not only its contents"));
    m_includeFolder->setChecked(true);
    m_includeFolder->setToolTip(T("Creates a folder with the same name at the destination and puts the files inside it"));
    m_targetHint = wrapped({});
    m_targetHint->setTextFormat(Qt::PlainText);
    m_targetHint->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->addRow(QString(), m_includeFolder);
    form->addRow(QString(), m_targetHint);
    connect(m_local, &QLineEdit::textChanged, this, [this] { updateTargetHint(); });
    connect(m_remote, &QLineEdit::textChanged, this, [this] { updateTargetHint(); });
    connect(m_includeFolder, &QCheckBox::toggled, this, [this] { updateTargetHint(); });
    auto* l = new QVBoxLayout(page);
    l->addLayout(form);
    l->addWidget(m_remoteHint);
    l->addWidget(m_remoteStatus);
    connect(m_remoteBrowse, &QPushButton::clicked, this, &SetupWizard::browseRemote);
    l->addStretch(1);
    connect(browse, &QPushButton::clicked, this, &SetupWizard::browseLocal);
    return page;
}

void SetupWizard::browseLocal()
{
    const QString dir = QFileDialog::getExistingDirectory(this, T("Select the local folder"), m_local->text());
    if (!dir.isEmpty()) {
        m_local->setText(dir);
        if (m_name->text().trimmed().isEmpty())
            m_name->setText(QFileInfo(dir).fileName());
    }
}

void SetupWizard::browseRemote()
{
    const QString text = m_remote->text().trimmed();
    if (!text.isEmpty() && !text.startsWith(QLatin1String("smb://"), Qt::CaseInsensitive)) {
        const QString dir = QFileDialog::getExistingDirectory(this, T("Select the remote folder (mounted share)"), text);
        if (!dir.isEmpty())
            m_remote->setText(dir);
        return;
    }
    const SmbBrowse::Request request{text, m_host->text(), m_user->text().trimmed(), m_password->text()};
    SmbBrowse::pickFolder(
        this, request, [this](const QString& status) { m_remoteStatus->setText(status); },
        [this](const QString& address) { m_remote->setText(address); });
}

bool SetupWizard::validateCurrentPage()
{
    if (currentId() == PageFolders && !isSsh()) {
        const QString text = m_remote->text().trimmed();
        if (text.startsWith(QLatin1String("smb://"), Qt::CaseInsensitive)) {
            const auto url = SmbUrl::parse(text);
            if (!url || url->share.isEmpty()) {
                QMessageBox::information(this, T("Remote folder"),
                                         T("Choose the folder on the other computer with \"Browse...\" (an address needs a shared folder: smb://computer/share)."));
                return false;
            }
        }
    }
    return QWizard::validateCurrentPage();
}

void SetupWizard::prepareFoldersPage()
{
    const QString key = QStringLiteral("%1|%2|%3").arg(isSsh()).arg(m_host->text().trimmed(), m_user->text().trimmed());
    if (key != m_lastPrefillKey) {
        m_lastPrefillKey = key;
        const QString host = m_host->text().trimmed();
        if (isSsh()) {
            const QString user = m_user->text().trimmed();
            m_remote->setText(user.isEmpty() ? QStringLiteral("/srv/backup") : QStringLiteral("/home/%1/backup").arg(user));
        } else {
            m_remote->setText(QStringLiteral("smb://%1/").arg(host));
        }
    }
    m_remoteBrowse->setVisible(!isSsh());
    m_remoteStatus->clear();
    m_remote->setPlaceholderText(isSsh() ? QStringLiteral("/srv/backup/documents") : QStringLiteral("smb://orangepi5b/share/backup"));
    m_remoteHint->setText(isSsh() ? T("Absolute folder path on the server. It is created automatically if it does not exist.")
                                  : T("Press \"Browse...\" to choose the folder on the other computer. The program connects by itself."));
}

void SetupWizard::updateTargetHint()
{
    const bool known = !m_local->text().trimmed().isEmpty() && !m_remote->text().trimmed().isEmpty();
    SyncProfile p;
    p.backend = isSsh() ? Backend::RsyncSsh : Backend::Mount;
    p.host = m_host->text().trimmed();
    p.username = m_user->text().trimmed();
    p.includeFolder = m_includeFolder->isChecked();
    p.localPath = QDir::cleanPath(m_local->text().trimmed());
    p.remotePath = m_remote->text().trimmed();
    m_targetHint->setText(known ? T("Files will go to: %1").arg(p.remoteDisplay()) : QString());
}

QWizardPage* SetupWizard::buildOptionsPage()
{
    auto* page = new QWizardPage;
    page->setTitle(T("Mode and schedule"));
    m_mode = new QComboBox;
    m_mode->addItem(modeLabel(SyncMode::Update), static_cast<int>(SyncMode::Update));
    m_mode->addItem(modeLabel(SyncMode::Mirror), static_cast<int>(SyncMode::Mirror));
    m_mode->addItem(modeLabel(SyncMode::TwoWay), static_cast<int>(SyncMode::TwoWay));
    m_schedule = new QComboBox;
    m_schedule->addItem(T("Manual only"), 0);
    m_schedule->addItem(intervalLabel(15), 15);
    m_schedule->addItem(intervalLabel(60), 60);
    m_schedule->addItem(T("Daily at a given time"), -1);
    m_watch = new QCheckBox(T("Watch the source folder and synchronize after changes"));
    auto* modeHint = wrapped(T("Update is the safest: it only adds and refreshes files and never deletes. Deleted and overwritten files go to a trash folder in every mode."));
    auto* form = new QFormLayout;
    form->addRow(T("Mode:"), m_mode);
    form->addRow(QString(), modeHint);
    form->addRow(T("Schedule:"), m_schedule);
    form->addRow(QString(), m_watch);
    auto* l = new QVBoxLayout(page);
    l->addLayout(form);
    l->addStretch(1);
    connect(this, &QWizard::currentIdChanged, this, [this](int id) {
        if (id != PageOptions)
            return;
        const int twoWay = m_mode->findData(static_cast<int>(SyncMode::TwoWay));
        if (auto* model = qobject_cast<QStandardItemModel*>(m_mode->model())) {
            if (QStandardItem* it = model->item(twoWay))
                it->setEnabled(!isSsh());
        }
        if (isSsh() && m_mode->currentIndex() == twoWay)
            m_mode->setCurrentIndex(0);
    });
    return page;
}

QWizardPage* SetupWizard::buildSummaryPage()
{
    auto* page = new QWizardPage;
    page->setTitle(T("Ready"));
    page->setSubTitle(T("Review the settings. The profile is created when you press the button below."));
    page->setFinalPage(true);
    m_summary = wrapped({});
    m_summary->setTextFormat(Qt::PlainText);
    auto* l = new QVBoxLayout(page);
    l->addWidget(m_summary);
    l->addStretch(1);
    return page;
}

SyncProfile SetupWizard::profile() const
{
    SyncProfile p;
    p.name = m_name->text().trimmed();
    p.backend = isSsh() ? Backend::RsyncSsh : Backend::Mount;
    p.host = m_host->text().trimmed();
    p.username = m_user->text().trimmed();
    p.sshPort = m_port->value();
    p.sshKeyPath = isSsh() ? m_key->text().trimmed() : QString();
    p.includeFolder = m_includeFolder->isChecked();
    p.localPath = QDir::cleanPath(m_local->text().trimmed());
    p.remotePath = m_remote->text().trimmed();
    p.mode = static_cast<SyncMode>(m_mode->currentData().toInt());
    p.deleteExtraneous = p.mode == SyncMode::Mirror;
    const int sched = m_schedule->currentData().toInt();
    if (sched == 0) {
        p.schedule = ScheduleKind::None;
    } else if (sched == -1) {
        p.schedule = ScheduleKind::Daily;
    } else {
        p.schedule = ScheduleKind::Interval;
        p.intervalMinutes = sched;
    }
    p.liveWatch = m_watch->isChecked();
    return p;
}

QString SetupWizard::password() const
{
    return isSsh() ? QString() : m_password->text();
}

void SetupWizard::prepareSummaryPage()
{
    const SyncProfile p = profile();
    QStringList lines;
    lines << T("Name: %1").arg(p.name);
    lines << T("Connection: %1").arg(isSsh() ? T("rsync over SSH") : T("Samba / SMB"));
    lines << T("Server: %1").arg(p.host);
    lines << T("Local folder: %1").arg(p.localPath);
    lines << T("Remote folder: %1").arg(p.remoteDisplay());
    lines << T("Mode: %1").arg(modeLabel(p.mode));
    lines << T("Schedule: %1").arg(scheduleSummary(p));
    m_summary->setText(lines.join(QLatin1Char('\n')));
}
