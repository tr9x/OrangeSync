<div align="center">

<img src="data/orangesync.svg" width="96" alt="Ikona OrangeSync">

# OrangeSync

**Synchronizacja katalogów w sieci lokalnej dla Arch Linux i KDE Plasma**

Twój komputer ↔ Orange Pi 5B albo dowolny serwer Samba/SMB lub SSH

![Wersja](https://img.shields.io/badge/wersja-2.0.3-orange)
![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus&logoColor=white)
![Qt 6](https://img.shields.io/badge/Qt-6-41CD52?logo=qt&logoColor=white)
![Arch Linux](https://img.shields.io/badge/Arch_Linux-1793D1?logo=archlinux&logoColor=white)
![KDE Plasma](https://img.shields.io/badge/KDE_Plasma-6-1D99F3?logo=kde&logoColor=white)
![Licencja GPL v3](https://img.shields.io/badge/licencja-GPLv3-blue)

[Funkcje](#funkcje) • [Instalacja](#instalacja) • [Konfiguracja serwera](#konfiguracja-serwera) • [Użytkowanie](#użytkowanie) • [Rozwiązywanie problemów](#rozwiązywanie-problemów)

</div>

---

![Pulpit z trzema profilami](docs/pulpit.png)

## Funkcje

### Synchronizacja
| Tryb | Działanie |
|---|---|
| **Aktualizacja** (domyślny) | Jednokierunkowo na serwer: dodaje i odświeża pliki, niczego nie usuwa. |
| **Lustrzana** | Serwer staje się kopią folderu lokalnego, razem z usunięciami (można je wyłączyć w profilu). |
| **Dwukierunkowa** | Zmiany wędrują w obie strony (tylko udziały SMB). |

- Wiele niezależnych profili.
- Dwa sposoby połączenia: **udział SMB** (`smb://`, bez ręcznego montowania, albo zamontowany folder) albo **rsync przez SSH** (tryby Aktualizacja i Lustrzana, logowanie kluczem).
- Konflikty: nowszy plik, większy plik, pytaj albo zachowaj obie wersje.
- Harmonogram (co określony czas lub codziennie) i obserwowanie folderu na żywo.
- Równoległe kopiowanie, wykrywanie przeniesionych plików, limit prędkości (także w wybranych godzinach).
- Opcjonalne porównywanie zawartości (sumy kontrolne).

### Bezpieczeństwo danych
- **Podgląd zmian** przed wykonaniem czegokolwiek.
- **Kosz** `.orangesync-trash/` na usunięte i nadpisane pliki (domyślnie 30 dni).
- **Ochrona przed masowym usunięciem**: przebieg, który skasowałby ponad 30% plików (i co najmniej 10), jest wstrzymywany do ręcznego potwierdzenia.
- Kontrola nazw nieobsługiwanych przez SMB i kolizji wielkości liter.
- Kontrola wolnego miejsca i pomijanie plików zmienionych przed chwilą.
- Hasła wyłącznie w **KWallet** (Secret Service), nigdy w pliku profilu.

### Integracja z KDE Plasma
- Usługa w tle: synchronizacja działa także po zamknięciu okna.
- Ikona w zasobniku, powiadomienia z przyciskami, menu kontekstowe w Dolphinie.
- Warunki automatycznych przebiegów: wybrane sieci Wi-Fi, łącze taryfowe, praca na baterii.
- Jasny i ciemny motyw z palety systemowej.
- Interfejs po **polsku i angielsku**, przełączany bez restartu.

## Zrzuty ekranu

| Podgląd zmian | Historia |
|---|---|
| ![Podgląd zmian](docs/podglad.png) | ![Historia transferów](docs/historia.png) |

## Instalacja

### Wymagania
- Arch Linux (`x86_64` lub `aarch64`) z KDE Plasma 6
- Qt 6.4 lub nowszy, CMake 3.25 lub nowszy, Ninja, kompilator C++20

```bash
sudo pacman -S --needed base-devel cmake ninja qt6-base qt6-svg qtkeychain-qt6 glib2 gvfs gvfs-smb rsync openssh
```

Po pierwszej instalacji pakietu `gvfs` wyloguj się i zaloguj ponownie.

### Pakiet Arch Linux (zalecane)
W katalogu z pobranym repozytorium:

```bash
makepkg -si
```

### Kompilacja testowa bez instalacji
```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build
./build/orangesync
```

### Usunięcie
```bash
systemctl --user disable --now orangesyncd.service
sudo pacman -Rns orangesync
```

> [!IMPORTANT]
> **Aktualizacja z wersji 1.x:** przed instalacją zamknij stary program (ikona w zasobniku → *Zakończ*). W przeciwnym razie będzie synchronizował równolegle z nową usługą.

## Konfiguracja serwera

Przykłady dla Orange Pi 5B z systemem Armbian. Zamień `uzytkownik` i `orangepi.local` na własne wartości.

### Wariant A: Samba/SMB

Na serwerze:

```bash
sudo apt install samba
sudo mkdir -p /srv/dane && sudo chown uzytkownik: /srv/dane
sudo smbpasswd -a uzytkownik
```

Dopisz na końcu `/etc/samba/smb.conf`, a potem wykonaj `sudo systemctl restart smbd`:

```ini
[dane]
   path = /srv/dane
   read only = no
   valid users = uzytkownik
```

Na komputerze **niczego nie trzeba montować**:

1. W kreatorze lub w profilu wpisz nazwę albo adres serwera (np. `smb://orangepi.local`), użytkownika i hasło.
2. Kliknij **Przeglądaj...**, wybierz udział, a w nim katalog. Możesz też od razu utworzyć nowy.
   Przy włączonej opcji **Kopiuj sam folder, a nie tylko jego zawartość** w wybranym katalogu powstanie folder o nazwie folderu lokalnego, np. `.../kopie/Zdjecia`.
3. Zapisz profil. Przed każdym podglądem i synchronizacją program sam połączy się z udziałem, także po restarcie komputera. Hasło jest przechowywane w KWallet.

Profil zapisuje pełny adres, np. `smb://orangepi.local/dane/zdjecia`.

#### Opcjonalnie: stałe montowanie przez `/etc/fstab`

Jeśli wolisz mieć udział zamontowany na stałe (pakiet `cifs-utils`), utwórz plik z hasłem i wskaż w profilu folder `/mnt/...`:

```bash
sudo install -d -m 700 /etc/samba/credentials
sudo install -m 600 /dev/null /etc/samba/credentials/orangepi
sudoedit /etc/samba/credentials/orangepi
```

Wpisz do niego:

```ini
username=uzytkownik
password=twoje-haslo
```

Dodaj wiersz do `/etc/fstab` (sprawdź swój `uid` i `gid` poleceniem `id`):

```fstab
//orangepi.local/dane  /mnt/orangepi  cifs  credentials=/etc/samba/credentials/orangepi,uid=1000,gid=1000,iocharset=utf8,_netdev,nofail,x-systemd.automount  0  0
```

Następnie:

```bash
sudo mkdir -p /mnt/orangepi
sudo systemctl daemon-reload && sudo systemctl restart remote-fs.target
```

### Wariant B: rsync przez SSH

Szybszy przy wielu małych plikach. Na serwerze:

```bash
sudo apt install rsync openssh-server
```

Na komputerze (klucz wygeneruj tylko, jeśli jeszcze go nie masz):

```bash
ssh-keygen -t ed25519
ssh-copy-id uzytkownik@orangepi.local
ssh uzytkownik@orangepi.local true
```

Jeśli klucz jest chroniony hasłem, musi być załadowany do agenta SSH widocznego dla usługi.

## Użytkowanie

1. Przy pierwszym uruchomieniu kreator przeprowadzi Cię przez utworzenie profilu i sprawdzi połączenie.
2. Otwórz **Podgląd zmian** i kliknij **Skanuj**, aby zobaczyć, co zostanie zrobione.
3. Kliknij **Synchronizuj teraz**.
4. Włącz w profilu harmonogram lub obserwowanie folderu.
5. Aby synchronizacja działała od zalogowania, włącz w **Ustawieniach** start usługi.

### Wiersz poleceń
```bash
orangesync                                   # otwórz okno
orangesync --minimized                       # uruchom w zasobniku
orangesync --sync-profile "Dokumenty"        # synchronizuj profil o tej nazwie
orangesync --sync-path ~/Dokumenty           # synchronizuj profil obejmujący folder
orangesync --show-log                        # otwórz dziennik zdarzeń
```

### Pomijanie plików
Wzorce ustawisz w profilu albo w pliku `.syncignore` w folderze lokalnym. Wiersze zaczynające się od `#` to komentarze.

```gitignore
*.iso
build/
/tylko-w-katalogu-glownym.txt
```

Domyślnie pomijane są między innymi `.git/`, `node_modules/`, `.cache/`, `*.tmp`, `*.part` i `*~`.

## Architektura

```mermaid
flowchart LR
    A["orangesync<br/>okno i zasobnik"] <-->|D-Bus| B["orangesyncd<br/>harmonogram i silnik"]
    C["Dolphin / wiersz poleceń"] --> B
    B -->|SMB| D[("Serwer")]
    B -->|rsync + SSH| D
    B <--> E["KWallet"]
```

| Co | Gdzie |
|---|---|
| Profile | `~/.config/orangesync/orangesync/` |
| Historia | `~/.local/share/orangesync/orangesync/history/` |
| Log usługi | `journalctl --user -u orangesyncd` |

```text
app/     kod źródłowy (silnik, usługa, interfejs)
data/    plik .desktop, ikona, jednostka systemd, aktywacja D-Bus, AppStream
tests/   testy integracyjne
docs/    grafiki do tego pliku
```

## Testy

```bash
cmake -B build -G Ninja -DORANGESYNC_BUILD_TESTS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

Test usługi uruchamia prawdziwy `orangesyncd` na prywatnej szynie D-Bus (potrzebne `dbus-run-session`).

## Rozwiązywanie problemów

| Objaw | Co sprawdzić |
|---|---|
| „Łączenie z usługą w tle...” nie znika | `systemctl --user status orangesyncd` i log usługi |
| Nie można połączyć się z udziałem | Czy zainstalowane są `gvfs` i `gvfs-smb` (po instalacji wyloguj się i zaloguj); czy login i hasło są poprawne |
| Profil ma adres `smb://serwer/` bez katalogu | Otwórz profil i wybierz katalog przyciskiem **Przeglądaj...** |
| Profil jest offline | Czy serwer odpowiada na porcie 445 (SMB) lub porcie SSH |
| SSH działa w terminalu, a w programie nie | Wskaż plik klucza w profilu; usługa może nie widzieć agenta SSH |
| Przebieg zablokowany przez ochronę usuwania | Przejrzyj **Podgląd zmian** i potwierdź ręcznie, jeśli usunięcia są zamierzone |
| Trzeba odzyskać plik | Katalog `.orangesync-trash/` w folderze synchronizowanym po stronie, z której plik zniknął |

Historia wersji: [CHANGELOG.md](CHANGELOG.md)

## Wsparcie projektu

Jeśli OrangeSync Ci się przydaje, możesz wesprzeć dalszy rozwój dobrowolnym przelewem. Dziękuję!

| | |
|---|---|
| **Odbiorca** | Krzysztof Kowolik |
| **IBAN** | `PL 15 1050 1243 1000 0090 6374 2739` |
| **BIC / SWIFT** | `INGBPLPW` |

## Autor i licencja

<img src="docs/autor.svg" alt="Z3r[0x30]" height="24">

Copyright © 2026 Krzysztof Kowolik

OrangeSync jest wolnym oprogramowaniem: możesz go rozpowszechniać i modyfikować na warunkach [GNU General Public License](LICENSE) w wersji 3 lub (według Twojego wyboru) dowolnej nowszej, wydanej przez Free Software Foundation.

Program jest udostępniany w nadziei, że będzie przydatny, ale **bez żadnej gwarancji**, nawet domyślnej gwarancji przydatności handlowej albo do określonego celu. Szczegóły zawiera licencja.
