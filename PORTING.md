# Portierung RockWheel -> iPod Classic (`ipod6g`)

## Status

| Phase | Inhalt | Stand |
|---|---|---|
| 0 | Fork, Remotes, Branch, Doku | fertig |
| 1 | Recon, Toolchain, Portierungsplan | fertig, Plan freigegeben |
| 2 | Baseline-Builds | fertig: alle drei Builds laufen |
| 3 | Port | fertig, Write-Behind (Schritt 11) inklusive |
| 4 | Tests im Simulator, Review | fertig (Review-Fixes eingearbeitet, fstest 4096 bestanden) |
| 5 | Gerät | läuft; alle Tests am Gerät bestanden (2026-12-04); Performance-Durchgang installiert 2026-12-09 |
| Review | Multi-Agent-Review, Fixes Gruppe 1-3 | fertig auf Branch `review-fixes` (2026-12-14), noch nicht am Gerät; siehe „Review und Review-Fixes“ |

Die Recon-Befunde stammen aus dem Lesen des Codes; was seitdem gebaut oder getestet wurde,
steht unter "Testergebnisse".

## Umgebung

- Toolchain: `~/rockbox-toolchain` (arm-elf-eabi-gcc 9.5.0, binutils 2.38), nativ auf
  Apple Silicon mit unverändertem `tools/rockboxdev.sh`, ohne `sudo`.
- Per `brew` ergänzt: gnu-sed, coreutils (mit `--ignore-dependencies`), texinfo, automake,
  make.
- SDL2: sdl2-compat 2.32.74 (auf SDL3). Der Simulator wird mit Homebrews `gcc-16` gebaut.

## Entscheidungen

- Fork: `maxzimmermnn/RockWheel`, Branch `ipod6g` auf Basis von `upstream/main`
  (`bad01aec93`).
- Das Repo liegt im Unterordner `rockwheel-classic/RockWheel`; `PROMPT.md` bleibt außerhalb.
- Die Rockbox-Basis `f3ffe789ef` ist in der RockWheel-Historie enthalten; die komplette
  Rockbox-Historie wurde deshalb nicht zusätzlich geholt.
- `CLAUDE.md` steht in der Upstream-`.gitignore` und wurde mit `git add -f` aufgenommen.
- Antworten des Nutzers zum Plan (Checkpoint):
  1. Crate (oder ein Mac-Skript) darf Baseline-`cover.jpg` für PNG-/progressive Cover
     schreiben.
  2. Alle Rockbox-Plugins (keine RockWheel-Kürzung auf `ipod6g`).
  3. Frische `config.cfg` auf dem Gerät; die alte bleibt im Backup. Später erweitert:
     ganz sauberer Start, nichts aus dem alten `.rockbox` wird übernommen.
  4. Sound Check bleibt wie in RockWheel (ReplayGain aus Tags, nur Absenkung).
  5. Ein rein lesendes `diskutil info` ist erlaubt, sobald der iPod angeschlossen ist.
- Build-Fixes in Phase 2:
  - `list_covers.c`: ATA-Warte-Steuerung nur, wo `drivers/ata.c` gebaut wird
    (`HAVE_RW_ATA_WAIT_CONTROL` in `config.h`).
  - `ipod6g/button-target.h`: Masken für Wake Screen wie bei den anderen Click-Wheel-iPods
    (fehlte für `button_dark_wheel()`).
  - `iap2/library.c`: Report nur beim ARC-Controller (PortalPlayer) über die ungecachte
    Sicht schreiben; der DesignWare-Treiber des Classic pflegt den Cache selbst.
- Port in Phase 3 (jeweils eigener Commit; `ipodvideo` danach byte-identisch, siehe
  Testergebnisse):
  - LCD-Hooks (`HAVE_RW_LCD_HOOKS`, nur `ipod6g`-Firmware): `lcd-s5l8702.c` ruft Filter
    und Hold wie `lcd-video.c`; das Update beim Aufwachen geht an jedem Hold vorbei.
  - Night Shift (`HAVE_LCD_TINT`) im Classic-LCD-Treiber, beim Kopieren in den DMA-Puffer.
  - `WHEEL_ACCEL_START 360` wie beim Video.
  - `HAVE_RW_NO_ITUNES`: keine iTunesDB, Play Counts oder ArtworkDB werden gelesen, auch
    keine alte auf der Platte. Sound Check nimmt die ReplayGain-Tags (nur Absenkung).
  - `HAVE_RW_LARGE_LIBRARY` (Video, Photo, Classic): Bibliotheksräume bis 65000 Titel,
    Max Playlist Size 32000/65000.
  - Listen-Cover-Slots auf `MAX_VARIABLE_LOG_SECTOR` (4096) ausgerichtet, damit
    `file_map()` auf Volumes mit 2- oder 4-KB-Sektoren funktioniert.
  - Cover Flow nutzt auf dem S5L8702 den 1-MHz-Timer (`TECNT`) statt des 10-ms-Ticks.
  - Boot-Logo auf Schwarz (`STOCK_BOOT_LOGO`), 4 zusätzliche Thread-Slots.
  - `HAVE_RW_PANE_SHORT_NAMES` (Video, Classic): kurze Menünamen neben der Pane, in allen
    47 Sprachdateien um `ipod6g` ergänzt.
  - Plugins: `ipod6g` bekommt alle Rockbox-Plugins (keine Kürzung in `buildzip.pl`).
- Fixes aus Phase 4 (Simulator):
  - Erste Bibliothek ohne Finder (`HAVE_RW_NO_ITUNES`, `tagcache.c`): Ohne iTunesDB baute
    RockWheel die Datenbank nur über "Initialize Now". Jetzt startet ohne Datenbank der
    Import wie nach einem Sync, beim Booten und nach USB, unter "Updating Library" samt
    Covern.
  - Eingebettete FLAC-Lyrics (`HAVE_RW_VORBIS_LYRICS`, `vorbis.c`): Vorbis-Kommentare
    `LYRICS`/`UNSYNCEDLYRICS` werden wie ein ID3-USLT-Frame gelesen, synchronisiert bei
    LRC-Zeitstempeln. Nur FLAC, nur `ipod6g`.
- Fixes aus dem unabhängigen Review (Phase 4):
  - `lcd_update_rect()` auf dem S5L8702 schneidet das Rechteck jetzt auf den Bildschirm zu
    wie `lcd-video.c`; ein leeres Rechteck hätte mit Night Shift über `lcd_dblbuf`
    hinausgeschrieben.
  - `/iPod_Control/Music` ist auf `ipod6g` ein normaler Ordner (`itunesdb_synced_path()`,
    `finder_dir()`): Dateien dort werden nach USB gefunden, als gelöscht erkannt, mit
    eigenen Tags/Covern gelesen und `database.ignore` gilt.
  - Der erste Bibliotheksaufbau ohne Finder wird höchstens zweimal pro Start versucht und
    nicht bei vorhandener `database_commit.ignore`; ein Aufbau, der nicht fertig werden
    kann, scannt also nicht bei jedem USB-Trennen die ganze Platte.
  - Nicht übernommen: Versionssprung der Listen-Cover-Datei (es gibt keine
    `list_covers.dat` aus einem älteren `ipod6g`-Build), `lcd_waking` außerhalb des Mutex
    (nur kosmetisch).
- Bewusst unverändert auf `ipod6g`: About-Screen zeigt "iPod" ohne Seriennummer/Modell
  (die kamen beim Video aus der Apple-USB-Identität); Akku-Einstellung ist die normale
  Rockbox-Einstellung (Standard 550 mAh); RAM fest 64 MB; Health-Log ohne ATA-Zähler.

## Recon-Ergebnisse

- **Cover ohne iTunes:** Cover Flow ist das Plugin `pictureflow`. `ITUNESDB_HAVE_ART` ist auf
  `ipod6g` bereits wahr. Der Cover-Durchlauf liest eingebettete Baseline-JPEGs und
  Ordnerbilder (`<album>`, `cover` als jpeg/jpg/bmp, `folder.jpg`) ohne iTunesDB.
- **PNG und progressive JPEG** zeigt das Gerät nicht an (außer über `covers_inbox.dat` vom
  Mac). Ist das eingebettete Bild so eines, wird trotzdem noch das Ordnerbild versucht.
- **Themes, Fonts, Backdrops** werden nach 320x240x16 gepackt und brauchen keine Änderung.
  Modellgebunden ist nur das Kürzen der Plugin-Liste (`tools/buildzip.pl`).
- **Sicherer Linkfehler:** `apps/list_covers.c` ruft `ata_spin_waits()` und
  `ata_dma_yield_always()` auf; beide gibt es nur in `firmware/drivers/ata.c`, das auf
  `ipod6g` nicht gebaut wird.
- **Stille Lücke LCD:** `s5l8702/lcd-s5l8702.c` ruft RockWheels Update-Hooks nicht auf
  (Übergänge, Schatten der Menü-Pane, Helligkeitsleiste). Der Simulator ruft sie auf, zeigt
  den Fehler also nicht.
- **Stille Lücke Tasten:** In `s5l8702/ipod6g/button-target.h` fehlen die Makros für
  "Wake Screen".
- **Sound Check** nutzt ohne iTunesDB schon die ReplayGain-Tags, senkt aber nur ab (maximal
  0 dB).
