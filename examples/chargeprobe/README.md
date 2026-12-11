# chargeprobe

A small FM-1 firmware that only **reads** and shows what the chip can tell about USB power or the charger, to find out
whether anything in it follows them on a given unit. felucca-bsp and fm1-base's `plat_battery_charging` first took three of the
chip's power registers (from JieLi's AC79 SDK) as the charger's state; on the unit this was tried on they stay 0 with USB power
connected and the battery charging. One unit is not enough to say it for all of them. Not a synth, not an update to anything:
run it, look, put your firmware back.

A second place to look comes from the reverse engineering of the stock firmware
([AL-255/FM-1-RE](https://github.com/AL-255/FM-1-RE), `docs/io/07-input.md`): about every 512 ms it sets pin 149 (the USB D-
pin) as an input and reads bit 1 of `0x51004` (USB_IO_CON1, the pin's level), and keeps the result as a "charger / USB present"
flag. That is read from disassembly and not verified. The probe shows that register and the USB lines' own levels while it runs
as a USB device; it does not switch the pin to a plain input as the stock firmware does, so a flat row here would not rule the
stock method out.

## What the screen shows

```
A1  [ ][ ][ ][ ][ ][ ][ ][ ]  00     P3_LDO5V_CON, bit 5 (cyan): 5 V on the chip's supply pin
1A  [ ][ ][ ][ ][ ][ ][ ][ ]  00     P3_CHG_CON0, bit 0 (yellow): the chip's charger is on
19  [ ][ ][ ][ ][ ][ ][ ][ ]  00     P3_CHG_READ, bit 0 (green): the charge-full flag
I1  [ ][ ][ ][ ][ ][ ][ ][ ]  00     0x51004 (USB_IO_CON1), low byte; bit 1 (cyan): D-'s level, the stock firmware's flag
SE  [ ][ ][ ][ ][ ][ ][ ][ ]  00     USB_CON0 bits 17 and 16: the single-ended levels of D+ (bit 1) and D- (bit 0)
BATT 564 3.726V  ████░░░░░░░░           the battery's ADC reading (counts of 1023, a 16-reading average) and the volts
                                     it estimates (6.61 mV a count, from one unit with a meter)
USB 37%                      [■]     the charge from a LiPo cell's curve at rest, 0 % at 522 counts (3.45 V), the ADC's floor;
                                     red: not configured, blinking green: a computer configured the device
856014                               the flash chip (856014 older units, B36014 newer)
```

Eight cells per register, bit 7 at the left, lit = 1. Everything runs from the screen; no computer is needed.

Below about 3.45 V the battery count stops at 522 (the ADC's floor, probably the 3.3 V reference following the cell down), so
the volts and the percentage are only meaningful above it.

## What to do

Note the five rows, `BATT` and the flash chip in each of these states, giving the readings ten seconds to settle:

1. **On the battery**, nothing plugged in (the charger's LED beside the USB port off).
2. **A wall charger or a power-only cable** (no computer): the `USB` square stays red, no data. This is the state the question is
   about; the LED's colour tells charging (red) from full (green).
3. **A computer**: the `USB` square blinks green once it has configured the device.
4. Unplugging again: does `I1` or `SE` go back?

Send the rows for each state, with the unit's flash chip and where you got it (the logo on the front means a newer unit).
Rows that change when USB power comes and goes would be the news. If every row is identical in all of them, the chip does not
show it here (and the stock firmware's pin read, which this does not do, is the one thing left to try).

If you have a multimeter, the volts on the screen can be checked against the battery plug (black on −, red on +). Please send
the pair: the meter's reading and `BATT`, with the USB state.

The battery's number has a fraction. The reading is a 16-reading average whose accumulator (256 times it) keeps eight more bits
than the count on the screen (fm1-base's keeps four, and its `acc - (acc >> 4) + b` stops up to 15/16 of a count high after the
input has dropped, so its fraction would mislead; this one stops within 15/256). The volts on the screen come from the whole
count, as fm1-base's `plat_battery_mv`; `mv_frac=` on serial is the volts from the fraction, `cnt=` the average with a decimal
(`624.5`), and `raw_lo=` / `raw_hi=` the lowest and highest raw reading of the last second. After plugging or unplugging, give
the average ten seconds to settle (its time constant is 1.55 s) before comparing it with a meter.

The serial port (CDC, 115200 8N1) has a status line every 250 ms with the same values as hex (`ldo5v=`, `chgcon=`, `chgread=`,
`ana6=`, `batt=`, `mv=`, `pct=`, `jedec=`) and the USB pins (`io0=` 0x51000, `io1=` 0x51004, `line=` the levels of D+ (2) and D-
(1)); `d` dumps all 256 registers of the power block, `p` prints now, `c` the last crash, `u` UBOOT, `r` reboot.

## Safety

It writes nothing to the power registers, nothing to the USB pins' registers beyond what the USB device does for itself, and
nothing but the update entry writes to the flash. Two boots in a row that never reach the main loop's healthy point drop into
UBOOT, so a bad build can be replaced, and the installer replaces it over USB-MIDI like any firmware (it carries the same update
entry as `examples/hwtest`). Back up your firmware's data first, as you would before any install.

## Build

    JIELI_TOOLCHAIN=~/.jieli/toolchain examples/chargeprobe/build.sh      # -> build/chargeprobe.bin

The package needs the update loader as `ota.bin` (see `examples/hwtest/README.md`: fm1-base's `tools/build.py` makes it),
then:

    AC79_SDK=~/.jieli/ac79-sdk python3 tools/fm1pkg.py chargeprobe.bin ota.bin chargeprobe.fwsc --product FM-1_1300
    python3 tools/fm1_install.py chargeprobe.fwsc

## Licence

MPL-2.0, like the rest of the repository. The boot guard, the update entry and the serial console are
`examples/hwtest`'s.
