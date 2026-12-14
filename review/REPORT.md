# Review RockWheel `ipod6g`: Bericht

Stand 2026-12-14, Branch `ipod6g` bei `4eb74aa285`. Es wurde kein Produktivcode geändert,
nichts committet und nichts auf den iPod geschrieben. Die Einzelberichte liegen in
`review/*.md`, die Verifikationen in `review/verify/F-*.md` und die Liste ohne Duplikate in
`review/findings.md`. Die Repro-Dateien liegen in `review/repro/`, die Fuzz-Harnesses in
`review/fuzz/`.

## Zusammenfassung

Der Port selbst ist sauber:
- Alle 15 `HAVE_RW_*`-Guards sind korrekt.
- Kein PP-, Dual-Core- oder Uncached-Pfad wird auf dem Classic genommen. Einzige Ausnahme ist
  F-17 (Click-Wheel-ISR schreibt PP-Registeradressen, nicht verifiziert, niedrig).
- Die Bibliotheksgrenzen liegen bei 64 MB mindestens 2,5-fach außer Reichweite.
- Beide Gerätebuilds laufen ohne eine einzige Warnung.

Die ernsten Fehler stecken vor allem im gemeinsamen Code von Rockbox und RockWheel:
- **Hoch:** Ein Speicherüberlauf im Dircache, den normale Dateioperationen auf dem Gerät
  auslösen (F-08).
- **Mittel, auf dem Classic besonders exponiert:**
  - Ein ungesperrter FAT-Bounce-Puffer, über den die Datenbank still beschädigt werden kann (F-02).
  - Ein Datenbank-Commit, der einen Stromausfall nicht sicher übersteht (F-03).
  - Ein JPEG-Pfad, über den ein kaputtes Cover den iPod abstürzen lässt (F-25). Liegt so ein
    Cover in `/Playlist-Tracks`, stürzt er **bei jedem Start** ab, weil die Playlist-Cover gar
    keinen Absturzschutz haben (F-28). Der Schutz der Bibliothekscover merkt sich nur einen Song
    (F-26). In deinen 1349 verschiedenen JPEG-Covern auf dem Mac ist kein solcher Auslöser.
- **Vom Port selbst eingeführt:**
  - Die Akkumessung und das Abschalten leiden unter „Karte bleibt versorgt“ (F-04, F-05).
  - Night Mode passt nicht zur Lautstärkeskala des CS42L55 (F-06, F-24).
- **Hörbar:** RockWheel schaltet beim langen Scrollen in Cover Flow den EQ ab, ein Kompromiss
  für den Video, der auf dem Classic unnötig ist (F-14).

Auf die Hardware ist der Build gut abgestimmt:
- ARMv5E-Befehle werden genutzt.
- Keine Stelle bleibt dauerhaft hochgetaktet.
- Die Cache-Pflege bei DMA ist korrekt.
- Cover Flow läuft an der Grenze des LCD-Busses (etwa 42 Bilder/s).

Offene Optimierungen betreffen vor allem die Dauer des Library-Updates und den Akku. Mehrere davon
sollten erst am Gerät gemessen werden.

Verifikation: Von 18 geprüften Befunden sind 15 bestätigt, 1 ist plausibel und 2 sind verworfen.

## Bestätigte Bugs nach Schwere

Legende: **[V]** betrifft auch `ipodvideo` (gemeinsamer Code), **[6G]** nur `ipod6g`.

### Hoch

**F-08: Dircache schreibt über das Ende seines Namensbereichs** [V]
- **Ort:** `firmware/common/dircache.c:783-800`.
- **Szenario:** Nach dem Aufbau des Dircache werden auf dem Gerät Dateien angelegt, gelöscht
  oder umbenannt. Beispiele sind Playlist speichern, Bookmarks, `health.log`, das
  Datenbank-Update nach einem Sync und Playlist-Cover. Dabei entstehen Lücken im Namensbereich.
  Ein späterer längerer Name passt nicht in eine Lücke am Ende oder zwischen zwei nahen Lücken.
  Dann bekommt `memchr` eine negative Länge oder der Name wird über das Blockende geschrieben.
  Die Folge ist eine Zerstörung des nächsten buflib-Blocks (Verwaltungsdaten) oder ein Data
  Abort.
- **Nachweis:**
  - Host-Harness mit dem Originalcode, siehe `verify/F-08.md`: Schreibzugriffe außerhalb des
    Blocks, SIGBUS. Bei zufälligen Eingaben trifft es rund 3 % der Vergaben, mit dem Fix 0 %.
  - Upstream war der Fehler 16 von 16 Mal durch Speichern einer Playlist reproduzierbar.
