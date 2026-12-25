<p align="center">
  <img src="media/banner.png" alt="Blip: a little creature who lives on your reTerminal Sticky, with a real toolkit around it" width="100%">
</p>

<p align="center">
  <a href="https://www.seeedstudio.com/sticky/playground/blip/"><b>Sticky Playground</b></a> ·
  <a href="https://github.com/Velidoran/pip-sticky/releases/latest"><b>Download</b></a> ·
  <a href="#meet-blip">Meet Blip</a> ·
  <a href="#the-toolkit">The toolkit</a> ·
  <a href="#install">Install</a> ·
  <a href="#privacy-and-security">Privacy</a> ·
  <a href="#building-from-source">Build</a>
</p>

<p align="center">
  <a href="CHANGELOG.md"><img alt="Firmware 0.11.0, experimental" src="https://img.shields.io/badge/firmware-0.11.0_experimental-3d3d3a?style=flat-square"></a>
  <img alt="For the reTerminal Sticky" src="https://img.shields.io/badge/for-reTerminal_Sticky-3d3d3a?style=flat-square">
  <img alt="ESP32-S3" src="https://img.shields.io/badge/MCU-ESP32--S3-3d3d3a?style=flat-square">
  <img alt="ESP-IDF v5.4.4" src="https://img.shields.io/badge/ESP--IDF-v5.4.4-3d3d3a?style=flat-square">
  <a href="LICENSE"><img alt="MIT license" src="https://img.shields.io/badge/license-MIT-3d3d3a?style=flat-square"></a>
</p>

Blip is firmware for Seeed's [reTerminal Sticky](https://www.seeedstudio.com/sticky/),
the pocket-sized e-paper ESP32-S3 board. An original little creature lives on
the home screen: it has moods, notices what you do, keeps a journal of your
days together and dresses up for the holidays. Around it is a real toolkit:
a book reader, lists you can talk to, a focus timer, the weather, games, and a
set of Wi-Fi and Bluetooth tools that only listen.

No app, no account and no cloud. Your phone talks to a page Blip serves on your
own Wi-Fi, and voice notes go to your own transcription server.

*Blip was called Pip up to 0.10.0. This repository, the code, `pip_firmware.bin`
and the card's `pip` folder keep the old name, so updates and your files carry
on working.*

## Why Blip

- **A companion, not a mascot.** Blip's mood follows your day: tickle it, focus
  with it, solve a Sudoku. Leave it for a week and it's glad you're back,
  never sulking. No guilt, no dying pet.
- **It dresses up.** Ten occasions, your birthday and Blip's own hatch day
  among them: a garland, a little outfit, a countdown in the days before and a
  short jingle on the day. It sleeps under a patchwork quilt, in four grays.
- **Lists you can talk to.** Hold OK and say *"add milk and eggs to the
  shopping list"*. Blip records offline, your own Whisper server writes it
  down, and the items land on the list, ready to tick off.
- **A pocket Wi-Fi lab that only listens.** Survey every channel, check a
  connection step by step, or watch the air: busy channels, disconnect floods
  and handshakes, saved as PCAP files that open in Wireshark. Blip never
  transmits while it listens.
- **Blip meets Blip.** Two Blips that see each other over Bluetooth say hello and
  remember each other. Blip also recognizes Pwnagotchis from their beacons.
- **Useful while it sleeps.** The sleep screen shows the date, the day's
  forecast and one list or note you've pinned, and moves on to the new day by
  itself at midnight. Or show your own photos, or the cover of your book.
- **Made for e-paper.** Fast partial refreshes while you work, and a clean
  refresh when you stop.

## Meet Blip

