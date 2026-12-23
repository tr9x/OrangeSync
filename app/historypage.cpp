// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "pages.hpp"

#include "i18n.hpp"
#include "controller.hpp"

#include <QComboBox>
#include <QFont>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QTableWidget>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>

namespace {
constexpr int kRanges[] = {7, 30, 90};
const QColor kOk(0x43, 0xA0, 0x47);
const QColor kFailed(0xE5, 0x39, 0x35);
} // namespace

// ------------------------------------------------------------------ chart

HistoryChart::HistoryChart(QWidget* parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void HistoryChart::setData(const QList<HistoryDay>& days)
{
    m_days = days;
    m_hover = -1;
    update();
}

QRect HistoryChart::plotRect() const
{
    return rect().adjusted(64, 12, -12, -30);
}

int HistoryChart::dayAt(int x) const
{
    const QRect r = plotRect();
    if (m_days.isEmpty() || x < r.left() || x >= r.right())
        return -1;
    return qBound(0, (x - r.left()) * static_cast<int>(m_days.size()) / qMax(1, r.width()), static_cast<int>(m_days.size()) - 1);
}

void HistoryChart::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette pal = palette();
    const QRect r = plotRect();
    const QColor text = pal.color(QPalette::WindowText);
    QColor grid = text;
    grid.setAlpha(40);

    qint64 maxBytes = 0;
    for (const HistoryDay& d : m_days)
        maxBytes = std::max(maxBytes, d.bytes);

    p.setPen(grid);
    for (int i = 0; i <= 4; ++i) {
        const int y = r.bottom() - i * r.height() / 4;
        p.drawLine(r.left(), y, r.right(), y);
    }
    QFont f = font();
    f.setPointSizeF(f.pointSizeF() * 0.85);
    p.setFont(f);
    p.setPen(text);
    for (int i = 0; i <= 4; ++i) {
        const int y = r.bottom() - i * r.height() / 4;
        const qint64 v = maxBytes * i / 4;
        p.drawText(QRect(0, y - 9, r.left() - 6, 18), Qt::AlignRight | Qt::AlignVCenter, humanSize(v));
    }

    if (m_days.isEmpty())
        return;
    const double slot = static_cast<double>(r.width()) / static_cast<double>(m_days.size());
    const double barW = std::max(2.0, slot * 0.7);
    for (int i = 0; i < m_days.size(); ++i) {
        const HistoryDay& d = m_days[i];
        const double x = r.left() + i * slot + (slot - barW) / 2.0;
        QColor c = d.failedRuns > 0 ? kFailed : kOk;
        if (d.runs == 0)
            c = Qt::transparent;
        if (i == m_hover)
            c = c.lighter(125);
        if (d.runs > 0) {
            // Days with only empty runs still get a thin stub so that they are visible.
            const double h = maxBytes > 0 ? static_cast<double>(r.height()) * static_cast<double>(d.bytes) / static_cast<double>(maxBytes) : 0.0;
            const double bh = std::max(3.0, h);
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            p.drawRoundedRect(QRectF(x, r.bottom() - bh, barW, bh), 2, 2);
        }
    }

    // Date labels: first, middle and last day.
    p.setPen(text);
    const int idx[] = {0, static_cast<int>(m_days.size()) / 2, static_cast<int>(m_days.size()) - 1};
    for (int k = 0; k < 3; ++k) {
        const int i = idx[k];
        if (k > 0 && i == idx[k - 1])
            continue;
        const double cx = r.left() + (i + 0.5) * slot;
        const QRect lr(static_cast<int>(cx) - 40, r.bottom() + 6, 80, 18);
        p.drawText(lr, Qt::AlignHCenter | Qt::AlignTop, m_days[i].day.toString(QStringLiteral("dd.MM")));
    }
}

void HistoryChart::mouseMoveEvent(QMouseEvent* e)
{
    const int i = dayAt(static_cast<int>(e->position().x()));
    if (i != m_hover) {
        m_hover = i;
        update();
    }
    if (i >= 0) {
        const HistoryDay& d = m_days[i];
        QToolTip::showText(e->globalPosition().toPoint(),
                           T("%1: %2 transferred in %3 runs (%4 failed)")
                               .arg(QLocale().toString(d.day, QLocale::ShortFormat), humanSize(d.bytes))
                               .arg(d.runs)
                               .arg(d.failedRuns),
                           this);
    } else {
        QToolTip::hideText();
    }
}

void HistoryChart::leaveEvent(QEvent*)
{
    m_hover = -1;
    update();
}

// ------------------------------------------------------------------ page