- **Fix:** Mainline `cb8d42cf9c`, konfliktfrei, korrekt.

### Mittel

**F-02: FAT-Bounce-Puffer ohne Sperre** [6G]
- **Ort:** `firmware/common/fat.c:3140-3165`.
- **Szenario:**
  - Während das Library-Update nach einem Sync läuft, schreibt der Tagcache-Thread seine
    Tag-Dateien von wechselnden Offsets.
  - Gleichzeitig liest die geöffnete Lyrics-Ansicht eine `.lrc` ab 512 Byte. Ihr Puffer `raw`
    liegt nicht auf einer Cache-Line-Grenze (0x08235e38).
  - Beide nutzen ungeschützt denselben 40-KB-Bounce-Puffer. Während der DMA der Karte wartet,
    überschreibt der andere Thread den Puffer.
  - Folge: falsche Bytes in den Datenbankdateien oder verstümmelte Lyrics.
  - Weitere Nutzer des Puffers: Cover Flow und die Playlist-Cover.
- **Nachweis:** Die Kette ist im Code lückenlos belegt. Der Simulator kennt diesen Pfad nicht.
- **Fix:** nur der Mutex-Teil von Mainline `f6e8606c6f`, etwa 10 Zeilen. Der Rest dieses Commits
  bleibt draußen, wie in `PORTING.md` entschieden.

**F-03: Datenbank-Commit übersteht Stromausfall beim Umbenennen nicht** [V]
- **Ort:** `apps/tagcache.c:7122-7215`.
- **Szenario:**
  - Ein Stromausfall oder ein erzwungener Reset trifft eines von etwa 13 `rename()` am Ende von
    „Updating Library“.
  - Es gibt zwei Fenster: Entweder bleibt nur die alte Datei übrig, oder der Name steht doppelt im
    Ordner.
  - Die Wiederherstellung wertet ENOENT als „erledigt“ und löscht das Journal. Folgen:
    - Trifft es die Haupt- oder Titeldatei: Die Datenbank ist bei jedem Start abgeschaltet.
    - Trifft es Interpret, Album, Genre usw.: Es werden still falsche Namen angezeigt, teils mit
      Lesen hinter dem Dateiende.
  - Der nächste Commit baut darauf auf.
- **Nachweis:** `tools/fstest` mit Classic-Geometrie, siehe `verify/F-03.md`.
- **Fix:** Die Variante „erst löschen, dann umbenennen“ schließt nur eines der Fenster.
  Vollständig wird es erst, wenn das Journal Commit-ID und erwartete Größen speichert, diese nach
  dem Tausch geprüft werden und bei Abweichung neu aufgebaut wird. Das ist ein größerer Eingriff
  in gemeinsamen Code.
- **Häufigkeit:** selten.

**F-04: Bei leuchtendem Display wird der Akku nicht gemessen** [6G, Port]
- **Ort:** `storage_ata-6g.c` (`ata_disk_is_active()` = `ata_powered`) und
  `firmware/powermgmt.c:1155`.
- **Szenario:** Mit Backlight „Always On“ oder einem Plugin, das das Licht anlässt:
  - Die Akkuanzeige friert ein.
  - Es kommt keine Warnung und kein sauberes Herunterfahren.
  - Der Akku läuft leer, die Hardware schaltet hart ab.
  - Einstellungen, Fortsetzposition und Scrobbler-Daten im RAM gehen verloren, die FAT bleibt
    „dirty“.
- Mit dem Standard-Timer korrigiert sich die Anzeige nach dem Dunkelwerden.
- **Fix:** Unter `HAVE_RW_ATA_FLASH_KEEPS_POWER` auch bei Flash messen (`ata_disk_isssd()`).

**F-06: Night Mode kürzt das Lautstärkelimit nach einem Neustart auf +6 dB** [6G]
- **Ort:** `apps/settings.c:372-385` und `apps/settings_list.c:1976-1979`.
- **Szenario:**
  - Die Bereiche von `night_old_limit` und `night_old_volume` gehen nur bis +6 dB (Skala des
    WM8758). Der CS42L55 geht bis +12 dB, und +12 bedeutet „Limit aus“.
  - Nach einem Neustart mit eingeschaltetem Night Mode steht „Volume Limit“ fest auf +6 dB, und
    eine Lautstärke über +6 dB kommt als +6 zurück.
- **Nachweis:** im Simulator nachgestellt.
- **Fix:** Bereiche erweitern (z.B. -60..12 unter `HAVE_CS42L55`).

