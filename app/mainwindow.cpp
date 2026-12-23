// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "mainwindow.hpp"

#include "credentials.hpp"
#include "i18n.hpp"
#include "ipc.hpp"
#include "notifier.hpp"
#include "pages.hpp"
#include "controller.hpp"
#include "wizard.hpp"
#include "widgets.hpp"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDialog>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeySequence>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QShortcut>
#include <QStatusBar>
#include <QSystemTrayIcon>
#include <QToolBar>
#include <QVBoxLayout>

namespace {

QIcon appIcon()
{
    QIcon icon = QIcon::fromTheme(QStringLiteral("orangesync"));
    if (icon.isNull())
        icon = QIcon(QStringLiteral(":/icons/orangesync.svg"));
    return icon;
}

enum Page { PageDashboard = 0, PageProfiles, PagePreview, PageLog, PageHistory, PageSettings, PageAbout };

} // namespace

MainWindow::MainWindow(SyncController* mgr, QWidget* parent)
    : QMainWindow(parent)
    , m_mgr(mgr)
{
    setWindowIcon(appIcon());
    buildUi();
    buildTray();
    buildShortcuts();

    m_notifier = new Notifier(this);
    connect(m_notifier, &Notifier::actionInvoked, this, [this](const QString& key) {
        showAndRaise();
        if (key == QLatin1String("log"))
            navigate(PageLog);
    });

    connect(m_mgr, &SyncController::stateChanged, this, &MainWindow::updateStatusBar);
    connect(m_mgr, &SyncController::statusChanged, this, [this](const QUuid&) { updateStatusBar(); });
    connect(m_mgr, &SyncController::profilesChanged, this, &MainWindow::updateStatusBar);
    connect(m_mgr, &SyncController::automationChanged, this, [this](bool paused) {
        QSignalBlocker b(m_actPause);
        m_actPause->setChecked(paused);
        updateTray();
        updateStatusBar();
    });
    connect(m_mgr, &SyncController::connectionChanged, this, [this] {
        applyConnection();
        updateStatusBar();
    });
    connect(m_mgr, &SyncController::notifyRequested, this, &MainWindow::notify);
    connect(m_mgr, &SyncController::conflictAsked, this, &MainWindow::onConflict);
    connect(m_mgr, &SyncController::progress, this,
            [this](const QUuid&, qint64 done, qint64 total, double bps, qint64, const QString&, int, int) {
                if (m_mgr->state() == SyncController::State::Syncing && total > 0) {
                    const int pct = static_cast<int>(done * 100 / total);
                    m_statusLabel->setText(T("Synchronizing... %1% (%2/s)").arg(pct).arg(humanSize(static_cast<qint64>(bps))));
                }
            });
    connect(&I18n::instance(), &I18n::languageChanged, this, &MainWindow::retranslateUi);

    QSettings s;
    restoreGeometry(s.value(QStringLiteral("geometry")).toByteArray());
    if (!s.contains(QStringLiteral("geometry")))
        resize(1100, 720);
    navigate(s.value(QStringLiteral("page"), 0).toInt());

    retranslateUi();
    applyConnection();
}

// Nothing can be changed or started while there is no service to carry it out.
void MainWindow::applyConnection()
{
    const bool on = m_mgr->isConnected();
    for (QWidget* w : std::initializer_list<QWidget*>{m_dashboard, m_profiles, m_preview})
        w->setEnabled(on);
    for (QAction* a : {m_actSyncAll, m_actNew, m_actPause, m_traySync, m_trayPause})
        a->setEnabled(on);
}

