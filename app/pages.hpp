// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include "history.hpp"
#include "profile.hpp"
#include "syncengine.hpp"
#include "util.hpp"

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QUuid>
#include <QWidget>

class CopyButton;
class ElidedLabel;
class ProfileCard;
class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QScrollArea;
class QTableWidget;
class QTextEdit;
class QVBoxLayout;
class SmoothProgressBar;
class SpinnerWidget;
class SyncController;

// ---------------------------------------------------------------- Dashboard
class DashboardPage : public QWidget
{
    Q_OBJECT
public:
    explicit DashboardPage(SyncController* mgr, QWidget* parent = nullptr);

signals:
    void newProfileRequested();
    void editProfileRequested(const QUuid& id);
    void previewRequested(const QUuid& id);

private:
    void retranslateUi();
    void rebuildCards();
    void refreshCard(const QUuid& id);
    void refreshAllCards();
    void updateState();
    void onProgress(const QUuid& id, qint64 done, qint64 total, double bps, qint64 eta, const QString& file,
                    int index, int count);

    SyncController* m_mgr;
    SpinnerWidget* m_spinner = nullptr;
    QLabel* m_title = nullptr;
    QLabel* m_subtitle = nullptr;
    QPushButton* m_syncAll = nullptr;
    QGroupBox* m_transferBox = nullptr;
    SmoothProgressBar* m_bar = nullptr;
    ElidedLabel* m_file = nullptr;
    QLabel* m_speed = nullptr;
    QLabel* m_eta = nullptr;
    QLabel* m_count = nullptr;
    QLabel* m_bytes = nullptr;
    QPushButton* m_pause = nullptr;
    QPushButton* m_cancel = nullptr;
    QLabel* m_profilesTitle = nullptr;
    QScrollArea* m_scroll = nullptr;
    QVBoxLayout* m_cardsLayout = nullptr;
    QWidget* m_empty = nullptr;
    QLabel* m_emptyLabel = nullptr;
    QPushButton* m_emptyButton = nullptr;
    QHash<QUuid, ProfileCard*> m_cards;
};

// ---------------------------------------------------------------- Profiles
class ProfilesPage : public QWidget
{
    Q_OBJECT
public:
    explicit ProfilesPage(SyncController* mgr, QWidget* parent = nullptr);
    void newProfile();
    void editProfile(const QUuid& id);

private:
    void retranslateUi();
    void rebuild();
    QUuid selectedId() const;
    void editSelected();
    void applyPassword(const QUuid& id, const class ProfileDialog& dlg);
    void duplicateSelected();
    void deleteSelected();
    void updateButtons();

    SyncController* m_mgr;
    QLabel* m_title = nullptr;
    QTableWidget* m_table = nullptr;
    QPushButton* m_new = nullptr;
    QPushButton* m_edit = nullptr;
    QPushButton* m_dup = nullptr;
    QPushButton* m_del = nullptr;
    QPushButton* m_sync = nullptr;
    bool m_rebuilding = false;
};

// ---------------------------------------------------------------- Preview (dry run)
class PreviewPage : public QWidget
{
    Q_OBJECT
public:
    explicit PreviewPage(SyncController* mgr, QWidget* parent = nullptr);
    void startPreview(const QUuid& id);

private:
    void retranslateUi();
    void populateProfiles();
    void fill();
    void setBusy(bool busy);
    void updateRunButton();
    void runNow();
    QUuid selectedId() const;

    SyncController* m_mgr;
    QLabel* m_title = nullptr;
    QLabel* m_profileLabel = nullptr;
    QLabel* m_filterLabel = nullptr;
    QComboBox* m_profile = nullptr;
    QComboBox* m_filter = nullptr;
    QPushButton* m_scan = nullptr;
    QPushButton* m_run = nullptr;
    QLabel* m_summary = nullptr;
    QProgressBar* m_busy = nullptr;
    QTableWidget* m_table = nullptr;
    QList<PlanItem> m_items;
    PlanStats m_stats;
    QUuid m_planFor;
    bool m_hasPlan = false;
};

// ---------------------------------------------------------------- Log
struct LogEntry
{
    QDateTime time;
    LogLevel level = LogLevel::Info;
    QString profile;
    QString text;
};