**F-24: Night Mode begrenzt auf dem Classic standardmäßig kaum** [6G, Port]
- **Ort:** `apps/night_mode.c:302-304`.
- **Szenario:**
  - Der Standardwert 0 dB ist auf dem Classic die 60-%-Stufe.
  - `night_mode_boot()` hält 0 für „oben/aus“ und setzt bei jedem Start +11 dB (95 %).
  - Night Mode begrenzt dadurch praktisch nichts, auch wenn man 60 % von Hand wählt.
- **Herkunft:** eingeführt mit der Classic-Lautstärketabelle `7f12fda7d8`.
- **Nachweis:** im Simulator nachgestellt.
- **Fix:** mit `volume_steps[0]` vergleichen statt mit 0, eine Zeile. Danach die Nachtlautstärke
  einmal neu setzen.

**F-07: USB-Bulk-Only-Reset während eines Schreibvorgangs legt den iPod lahm** [6G]
- **Ort:** `firmware/usbstack/usb_storage.c:1043-1075`.
- **Szenario:**
  - RockWheels Wiederherstellung gibt es nur für den ARC-Controller des Video.
  - Auf dem DesignWare-Controller des Classic bleibt der 24-KB-Empfang aktiv und blockiert den
    nächsten CBW. Der iPod reagiert nicht mehr, bis macOS den ganzen Port zurücksetzt.
  - Folge: zwei bis drei Timeouts, der Kopiervorgang kann abbrechen. Daten werden nicht
    beschädigt.
- **Auslöser:** Ein Schreibvorgang auf die Karte hängt für zig Sekunden, also selten.
- **Verworfen:** Der Teil „nach 16 Resets hängt der iPod für immer“ stimmt nicht.
- **Fix:** Mainline `3cdb800efe` (Treiber-Teil) und `81703b36b2`, Guard auf `USBOTG_DESIGNWARE`
  erweitern, Write-Behind-Slot freigeben.

**F-10: Vorspulen bis zum Songende springt zurück** [V]
- **Ort:** `lib/rbcodec/codecs/flac.c:428-485`.
- **Szenario:** In Now Playing FF halten bis zum Ende. Je nach Datei passiert eines von beiden:
  - Die Wiedergabe springt zurück an den Startpunkt des Spulens und spielt von dort weiter.
  - Oder es spielen kurz alte Samples (ASan: use-after-free), dann endet der Song ohne seinen
    letzten Frame.
- **Nachweis:** reproduziert mit `warble`.
- **Fix:** Mainline `3b1f381c75` behebt nur die zweite Variante. Mit dem zusätzlichen Back-off
  (Patch in `review/repro/F-10/candidate.patch`) sind beide behoben. Codec-Tests 17/17, alle bisher
  funktionierenden Seeks byte-gleich.

**F-14: EQ fällt beim langen Scrollen in Cover Flow hörbar weg** [6G-relevant, Code gemeinsam]
- **Ort:** `apps/pcmbuf.c:79-92, 500-518` und `pictureflow.c:7970`.
- **Szenario:** Etwa 8 s nach Beginn des Dauer-Scrollens wechselt der Codec in den
  „Light“-Modus. EQ und Dither sind dann aus, mit einem Bass-Preset klingt es dünner und leiser.
  Etwa 3 s nach dem Anhalten ist der EQ wieder da.
- **Herkunft:** RockWheels Kompromiss für die 80-MHz-CPU des Video. Auf dem Classic läuft
  Cover Flow mit 216 MHz und wartet auf den LCD.
- **Fix:** Ein positives Makro, nur in `ipodvideo.h` gesetzt, behält den Light-Modus. Auf
  `ipod6g` liefert `pcmbuf_decode_light()` immer false. `ipodvideo` bleibt unverändert. Danach
  die Cover-Flow-Bildrate bei schwerem Preset am Gerät prüfen.

**F-25: Progressives JPEG mit falscher AC-Tabellennummer bringt den iPod zum Absturz** [V]
- **Ort:** `apps/recorder/jpeg_load.c:1365-1367, 2416-2418, 2463-2467`.
- **Szenario:**
  - Ein eingebettetes Cover oder `cover.jpg` ist ein progressives JPEG mit einem (laut T.81
    verbotenen) AC-Scan über mehrere Komponenten.
  - Der Decoder liest dann eine Huffman-Tabelle samt Zeiger aus Speicher, dessen Inhalt aus der
    Datei kommt.
  - Liegt die Adresse über 0x78000000, gibt es einen Data Abort. Der Panic-Bildschirm bleibt
    stehen, bis du per Menu+Select hart resettest. Sonst entsteht ein Müll-Cover.
