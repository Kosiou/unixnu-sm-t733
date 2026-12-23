#!/usr/bin/env bash
# Read-only post-install check. Never opens a block device for writing.
set -euo pipefail
test "$(adb get-state)" = recovery
adb shell '
set -eu
v=$(getprop ro.twrp.version)
test -n "$v"
case "$(getprop ro.bootloader)" in
    T733*) ;;
    *) echo "Unexpected bootloader"; exit 1 ;;
esac
echo "TWRP $v"
id
test "$(id -u)" = 0 || { echo "ADB does not have UID 0"; exit 1; }
denied=0
count=0
for name in /dev/block/by-name/*; do
    test -b "$name" || continue
    dev=$(readlink -f "$name")
    ro=$(cat "/sys/class/block/${dev##*/}/ro" 2>/dev/null || echo unknown)
    if test -w "$dev" && test "$ro" = 0; then
        status=eligible
    else
        status=restricted
        denied=$((denied+1))
    fi
    count=$((count+1))
    printf "%-24s %-20s %s\n" "${name##*/}" "$dev" "$status"
done
test -b /dev/block/by-name/userdata
test -b /dev/block/by-name/boot
test -b /dev/block/by-name/recovery
echo "Examined $count entries. Restricted $denied. No test writes."
test "$count" -gt 0 && test "$denied" -eq 0
'
