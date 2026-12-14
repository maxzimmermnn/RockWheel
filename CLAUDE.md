# CLAUDE.md: RockWheel auf iPod Classic 7G (`ipod6g`)

Dem Nutzer auf **Deutsch** antworten. Code, Kommentare und Commit-Messages auf **Englisch**.
Den laufenden Stand führt `PORTING.md`. Beide Dateien aktuell halten.

## Projektziel

RockWheel (GPL-2.0, https://github.com/ssarkisy/RockWheel) ist ein Rockbox-Fork für den
iPod Video 5G/5.5G (`ipodvideo`). Dieser Fork portiert ihn auf den iPod Classic 7G
(Rockbox-Target `ipod6g`).

Prioritäten, in dieser Reihenfolge:
1. Cover Flow inklusive kinetischem Scrollen, aus eingebettetem Artwork bzw. Cover-Dateien
   im Album-Ordner.
2. Komplettes RockWheel-Theme und komplette Oberfläche (Menüs, Now Playing mit Farben aus
   dem Cover, Album-Header, Fonts, Icons).
3. So viele weitere Features wie möglich: synchronisierte Lyrics (eingebettet und `.lrc`),
   EQ-Presets, Datenbank im RAM mit Hash-Tabellen, vorberechnete Cover und Farben beim
   Library-Update, journaled Library-Updates, Write-Behind beim USB-Schreiben.

**Nicht nötig:** Finder/iTunes-Sync. Synchronisiert wird mit dem eigenen Tool "Crate", das
Dateien (v.a. FLAC mit ReplayGain-Tags) direkt kopiert. Alles, was von `iTunesDB`,
`ArtworkDB`, `Play Counts`, `SysInfoExtended` oder der USB-Apple-Identität
(`USB_IPOD_IDENTITY`, `synced_covers`, `fill_ipod_vpd`) abhängt, darf auf `ipod6g` sauber
deaktiviert werden. Nutzt ein Feature bisher iTunes-Daten (z.B. Sound Check), soll es auf
`ipod6g` auf die Rockbox-Entsprechung (ReplayGain aus Tags) zurückfallen, sofern ohne großen
Umbau möglich.

## Harte Regeln

- **Niemals** `install.sh`, `install.ps1`, `ipodpatcher`, `mks5lboot`, `dd`,
  `diskutil eraseDisk`/`partitionDisk` oder irgendetwas ausführen, das formatiert,
  Partitionen ändert oder einen Bootloader schreibt.
- Nichts auf ein gemountetes iPod-Volume schreiben, ohne vorher zu fragen. Vor dem Ersetzen
  von `.rockbox` immer zuerst ein Backup des bestehenden `.rockbox`-Ordners (inkl.
  `config.cfg`) auf den Mac machen.
- Auf dem iPod liegt `/Playlist-Tracks/` mit einer `database.ignore`. Das muss weiter
  respektiert werden.
- Der `ipodvideo`-Build darf durch den Port nicht kaputtgehen. Guards verallgemeinern
  (eigene Feature-Makros `HAVE_RW_...` in den Config-Headern, gesetzt in `ipodvideo.h` und
  `ipod6g.h`) statt Code zu kopieren.
- Kein `sudo`. Die Toolchain liegt im Home-Verzeichnis (`~/rockbox-toolchain`), nicht in
  `/usr/local`.
- Kleine, thematisch saubere Commits. Pushen auf den Fork nur an Meilensteinen.
- Vor größeren Code-Änderungen nach der Planung auf das OK des Nutzers warten (Checkpoint
  nach Phase 1). Am Ende jeder Phase kurzer Status.

## Repository

- Repo-Root: `~/Documents/rockwheel-classic/RockWheel`. **Achtung:** Auch das
  Home-Verzeichnis ist ein Git-Repo. Git-Befehle, die etwas ändern, nur innerhalb dieses
  Ordners ausführen.
- Remotes: `origin` = maxzimmermnn/RockWheel, `upstream` = ssarkisy/RockWheel,
  `rockbox` = Rockbox/rockbox. Arbeitsbranch: `ipod6g`.
- Rockbox-Basis von RockWheel: Commit `f3ffe789ef` (bereits in der Historie enthalten,
  `git diff f3ffe789ef..HEAD` funktioniert ohne Fetch).

## Build

Toolchain (ist installiert in `~/rockbox-toolchain`): `tools/rockboxdev.sh --target=a
--prefix=$HOME/rockbox-toolchain`. Auf macOS braucht das Skript GNU-Tools aus Homebrew
(gnu-sed, coreutils, texinfo, automake, make).

Achtung beim Testen: Der Simulator bildet LCD-Treiber, `fat.c` auf echten Sektorgrößen,
Dircache, ATA und USB des Geräts nicht ab.

```sh
export PATH="$HOME/rockbox-toolchain/bin:$PATH"

# Gerät
mkdir -p build-ipod6g && cd build-ipod6g
../tools/configure --target=ipod6g --type=n
make -j10 && make zip            # -> rockbox.zip

# Referenz: muss unverändert durchlaufen
mkdir -p build-ipodvideo && cd build-ipodvideo
../tools/configure --target=ipodvideo --type=n
make -j10 && make zip

# Simulator (SDL2)
mkdir -p build-sim-ipod6g && cd build-sim-ipod6g
../tools/configure --target=ipod6g --type=s
make -j10 && make fullinstall    # installiert nach ./simdisk
./rockboxui
```

`/build*` ist per `.gitignore` ausgeschlossen.

**Tests:** `make -k -C tests check` (vier Ziele sind seit jeher rot: `check-keys`,
`check-itunesdb`, `check-lines`, `check-disk`). Dateisystem-Crashtest: `tools/fstest/run.py`
(`GEOM=6g NATIVE=512 FSTEST_BPB_SECTOR=4096` entspricht der Karte des Nutzers). Simulator
ohne Fenster per Skript: `RBSIM_SCRIPT=<datei>` mit `SDL_VIDEODRIVER=dummy`, Befehle in
`firmware/target/hosted/sdl/button-sdl.c`; Beispiele und ASan-Aufruf in
`review/repro/sim/`. Review, Befunde und Fuzz-Harnesses: `review/` (Bericht
`review/REPORT.md`).

**PATH:** Anacondas `nm`/`ld` stehen im PATH vor den System-Tools und machen Builds kaputt
(leere Overlay-Offsets in `.link`-Dateien, Simulator-Link scheitert an
`-no_warn_duplicate_libraries`). Deshalb mit sauberem PATH bauen:
`PATH="$HOME/rockbox-toolchain/bin:/opt/homebrew/bin:/usr/bin:/bin:/usr/sbin:/sbin"`.
Im Simulator lädt `rockboxui` Plugins aus `simdisk/.rockbox/rocks`, also nach Plugin-Änderungen
`make fullinstall`.

## Hardware: Video vs. Classic

| | iPod Video 5G/5.5G (`ipodvideo`) | iPod Classic (`ipod6g`) |
|---|---|---|
| SoC | PortalPlayer PP5022 | Samsung S5L8702 |
| CPU | 2x ARM7TDMI (CPU + COP) | 1x ARM926EJ-S, 216 MHz |
| Cores | Dual-Core (`HAVE_CODEC_COP`) | Single-Core |
| RAM | 32 oder 64 MB (Erkennung zur Laufzeit) | 64 MB fest |
| LCD | 320x240 RGB565, `LCD_IPODVIDEO` | 320x240 RGB565, `LCD_IPOD6GNANO3G4G` |
| Audio-Codec | WM8758 | CS42L55 |
| Storage | PATA, LBA48 | PATA/CE-ATA mit DMA, bis 4K-Sektoren (hier: iFlash 512 GB, FAT32) |
| Tasten | `IPOD_4G_PAD` | `IPOD_4G_PAD` |
| Akku (Default) | siehe `ipodvideo.h` | 550 mAh (160 GB 2007: 850 mAh) |
| Target-Code | `firmware/target/arm/pp`, `.../ipod/video` | `firmware/target/arm/s5l8702` |
| Config | `firmware/export/config/ipodvideo.h` | `firmware/export/config/ipod6g.h` |

Der Classic läuft bereits mit dem normalen Rockbox-Bootloader; der bleibt unangetastet. Am
Ende wird nur der `.rockbox`-Ordner ersetzt.