<table>
  <tr>
    <td align="center" width="25%"><img src="media/blip-on-sticky.jpg" alt="Blip on a real reTerminal Sticky, in its winter scarf between a tree and a snowman" width="200"></td>
    <td align="center" width="25%"><img src="media/screens/companion.png" alt="Blip's home screen: Blip looking proud, saying it was fun, with Start focus and Quick note" width="200"></td>
    <td align="center" width="25%"><img src="media/outfits.png" alt="Blip's outfits taking turns: a party hat, New Year's, Valentine's Day, St. Patrick's Day, Easter, the Fourth of July, Halloween, Thanksgiving, the winter holidays and its hatch day" width="200"></td>
    <td align="center" width="25%"><img src="media/screens/sleep.png" alt="The sleep screen: Blip snoozing under a patchwork quilt, under a moon and stars" width="200"></td>
  </tr>
  <tr>
    <td align="center"><sub>On a real Sticky</sub></td>
    <td align="center"><sub>Home: moods and reactions</sub></td>
    <td align="center"><sub>Ten outfits, your birthday included</sub></td>
    <td align="center"><sub>Asleep, in four grays</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="media/screens/welcome.png" alt="The first screen of a new Blip: Hi, I'm Blip, I just hatched, what would you like to call me, with six names to tap" width="200"></td>
    <td align="center"><img src="media/screens/continue-reading.png" alt="Blip's home screen with the time and date, and a Continue reading button for the book in progress" width="200"></td>
    <td align="center"><img src="media/screens/sleep-day.png" alt="The sleep screen with the date, the forecast and a pinned shopping list beside a small sleeping Blip" width="200"></td>
    <td align="center"><img src="media/screens/journal.png" alt="The Journal: a summary of your time together and a timeline of what happened" width="200"></td>
  </tr>
  <tr>
    <td align="center"><sub>The first run: give it a name</sub></td>
    <td align="center"><sub>The time, and your book</sub></td>
    <td align="center"><sub>Asleep: the day and a pinned list</sub></td>
    <td align="center"><sub>A journal of your days</sub></td>
  </tr>
</table>

Call it Blip, or name it yourself. It has a few traits of its own and a mood that drifts with what you do
together. It reacts when you tickle it, finish a focus session, solve a puzzle
or spot new networks, welcomes you back after time away, and keeps a
**Journal**: a
timeline of focus sessions, voice notes, games, and the networks and Blips it
has met.

## The toolkit

<table>
  <tr>
    <td align="center" width="25%"><img src="media/screens/reader-page.png" alt="A book page in the Reader, in a serif font" width="200"></td>
    <td align="center" width="25%"><img src="media/screens/reader-library.png" alt="The library: books with cover thumbnails and how far you've read" width="200"></td>
    <td align="center" width="25%"><img src="media/screens/notes-list.png" alt="A shopping list with tick boxes" width="200"></td>
    <td align="center" width="25%"><img src="media/screens/voice-note.png" alt="A voice note's text, with its items added to the Shopping list and an Undo button" width="200"></td>
  </tr>
  <tr>
    <td align="center"><sub><b>Reader:</b> EPUB and TXT, four sizes</sub></td>
    <td align="center"><sub>Covers, chapters and bookmarks</sub></td>
    <td align="center"><sub><b>Notes:</b> lists and notes</sub></td>
    <td align="center"><sub>A voice note, added to a list</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="media/screens/focus.png" alt="The focus timer: 22 minutes left, with Blip concentrating" width="200"></td>
    <td align="center"><img src="media/screens/environment.png" alt="Environment: indoor temperature and humidity, and the outdoor forecast" width="200"></td>
    <td align="center"><img src="media/screens/sudoku.png" alt="A Sudoku board with a number pad, pencil marks and undo" width="200"></td>
    <td align="center"><img src="media/screens/life-counter.png" alt="The life counter for two players, facing each other" width="200"></td>
  </tr>
  <tr>
    <td align="center"><sub><b>Focus:</b> Blip keeps you company</sub></td>
    <td align="center"><sub><b>Environment:</b> indoors and out</sub></td>
    <td align="center"><sub><b>Sudoku:</b> 300 graded puzzles</sub></td>
    <td align="center"><sub><b>Life counter:</b> 2 to 4 players</sub></td>
  </tr>
</table>

- **Reader:** DRM-free EPUB and plain-text books from the microSD card, with
  chapters, bookmarks, four text sizes and covers. Your place is kept for
  every book, and *Continue reading* on the home screen goes straight back.
- **Notes:** lists with tick boxes, and notes, edited on the phone page or
  filled by voice. Hold OK on most screens to record a voice note. Pin one
  list or note to show it while Blip sleeps.
- **Images:** pictures you send from the phone page, shown full screen or as
  the sleep screen, changing at each sleep, hourly or daily if you like.
- **Environment:** the temperature and humidity from Blip's own sensor, the
  past day as a chart, and a forecast for the place you choose.
- **Focus:** a timer with breaks, which chimes at the end.
- **Sudoku:** 300 puzzles at three levels, each checked for a single solution
  and graded by the techniques it needs, with pencil marks and undo.
- **Life counter:** for 2 to 4 players around a table, with several fingers at
  once. Tap a side for 1, hold it a second for 10.

### Wi-Fi and nearby