void MainWindow::buildUi()
{
    setMinimumSize(900, 600);

    m_toolbar = addToolBar(QString());
    m_toolbar->setMovable(false);
    m_toolbar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_actSyncAll = m_toolbar->addAction(QIcon::fromTheme(QStringLiteral("view-refresh")), QString());
    m_actNew = m_toolbar->addAction(QIcon::fromTheme(QStringLiteral("list-add")), QString());
    m_actPause = m_toolbar->addAction(QIcon::fromTheme(QStringLiteral("media-playback-pause")), QString());
    m_actPause->setCheckable(true);
    m_actPause->setChecked(m_mgr->automationPaused());

    auto* spacer = new QWidget;
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_toolbar->addWidget(spacer);
    m_langLabel = new QLabel;
    m_lang = new QComboBox;
    m_lang->addItem(QStringLiteral("PL"), static_cast<int>(I18n::Lang::PL));
    m_lang->addItem(QStringLiteral("EN"), static_cast<int>(I18n::Lang::EN));
    m_lang->setCurrentIndex(m_lang->findData(static_cast<int>(I18n::instance().language())));
    m_toolbar->addWidget(m_langLabel);
    m_toolbar->addWidget(m_lang);

    m_nav = new QListWidget;
    m_nav->setFixedWidth(200);
    m_nav->setIconSize(QSize(24, 24));
    m_nav->setFrameShape(QFrame::NoFrame);
    m_nav->setSpacing(2);
    const char* icons[] = {"go-home", "folder-sync", "view-list-details", "text-x-log", "office-chart-bar", "configure", "help-about"};
    for (const char* ic : icons) {
        auto* item = new QListWidgetItem(QIcon::fromTheme(QString::fromLatin1(ic)), QString());
        item->setSizeHint(QSize(180, 42));
        m_nav->addItem(item);
    }

    m_stack = new FadeStackedWidget;
    m_dashboard = new DashboardPage(m_mgr);
    m_profiles = new ProfilesPage(m_mgr);
    m_preview = new PreviewPage(m_mgr);
    m_log = new LogPage(m_mgr);
    m_history = new HistoryPage(m_mgr);
    m_settings = new SettingsPage(m_mgr);
    m_about = new AboutPage;
    for (QWidget* w : std::initializer_list<QWidget*>{m_dashboard, m_profiles, m_preview, m_log, m_history, m_settings, m_about})
        m_stack->addWidget(w);

    auto* central = new QWidget;
    auto* lay = new QHBoxLayout(central);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    lay->addWidget(m_nav);
    auto* sep = new QFrame;
    sep->setFrameShape(QFrame::VLine);
    sep->setFrameShadow(QFrame::Sunken);
    lay->addWidget(sep);
    lay->addWidget(m_stack, 1);
    setCentralWidget(central);

    m_statusLabel = new QLabel;
    m_versionLabel = new QLabel(QStringLiteral("v%1").arg(QStringLiteral(PROJECT_VERSION)));
    statusBar()->addWidget(m_statusLabel, 1);
    statusBar()->addPermanentWidget(m_versionLabel);

    connect(m_nav, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0)
            navigate(row);
    });
    connect(m_actSyncAll, &QAction::triggered, m_mgr, &SyncController::syncAll);
    connect(m_actNew, &QAction::triggered, this, [this] {
        navigate(PageProfiles);
        m_profiles->newProfile();
    });
    connect(m_actPause, &QAction::toggled, m_mgr, &SyncController::setAutomationPaused);
    connect(m_lang, &QComboBox::currentIndexChanged, this, &MainWindow::onLanguageIndexChanged);
    connect(m_dashboard, &DashboardPage::newProfileRequested, this, [this] {
        if (m_mgr->profiles().isEmpty() && runSetupWizard())
            return;
        navigate(PageProfiles);
        m_profiles->newProfile();
    });
    connect(m_dashboard, &DashboardPage::editProfileRequested, this, [this](const QUuid& id) {
        m_profiles->editProfile(id);
    });
    connect(m_dashboard, &DashboardPage::previewRequested, this, [this](const QUuid& id) {
        navigate(PagePreview);
        m_preview->startPreview(id);
    });
}