class LogPage : public QWidget
{
    Q_OBJECT
public:
    explicit LogPage(SyncController* mgr, QWidget* parent = nullptr);

private:
    void retranslateUi();
    void append(const QDateTime& time, LogLevel level, const QString& profile, const QString& text);
    bool passes(const LogEntry& e) const;
    QString formatLine(const LogEntry& e) const;
    void render();
    QString visibleText() const;
    void exportLog();

    QLabel* m_title = nullptr;
    QCheckBox* m_levels[5] = {nullptr, nullptr, nullptr, nullptr, nullptr};
    QLineEdit* m_search = nullptr;
    QTextEdit* m_view = nullptr;
    CopyButton* m_copy = nullptr;
    QPushButton* m_export = nullptr;
    QPushButton* m_clear = nullptr;
    QList<LogEntry> m_entries;
};

// ---------------------------------------------------------------- History
// Bar chart of the data transferred per day; failed days are tinted red. Drawn with QPainter and the
// application palette, so it follows the light and dark Breeze themes.
class HistoryChart : public QWidget
{
    Q_OBJECT
public:
    explicit HistoryChart(QWidget* parent = nullptr);
    void setData(const QList<HistoryDay>& days);
    QSize minimumSizeHint() const override { return {320, 170}; }
    QSize sizeHint() const override { return {640, 220}; }
    // Day under a widget x coordinate, or -1 (also used by the tooltip).
    int dayAt(int x) const;

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    QRect plotRect() const;
    QList<HistoryDay> m_days;
    int m_hover = -1;
};

class HistoryPage : public QWidget
{
    Q_OBJECT
public:
    explicit HistoryPage(SyncController* mgr, QWidget* parent = nullptr);

protected:
    void showEvent(QShowEvent* event) override;

private:
    void retranslateUi();
    void rebuildProfiles();
    void refresh();

    SyncController* m_mgr;
    QLabel* m_title = nullptr;
    QLabel* m_profileLabel = nullptr;
    QLabel* m_rangeLabel = nullptr;
    QComboBox* m_profile = nullptr;
    QComboBox* m_range = nullptr;
    QLabel* m_summary = nullptr;
    HistoryChart* m_chart = nullptr;
    QTableWidget* m_table = nullptr;
    QPushButton* m_clear = nullptr;
};

// ---------------------------------------------------------------- Settings
class SettingsPage : public QWidget
{
    Q_OBJECT
public:
    explicit SettingsPage(SyncController* mgr, QWidget* parent = nullptr);

private:
    void retranslateUi();
    void querySystemctl(const QStringList& args);
    void refreshServiceState();

    SyncController* m_mgr;
    QCheckBox* m_service = nullptr;
    bool m_serviceAvailable = true;
    QLabel* m_title = nullptr;
    QGroupBox* m_generalBox = nullptr;
    QGroupBox* m_autoBox = nullptr;
    QGroupBox* m_dataBox = nullptr;
    QCheckBox* m_closeToTray = nullptr;
    QCheckBox* m_startMinimized = nullptr;
    QCheckBox* m_autostart = nullptr;
    QCheckBox* m_notifications = nullptr;
    QCheckBox* m_pauseAuto = nullptr;
    QLabel* m_pathLabel = nullptr;
    QPushButton* m_openFolder = nullptr;
};

// ---------------------------------------------------------------- About / Support
class AboutPage : public QWidget
{
    Q_OBJECT
public:
    explicit AboutPage(QWidget* parent = nullptr);

private:
    void retranslateUi();

    QLabel* m_title = nullptr;
    QLabel* m_name = nullptr;
    QLabel* m_desc = nullptr;
    QLabel* m_author = nullptr;
    QLabel* m_license = nullptr;
    QGroupBox* m_supportBox = nullptr;
    QLabel* m_supportNote = nullptr;
    QLabel* m_ibanLabel = nullptr;
    QLabel* m_bicLabel = nullptr;
    QLabel* m_ibanValue = nullptr;
    QLabel* m_bicValue = nullptr;
    CopyButton* m_copyIban = nullptr;
    CopyButton* m_copyBic = nullptr;
};
