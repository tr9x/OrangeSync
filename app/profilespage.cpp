// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "pages.hpp"

#include "credentials.hpp"
#include "i18n.hpp"
#include "profiledialog.hpp"
#include "controller.hpp"

#include <QAbstractItemView>
#include <QFont>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

ProfilesPage::ProfilesPage(SyncController* mgr, QWidget* parent)
    : QWidget(parent)
    , m_mgr(mgr)
{
    m_title = new QLabel;
    QFont tf = m_title->font();
    tf.setBold(true);
    tf.setPointSizeF(tf.pointSizeF() * 1.5);
    m_title->setFont(tf);

    m_table = new QTableWidget(0, 6);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setAlternatingRowColors(true);
    m_table->verticalHeader()->hide();
    m_table->setShowGrid(false);
    m_table->horizontalHeader()->setStretchLastSection(false);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(5, QHeaderView::ResizeToContents);

    m_new = new QPushButton(QIcon::fromTheme(QStringLiteral("list-add")), QString());
    m_edit = new QPushButton(QIcon::fromTheme(QStringLiteral("document-edit")), QString());
    m_dup = new QPushButton(QIcon::fromTheme(QStringLiteral("edit-copy")), QString());
    m_del = new QPushButton(QIcon::fromTheme(QStringLiteral("edit-delete")), QString());
    m_sync = new QPushButton(QIcon::fromTheme(QStringLiteral("view-refresh")), QString());

    auto* buttons = new QHBoxLayout;
    buttons->addWidget(m_new);
    buttons->addWidget(m_edit);
    buttons->addWidget(m_dup);
    buttons->addWidget(m_del);
    buttons->addStretch(1);
    buttons->addWidget(m_sync);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(20, 16, 20, 12);
    root->setSpacing(12);
    root->addWidget(m_title);
    root->addWidget(m_table, 1);
    root->addLayout(buttons);

    connect(m_new, &QPushButton::clicked, this, &ProfilesPage::newProfile);
    connect(m_edit, &QPushButton::clicked, this, &ProfilesPage::editSelected);
    connect(m_dup, &QPushButton::clicked, this, &ProfilesPage::duplicateSelected);
    connect(m_del, &QPushButton::clicked, this, &ProfilesPage::deleteSelected);
    connect(m_sync, &QPushButton::clicked, this, [this] {
        const QUuid id = selectedId();
        if (!id.isNull())
            m_mgr->syncNow(id);
    });
    connect(m_table, &QTableWidget::itemDoubleClicked, this, [this] { editSelected(); });
    connect(m_table, &QTableWidget::itemSelectionChanged, this, &ProfilesPage::updateButtons);
    connect(m_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item) {
        if (m_rebuilding || item->column() != 0)
            return;
        m_mgr->setProfileEnabled(QUuid::fromString(item->data(Qt::UserRole).toString()),
                                 item->checkState() == Qt::Checked);
    });
    connect(m_mgr, &SyncController::profilesChanged, this, &ProfilesPage::rebuild);
    connect(&I18n::instance(), &I18n::languageChanged, this, &ProfilesPage::retranslateUi);

    retranslateUi();
}

void ProfilesPage::retranslateUi()
{
    m_title->setText(T("Profile management"));
    m_table->setHorizontalHeaderLabels({T("Active"), T("Name / local folder"), T("Remote folder"), T("Mode"),
                                        T("Automation"), T("Last sync")});
    m_new->setText(T("New profile"));
    m_new->setToolTip(T("Create a new pair of folders (Ctrl+N)"));
    m_edit->setText(T("Edit"));
    m_edit->setToolTip(T("Edit the selected profile (double-click)"));
    m_dup->setText(T("Duplicate"));
    m_dup->setToolTip(T("Create a copy of the selected profile"));
    m_del->setText(T("Delete"));
    m_del->setToolTip(T("Delete the selected profile (files are never touched)"));
    m_sync->setText(T("Sync now"));
    m_sync->setToolTip(T("Synchronize the selected profile"));
    rebuild();
}

