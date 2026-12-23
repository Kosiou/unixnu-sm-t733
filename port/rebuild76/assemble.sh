set -eu
cd "$(dirname "$0")/.."
umask 077
r=device/build/releases/system-t733-76b-linux-02
root=${T733_USERDATA_ROOT:?Provide the source container}
out=${T733_PACKAGE_OUTPUT:?Choose a new directory}
test ! -e "$out" && test ! -L "$out"
source env.sh
boot_dir=$(mktemp -d)
boot="$boot_dir/boot.img"
trap 'if test -f "$boot"; then unlink "$boot"; fi; rmdir "$boot_dir"' EXIT
python3 -B rebuild76/boot76.py "$boot"
rec=inputs/T733XXS9DYF1/recovery.img
printf '%s  %s\n' "$(python3 -B pairing.py original_boot)" "$boot" "$(python3 -B pairing.py stock_recovery)" "$rec" | sha256sum -c -
mkdir -p "$out/work"
python3 uefi/Resources/Scripts/compose_gts7fewifi_userdata.py "$root" "$r/payload.img" "$out/work/userdata.img"
python3 device/scripts/encode-t733-userdata-sparse.py "$out/work/userdata.img" "$out/work/userdata.sparse.img"
python3 device/scripts/package-t733-system.py --userdata "$out/work/userdata.sparse.img" --boot "$boot" --recovery "$rec" --output "$out/work/gts7fewifi-unixnu-76b-T733XXS9DYF1-TWRP.tar"