<table>
  <tr>
    <td align="center" width="25%"><img src="media/screens/wifi-listen.png" alt="The Listen view: a bar chart of activity on channels 1 to 11, with deauth, handshake and Pwnagotchi counts" width="200"></td>
    <td align="center" width="25%"><img src="media/screens/wifi-connection.png" alt="The connection check: join, address, names, router, internet and sign-in steps, and the signal" width="200"></td>
    <td align="center" width="25%"><img src="media/screens/wifi-nearby.png" alt="Nearby networks with channel, signal and security, and which are new to Blip" width="200"></td>
    <td align="center" width="25%"><img src="media/screens/nearby.png" alt="The Nearby tool: Blip's identity, Visible on, and the Blips and Pwnagotchi it has met" width="200"></td>
  </tr>
  <tr>
    <td align="center"><sub><b>Listen:</b> the air, channel by channel</sub></td>
    <td align="center"><sub><b>Connection:</b> step by step</sub></td>
    <td align="center"><sub><b>Nearby networks</b></sub></td>
    <td align="center"><sub><b>Nearby:</b> Blips met</sub></td>
  </tr>
</table>

- **Nearby networks:** a survey of every channel, with signal and security,
  marking the networks new to Blip.
- **Connection:** joins your network and checks each step: the join, the
  address, name lookups, the router, the internet and any sign-in page, then
  watches the signal for a minute.
- **Listen:** Blip's radio receives only. It charts how busy each channel is,
  counts disconnects (and flags floods of them) and WPA handshakes, and can
  record what it hears to a PCAP file on the card for Wireshark. While
  listening it also recognizes Pwnagotchis from their beacons.
- **Nearby:** if you turn *Visible* on, Blip advertises a random ID over
  Bluetooth. *Look around* finds other Blips; two visible Blips say hello and
  are marked as having met each other.

Only 2.4 GHz: the ESP32-S3 has no 5 GHz radio.

### The phone page and settings

<table>
  <tr>
    <td align="center" width="25%"><img src="media/screens/phone-page.png" alt="The phone page screen: a QR code, the address and the PIN" width="200"></td>
    <td align="center" width="25%"><img src="media/screens/wifi-setup.png" alt="Wi-Fi setup: a QR code to join Blip's own hotspot, and a PIN" width="200"></td>
    <td align="center" width="25%"><img src="media/screens/tools.png" alt="The Tools grid: Notes, Reader, Images, Environment, Focus, Journal, Sudoku, Life counter, Wi-Fi and Nearby" width="200"></td>
    <td align="center" width="25%"><img src="media/screens/settings.png" alt="Settings as a list: Wi-Fi, Clock, Screen, Sound and sleep, Voice notes, Phone page and About" width="200"></td>
  </tr>
  <tr>
    <td align="center"><sub>Scan, enter the PIN, done</sub></td>
    <td align="center"><sub>Setup through Blip's own hotspot</sub></td>
    <td align="center"><sub>Ten tools</sub></td>
    <td align="center"><sub>Settings as a simple list</sub></td>
  </tr>
</table>

Blip serves a page on your own Wi-Fi while you ask it to. Scan the QR code on
Blip's screen and enter the PIN, and from your phone or computer you can:
- edit notes and lists, pin one to the sleep screen, and turn voice notes into
  list items;
- send books, and send pictures, which your browser crops and dithers to
  Blip's four grays first;
- play, download and delete voice notes;
- set the weather place, the time zone, your birthday and Blip's name;
- download Wi-Fi captures;
- make or restore a backup;
- install a firmware update.

Every screen above is drawn by Blip's own firmware code, built for Linux by
[`host/`](host/) and rendered to PNG, then framed by
[`tools/readme_media.py`](tools/readme_media.py).

## Install

