# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Krzysztof Kowolik (Z3r[0x30])
# Maintainer: Krzysztof Kowolik (Z3r[0x30])
#
# Local PKGBUILD: builds directly from the project directory ($startdir).
# Run `makepkg -si` from the folder that contains this file.

pkgname=orangesync
pkgver=2.0.1
pkgrel=1
pkgdesc='LAN folder synchronization with Samba/SMB servers (e.g. Orange Pi 5B) - Qt 6 / KDE Plasma'
arch=('x86_64' 'aarch64')
license=('GPL-3.0-or-later')
depends=('qt6-base' 'qt6-svg' 'qtkeychain-qt6' 'hicolor-icon-theme' 'rsync' 'openssh')
makedepends=('cmake' 'ninja')
optdepends=('glib2: "gio mount" support for smb:// shares'
            'gvfs-smb: smb:// access through GVfs'
            'cifs-utils: mounting SMB shares through fstab')
source=('LICENSE')
sha256sums=('SKIP')

build() {
    cmake -S "$startdir" -B "$srcdir/build" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX=/usr
    cmake --build "$srcdir/build"
}

package() {
    DESTDIR="$pkgdir" cmake --install "$srcdir/build"
    install -Dm644 "$srcdir/LICENSE" "$pkgdir/usr/share/licenses/$pkgname/LICENSE"
}