- **Ohne Modell-Guard** (also vermutlich vorhanden, zu testen): Lyrics, EQ-Presets,
  RAM-Datenbank, journaled Commits, vorberechnete Cover und Farben. `database.ignore` gilt
  auch für den Cover-Durchlauf.
- **Single-Core:** `codec_cop` und COP-Zeichnen sind sauber über `NUM_CORES > 1` geschützt.

## Plan

Implementierungsdetails: [docs/ipod6g-recon/plan-details.md](docs/ipod6g-recon/plan-details.md).
Cover-Flow-Analyse: [docs/ipod6g-recon/coverflow.md](docs/ipod6g-recon/coverflow.md).

Prüfungen nach jedem Schritt: `ipodvideo` bauen und alle `.o`, `.rock`, `.codec` mit der
Baseline vergleichen (ohne Versionsobjekt); `ipod6g` nativ und als Simulator bauen; bei
Änderungen an gemeinsamem Code `make -C tests check`. Jedes `HAVE_RW_*`, das
`IPOD_VIDEO || IPOD_COLOR` ersetzt, wird auch in `ipodcolor.h` gesetzt. Neue Einträge in
`ipod6g.h` stehen unter `#ifndef BOOTLOADER`.

| # | Schritt | Dateien | Risiko |
|---|---|---|---|
| 0 | Baselines: `ipodvideo`, `ipod6g`, Simulator, Tests; `ipod6g`-Bootloader nur als Vergleich bauen (nie installieren) | - | niedrig |
| 1 | Linkfehler beheben (`HAVE_RW_ATA_WAIT_CONTROL`), weitere Buildfehler | `config.h`, `list_covers.c` | niedrig |
| 2 | LCD-Hooks nachrüsten; Night Shift als zweiter Commit | `lcd-s5l8702.c`, `ipod6g.h` | mittel, nur am Gerät prüfbar |
| 3 | Eingabe: Wake Screen, `WHEEL_ACCEL_START 360` | `ipod6g/button-target.h`, `ipod6g.h` | niedrig |
| 4 | iTunes sauber abschalten (`HAVE_RW_NO_ITUNES`), damit auch eine alte iTunesDB nicht importiert wird | `itunesdb.c`, `ipod6g.h` | niedrig |
| 5 | Große Bibliothek (`HAVE_RW_LARGE_LIBRARY`): Werte wie Video | `tagcache.c`, `settings_list.c`, Config-Header | mittel |
| 6 | Cover-Pfad: Listen-Cover-Slots auf 4 KB ausrichten, Mikrosekunden-Timer für Cover Flow | `list_covers.c`, `pictureflow.c` | mittel |
| 7 | UI-Parität: Boot-Logo, Zusatz-Threads, ggf. kurze Menütexte | `ipod6g.h`, `root_menu.c`, `.lang` | niedrig |
| 8 | Simulator-Tests mit Testbibliothek, Screenshots | `docs/ipod6g-screenshots/` | - |
| 9 | Vor dem ersten Schreiben aufs Gerät: Sektorgröße der Karte lesen; bei 4096/2048 `tools/fstest` anpassen und bestehen lassen (erledigt: 4096, bestanden) | `tools/fstest` | höchstes (Daten) |
| 10 | Gerätestart ohne Write-Behind (Phase 5) | - | - |
| 11 | USB Write-Behind, eigener Commit, mit Prüfsummen-Test | `ipod6g.h` | hoch |

### Grenzen der Bibliothek (Schätzung)

- 65000 Titel (`LIBRARY_ROWS_MAX`); pro Titel etwa 137 B exakt plus ca. 170 B Strings,
  also etwa 20 MB bei 65000.
- Dircache maximal 6 MB, zählt alle Dateien auf der Karte; wird vermutlich bei 60-70k
  Dateien eng.
- 26000 verschiedene Cover (`COVERS_SLOTS_MAX`), etwa 230 MB Platz je 1000 Cover.

### Funktionen

| Funktion | Plan | Grund |
|---|---|---|
| Cover Flow, kinetisches Scrollen, Listen, Album-Header, Now-Playing-Farben | portieren | gleicher Code, Schritte 1, 2, 6 |
| Theme, Fonts, Icons, Menüs, Boot-Logo | portieren | Schritte 2, 7 |
| Lyrics, EQ-Presets, RAM-DB, Journal, vorberechnete Cover | portiert | im Simulator getestet; FLAC-`LYRICS` neu |
| Sound Check | über ReplayGain-Tags | nur Absenkung |
| Night Shift, Write-Behind | portieren, späte Commits | Schritte 2, 11 |
| iTunesDB, ArtworkDB, Play Counts, SysInfoExtended, Apple-USB-Identität, Synced Covers | deaktiviert | kein Finder/iTunes-Sync |
| Dual-Core-Decoding, Zeichnen auf dem COP | entfällt | Single-Core |
| PNG-/progressive Cover auf dem Gerät | zurückgestellt | auf dem Mac lösen |
| USB-Zeile (Sync/Charge/Ask), RockWheel-USB- und Ladebildschirm | zurückgestellt | an `USB_IPOD_IDENTITY` gebunden |
| Idle Sleep, Turn Off After Sleep, Akkustand-Haltung | zurückgestellt | Messwerte für den Classic fehlen |
| Hang-Catcher, Panic Record, CPU-Zeit, ATA-Zähler | zurückgestellt | PortalPlayer-spezifisch |
| DAC-Standby, PCF50605-Zubehör-Polling | deaktiviert | andere Hardware |

## Fragen an den Nutzer (beantwortet, siehe Entscheidungen)

1. Darf Crate (oder ein Mac-Skript) ein Baseline-`cover.jpg` in Albumordner schreiben, deren
   Cover PNG oder progressiv ist? Empfehlung: ja.
2. Alle Rockbox-Plugins oder RockWheels gekürzte Liste? Empfehlung: alle.
3. Frische `config.cfg` auf dem Gerät (alte bleibt im Backup)? Empfehlung: ja.
4. Sound Check: nur absenken (heutiges RockWheel-Verhalten) oder wie Standard-Rockbox auch
   anheben, mit "Prevent Clipping"? Empfehlung: erst unverändert lassen.
5. Sektorgröße der Karte (für Schritt 9): Darf ich ein rein lesendes `diskutil info`
   ausführen, sobald der iPod angeschlossen ist? (Der Debug-Bildschirm "Disk info" zeigt nur
   die Clustergröße.) Empfehlung: ja.

## Größte Risiken auf echter Hardware

1. RockWheels stark geändertes `fat.c`/Dircache auf einem Volume mit Sektoren ungleich 512.
2. Write-Behind auf dem DesignWare-USB-Controller.
3. RockWheels umgeschriebener USB-Stack samt iAP2, auf diesem Controller nie gelaufen.
4. LCD-Hooks: hängendes oder veraltetes Bild, Tearing.
5. Single-Core-Last: Cover Flow bei Hi-Res-FLAC; Dauer des ersten Cover-Durchlaufs.
6. `ata_flush` wird jetzt beim Speichern der Datenbank aufgerufen (Auswerfen/Ausschalten
   testen).
7. IRAM, Stack und Alignment durch Änderungen an Kernel, `pcmbuf` und DSP.

## Bekannte Probleme

- Upstream-Testsuite: `check-keys` und `check-itunesdb` (veraltete Stubs bzw.
  Signaturen), `check-lines` (Referenz passt nicht mehr) und `check-disk` (braucht Commit
  `1be9ae95b6`, der nicht in der Historie ist) scheitern schon unverändert auf
  `upstream/main`. Nicht Teil des Ports.
- Der `ipod6g`-Bootloader wird nicht gebaut und nicht angefasst; nur `.rockbox` wird
  ersetzt.

## Phase 5: Gerät

Befunde vom angeschlossenen iPod (2026-12-04, nur gelesen):

- Volume `BOXY`, FAT32, 512,7 GB, 351 GB frei, Cluster 32 KB, Blockgröße über USB
  **4096 Byte** (also FAT-Sektoren von 4096 Byte; nativ 512 oder 4096 je nach IDENTIFY).
- Wurzel: `Music`, `Playlist-Tracks`, `Playlists`, `.crate`, `.scrobbler.log.imported-*`;
  kein `iPod_Control`.
- `.rockbox` (344 MB, Rockbox `8f59462873-261117`): neben dem Standard eigene EQ-Presets
  (`eqs/`), Spieldaten (`doom`, `duke3d`, `quake`, `wolf3d`, `xworld`, `timidity`,
  `patchset`, ca. 140 MB), `config01.cfg`, `sound01.cfg`, `shortcuts.txt`,
  `most-recent.bmark`, `rocks/apps/lastfm_scrobbler.cfg`.
- Backup: `~/Documents/rockwheel-classic/backup-rockbox-2026-12-04/` (2440 Dateien,
  SHA-1 aller Dateien identisch), die importierte Scrobbler-Datei in
  `backup-root-2026-12-04/`.
- Last.fm: RockWheel hat einen eingebauten Logger (`apps/scrobbler.c`, Standard an), der
  `/.scrobbler.log` im Format Audioscrobbler 1.1 schreibt, wie bisher das Plugin. Das alte
  Plugin nicht zusätzlich starten (doppelte Einträge).
