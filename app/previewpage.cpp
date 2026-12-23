// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "pages.hpp"

#include "i18n.hpp"
#include "controller.hpp"
#include "widgets.hpp"

#include <QAbstractItemView>
#include <QComboBox>
#include <QFont>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {

QString kindText(PlanItem::Kind k, bool isDir)
{
    switch (k) {
    case PlanItem::Kind::New: return T("Copy");
    case PlanItem::Kind::Update: return T("Update");
    case PlanItem::Kind::Delete: return T("Delete");
    case PlanItem::Kind::MkDir: return T("Create folder");
    case PlanItem::Kind::Conflict: return T("Conflict");
    case PlanItem::Kind::Skip: return isDir ? T("Skip (folder)") : T("Skip");
    }
    return {};
}

QColor kindColor(PlanItem::Kind k)
{
    switch (k) {
    case PlanItem::Kind::New:
    case PlanItem::Kind::MkDir: return QColor(0x43, 0xA0, 0x47);
    case PlanItem::Kind::Update: return QColor(0x1E, 0x88, 0xE5);
    case PlanItem::Kind::Delete: return QColor(0xE5, 0x39, 0x35);
    case PlanItem::Kind::Conflict: return QColor(0xFB, 0x8C, 0x00);
    case PlanItem::Kind::Skip: return QColor(0x9E, 0x9E, 0x9E);
    }
    return {};
}

QString dirText(PlanItem::Dir d)
{
    switch (d) {
    case PlanItem::Dir::ToRemote: return QStringLiteral("\u2192 ") + T("remote");
    case PlanItem::Dir::ToLocal: return QStringLiteral("\u2190 ") + T("local");
    case PlanItem::Dir::Both: return QStringLiteral("\u21C4");
    case PlanItem::Dir::None: return QStringLiteral("-");
    }
    return {};
}

} // namespace

PreviewPage::PreviewPage(SyncController* mgr, QWidget* parent)
    : QWidget(parent)
    , m_mgr(mgr)
{
    m_title = new QLabel;
    QFont tf = m_title->font();
    tf.setBold(true);
    tf.setPointSizeF(tf.pointSizeF() * 1.5);
    m_title->setFont(tf);

    m_profileLabel = new QLabel;
    m_profile = new QComboBox;
    m_profile->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_filterLabel = new QLabel;
    m_filter = new QComboBox;
    m_scan = new QPushButton(QIcon::fromTheme(QStringLiteral("system-search")), QString());
    m_run = new QPushButton(QIcon::fromTheme(QStringLiteral("media-playback-start")), QString());
    m_run->setEnabled(false);

    auto* bar = new QHBoxLayout;
    bar->addWidget(m_profileLabel);
    bar->addWidget(m_profile, 1);
    bar->addWidget(m_scan);
    bar->addSpacing(16);
    bar->addWidget(m_filterLabel);
    bar->addWidget(m_filter);
    bar->addStretch(0);
    bar->addWidget(m_run);

    m_summary = new QLabel;
    m_summary->setWordWrap(true);
    m_busy = new QProgressBar;
    m_busy->setRange(0, 0);
    m_busy->setTextVisible(false);
    m_busy->setMaximumHeight(6);
    m_busy->hide();

    m_table = new QTableWidget(0, 5);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setAlternatingRowColors(true);
    m_table->verticalHeader()->hide();
    m_table->setShowGrid(false);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(20, 16, 20, 12);
    root->setSpacing(10);
    root->addWidget(m_title);
    root->addLayout(bar);
    root->addWidget(m_busy);
    root->addWidget(m_summary);
    root->addWidget(m_table, 1);

    connect(m_scan, &QPushButton::clicked, this, [this] {
        const QUuid id = selectedId();
        if (!id.isNull())
            startPreview(id);
    });
    connect(m_run, &QPushButton::clicked, this, &PreviewPage::runNow);
    connect(m_filter, &QComboBox::currentIndexChanged, this, [this] { fill(); });
    connect(m_profile, &QComboBox::currentIndexChanged, this, [this] {
        if (m_hasPlan && m_planFor != selectedId()) {
            m_hasPlan = false;
            m_items.clear();
            m_run->setEnabled(false);
            fill();
        }
    });
    connect(m_mgr, &SyncController::profilesChanged, this, &PreviewPage::populateProfiles);
    connect(m_mgr, &SyncController::planReady, this, [this](const QUuid& id, const QList<PlanItem>& items, const PlanStats& st) {
        m_planFor = id;
        m_items = items;
        m_stats = st;
        m_hasPlan = true;
        const int idx = m_profile->findData(id.toString(QUuid::WithoutBraces));
        if (idx >= 0)
            m_profile->setCurrentIndex(idx);
        fill();
    });
    connect(m_mgr, &SyncController::jobFinished, this, [this](const SyncResult& res) {
        if (res.dryRun) {
            setBusy(false);
            if (res.remoteUnavailable || !res.ok) {
                m_hasPlan = false;
                m_items.clear();
                fill();
                m_summary->setText(res.message);
            }
        } else if (res.id == m_planFor) {
            m_hasPlan = false;
            m_items.clear();
            m_run->setEnabled(false);
            fill();
        }
    });
    // The service may report "idle" only after the plan has arrived.
    connect(m_mgr, &SyncController::stateChanged, this, &PreviewPage::updateRunButton);
    // A plan from before the service went away must not be executed, and its scan will never finish.
    connect(m_mgr, &SyncController::connectionChanged, this, [this](bool connected) {
        if (connected)
            return;
        m_hasPlan = false;
        m_items.clear();
        setBusy(false);
        fill();
    });
    connect(&I18n::instance(), &I18n::languageChanged, this, &PreviewPage::retranslateUi);

    populateProfiles();
    retranslateUi();
}

