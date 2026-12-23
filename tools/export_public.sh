#!/usr/bin/env bash
# Builds Blip's public source tree from this repository: the firmware, the host
# build, the transcription bridge, the user and developer tools, the README with
# its pictures (media/), the change list and the license. The development logs, CLAUDE.md,
# spikes, design mockups, reference archives and the Wi-Fi lab scripts stay out
# (docs/SEEED_LISTING.md, "Release plan").
#
# Usage: tools/export_public.sh DEST [VERSION] [REF]
#   DEST     a new or empty directory
#   VERSION  the release version, written to firmware/version.txt, which
#            ESP-IDF uses as the app version when PROJECT_VER isn't set
#            (default 0.11.0)
#   REF      the commit to export (default HEAD; uncommitted changes are not
#            included), or WORKTREE for the files as they are now (tracked and
#            new ones, not ignored ones): for trying the export out
#
# The tree it writes is what goes to the public repository, and firmware/ in
# it is the registry's source/ (it carries its own LICENSE copy for that).
set -euo pipefail

dest="${1:?usage: tools/export_public.sh DEST [VERSION] [REF]}"
version="${2:-0.11.0}"
ref="${3:-HEAD}"
root="$(git rev-parse --show-toplevel)"

if [ -e "$dest" ] && [ -n "$(ls -A "$dest" 2>/dev/null)" ]; then
    echo "export: $dest exists and isn't empty" >&2
    exit 1
fi
if ! [[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+([-.][0-9A-Za-z.]+)?$ ]]; then
    echo "export: '$version' isn't a version like 0.11.0" >&2
    exit 1
fi

include=(
    README.md
    CHANGELOG.md
    LICENSE
    media
    .githooks/pre-commit
    firmware
    host
    bridge
    tools/backup_stock_flash.sh
    tools/discharge_check.py
    tools/export_public.sh
    tools/fontgen.py
    tools/lab_ble_pip.py
    tools/readme_media.py
    tools/reset_torture.py
    tools/serial_log.py
    tools/sleep_cycle_check.py
)

mkdir -p "$dest"
dest="$(cd "$dest" && pwd)"
if [ "$ref" = WORKTREE ]; then
    (
        cd "$root"
        git ls-files -z --cached --others --exclude-standard -- "${include[@]}" |
            while IFS= read -r -d '' path; do
                if [ -f "$path" ]; then
                    mkdir -p "$dest/$(dirname "$path")"
                    cp -p "$path" "$dest/$path"
                fi
            done
    )
else
    git -C "$root" archive --format=tar "$ref" -- "${include[@]}" | tar -x -C "$dest"
fi

# The version Seeed's CI and anyone building the tree get.
printf '%s\n' "$version" > "$dest/firmware/version.txt"
# The registry's source/ needs its own license file.
cp "$dest/LICENSE" "$dest/firmware/LICENSE"

cat > "$dest/.gitignore" <<'EOF'
# ESP-IDF build output and generated config
build/
build-*/
sdkconfig
sdkconfig.old
managed_components/
__pycache__/

# Host renders
/host/out/

# Flash dumps and device backups can hold Wi-Fi credentials or keys
*.flashdump
*.flash.bin

# Secrets
.env
.env.*
*.pem
*.key
secrets.*
EOF

if [ "$ref" = WORKTREE ]; then
    commit="the working tree ($(git -C "$root" rev-parse --short HEAD) plus changes)"
else
    commit="$(git -C "$root" rev-parse --short "$ref")"
fi
files="$(find "$dest" -type f | wc -l)"
echo "export: Blip $version from $commit into $dest ($files files)"
echo "export: enable the secret scan in a clone with: git config core.hooksPath .githooks"
