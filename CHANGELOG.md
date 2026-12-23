# Changes

Pip is experimental firmware, tested on one reTerminal Sticky.

## 0.10.0 (2026-12-23)

Updating from 0.9.0 keeps your notes, settings and journal. The
[README](README.md#updating-from-090) says how, without a cable.

### New

- **A guided start.** A new Pip asks for a name, which way up you hold it and
  your Wi-Fi, then shows its buttons. One visit to the setup page takes the
  Wi-Fi, your town, the time zone and a name. On a Pip you already have, it's
  under Settings → About → *Welcome again*.
- **Your own name for Pip,** from the welcome, the setup page or the phone
  page.
- **A useful sleep screen:** the date, the day's forecast and one pinned list
  or note. It moves on to the new day at midnight. The forecast lasts three
  days without waking.
- **Continue reading** on the home screen opens your book where you left it.
- **The time and date** on the home screen.
- **Tiles that say something:** how many notes, how far into the book, the
  temperature inside.
- **Settings → Sound and sleep:** chimes on or off, and sleep after 1, 3 or
  10 idle minutes.

### Fixed

- **Long notes are no longer lost.** 0.9.0 could lose them all once they passed
  64 KB together. A record that can't be read is now set aside, not
  overwritten.
- A focus session started after a flat battery is kept.
- What Pip says after a voice note no longer has question marks in it.
- The Journal and the Wi-Fi survey read properly with Pip upright.
- A °C/°F change on the setup page counts without a town.
- Capturing one network records the one you tapped, and says why when a
  capture can't start.
- Damaged memory: Pip asks before erasing anything, where it used to erase by
  itself.

### Safer

- The phone page's PIN can't be guessed for hours: five wrong tries end it, and
  after three PINs the page closes.
- *New identity* in Nearby changes the Bluetooth address too, not only the ID.
- The setup page answers only phones on Pip's own hotspot.
- A stuck or slow connection no longer keeps the phone page open or Pip awake.
- Bluetooth stops when nothing is using it.
- The serial log no longer says which occasion a holiday tune is for. In 0.9.0
  it gave away a birthday on the day.

### Known limits

- Displays with the SSD2677 controller are detected but untested.
- Firmware updates aren't signed.
- On its hatch day, a new Pip's short tune can end up in a voice note you're
  recording at that moment.

## 0.9.0 (2026-12-15)

The first public version.