- **Wo es auftritt:**
  - Beim Cover-Erstellen in „Updating Library“. Dort wird der Song nach zwei Abstürzen
    aufgegeben, siehe aber F-26.
  - **Bei jedem Start** über die Playlist-Cover (`lp_covers_all()` → `cover_make()`). Das
    betrifft Songs in `/Playlist-Tracks`. Für diesen Pfad gibt es überhaupt keinen Absturzschutz,
    rauskommen geht dann nur über den Disk Mode. Diese Kette ist im Code belegt, aber nicht
    ausgeführt.
- **Wahrscheinlichkeit:** gering, nur eine beschädigte oder präparierte Datei löst das aus.
  Geprüft auf dem Mac, nur lesend, an `~/Music/FLAC` und `~/Music/PlaylistMusic`:
  - 5326 FLAC mit 1349 verschiedenen JPEG-Covern, davon 253 progressiv.
  - Kein Cover verletzt die Bedingung.
  - Alle 253 progressiven laufen im ASan-Harness mit dem Originaldecoder sauber.
- **Nachweis:** ASan-SEGV im Simulator und in einem eigenen Harness. Die Repro-Datei hat 57 Byte
  (`repro/sd-jpeg-ac-select/`). Mainline hat denselben Code.
- **Fix:** AC-Scans nur bei genau einer Komponente dekodieren (eine Bedingung), dazu den
  Tabellenindex in `decode_scan` begrenzen. Auf 48 gültigen progressiven JPEGs ist das Ergebnis
  byte-gleich. Getestete Diffs und Harness liegen in `repro/F-25/`. Den fehlenden Schutz im
  Playlist-Cover-Pfad behandelt F-28.

**F-26: Absturzschutz beim Cover-Erstellen merkt sich nur einen Song** [V]
- **Ort:** `apps/itunesdb.c:5675-5695, 10266-10313, 11272`.
- **Szenario:**
  - Ein Album, dessen Songs alle dasselbe absturzauslösende Cover eingebettet haben.
  - Der Schutz kennt nur einen Platz. Das „aufgegeben“ für Song A steht nur im RAM, gespeichert
    wird erst nach 256 Bildern oder 120 s.
  - Stürzt Song B vorher ab, ist A vergessen. Folge: ein Neustart bei jedem Start, ohne Ende,
    andere Alben werden nie erreicht.
  - Rauskommen geht nur über den Disk Mode.
- **Voraussetzung:** ein Cover, das den Decoder wirklich abstürzen lässt (siehe F-25). Mit dem
  Fix von F-25 ist kein solcher Fall mehr bekannt.
- **Nachweis:** Simulator mit eingebautem Absturz, 8 Starts: t1, t1, t2, t1, t1, t2, …
- **Fix (im Simulator getestet, Diff in `repro/F-26/`):**
  - Das „aufgegeben“ sofort speichern und zusätzlich nach Prüfsumme und Größe des Bildes
    aufgeben. Dann kostet ein ganzes Album 2 Abstürze statt eines endlosen Kreislaufs.
  - Nur sofort speichern hieße weiter 2 Abstürze je Song.
  - Beim Laden aus gespeicherten UNREADABLE-Einträgen vorbefüllen, damit es auch über Syncs
    hinweg hält. Das ist noch ungetestet.

**F-28: Playlist-Cover haben keinen Absturzschutz** (hoch, falls ein Bild den Decoder abstürzen lässt) [6G, Port]
- **Ort:** `apps/library_playlists.c` (`lp_covers_all()` → `cover_make()` → `clip_jpeg_fd`,
  um Zeile 2948 und 3557); `apps/root_menu.c:3217`.
- **Szenario:**
  - Bei jedem Start werden für Songs außerhalb der Bibliothek Cover gemacht, etwa für
    `/Playlist-Tracks`.
  - Vor dem Dekodieren wird nichts vermerkt, und die Playlist gilt erst als fertig, wenn alle ihre
    Cover gemacht sind.
  - Bringt ein Bild den Decoder zum Absturz (F-25, F-27 oder ein künftiger Decoderfehler), stürzt
    der iPod bei jedem Start erneut ab. Rauskommen geht nur über den Disk Mode.
- **Wann der Pfad läuft:**
  - Bei jedem Start, wenn ein Playlist-Song ein eingebettetes JPEG hat und noch kein Cover.
    Voraussetzung sind die Standardeinstellungen „Covers in Lists“ an und „Album Art“ nicht aus.
  - Nach USB nur, wenn sich etwas geändert hat.
  - Die Einstellung „Playlist Covers“ schaltet diesen Durchlauf **nicht** ab.
