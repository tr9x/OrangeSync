// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "pages.hpp"

#include "i18n.hpp"
#include "widgets.hpp"

#include <QCoreApplication>
#include <QFont>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QScrollArea>
#include <QVBoxLayout>

namespace {
const QString kIban = QStringLiteral("PL 15 1050 1243 1000 0090 6374 2739");
const QString kBic = QStringLiteral("INGBPLPW");
const QString kHandle = QStringLiteral(
    "Z3r<span style=\"color:#E53935; font-weight:bold;\">[</span>0x30<span style=\"color:#E53935; font-weight:bold;\">]</span>");
} // namespace

AboutPage::AboutPage(QWidget* parent)
    : QWidget(parent)
{
    m_title = new QLabel;
    QFont tf = m_title->font();
    tf.setBold(true);
    tf.setPointSizeF(tf.pointSizeF() * 1.5);
    m_title->setFont(tf);

    m_name = new QLabel;
    m_name->setTextFormat(Qt::RichText);
    m_desc = new QLabel;
    m_desc->setWordWrap(true);
    m_author = new QLabel;
    m_author->setTextFormat(Qt::RichText);
    m_license = new QLabel;
    m_license->setWordWrap(true);
    m_license->setTextFormat(Qt::RichText);
    m_license->setOpenExternalLinks(true);

    m_supportBox = new QGroupBox;
    m_supportNote = new QLabel;
    m_supportNote->setWordWrap(true);
    m_ibanLabel = new QLabel;
    m_bicLabel = new QLabel;
    m_ibanValue = new QLabel(kIban);
    m_bicValue = new QLabel(kBic);
    for (QLabel* l : {m_ibanValue, m_bicValue}) {
        l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        QFont f = l->font();
        f.setBold(true);
        f.setFamily(QStringLiteral("monospace"));
        l->setFont(f);
    }
    m_copyIban = new CopyButton(QStringLiteral("Copy"), [] { return kIban; });
    m_copyBic = new CopyButton(QStringLiteral("Copy"), [] { return kBic; });
    m_copyIban->setToolTip(T("Copy the IBAN to the clipboard"));
    m_copyBic->setToolTip(T("Copy the BIC / SWIFT code to the clipboard"));

    auto* grid = new QGridLayout;
    grid->addWidget(m_ibanLabel, 0, 0);
    grid->addWidget(m_ibanValue, 0, 1);
    grid->addWidget(m_copyIban, 0, 2);
    grid->addWidget(m_bicLabel, 1, 0);
    grid->addWidget(m_bicValue, 1, 1);
    grid->addWidget(m_copyBic, 1, 2);
    grid->setColumnStretch(1, 1);

    auto* sl = new QVBoxLayout(m_supportBox);
    sl->addWidget(m_supportNote);
    sl->addLayout(grid);

    auto* content = new QWidget;
    auto* cl = new QVBoxLayout(content);
    cl->setContentsMargins(20, 16, 20, 12);
    cl->setSpacing(12);
    cl->addWidget(m_title);
    cl->addWidget(m_name);
    cl->addWidget(m_desc);
    cl->addWidget(m_author);
    cl->addWidget(m_license);
    cl->addWidget(m_supportBox);
    cl->addStretch(1);

    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(content);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->addWidget(scroll);

    connect(&I18n::instance(), &I18n::languageChanged, this, &AboutPage::retranslateUi);
    retranslateUi();
}

void AboutPage::retranslateUi()
{
    m_title->setText(T("About / Support"));
    m_name->setText(QStringLiteral("<span style=\"font-size:16pt; font-weight:600;\">OrangeSync</span> &nbsp; <span>v%1</span>")
                        .arg(QStringLiteral(PROJECT_VERSION)));
    m_desc->setText(T("OrangeSync synchronizes whole folders between your Arch Linux computer and a Samba/SMB file server "
                      "on the local network, such as an Orange Pi 5B running Armbian. It offers mirror, safe update and "
                      "two-way modes, schedules, live folder watching, dry-run previews and a detailed event log."));
    m_author->setText(T("Author: Krzysztof Kowolik") + QStringLiteral(" &nbsp;(") + kHandle + QStringLiteral(")"));
    m_license->setText(
        QStringLiteral("Copyright \u00A9 2026 Krzysztof Kowolik<br>")
        + T("License: GNU GPL version 3 or later - free software, provided without any warranty. You may share and "
            "change it under the terms of the license.")
        + QStringLiteral(" <a href=\"https://www.gnu.org/licenses/gpl-3.0.html\">GPL-3.0</a>"));
    m_supportBox->setTitle(T("Support the project"));
    m_supportNote->setText(T("If you find this software useful, you are warmly invited to support its further development "
                             "with a voluntary bank transfer. Thank you!"));
    m_ibanLabel->setText(QStringLiteral("IBAN:"));
    m_bicLabel->setText(QStringLiteral("BIC / SWIFT:"));
    m_copyIban->retranslateUi();
    m_copyBic->retranslateUi();
    m_copyIban->setToolTip(T("Copy the IBAN to the clipboard"));
    m_copyBic->setToolTip(T("Copy the BIC / SWIFT code to the clipboard"));
}
