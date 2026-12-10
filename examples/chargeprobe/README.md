# chargeprobe

A small FM-1 firmware that only **reads** the chip's power registers and shows them, to find out whether anything in
the chip follows USB power or the charger on a given unit. felucca-bsp and fm1-base's `plat_battery_charging` take three
of these registers (from JieLi's AC79 SDK) as the charger's state; on the unit this was first tried on, they stay 0 with
USB power connected and the battery charging, and the chip's datasheet has no 5 V pin on the QFN48. One unit is not
enough to say it for all of them. Not a synth, not an update to anything: run it, look, put your firmware back.

## What the screen shows

```
A1  [ ][ ][ ][ ][ ][ ][ ][ ]  00     P3_LDO5V_CON, bit 5 (cyan): 5 V on the chip's supply pin
1A  [ ][ ][ ][ ][ ][ ][ ][ ]  00     P3_CHG_CON0, bit 0 (yellow): the chip's charger is on
19  [ ][ ][ ][ ][ ][ ][ ][ ]  00     P3_CHG_READ, bit 0 (green): the charge-full flag
06  [ ][ ][ ][ ][█][ ][█][█]  0B     P3_ANA_CON6: always reads, ends in 011 under M-VAVE's bootloader
BATT 564 3.726V  ████░░░░░░░░           the battery's ADC reading (counts of 1023, a 16-reading average) and the volts
                                     it estimates (6.61 mV a count, from one unit with a meter)
USB 37%                      [■]     the charge from a LiPo cell's curve at rest; red: not configured, blinking green:
                                     a computer configured the device
856014                               the flash chip (856014 older units, B36014 newer)
```

Eight cells per register, bit 7 at the left, lit = 1. The `06` row is there so you can trust the others: if it is all
dark, the reads failed. Everything runs from the screen; no computer is needed.

## What to do

1. Install it (below). Wait a few seconds.
2. **On the battery**, USB unplugged: note the three top rows, `BATT`, the flash chip at the bottom, and whether the
   charger's LED beside the USB port is off.
3. **With USB power**, from a computer or a charger: note the same, and the LED's colour (red charging, green full).
   A charger or a power-only cable shows no USB blink; that is fine, the registers are what matters.
4. Send the two sets of values, with the unit's flash chip and where you got it (the logo on the front means a newer unit).

If you have a multimeter, the volts on the screen can be checked against the battery plug (black on −, red on +).
Please send the pair: the meter's reading and `BATT`, with the USB state. The estimate is only as good as that scale.

Rows that change when USB power comes and goes would be the news. If every row is identical both ways, that says the
chip cannot see it.

The battery's number has a fraction. The reading is a 16-reading average whose accumulator (256 times it) keeps eight more bits than the
count on the screen (fm1-base's keeps four, and its `acc - (acc >> 4) + b` stops up to 15/16 of a count high after the input has
dropped, so its fraction would mislead; this one stops within 15/256). The volts on the screen and `mv=` come from that, in about 0.4 mV steps; `cnt=` is the same average with a
decimal (`624.5`), `mv_rounded=` the volts from the whole count, and `raw_lo=` / `raw_hi=` the lowest and highest raw reading of the
last second. If the raw readings flicker between two counts, the fraction is real information (the flicker is a natural dither);
if they stay on one value, it is not, and the volts move in whole counts of 6.6 mV. After plugging or unplugging, give the average ten
seconds to settle (its time constant is 1.55 s) before comparing it with a meter.

The serial port (CDC, 115200 8N1) has a status line every 250 ms with the same values as hex (`ldo5v=`, `chgcon=`,
`chgread=`, `ana6=`, `batt=`, `mv=`, `pct=`, `jedec=`); `d` dumps all 256 registers of the power block, `p` prints now, `c` the last
crash, `u` UBOOT, `r` reboot.

## Safety

It writes nothing to the power registers, and nothing but the update entry writes to the flash. Two boots in a row that
never reach the main loop's healthy point drop into UBOOT, so a bad build can be replaced, and the installer replaces it
over USB-MIDI like any firmware (it carries the same update entry as `examples/hwtest`). Back up your firmware's data
first, as you would before any install.

## Build

    JIELI_TOOLCHAIN=~/.jieli/toolchain examples/chargeprobe/build.sh      # -> build/chargeprobe.bin

The package needs the update loader as `ota.bin` (see `examples/hwtest/README.md`: fm1-base's `tools/build.py` makes it),
then:

    AC79_SDK=~/.jieli/ac79-sdk python3 tools/fm1pkg.py chargeprobe.bin ota.bin chargeprobe.fwsc --product FM-1_1300
    python3 tools/fm1_install.py chargeprobe.fwsc

## Licence

MPL-2.0, like the rest of the repository. The boot guard, the update entry and the serial console are
`examples/hwtest`'s.