- **Folge auf dem Gerät:**
  - Data Abort, danach `while(1)` auf dem Panic-Bildschirm. Es gibt keinen Watchdog, keinen
    Panic-Record und keinen Hang-Catcher auf `ipod6g`.
  - Nach Menu+Select stürzt der iPod sofort wieder ab. Ein hängender Decoder friert „Updating
    Library“ ebenso bei jedem Start ein.
  - Raus kommt man nur mit dem Computer (Disk Mode oder USB-Modus).
- **Nachweis:** im Simulator mit eingebautem Absturz über 3 Starts reproduziert, Backtrace über
  `root_menu.c:3217` → `lp_covers_all()` → `cover_make()`. Der Kontrolllauf ohne das Bild ist
  sauber.
- **Fix (im Simulator getestet, Patch in `verify/F-28.md`):**
  - Vor dem Dekodieren eine 16-Byte-Markierung `{album, tries}` schreiben und nach
    `covers_keep()` löschen. Beim zweiten Absturz wird das Bild aufgegeben (`?`).
  - Die Markierung gehört in `cover_make()`, damit auch das Öffnen einer Playlist geschützt ist.
  - Die Datei muss auf die Behalten-Liste von `remove_gone()`.
  - Das ist dieselbe Idee wie F-26 und lässt sich mit ihm zusammen bauen.

**F-29 (niedrig, Hinweis, nicht verifiziert): veraltete Bildposition im Playlist-Cache.**
- Die gespeicherte Position des eingebetteten Bildes eines Playlist-Songs gilt, solange die
  Playlist-Datei gleich bleibt, nicht der Song.
- Wird ein Song auf der Karte neu getaggt oder ersetzt, die Playlist aber nicht neu geschrieben,
  dekodiert der iPod an der alten Stelle. Folge: falsches Cover oder „?“, zusammen mit einem
  Decoderfehler auch ein Absturz.
- Einmal im Simulator gesehen, nicht weiter untersucht.

**F-01: Ergebnis des Karten-Cache-Flush wird ignoriert** (plausibel) [6G]
- **Ort:** `storage_ata-6g.c:1089-1167, 1333-1342`.
- **Was belegt ist:**
  - `ata_flush()` liefert immer 0.
  - `SYNCHRONIZE CACHE` meldet macOS immer GOOD.
  - Nach einem gescheiterten Flush wird die Karte trotzdem abgeschaltet.
- **Was offen ist:** Datenverlust nur, wenn die microSD nach einem Kopiervorgang länger
  nachschreibt als Spindown-Zeit (Standard 5 s) plus etwa 1 s. Ob deine Karte das tut, ist
  unbekannt.
- **Fix:** Mainline `94313491ab` von Hand portieren (Konflikt mit dem Keep-Power-Code).
  `ata_kept` nur bei Erfolg setzen und bei Fehler nicht alle halbe Sekunde neu flushen. Die
  ERR/DF-Bits prüfen.

### Niedrig

- **F-05: Abschalten unter 3,5 V wartet 20 s** [6G, Port]
  - Jede automatische Abschaltung bei leerem Akku hält die Karte versorgt, bis nach 20 s hart
    abgeschaltet wird, ohne STANDBY.
  - Fix: in `shutdown_hw()` unter dem Makro `storage_spindown(1)` auch bei kritischem Akku,
    eine Zeile.
- **F-12: id3-Zeiger der Wiedergabe kann nach Pufferverschiebung veralten** [V]
  - Der Mechanismus ist bestätigt (ASan-Harness), das Zeitfenster auf dem Gerät winzig.
  - Folgen: Müll auf dem Bildschirm, übersprungener Song, selten Absturz.
  - Fix: Mainline `effd6cedf6` und `ec31d1cf1a` von Hand.
- **F-13:** Tags werden byteweise gelesen. Das ist kein Fehler, steht aber als Optimierung unten.
- **F-15:** PCM meldet „gestartet“ zu früh, an jedem Start und Ratenwechsel gehen ein paar ms
  verloren (`0137ea5889`, konfliktfrei).
- **F-16:** Das Debug-Menü „View database info“ ohne Cancel verlassen lässt den nächsten Scan
  hängen (`cc41dd21c1`, konfliktfrei).
- **F-17:** Die Click-Wheel-ISR schreibt PortalPlayer-Registeradressen auf dem S5L8702
  (`437737913f`, konfliktfrei).
- **F-27:** Ein zweites SOF nach dem ersten progressiven Scan führt zum Lesen über NULL. Bei
  normalen Covergrößen gibt das ein Müll-Cover. Fix: Abbruch, wenn `process_markers()` den Modus
  wechselt.

