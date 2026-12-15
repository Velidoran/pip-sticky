# Pip

Pip is firmware for Seeed's [reTerminal Sticky](https://www.seeedstudio.com/sticky/playground/firmware/),
the e-paper ESP32-S3 handheld. An original little creature lives on the home
screen. Around it is a set of everyday tools: a focus timer, notes and lists
with voice notes, an e-book reader, pictures, Sudoku, a life counter, indoor
and outdoor weather, and Wi-Fi and nearby-device tools. A web page served by
Pip itself (the *phone page*) lets you add books, pictures and notes from a
phone or computer on your Wi-Fi.

**Status: 0.9.0, experimental.** It's tested on one Sticky. Expect rough
edges, and please report them in the issue tracker.

**Displays:** Stickies ship with one of two display controllers, SSD1677 or
SSD2677, and Pip detects which at start-up.
- **SSD1677:** tested.
- **SSD2677:** uses the driver from Sticky Bunny, built on Seeed's reference
  code, but hasn't been tested with Pip yet. If yours is one (the serial log
  says "panel: SSD2677"), please report how it goes.

## What it does

- **Companion:** Pip, with moods, reactions, a journal of what you've done
  together, and outfits for holidays and your birthday.
- **Tools:**
  - **Notes:** lists with tick boxes, and notes, edited on the phone page.
    Voice notes are recorded on Pip and optionally turned into text, and
    "add milk to the shopping list" becomes a list item.
  - **Reader:** DRM-free EPUB and plain-text books from the microSD card, with
    chapters, bookmarks, four text sizes and covers.
  - **Images:** pictures you send from the phone page, shown full screen or as
    the sleep screen, changing at each sleep, hourly or daily if you like.
  - **Environment:** the indoor temperature and humidity from Pip's own sensor,
    the past day as a chart, and a forecast for a place you choose.
  - **Focus:** a timer with breaks; Pip keeps you company and chimes at the
    end.
  - **Journal:** a timeline of focus sessions, voice notes, games, networks
    and Pips met.
  - **Sudoku:** 300 puzzles at three levels, with pencil marks and undo.
  - **Life counter:** for 2 to 4 players. Tap a side for 1, hold it a second
    for 10 (Pip beeps).
  - **Wi-Fi:** a survey of nearby networks, a connection test, and a
    listen-only monitor (below).
  - **Nearby:** meet other Pips over Bluetooth, if both choose to be visible.
- **The screen:** Pip starts upright, as Seeed's own firmware does. Settings →
  Screen turns it to landscape, or either way round.

## Installing

### From the Sticky Playground

Once Pip is listed, open its card on the
[Sticky Playground](https://www.seeedstudio.com/sticky/playground/firmware/),
connect the Sticky by USB, and choose **Flash Now** (desktop Chrome or Edge).

### From a release build

Before replacing your current firmware, you can keep a copy of the whole flash:
`tools/backup_stock_flash.sh` reads it (read-only) with `esptool`.

Then write the four files at these offsets (32 MB flash, DIO, 80 MHz):

```bash
esptool.py --chip esp32s3 -b 460800 write_flash --flash_mode dio --flash_size 32MB --flash_freq 80m \
  0x0 bootloader.bin 0x8000 partition-table.bin 0xf000 ota_data_initial.bin 0x20000 pip_firmware.bin
```

Always include `ota_data_initial.bin`. Without it, a Sticky whose last update
booted the second app slot keeps running the old firmware.

### Going back

Install Seeed's official firmware from the Sticky Playground at any time, or
write your own backup back with `esptool.py write_flash 0x0 <backup>`. A full
install erases Pip's notes and settings; make a backup on the phone page
first if you want to keep them.

## First steps

1. **Wi-Fi:** Settings → Wi-Fi → *Set up Wi-Fi*.
   - Pip starts its own setup hotspot. Scan the QR code on Pip's screen with
     your phone (or join the network shown), and the setup page opens.
     Otherwise go to `http://192.168.4.1`.
   - Enter your Wi-Fi and the PIN from Pip's screen.
   - Pip only works with **2.4 GHz** networks; the ESP32-S3 has no 5 GHz
     radio. It remembers up to four networks.
2. **The phone page:** Settings → Phone page → *Open*. Scan its QR code, or go
   to `http://pip.local`, and enter the PIN from Pip's screen. On Android,
   `pip.local` often doesn't resolve, so use the QR code or the numeric
   address. The page closes after 10 quiet minutes. It can:
   - edit notes and lists;
   - send and delete books and pictures;
   - play, download and delete voice notes;
   - set the weather place, the time zone and your birthday;
   - download Wi-Fi captures;
   - make or restore a backup;
   - install a firmware update.
3. **A microSD card** (FAT32) holds books, pictures, voice notes and
   captures. Books can also be copied to `pip/books` on the card directly.

## Controls

The buttons follow Seeed's own firmware:

| Action | Does |
| --- | --- |
| Press OK | Press the highlighted item; with nothing highlighted, go home to Pip |
| Hold OK | Record a voice note until you let go (up to 2 minutes) |
| Press Up / Down | Move the highlight (in a book: turn the page) |
| Hold Up | Back |
| Hold Up and Down together (2 s) | Sleep |
| Any button | Wake |

Touch works everywhere: tap buttons and tiles, and swipe across the screen to
change tabs. Pip also sleeps after 3 idle minutes.

## Services Pip talks to

Pip works without the internet. With Wi-Fi it uses:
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
  - Your notes, books, pictures and settings stay on Pip and its card.
  - Backups hold your notes and settings, never Wi-Fi passwords or tokens.
  - Pip's serial log never shows network names, addresses, or other devices'
    names or IDs.
- **Encrypted Wi-Fi details:** Wi-Fi passwords and the transcription token are
  encrypted in flash with a key held in the chip's eFuses.
  - **That key is permanent.** The first time you save Wi-Fi details, Pip
    burns it into eFuse `BLOCK_KEY5`, and it can't be removed.
  - Other firmware, Seeed's included, still installs and runs afterwards.
  - If that eFuse block already holds another key, Pip leaves it alone and its
    Wi-Fi features stay off.
- **The phone page** is open only while you've started it, on your own
  network, and needs the PIN from Pip's screen. Firmware updates through it
  are **not signed**: anyone with the PIN can install firmware. Only open it
  on networks you trust.
- **The Wi-Fi tool's Listen view is passive.** Pip's radio receives only: it
  counts frames already in the air (busy channels, disconnects, handshakes)
  and can record them to a PCAP file on the card for Wireshark. It never
  transmits while listening. Recordings can contain other people's traffic:
  only monitor networks you're entitled to, and check your local law. While
  listening, Pip also recognises Pwnagotchi devices from their beacons.
- **Nearby is opt-in.** Pip advertises over Bluetooth only while you've
  turned *Visible* on in the Nearby tool. It sends a random ID, which *New
  identity* replaces.

## Building from source

Pip builds with **ESP-IDF v5.4.4**:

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

**Updating a running Pip** needs no cable. Install a new `pip_firmware.bin`
from the phone page, or put it in `pip/update` on the card and restart Pip. A
build that fails to start rolls back to the previous one.

## License

Pip's own code is MIT-licensed (see [`LICENSE`](LICENSE)). The bundled
third-party code and fonts keep their own licenses, listed in
[`firmware/THIRD_PARTY.md`](firmware/THIRD_PARTY.md). Pip isn't made or
endorsed by Seeed Studio.