void MainWindow::buildTray()
{
    m_tray = new QSystemTrayIcon(appIcon(), this);
    m_trayMenu = new QMenu(this);
    m_trayOpen = m_trayMenu->addAction(QIcon::fromTheme(QStringLiteral("window")), QString());
    m_traySync = m_trayMenu->addAction(QIcon::fromTheme(QStringLiteral("view-refresh")), QString());
    m_trayPause = m_trayMenu->addAction(QIcon::fromTheme(QStringLiteral("media-playback-pause")), QString());
    m_trayPause->setCheckable(true);
    m_trayPause->setChecked(m_mgr->automationPaused());
    m_trayMenu->addSeparator();
    m_trayQuit = m_trayMenu->addAction(QIcon::fromTheme(QStringLiteral("application-exit")), QString());
    m_trayStop = m_trayMenu->addAction(QIcon::fromTheme(QStringLiteral("process-stop")), QString());
    m_tray->setContextMenu(m_trayMenu);

    connect(m_trayOpen, &QAction::triggered, this, &MainWindow::showAndRaise);
    connect(m_traySync, &QAction::triggered, m_mgr, &SyncController::syncAll);
    connect(m_trayPause, &QAction::toggled, m_mgr, &SyncController::setAutomationPaused);
    connect(m_trayQuit, &QAction::triggered, this, &MainWindow::quitApplication);
    connect(m_trayStop, &QAction::triggered, this, &MainWindow::quitAndStop);
    connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
            if (isVisible() && !isMinimized())
                hide();
            else
                showAndRaise();
        }
    });
    if (QSystemTrayIcon::isSystemTrayAvailable())
        m_tray->show();
}

void MainWindow::buildShortcuts()
{
    auto* f5 = new QShortcut(QKeySequence(Qt::Key_F5), this);
    connect(f5, &QShortcut::activated, m_mgr, &SyncController::syncAll);
    auto* ctrlN = new QShortcut(QKeySequence::New, this);
    connect(ctrlN, &QShortcut::activated, m_actNew, &QAction::trigger);
    auto* ctrlQ = new QShortcut(QKeySequence::Quit, this);
    connect(ctrlQ, &QShortcut::activated, this, &MainWindow::quitApplication);
    auto* ctrlL = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_L), this);
    connect(ctrlL, &QShortcut::activated, this, [this] { navigate(PageLog); });
    auto* esc = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Period), this);
    connect(esc, &QShortcut::activated, m_mgr, &SyncController::cancelCurrent);
    for (int i = 0; i < 6; ++i) {
        auto* sc = new QShortcut(QKeySequence(Qt::ALT | static_cast<Qt::Key>(Qt::Key_1 + i)), this);
        connect(sc, &QShortcut::activated, this, [this, i] { navigate(i); });
    }
}

void MainWindow::retranslateUi()
{
    setWindowTitle(QStringLiteral("OrangeSync v%1").arg(QStringLiteral(PROJECT_VERSION)));
    m_actSyncAll->setText(T("Sync all"));
    m_actSyncAll->setToolTip(T("Synchronize all enabled profiles (F5)"));
    m_actNew->setText(T("New profile"));
    m_actNew->setToolTip(T("Create a new profile (Ctrl+N)"));
    m_actPause->setText(T("Pause automation"));
    m_actPause->setToolTip(T("Temporarily stop schedules and live watchers"));
    m_langLabel->setText(T("Language:") + QLatin1Char(' '));
    m_lang->setToolTip(T("Switch the interface language immediately"));

    const QString names[] = {T("Dashboard"), T("Profiles"), T("Preview"), T("Log"), T("History"), T("Settings"), T("About / Support")};
    const QString tips[] = {T("Overview, progress and profile cards"), T("Add, edit, duplicate and delete profiles"),
                            T("Dry run: see what would change"), T("Event log"), T("Run history and transfer chart"), T("Application settings"),
                            T("About the author and project support")};
    for (int i = 0; i < m_nav->count(); ++i) {
        m_nav->item(i)->setText(names[i]);
        m_nav->item(i)->setToolTip(tips[i] + QStringLiteral("  (Alt+%1)").arg(i + 1));
    }

    m_trayOpen->setText(T("Open window"));
    m_traySync->setText(T("Synchronize all now"));
    m_trayPause->setText(T("Pause automation"));
    m_trayQuit->setText(T("Quit (synchronization keeps running)"));
    m_trayStop->setText(T("Quit and stop synchronization"));
    updateTray();
    updateStatusBar();
}

void MainWindow::navigate(int index)
{
    index = qBound(0, index, m_stack->count() - 1);
    if (m_nav->currentRow() != index) {
        QSignalBlocker b(m_nav);
        m_nav->setCurrentRow(index);
    }
    m_stack->fadeTo(index);
    QSettings().setValue(QStringLiteral("page"), index);
}