### Verworfen (als Absicherung trotzdem übernehmbar)

- **F-09** (`e9d0a21605`): Division durch null beim „Last Shuffled“-Einfügen. Aus der
  RockWheel-Oberfläche ist das nicht erreichbar.
- **F-11** (`bae8e18e1a`): LCD-Zugriff mit abgeschaltetem Takt beim Herunterfahren. Der
  Backlight-Thread weckt das LCD vorher.

## Fehlende Upstream-Fixes zum Übernehmen

| Commit(s) | Behebt | Übernahme |
|---|---|---|
| `cb8d42cf9c` | F-08 Dircache-Überlauf | konfliktfrei |
| `f6e8606c6f` (nur Mutex) | F-02 Bounce-Puffer | von Hand, ca. 10 Zeilen |
| `3cdb800efe` (Treiber) + `81703b36b2` | F-07 USB-Reset | Treiber konfliktfrei, Guard von Hand |
| `3b1f381c75` + Back-off | F-10 FLAC-Spulen | konfliktfrei + Zusatz-Hunk |
| `94313491ab` | F-01 Flush-Ergebnis | von Hand (Keep-Power) |
| `effd6cedf6`, `ec31d1cf1a` | F-12 id3-Zeiger | von Hand |
| `0137ea5889`, `cc41dd21c1`, `437737913f` | F-15, F-16, F-17 | konfliktfrei |
| `e9d0a21605`, `bae8e18e1a` | Absicherung (F-09, F-11) | konfliktfrei |
| `cd0fa0a571`, `d218fa335e` | DesignWare-Robustheit (ungültige Transfers, Race beim Endpoint-Status) | konfliktfrei, optional |

**Nicht übernehmen**, obwohl konfliktfrei:
- `11c4f68656`: würde doppelt entsperren.
- `1c1bd84975`: baut nicht.
- `1f9487aa15`: doppelte `case`-Labels.

Nur Hinweise:
- **GPT-Fixes** (`1e24bb882e`, `4effa76914`, `936c75e2c7`, `e97a3689c1`): nur relevant, wenn die
  Karte je mit GPT formatiert wird. Der Bootloader hat denselben Code. Falls du neu formatierst,
  im Festplattendienstprogramm „Master Boot Record“ wählen.
- **`013d71d396`** (Yield im 24-Bit-LPC-Filter): erst messen.
- **FAT-Read-Ahead `10f45520db`/`b4fdf0c0b5`:** kollidiert mit RockWheels `fat.c`.
- **`f17046eee1`** (I2C-/PLL-Timeouts): Takt- und PMU-Bus-Code, nur als Befund, wird ohne dein OK
  nicht angefasst.

Der kombinierte, gebaute Patch der konfliktfreien Picks liegt in
`review/repro/upstream/candidate-fixes.patch`. Upstream hat insgesamt 248 Commits im Scope, die `ipod6g` fehlen. Die vollständige
Klassifikation steht in `upstream-fixes.md`, Anhang A.

## Optimierungen nach Nutzen/Risiko

| # | Was | Nutzen | Risiko | Akku |
|---|---|---|---|---|
| 1 | **F-14** Light-Modus auf `ipod6g` aus | EQ bleibt beim Scrollen hörbar | niedrig, nur 6G | neutral |
| 2 | **F-13/PERF-01** FLAC-Kommentare je Kommentar statt byteweise lesen | Scan-Schritt ca. 25–30 %, Playlist-Tags nach jedem Sync ca. 35 % schneller, ganzes Erst-Update ca. 5 % | mittel (gemeinsamer Code, Offsets von Cover/Lyrics/Cuesheet) | besser (weniger Boost-Zeit) |
| 3 | **PERF-05** `FLAC_LPC32_NARROW_ASM` für ARMv5 | ca. 10–20 % weniger Dekodierzeit bei ca. 670 ffmpeg-kodierten 16-Bit-FLACs | niedrig (bit-exakt geprüfter Kernel), Video unberührt | besser |
| 4 | **PERF-03** LCD-DMA-Warten per Semaphore statt `yield()`-Schleife | CPU schläft (wfi) ca. 40–60 % jedes Animationsframes | mittel (verlorener IRQ → 100-ms-Timeout; Fallback behalten) | besser in Cover Flow/Listen |
| 5 | **PERF-04** Cover-Dekodierung (200 ms statt erwartet 40–60 ms) | bis 30–50 s beim Erst-Update | erst messen, Ursache unklar (Takt? Yields? `-Os`?) | – |
| 6 | **PERF-07** Wake-Ahead der Karte bei jedem Display-An | spart einen Karten-Powercycle pro Blick aufs Display | erst messen (Zähler) | besser |
| 7 | **PERF-06** IRAM für FLAC-Rice und DSP-Filter (8 KB / 4,7 KB frei) | 0–5 % | niedrig; IRAM ist gecacht, Nutzen unsicher | leicht besser |
| 8 | **PERF-08** Taktpolitik | ggf. Akku bei 24/96 + EQ | **nur Befund**: 108-MHz-Stufe bräuchte andere Spannung, tieferer Leerlauf berührt SDRAM-Timing. Ohne dein OK nichts. | – |

