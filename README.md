# OrangeSync v1.0.6
LAN folder synchronization (Qt 6 / C++20) between Arch Linux + KDE Plasma and a Samba/SMB server (e.g. Orange Pi 5B).

    cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build
    ./build/orangesync            # run locally
    makepkg -si                   # build + install the Arch package
    sudo pacman -Rns orangesync   # remove

Tests (optional): `cmake -B build -G Ninja -DORANGESYNC_BUILD_TESTS=ON && cmake --build build && ctest --test-dir build --output-on-failure`

## What's new in 1.0.2
- **Passwords in the KDE wallet** (KWallet / Secret Service via QtKeychain); never stored in the profile file.
- `gio mount` now logs in with the saved user/password (fed through stdin, not the command line).
- **rsync over SSH backend** (key login, Mirror and Update modes, trash via `--backup-dir`, progress, pause/abort).
- **First-run setup wizard** with a real connection test.
- Online/Offline probing per host *and* port (SMB 445 / SSH port).

## What's new in 1.0.3
- Local and remote trees are scanned at the same time.
- Parallel file transfers (profile option, default 4; the speed limit is shared between all threads).
- Mirror mode detects moved files (same size and exact modification time) and renames them on the remote instead of uploading them again.

## What's new in 1.0.4
- **Conditions** for automatic runs: allowed Wi-Fi networks, skip on metered connections, skip on battery / below a charge level. Postponed runs start by themselves when the conditions are met; "Synchronize now" always runs.
- **Speed limit by time of day** (also applied to a copy that is already running).
- **`.syncignore`**: an optional file in the local folder with extra ignore patterns (both backends).

## What's new in 1.0.5
- **History** page: per-day transfer chart and a table of past runs (stored as JSON lines per profile).
- **Notifications with buttons** through `org.freedesktop.Notifications` (open the window / show the log); the tray balloon is the fallback.
- **Dolphin context menu** "Synchronize with OrangeSync" on folders.
- **Command line:** `orangesync --sync-path <folder>` and `orangesync --sync-profile <name>`, also for an already running instance.
- **AppStream** metadata.

## What's new in 1.0.6
- Fixed the Arch dependency name in the PKGBUILD: `qtkeychain-qt6` (was the non-existent `qt6keychain`).
