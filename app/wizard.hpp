// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include "profile.hpp"

#include <QWizard>

class QCheckBox;
class QFormLayout;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;
class QSpinBox;

// First-run assistant: connection type -> server (with a real connection test) -> folders -> mode and
// schedule -> summary. It only produces a SyncProfile and an optional password; the caller stores them.
class SetupWizard : public QWizard
{
    Q_OBJECT
public:
    explicit SetupWizard(QWidget* parent = nullptr);

    SyncProfile profile() const;
    QString password() const;
    bool validateCurrentPage() override;

private:
    void browseRemote();
    enum PageId { PageType, PageServer, PageFolders, PageOptions, PageSummary };

    bool isSsh() const;
    void prepareServerPage();
    void prepareFoldersPage();
    void prepareSummaryPage();
    void runTest();
    void browseLocal();

    QWizardPage* buildTypePage();
    QWizardPage* buildServerPage();
    QWizardPage* buildFoldersPage();
    void updateTargetHint();
    QWizardPage* buildOptionsPage();
    QWizardPage* buildSummaryPage();

    QRadioButton* m_smb = nullptr;
    QRadioButton* m_ssh = nullptr;

    QFormLayout* m_serverForm = nullptr;
    QLineEdit* m_host = nullptr;
    QSpinBox* m_port = nullptr;
    QLineEdit* m_user = nullptr;
    QLineEdit* m_password = nullptr;
    QLabel* m_passwordLabel = nullptr;
    QLineEdit* m_key = nullptr;
    QLabel* m_keyLabel = nullptr;
    QLabel* m_serverHint = nullptr;
    QPushButton* m_testBtn = nullptr;
    QLabel* m_testResult = nullptr;

    QLineEdit* m_local = nullptr;
    QCheckBox* m_includeFolder = nullptr;
    QLabel* m_targetHint = nullptr;
    QLineEdit* m_remote = nullptr;
    QPushButton* m_remoteBrowse = nullptr;
    QLabel* m_remoteStatus = nullptr;
    QLabel* m_remoteHint = nullptr;
    QLineEdit* m_name = nullptr;

    QComboBox* m_mode = nullptr;
    QComboBox* m_schedule = nullptr;
    QCheckBox* m_watch = nullptr;

    QLabel* m_summary = nullptr;
    QString m_lastPrefillKey;
};