- Entscheidung des Nutzers: sauberer Start, **nichts** aus dem alten `.rockbox` kommt
  zurück (RockWheels Menüs sind anders). Alles bleibt im Backup auf dem Mac. Insbesondere
  nie `database_*.tcd` zurückkopieren: Mit einer alten Datenbank würde der automatische
  erste Aufbau nicht starten.

Paket: `build-ipod6g/rockbox.zip` (56 MB, nur `.rockbox/`, keine `config.cfg`).

Schritte (Schreibzugriffe aufs iPod-Volume nur nach ausdrücklichem OK):

1. iPod per USB anschließen. Startet Rockbox, kommt es als USB-Laufwerk; sonst
   MENU+SELECT bis zum Neustart halten, dann sofort SELECT+PLAY für den Disk Mode.
2. Nur lesend: `diskutil list external physical` und `diskutil info <Volume>`
   (logische Sektorgröße, Dateisystem). Bei 2048 oder 4096 Byte zuerst `tools/fstest`
   dafür anpassen und bestehen lassen (Plan-Schritt 9).
3. Backup auf den Mac:
   `rsync -a "/Volumes/<iPod>/.rockbox/" ~/Documents/rockwheel-classic/backup-rockbox-<Datum>/`,
   danach Dateizahl und Größe vergleichen.
4. Ersetzen: alten `.rockbox`-Ordner auf dem iPod löschen und `rockbox.zip` ins
   Volume-Wurzelverzeichnis entpacken (`ditto -x -k rockbox.zip "/Volumes/<iPod>/"`).
   Musik, `/Playlist-Tracks` und deren `database.ignore` bleiben unberührt. Aus dem
   Backup kommt nichts zurück (sauberer Start).
5. Auswerfen (`diskutil eject`), Kabel ziehen.
6. Erster Start: Sprache wählen, dann läuft "Updating Library" (Titel, Cover, Farben).
   Bei großer Bibliothek kann das lange dauern; nicht unterbrechen.
7. Prüfen: Songzahl, `/Playlist-Tracks` nicht in der Bibliothek, Cover Flow (auch schnelles
   Drehen), Now Playing mit Cover Colours, Lyrics, EQ, Night Shift, Bild nach Hold/Wake,
   USB-Verbindung und Auswerfen, Ausschalten. `.rockbox/health.log` danach auf den Mac
   kopieren.

Rückweg:

- RockWheel startet nicht: MENU+SELECT (Neustart), dann SELECT+PLAY (Disk Mode). Oder beim
  Start den Hold-Schalter an: Der Bootloader startet die Apple-Firmware.
- Im Disk Mode bzw. als USB-Laufwerk: `.rockbox` löschen und das Backup als `.rockbox`
  zurückkopieren. Der Bootloader bleibt in jedem Fall unverändert.

## Testergebnisse

- Toolchain-Smoke-Test (ARM926EJ-S und ARM7TDMI, Link gegen libgcc): bestanden.
- Phase 2 (2026-12-04):
  - `ipodvideo` unverändert: baut ohne Warnung, `make zip` 50 MB. Als Baseline in
    `build-ipodvideo-base/` aufbewahrt.
  - `ipod6g` unverändert: 3 Linkfehler (`ata_spin_waits`/`ata_dma_yield_always`,
    `button_dark_wheel`, `UNCACHED_ADDR`), sonst alles kompiliert. Nach den Fixes: baut,
    `rockbox.ipod` 1,6 MB, 0 Warnungen aus RockWheel-Code.
  - Simulator `ipod6g`: baut ohne Änderungen.
  - `ipodvideo` nach den Fixes: alle `.o`/`.rock`/`.codec` byte-identisch mit der Baseline,
    außer Versionsstring (`version.o`, `panic.o`) und `__TIME__` in Quake.
  - Testsuite: 14 von 18 Zielen grün, darunter `check-codecs` (17 Fixtures, auch FLAC),
    `check-wheel` (3,1 Mio. Prüfungen), `check-covers`, `check-noise`, `check-fw`,
    `check-iap2`. Zu den vier roten siehe "Bekannte Probleme".
- Phase 3 (2026-12-04): nach jedem Schritt `ipod6g`, `ipodvideo` und Simulator gebaut.
  - `ipodvideo`: alle Objekte, Plugins, Codecs und alle 48 `.lng` byte-identisch mit der
    Baseline (außer Versionsstring und `__TIME__`).
  - `ipod6g`: baut ohne Warnung aus RockWheel-Code; `make zip` 56 MB. Enthält jede Datei
    des Video-Zips (Themes, Fonts, Icons, WPS, Backdrops) plus 238 Plugin-Dateien.
  - Nicht auf Hardware geprüft: LCD-Hooks, Night Shift, Timer, alles Weitere.
- Phase 4, Simulator (2026-12-04), Testbibliothek mit 32 Alben/120 Titeln (FLAC 16/44,
  24/96, MP3), Sonderzeichen, Compilation, PNG-/progressive Cover, Lyrics-Fälle,
  `/Playlist-Tracks` mit `database.ignore`, veraltete Fake-iTunesDB:
  - Erster Start: "Updating Library" läuft von selbst (nach dem Fix oben), 120 Titel.
    Meldung "Covers in an unsupported format: 5" passt zu den 5 PNG-/progressiven Covern.
  - `/Playlist-Tracks` bleibt draußen (120, nicht 124 Titel); die Fake-iTunesDB wird
    ignoriert.
  - Cover Flow, Albenliste mit Covern, Album-Header, Now Playing, Vollbild-Cover: wie beim
    Video. Platzhalter "PNG/Progressive JPEG not supported" erscheint für diese Cover.
  - Cover Colours (Text and Stars, Fill): Farben aus dem Cover.
  - Lyrics synchronisiert aus `.lrc`, `/Lyrics/<Artist> - <Titel>.lrc`, MP3-USLT und (neu)
    FLAC-`LYRICS`.
  - EQ: General Presets und eigene Presets wählbar.
  - `.m3u8` in `/Playlists`: Die Liste zeigt nur Titel aus der Datenbank (4 von 6), spielt
    aber alle 6, auch die aus `/Playlist-Tracks` (Tags aus der Datei). Das ist
    RockWheel-Verhalten, keine Port-Folge.
  - USB: Der Classic zeigt den Rockbox-USB-Bildschirm (RockWheels eigener hängt an
    `USB_IPOD_IDENTITY`). Nach dem Trennen läuft die Bibliotheksprüfung.
  - About: Werte für "Other"/"Free" kommen im Simulator vom Mac-Datenträger.
  - Schnelles Drehen in Cover Flow: Im Simulator springt das Rad sofort ans Ende; das
    kinetische Gefühl lässt sich nur am Gerät beurteilen.
  - Emoji in Titeln wird als Kästchen gezeigt (Font ohne Emoji, wie beim Video).
  - `ipodvideo` nach beiden Fixes weiterhin byte-identisch mit der Baseline.

### Screenshots (Simulator `ipod6g`)

| | |
|---|---|
| ![Updating Library](docs/ipod6g-screenshots/01-updating-library.png) | ![Hauptmenü](docs/ipod6g-screenshots/02-main-menu.png) |
| ![Music](docs/ipod6g-screenshots/03-music-menu.png) | ![Cover Flow](docs/ipod6g-screenshots/04-cover-flow.png) |
| ![Cover Flow nach schnellem Drehen](docs/ipod6g-screenshots/05-cover-flow-after-fast-spin.png) | ![Alben](docs/ipod6g-screenshots/06-albums.png) |
| ![Album](docs/ipod6g-screenshots/07-album-view.png) | ![Now Playing](docs/ipod6g-screenshots/08-now-playing.png) |
| ![Cover Colours Text](docs/ipod6g-screenshots/09-now-playing-cover-colours-text.png) | ![Cover Colours Fill dunkel](docs/ipod6g-screenshots/10-now-playing-cover-colours-fill-dark.png) |
| ![Cover Colours Fill](docs/ipod6g-screenshots/11-now-playing-cover-colours-fill.png) | ![Lyrics .lrc](docs/ipod6g-screenshots/12-synced-lyrics.png) |
| ![Lyrics FLAC-Tag](docs/ipod6g-screenshots/12b-synced-lyrics-flac-tag.png) | ![EQ](docs/ipod6g-screenshots/13-eq-presets.png) |
| ![Settings](docs/ipod6g-screenshots/14-settings.png) | ![Display](docs/ipod6g-screenshots/15-settings-display.png) |
| ![Appearance](docs/ipod6g-screenshots/16-settings-appearance.png) | ![Extras](docs/ipod6g-screenshots/17-extras.png) |
| ![Playlist](docs/ipod6g-screenshots/18-playlist-m3u8.png) | ![Titel aus ignoriertem Ordner](docs/ipod6g-screenshots/19-now-playing-ignored-folder-track.png) |
| ![About](docs/ipod6g-screenshots/20-about.png) | ![USB](docs/ipod6g-screenshots/21-usb.png) |
- Plan-Schritt 9, Crash-Test des Dateisystems (`tools/fstest`, 2026-12-04): Harness um
  `GEOM=6g NATIVE=512|4096` und `FSTEST_BPB_SECTOR=4096` erweitert (alle Szenarien, jede
  Unterbrechung nach jedem Schreibzugriff, 8 Layouts x 4 Cache-Reihenfolgen).
  - Standardgeometrie nach dem Umbau: Ausgabe zeilengleich mit dem unveränderten Lauf.
  - FAT-Sektoren 4096 auf nativ 512 (Faktor 8) und nativ 4096: in jedem Szenario dasselbe
    Urteil wie bei 512 Byte. Abweichungen nur bei geometrieabhängigen Zahlen (FAT-Größe,
    Clusternummer hinter der FAT); bei nativ 4096 fallen zwei "lost"-Hinweise weg.
  - Bekannt und unverändert (auch upstream): `dupname` in playlist, rename, rename-over
    (zwischen neuem Eintrag und Löschen des alten), Damage-Fall "one-mid, cut".
  - Laufzeit je Geometrie ca. 11 Minuten.
