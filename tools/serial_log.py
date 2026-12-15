#!/usr/bin/env python3
"""Log the Sticky's serial console to a file, each line stamped with host
seconds since the board was reset.

Opening the port resets the board through the USB bridge's RTS line (EN),
with DTR released so it boots normally, so a log starts at boot. It stops
after SECONDS, or at the first line containing STOP. Needs pyserial (ESP-IDF's
Python environment has it):

  ~/.espressif/python_env/idf5.4_py3.14_env/bin/python -I tools/serial_log.py \\
      /dev/ttyACM0 OUT.log SECONDS [STOP]

Pip's logs hold no secrets, network names or addresses, but keep logs out of
the repo all the same.
"""
import sys
import time

import serial

BAUD = 115200  # CONFIG_ESP_CONSOLE_UART_BAUDRATE


def main():
    if len(sys.argv) not in (4, 5):
        sys.exit(__doc__)
    port, out, seconds = sys.argv[1], sys.argv[2], float(sys.argv[3])
    stop = sys.argv[4] if len(sys.argv) == 5 else None

    console = serial.Serial()
    console.port = port
    console.baudrate = BAUD
    console.timeout = 0.2
    console.dtr = False  # GPIO0 high: a normal boot, not the bootloader
    console.rts = True   # EN low: held in reset
    console.open()
    time.sleep(0.1)
    console.rts = False
    started = time.monotonic()

    with open(out, "w", encoding="utf-8") as log:
        log.write(f"# serial log of {port}, host seconds since reset\n")
        pending = b""
        while time.monotonic() - started < seconds:
            pending += console.read(4096)
            while b"\n" in pending:
                line, pending = pending.split(b"\n", 1)
                text = line.decode("utf-8", "replace").rstrip("\r")
                log.write(f"{time.monotonic() - started:9.3f} {text}\n")
                log.flush()
                if stop is not None and stop in text:
                    return
    console.close()


if __name__ == "__main__":
    main()
