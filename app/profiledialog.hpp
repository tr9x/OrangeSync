// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include "profile.hpp"

#include <QDialog>

#include <functional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QFormLayout;
class QTimeEdit;

class ProfileDialog : public QDialog
{
    Q_OBJECT
public:
    explicit ProfileDialog(const SyncProfile& profile, bool isNew, QWidget* parent = nullptr);
    SyncProfile profile() const;
    // Password typed in the dialog (empty = unchanged) and whether the user asked to forget the saved one.
    QString password() const;
    bool clearSavedPassword() const;

    void accept() override;

private:
    void updateEnabledStates();
    void updateTargetHint();
    bool isSsh() const;
    void testSsh(const SyncProfile& tmp);
    void browseLocal();
    void browseRemote();
    void testConnection();
    void connectShare();
    // The typed password, or the one saved for this profile.
    void withPassword(std::function<void(const QString&)> use);
    QString modeDescription(SyncMode m) const;

    SyncProfile m_base;

    QLineEdit* m_name = nullptr;
    QCheckBox* m_enabled = nullptr;
    QLineEdit* m_local = nullptr;
    QCheckBox* m_includeFolder = nullptr;
    QLabel* m_targetHint = nullptr;
    QLineEdit* m_remote = nullptr;
    QFormLayout* m_gform = nullptr;
    QComboBox* m_backend = nullptr;
    QLineEdit* m_host = nullptr;
    QSpinBox* m_sshPort = nullptr;
    QLineEdit* m_sshKey = nullptr;
    QLineEdit* m_user = nullptr;
    QLineEdit* m_password = nullptr;
    QCheckBox* m_forgetPassword = nullptr;
    QPushButton* m_keyBrowse = nullptr;
    QWidget* m_sshKeyRow = nullptr;
    QWidget* m_hostRow = nullptr;
    QWidget* m_remoteRow = nullptr;
    QLabel* m_remoteLabel = nullptr;
    QLabel* m_hostLabel = nullptr;
    QPushButton* m_testBtn = nullptr;
    QLabel* m_connLabel = nullptr;

    QComboBox* m_mode = nullptr;
    QLabel* m_modeDesc = nullptr;
    QComboBox* m_conflict = nullptr;
    QCheckBox* m_deleteExtra = nullptr;
    QCheckBox* m_checksum = nullptr;
    QDoubleSpinBox* m_bandwidth = nullptr;
    QSpinBox* m_parallel = nullptr;

    QComboBox* m_schedule = nullptr;
    QComboBox* m_interval = nullptr;
    QTimeEdit* m_dailyTime = nullptr;
    QCheckBox* m_watch = nullptr;
    QSpinBox* m_debounce = nullptr;

    QCheckBox* m_useTrash = nullptr;
    QSpinBox* m_trashDays = nullptr;
    QSpinBox* m_guard = nullptr;
    QCheckBox* m_smbCheck = nullptr;
    QSpinBox* m_minAge = nullptr;

    QPlainTextEdit* m_ssids = nullptr;
    QCheckBox* m_metered = nullptr;
    QCheckBox* m_onBattery = nullptr;
    QSpinBox* m_minBattery = nullptr;
    QCheckBox* m_bwSchedule = nullptr;
    QTimeEdit* m_bwFrom = nullptr;
    QTimeEdit* m_bwTo = nullptr;
    QDoubleSpinBox* m_bwLimit = nullptr;

    QPlainTextEdit* m_ignore = nullptr;
};