- Phase 5, Installation (2026-12-04, mit OK des Nutzers): alten `.rockbox` gelöscht,
  `rockbox.zip` (`d275eaa91b`, SHA-256 `338779399f8e…`) entpackt, alle 750 Dateien per
  SHA-1 gegen das Zip geprüft, von macOS angelegte `._*`-Dateien entfernt, ausgeworfen.
  Musik, `Playlist-Tracks`, `Playlists`, `.crate` unberührt.
- Erster Gerätetest (Nutzer, 2026-12-04): "bis jetzt sieht alles gut aus, keiner der
  Tests failed" (Checkliste aus Phase 5: Bibliothek, `Playlist-Tracks` ausgelassen, Cover
  Flow, Now Playing, Lyrics, EQ, Night Shift, Hold/Wake, USB, Ausschalten).
- Nachbesserungen auf Wunsch des Nutzers (2026-12-04):
  - RockWheels USB-Bildschirm auf dem Classic (`HAVE_RW_USB_SCREENS`, getrennt von
    `USB_IPOD_IDENTITY`): "Connected / Eject before disconnecting.", nach dem Auswerfen
    "OK to Disconnect". Das Zurückholen der Platte nach dem Auswerfen samt Ladebildschirm
    (`HAVE_USB_ASK`, Video) ist nicht portiert: Es greift in den USB-Treiber ein.
  - Cover Flow: Oberkante geneigter Cover geglättet (`HAVE_RW_PF_EDGE_AA`), ein gemischtes
    Pixel je Spalte; flache Cover unverändert. Vergleich:
    ![Kante vorher/nachher](docs/ipod6g-screenshots/23-cover-flow-edge-aa-zoom.png)
  - Einmal im Simulator beobachtet, nicht reproduzierbar (3 Versuche mit frischer simdisk,
    Dateien in `/iPod_Control/Music`, USB, simuliertem Auswerfen): Cover Flow startete und
    beendete sich sofort. Vermutlich durch ein im laufenden Betrieb überschriebenes
    Plugin. Am Gerät beobachten.
- `health.log` vom ersten Start (gesichert in `~/Documents/rockwheel-classic/device-logs-2026-12-04/`):
  4075 Songs (Scan 34,3 s, Speichern 3,3 s), Cover 165 s (332 Bilder dekodiert, je ca.
  200 ms, das längste 730 ms), FAT-Freizählung beim Start 3,0 s, Audio 121,6 GB in 6152
  Dateien; Cover Flow längster Frame 25 ms; Puffer 58 MB, davon Audio 50 MB.
- Zwei Dateien fehlen in der Bibliothek (4075 von 4077): Ihre Pfade sind 297 und 317 Byte
  lang (Godspeed You! Black Emperor, "Lift Your Skinny Fists…"), Rockbox erlaubt 260
  (`MAX_PATH`), auch Standard-Rockbox. Derselbe Pfad schaltet den Fingerprint der
  Bibliotheksprüfung ab ("a path too long"): Nach jedem USB-Trennen läuft die volle
  Prüfung statt des Überspringens. Lösung in Crate: Dateinamen so kürzen, dass der Pfad
  unter 250 Byte UTF-8 bleibt.
- Update auf `8e537b4897` (2026-12-04, mit OK): Zip-Dateien über `.rockbox` kopiert, ohne
  zu löschen; Datenbank und Cover-Caches blieben, alle 750 Dateien per SHA-1 geprüft.
- Zweite Runde Nachbesserungen (2026-12-04), installiert als `283bfb7dac`:
  - **Write-Behind über USB** (`USB_WRITE_BEHIND`, `16f735e0ad`): Ring aus 16 × 24 KB
    (384 KB RAM), Schreib-Thread mit 1 KB Stack (Schreibpfad ca. 400 Byte laut
    `-fstack-usage`), Thread-Slots wie beim Video. Gemessen am Gerät mit 1,31 GB Zufallsdaten
    (1 Datei 1 GB, 20 × 5–12 MB, 2000 × bis 70 KB), `cp` + `sync` + Auswerfen:
    **7,35 MB/s vorher, 9,09 MB/s mit Write-Behind** (+24 %). Beide Male alle 2022 Dateien
    nach Ab- und Anstecken per SHA-1 identisch, kein Schreibfehler im `health.log`.
  - Cover Flow: auch die Unterkante geneigter Cover (Übergang zur Spiegelung) geglättet
    (`9736bdd25d`): ![Unterkante](docs/ipod6g-screenshots/24-cover-flow-bottom-edge-aa-zoom.png)
  - Cover Flow pausiert die Musik nicht mehr beim Öffnen (`HAVE_RW_COVER_FLOW_PLAYS_ON`,
    Standard von *Settings > Playback > Pause in Cover Flow* aus; die Einstellung bleibt).
  - Playlists ohne „Unsynced“-Ordner (`37ebf8cb83`): ohne iTunes ist nichts synchronisiert,
    alle Playlists stehen oben, mit On-The-Go, New Playlist und New Folder.
  - Playlists mit Songs außerhalb der Bibliothek (`HAVE_RW_PLAYLIST_FILE_VIEW`, `283bfb7dac`):
    Crates Playlists verweisen großteils auf `/Playlist-Tracks` (per `database.ignore` nicht
    in der Datenbank). RockWheels Playlist-Ansicht zeigt nur Datenbank-Songs, daher „0 songs“
    (Index am Gerät: Chill 217 Zeilen, 0 gefunden). Solche Playlists öffnen jetzt in Rockbox'
    dateibasierter Ansicht mit allen Zeilen; die Zeile zählt alle Songs. Indexversion 7,
    daher beim ersten Start neu aufgebaut.
    ![Playlists](docs/ipod6g-screenshots/26-playlists-outside-library.png)
  - Dieselben Playlists jetzt in RockWheels eigener Ansicht (`ee2990e8b2`): Songs außerhalb
    der Datenbank stehen in Dateireihenfolge zwischen den Datenbank-Songs, mit Titel und
    Artist aus den Tags und der Gesamtlänge im Kopf (Cover siehe unten). Die Tags
    werden pro Playlist einmal gelesen (beim ersten Öffnen „Please wait“, Dauer im
    `health.log`) und neben dem Index in `playlist_index/<hash>.tag` zwischengespeichert,
    gültig für Größe und Zeit der Playlist-Datei. Der Index selbst enthält weiter nur
    Datenbank-Songs. Der Lautsprecher folgt solchen Songs über ihren Pfad, auch von einem
    zum nächsten. Abspielen, Song-Menü und Entfernen getestet; die Dateiansicht bleibt der
    Rückfall, wenn der Index nicht in Dateireihenfolge ist. Auch die Zeile in Playlists
    zählt ihre Länge mit, sobald der Cache existiert (`0da0c46746`, Gesamtlänge im Kopf der
    `.tag`-Datei). Vor dem ersten Öffnen einer Playlist zeigt die Zeile nur die Länge der
    Datenbank-Songs.
  - Titel „Unsynced“ nach dem Zurückkehren aus einer Playlist behoben
    (`catalog_opens_mine()` hielt ohne iTunes jede Playlist für eine aus Unsynced).
    ![Eigene Ansicht](docs/ipod6g-screenshots/27-playlist-tracks-in-own-view.png)
  - Lautstärke (`7f12fda7d8`): Die Festpunkte des Lautstärkebalkens alle 5 % waren die des
    WM8758 (Video, −90…0 dB), die Stufen dazwischen von der Kurve des CS42L55 (−60…+12 dB).
    Beim Hochdrehen sackte die Lautstärke an jedem Festpunkt um bis zu 18 dB ab. Eigene
    Tabelle für den CS42L55, jetzt monoton. Ob die gefühlte Verzögerung damit auch weg ist,
    steht am Gerät noch aus.
  - Pop-ups (`ed70a11847`, `HAVE_RW_SPLASH_PLAQUE`): Classic und Modern zeigen Meldungen auf
    einer dunklen, abgerundeten Plakette statt im weißen Kasten.
    ![Plakette](docs/ipod6g-screenshots/25-splash-plaque.png)
  - Installiert als `56909d4329` (2026-12-04, mit OK): `config.cfg` und `health.log` vorher
    gesichert (`device-logs-2026-12-04/before-ee2990e8b2/`), Zip über `.rockbox` entpackt,
    alle 750 Dateien per SHA-1 geprüft, ausgeworfen.
