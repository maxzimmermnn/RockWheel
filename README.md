# RockWheel for the iPod classic

This fork ports [RockWheel](https://github.com/ssarkisy/RockWheel) to the iPod classic (Rockbox target `ipod6g`, Samsung S5L8702). RockWheel itself is built for the iPod Video and iPod Photo. The port lives on the [`ipod6g`](https://github.com/maxzimmermnn/RockWheel/tree/ipod6g) branch. It runs on an iPod classic 7G with a 512 GB iFlash card and about 4,000 songs, and every change was tested in the `ipod6g` simulator first.

This is an unofficial port. The RockWheel app and `install.sh` don't know the classic: don't use them on one. See [Install on an iPod classic](#install-on-an-ipod-classic).

<img src="docs/ipod6g-screenshots/02-main-menu.png" width="320" alt="The main menu on the iPod classic"> <img src="docs/ipod6g-screenshots/04-cover-flow.png" width="320" alt="Cover Flow on the iPod classic">

<img src="docs/ipod6g-screenshots/08-now-playing.png" width="320" alt="Now Playing"> <img src="docs/ipod6g-screenshots/27-playlist-tracks-in-own-view.png" width="320" alt="A playlist with songs from inside and outside the library, the speaker on the one playing">

### What works on the classic

- **Cover Flow** with kinetic scrolling, from embedded artwork or cover files in the album folder. On the classic it is timed by the S5L8702's 1 MHz timer, and the top and bottom edges of tilted covers are smoothed.
- **The whole RockWheel interface**: menus, themes (Classic, Modern, Neo, Dieter, dark variants), fonts, icons, album headers, Now Playing with colors taken from the cover, Night Shift, the USB screen.
- **Synced lyrics** from `.lrc` files, MP3 tags and, new on the classic, FLAC `LYRICS`/`UNSYNCEDLYRICS` tags.
- **EQ presets**, the RAM database, precomputed covers and colors during the library update, and journaled library updates. The library holds up to 65,000 songs.
- **USB write-behind**: copying to the iPod is about 24% faster (9.1 instead of 7.4 MB/s, measured with 1.3 GB in 2,022 files, every file checked by SHA-1 afterwards).

### How it differs from RockWheel on the Video

- **No Finder or iTunes sync.** Music is copied onto the disk as files (FLAC with ReplayGain tags, for example), and RockWheel builds its library from their tags. iTunesDB, ArtworkDB, Play Counts, SysInfoExtended and the Apple USB identity are switched off. The first library is built by itself at boot and after USB, without "Initialize Now". **Sound Check** reads the ReplayGain tags (lowering only, as RockWheel does).
- **Playlists** are the `.m3u8` files in `/Playlists`, all at the top level: there is no "Unsynced" folder. A playlist can name songs outside the library, such as those in a folder with a `database.ignore`. They show up in the playlist's own view in file order, with title and artist from their tags, and with covers made on the iPod from their embedded JPEGs: in the rows, in the header's collage and on the playlist's tile. Tags are read once per playlist; covers are made once per album while the list rests and kept for every playlist. PNG and progressive JPEG covers show a "?".
- **Cover Flow keeps playing** when opened. The default of *Pause in Cover Flow* is off; the setting stays.
- **Pop-ups** such as "Loading" sit on a dark, rounded plaque in Classic and Modern.
- **Volume** has its own step table for the classic's CS42L55 codec. The Video's table made the volume drop by up to 18 dB at every 5% mark.
- **Disks with 4 KB sectors**, as the iFlash adapters report them, are supported. The covers cache is aligned to them, and the file-system crash test (`tools/fstest`) passes with 4096-byte sectors.
- **Not ported**: Ask/Charge on USB and the charging screen, Idle Sleep, the hang catcher and other parts that depend on PortalPlayer hardware or on the Apple USB identity. The About screen shows "iPod" without a serial number or model. All of Rockbox's plugins are included.

Everything specific to the classic sits behind `HAVE_RW_...` feature macros in [`firmware/export/config/ipod6g.h`](firmware/export/config/ipod6g.h). The `ipodvideo` build stays byte-identical to upstream's, apart from version strings; this was checked after every change.

### Build

You need the Rockbox ARM toolchain (`tools/rockboxdev.sh --target=a --prefix=$HOME/rockbox-toolchain`; on macOS with gnu-sed, coreutils, texinfo, automake and make from Homebrew).

```sh
export PATH="$HOME/rockbox-toolchain/bin:$PATH"
mkdir build-ipod6g && cd build-ipod6g
../tools/configure --target=ipod6g --type=n
make -j10 && make zip                # rockbox.zip, only .rockbox/

# Simulator (SDL2)
mkdir build-sim-ipod6g && cd build-sim-ipod6g
../tools/configure --target=ipod6g --type=s
make -j10 && make fullinstall && ./rockboxui
```

### Install on an iPod classic

The iPod needs the regular Rockbox bootloader for the iPod classic already installed. This fork doesn't build or change a bootloader: it only replaces the `.rockbox` folder.

1. Connect the iPod. In Rockbox it appears as a USB disk; otherwise hold Menu and Select until it restarts, then Select and Play for Disk Mode.
2. Copy the iPod's `.rockbox` folder to your computer as a backup.
3. Delete `.rockbox` on the iPod and unzip `rockbox.zip` into the root of the iPod's disk. Your music and playlists stay where they are. On a Mac, delete the `._*` files macOS adds.
4. Eject and unplug. On the first start, choose a language; "Updating Library" then reads your songs, covers and colors (about 3.5 minutes for 4,000 songs on an iFlash).

To go back, copy your backup over `.rockbox`, or start with the Hold switch on to boot Apple's firmware.

### Known limits

- Paths longer than 260 bytes aren't added to the library (Rockbox's `MAX_PATH`), and one such path makes the quick library check after USB fall back to a full scan.
- PNG and progressive JPEG covers can't be shown by the iPod itself. A baseline `cover.jpg` in the album folder is used instead.
- Emoji in titles show as boxes.

The full port log, with decisions, test results and device measurements, is in [PORTING.md](PORTING.md) (in German). All credit for RockWheel goes to its author and the projects listed under [Credits and license](#credits-and-license).

---

*The rest of this README is upstream's and describes RockWheel on the iPod Video and iPod Photo. Its download links and installer are for those models only.*

![RockWheel 2.2 for iPod Video and iPod Photo](docs/images/banner-2.2.png)

<a href="https://github.com/sponsors/ssarkisy"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/sponsor-dark.svg"><img src="docs/images/sponsor-light.svg" alt="Sponsor" width="104" height="32"></picture></a> <a href="https://buymeacoffee.com/sarkisian"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/coffee-dark.svg"><img src="docs/images/coffee-light.svg" alt="Buy me a coffee" width="158" height="32"></picture></a>

**Supporters: u/Bauhaus0, ArmstRNG, Ryan Muniz, Martina Cadi, u/mrstorey, u/armanverma**<br>
Thank you for your donations! They help me keep the project going.

RockWheel is free firmware for the iPod Video and iPod Photo. Everything on it is fast: menus, Cover Flow, album covers, starting a song, library updates and copying music over USB.

It feels like the iPod you remember. The main menu looks like Apple's, the click wheel works the same way, and you keep syncing with Finder or iTunes. It also adds things your iPod never had: Cover Flow, FLAC and other formats, lyrics that follow the song and a dark theme.

A free app for Mac, Windows and Linux installs RockWheel and keeps it up to date. Apple's firmware stays on the iPod, so you can still start it whenever you like.

**[Download for Mac](https://github.com/ssarkisy/RockWheel/releases/latest/download/RockWheel-mac.dmg) · [Download for Windows](https://github.com/ssarkisy/RockWheel/releases/latest/download/RockWheel-windows-setup.exe) · [Download for Linux](https://github.com/ssarkisy/RockWheel/releases/latest/download/RockWheel-linux-x86_64.AppImage)** · [Which iPods](#supported-ipods)

<img src="docs/screenshots/2.2/home-playing.png" width="320" alt="The main menu with the playing album's cover beside it"> <img src="docs/screenshots/2.2/now-playing.png" width="320" alt="Now Playing with the cover, the song's details and a FLAC 16/44.1 line">

<img src="docs/screenshots/2.2/album.png" width="320" alt="An album in Albums, with its cover, year and tracks"> <img src="docs/screenshots/2.2/up-next.png" width="320" alt="Up Next: two songs in the queue, then the next songs from the album">

<img src="docs/screenshots/2.2/dark-albums.png" width="320" alt="Albums with covers in Classic dark"> <img src="docs/screenshots/2.2/lyrics.png" width="320" alt="Live Lyrics with the line being sung in bold">

<img src="docs/screenshots/2.2/dieter-now-playing.png" width="320" alt="Now Playing in the Dieter theme, with a needle on a tuning scale"> <img src="docs/screenshots/2.2/neo-dark.png" width="320" alt="The main menu in Neo dark">

## Syncing with Finder and iTunes

RockWheel syncs with Finder on a Mac and iTunes on Windows, as Apple's firmware does.

Finder doesn't copy playlist folders to these iPods. To get yours, use the **Playlist folders** feature in the RockWheel desktop app. It reads the folders from Music on a Mac or iTunes on Windows, and they appear under Playlists after your next sync. Bring them over again whenever you rearrange them.

You can also sideload music by dragging a folder of FLAC, ALAC, AAC or MP3 files onto the iPod. RockWheel reads their tags and artwork and adds them to the same library as your synced music. Ratings and play counts for sideloaded music stay on the iPod. If a cover is a PNG or a progressive JPEG, the iPod can't show it on its own. Choose **Make Covers for Sideloaded Songs** in the app, and it prepares those covers for the iPod.

If synced covers go missing or look blurry, choose **Rebuild Synced Covers** in Settings and then sync. Finder can take more than one sync to bring every cover back. The iPod tells you when to sync again.

On Linux, you can sideload music the same way. Linux apps that sync iPods, such as Rhythmbox, write the iPod's library the way Finder does. I haven't tried them with RockWheel yet. [Sync on Linux](docs/advanced.md#sync-on-linux) has the details.

<img src="docs/screenshots/2.2/usb.png" width="320" alt="The iPod connected to the computer, with Connected and Eject before disconnecting on its screen"> <img src="docs/screenshots/2.2/updating-library.png" width="320" alt="Updating Library after you eject the iPod">

## Cover Flow

Apple's firmware for these iPods never had Cover Flow: it came later, with the iPod classic. On RockWheel you can flip through your synced and sideloaded albums together. To hear an album after the current song, hold Select on its cover and choose **Play Next**. Flick the wheel and the covers keep scrolling after you lift your thumb; rest your thumb on the wheel to stop. Albums are sorted by artist or by year. In Now Playing, press Select and Play together to jump to the playing album in Cover Flow.

<img src="docs/screenshots/2.2/cover-flow.png" width="320" alt="Cover Flow with Midnight FM by The Northern Lights in the middle"> <img src="docs/screenshots/2.2/cover-flow-album.png" width="320" alt="An album's songs opened from its cover in Cover Flow">

## Finding music

An artist's albums come in release order, and All Songs above them groups the songs by album. Songs can be sorted by name, artist, album or year, and Recently Added shows the albums you added last. To change the order of Albums, Songs, an artist's albums, Podcasts or Playlists, hold Select on any row and choose **Sort By**, or press Select and Play together.

Compilations have their own section, so artists who appear only on those records don't fill up your Artists list. To keep Artists as it was, turn Compilations off in Settings › Music Menu.

In Search, the wheel skips letters that wouldn't give you a match.

<img src="docs/screenshots/2.2/artists.png" width="320" alt="Artists, each with a cover and its number of albums and songs"> <img src="docs/screenshots/2.2/all-songs.png" width="320" alt="An artist's All Songs in Classic, each album's songs under a heading with its cover, year and number of songs">

<img src="docs/screenshots/2.2/search.png" width="320" alt="Typing HA finds a-ha under Artists, Hackney Diamonds under Albums and a song under Songs"> <img src="docs/screenshots/2.2/compilations.png" width="320" alt="Compilations with three soundtracks by various artists">

## Playlists and Up Next

If you're halfway through a playlist and feel like hearing a whole album, hold Select on the album and choose **Play Next**. RockWheel finishes the current song, plays the album, then picks up with the next song in your playlist. **Play Last** adds a song after the ones already queued. **Up Next** shows the queue and what follows it. You'll find it at the top of the Now Playing menu.

<img src="docs/screenshots/2.2/song-menu.png" width="320" alt="A song's menu with Play Next and Play Last at the top">

<img src="docs/screenshots/2.2/playlists.png" width="320" alt="Playlists with collages of their albums, a smart playlist and two folders"> <img src="docs/screenshots/2.2/playlist-songs.png" width="320" alt="A playlist's songs under its collage, with its length">

Give a song five stars on the iPod and it appears in your five-star smart playlist, even if you sideloaded the song. You can also make and name your own playlists on the iPod.

## Podcasts and audiobooks

Episodes and audiobooks can play up to twice as fast. You can sort shows by name or by their newest episode. Episodes you sideloaded can be deleted on the iPod, one at a time or all of a show's played episodes at once.

In Audiobooks, the books you've started appear first, with the listening time left in each. Choose **Resume** to pick up where you left off, even in a book split across several files.

<img src="docs/screenshots/2.2/now-playing-episode.png" width="320" alt="A podcast episode playing at 1.5×, with its chapter and the time left"> <img src="docs/screenshots/2.2/audiobook.png" width="320" alt="An audiobook's screen with Resume and its parts">

## Themes and Now Playing

Classic looks like Apple's own menus and Now Playing. Modern and Neo are flatter and use more color. Dieter shows your place in the song as a needle on a radio dial. Choose one in Settings › Appearance › Theme. In Classic and Neo, **Cover Colors** can take the background from the album cover. Neo can show Music in red, Podcasts in purple and Audiobooks in orange, as on a Mac. It can also use one of thirteen colors instead. Classic comes in the accent color you choose.

<img src="docs/screenshots/2.2/cover-fill-dark.png" width="320" alt="Classic Now Playing with a dark blue background taken from the album cover"> <img src="docs/screenshots/2.2/dieter-home.png" width="320" alt="The main menu in the Dieter theme, with the playing album's cover beside it">

When a song has timed lyrics, **Live Lyrics** highlights each line as it's sung. Set **Sound Check** to Albums and it uses the album gain in the files, so each album keeps its own balance between quiet and loud songs.

The equalizer has iTunes' presets, presets for some headphones and user presets. Make a new preset in the editor or copy AutoEq's files to the iPod. In the editor, hold Play to hear the music without the equalizer, at the same loudness.

<img src="docs/screenshots/2.2/equalizer.png" width="320" alt="The equalizer's editor with ten bands and their curve"> <img src="docs/screenshots/2.2/eq-presets.png" width="320" alt="My Presets with Custom, two folders and presets for several headphones">

**Pitch** plays your music faster and higher, or slower and lower, as on a turntable. It goes from 50 to 200%. Set it in Settings › Playback, or hold Select in Now Playing and choose Pitch. With **Pitch in Now Playing** on, Now Playing also gets a Pitch view. Podcasts and audiobooks keep their own speed.

Half-star ratings from your library show as half stars on the iPod. Turn on **Half Stars** in Settings › Appearance to give half stars with the wheel too.

Now Playing can show each song's format and bitrate, such as FLAC 16/44.1 at 950 kbps.

<img src="docs/screenshots/2.2/pitch.png" width="320" alt="Now Playing's Pitch view at 85%, with a tortoise and a hare at the ends of the bar"> <img src="docs/screenshots/2.2/half-stars.png" width="320" alt="Now Playing's rating view with four and a half stars">

## Settings and languages

**Battery Percentage** shows the battery level next to its icon, and **Wheel Sensitivity** sets how far you turn the wheel for each row. With **Brightness Shortcut** on, press Select and Menu together on most screens, then turn the wheel to set the brightness. The menus come in more than forty languages, and fonts for Korean, Japanese, Chinese, Hebrew, Arabic and Thai song titles are built in.

Settings › USB has three choices for when you connect the iPod to a computer: Sync, Charge Only and Ask Every Time.

<img src="docs/screenshots/2.2/settings.png" width="320" alt="Settings in sections, with a hint under the setting chosen">

## Cars, docks and the Radio Remote

Car stereos and docks made for the iPod can play your music from RockWheel. In a car that connects over USB, you browse your artists, albums and playlists on the car's screen. If your car only takes an iPhone, choose **iPhone Mode** in Settings › Car. It's experimental. If your car plays music from a USB stick, choose **USB Drive** there. A car that won't take an iPod then gets a plain USB drive after about four seconds. Your computer still sees an ordinary iPod in that mode.

I don't have a car to test with. David Codesido tested cars over USB in their own car, with their own version of the code. Since then, two users have played music from RockWheel in their cars, one in iPhone Mode and one in Standard. I check each change with a simulated car on my computer. If something doesn't work in your car or dock, please send me the `accessory.log` file from the iPod's `.rockbox` folder. It records what the car asked for, even if the car gave up early.

Plug in Apple's Radio Remote and **Radio** appears in the main menu.

<img src="docs/screenshots/2.2/radio.png" width="320" alt="The radio at 101.9 MHz, with favorites marked on the dial"> <img src="docs/screenshots/2.2/car-setting.png" width="320" alt="Settings › Car with Standard (iAP), iPhone Mode (iAP 2) and USB Drive, and the hint for Standard">

## Last.fm

Turn on **Send my plays to Last.fm** in the RockWheel desktop app on a Mac or Windows and sign in once. From then on, each time you connect the iPod to that computer, the app sends what you played, with the time you played it. Last.fm only takes plays from the last two weeks, so connect at least that often. Podcasts and audiobooks aren't sent, and plays are only logged while the iPod's clock is set.

## Dark theme

Every theme has a dark version, and your covers stand out against it. Turn on **Dark Theme** by holding Select in Now Playing, or in Settings › Appearance › Dark Theme.

<img src="docs/screenshots/2.2/dark-home.png" width="320" alt="The main menu in Classic dark, with the playing album beside it"> <img src="docs/screenshots/2.2/dieter-dark.png" width="320" alt="Now Playing in Dieter dark">

## Night Mode

If you listen in bed, **Night Mode** can switch to the dark theme, dim and warm the screen, silence the wheel's clicks and lower the volume limit. Turn it on by hand, or set it to Automatic with your night hours.

**Night Shift** makes the screen warmer and less blue, from 10 to 100%. Set it in Settings to keep it on all day.

<img src="docs/screenshots/2.2/night-mode.png" width="320" alt="Night Mode set to Automatic, with its night hours, dark theme, Night Shift at 40%, silent wheel and dim screen"> <img src="docs/screenshots/2.2/dark-now-playing.png" width="320" alt="Now Playing in the dark theme">

## Photos and Extras

Extras has five games: Brick, Solitaire, Jewels, Minesweeper and Blackjack. The app can add eight more.

<img src="docs/screenshots/2.2/photos.png" width="320" alt="Synced photos in a grid"> <img src="docs/screenshots/2.2/games.png" width="320" alt="Extras › Games with the five built-in games">

## Also

- Shuffle by album from the main menu (**Shuffle Albums**)
- Chapters in episodes, audiobooks and long mixes
- A cover that drifts beside the main menu (**Moving Cover**)
- Buttons that work while the screen is dark (**Wake Screen**)

## Coming from Rockbox

RockWheel keeps Rockbox's formats, its EQ and copying files straight onto the iPod. It adds Finder and iTunes sync, Apple's menus, and covers prepared in advance. On my iPod Video with RockWheel 1.4:

- lists scrolled at about 20 frames per second while MP3 played, where Rockbox managed 11;
- Songs opened in 0.21 s instead of 0.85 s, with 13,000 songs;
- a cover appeared 0.07–0.25 s after a track change, instead of 2–3 s.

[Performance measurements](docs/performance.md) has the rest. RockWheel uses its own four themes. Of Rockbox's plugins, it keeps Cover Flow, Photos, the clock, the calendar, the stopwatch and the games.

## Good to know

- Apple's firmware stays on the iPod. To start it, slide the Hold switch on while the iPod starts. RockWheel doesn't play videos, so on the Video that's how you watch them. The iPod also starts Apple's firmware if Hold is on when it restarts after an update.
- Playlists you make on the iPod, On-The-Go included, stay on the iPod. Finder and iTunes don't import them.
- Your place in a podcast and the episodes you've finished stay on the iPod and don't reach Podcasts on the Mac.
- DRM-free iTunes purchases play. Copy-protected songs and audiobooks don't, and neither do Apple Music downloads.
- If RockWheel detects a freeze, it tells you on screen how to restart it. Please send me the `crash.log` it mentions.
- I haven't tested RockWheel in a car myself. If your car stereo or dock doesn't work with it, please send me the `accessory.log` it writes. If your car has an AUX input, you can also use the iPod's headphone jack or line out.
- On Linux, the app doesn't send plays to Last.fm or convert a Mac-formatted iPod yet.
- The app installs and updates RockWheel but doesn't remove it. To go back to Apple's firmware for good, use the command in [Removing RockWheel](docs/advanced.md#removing-rockwheel). You can also restore the iPod in Finder or iTunes, but that erases it.

## Supported iPods

| Model | Tested hardware |
| --- | --- |
| iPod Video (5th and 5.5th generation) | I use a 30 GB 5.5G with about 13,000 songs and a flash card (iFlash) in place of its hard drive. With the original hard drive, covers take longer to appear when the disk spins up, the battery runs down sooner and library updates take longer. The 60 and 80 GB models have more memory, and I haven't tested RockWheel on one yet. |
| iPod Photo, and the 4th-generation iPod with a color screen | Beta. Support for it is newer than for the Video, and so far I've tested it on a single 30 GB iPod Photo. At first it had its original hard drive, and now it has a 256 GB SD card in its place. |

I tested both models with Finder on macOS 26. On Windows, I've updated an iPod Video with the app and brought playlist folders over from iTunes. A first install, Last.fm and making covers haven't been tried on Windows yet, and neither has syncing an iPod Photo with iTunes. On Linux, I've installed RockWheel on my iPod Photo from a Steam Deck, with both the app and the script. The iPod Video hasn't been tried on Linux yet. [Tested setups](docs/advanced.md#tested-setups)

## Install

The RockWheel app recognizes your iPod and downloads the firmware for that model. On macOS 11 or later, open the disk image and drag RockWheel into Applications. On Windows 10 or 11 (64-bit), run the installer. On Linux, download the AppImage. Allow it to run as a program in the file's properties, then open it. The Linux app is for 64-bit Intel and AMD processors and needs a system no older than Ubuntu 22.04.

**[Download for Mac](https://github.com/ssarkisy/RockWheel/releases/latest/download/RockWheel-mac.dmg) · [Download for Windows](https://github.com/ssarkisy/RockWheel/releases/latest/download/RockWheel-windows-setup.exe) · [Download for Linux](https://github.com/ssarkisy/RockWheel/releases/latest/download/RockWheel-linux-x86_64.AppImage)**

The Windows installer isn't signed yet, so Windows SmartScreen may warn you the first time. Click **More info**, then **Run anyway**.

On a Steam Deck, switch to Desktop Mode. The app and the script need your account's password. A new Deck has none. To set one, open Konsole and type `passwd`. To connect the iPod's cable to the Deck, you need a USB-C adapter or a dock.

### Before your first install

- Sync once to save your ratings and play counts to your computer, and back up any files you sideloaded.
- The Video needs Apple's iPod software 1.3 and about 160 MB of free space. The Photo needs 1.2.1 and about 100 MB. Finder or iTunes shows the version on the iPod's page. If you need a newer one, choose **Update** there. Apple's software can't be updated from Linux, so use a Mac or a Windows PC for this step.
- RockWheel uses FAT32. A first install on a FAT32 iPod keeps your music, and an iPod set up with iTunes on Windows is already FAT32. **Converting a Mac-formatted iPod to FAT32 erases it.** On a Mac, the RockWheel app can do the conversion after you type `ERASE`. On Windows, use **Restore** in iTunes to convert a Mac-formatted iPod before you install. On Linux, neither the app nor the script converts it yet, so convert it on a Mac or a Windows PC first. The app tells you which format your iPod has before it changes anything.

### Install with the app

1. Connect the iPod, open the RockWheel app and choose **Install**. macOS and Linux ask for your password, and Windows asks for administrator permission. Before it writes the bootloader, the app backs up the part of the iPod it replaces and keeps that backup on your computer. It reads every file back to check it. If the iPod already has Rockbox, the app keeps Rockbox's folder and renames it to `.rockbox-old-` followed by the date. Your Rockbox settings stay in that folder.
2. Wait until the app says it has ejected the iPod, then unplug it. If it doesn't restart by itself, hold Menu and Select until it does.
3. Connect it again and choose **Sync** in Finder or iTunes. Don't choose Restore: that erases the iPod and removes RockWheel. When the sync is done, eject and unplug the iPod. Your music is ready once Updating Library finishes. On Linux, copy your music to the iPod in your file manager instead, or try an app that syncs iPods (see [Sync on Linux](docs/advanced.md#sync-on-linux)).

For future updates, connect your iPod and choose **Update** in the app. Your settings, ratings, play counts and playback positions carry over. If you're coming from 1.4.1, read Before you update in the [2.0 release notes](https://github.com/ssarkisy/RockWheel/releases/tag/v2.0.0), because the wheel, the queue and Artists work a little differently.

In **Options** you can add eight games from Rockbox: Rockblox, 2048, Sudoku, Sokoban, Reversi, Space Rocks, Bubbles and Clix. The **Covers** card there tells you whether any covers are missing and what brings them back.

<img src="docs/screenshots/2.2/app-options.png" width="720" alt="The RockWheel app with an iPod connected, an update ready, and Options with the Covers card beside it">

### Install with a script

If you prefer a terminal, a script does the same install. Connect the iPod and paste one line.

On a Mac or on Linux, in a terminal:

```sh
/bin/bash -c "$(curl -fsSL https://raw.githubusercontent.com/ssarkisy/RockWheel/main/install.sh)"
```

If your Linux system has no curl, as on a new Ubuntu desktop, use wget instead:

```sh
/bin/bash -c "$(wget -qO- https://raw.githubusercontent.com/ssarkisy/RockWheel/main/install.sh)"
```

On Windows, in PowerShell, not as administrator:

```powershell
irm https://raw.githubusercontent.com/ssarkisy/RockWheel/main/install.ps1 | iex
```

The script finds the iPod, downloads and checks the files for its model, installs the bootloader if needed, copies the firmware and ejects the iPod. macOS and Linux ask for your password, and Windows asks for administrator permission. On a Mac, the script can also convert a Mac-formatted iPod after you type `ERASE`. It asks whether to add the extra games. After the install, sync as in step 3 above. To update later, run the same line again. The script's options are in the [advanced guide](docs/advanced.md#script-options).

[Advanced guide](docs/advanced.md) · [Removing RockWheel](docs/advanced.md#removing-rockwheel) · [Report a problem](https://github.com/ssarkisy/RockWheel/issues)

## Credits and license

RockWheel is based on [Rockbox](https://www.rockbox.org). It includes fixes and the ALAC decoder's assembly code from [PodBox](https://github.com/anthonyfletcher/podbox), and reliability ideas from [ProkBox5g](https://github.com/prokbox/prokbox5g). The equalizer editor follows PodBox's design, and its curve uses PodBox's math. Support for cars over USB comes from David Codesido's [work on RockWheel](https://github.com/ssarkisy/RockWheel/pull/27). iPhone Mode is built on PodBox's iAP2 code.

The firmware is licensed under the GNU General Public License, version 2 or later. The installer uses version 3 or later of the same license. [Firmware license](LICENSE) · [Installer source and license](https://github.com/ssarkisy/RockWheel-Installer) · [Theme and font credits](themes/README.md)

The firmware screenshots come from the iPod Video simulator.

RockWheel is an independent project. Apple, iPod, iTunes and Finder are trademarks of Apple Inc.
