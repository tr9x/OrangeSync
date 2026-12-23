// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include "syncengine.hpp"

#include <QMainWindow>
#include <QUuid>

class AboutPage;
class Notifier;
namespace Ipc {
struct Command;
}
class DashboardPage;
class FadeStackedWidget;
class LogPage;
class HistoryPage;
class PreviewPage;
class ProfilesPage;
class QAction;
class QActionGroup;
class QComboBox;
class QLabel;
class QListWidget;
class QMenu;
class QSystemTrayIcon;
class QToolBar;
class SettingsPage;
class SyncController;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(SyncController* mgr, QWidget* parent = nullptr);
    void showMinimizedToTray();
    void showAndRaise();
    // Opens the first-run assistant; returns true when a profile was created.
    bool runSetupWizard();
    // Executes a command from the command line or from a second launch of the program.
    void handleCommand(const Ipc::Command& command);

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void buildUi();
    void buildTray();
    void buildShortcuts();
    void retranslateUi();
    void navigate(int index);
    void updateStatusBar();
    void updateTray();
    void applyConnection();
    void quitApplication();
    void quitAndStop();
    void notify(const QString& title, const QString& text, bool isError);
    void onConflict(const QUuid& id, const PlanItem& item);
    void onLanguageIndexChanged(int index);

    SyncController* m_mgr;

    QToolBar* m_toolbar = nullptr;
    QAction* m_actSyncAll = nullptr;
    QAction* m_actNew = nullptr;
    QAction* m_actPause = nullptr;
    QLabel* m_langLabel = nullptr;
    QComboBox* m_lang = nullptr;

    QListWidget* m_nav = nullptr;
    FadeStackedWidget* m_stack = nullptr;
    DashboardPage* m_dashboard = nullptr;
    ProfilesPage* m_profiles = nullptr;
    PreviewPage* m_preview = nullptr;
    LogPage* m_log = nullptr;
    HistoryPage* m_history = nullptr;
    SettingsPage* m_settings = nullptr;
    AboutPage* m_about = nullptr;
    Notifier* m_notifier = nullptr;

    QLabel* m_statusLabel = nullptr;
    QLabel* m_versionLabel = nullptr;

    QSystemTrayIcon* m_tray = nullptr;
    QMenu* m_trayMenu = nullptr;
    QAction* m_trayOpen = nullptr;
    QAction* m_traySync = nullptr;
    QAction* m_trayPause = nullptr;
    QAction* m_trayQuit = nullptr;
    QAction* m_trayStop = nullptr;

    bool m_quitting = false;
    bool m_trayHintShown = false;
};
