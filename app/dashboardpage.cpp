// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "pages.hpp"

#include "i18n.hpp"
#include "mountinfo.hpp"
#include "controller.hpp"
#include "widgets.hpp"

#include <QFont>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

DashboardPage::DashboardPage(SyncController* mgr, QWidget* parent)
    : QWidget(parent)
    , m_mgr(mgr)
{
    m_spinner = new SpinnerWidget;
    m_title = new QLabel;
    QFont tf = m_title->font();
    tf.setBold(true);
    tf.setPointSizeF(tf.pointSizeF() * 1.5);
    m_title->setFont(tf);
    m_subtitle = new QLabel;
    m_subtitle->setForegroundRole(QPalette::PlaceholderText);
    m_syncAll = new QPushButton(QIcon::fromTheme(QStringLiteral("view-refresh")), QString());

    auto* titles = new QVBoxLayout;
    titles->setSpacing(2);
    titles->addWidget(m_title);
    titles->addWidget(m_subtitle);
    auto* header = new QHBoxLayout;
    header->addWidget(m_spinner);
    header->addSpacing(8);
    header->addLayout(titles, 1);
    header->addWidget(m_syncAll, 0, Qt::AlignVCenter);

    // ---- transfer box ----
    m_transferBox = new QGroupBox;
    m_bar = new SmoothProgressBar;
    m_file = new ElidedLabel;
    m_speed = new QLabel;
    m_eta = new QLabel;
    m_count = new QLabel;
    m_bytes = new QLabel;
    m_pause = new QPushButton(QIcon::fromTheme(QStringLiteral("media-playback-pause")), QString());
    m_cancel = new QPushButton(QIcon::fromTheme(QStringLiteral("process-stop")), QString());
    auto* stats = new QHBoxLayout;
    stats->addWidget(m_speed);
    stats->addSpacing(16);
    stats->addWidget(m_eta);
    stats->addSpacing(16);
    stats->addWidget(m_count);
    stats->addSpacing(16);
    stats->addWidget(m_bytes, 1);
    stats->addWidget(m_pause);
    stats->addWidget(m_cancel);
    auto* tl = new QVBoxLayout(m_transferBox);
    tl->addWidget(m_file);
    tl->addWidget(m_bar);
    tl->addLayout(stats);
    m_transferBox->hide();

    // ---- cards ----
    m_profilesTitle = new QLabel;
    QFont pf = m_profilesTitle->font();
    pf.setBold(true);
    pf.setPointSizeF(pf.pointSizeF() * 1.15);
    m_profilesTitle->setFont(pf);

    auto* container = new QWidget;
    m_cardsLayout = new QVBoxLayout(container);
    m_cardsLayout->setContentsMargins(0, 0, 6, 0);
    m_cardsLayout->setSpacing(10);
    m_cardsLayout->addStretch(1);
    m_scroll = new QScrollArea;
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setWidget(container);

    m_empty = new QWidget;
    m_emptyLabel = new QLabel;
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    m_emptyLabel->setWordWrap(true);
    m_emptyLabel->setForegroundRole(QPalette::PlaceholderText);
    m_emptyButton = new QPushButton(QIcon::fromTheme(QStringLiteral("list-add")), QString());
    auto* el = new QVBoxLayout(m_empty);
    el->addStretch(1);
    el->addWidget(m_emptyLabel);
    el->addWidget(m_emptyButton, 0, Qt::AlignHCenter);
    el->addStretch(1);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(20, 16, 20, 12);
    root->setSpacing(12);
    root->addLayout(header);
    root->addWidget(m_transferBox);
    root->addWidget(m_profilesTitle);
    root->addWidget(m_scroll, 1);
    root->addWidget(m_empty, 1);

    connect(m_syncAll, &QPushButton::clicked, m_mgr, &SyncController::syncAll);
    connect(m_pause, &QPushButton::clicked, this, [this] { m_mgr->setTransferPaused(!m_mgr->transferPaused()); });
    connect(m_cancel, &QPushButton::clicked, m_mgr, &SyncController::cancelCurrent);
    connect(m_emptyButton, &QPushButton::clicked, this, &DashboardPage::newProfileRequested);

    connect(m_mgr, &SyncController::profilesChanged, this, &DashboardPage::rebuildCards);
    connect(m_mgr, &SyncController::statusChanged, this, &DashboardPage::refreshCard);
    connect(m_mgr, &SyncController::stateChanged, this, &DashboardPage::updateState);
    connect(m_mgr, &SyncController::automationChanged, this, [this] { updateState(); });
    connect(m_mgr, &SyncController::jobFinished, this, [this] { refreshAllCards(); });
    connect(m_mgr, &SyncController::progress, this, &DashboardPage::onProgress);
    connect(&I18n::instance(), &I18n::languageChanged, this, &DashboardPage::retranslateUi);

    retranslateUi();
    rebuildCards();
}

void DashboardPage::retranslateUi()
{
    m_syncAll->setText(T("Sync all"));
    m_syncAll->setToolTip(T("Synchronize all enabled profiles one after another (F5)"));
    m_transferBox->setTitle(T("Current transfer"));
    m_pause->setText(m_mgr->transferPaused() ? T("Resume") : T("Pause"));
    m_pause->setToolTip(T("Pause or resume the transfer"));
    m_cancel->setText(T("Abort"));
    m_cancel->setToolTip(T("Stop immediately - partially copied files are removed"));
    m_profilesTitle->setText(T("Profiles"));
    m_emptyLabel->setText(T("No profiles yet.\nCreate a pair of folders (local source and Samba share on your Orange Pi 5B) to get started."));
    m_emptyButton->setText(T("Create first profile"));
    updateState();
    refreshAllCards();
}