HistoryPage::HistoryPage(SyncController* mgr, QWidget* parent)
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
    m_rangeLabel = new QLabel;
    m_range = new QComboBox;
    m_summary = new QLabel;
    m_summary->setWordWrap(true);
    m_chart = new HistoryChart;
    m_table = new QTableWidget(0, 8);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setAlternatingRowColors(true);
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_clear = new QPushButton(QIcon::fromTheme(QStringLiteral("edit-clear-history")), QString());

    auto* top = new QHBoxLayout;
    top->addWidget(m_title, 1);
    top->addWidget(m_profileLabel);
    top->addWidget(m_profile);
    top->addWidget(m_rangeLabel);
    top->addWidget(m_range);
    auto* bottom = new QHBoxLayout;
    bottom->addWidget(m_summary, 1);
    bottom->addWidget(m_clear);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(18, 16, 18, 12);
    root->addLayout(top);
    root->addWidget(m_chart, 2);
    root->addLayout(bottom);
    root->addWidget(m_table, 3);

    connect(m_profile, &QComboBox::currentIndexChanged, this, [this] { refresh(); });
    connect(m_range, &QComboBox::currentIndexChanged, this, [this] { refresh(); });
    connect(m_mgr, &SyncController::jobFinished, this, [this] { refresh(); });
    connect(m_mgr, &SyncController::profilesChanged, this, [this] { rebuildProfiles(); });
    connect(m_clear, &QPushButton::clicked, this, [this] {
        const QUuid id = m_profile->currentData().toUuid();
        const QString what = id.isNull() ? T("all profiles") : m_profile->currentText();
        if (QMessageBox::question(this, T("Clear history"), T("Delete the run history of %1?").arg(what))
            != QMessageBox::Yes)
            return;
        if (id.isNull()) {
            for (const SyncProfile& p : m_mgr->profiles())
                History::remove(p.id);
        } else {
            History::remove(id);
        }
        refresh();
    });
    connect(&I18n::instance(), &I18n::languageChanged, this, &HistoryPage::retranslateUi);
    retranslateUi();
}

void HistoryPage::retranslateUi()
{
    m_title->setText(T("History"));
    m_profileLabel->setText(T("Profile:"));
    m_rangeLabel->setText(T("Period:"));
    m_clear->setText(T("Clear history"));
    m_clear->setToolTip(T("Delete the saved run history"));
    const int rangeIndex = m_range->currentIndex();
    m_range->blockSignals(true);
    m_range->clear();
    for (int days : kRanges)
        m_range->addItem(T("Last %1 days").arg(days), days);
    m_range->setCurrentIndex(rangeIndex >= 0 ? rangeIndex : 1);
    m_range->blockSignals(false);
    m_table->setHorizontalHeaderLabels({T("Time"), T("Profile"), T("Result"), T("New"), T("Updated"), T("Deleted"),
                                        T("Errors"), T("Transferred")});
    rebuildProfiles();
}

void HistoryPage::rebuildProfiles()
{
    const QUuid keep = m_profile->currentData().toUuid();
    m_profile->blockSignals(true);
    m_profile->clear();
    m_profile->addItem(T("All profiles"), QUuid());
    for (const SyncProfile& p : m_mgr->profiles())
        m_profile->addItem(p.name, p.id);
    const int idx = m_profile->findData(keep);
    m_profile->setCurrentIndex(idx >= 0 ? idx : 0);
    m_profile->blockSignals(false);
    refresh();
}

void HistoryPage::showEvent(QShowEvent* e)
{
    QWidget::showEvent(e);
    refresh();
}

void HistoryPage::refresh()
{
    const QUuid id = m_profile->currentData().toUuid();
    QList<HistoryEntry> entries;
    if (id.isNull()) {
        for (const SyncProfile& p : m_mgr->profiles())
            entries += History::load(p.id);
    } else {
        entries = History::load(id);
    }
    std::sort(entries.begin(), entries.end(), [](const HistoryEntry& a, const HistoryEntry& b) { return a.time < b.time; });

    const int days = m_range->currentData().toInt() > 0 ? m_range->currentData().toInt() : 30;
    const QList<HistoryDay> perDay = History::perDay(entries, days);
    m_chart->setData(perDay);

    const QDate first = perDay.isEmpty() ? QDate::currentDate() : perDay.first().day;
    qint64 bytes = 0;
    int runs = 0;
    int failed = 0;
    qint64 duration = 0;
    for (const HistoryEntry& e : std::as_const(entries)) {
        if (e.time.date() < first)
            continue;
        ++runs;
        bytes += e.bytes;
        duration += e.durationMs;
        if (!e.ok && !e.cancelled)
            ++failed;
    }
    m_summary->setText(runs == 0 ? T("No runs in this period.")
                                 : T("%1 runs, %2 failed - %3 transferred, average duration %4")
                                       .arg(runs)
                                       .arg(failed)
                                       .arg(humanSize(bytes), humanDuration(duration / runs / 1000)));

    m_table->setRowCount(0);
    int row = 0;
    for (auto it = entries.crbegin(); it != entries.crend() && row < 300; ++it) { // newest first
        if (it->time.date() < first)
            continue;
        m_table->insertRow(row);
        const QString result = it->cancelled ? T("Cancelled") : (it->ok ? T("OK") : T("Failed"));
        const QStringList cells = {humanDate(it->time), it->profileName, result, QString::number(it->copied),
                                   QString::number(it->updated), QString::number(it->deleted),
                                   QString::number(it->errors), humanSize(it->bytes)};
        for (int c = 0; c < cells.size(); ++c) {
            auto* item = new QTableWidgetItem(cells[c]);
            if (c >= 3)
                item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            if (c == 2 && !it->ok && !it->cancelled)
                item->setForeground(kFailed);
            else if (c == 2 && it->ok)
                item->setForeground(kOk);
            if (!it->message.isEmpty())
                item->setToolTip(it->message);
            m_table->setItem(row, c, item);
        }
        ++row;
    }
    m_table->resizeColumnsToContents();
    m_table->horizontalHeader()->setStretchLastSection(true);
}