QUuid PreviewPage::selectedId() const
{
    return QUuid::fromString(m_profile->currentData().toString());
}

void PreviewPage::populateProfiles()
{
    const QUuid keep = selectedId();
    m_profile->blockSignals(true);
    m_profile->clear();
    for (const SyncProfile& p : m_mgr->profiles())
        m_profile->addItem(p.name, p.id.toString(QUuid::WithoutBraces));
    const int idx = m_profile->findData(keep.toString(QUuid::WithoutBraces));
    m_profile->setCurrentIndex(idx >= 0 ? idx : (m_profile->count() > 0 ? 0 : -1));
    m_profile->blockSignals(false);
    m_scan->setEnabled(m_profile->count() > 0);
}

void PreviewPage::retranslateUi()
{
    m_title->setText(T("Preview of changes (dry run)"));
    m_profileLabel->setText(T("Profile:"));
    m_filterLabel->setText(T("Show:"));
    m_scan->setText(T("Scan"));
    m_scan->setToolTip(T("Compare both sides and list what would happen - nothing is copied or deleted"));
    m_run->setText(T("Synchronize now"));
    m_run->setToolTip(T("Run the real synchronization for this profile"));

    const int cur = m_filter->currentIndex();
    m_filter->blockSignals(true);
    m_filter->clear();
    m_filter->addItem(T("All"), -1);
    m_filter->addItem(T("Copy"), static_cast<int>(PlanItem::Kind::New));
    m_filter->addItem(T("Update"), static_cast<int>(PlanItem::Kind::Update));
    m_filter->addItem(T("Delete"), static_cast<int>(PlanItem::Kind::Delete));
    m_filter->addItem(T("Conflict"), static_cast<int>(PlanItem::Kind::Conflict));
    m_filter->addItem(T("Skip"), static_cast<int>(PlanItem::Kind::Skip));
    m_filter->setCurrentIndex(qMax(0, cur));
    m_filter->blockSignals(false);

    m_table->setHorizontalHeaderLabels({T("Action"), T("Direction"), T("Path"), T("Size"), T("Reason")});
    fill();
}

void PreviewPage::setBusy(bool busy)
{
    m_busy->setVisible(busy);
    m_scan->setEnabled(!busy && m_profile->count() > 0);
    if (busy)
        m_run->setEnabled(false);
}

