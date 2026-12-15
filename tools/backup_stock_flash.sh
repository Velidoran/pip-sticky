#!/usr/bin/env bash
# Phase 0: read-only backup of a Sticky's full 32 MB flash before anything is written to it.
# Nothing here writes to the device. Output stays outside the repo because the dump can
# contain Wi-Fi credentials or other personal data.
#
# Usage: tools/backup_stock_flash.sh [PORT] [OUT_DIR]
#   PORT     serial port, e.g. /dev/ttyACM0 (auto-detected when exactly one exists)
#   OUT_DIR  default ~/sticky-backups
#   BAUD     environment variable, default 921600 (try 460800 if reads fail)
set -euo pipefail

port="${1:-}"
out_dir="${2:-$HOME/sticky-backups}"
baud="${BAUD:-921600}"
flash_size=0x2000000   # 32 MB

if ! command -v esptool.py >/dev/null; then
    echo "esptool.py not found. Run: . ~/esp/esp-idf-v5.4.4/export.sh" >&2
    exit 1
fi

if [ -z "$port" ]; then
    mapfile -t ports < <(ls /dev/ttyACM* /dev/ttyUSB* 2>/dev/null || true)
    if [ "${#ports[@]}" -ne 1 ]; then
        echo "Pass the port explicitly; found: ${ports[*]:-none}" >&2
        exit 1
    fi
    port="${ports[0]}"
fi

mkdir -p "$out_dir"
chmod 700 "$out_dir"
base="$out_dir/sticky-stock-$(date +%Y%m%d-%H%M%S)"
info="$base.chipinfo.txt"

echo "== Chip, flash and eFuse summary -> $info"
{
    esptool.py --chip esp32s3 -p "$port" chip_id
    esptool.py --chip esp32s3 -p "$port" flash_id
    espefuse.py --chip esp32s3 -p "$port" summary
} 2>&1 | tee "$info"

# Flash encryption or secure boot on the stock unit would make a plain reflash unsafe; stop and look first.
if grep -qE 'SPI_BOOT_CRYPT_CNT.*= *Enable' "$info"; then
    echo "!! Flash encryption is enabled on this unit. Do not flash anything until $info has been reviewed." >&2
fi
if grep -qE 'SECURE_BOOT_EN.*= *True' "$info"; then
    echo "!! Secure boot is enabled on this unit. Do not flash anything until $info has been reviewed." >&2
fi

echo "== Reading $flash_size bytes at $baud baud (several minutes)"
esptool.py --chip esp32s3 -p "$port" -b "$baud" read_flash 0 "$flash_size" "$base.flashdump"

echo "== Verifying the dump against the device (on-chip checksum, read-only)"
esptool.py --chip esp32s3 -p "$port" -b "$baud" verify_flash 0 "$base.flashdump"

(cd "$out_dir" && sha256sum "$(basename "$base.flashdump")" > "$(basename "$base.flashdump").sha256")
chmod 600 "$base".*
echo "== Done"
cat "$base.flashdump.sha256"
echo "Keep $out_dir somewhere safe (it is your only copy of the stock firmware)."