**Status: 0.11.0, experimental.** It's tested on one Sticky. Expect rough
edges, and please report them in the [issue tracker](https://github.com/Velidoran/pip-sticky/issues).
What's new is in the [change list](CHANGELOG.md).

### From the Sticky Playground

For a first install. Open
[Blip on the Sticky Playground](https://www.seeedstudio.com/sticky/playground/blip/),
connect the Sticky with a USB data cable, and choose **Connect & flash**
(desktop Chrome or Edge). New versions appear there after Seeed's review, so
the [latest release](https://github.com/Velidoran/pip-sticky/releases/latest)
can be newer.

**Already have a Blip or a Pip?** Update from the phone page instead. The
Playground writes one whole image, which clears the saved Wi-Fi, the
transcription token, the weather town, the time zone and your birthday. The
pet, its journal, your notes and the card's files stay, unless you choose
*Erase flash + flash*.

### Updating from 0.9.0 or 0.10.0

No cable needed, and it keeps its name, notes, settings and journal:
1. Make a backup on the phone page first, to be safe.
2. Download `pip_firmware.bin` from the
   [0.11.0 release](https://github.com/Velidoran/pip-sticky/releases/tag/v0.11.0).
3. Choose it beside **Firmware** on the phone page. It checks the file,
   restarts, and goes back to the old version if the new one doesn't start.

A pet named Pip stays Pip. To rename it, use the phone page. The phone page
itself moves from `http://pip.local` to `http://blip.local`.

If your notes are very long (more than about 60 KB in all) and you're on
0.9.0, update before adding more: 0.9.0 can lose them.

### With esptool

All four files are in the
[0.11.0 release](https://github.com/Velidoran/pip-sticky/releases/tag/v0.11.0),
with their SHA-256 sums.

Before replacing your current firmware, you can keep a copy of the whole flash:
`tools/backup_stock_flash.sh` reads it (read-only) with `esptool`.

Then write the four files at these offsets (32 MB flash, DIO, 80 MHz):

```bash
esptool.py --chip esp32s3 -b 460800 write_flash --flash_mode dio --flash_size 32MB --flash_freq 80m \
  0x0 bootloader.bin 0x8000 partition-table.bin 0xf000 ota_data_initial.bin 0x20000 pip_firmware.bin
```

Always include `ota_data_initial.bin`. Without it, a Sticky whose last update
booted the second app slot keeps running the old firmware.

### Displays

Stickies ship with one of two display controllers, SSD1677 or SSD2677, and Blip
detects which at start-up.
- **SSD1677:** tested.
- **SSD2677:** uses the driver from Sticky Bunny, built on Seeed's reference
  code, but hasn't been tested with Blip yet. If yours is one (the serial log
  says "panel: SSD2677"), please report how it goes.

### Going back

Install Seeed's official firmware from the Sticky Playground at any time, or
write your own backup back with `esptool.py write_flash 0x0 <backup>`. A full
install erases Blip's notes and settings; make a backup on the phone page
first if you want to keep them.

## First steps

A new Blip walks you through the start: its name, which way up you hold it,
Wi-Fi and the buttons. Every step can be skipped, and Settings → About →
*Welcome again* brings it back.

1. **Wi-Fi:** in the welcome, or later under Settings → Wi-Fi → *Set up Wi-Fi*.
   - Blip starts its own setup hotspot. Scan the QR code on Blip's screen with
     your phone (or join the network shown), and the setup page opens.
     Otherwise go to `http://192.168.4.1`.
   - Enter your Wi-Fi and the PIN from Blip's screen. The same page takes your
     town for the weather and a name for Blip, and sets the time zone from your
     phone.
   - Blip only works with **2.4 GHz** networks. It remembers up to four.
2. **The phone page:** Settings → Phone page → *Open*. Scan its QR code, or go
   to `http://blip.local`, and enter the PIN from Blip's screen. On Android,
   `blip.local` often doesn't resolve, so use the QR code or the numeric
   address. The page closes after 10 quiet minutes.
3. **A microSD card** (FAT32) holds books, pictures, voice notes and
   captures. Books can also be copied to `pip/books` on the card directly.
4. **Voice-note text (optional):** set up the small Whisper bridge in
   [`bridge/`](bridge/README.md) on a computer at home, then add its address
   and token under *Voice notes* on Blip's setup page.

## Controls

The buttons follow Seeed's own firmware:

| Action | Does |
| --- | --- |
| Press OK | Press the highlighted item; with nothing highlighted, go home to Blip |
| Hold OK | Record a voice note until you let go (up to 2 minutes) |
| Press Up / Down | Move the highlight (in a book: turn the page) |
| Hold Up | Back |
| Hold Up and Down together (2 s) | Sleep |
| Any button | Wake |

Touch works everywhere: tap buttons and tiles, and swipe across the screen to
change tabs. Blip starts upright, as Seeed's firmware does; Settings → Screen
turns it to landscape, or either way round. Blip also sleeps after 3 idle
minutes; Settings → Sound and sleep makes that 1 or 10, and turns the chimes
off.

## Services Blip talks to

Blip works without the internet. With Wi-Fi it uses:
- **`time.cloudflare.com`** to set its clock, at most once a day;
- **[Open-Meteo](https://open-meteo.com)** for the forecast and to look up
  places. Weather data by Open-Meteo.com, CC BY 4.0; their free API is for
  non-commercial use;
- **in the Wi-Fi tool's connection test only:** a ping to `1.1.1.1` and
  Mozilla's captive-portal check (`detectportal.firefox.com`);
- **for voice-note text, optionally:** your own transcription service. That's
  either the small Whisper bridge in [`bridge/`](bridge/README.md), run on a
  computer at home, or an OpenAI API key. Without one, voice notes still
  record and play; they just stay without text.

## Privacy and security

- **What's kept where:**
  - Your notes, books, pictures and settings stay on Blip and its card.
  - Backups hold your notes and settings, never Wi-Fi passwords or tokens.
  - Blip's serial log never shows network names, addresses, or other devices'
    names or IDs.
- **Encrypted Wi-Fi details:** Wi-Fi passwords and the transcription token are
  encrypted in flash with a key held in the chip's eFuses.
  - **That key is permanent.** The first time you save Wi-Fi details, Blip
    burns it into eFuse `BLOCK_KEY5`, and it can't be removed.
  - Other firmware, Seeed's included, still installs and runs afterwards.
  - If that eFuse block already holds another key, Blip leaves it alone and its
    Wi-Fi features stay off.
- **The phone page** is open only while you've started it, on your own
  network, and needs the PIN from Blip's screen. Five wrong tries end a PIN,
  and after three PINs the page closes. Firmware updates through it are **not
  signed**: anyone with the PIN can install firmware. Only open it on networks
  you trust.
- **A pinned list or note** can be read by anyone who sees the sleeping
  screen. Nothing shows there until you pin it.
- **The Wi-Fi tool's Listen view is passive.** Blip's radio receives only: it
  counts frames already in the air (busy channels, disconnects, handshakes)
  and can record them to a PCAP file on the card for Wireshark. It never
  transmits while listening. Recordings can contain other people's traffic:
  only monitor networks you're entitled to, and check your local law.
- **Nearby is opt-in.** Blip advertises over Bluetooth only while you've
  turned *Visible* on in the Nearby tool. It sends a random ID, which *New
  identity* replaces, together with the Bluetooth address.

## Under the hood

- **ESP-IDF v5.4.4 and C++17**, with Blip's own drivers for the panel, touch,
  buttons, sensor, clock, battery gauge, microphone and buzzer.
- **The UI and logic build on Linux too.** 33,000+ unit checks run there,
  clean under AddressSanitizer and UBSan, and the same code renders every
  screen to PNG.
- **Saves survive power cuts.** Every record is written to a new copy and
  swapped in. It held through 120 random resets and a battery run flat
  mid-save.
- **Updates roll back.** A new build that fails to start hands back to the
  previous one, whether it came from the phone page or the card.
- **Long sleeps.** Deep sleep draws about 0.4 mA by the battery gauge, and
  Blip wakes briefly every half hour to log the indoor climate.

What's verified on the device and what isn't: the Blip-to-Blip hello was tested
with a PC standing in for the second Blip, and Pwnagotchi recognition with
pwngrid, the program a Pwnagotchi uses for its beacons.

## Building from source

Blip builds with **ESP-IDF v5.4.4**:

```bash
. ~/esp/esp-idf-v5.4.4/export.sh
cd firmware
idf.py build
idf.py -p /dev/ttyACM0 flash
```

The settings come from `firmware/sdkconfig.defaults`, and managed components
are pinned in `firmware/dependencies.lock`.

**The host build** compiles the UI and logic for Linux, to run the tests and
render screens to PNG. It needs CMake, a C++17 compiler and zlib's development
files; libjpeg-turbo's are optional (book covers). It takes cJSON from the
ESP-IDF checkout:

```bash
cmake -S host -B host/build -DIDF_PATH=$IDF_PATH && cmake --build host/build -j
host/build/pip_tests
host/build/pip_render host/out
```

**Updating a running Blip** needs no cable. Install a new `pip_firmware.bin`
from the phone page, as above, or put it in `pip/update` on the card and
restart Blip. A build that fails to start rolls back to the previous one.

## License

Blip's own code is MIT-licensed (see [`LICENSE`](LICENSE)). The bundled
third-party code and fonts keep their own licenses, listed in
[`firmware/THIRD_PARTY.md`](firmware/THIRD_PARTY.md). Blip isn't made or
endorsed by Seeed Studio.
