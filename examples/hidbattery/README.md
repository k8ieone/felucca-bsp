# hidbattery

A test for `FELUCCA_HID_BATTERY` (`chip/usb.c`): the MASTER knob is the battery. The charge the FM-1 reports to the computer
over HID follows the knob, 0 to 100 %. Nothing here reads the real battery. Not for upstream: the feature is in the `hid-battery` branch.

## What the screen shows

- the charge being reported, big (a red block when it is "not known": the computer's read is then stalled), and a bar
- `READS`: how many times the computer has read it. If this never moves, nothing polls the interface
- `USB`: red not configured, blinking green configured

## Try it

1. Install it like any firmware (below). It carries the update entry, so a normal install replaces it.
2. Connect it to a computer. It shows up as the usual MIDI device, the serial console and a HID device.
3. Turn the knob and look at what the computer reports.
   - **Linux:** `upower -d` (a `hid-...-battery-1` device), or `cat /sys/class/power_supply/hid-*-battery-1/capacity`.
     The kernel reads the report from the device when the battery's value is asked for (upower, the desktop's power panel,
     the sysfs file); `READS` counts those reads.
   - **Windows, macOS:** not known whether they show it. The interface has an interrupt IN endpoint (EP4 here, beside the
     console) that never sends, and the charge is read over EP0 with GET_REPORT. If you can, note what Device Manager /
     System Information say, and whether `READS` moves.
   - If nothing appears on Linux, `dmesg` says why (`usbhid ...`).
4. Serial (CDC, 115200 8N1): a status line every 250 ms (`knob=`, `pct=`, `known=`, `reads=`, `setups=`); `n` toggles
   "not known" (the computer's read is stalled: the battery should drop off or show nothing, not 0 %), `p` prints now,
   `c` last crash, `u` UBOOT, `r` reboot.

## Build

    JIELI_TOOLCHAIN=~/.jieli/toolchain examples/hidbattery/build.sh      # -> build/hidbattery.bin

The package needs the update loader as `ota.bin` (`examples/hwtest/README.md`: fm1-base's `tools/build.py` makes it):

    AC79_SDK=~/.jieli/ac79-sdk python3 tools/fm1pkg.py hidbattery.bin ota.bin hidbattery.fwsc --product FM-1_1300

MPL-2.0. The boot guard, the update entry and the serial console are `examples/hwtest`'s.
