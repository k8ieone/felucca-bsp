# Battery work on the FM-1: what was found (2026-12-08 / 09)

Notes to come back to once the voltage PR has landed. Not for upstream. Everything here was measured or read on the day
unless it says otherwise; "unverified" means exactly that.

## Where everything is (all on k8ieone's forks)

| Repo | Branch | Commit | What | State |
|---|---|---|---|---|
| felucca-bsp | `hwtest-gc-sections` | af4edf1 | link hwtest with `--gc-sections` | **MERGED** (hugelton/felucca-bsp#55, merge eb01a61, 2026-12-10) |
| fm1-base | `battery-filter-deadzone` | be20924 | the slow average's `/ 16` dead zone (`device/batt_filter.h`), then the sum 256 times the average (2 commits) | **MERGED** (charlesvestal/fm1-base#113, merge bbd3347, both commits, 2026-12-10) |
| fm1-base | `battery-charging-unavailable` | 8f3e054 | `plat_battery_charging` returns -1 (the chip cannot see USB power) | PR open; wants more unit samples; rebased on upstream 09dedbe 2026-12-10 (one conflict in `main_fm1.c`: kept the merged `batt_acc`, dropped `supply_t`; full suite and device build pass) |
| fm1-base | `battery-volts` | f15d793 | `plat_battery_mv` only (`device/batt_volts.h`): the first of two PRs | calibrated, ready; one commit on upstream main 09dedbe (volts only since 2026-12-10, full suite passes) |
| fm1-base | `battery-percent` | 8156d4a | `plat_battery_percent` and its curve (`BATT_CURVE`), on top of `battery-volts` | the second PR, after the volts PR: waits for where 0 % is |
| felucca-bsp | `hid-battery` | a1c8cbc | `FELUCCA_HID_BATTERY` in `chip/usb.c`, `tests/hid_test.c` | ready; rebased on upstream eb01a61 2026-12-10 (USB suite and a device build pass) |
| felucca-bsp | `hidbattery-test` | (this branch) | `examples/hidbattery`: the MASTER knob as the HID battery | test firmware, this file |
| felucca-bsp | `chargeprobe` | 29c94cf | `examples/chargeprobe`: P33 registers, ADC counts, volts, %, flash id | volunteer tool |
| felucca-bsp | `hwtest-power-tools` | bac840c | hwtest readouts, serial dump/diff, PMU ADC channels | local tool |
| JIANT | `battery-v10` | f053d8f9 | the filter fix and an ABOUT > BATTERY block for V10.9.00 beta | not upstream |

Order: the volts PR (fm1-base) and the HID PR (felucca-bsp) are independent and can go together; the fm1-base wiring (a
`fm1.toml` option, `usb_hid_battery(plat_battery_percent())` in the main loop, a bsp submodule bump) needs both and comes last.
Merged on 2026-12-10 (merge commits, not squashed): the felucca-bsp link fix and the whole filter PR (both commits). Remotes: `upstream`
= charlesvestal/fm1-base and hugelton/felucca-bsp (read-only; the forks' `main` is stale, not synced). The volts branch conflicts with nothing in upstream;
the charging PR (rebased) and the volts branch still conflict with each other (`plat.h`, `plat_fm1.c`, `plat_host.c`,
`tests/battery_app`): whichever of the two merges second needs a small rebase.

## The ADC floor (2026-12-11, k8ieone's unit)
Found the unit dead, the pack at 0 V at its terminals. There is a small protection board on the cell (three wires soldered), so the
pack has its own cutoff and opens the terminals; the cell inside was about 3.1 V. Firmware has no cutoff.
- After a few seconds on the charger the probe read **523** counts with the cell at ~3.100 V (meter). Unplugged, the cell fell from 3.1 to
  3.012 V while the reading stayed **523/524**: the ADC is flat below some point. On the charger with the cell at 3.370 V it flickered
  **522/523** (the linear scale would give ~510 there, so ~13 counts high: charger offset or already pinned).
- Hypothesis (untested): the ADC reference (3.3 V rail) comes from the battery and follows it down once the cell is near 3.4-3.5 V, so the
  count stays near 523 (0.51 of full scale). By the scale 523 = 3.46 V; fm1-base's lowest bar (531) = 3.51 V is just above.
- So `plat_battery_mv` is only valid above about 3.5 V (it reads ~3.46 V when the cell is at 3.0 V), and the percentage cannot resolve
  below it: 0 % should be at the floor (~523-525 counts), not the generic 3.0 V.
- To do: the knee. With the charger unplugged and settled (>= 10 s), counts vs meter at ~3.40, 3.45, 3.50, 3.55, 3.60 V; the meter reading
  where the count leaves 523 is the knee. Do not run the pack down again on purpose (below ~2.5 V is damaging); treat a pack that went
  to 0 V as worn.

## Where 0 % is (open, k8ieone is working it out; 2026-12-10)
The curve's low end is a generic 3.00 V = 0 %, not measured on a device. Leads, all from the AC79 SDK in the `jiant-jieli` volume (the SDK's
REFERENCE values; M-VAVE's stock firmware may differ, and which set applies depends on the board's VDDIO supply: unknown for the FM-1):
- `apps/common/system/app_power_manage.h`: with `CONFIG_INTERNAL_VDDIO_POWER_SUPPLY_ENABLE` direct shutdown at **3.50 V**
  (`LOW_POWER_SHUTDOWN` 350), "off" at 3.60 V (`LOW_POWER_OFF_VAL`), warning at 3.70 V; without it shutdown at **3.20 V**, off at 3.30 V,
  warning 3.40 V.
- `power_manage.c` `get_vbat_percent()`: 0 % at `LOW_POWER_OFF_VAL`, linear up to 4.20 V (100 %), with a weak hook
  `remap_calculate_vbat_percent` for a custom curve. So the SDK's own 0 % is 3.3 V or 3.6 V, well above 3.0 V.
- A hardware low-voltage RESET, `vlvd_value` in the board config (`apps/wifi_ipc/board/wl82/board_7911B_develop_aerial.c`: `VLVD_SEL_25V`):
  options 1.9 to 2.6 V in 0.1 V steps (`p33.h` `VLVD_SEL_*`); the reference board uses 2.5 V.
- fm1-base's own bars (`plat_battery`, the stock firmware's thresholds): 531 / 561 / 591 counts = 3.51 / 3.71 / 3.91 V by the scale. The lowest,
  3.51 V, is close to the SDK's 3.50 V shutdown set. Not proof of anything.
