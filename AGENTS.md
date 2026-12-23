# Device repository instructions

Use the default unixnu-sm-t733 branch in all Kosiou repositories.
Begin with README.md, docs/WPSS.md and docs/ENGINEERING.md. Only the
current release in port/rebuild76/wifi/radio_versions.py is active.
Keep model-specific changes in this repository. Pin shared changes and
existing public submodules together with their manifest entries.
Keep original device identity, keys and persistent Data private.
Do not start builds, deployment or device operations while work is paused.

- Drivers and kits in this repository override same-name upstream modules.
  Edit these copies. Do not edit a second copy in the adjacent UniXNU checkout
  and leave this repository unchanged.
- XNU device patches belong in patches/t733-xnu. Keep the official patches/xnu
  module in the assembled tree. Format 2 boards select ordered ARM64, SM7325,
  OS and device series; the ARM64 series names the five device replacements
  directly. The boards also explicitly select diagnostics.list while early
  markers remain disabled. Every new patch must update its selected series
  together with its selection manifest:
  additions.list for functional patches, diagnostics.list or early-entry.list
  for those optional groups. Directory presence selects no new patch. Agents
  must name the manifest they changed. Before handing a build to deployment,
  read that build's .cache/xnu-patch-selection.json or .cache/xnu-patches.list
  to confirm that the build selected and applied each required patch. A missing
  entry requires a corrected build before deployment. This is part of build
  delivery and requires neither additional tests nor confirmation hashes.
  Shared UniXNU payload, build and menu changes are recorded in support/UniXNU.patch,
  against support/UniXNU.upstream.rev. Bootstrap checks out the adapted core
  commit directly; the patch is a source comparison record.
- The system configuration is board.toml with gts7fewifi_defconfig. The platform
  configuration uses board.platform.toml and gts7fewifi_platform_defconfig.
  Both are complete format 2 boards. The pinned SM7325 profile owns shared DTSI,
  configuration and kernel patches; dts/board.dts owns the device memory span.
  components.toml retains community component sources and board archive recipes.
  porting.toml separates the existing implementation from new build/runtime results.
  scripts/build.py supplies the platform board through
  an ignored device directory and the official -D option.
  The resolved output is out/DEVICE/OS_PROFILE/CONFIG, read from status --json.
  Public boards retain hexadecimal payload chip_id 733 for platform UUID input.
  With personalization_from_ipsw enabled, chosen chip-id, board-id and
  security-domain come from the selected OS identity. The original chip value
  is carried in unixnu,platform-uuid-chip-id and consumed only by UUID generation.
  local.toml keeps unique_chip_id private; build.py passes it through
  UNIXNU_UNIQUE_CHIP_ID. Preserve this identity and the software keystore key.
- Build and packaging have one owner: scripts/build-wpss.sh. Driver development
  may run in parallel; dependent compilation and packaging remain in that command.
  Use official build kernel, build package and build payload. Prelinking belongs
  to build kernel; do not duplicate FAT assembly in a device staging script.
- Every build requires committed source. Commit each changed module, including
  new files, then commit its parent gitlink and component revision together.
  Pin the core and SoC commits before building from clean working trees. Record
  all selected commits and the build command with an immutable build tag.
  Private inputs and keys remain ignored. Never assign today's commits to an
  older binary whose uncommitted source was not preserved.
- Never calculate file hashes for confirmation. Keep UNIXNU_RECORD_HASHES=0.
  Do not add or run tests unless the user requests them.
- Kernel diagnostic output truncates near 255 bytes per call. Keep each fully
  formatted record below 240 bytes including its newline, allowing maximum
  field widths. Split larger records with sequence and part numbers; collectors
  must join all parts before computing timings. This existing limit and the
  55b repair are recorded in docs/GPU_BO_55_RUNTIME.md and
  docs/GPU_BO_PROFILE_55.md.
- Preserve the fixed Data seed, UUID and package/data-layout.toml during ordinary
  FAT updates. Do not execute device writes as part of a build.
- Keep firmware, IPSWs, extracted Apple code, images, signing keys, local identity,
  captures and build products in ignored directories.
- Keep each module's license. NativeUsbDebug/NOTICE and support/SOURCES.md record
  the original authors' retained rights and absence of an explicit upstream
  license grant; do not assign it another module's license.
- Record actual hardware progress in docs/DRIVERS.md. Mark complete items with
  checked boxes and strikethrough, including the date and relevant source.