- Cover für Playlist-Songs außerhalb der Bibliothek (2026-12-04, `6b04826675`,
  `506ba7fc14`, `HAVE_RW_PLAYLIST_FILE_COVERS`). Am Gerät zeigten diese Songs nur die
  Noten-Kachel: Listen-Cover entstehen sonst nur beim Library-Update, im Cover-Flow-Plugin,
  für Alben der Datenbank.
  - Das eingebettete JPEG eines Songs wird auf dem iPod mit dem JPEG-Decoder des Kerns
    dekodiert (`apps/recorder/jpeg_load.c`, sonst weder auf Video noch Classic gebaut; nur
    für `ipod6g` zugeschaltet, ohne globales `HAVE_JPEG`, damit Plugin-API, Album-Art-Puffer
    und Menü-Cover unverändert bleiben).
  - Ein Cover pro Album (`itunesdb_album_key()`, ohne Album-Tag der Pfad des Songs). Ein
    Song ohne eigenes Bild bekommt das Cover seines Albums, wenn ein anderer Song es hat.
  - Gemeinsamer Cache für alle Playlists: `playlist_index/covers.pix` (60 × 60 px je Album,
    so groß wie das Kopf-Cover) und `covers.key` (Album → Slot). Eine Playlist, die Crate
    neu schreibt, behält ihre Cover.
  - Gemacht wird im Leerlauf der Liste, ein Album pro Ruhephase: zuerst die Collage im
    Kopf, dann die sichtbaren Zeilen, dann der Rest. Der Decoder gibt pro MCU-Zeile die CPU
    ab (`yield()`), die Wiedergabe läuft weiter. Stack laut `-fstack-usage` im ungünstigsten
    Pfad ca. 2–3 KB (`fix_huff_tbl` 1,3 KB). Dauer im `health.log`: „covers outside the
    library made in … ms (the most … ms)“.
  - Zeilen zeigen das Cover mit 36 px, der Kopf eine Collage aus bis zu vier Alben, die
    Kachel in Playlists dieselbe Collage. Deren Slots stehen im Kopf der `.tag`-Datei
    (Version 4); vor dem ersten Öffnen einer Playlist bleibt die Kachel die Noten-Kachel.
  - PNG und progressives JPEG kann der Decoder nicht: „?“ wie bei Bibliotheks-Covern, im
    Cache vermerkt. Eine Datei, die gerade nicht lesbar war, wird beim nächsten Öffnen erneut
    versucht.
  - Getestet im Simulator: JPEG, Album ohne eigenes Bild, PNG, progressiv, Collagen mit 2, 3
    und 4 Covern in Kopf und Kachel, Kachel nach Neustart. `ipodvideo` byte-identisch.
  - Noch offen: Now Playing und das Menü-Cover zeigen für diese Songs weiter die
    Noten-Kachel (sie finden Cover über die Datenbank).
  - Installiert als `7a85e5cfa1` (2026-12-04, mit OK), Ablauf wie zuvor, Backup in
    `device-logs-2026-12-04/before-6b04826675/`, 750 Dateien per SHA-1 geprüft.
  - Bildformate in `/Playlist-Tracks` am Gerät (erstes eingebettetes Bild, 1269 FLAC):
    777 Baseline-JPEG, 277 progressives JPEG, 23 PNG, 190 ohne Bild, 2 sonstige. Rund ein
    Viertel zeigt also „?“, sofern kein anderer Song des Albums ein Baseline-Cover hat.
  - Tags lesen am Gerät (vorige Version, `health.log`): 133 Songs in 830 ms, 88 in 610 ms,
    also etwa 6–7 ms pro Song.
  - Fehler am Gerät (behoben in `d137b03615`, installiert, Backup in
    `device-logs-2026-12-04/before-d137b03615/`): Cover wurden bei jedem Öffnen neu gemacht,
    die Kachel zeigte viermal dasselbe Cover. Ursache: Rockbox' `lseek()` lehnt Positionen
    hinter dem Dateiende ab (`firmware/common/file.c`), das Host-Dateisystem des Simulators
    nicht. Der erste Eintrag einer neuen `covers.key` wurde vor dem Kopf geschrieben und
    scheiterte, die Datei blieb leer (am Gerät 0 Byte, `covers.pix` genau ein Slot) und jedes
    Cover landete in Slot 0. Jetzt Kopf zuerst, Einträge nur am Dateiende; gespeicherte Cover
    werden erst beim Zeichnen ihrer Zeile gelesen. Lehre: Im Simulator nie auf `lseek` hinter
    das Ende verlassen.
  - Gemessen am Gerät (vor dem Fix): 23 Cover in 4750 ms, also rund 200 ms pro Cover, das
    längste 1580 ms. Die Oberfläche steht während eines Covers, daher nur im Leerlauf und
    einmal pro Album.
  - Cover beim „Updating Library“ (`0c0a03930e`), wie bei RockWheels eigenen Playlists: nach den
    Playlist-Indizes ein Schritt „playlist covers“ (`lp_covers_all()`), der für jede Playlist
    mit Songs außerhalb der Bibliothek Tags liest und fehlende Cover macht, mit „x of y
    albums“. Erst gezählt, dann gemacht. Eine Playlist, deren Cover alle gemacht sind, trägt
    im Kopf ihrer `.tag`-Datei die Id des Cover-Caches (`covers.key`) und wird bei späteren
    Starts und nach USB übersprungen, ohne geladen zu werden. Die Playlist-Ansicht macht
    weiterhin, was dann noch fehlt. Im Simulator: erster Start macht alle Cover, Kachel vor
    dem ersten Öffnen da, zweiter Start ohne Arbeit.
  - Installiert als `13ae7e482e` (2026-12-04, mit OK), Backup in
    `device-logs-2026-12-04/before-0c0a03930e/`, 750 Dateien per SHA-1 geprüft. Messung der
    Version davor (Cover beim Öffnen, Cache funktionierte): 197 Cover in 49,8 s, also etwa
    250 ms pro Cover, das längste 3,3 s; 280 Songs Tags in 1,6 s.
    ![Cover](docs/ipod6g-screenshots/28-playlist-track-covers.png)
    ![Collagen](docs/ipod6g-screenshots/29-playlist-track-collages.png)
  - Hinweis: RockWheel entfernt beim Indizieren Zeilen aus Playlists, deren Datei fehlt
    (`clean_playlist()`), am Gerät betrifft das `Electronic.m3u8` (`/<HDD0>/…`) und
    `OnTheGo.m3u8` (Drake, „Feel No Ways“).


## Performance-Durchgang (2026-12-08)

Auftrag: die ganze Firmware nach Performance-Gewinnen durchsuchen, Schwerpunkt Start und
Dateiscan; dazu prüfen, was in `upstream` (RockWheel) und Rockbox-Mainline Neues kam.
Nichts auf das Gerät geschrieben, nichts gepusht.

### Ausgangslage (Gerät, `device-logs-2026-12-04`)

- Erster Aufbau: Scan 34,3 s für 4075 Songs; Schritt „covers“ 165 s, davon 4088
  Bild-Summen in 26,9 s (nur 332 verschiedene Bilder, 3740 bekannt) und 332 Decodes in
  66,7 s. Rund 71 s des Schritts sind in keiner Messung enthalten.
- FAT-Neuzählung 3,04 s, nur beim ersten Start einer neuen Firmware.
- Bei jedem Start: „library check: no fingerprint (a path too long)“, die Prüfung der
  Bibliothek lief also immer ganz.
- Nach USB: „files the dircache had no room for“.
- 22 % der Cover in `/Playlist-Tracks` sind progressive JPEGs und wurden bisher nie
  gezeigt.

### Umgesetzt (Branch `ipod6g`, je ein Commit)

- Aus Rockbox-Mainline (`cherry-pick -x`, konfliktfrei):
  - s5l87xx: Race beim Clock-Gating.
  - ipod6g-ATA: 2 s Timeout für Start und Ende einer Übertragung.
  - libffmpegFLAC: ARM-Rice-Decoder für große Parameter.
  - Progressive JPEGs (4 Commits, ein additiver Konflikt mit RockWheels
    Kurz-Daten-Prüfung von Hand gelöst): Dekodierung mit 1/8, 1/4 oder 1/2 der
    Größe, Puffer nach RAM bemessen (64 MB: bis 1600 px mit 1/4).
- `tools/ovl_offset.pl` nutzt das `nm` der Cross-Toolchain (Anacondas `nm` lieferte
  leere Overlay-Offsets, siehe CLAUDE.md).
- `HAVE_RW_BOOT_TIMES`: Eine Zeile in `health.log` mit den Zeitpunkten des Starts
  („boot: menu at X ms; mount … settings … dircache wait … database wait … free count …
  library … menu …“ plus Größe und Bauzeit des Dircache). Im Simulator: „menu at 1770 ms“
  ohne Updating Library, 7430 ms mit.
- Fingerprint der Bibliotheksprüfung: Dateien mit zu langem Pfad außerhalb von Finders
  Ordner gehen mit Tiefe, Name, Größe und Zeit ein statt die Prüfung abzubrechen. Im
  Simulator mit einem 293-Byte-Pfad: „library check skipped: unchanged“.