- The pack itself (DTP704060) probably has a protection circuit that cuts at its own voltage (typically 2.4-3.0 V): not measured.
To find the real cutoff: run a unit down on the probe (it has no shutdown logic) and note the volts where it dies or resets, and what the
stock firmware does on a discharged unit (where it powers off). Then `BATT_CURVE`'s low end (and `plat_battery`'s bars) follow from that.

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
| 622 | 4.102 V | unplugged (2026-12-10), read a few seconds after unplugging: UNSETTLED, left out |
| 624 | 4.116 V | unplugged (2026-12-10), read a few seconds after unplugging: UNSETTLED, left out |
| 624 | 4.124 V | unplugged, settled (the display about to tick down from 625) |
| 624.5 | 4.127 V | unplugged, settled: shown as 625, about to tick over to 624 |
| 627 | 4.144 V | charging (2026-12-10); the highest metered point |
| 621 | 4.104 V | unplugged, discharging, "a fresh drop" (the display had just ticked down from 622: the average about 620.5-621): 4.104 V on the line to within 3 mV (+2.6 at 620.5, -0.8 at 621) |

- **For the volts PR text (2026-12-10): ten points, not eleven.** The 4.127 V reading at 624.5 counts is left out of the PR (it is
  the same reading as 624 and "624.5" confused): the ten fit at **6.6111 mV per count**, every point within 5 mV (largest 4.6, rms 2.6),
  a free-offset fit 6.568 + 25 mV (1.4 sigma). The analysis below is on the eleven; the conclusions are the same.