void PreviewPage::startPreview(const QUuid& id)
{
    const int idx = m_profile->findData(id.toString(QUuid::WithoutBraces));
    if (idx >= 0)
        m_profile->setCurrentIndex(idx);
    m_hasPlan = false;
    m_items.clear();
    fill();
    m_summary->setText(T("Scanning..."));
    setBusy(true);
    m_mgr->preview(id);
}

void PreviewPage::runNow()
{
    if (!m_hasPlan)
        return;
    const QUuid planFor = m_planFor;
    const bool guard = m_stats.guardTripped;
    if (m_stats.deleted > 0) {
        const QString question = guard
            ? T("This synchronization will delete %1 item(s) - far more than the safety limit allows. Really continue?")
                  .arg(m_stats.deleted)
            : T("This synchronization will delete %1 item(s). Continue?").arg(m_stats.deleted);
        const auto answer = QMessageBox::warning(this, T("Confirm deletions"), question,
                                                 QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
        // The plan can be gone by now (service restarted while the question was open).
        if (answer != QMessageBox::Yes || !m_hasPlan || m_planFor != planFor)
            return;
    }
    if (guard)
        m_mgr->syncNowForced(m_planFor);
    else
        m_mgr->syncNow(m_planFor);
}

void PreviewPage::fill()
{
    m_table->setRowCount(0);
    if (!m_hasPlan) {
        if (!m_busy->isVisible())
            m_summary->setText(T("Choose a profile and press Scan to see what would change."));
        m_run->setEnabled(false);
        return;
    }
    const int filter = m_filter->currentData().toInt();
    int shown = 0;
    m_table->setRowCount(static_cast<int>(m_items.size()));
    for (const PlanItem& it : std::as_const(m_items)) {
        if (filter >= 0 && static_cast<int>(it.kind) != filter)
            continue;
        const int row = shown++;
        auto* action = new QTableWidgetItem(kindText(it.kind, it.isDir));
        action->setForeground(kindColor(it.kind));
        QFont f = action->font();
        f.setBold(true);
        action->setFont(f);
        m_table->setItem(row, 0, action);
        m_table->setItem(row, 1, new QTableWidgetItem(dirText(it.dir)));
        auto* path = new QTableWidgetItem((it.isDir ? QStringLiteral("\U0001F4C1 ") : QString()) + it.rel);
        path->setToolTip(it.rel);
        m_table->setItem(row, 2, path);
        auto* size = new QTableWidgetItem(it.isDir ? QStringLiteral("-") : humanSize(it.size > 0 ? it.size : qMax(it.lsize, it.rsize)));
        size->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_table->setItem(row, 3, size);
        m_table->setItem(row, 4, new QTableWidgetItem(it.reason));
    }
    m_table->setRowCount(shown);

    QString text = T("%1 to copy, %2 to update, %3 to delete, %4 conflicts, %5 skipped, %6 unchanged - transfer size: %7")
                           .arg(m_stats.newFiles + m_stats.dirs)
                           .arg(m_stats.updated)
                           .arg(m_stats.deleted)
                           .arg(m_stats.conflicts)
                           .arg(m_stats.skipped)
                           .arg(m_stats.unchanged)
                           .arg(humanSize(m_stats.bytes));
    if (m_stats.guardTripped)
        text += QStringLiteral("\n") + T("Warning: this plan deletes an unusually large share of the files (safety limit exceeded). Automatic runs will block it.");
    if (!m_stats.spaceProblem.isEmpty())
        text += QStringLiteral("\n") + m_stats.spaceProblem;
    m_summary->setText(text);
    updateRunButton();
}

void PreviewPage::updateRunButton()
{
    const int actionable = m_stats.newFiles + m_stats.updated + m_stats.deleted + m_stats.dirs + m_stats.conflicts;
    m_run->setEnabled(m_hasPlan && actionable > 0 && m_mgr->isConnected() && !m_mgr->isBusy()
                      && m_stats.spaceProblem.isEmpty());
}