void ProfilesPage::rebuild()
{
    const QUuid keep = selectedId();
    m_rebuilding = true;
    m_table->setRowCount(0);
    const auto& profiles = m_mgr->profiles();
    m_table->setRowCount(static_cast<int>(profiles.size()));
    int row = 0;
    for (const SyncProfile& p : profiles) {
        auto* active = new QTableWidgetItem;
        active->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        active->setCheckState(p.enabled ? Qt::Checked : Qt::Unchecked);
        active->setData(Qt::UserRole, p.id.toString(QUuid::WithoutBraces));
        active->setToolTip(T("Enable or disable this profile"));
        m_table->setItem(row, 0, active);

        auto* name = new QTableWidgetItem(p.name + QStringLiteral("\n") + p.localPath);
        name->setToolTip(p.localPath);
        m_table->setItem(row, 1, name);
        auto* remote = new QTableWidgetItem(p.remoteDisplay());
        remote->setToolTip(p.resolvedRemotePath());
        m_table->setItem(row, 2, remote);
        m_table->setItem(row, 3, new QTableWidgetItem(modeLabel(p.mode)));
        m_table->setItem(row, 4, new QTableWidgetItem(scheduleSummary(p)));
        m_table->setItem(row, 5, new QTableWidgetItem(p.lastSync.isValid() ? humanDate(p.lastSync) : T("Never")));
        m_table->resizeRowToContents(row);
        if (p.id == keep)
            m_table->selectRow(row);
        ++row;
    }
    m_rebuilding = false;
    updateButtons();
}

QUuid ProfilesPage::selectedId() const
{
    const auto rows = m_table->selectionModel() ? m_table->selectionModel()->selectedRows() : QModelIndexList();
    if (rows.isEmpty())
        return {};
    const QTableWidgetItem* item = m_table->item(rows.first().row(), 0);
    return item ? QUuid::fromString(item->data(Qt::UserRole).toString()) : QUuid();
}

void ProfilesPage::updateButtons()
{
    const bool has = !selectedId().isNull();
    m_edit->setEnabled(has);
    m_dup->setEnabled(has);
    m_del->setEnabled(has);
    m_sync->setEnabled(has);
}

void ProfilesPage::newProfile()
{
    SyncProfile p;
    p.name = T("New profile");
    ProfileDialog dlg(p, true, this);
    if (dlg.exec() == QDialog::Accepted) {
        const SyncProfile created = dlg.profile();
        m_mgr->addProfile(created);
        applyPassword(created.id, dlg);
    }
}

void ProfilesPage::editProfile(const QUuid& id)
{
    const SyncProfile* cur = m_mgr->find(id);
    if (!cur)
        return;
    ProfileDialog dlg(*cur, false, this);
    if (dlg.exec() == QDialog::Accepted) {
        const SyncProfile updated = dlg.profile();
        m_mgr->updateProfile(updated);
        applyPassword(updated.id, dlg);
    }
}

// Saves or removes the SMB password in the wallet after the dialog was accepted.
void ProfilesPage::applyPassword(const QUuid& id, const ProfileDialog& dlg)
{
    const auto report = [this](bool ok, const QString& error) {
        if (!ok)
            QMessageBox::warning(this, T("Wallet"), T("The password could not be saved in the wallet: %1").arg(error));
    };
    if (!dlg.password().isEmpty())
        Credentials::instance().storePassword(id, dlg.password(), report);
    else if (dlg.clearSavedPassword())
        Credentials::instance().deletePassword(id, report);
}

void ProfilesPage::editSelected()
{
    const QUuid id = selectedId();
    if (!id.isNull())
        editProfile(id);
}

void ProfilesPage::duplicateSelected()
{
    const QUuid id = selectedId();
    if (!id.isNull())
        m_mgr->duplicateProfile(id);
}

void ProfilesPage::deleteSelected()
{
    const QUuid id = selectedId();
    const SyncProfile* p = m_mgr->find(id);
    if (!p)
        return;
    const auto answer = QMessageBox::question(
        this, T("Delete profile"),
        T("Delete the profile \"%1\"?\nNo files will be removed from either folder.").arg(p->name));
    if (answer == QMessageBox::Yes)
        m_mgr->removeProfile(id);
}
