// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#include "smbbrowse.hpp"

#include "giomount.hpp"
#include "i18n.hpp"
#include "smburl.hpp"

#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QPointer>
#include <QWidget>

#include <utility>

namespace SmbBrowse {

namespace {

using Text = std::function<void(const QString&)>;

// Step 2: mount the chosen share and open the folder dialog inside it.
void openShare(QWidget* parent, const SmbUrl& url, const Request& request, const Text& status, const Text& chosen)
{
    auto* mounter = new GioMounter(parent);
    status(T("Connecting to %1 ...").arg(url.shareUrl()));
    QObject::connect(mounter, &GioMounter::finished, parent,
                     [parent, mounter, url, status, chosen](bool ok, const QString& detail) {
        mounter->deleteLater();
        if (!ok) {
            status(T("Cannot connect to the share: %1").arg(detail));
            return;
        }
        status(T("Connected. Choose the folder."));
        // Start in the folder typed so far when it exists, otherwise at the top of the share.
        QString start = url.localPath();
        if (!QFileInfo(start).isDir())
            start = url.mountDir();
        const QPointer<QWidget> guard(parent);
        const QString dir = QFileDialog::getExistingDirectory(parent, T("Choose the folder on the other computer"),
                                                              start, QFileDialog::ShowDirsOnly);
        if (!guard || dir.isEmpty())
            return;
        const QString address = url.urlForLocalPath(dir);
        if (address.isEmpty()) {
            status(T("The chosen folder is not on the share %1.").arg(url.share));
            return;
        }
        status(T("Selected: %1").arg(address));
        chosen(address);
    });
    mounter->mount(url.shareUrl(), request.user.isEmpty() ? url.user : request.user, request.password);
}

} // namespace

void pickFolder(QWidget* parent, const Request& request, std::function<void(const QString&)> status,
                std::function<void(const QString&)> chosen)
{
    QString address = request.address.trimmed();
    if (address.isEmpty()) {
        QString host = request.host.trimmed();
        if (host.isEmpty()) {
            host = QInputDialog::getText(parent, T("Server"), T("Name or IP address of the other computer:")).trimmed();
            if (host.isEmpty())
                return;
        }
        address = QStringLiteral("smb://%1/").arg(host);
    }
    const auto url = SmbUrl::parse(address);
    if (!url) {
        status(T("This is not a valid smb:// address: %1").arg(address));
        return;
    }
    if (!url->share.isEmpty()) {
        openShare(parent, *url, request, status, chosen);
        return;
    }

    // Step 1: no share yet - ask the server which ones it offers.
    auto* lister = new GioMounter(parent);
    status(T("Connecting to %1 ...").arg(url->serverUrl()));
    QObject::connect(lister, &GioMounter::finished, parent, [lister, status](bool, const QString& detail) {
        lister->deleteLater();
        status(T("Cannot connect to the share: %1").arg(detail));
    });
    QObject::connect(lister, &GioMounter::sharesListed, parent,
                     [parent, lister, url = *url, request, status, chosen](const QStringList& shares) {
        lister->deleteLater();
        if (shares.isEmpty()) {
            status(T("The server offers no shared folders."));
            return;
        }
        bool ok = false;
        SmbUrl picked = url;
        picked.share = QInputDialog::getItem(parent, T("Shared folders"), T("Shared folder on %1:").arg(url.host),
                                             shares, 0, false, &ok);
        if (ok)
            openShare(parent, picked, request, status, chosen);
    });
    lister->listShares(url->serverUrl(), request.user.isEmpty() ? url->user : request.user, request.password);
}

} // namespace SmbBrowse