- Dircache: Der Zähler „Dateien ohne Platz“ für Fingerprint und Tabellen-Zweifel zählt nur
  seit dem letzten vollständigen Aufbau (`full_since_build`); der Puffer beim transparenten
  Neuaufbau bekommt 25 % Reserve (mindestens 128 KB, höchstens 1 MB).
- `HAVE_RW_ATA_FLASH_KEEPS_POWER` (nur `ipod6g`): Bei Flash-Speicher bleibt die Karte
  versorgt, solange das Display leuchtet (Cache wird trotzdem geschrieben). Das spart bei
  jedem Zugriff nach einer Pause die rund 330 ms für das Hochfahren. Die Hintergrundbeleuchtung
  weckt den Speicher vorab (`Q_STORAGE_WAKE_AHEAD`). Ausschalten und USB unverändert.
- Night Shift: `copy_tinted()` rechnet über eine Tabelle mit 2048 Einträgen, die bei
  jedem Farbwechsel neu gebaut wird, statt pro Pixel zu multiplizieren. Vorher etwa 4 ms
  pro ganzem Bild bei 216 MHz und 17 ms bei 54 MHz. Für alle 65536 Pixel und mehrere
  Farbtöne gleich geprüft.
- `HAVE_RW_COVER_QUICK_SUMS` (nur `ipod6g`): Beim Updating Library übernimmt ein Song die
  Summen eines der letzten 8 summierten Bilder seines Albums, wenn Größe und Quick-Key
  (erste und letzte 4 KB) übereinstimmen, statt das Bild ganz zu lesen. Im Simulator 79
  von 106 Summen übernommen, Ergebnis gleich (gleich viele bekannt und dekodiert). Am
  Gerät sollte das den Großteil der 26,9 s sparen.
- Songs, die eine ältere Firmware als „progressives JPEG“ vermerkt hat, werden einmal neu
  dekodiert. Lehnt der Decoder eines dennoch ab, merkt sich der Eintrag das (Flag
  `SONG_PROG_TRIED`) und es wird nicht wieder versucht. Im Simulator: alter Zustand mit
  10 Alben ohne Cover, nach dem nächsten Updating Library 5 (die ohne Bild), danach keine
  weiteren Versuche.

### Bewusst nicht umgesetzt

- FLAC „JPEG-Frontcover bevorzugen“ (Mainline `cb36cae2bc`): RockWheel bevorzugt JPEG vor
  PNG schon. Neu wäre nur Frontcover vor anderen Bildtypen. Wählt ein Song so ein anderes
  Bild, passt sein gespeicherter Prüfwert (`covers_file_check`) nicht mehr. Er zeigte kein
  Cover, bis sich die Datei ändert, weil `itunesdb_song_known()` nur die Dateizeit
  vergleicht. Ein Einbau bräuchte einen einmaligen Neu-Lesevorgang aller Songs mit Bild.
- FAT-Bounce-Buffer (Mainline `f6e8606c6f`): Er wäre konfliktfrei, trifft aber RockWheels
  stark umgebautes `fat.c`. Nachtrag 2026-12-14: Der Mutex-Teil ist auf `review-fixes`
  übernommen (F-02), der Rest weiterhin nicht.
- „Album-Art-Handles höchstens halber Puffer“ (Mainline `1ed9b7d145`, gehört zur
  größeren `JPEG_DECODE_OVERHEAD`, jetzt bis 480 KB): Er kollidiert mit RockWheels
  `ipod_art`-Zweig in `bufopen()`. Der Zweig mit dem Zuschlag wird nie benutzt, weil
  Playback nur fertige iPod-Cover öffnet und dafür keinen Zuschlag addiert. Die übrigen
  Nutzer des Decoders (Cover Flow, Playlist-Cover in `library_playlists.c`) geben ihm einen
  festen Puffer. Die Skalenwahl hält sich daran: Passen die Koeffizienten nicht, nimmt sie
  1/8, sonst Fehler -13 wie zuvor.
- LCD-Doppelpuffer (Mainline `9ff11fe357`): Er ist nur für den Nano 4G committet. Erst den
  Nutzen am Gerät messen.
- Upstream RockWheel: Seit v2.2.1 gibt es keine neuen Commits. Offen ist nur PR #33 „Shuffle:
  Albums in Order“, ein Feature.

### Empfehlungen

- Crate sollte `.rockbox/covers_inbox.dat` schreiben (Format RWCI, `apps/covers_table.h`).
  Dann nimmt der iPod fertige Cover vom Computer und dekodiert nichts.
- Die FAT-Neuzählung (3 s) fällt nur beim ersten Start einer neuen Firmware an, also nur
  beim Entwickeln.
- CE-ATA-Pfad: `sleep(HZ)` unter dem ATA-Mutex. Der Nutzer hat PATA (iFlash), daher nicht
  angefasst.
- Die Angabe „80 MHz“ in der Cover-Flow-Zeile des Logs ist nur kosmetisch.
- Die rund 71 s des Cover-Schritts, die keine Messung erklärt, am Gerät mit der neuen
  Boot-Zeile und den Cover-Zeilen eingrenzen.

### Installation

Installiert als `063daeaacb` (2026-12-09, mit OK). Ganzer `.rockbox`-Ordner vorher gesichert
(`device-logs-2026-12-09/before-063daeaacb/`, 849 Dateien, per SHA-1 geprüft). Zip über
`.rockbox` entpackt; `config.cfg`, Datenbank und Cover bleiben erhalten. Alle 750
Dateien per SHA-1 geprüft, 781 `._*`-Dateien entfernt, ausgeworfen. Branch nach `origin`
gepusht.

### Erstes Log am Gerät (2026-12-09) und Nachbesserungen

`device-logs-2026-12-09/health-after-063daeaacb.log`, erster Start nach einem Sync mit
Crate:

- Cover-Summen: 63 von 67 übernommen. Cover-Schritt 3,1 s für 136 geänderte Songs.
- „a path too long“ weg, dafür „library check: no fingerprint (a folder not cached
  whole), 740 ms“. Der Fingerprint läuft auch über `.rockbox` (`FP_DATABASE`). Die
  Meldung nennt jetzt Ordner und Grund (`9932465e8b`); den Auslöser beheben, sobald ein
  Log ihn zeigt.
- Die Startzeile fehlte: Der Notizpuffer (2 KB) war voll („5 more lines found no room“).
  Jetzt 8 KB, wo `HAVE_RW_BOOT_TIMES` gesetzt ist (`a41af29b26`).
- Progressive Cover: In der Bibliothek war kein Song so vermerkt. Fast alle liegen in
  `/Playlist-Tracks` (277 von 1269), deren Cover-Cache (`covers.key`) sie dauerhaft als
  abgelehnt führte. `covers.key` Version 5 mit Flag `COVER_ENTRY_PROG`; Version 4 wird
  weiter gelesen, beim nächsten Updating Library mit neuer ID hochgestuft, und abgelehnte
  Alben werden einmal neu gemacht (`2b8fea67e5`). Im Simulator mit progressivem Bild in
  den Playlist-Songs: beide Alben gemacht, beim nächsten Lauf kein weiterer Versuch.
- Playlists 28,6 s pro Updating Library: Crate schreibt bei jedem Sync alle 17 Dateien in
  `/Playlists` neu (alle 2026-12-08 22:52). Damit ist ihr Tag-Cache (geprüft über
  Dateigröße und -zeit) ungültig, und die Tags von rund 1230 Songs werden neu gelesen,
  im Zählschritt ohne Boost mit 19 ms statt 6 ms pro Song. Zählschritt jetzt geboostet
  (`3459d56da7`), erwartet etwa 9 s. **Empfehlung für Crate:** Playlists nur schreiben,
  wenn sich der Inhalt geändert hat.

Installiert als `06676131e5` (2026-12-09, mit OK), Backup des ganzen `.rockbox` in
`device-logs-2026-12-09/before-06676131e5/` (847 Dateien, SHA-1 geprüft), 750 Dateien
per SHA-1 geprüft, 781 `._*`-Dateien entfernt, ausgeworfen, gepusht.

- Ausschalten dauerte etwa 20 s (Nutzer, 2026-12-09): `shutdown_hw()` setzt den
  Schlaf-Timer auf 1 s und wartet, bis die Karte aus ist. `HAVE_RW_ATA_FLASH_KEEPS_POWER`
  hielt sie bei leuchtendem Display versorgt, bis der Notfall-Timeout von 20 s hart
  abschaltete (ohne Standby der Karte). Ein Schlaf-Timer unter dem Minimum der
  Einstellung (3 s), also der des Ausschaltens, hebt das Versorgt-Halten jetzt auf.

- Log nach `06676131e5` (2026-12-09): Startzeile da, normaler Start 3,9 s bis zum Menü
  (Dircache 13264 Einträge, 680 KB, 1,3 s; Bibliothek 1,5 s). 230 früher abgelehnte
  Playlist-Cover in 37,4 s gemacht. Fingerprint scheiterte weiter an
  `/<HDD0>/iPod_Control/Music: not found`: Eine Dircache-Suche sagt „gibt es sicher nicht“
  nur vom letzten Teil eines Pfads, hier fehlt schon `iPod_Control`. Jetzt prüft
  `dircache_tree_start()` die Ordner darüber, und sonst fragt der Check die Karte. Der
  Simulator zeigte den Fehler nicht (seine Opens gehen ans Mac-Dateisystem).

