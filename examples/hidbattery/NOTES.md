# Battery work on the FM-1: what was found (2026-12-08 / 09)

Notes to come back to once the voltage PR has landed. Not for upstream. Everything here was measured or read on the day
unless it says otherwise; "unverified" means exactly that.

## Where everything is (all on k8ieone's forks)

| Repo | Branch | Commit | What | State |
|---|---|---|---|---|
| felucca-bsp | `hwtest-gc-sections` | af4edf1 | link hwtest with `--gc-sections` | PR sent |
| fm1-base | `battery-filter-deadzone` | 2fef3b7 | the slow average's `/ 16` dead zone (`device/batt_filter.h`) | PR sent |
| fm1-base | `battery-charging-unavailable` | 94de0f1 | `plat_battery_charging` returns -1 (the chip cannot see USB power) | PR sent; wants more unit samples |
| fm1-base | `battery-volts` | a435dd8 | `plat_battery_mv`, `plat_battery_percent` (`device/batt_volts.h`) | calibrated, ready; stacked on the filter branch |
| felucca-bsp | `hid-battery` | 548f647 | `FELUCCA_HID_BATTERY` in `chip/usb.c`, `tests/hid_test.c` | ready, based on upstream 1469240: rebase first |
| felucca-bsp | `hidbattery-test` | (this branch) | `examples/hidbattery`: the MASTER knob as the HID battery | test firmware, this file |
| felucca-bsp | `chargeprobe` | 72d77f5 | `examples/chargeprobe`: P33 registers, ADC counts, volts, %, flash id | volunteer tool |
| felucca-bsp | `hwtest-power-tools` | bac840c | hwtest readouts, serial dump/diff, PMU ADC channels | local tool |
| JIANT | `battery-v10` | f053d8f9 | the filter fix and an ABOUT > BATTERY block for V10.9.00 beta | not upstream |

Order I planned: the volts PR (fm1-base) and the HID PR (felucca-bsp) are independent and can go together; the fm1-base
wiring (a `fm1.toml` option, `usb_hid_battery(plat_battery_percent())` in the main loop, a bsp submodule bump) needs both
and comes last. The filter and charging branches conflict textually in `device/main_fm1.c`, the volts and charging branches in
`plat.h`, `plat_host.c` and `tests/battery_app`: whichever merges second needs a small rebase.

## The battery voltage (PB1, `FM1_ADC_BATT`, ADC channel 3)

One unit: flash 0x856014 (older, Puya), a DTP704060 cell (2000 mAh, 7.4 Wh), manufactured 2026-10-26. Meter on the battery plug:

| counts | meter | state |
|---|---|---|
| 552 | 3.649 V | USB unplugged, at rest |
| 558.5 | 3.693 V | charging |
| 561 | 3.712 V | charging |
| 563 | 3.726 V | charging |
| 581 | 3.8415 V | charging |
| 582 | 3.843 V | charging |
| 605 | 3.997 V | charging (the screen: 3.999 V, 79 %) |
| 597 | 3.949 V | USB unplugged: it read 599-598, then settled on 597 (the charger was removed at 605) |
| 624 | 4.116 V | state not recorded (2026-12-10); the highest metered point |

- A line through zero: **6.610 mV per count** over all nine points (6.613 on the two at rest, 6.611 on the charging ones); eight are
  within 5 mV (a count is 6.6 mV) and 624 counts is 8.6 mV under the line (1.3 counts, beyond ADC rounding's 3.3 mV). The mV a count
  drifts down about 0.2 % above 600 counts (6.617 near 563, 6.603 / 6.607 / 6.596 at 582 / 605 / 624): maybe a small ADC
  non-linearity near full scale, one point, not acted on. Moving the constant to 6.605 only moves the error from the top to the
  bottom. `BATT_UV_PER_COUNT` stays 6610. So the divider is near 1:2 on a 3.3 V reference. The scale is
  the same on the cell and on the charger. (An all-points free fit gave +57 mV of offset, 1.7 standard errors from none.)
- **On the charger the cell reads high, about 45 mV (7 counts)**: 3.649 V on the cell then 3.693 V just after plugging in (3.65 V);
  3.997 V charging then 3.949 V once unplugged (4.0 V), at about 0.3 A. About 7 points of percentage near the top
  (71-72 % at rest where the charging reading said 79 %). The percentage assumes the cell at rest. The offset presumably depends on
  the charge current: not measured near full. Nothing is subtracted in the firmware (the chip cannot see the charger).
- **Full charge (2026-12-09, ADC only, no meter yet):** charging with the unit on it climbs to **631 counts and stays**
  (4.171 V by the scale above); the charger LED stays red and goes green only with the unit switched off (the unit's own load
  keeps the charger from seeing its end-of-charge current). Unplugged, the cell is at **629** (4.158 V). On the curve that is 97 %
  charging and **95 % at rest** for a full cell. **Decision (2026-12-09): 100 % is anchored to what the charger leaves, not to
  an assumed voltage**: the curve's 100 % point is 4.15 V (628 counts, one under the rested cell so a count of noise does not show
  99), so 629 at rest and 631 charging both read 100 %, 627 reads 98 % (`BATT_CURVE`'s last entry in `batt_volts.h`, and in
  `chargeprobe`). `plat_battery_mv` is still the scale's estimate (4.171 V / 4.158 V there, perhaps 5-9 mV less by the drift above).
  The scale (6610) is not changed. Hypothesis, now weaker: the cell is at 4.18-4.19 V where the charger stops (an inexpensive
  charging IC stops short of 4.2 V). The 4.116 V at 624 counts, 7 counts below the plateau, extrapolates to about 4.16-4.17 V at
  631, so the cell at the plateau is probably nearer 4.16-4.17 V; the meter has not been above 4.116 V. The charge current at
  the plateau is about what the FM-1 itself draws (the unit's load keeps the charger from seeing its end-of-charge current, so the
  LED goes green only with the unit off). To settle it: a meter at 631 counts (charging) and 629 (unplugged); change the scale only
  if it disagrees with 4.17 V by more than a few mV, and the curve's last point for another charger or unit.
  The charger offset here is only about 2 counts (13 mV), against 8 counts (48 mV) at 4.0 V and 0.3 A: consistent with it
  following the charge current (it tapers at full), not proven.