void MainWindow::onLanguageIndexChanged(int index)
{
    const auto lang = static_cast<I18n::Lang>(m_lang->itemData(index).toInt());
    I18n::instance().setLanguage(lang);
    m_mgr->setLanguage(lang == I18n::Lang::PL ? QStringLiteral("pl") : QStringLiteral("en"));
}

void MainWindow::updateStatusBar()
{
    QString text;
    const SyncProfile* cur = m_mgr->find(m_mgr->currentProfile());
    if (!m_mgr->isConnected()) {
        m_statusLabel->setText(T("Connecting to the background service..."));
        updateTray();
        return;
    }
    switch (m_mgr->state()) {
    case SyncController::State::Scanning:
        text = T("Scanning: %1").arg(cur ? cur->name : QString());
        break;
    case SyncController::State::Syncing:
        text = T("Synchronizing: %1").arg(cur ? cur->name : QString());
        break;
    case SyncController::State::Paused:
        text = T("Transfer paused: %1").arg(cur ? cur->name : QString());
        break;
    case SyncController::State::Idle: {
        int enabled = 0;
        int offline = 0;
        for (const SyncProfile& p : m_mgr->profiles()) {
            if (!p.enabled)
                continue;
            ++enabled;
            if (m_mgr->statusOf(p.id) == ProfileStatus::Offline)
                ++offline;
        }
        text = T("Idle - %1 active profile(s)").arg(enabled);
        if (offline > 0)
            text += QStringLiteral(" \u2022 ") + T("%1 offline").arg(offline);
        if (m_mgr->automationPaused())
            text += QStringLiteral(" \u2022 ") + T("automation paused");
        break;
    }
    }
    m_statusLabel->setText(text);
    updateTray();
}

void MainWindow::updateTray()
{
    if (!m_tray)
        return;
    QString tip = QStringLiteral("OrangeSync v%1").arg(QStringLiteral(PROJECT_VERSION));
    switch (m_mgr->state()) {
    case SyncController::State::Scanning: tip += QStringLiteral("\n") + T("Scanning..."); break;
    case SyncController::State::Syncing: tip += QStringLiteral("\n") + T("Synchronizing..."); break;
    case SyncController::State::Paused: tip += QStringLiteral("\n") + T("Transfer paused"); break;
    case SyncController::State::Idle:
        tip += QStringLiteral("\n") + (m_mgr->automationPaused() ? T("Automation paused") : T("Idle"));
        break;
    }
    m_tray->setToolTip(tip);
    QSignalBlocker b(m_trayPause);
    m_trayPause->setChecked(m_mgr->automationPaused());
}

void MainWindow::notify(const QString& title, const QString& text, bool isError)
{
    if (!QSettings().value(QStringLiteral("notifications"), true).toBool())
        return;
    QStringList actions{QStringLiteral("default"), T("Open")};
    if (isError)
        actions << QStringLiteral("log") << T("Show log");
    if (m_notifier->send(title, text, isError, actions))
        return;
    if (m_tray && m_tray->isVisible())
        m_tray->showMessage(title, text, isError ? QSystemTrayIcon::Warning : QSystemTrayIcon::Information, 8000);
}

void MainWindow::onConflict(const QUuid&, const PlanItem& item)
{
    QDialog dlg(this);
    dlg.setWindowTitle(T("File conflict"));
    dlg.setModal(true);
    auto* lay = new QVBoxLayout(&dlg);
    auto* info = new QLabel(
        T("The file \"%1\" was changed on both sides.\n\nLocal:   %2, %3\nRemote: %4, %5")
            .arg(item.rel, humanSize(item.lsize), humanDate(QDateTime::fromMSecsSinceEpoch(item.lmtime)),
                 humanSize(item.rsize), humanDate(QDateTime::fromMSecsSinceEpoch(item.rmtime))));
    info->setWordWrap(true);
    info->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* all = new QCheckBox(T("Apply this choice to all remaining conflicts"));
    lay->addWidget(info);
    lay->addWidget(all);

    SyncWorker::ConflictAnswer answer = SyncWorker::ConflictAnswer::Skip;
    auto* row = new QHBoxLayout;
    const auto addButton = [&](const QString& label, SyncWorker::ConflictAnswer a) {
        auto* b = new QPushButton(label);
        row->addWidget(b);
        connect(b, &QPushButton::clicked, &dlg, [&dlg, &answer, a] {
            answer = a;
            dlg.accept();
        });
    };
    addButton(T("Keep local"), SyncWorker::ConflictAnswer::Local);
    addButton(T("Keep remote"), SyncWorker::ConflictAnswer::Remote);
    addButton(T("Keep both"), SyncWorker::ConflictAnswer::Both);
    addButton(T("Skip"), SyncWorker::ConflictAnswer::Skip);
    lay->addLayout(row);

    showAndRaise();
    dlg.exec();
    m_mgr->answerConflict(answer, all->isChecked());
}