Installiert als `a1d5e22f8b` (2026-12-09, mit OK; Ausschalt- und Fingerprint-Fix),
Backup des ganzen `.rockbox` in `device-logs-2026-12-09/before-a1d5e22f8b/` (849 Dateien,
SHA-1 geprüft), 750 Dateien per SHA-1 geprüft, 781 `._*`-Dateien entfernt, ausgeworfen,
gepusht.

Ergebnis am Gerät (2026-12-09): Ausschalten wieder schnell (Nutzer). Fingerprint beim
ersten Start gespeichert (5885 Dateien), beim zweiten „library check skipped: unchanged“
in 190 ms; Bibliotheksschritt beim Start 390 ms statt 1490 ms, Menü nach 2,8 s statt
3,9 s (Rest: Dircache-Warten 650, Mount 490, Theme 330, Datenbank 310 + 300 ms).

### Am Gerät zu prüfen

- `health.log`: Boot-Zeile vorhanden und plausibel; „library check skipped: unchanged“
  statt „no fingerprint (a path too long)“.
- Bei hellem Display keine Verzögerung beim ersten Zugriff nach einer Pause. Nach
  Displayende schläft die Karte wie bisher. Akkulaufzeit beobachten.
- Erstes Updating Library nach dem Update: Progressive Cover erscheinen. Pro Bild die
  Decode-Zeit ansehen (Zeile „the most … ms“); auf dem Mac ist das nicht messbar.
- Night Shift sieht unverändert aus.
- Playback: Skips, Gapless und Album-Wechsel ohne Stille; die Zeile „memory:“ in
  `health.log` wie zuvor.

### Folgen für `ipodvideo`

Der progressive Decoder und der einmalige Neuversuch sind gemeinsamer Code (wie in
Mainline, ohne `HAVE_RW_`-Guard). Der Build bleibt heil, ist aber erstmals nicht mehr
byte-identisch: Auf einem Video würde das nächste Updating Library alle bisher abgelehnten
progressiven Cover dekodieren, auf der deutlich langsameren CPU. Alles andere aus diesem
Durchgang ist `ipod6g`-only oder verhaltensneutral.

### Tests

`ipod6g`, `ipodvideo` und Simulator bauen ohne Fehler. `make -k -C tests check`: covers
148383, wheel 3,1 Mio., codecs 61, iap, iap2, hang, orders, file_write, skin_ratio, noise,
panic_record, usblog, usbfallback alle grün. Rot nur die vier bekannten Ziele (siehe
„Bekannte Probleme“).

## Review und Review-Fixes (2026-12-14, Branch `review-fixes`)

Multi-Agent-Review des `ipod6g`-Builds: Bericht, Befunde und Verifikationen in `review/`
(`review/REPORT.md`, `review/findings.md`, `review/verify/`). Umgesetzt sind die Gruppen 1
bis 3 aus `REPORT.md` ohne PERF-07 und PERF-08, je ein Commit pro Fix auf `review-fixes`
(von `ipod6g` abgezweigt). Upstream-Commits mit `cherry-pick -x`, von Hand angepasste mit
Vermerk im Commit.

### Umgesetzt

| Befund | Commit(s) | Was | `ipodvideo` |
|---|---|---|---|
| F-08 | `68116be4ce` | Dircache `alloc_name()` bleibt in den Namen (Mainline `cb8d42cf9c`) | gleicher Fix |
| F-02 | `8ff5eb53b8` | FAT-Bounce-Buffer unter Mutex je Transfer (Mutex-Teil von `f6e8606c6f`) | nicht kompiliert |
| F-01 | `bdd0f3c9b1`, `f7bd58d7d1` | Kein Abschalten der Karte vor fertigem Cache-Flush (Handport `94313491ab`). Verweigert die Karte FLUSH (ERR/DF), gilt das wie beim Video als erledigt (Notiz in `health.log`); nur eine ausbleibende Antwort ist ein Fehler: bis zu 3 Versuche im Abstand von 1 s, ohne die Leerlaufzeit zu verlängern, dann Standby wie bisher; SYNCHRONIZE CACHE und Auswerfen (`HAVE_RW_USB_EJECT_CHECKS_FLUSH`) melden dann FAIL | `usb_storage.o` unverändert |
| F-07 | `b0e70af465`, `c6d1538c2a`, `359369e42b` | USB Bulk-Only-Reset auf DesignWare (`81703b36b2`, Treiberteil von `3cdb800efe`, `USB_HAS_RESET_ENDPOINT`) | `usb_storage.o` unverändert |
| F-04, F-05 | `d75a5f1940`, `c56d573b75` | Akku wird bei hellem Display gemessen; Abschalten bei leerem Akku beendet Keep-Power | nicht kompiliert |
| F-06, F-24 | `061bbedcdc`, `f2ff813687` | Night-Mode-Bereiche bis +12 dB (CS42L55); „Aus“ ist der oberste Tabellenwert | Objekt bzw. Verhalten gleich |
| F-14 | `80fce8f822` | Cover-Flow-„decode light“ (EQ aus) nur noch auf PP-iPods (`HAVE_RW_DECODE_LIGHT_FOR_UI`) | unverändert |
| F-10 | `430eb9294b`, `cfec08af76` | FLAC-Seek ans Ende ohne Rücksprung (`3b1f381c75` plus Back-off) | gleicher Fix |
| F-09, F-15, F-16, F-17 | `7016a28d52`, `51d5b914a6`, `95ae1547d8`, `37caef5adf` | Upstream-Picks `e9d0a21605`, `0137ea5889`, `cc41dd21c1`, `437737913f` | F-09, F-16 gleicher Fix |
| F-11 | `c9b483aa92` | LCD-Abschaltung prüft den Zustand unter Mutex (`bae8e18e1a`) | nicht kompiliert |
| PERF-03 | `150189b743` | LCD-DMA-Warten schläft auf einer Semaphore (Callback), Polling als Rückfall | nicht kompiliert |
| PERF-01 | `ed20e67278` | Vorbis-Kommentare blockweise statt byteweise gelesen: 1309 → 95 `read()` pro FLAC | gleicher Code |
| (neu) | `a3504d9e90` | Letzter Vorbis-Wert mit genau 260 Bytes bricht das Lesen nicht mehr ab | gleicher Fix |
| F-12 | `36fd016486`, `606702473d`, `23b49156c3` | id3 beim Laden gepinnt, nach `id3_mutex` gesucht (Handmerge `effd6cedf6`, `ec31d1cf1a`), Skip-Ziel nach dem Playlist-Peek | gleicher Fix |
| PERF-05 | `a3a8b4f813` | ARMv5E-LPC-Kern (`FLAC_LPC32_NARROW_ASM`) | unverändert (ARMv4) |
| PERF-06 | `9d15d46858` | FLAC-Rice/Decorrelator/`decode_subframe_fixed` und DSP-Filter/Dither ins IRAM (S5L87xx) | unverändert |
| F-26, F-28 | `0c314c5028`, `3ad473a167` | Absturzschutz beim Cover-Dekodieren: Bild nach 2 Abstürzen für alle Songs aufgegeben (Prüfsummen, sofort gespeichert); Playlist-Cover mit Marker `playlist_index/covers.mak` | F-26 gleicher Fix |
| F-03 | `d39ec39bf3`, `1476007151`, `b45e18a3e3` | Datenbank-Commit: erst löschen, dann umbenennen; Journal mit Commit-ID und Größen; nach einem Abbruch mit verlorener Datei Datenbank verwerfen und neu bauen. Ein einzelner Lese-/Schreibfehler beim Tausch verwirft nichts: vor dem ersten Schritt bleibt die alte Datenbank, sonst bleibt das Journal und der nächste Commit oder Start beendet den Tausch; bis dahin ist die Datenbank aus (`swap_pending`) | gleicher Fix |
| F-25, F-27 | `b8f49fad5d`, `0c22e6bf5d`, `5d21d75be7` | JPEG: AC-Scan nur mit einer Komponente; zweiter SOF nach progressivem Scan abgelehnt; neuer Test `check-jpeg` | gleicher Fix |
| PERF-04 | `12cf9d4bba`, `b154739de4`, `3969e834da` | Messzeilen in `health.log` (`HAVE_RW_COVER_DECODE_TIMES`), Yield höchstens alle 4 ms (`HAVE_RW_IMAGE_YIELD_GAP`), Decoder und Skalierer mit `-O2` | unverändert |
| (neu) | `0ee2d07120` | Liste: Viewport-Kopie nicht nach Blockende aktiv lassen (ASan im Simulator) | gleicher Fix |
| (neu) | `c1e3062986` | JPEG: kein DC-Tabellenzeiger aus einem abgelehnten Scan-Header (Fuzzing) | keine Verhaltensänderung |

Nicht umgesetzt: PERF-07, PERF-08 (Entscheidung des Nutzers), `cd0fa0a571`, `d218fa335e`
(optional), F-29 (nur ein Hinweis, nicht verifiziert). Bewusst nicht gepickt:
`11c4f68656`, `1c1bd84975`, `1f9487aa15` (siehe `review/upstream-fixes.md`).

### Tests