Bewusst unverändert bleiben:
- die Speicheraufteilung (sinnvoll; 1 MB mehr Audiopuffer brächte 2 % weniger Nachladen);
- der Boost (überall sauber gepaart);
- die Cache-Pflege und das ARMv5E-Codegen (korrekt).

Für die Doku ergänzen: In `PORTING.md` fehlen unter „Folgen für `ipodvideo`“ drei
Verhaltensänderungen, nämlich die Dircache-Reserve, der Fingerprint und der FLAC-Rice-Backport.

## Nicht abgedeckt

Der Bericht ist nicht erschöpfend. Folgendes wurde nicht oder nur teilweise geprüft:

- **`apps/playback.c`** (+1571 Zeilen von RockWheel): Nur das Spulen (F-10), der id3-Zeiger
  (F-12) und das Ende von `pcmbuf_request_buffer()` sind geprüft. Gapless, Albumwechsel und
  Album-Art-Handles sind offen. Das kann ein eigener Folgeauftrag sein.
- **`apps/tagtree.c`:** nur entlang der Aufrufer von `file_write`. Von `tagcache.c` sind nur
  bestimmte Ketten geprüft: Tag-Längen, Pfadgrenzen, `database.ignore`, Fingerprint, Commit.
- **Dekodiergrenzen** in `menu_cover.c`, `cover_palette.c`, `album_header.c`.
- **Fuzzing:**
  - Kein libFuzzer-Harness für `database_*.tcd` und `list_covers.dat`. Beide wurden nur im
    Simulator beschädigt geladen (36 Starts, sauber).
  - `database_journal.tcd` ist gar nicht getestet.
  - `playlist_index/*.tag` und `covers.key` sind nur gelesen.
- **Gerätenah:**
  - Stack des Write-Behind-Threads auf dem ATA-Fehlerpfad (bisher nur der Normalpfad gemessen).
  - TV-Out (`videoout-6g.c`): PCON14-Bits überlappen mit den Wheel-Pins, die der Hold-Handler
    neu schreibt.
- **Offener Hinweis:** Laut einem anderen Fork schaltet Standard-Rockbox nie automatisch ab,
  solange ein USB-Kabel ohne Ladestrom steckt, was den Akku leeren kann. Ob RockWheel das auch
  tut, ist nicht geprüft.
- **iAP/iAP2** (Dock, Auto) sind nur nach Commit-Betreff klassifiziert, weil das nicht zu deinem
  Profil gehört.
- **Quellen:** Rockbox-Bugtracker (nur mit Login) und Gerrit (API liefert anonym nichts) waren
  nicht erreichbar, nur das Forum.
- Der Simulator bildet FAT, Dircache, ATA, USB und LCD des Geräts nicht ab. Befunde dort sind
  aus dem Code, mit Host-Harnesses oder mit `tools/fstest` belegt.

## Testplan für das Gerät

Vorbereitung:
- `test_codec`, `test_fps`, `test_core_jpeg` und `test_resize` sind nur im „advanced“-Build
  (`../tools/configure --target=ipod6g --type=a`). Ich baue ihn auf Wunsch in einem eigenen
  Ordner.
- Die Plugins (`.rock`) kopierst du nach `.rockbox/rocks/apps/`. Sie müssen zur installierten
  Firmware passen, das Kopieren auf den iPod also erst nach deinem OK.
- Jeweils **vorher** (aktuelle Firmware) und **nachher** (mit den Fixes) messen und
  `.rockbox/health.log` auf den Mac kopieren.
- **T5 und T6 nur mit der neuen Firmware.** Mit der aktuellen würden sie F-04/F-05 absichtlich
  auslösen: harte Abschaltung, verlorene Fortsetz- und Scrobbler-Daten, FAT „dirty“. Willst du
  trotzdem einen Vorher-Lauf, vorher `config.cfg` und `/.scrobbler.log` auf den Mac kopieren.