void MainWindow::showMinimizedToTray()
{
    if (m_tray && m_tray->isVisible())
        hide();
    else
        showMinimized();
}

void MainWindow::showAndRaise()
{
    show();
    setWindowState((windowState() & ~Qt::WindowMinimized) | Qt::WindowActive);
    raise();
    activateWindow();
}

void MainWindow::quitApplication()
{
    // Only the window goes away; the service carries on with schedules, watchers and running jobs.
    m_quitting = true;
    close();
    qApp->quit();
}

void MainWindow::quitAndStop()
{
    if (m_mgr->isBusy()) {
        const auto answer = QMessageBox::question(this, T("Quit OrangeSync"),
                                                  T("A synchronization is running. Abort it and quit?"));
        if (answer != QMessageBox::Yes)
            return;
        m_mgr->cancelCurrent();
    }
    m_mgr->stopService();
    quitApplication();
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    QSettings s;
    s.setValue(QStringLiteral("geometry"), saveGeometry());
    const bool toTray = s.value(QStringLiteral("closeToTray"), true).toBool() && m_tray && m_tray->isVisible();
    if (!m_quitting && toTray) {
        hide();
        event->ignore();
        if (!m_trayHintShown) {
            m_trayHintShown = true;
            notify(T("OrangeSync is still running"),
                   T("The window moved to the system tray. Synchronization runs in the background service."), false);
        }
        return;
    }
    event->accept();
    if (!m_quitting)
        qApp->quit();
}

bool MainWindow::runSetupWizard()
{
    SetupWizard wizard(this);
    if (wizard.exec() != QDialog::Accepted)
        return false;
    const SyncProfile created = wizard.profile();
    m_mgr->addProfile(created);
    if (!wizard.password().isEmpty()) {
        Credentials::instance().storePassword(created.id, wizard.password(), [this](bool ok, const QString& error) {
            if (!ok)
                QMessageBox::warning(this, T("Wallet"), T("The password could not be saved in the wallet: %1").arg(error));
        });
    }
    navigate(PageDashboard);
    return true;
}

void MainWindow::handleCommand(const Ipc::Command& command)
{
    using Kind = Ipc::Command::Kind;
    if (command.kind == Kind::Show) {
        if (!command.argument.isEmpty())
            qputenv("XDG_ACTIVATION_TOKEN", command.argument.toUtf8());
        showAndRaise();
        return;
    }
    if (command.kind == Kind::ShowLog) {
        if (!command.argument.isEmpty())
            qputenv("XDG_ACTIVATION_TOKEN", command.argument.toUtf8());
        showAndRaise();
        navigate(PageLog);
        return;
    }
    const bool byPath = command.kind == Kind::SyncPath;
    const QUuid id = byPath ? m_mgr->profileForPath(command.argument) : m_mgr->profileByName(command.argument);
    const SyncProfile* p = m_mgr->find(id);
    if (!p) {
        notify(QStringLiteral("OrangeSync"),
               byPath ? T("No OrangeSync profile covers this folder: %1").arg(command.argument)
                      : T("There is no profile named \"%1\"").arg(command.argument),
               true);
        return;
    }
    if (p->enabled)
        notify(QStringLiteral("OrangeSync"), T("Synchronization requested: %1").arg(p->name), false);
    else
        notify(QStringLiteral("OrangeSync"), T("Profile \"%1\" is disabled").arg(p->name), true);
    m_mgr->syncNow(id);
}