- A line through zero over the **eleven settled points: 6.6108 mV per count**, every point within 5 mV of 6610 (largest 4.6, rms 2.5 mV;
  a count's rounding alone is 1.9). `BATT_UV_PER_COUNT` is 6610. So the divider is near 1:2 on a 3.3 V reference; the scale is the same
  on the cell and on the charger, from 3.65 V to 4.14 V (552 to 627 counts). Nothing was measured below 3.65 V.
- **The 622 and 624 readings (4.102 V and 4.116 V) were taken a few seconds after unplugging and are 9 mV under the line (the screen
  1.4 and 1.3 counts high).** The display is a 16-reading average (`acc - acc/16 + b` at 10 readings a second, about 1.55 s), so after the
  charger's ~8 counts go away it is high by 8 x (15/16)^(10 t): 1.4 counts at about 2.7 s, 1.3 at 2.8 s. The same count read settled
  (4.124 V at 624, 4.127 V at 624.5) is on the line to 1 mV: two readings of 624 counts 8 mV apart, the settled one on the line. So the
  pair is left out. Suggested by k8ieone. Rule for any future reading: after unplugging or plugging in, wait 10 s or more.
- Earlier ideas that the data have retired: a 0.2 % drift down at the top, a level effect, and an offset (a free fit gave 6.568 mV a count
  + 25 mV, 1.6 standard errors from none, once the unsettled pair was out; it had looked like 3.6 with them in).
- **Idea (k8ieone, 2026-12-10): get below one count (6.6 mV) by interpolating.** Not by timing the ticks: the filter's sum holds it.
  `batt_acc` (`device/batt_filter.h`, `main_fm1.c`) is 16 times the average: four fractional bits, rounded away by `(acc + 8) >> 4`. If
  the raw readings flicker between two neighbouring counts (noise as a dither), the fraction would say where between them the true
  value is, good to about 0.1 count (0.6 mV) with a 16-reading average, against rounding's 1.9 mV rms. A raw 563/564 flicker at
  rest was seen on hwtest, so some may exist. **But the fraction as the filter stands is biased:** `acc - (acc >> 4) + b` stops once
  `acc >> 4` reaches `b`: from below at exactly 16 b, from above at 16 b + 15. After a drop (605 -> 600, held 40 s) the average
  rests at 600.94 and **displays 601, one count high for good** (checked on the filter PR's real header, and by simulation: with noise
  it sits near the upper of the two readings, not between them). Measured on `batt_filter.h` at `battery-filter-deadzone` 2fef3b7, whose
  comment says it "settles on a constant input exactly": true from below or a fresh start, not after a drop. (Its test allowed one count.)
  So a reading taken after the input fell (unplugging, discharging) can show one count (6.6 mV) high: this may be part of the
  scatter in the calibration points, not only the settling lag. **Fix: the sum 256 times the average** (`acc - (acc >> 4) + (b << 4)`,
  `b << 8` at the start, `(acc + 128) >> 8`): stalls within 15/256 of a count, exact when rounded, from either side, unbiased to
  0.4 mV under dither (simulated). Commit be20924 (branch `battery-filter-wide` points at it too): new tests (every reading 1..1022 settles exactly after
  drops of 1 to 40; fails 4136 times against the PR's filter). Pushed into the filter PR as its second commit (a plain fast-forward, 2026-12-10), k8ieone's decision.
  Probe v2 (`chargeprobe` c5f9ae1) uses the 256x sum and shows the volts from the fraction (about 0.4 mV steps), `cnt=` with a decimal
  and `raw_lo=` / `raw_hi=` per second, to see whether the raw readings flicker (a fraction needs it). An earlier probe v2 (6c00abb,
  SHA 62cb52...) used the biased 16x sum: do not use it. If the fraction works, `plat_battery_mv` could use the wider sum (a second
  getter beside `plat_battery_raw`), in a follow-up. What it cannot fix: the scale (rms residual 2.5 mV) or the curve (1 count is about
  1.3 points at the top). It would also end the "about to tick over" ambiguity in readings like 558.5, 624.5, 621 above. And the
  calibration points were taken through the biased filter: points after a drop may be up to 0.94 count high (so up to 6 mV low in mV/count).
- **Probe v2 result (k8ieone, 2026-12-10): the fraction is real.** The raw reading flickers between two counts (seen between 627 and
  628), which dithers the 256x sum. The screen's volts (from the fraction, about 0.4 mV steps) against the meter: about the middle of
  625 counts, screen 4.131 V, meter 4.127 V (4 mV); a fresh drop to 624, screen 4.127 V while the average caught up (1.55 s), then 4.125 V
  settled, meter 4.124 V (1 mV). So the sub-count readout agrees with the meter to 1-4 mV, the size of the scale's residual: what limits
  the accuracy now is the scale and the generic curve, not the ADC's resolution. Conclusion: this is as good as this ADC gets. Not put
  into the volts PR (it needs the wider sum and a second getter beside `plat_battery_raw`: a follow-up if wanted). The filter fix
  (be20924) is separate and is now the filter PR's second commit. The sub-count readout will be its own later PR, optional, after
  the volts PR (decided 2026-12-10).
- **Probe as the PRs ship (`chargeprobe` 29c94cf, 2026-12-10):** the filter of `battery-filter-deadzone` be20924 (256x sum), the screen's
  volts and percentage from the whole count as `plat_battery_mv` / `plat_battery_percent` (volts PR b9d90e2), the fraction on serial as
  `mv_frac=` only. Checked equal to the real headers: 1.2 million readings (walks, steps, drops, noise) give an identical accumulator
  and average, and all 1023 counts an identical mV and percentage (the probe's code extracted from the source and compared with
  `batt_filter.h` / `batt_volts.h`). It re-implements them, it does not call them: an app built from fm1-base itself would exercise
  the real code path on a device (not built). The earlier probe v2 (c5f9ae1) showed the volts from the fraction.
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
  `chargeprobe`). `plat_battery_mv` is still the scale's estimate (4.171 V / 4.158 V there). The scale (6610) is not changed.
  Hypothesis, now weaker: the cell is at 4.18-4.19 V where the charger stops (an inexpensive charging IC stops short of 4.2 V). The
  metered 4.144 V at 627 counts, 4 counts below the plateau and on the line (and 4.127 V at 624.5), puts the cell at the plateau at about 4.17 V
  while charging (4.158 V at rest), not 4.18-4.19; the meter has not been above 4.144 V. The charge current at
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
1. Open the volts PR (fm1-base `battery-volts`, volts only). The percentage is a second PR (`battery-percent`) once 0 % is known. Say in it: measured 3.65-4.14 V on one unit, the
   percentage is a generic curve with 100 % at the charger's end (628 counts), nothing measured below 3.65 V or under load, the
   charger reads about 45 mV high, and the display average settles about 10 s after a step.
2. Rebase `hid-battery` on the current upstream main, re-run `tests/run_usb_host_tests.sh`, write the PR text; agree the console + audio case
   with the maintainer (error, or leave HID out of the console configuration).
3. fm1-base wiring PR (toml option, main-loop call, submodule bump, a build error for console + audio), after the volts and HID PRs.
4. Later, optional: the sub-count volts (`plat_battery_mv` from the wide sum, a second getter beside `plat_battery_raw`): a separate PR.
5. JIANT: port the HID battery (its own `usb.c`), measure flash; compare its NOW reading against the probe on the same battery.
6. More samples of `plat_battery_charging` from other units (`chargeprobe`), including flash 0xB36014; a meter reading of the full
   cell with the unit off (expected 4.16-4.17 V by the line); a reading below 3.65 V.