- The PMU channels (`vbat4` and friends) have a different scale and do not fit this line; ignore them.
- Not measured: under load (JIANT's NOW reading is noisy and sags; compare it with the probe on the same battery state),
  a second unit, a newer unit (flash 0xB36014), the charger LED's colour while measuring, below 3.65 V.
- The percentage is a generic single-cell LiPo curve at rest (4.2 V = 100, 3.0 V = 0), not measured on this cell.

## What the chip cannot see

The charger is a separate IC with its own LED (red charging, green full). On this unit all three P33 charge registers read 0 on
the cell and on USB, a dump of all 256 P33 registers is identical both ways, the `LDO5V` ADC channel reads 1 count, and the AC7911B
datasheet (QFN48) has no LDO5V pin. Hence `plat_battery_charging` = -1. One unit; the PR asks for more samples (`chargeprobe`
is the tool for it).

## The HID battery

### What it is
`FELUCCA_HID_BATTERY=1` adds a HID interface, last in the configuration. Feature report ID 1, Generic Device Controls (0x06)
Battery Strength (0x20), 8 bits, 0..100, read with GET_REPORT over EP0. `usb_hid_battery(pct)` sets it, -1 = unknown (the read is
stalled, never a false 0 %). `hid_reads` counts answered reads. Off by default; every existing layout's descriptors are byte for
byte unchanged (the golden CRCs in `tests/run_usb_host_tests.sh`).

### Why the descriptor looks the way it does (each part was a failure)
1. **An interrupt IN endpoint.** Linux's `usbhid_probe` refuses a HID interface without one: `usbhid 1-1:1.4: couldn't find an
   input interrupt endpoint`. (I had said a zero-endpoint HID was accepted. Wrong.) The endpoint never sends: enabled, nothing
   queued, every poll NAKed. Its number: EP2 IN when the console is not presented, EP4 IN with the console and no audio.
2. **A Consumer Control (0x0C, 1) application collection.** `hidinput_connect` returns early unless the descriptor has an input
   application (`IS_INPUT_APPLICATION`: Generic Desktop, digitizer, system, consumer control), and `report_features`, which
   sets up the battery, comes after. Generic Device Controls as the collection is not one of them.
3. **An Input report (ID 2): one button (Button 1 = BTN_MISC) and 7 padding bits, never sent.** Before Linux 7.1,
   `hidinput_connect` ends with `No inputs registered, leaving` (a `hid_err`) when no input device came of the descriptor, and its
   unwind calls `hidinput_cleanup_battery`: the battery it just made is removed. 7.1 (`HID: input: Convert battery code to devm_*`,
   March 2026) keeps it. Making the battery itself an Input item does not populate an input either (it is mapped as EV_PWR and
   returns before `mapped:`). The button costs a do-nothing input device (`/dev/input/eventN` "... Felucca").
   I read the 7.4-rc6 source first and your kernel was 6.12.74: **read the source of the kernel in use** (`git show v6.12:...`).

### Verified (Linux)
Debian 13, 6.12.74, `hid-generic`, `CONFIG_HID_BATTERY_STRENGTH=y`: `/sys/class/power_supply/hid-<id>-battery` (type Battery, scope
Device, model name "Hügelton Instruments Felucca", capacity follows the knob), listed by `upower`; Feature report 1 read through
`hidraw` (`HIDIOCGFEATURE`) as `01 2b` = 43 % = the screen. Also works on 7.3.7. `status` stays `Discharging`: no charging flag.

### macOS: no battery expected (unverified on a Mac)
Apple's open-source `IOHIDEventDriver.cpp` has no battery, Generic Device Controls or Power Device handling (grepped). A third-party
write-up of a Mac (https://github.com/bkovacev/keychron-macos/blob/main/docs/RESEARCH.md) says `IOHIDPowerSource.kext` matches Apple's
vendor ID only, `BatteryPercent` appears only in `bluetoothd` (BLE GATT Battery Service, Apple's accessory protocol), and Control
Center lists accessory power sources (`pmset -g accps`) made by `bluetoothd`. `BatteryPercent` under
`AppleDeviceManagementHIDEventService` (closed) shows for Bluetooth devices only in every example found. A Mac owner could settle it:
`ioreg -r -c AppleDeviceManagementHIDEventService -l | grep -i battery`, `pmset -g accps`, System Information > USB.
Our Input button under a Consumer collection is skipped by that driver (harmless).

### Windows: no native display expected (unverified)
The Settings > Bluetooth & devices percentages are Bluetooth. One third-party write-up (a LIKELY inference, not Microsoft) says no
generic Windows HID driver consumes 0x06/0x20. The supported route is a HID Power Device / Battery System (0x84/0x85) UPS-style
device (a Microsoft Q&A thread: a battery icon with a percentage). That would make a synth look like a UPS: not tried.
Third-party tools read 0x06/0x20 with hidapi `get_feature_report`, which this answers.

Decision: stick to the standard; what an OS does with it is up to the OS. The PR should claim Linux only.

### Endpoint limit (the open question for the maintainer)
EP1 MIDI, EP2 console notify / network adapter, EP3 console data / audio-output feedback / adapter, EP4 audio. A HID interface
needs an IN endpoint, so: console + audio input = none free (an `#error` in `hid-battery`), network adapter = `#error`, disk mode and
the loader = off. Proposed instead of the `#error`: leave the HID interface out of the console configuration (one extra
descriptor array) so it appears when the console is switched off, as `usb_cdc_switch` already re-enumerates. Optional later:
`usb_hid_battery_switch(on)` / fm1-base `plat_usb_battery_present(on)` modelled on `plat_console_present`.
- **JIANT** (V10.9.00): console compiled out (`FELUCCA_CDC 0`), audio on: fits on EP2. It has its own copy of `usb.c` and very
  little flash (the app slot is counted in bytes: the feature is about 200-300 B, measure).
- **Skiff**: console compiled in and on by default, audio on, MENU > USB SERIAL toggles it at runtime: needs the proposal above.
- **fm1-base**: the console is opt-in (`usb_console = true`), so audio + MIDI + HID fit by default.

## Try the test firmware
Build and package (Docker, no network):

    docker run --rm --network none -u $(id -u):$(id -g) -e HOME=/tmp -e JIELI_TOOLCHAIN=/jieli/toolchain \
        -v jiant-jieli:/jieli:ro -v "$PWD":/work -w /work jiant-build sh examples/hidbattery/build.sh
    # package: python3 tools/fm1pkg.py hidbattery.bin ota.bin hidbattery.fwsc --product FM-1_1300
    # ota.bin: fm1-base `tools/build.py tests/battery_app` -> build/loader/ota.bin (it does not depend on the product)

Flash through m-bootloader MIDI mode (JIANT's installer refuses other custom firmware). Then on Linux:
`ls /sys/class/power_supply/`, `cat /sys/class/power_supply/hid-*/capacity`, `upower -d`; serial 115200: `p` status (`reads=`),
`n` toggles "not known". `dmesg | grep -i usbhid` says why if nothing appears.

## Environment notes
- Everything built in Docker: images `jiant-build`, `jiant-test` (+ gcc), `fm1-ci`; volumes `jiant-jieli` (toolchain, SDK),
  `fm1-repos`, `fm1b-ci` (a CI-style fm1-base checkout with the pinned toolchain; `tests/run_tests.sh` needs its `.venv`, the
  `fm1-ci` image alone lacks Pillow). **`/tmp/opencode` was wiped once** (packages, worktrees): keep nothing there.
- Serial from a container: `--device /dev/ttyACM0 --group-add 20`; hidraw: `--device /dev/hidrawN -u 0`, and `docker run -i` for a heredoc.
- Not yet given: the copyright name for the new files (`GPL-3.0-only OR MPL-2.0` in fm1-base, MPL-2.0 in felucca-bsp), only SPDX lines now.

## To do
1. Rebase `hid-battery` on the current upstream main, re-run `tests/run_usb_host_tests.sh`, write the PR text; agree the console + audio case.
2. Open the volts PR (fm1-base) once the filter PR's fate is known (rebase it onto main if it should stand alone).
3. fm1-base wiring PR (toml option, main-loop call, submodule bump, a build error for console + audio).
4. JIANT: port the HID battery (its own `usb.c`), measure flash; compare its NOW reading against the probe on the same battery.
5. More samples of `plat_battery_charging` from other units (`chargeprobe`), including flash 0xB36014.