| # | Prüft | Schritte | Erwartung nachher |
|---|---|---|---|
| T1 | FLAC-Dekodierung, PERF-05/06 | `test_codec` → „Speed test“ und „Speed test with DSP“ (EQ an) auf einer ffmpeg-kodierten 16/44-FLAC und einer 24/96-FLAC. Einmal ohne Boost (54 MHz) und einmal mit Boost (216 MHz), Debug-Menü → CPU frequency zum Ablesen. Danach „Checksum“. | weniger MHz bei 16-Bit-ffmpeg-Dateien, Checksumme gleich |
| T2 | Cover-Flow-Bildrate, PERF-03, F-14 | Cover Flow → Menü „Display FPS“ an, 10 s schnell drehen. Einmal mit Night Shift aus und einmal an, bei 16/44 und bei 24/96 mit EQ. `health.log`-Zeile „cover flow: … longest frame“. Zusätzlich `test_fps`. | Bildrate gleich (ca. 40/s), längster Frame nicht schlechter |
| T3 | EQ beim Scrollen, F-14 | Bass-Preset an, Song läuft, 15 s Cover Flow durchdrehen, hinhören | vorher: Bass weg nach ca. 8 s; nachher: bleibt |
| T4 | Akkulaufzeit, PERF-03/07, F-04 | `battery_bench` mit fester Playlist (16/44-FLAC), Display aus, voller Akku bis Abschaltung. Zweiter Lauf mit Display jede Minute kurz an. | gleich oder länger; sauberes Abschalten (Log-Zeile) |
| T5 | Akkumessung bei Licht, F-04 | **Nur nachher** (mit Fix): Backlight „Always On“, ohne Ladekabel 30 min abspielen, Akku-% beobachten | % sinkt gleichmäßig |
| T6 | Abschalten bei leerem Akku, F-05 | **Nur nachher** (mit Fix): Akku auf 0 % laufen lassen oder bei 0 % Play halten, Zeit bis aus stoppen | ca. 1–2 s, sauberes Abschalten |
| T7 | Boost/Takt, PERF-08 | Debug-Menü → CPU frequency/boost counter, 24/96-FLAC mit EQ, Display 1 min aus, dann an | Befund für PERF-08: bleibt es dauerhaft bei 216 MHz? |
| T8 | Library-Scan, F-13 | Datenbank → „Initialize Now“ (oder Crate-Sync mit vielen geänderten Dateien), `health.log` „scanning X s“; Playlist-Datei am Mac anfassen → „tags of N songs … read in X ms“ | Scan-Schritt ca. 25 % kürzer, Playlist-Tags ca. 35 % |
| T9 | Cover-Dekodierzeit, PERF-04 | `test_core_jpeg` und `test_resize` auf einem 300x300-Cover; mit `health.log` „covers: … decoded in X ms“ vergleichen | klärt die Ursache von 200 ms |
| T10 | Spulen, F-10 | Now Playing, FF bis zum Songende halten, loslassen (mehrere Songs) | nächster Song beginnt, kein Rücksprung |
| T11 | Night Mode, F-06/F-24 | Night Mode an (Zeitplan), Nachtlautstärke 60 %, iPod aus/an, Settings → Volume Limit ansehen | vorher: 95 % bzw. +6 dB; nachher: wie eingestellt |
| T12 | USB-Schreiben, F-01/F-07 | 1–2 GB über USB kopieren, `sync`, auswerfen, per SHA-1 prüfen wie im Write-Behind-Test | alle Dateien gleich, kein Fehler im `health.log` |
| T13 | Dircache, F-08 | nach dem Fix normal benutzen: mehrere Playlists speichern/löschen, Bookmarks, Sync + Update | kein Absturz/Panic-Record |

## Zur Entscheidung

Die Fixes für Phase 4 (Branch `review-fixes`, ein Commit je Fix) habe ich in drei Gruppen
vorgeschlagen:
1. **Empfohlen, klein und sicher:** F-08, F-02, F-04, F-05, F-06, F-24, F-14, F-10, F-25, F-27,
   dazu `0137ea5889`, `cc41dd21c1`, `437737913f`, `e9d0a21605`, `bae8e18e1a`.
2. **Empfohlen, größer bzw. von Hand portiert:** F-01 (`94313491ab`), F-07, F-12, F-26 + F-28
   (Absturzschutz für Bibliotheks- und Playlist-Cover, gemeinsam), PERF-01, PERF-05.
3. **Erst nach Messung bzw. deiner ausdrücklichen Entscheidung:** F-03 (Journal-Umbau im
   gemeinsamen Code), PERF-03, PERF-04, PERF-06, PERF-07, PERF-08 (Takt/Spannung: nur mit
   ausdrücklichem OK).