void DashboardPage::rebuildCards()
{
    const auto& profiles = m_mgr->profiles();
    QSet<QUuid> wanted;
    for (const SyncProfile& p : profiles)
        wanted.insert(p.id);

    for (auto it = m_cards.begin(); it != m_cards.end();) {
        if (!wanted.contains(it.key())) {
            it.value()->deleteLater();
            it = m_cards.erase(it);
        } else {
            ++it;
        }
    }
    int pos = 0;
    for (const SyncProfile& p : profiles) {
        ProfileCard* card = m_cards.value(p.id, nullptr);
        if (!card) {
            card = new ProfileCard(p.id);
            connect(card, &ProfileCard::syncRequested, m_mgr, &SyncController::syncNow);
            connect(card, &ProfileCard::previewRequested, this, &DashboardPage::previewRequested);
            connect(card, &ProfileCard::editRequested, this, &DashboardPage::editProfileRequested);
            connect(card, &ProfileCard::enabledToggled, m_mgr, &SyncController::setProfileEnabled);
            m_cards.insert(p.id, card);
        }
        m_cardsLayout->insertWidget(pos++, card);
    }
    const bool empty = profiles.isEmpty();
    m_scroll->setVisible(!empty);
    m_profilesTitle->setVisible(!empty);
    m_empty->setVisible(empty);
    m_syncAll->setEnabled(!empty);
    refreshAllCards();
    updateState();
}

void DashboardPage::refreshCard(const QUuid& id)
{
    ProfileCard* card = m_cards.value(id, nullptr);
    const SyncProfile* p = m_mgr->find(id);
    if (!card || !p)
        return;
    QString mountText;
    const MountInfo mi = p->backend == Backend::RsyncSsh ? MountInfo{} : queryMount(p->resolvedRemotePath());
    if (p->backend == Backend::RsyncSsh)
        mountText = T("rsync over SSH");
    else if (mi.mounted)
        mountText = T("Mounted: %1 (%2)").arg(mi.device, mi.fsType);
    else
        mountText = T("Not on a mounted network share");
    card->refresh(*p, m_mgr->statusOf(id), m_mgr->lastErrorOf(id), mountText);
}

void DashboardPage::refreshAllCards()
{
    for (const SyncProfile& p : m_mgr->profiles())
        refreshCard(p.id);
}

void DashboardPage::updateState()
{
    const auto st = m_mgr->state();
    const bool busy = st != SyncController::State::Idle;
    m_transferBox->setVisible(busy);
    m_pause->setText(m_mgr->transferPaused() ? T("Resume") : T("Pause"));
    m_pause->setIcon(QIcon::fromTheme(m_mgr->transferPaused() ? QStringLiteral("media-playback-start")
                                                              : QStringLiteral("media-playback-pause")));
    m_pause->setEnabled(busy && !m_mgr->currentIsPreview());
    m_syncAll->setEnabled(!m_mgr->profiles().isEmpty());

    QString name;
    if (const SyncProfile* p = m_mgr->find(m_mgr->currentProfile()))
        name = p->name;

    switch (st) {
    case SyncController::State::Scanning:
        m_spinner->setMode(SpinnerWidget::Mode::Active);
        m_title->setText(T("Scanning for changes"));
        m_subtitle->setText(name);
        m_bar->setBusy(true);
        m_file->setText(T("Comparing both sides..."));
        m_speed->clear();
        m_eta->clear();
        m_count->clear();
        m_bytes->clear();
        break;
    case SyncController::State::Syncing:
        m_spinner->setMode(SpinnerWidget::Mode::Active);
        m_title->setText(T("Synchronizing"));
        m_subtitle->setText(name);
        break;
    case SyncController::State::Paused:
        m_spinner->setMode(SpinnerWidget::Mode::Paused);
        m_title->setText(T("Transfer paused"));
        m_subtitle->setText(name);
        break;
    case SyncController::State::Idle: {
        m_bar->resetBar();
        bool anyError = false;
        bool anyOffline = false;
        for (const SyncProfile& p : m_mgr->profiles()) {
            const ProfileStatus s = m_mgr->statusOf(p.id);
            anyError = anyError || s == ProfileStatus::Error;
            anyOffline = anyOffline || s == ProfileStatus::Offline;
        }
        if (anyError) {
            m_spinner->setMode(SpinnerWidget::Mode::Error);
            m_title->setText(T("Attention needed"));
            m_subtitle->setText(T("At least one profile finished with an error - see the log."));
        } else if (anyOffline) {
            m_spinner->setMode(SpinnerWidget::Mode::Offline);
            m_title->setText(T("Waiting for the remote"));
            m_subtitle->setText(T("The server is offline. Pending jobs will run automatically when it is back."));
        } else {
            m_spinner->setMode(SpinnerWidget::Mode::Idle);
            m_title->setText(T("All up to date"));
            m_subtitle->setText(m_mgr->automationPaused() ? T("Automation is paused.") : T("Ready - automation is active."));
        }
        break;
    }
    }
}

void DashboardPage::onProgress(const QUuid&, qint64 done, qint64 total, double bps, qint64 eta, const QString& file,
                               int index, int count)
{
    if (m_mgr->state() == SyncController::State::Scanning)
        return;
    if (m_bar->maximum() == 0)
        m_bar->resetBar();
    m_bar->setFraction(total > 0 ? static_cast<double>(done) / static_cast<double>(total) : 0.0);
    m_file->setText(file);
    m_file->setToolTip(file);
    m_speed->setText(T("Speed: %1/s").arg(humanSize(static_cast<qint64>(bps))));
    m_eta->setText(T("ETA: %1").arg(humanDuration(eta)));
    m_count->setText(T("File %1 of %2").arg(index).arg(count));
    m_bytes->setText(QStringLiteral("%1 / %2").arg(humanSize(done), humanSize(total)));
}