- Jeder Commit einzeln gebaut: `ipod6g` und `ipodvideo` ohne Fehler und ohne Warnung.
- `make -k -C tests check`: rot nur die vier bekannten Ziele; neu `check-jpeg`
  (52 Prüfungen und zwei Fuzz-Dateien).
- `tools/fstest`: neue Szenarien `db-swap`, `db-swap-boot`, `db-swap-old` (Abbruch an jedem
  Schreibvorgang), auf 6g/512 mit 4096-BPB und Standardgeometrie sauber.
- ASan/UBSan-Simulator auf `review-fixes` mit der Testbibliothek aus defekten Dateien
  (10057 Dateien): erster Start mit Updating Library, Menüs, Cover Flow, Songs-Liste,
  Abspielen mit vielen Skips. Gemeldet nur die zwei bekannten harmlosen Stellen
  (`jpeg_load.c` HUFF_EXTEND-Shift, `tagcache.c` `fix_ramcache`); ein dabei gefundener alter
  Fehler in `list.c` ist behoben. Zuletzt auf `1476007151` wiederholt, gleiches Ergebnis. Skripte und
  Aufruf: `review/repro/sim/` (`run.sh <build> <skript> <name>`, die Testbibliothek in
  `simdisk/Music`, Erzeugung beschrieben in `review/static-dynamic.md`).
- Fuzzing auf `review-fixes`: Metadaten 12,4 Mio. und Lyrics 19,7 Mio. Läufe ohne Befund;
  JPEG fand zwei Fälle, beide behoben (`c1e3062986`), danach erneut gefuzzt.
- Unabhängiger Review über `ipod6g..review-fixes` (`review/phase4-review.md`): zwei mittlere
  und zwei kleine Probleme in F-01 und F-03 gefunden, mit `f7bd58d7d1`, `1476007151` und
  `b45e18a3e3` behoben und erneut geprüft. Zu `f7bd58d7d1`: Die Schätzung „14-17 s“ für das
  Ausschalten bei einer nie antwortenden Karte in der Commit-Message ist zu niedrig; im
  schlimmsten Fall greift wie bisher das erzwungene Abschalten nach 20 s.
- `tools/fstest`: zusätzlich `db-swap-undo` und `db-fail`/`db-fail-again` (eingebaute
  Lösch-/Umbenennungsfehler): alte Datenbank 1, neue 24, verworfen oder gemischt 0.
- Je Fix eigene Repros der Agents (Host-Harnesses, Simulator mit eingebautem Absturz,
  ARM-Emulation für PERF-05/06), siehe `review/repro/` und die Commit-Messages.

### Folgen für `ipodvideo`

Verglichen mit dem Build von `ipod6g` (`4eb74aa285`): 1772 Objekte identisch, 17 anders.
Anders sind nur die gemeinsamen Fixes (F-08 Dircache, F-09 Playlist, F-10 FLAC-Seek,
F-12 Playback, F-16 Debug-Menü, F-24 Night Mode bei gleichem Verhalten, F-25/F-27 und der
DC-Tabellen-Fix im JPEG-Decoder, F-26 Cover-Schutz, F-03 Datenbank-Commit, PERF-01 und der
260-Byte-Fix in `vorbis.c`, der `list.c`-Fix) sowie Version-String und Build-Datum
(`version.o`, `panic.o`, Quake). `usb_storage.o` ist wieder identisch. Dazu kommen die schon
früher genannten Punkte: die Dircache-Reserve, der Fingerprint und der Backport der
FLAC-Rice-Dekodierung.

### Am Gerät zu prüfen (neue Firmware von `review-fixes`)

1. **Zuerst Speicher:** normales Auswerfen nach dem Kopieren, Karte schläft nach
   Displayende, Ausschalten in wenigen Sekunden. Schlägt eines fehl, zuerst die neue
   ERR/DF-Prüfung nach FLUSH CACHE (F-01) verdächtigen.
2. 1-2 GB mit Crate kopieren, `sync`, auswerfen, SHA-1 vergleichen; Ausschalten direkt nach
   großem Kopieren (Display an und aus).
3. Cover Flow mit „Display FPS“: Bildrate wie bisher (etwa 42/21). Fällt sie auf etwa 10,
   kommt der DMA-Callback nicht (PERF-03 zurücknehmen). Dazu Hold/Wake, LCD-Schlaf,
   Panic-Bild, USB-Bild.
4. `health.log`: neue „covers: … at … MHz, markers, rows, scaler, other threads … yields“-
   Zeilen (PERF-04). Mit dem Stand vor `b154739de4` vergleichen, ob 4-ms-Yields und `-O2`
   die Zeit senken.
5. `test_codec` Speed-Test mit FLAC (mit/ohne `FLAC_NO_LPC32_NARROW_ASM`) und mit DSP/EQ:
   bringt PERF-06 nichts, `9d15d46858` zurücknehmen.
6. Akku: Warnung bei leerem Akku mit dauerhaft hellem Display (F-04); Abschalten bei leerem
   Akku in etwa 1 s statt 20 s (F-05).
7. Nach einem Updating Library: keine `database_journal.tcd` und keine `*.new` in
   `.rockbox`, kein „lost to a cut“ in `health.log` (F-03). Steht dort „ata: FLUSH CACHE
   refused“, verweigert die iFlash-Karte FLUSH; das Verhalten bleibt normal (F-01).
8. Night Mode: alte Grenzen über +6 dB bleiben (F-06). Wer schon „night volume: 11“
   gespeichert hat (F-24), stellt den Wert einmal neu ein.
9. Playback: schnelle Skips, Spulen, Gapless, Abtastratenwechsel (F-12, F-15); FLAC ans Ende
   spulen (F-10); eingebettetes FLAC-Cover, Lyrics, Cuesheet (PERF-01).

### Installation (2026-12-14)

Installiert als `db722e8279` (Branch `review-fixes`, mit OK). Vorher den ganzen `.rockbox`-
Ordner gesichert (`device-logs-2026-12-14/before-db722e8279/`, 850 Dateien, per SHA-1
geprüft; vorher lief `a1d5e22f8b`). Zip über `.rockbox` entpackt, alle 750 Dateien per SHA-1
geprüft; `config.cfg`, Datenbank, Cover und `health.log` unverändert. 5028 `._*`-Dateien
von macOS auf dem Volume entfernt, ausgeworfen. Die Prüfungen am Gerät stehen oben unter
„Am Gerät zu prüfen (neue Firmware von `review-fixes`)“.

## Cover Flow: ruhigeres Auslaufen (2026-12-14, Branch `cf-smooth`)

Beim langsamen Auslaufen zitterten die seitlichen Cover. Zwei Ursachen, zwei Commits, jeder
hinter eigenem Makro in `ipod6g.h` (einzeln abschaltbar):

| Commit | Makro | Änderung |
|---|---|---|
| `b2e8890d87` | `HAVE_RW_PF_SIDE_MIP` | Jedes Cover bekommt beim Laden eine halb so breite, gemittelte Kopie. Spalten, in denen das gedrehte Cover mehr als 1,5 Cover-Spalten pro Bildschirmspalte zusammendrückt, nehmen die Kopie (Entscheidung pro Spalte, das Cover in der Mitte bleibt scharf). |
| `fc3a17aea5` | `HAVE_RW_PF_SIDE_EDGE_AA` | Linke und rechte Kante jedes Covers auf 1/256 Spalte genau: die Randspalte wird nach dem Zeichnen mit dem Cover dahinter gemischt (nicht mit dem Hintergrund, das gäbe Trennlinien). |

Messung im Simulator (`review/repro/cf-smooth/`: Frame-Dump-Patch, Skripte, `analyze.py`):
64 Frames eines langsamen Schritts in 1/170-Cover-Schritten, Summe der zweiten zeitlichen
Differenz (Zittern, nicht Bewegung) je Frame:

| | links | rechts (mit Streifen-Covern) |
|---|---|---|
| vorher | 219 | 428 |
| A | 202 | 164 |
| B | 180 | 412 |
| A+B | 162 | 135 |

- Stillstand: das mittlere Cover ist bitgleich wie vorher; B ändert dann nur die 4
  Außenkanten-Spalten, A die Seitencover (weicher).
- Speicher: im Simulator (1,75 MB Puffer) bleiben 29 statt 42 Cover im Cache (sichtbar
  sind 11).
- `ipodvideo`: `pictureflow.o` hat denselben Code wie vorher.

Am Gerät zu prüfen: Zittern beim Auslaufen, „Display FPS“ (bisher etwa 42/21), schnelles
kinetisches Scrollen (keine leeren Cover). Zurücknehmen: Makro in `ipod6g.h` auskommentieren.

Installiert als `bd7ee256a7` (Branch `cf-smooth`, 2026-12-14). Vorher `.rockbox` gesichert
(`device-logs-2026-12-14/before-bd7ee256a7/`, 852 Dateien per SHA-1 geprüft; darauf lief
`db722e8279`). Alle 750 Dateien der Zip per SHA-1 geprüft; `config.cfg`, Datenbank, Cover
und `health.log` unverändert. 768 `._*`-Dateien entfernt, ausgeworfen.

Am Gerät geprüft (2026-12-15): sieht gut aus, nach `review-fixes` übernommen.
