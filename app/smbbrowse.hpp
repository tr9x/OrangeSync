// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
#pragma once

#include <QString>
#include <functional>

class QWidget;

// "Connect to the other computer and pick a folder": asks for the server when it is unknown, connects,
// lets the user choose a share and then a folder in it. Everything runs asynchronously.
namespace SmbBrowse {

struct Request
{
    QString address;  // smb:// address typed so far, may be empty
    QString host;     // used when the address is empty
    QString user;
    QString password;
};

// `status` receives progress and error texts; `chosen` the smb:// address of the selected folder.
void pickFolder(QWidget* parent, const Request& request, std::function<void(const QString&)> status,
                std::function<void(const QString&)> chosen);

} // namespace SmbBrowse
