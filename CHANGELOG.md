# Historia zmian

## 2.0.3
- Nowa opcja profilu „Kopiuj sam folder, a nie tylko jego zawartość”: w miejscu docelowym powstaje folder o tej samej nazwie. Włączona dla nowych profili; w istniejących trzeba ją zaznaczyć.
- Synchronizacja dwukierunkowa nie korzysta już z zapamiętanego stanu po zmianie folderów w profilu, co mogło prowadzić do usunięcia plików.

## 2.0.2
- Synchronizacja przez Sambę bez ręcznego montowania: program sam łączy się z udziałem przed podglądem i synchronizacją.
- „Przeglądaj...” w profilu i kreatorze pokazuje udziały serwera i pozwala wybrać katalog; „Testuj połączenie” sprawdza logowanie.
- Poprawione: fałszywy komunikat o braku wolnego miejsca (0 B) na udziale.
- Poprawione: data modyfikacji plików nie zapisywała się na udziale, przez co były kopiowane ponownie.
- Poprawione: błąd „folder zdalny niedostępny” tuż po połączeniu z udziałem.
- `gvfs` i `gvfs-smb` są teraz wymaganymi zależnościami.

## 2.0.1
- Zmiana licencji z MIT na GNU GPL w wersji 3 lub nowszej.

## 2.0.0
- Usługa w tle `orangesyncd` (D-Bus `org.orangesync.Daemon`, jednostka użytkownika systemd): przejęła profile, harmonogramy, obserwowanie folderów, transfery i powiadomienia. Okno i zasobnik są jej klientami.
- Dwie opcje w menu zasobnika: zakończenie samego okna albo zakończenie z zatrzymaniem synchronizacji.
- Opcjonalny start usługi po zalogowaniu.
- `--sync-path`, `--sync-profile` i menu Dolphina działają bez otwierania okna.
- Poprawiony przycisk „Synchronizuj teraz” po podglądzie zmian.

## 1.0.6
- Poprawiona nazwa zależności w `PKGBUILD`: `qtkeychain-qt6`.

## 1.0.5
- Historia z wykresem transferu, powiadomienia z przyciskami, menu kontekstowe Dolphina, wiersz poleceń, metadane AppStream.

## 1.0.4
- Warunki automatycznej synchronizacji (Wi-Fi, łącze taryfowe, bateria), limit prędkości w wybranych godzinach, plik `.syncignore`.

## 1.0.3
- Równoległe skanowanie i kopiowanie, wykrywanie przeniesionych plików w trybie lustrzanym.

## 1.0.2
- Hasła w KWallet, backend rsync przez SSH, kreator pierwszego uruchomienia, sprawdzanie dostępności serwera.

## 1.0.1
- Kosz, ochrona przed masowym usunięciem, kontrola nazw dla SMB, kontrola wolnego miejsca, pomijanie świeżo zmienionych plików.

## 1.0.0
- Pierwsze wydanie.
