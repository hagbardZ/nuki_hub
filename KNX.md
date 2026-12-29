# KNX bridge (ESP32 / ESP32-S3 + OpenKNX nanoBCU)

With the `esp32-knx`, `esp32-knx-ets` and `esp32-s3-knx-ets` builds, an
ESP32-WROOM-32 or ESP32-S3 (e.g. the
[Waveshare ESP32-S3-Zero](https://www.waveshare.com/wiki/ESP32-S3-Zero)) talks
directly to KNX TP1 through an
[OpenKNX nanoBCU](https://github.com/OpenKNX/OpenKNX/wiki/NanoBCU)
(NCN5120/NCN5121/NCN5130) wired to UART2, and bridges KNX group telegrams to the
paired Nuki Lock/Opener (Bluetooth). MQTT/Home Assistant keep working in parallel.

The TP data-link layer is the OpenKNX stack's TPUart layer
([OpenKNX/tpuart](https://github.com/OpenKNX/tpuart), the same layer the OpenKNX
`knx` stack's Bau07B0 uses on TP): it detects the NCN5120 baud rate, identifies
the chip and handles repetitions/acknowledgement. In the `esp32-knx` build,
group telegrams are handled directly — there is no ETS programming and no
Bau07B0 group-object table. The individual address and group addresses are
configured in the Nuki Hub web interface ("KNX Configuration"), not in ETS. In
ETS, create the group addresses below and link them to your switches/logic as
needed; the ESP32 acts as a plain KNX TP device with its configured individual
address.

The separate `esp32-knx-ets` and `esp32-s3-knx-ets` builds instead run the full
OpenKNX `knx` stack (Bau07B0) on the same layer and are programmed from ETS
like a regular KNX device; see
"[ETS programming (esp32-knx-ets / esp32-s3-knx-ets build)](#ets-programming-esp32-knx-ets--esp32-s3-knx-ets-build)".

## Hardware

| nanoBCU | ESP32 / ESP32-S3 | Notes |
|---|---|---|
| KNX+ (red) | KNX bus | Bus terminal |
| KNX− (black) | KNX bus | Bus terminal |
| TX | GPIO16 (UART2 RX) | nanoBCU → ESP32/S3, 3.3 V TTL |
| RX | GPIO17 (UART2 TX) | ESP32/S3 → nanoBCU, 3.3 V TTL |
| GND | GND | Common ground |
| SAV | optional | NCN5120 bus-voltage-loss save pin; not used by the firmware |
| 3V3 / 5V | **do not power the ESP32/S3 from these** | see below |

The RX/TX pins are selectable in the web interface (defaults 16/17, UART2).
Do not use GPIO1/GPIO3 (USB serial/flashing on classic ESP32) and avoid
GPIO6–11 on modules with PSRAM/flash wired there; on a plain ESP32-WROOM-32,
16/17 are fine. For ESP32-S3 wiring and pin restrictions (including the
Waveshare ESP32-S3-Zero), see
"[ESP32-S3 / Waveshare ESP32-S3-Zero](#esp32-s3--waveshare-esp32-s3-zero)"
below.

**Power:** a nanoBCU supplies only about 100 mA. That is not enough for an
ESP32 or ESP32-S3 with Wi-Fi/BLE active. Power the board separately (USB or a
5 V supply on the 5 V/VIN pin) and connect only the UART signals and GND.

**Isolation:** if the ESP32 is powered from a supply that is not galvanically
related to the KNX bus supply, isolate the UART (e.g. an ADuM1201/ADuM121N
between ESP32 and nanoBCU). When the ESP32 is powered from the nanoBCU side,
no isolation is needed (but see the power note above).

**Baud rate:** the NCN5120 UART runs at 19200 baud 8E1; nanoBCU V2.10+ can be
strapped to 38400 baud 8E1. The firmware detects both automatically, no setting
is needed.

## ESP32-S3 / Waveshare ESP32-S3-Zero

The `esp32-s3-knx-ets` build supports ESP32-S3 boards with 4 MB flash and Quad
SPI PSRAM, including the
[Waveshare ESP32-S3-Zero](https://www.waveshare.com/wiki/ESP32-S3-Zero)
(ESP32-S3FH4R2, 4 MB flash, 2 MB Quad SPI PSRAM, native USB/CDC). Use the
regular `esp32-s3` base image, not `esp32-s3-oct` or `esp32-s3-nopsram`.
PlatformIO Core >= 6.2.0 is required for current `platform-espressif32`.

Build and flash over native USB/CDC:

```bash
pio run -e esp32-s3-knx-ets
pio run -t upload -e esp32-s3-knx-ets --upload-port /dev/ttyACM0
```

The board has no USB-to-UART bridge: hold BOOT (`GPIO0`) while connecting the
Type-C cable to enter download mode if auto-reset fails. On Linux it appears as
`/dev/ttyACM0` (or `/dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_...`,
a "USB JTAG serial debug unit"). For release packaging, build the S3 updater
first with `pio run -d updater -e updater_esp32-s3` so
`updater/release/esp32s3/updater.bin` exists; otherwise `pio_package_post.py`
fails copying the updater.

Serial console on `/dev/ttyACM0`: `boards/nuki-esp32-s3.json` sets
`ARDUINO_USB_MODE=1` and `ARDUINO_USB_CDC_ON_BOOT=1`, so `Serial` uses the
hardware USB-Serial-JTAG port (HWCDC). Both the ROM bootloader banner and
Nuki Hub's runtime logs (115200 baud) appear on `/dev/ttyACM0` (verified with
ETS programming logs); you do not need a USB-UART adapter on `GPIO43`/`GPIO44`
(UART0 also outputs boot messages). Monitor e.g. with
`python3 -m serial.tools.miniterm /dev/ttyACM0 115200`.

Flashing from a GUI tool such as ESP-Flasher: the build also produces a single
merged image `.pio/build/esp32-s3-knx-ets/firmware.factory.bin` (bootloader +
partitions + `boot_app0` + firmware) that can be written at offset `0x0`.
Note that `pio_package_post.py` places both `esp32-s3` and `esp32-s3-knx-ets`
into the same `release/esp32s3/` folder (`nuki_hub_esp32s3.bin` etc.) — the
last build wins, so build `esp32-s3-knx-ets` last (or flash its files from
`.pio/build/esp32-s3-knx-ets/`) when you want the KNX ETS firmware.

The same nanoBCU wiring and firmware defaults apply on ESP32-S3:

| Function | ESP32-S3-Zero default | Notes |
|---|---|---|
| KNX UART2 RX (nanoBCU TX) | GPIO16 | solder pad; configurable in "KNX Configuration" |
| KNX UART2 TX (nanoBCU RX) | GPIO17 | solder pad; configurable in "KNX Configuration" |
| ETS programming button | GPIO0 | BOOT button; active-LOW with pull-up; `-1` disables |
| ETS programming LED | GPIO2 | free pin; active HIGH; `-1` disables |

On the ESP32-S3-Zero, `GPIO16`/`GPIO17` and the programming button/LED are on
solder pads / the BOOT button rather than the castellated edge pins, so the KNX
wiring must be attached before the first ETS download. `GPIO21` drives the
onboard WS2812 RGB LED, `GPIO19`/`GPIO20` are the native USB pins, `GPIO43`/
`GPIO44` are UART0, and `GPIO33`–`GPIO37` are not led out (reserved for Octal
PSRAM). Keep the ceramic antenna unobstructed. Optional pins accept `-1` to
disable and `0..39` as valid GPIOs; not every number in `0..39` is broken out.

## Configuration

Flash the `esp32-knx` build (`pio run -e esp32-knx`), pair the Nuki lock/opener
and MQTT as usual, then open "KNX Configuration" in the web interface:

- **Enable KNX bridge**, individual address (e.g. `1.1.250`, must be unique on
  the bus), UART RX/TX pins.
- The eight group addresses below. Empty = disabled. Saving reboots the hub.

KNX actions run through the same access-level ACL as MQTT lock actions, so
enable the desired lock actions under "Access Level Configuration" as well.

## Group addresses

Lock (when a lock is enabled; the action GA below controls the opener instead
when only an opener is enabled):

| GA | Direction | DPT | Meaning |
|---|---|---|---|
| Action | KNX → Nuki | 1.001 | `1` = lock, `0` = unlock (opener: `1` = activate Ring-to-Open, `0` = deactivate) |
| Unlock | KNX → Nuki | 1.001 | Write `1` = unlock |
| Unlatch | KNX → Nuki | 1.001 | Write `1` = unlatch |
| Lock'n'Go | KNX → Nuki | 1.001 | Write `1` = lock'n'go |
| State | Nuki → KNX | 1 octet | Lock state enum, see below |
| Binary locked | Nuki → KNX | 1.001 | `1` = locked/locking, `0` = otherwise |
| Door sensor | Nuki → KNX | 1.001 | `1` = door open, `0` = door closed (only sent when the sensor state is known) |
| Battery | Nuki → KNX | 5.001 | Charge level in percent (approximate) |

All status GAs can also be read with GroupValue_Read and are then answered with
the current value. Status values are sent on change and once after the TP-UART
connection is established. In the ETS build the initial status telegrams can be
disabled or delayed, and the input GA polarity/allowed commands are set via ETS
parameters (see "Commissioning" below).

State octet (lock): `0` = unknown/undefined, `1` = uncalibrated, `2` = locked,
`3` = unlocked, `4` = unlatched, `5` = unlocked, lock'n'go active,
`6` = locking, `7` = unlocking, `8` = unlatching, `9` = motor blocked.
State octet (opener): `0` = unknown, `1` = uncalibrated, `2` = locked,
`8` = opening, `10` = open, `11` = Ring-to-Open active.

Example for a wall switch with a three-level GA structure: Action `1/2/1`,
State `1/2/2`, Binary locked `1/2/3`, Door sensor `1/2/4`.

## ETS programming (esp32-knx-ets / esp32-s3-knx-ets build)

The separate `esp32-knx-ets` (classic ESP32) and `esp32-s3-knx-ets`
(ESP32-S3, e.g. Waveshare ESP32-S3-Zero) build variants are regular
ETS-programmable KNX devices (Bau07B0, mask 07B0, OpenKNX `knx` stack on the
same nanoBCU hardware): flash one of them instead of `esp32-knx` if you want
to commission the hub from ETS like any other KNX TP device. The manual
`esp32-knx` build above is unchanged and remains usable without ETS. Both ETS
builds use the same `.knxprod` product file in `knxprod/`.

For classic ESP32-WROOM-32:

```bash
pio run -e esp32-knx-ets
```

Flash the merged image at offset `0x0` (4 MB ESP32-WROOM-32), exactly like
the manual build, with the `esp32-knx-ets` artifact paths:

```bash
esptool --chip esp32 merge-bin -o nuki_hub_esp32-knx-ets_factory.bin --flash-mode dio --flash-freq 40m --flash-size 4MB \
  0x1000 .pio/build/esp32-knx-ets/bootloader.bin \
  0x8000 .pio/build/esp32-knx-ets/partitions.bin \
  0xe000 resources/boot_app0.bin \
  0x10000 .pio/build/esp32-knx-ets/firmware.bin
esptool --chip esp32 -p /dev/ttyUSB0 erase_flash   # first flash only
esptool --chip esp32 -p /dev/ttyUSB0 -b 460800 write-flash 0x0 nuki_hub_esp32-knx-ets_factory.bin
```

For ESP32-S3 boards such as the Waveshare ESP32-S3-Zero, build and upload via
native USB/CDC as described in
"[ESP32-S3 / Waveshare ESP32-S3-Zero](#esp32-s3--waveshare-esp32-s3-zero)"
(do not use the classic ESP32 `merge-bin` / `esptool --chip esp32` commands).

### Creating the .knxprod file

ETS imports signed `.knxprod` files, not the raw XML committed in
`knxprod/nuki_hub_knx_ets.xml`. Pack it on a machine with ETS installed
(the packing tools use the ETS converter; without ETS they skip creation):

1. Verify XML↔firmware consistency: `python3 knxprod/check_knxprod.py`
2. Download OpenKNXproducer from
   <https://github.com/OpenKNX/OpenKNXproducer/releases> and unpack it
   (Windows x64 binary: `tools/Windows/OpenKNXproducer-x64.exe`).
3. Pack the product file from the repository root:

   ```text
   OpenKNXproducer knxprod -o knxprod/nuki_hub_knx_ets.knxprod knxprod/nuki_hub_knx_ets.xml
   ```

   Kaenx-Creator (<https://github.com/OpenKNX/Kaenx-Creator>) can open the
   XML and export a `.knxprod` as an alternative. Full instructions,
   versioning rules and packing troubleshooting: [`knxprod/README.md`](knxprod/README.md).

The product uses manufacturer ID `0x00FA` (KNX Association test ID for
unregistered products): ETS shows it under manufacturer "KNX Association",
displays an "unregistered product" warning (ETS ≥ 6.3) and disallows
copy/paste of the device, but downloads normally.

### Commissioning

1. **Import the product**: ETS → Catalog → Import → select
   `nuki_hub_knx_ets.knxprod`.
2. **Prepare the hub**: pair the Nuki lock/opener and configure network/MQTT
   as usual, then open "KNX Configuration": set the UART pins and the
   programming button/LED pins (defaults: UART2 RX GPIO16 / TX GPIO17, button
   GPIO0 — the usual BOOT button, LED GPIO2 — the usual onboard LED; `-1`
   disables each; on ESP32-S3-Zero the UART pins and button are solder pads /
   BOOT button), enable the KNX bridge and Save (the hub reboots). Before the
   first ETS download the page shows "Programmed with ETS: No" and "Individual
   address (ETS): not programmed".
3. **Add to the project**: in ETS, add "Nuki Hub KNX ETS Bridge" to the
   topology on your TP line and assign the individual address (e.g.
   `1.1.250`).
4. **Link group objects** (same meanings/DPTs as the group address table
   above): Action, Unlock, Unlatch, Lock'n'Go (inputs, DPT 1.001), State
   (1 octet), Binary locked, Door sensor (DPT 1.001), Battery (DPT 5.001).
5. **Set the parameters** in the "General parameters" tab:
   - **Send status telegrams on startup/connect** (default Enabled; when
     disabled the device still answers bus reads but sends no unsolicited
     status telegrams after startup/connect).
   - **Action / input GA polarity** (default Normal: Action `1` = lock, `0` =
     unlock; opener `1` = Ring-to-Open on, `0` = off; Unlock/Unlatch/Lock'n'Go
     trigger on write `1`. Inverted flips all input GA values).
   - **Allow unlock / unlatch / lock'n'go via KNX** (all default Enabled;
     disabling one blocks that command from KNX while the Action GA stays
     available; the web ACL still applies to KNX as well).
   - **Ignore repeated identical input telegrams** (default Disabled; when
     enabled, a second identical value on the same input group object is
     ignored until the value changes or ETS re-downloads).
   - **Delay status telegrams after startup/connect (0-255 s)** (default `0`;
     delays the initial unsolicited status telegrams after connect/download
     while still updating the group objects so bus reads answer).
6. **Download**: enable programming mode — press the programming button, or
   use the "Toggle programming mode" link on the KNX Configuration page;
   the programming LED lights while it is on — then download the individual
   address and the application in ETS. The device restarts after the
   download and then bridges telegrams like the manual build.
7. **Verify**: the KNX Configuration page shows "Programmed with ETS: Yes",
   the assigned individual address and the first linked group address per
   group object; MQTT publishes `knx/etsConfigured=1` and
   `knx/individualAddress`. Send a telegram to the Action group address and
   check the lock reacts; read the State group address from ETS (Bus
   Monitor / Group Monitor) to confirm status answers.

   Programming only the individual address already persists it across reboots
   (`Individual address (ETS)` and `knx/individualAddress` then show e.g.
   `1.1.76`), but `Programmed with ETS` and `knx/etsConfigured` only switch to
   `Yes`/`1` once the full application download has completed.

Re-downloads: changing only group-address links needs only a group-address
download; changing parameters or the application (new firmware with a bumped
application/device version, see `knxprod/README.md`) needs an application
download. After a firmware update that changed the storage layout, the
device reports "not programmed" until it is programmed again — download
individual address + application again.

### ETS troubleshooting

- **Device does not appear in programming mode in ETS**: check nanoBCU
  wiring and separate ESP32 power (see "Hardware" above), UART RX/TX pins
  and programming button/LED pins in "KNX Configuration" (button must be a
  GPIO readable as active-LOW with pull-up, LED active-HIGH), that the hub
  shows "TP-UART connected: Yes" with the right chip on that page, and that
  the ETS interface is on the same TP line.
- **ETS refuses the download (manufacturer/application mismatch)**: the
  packed `.knxprod` does not match the flashed firmware. Re-run
  `python3 knxprod/check_knxprod.py`, rebuild the firmware
  (`pio run -e esp32-knx-ets` or `pio run -e esp32-s3-knx-ets`), repack and
  re-import the `.knxprod`, then download the application (not just the
  individual address).
- **Download works but telegrams have no effect**: re-check the access-level
  ACL ("Access Level Configuration") for the lock actions, the ETS parameters
  for polarity and allowed commands, that the group objects are linked to the
  group addresses you send to, and that the correct lock/opener is enabled on
  the device (Action controls the opener only when no lock is enabled).
- **"Programmed with ETS" flips back to No after a firmware update**: the
  storage-layout version changed; program the device again as above.

Notes and limitations of the ETS variant:

- ETS owns the individual address, group addresses and parameters; the web
  interface no longer sets them. Before the first ETS download the device
  only responds in programming mode and does not bridge telegrams.
- ETS-downloaded tables/parameters and the individual address are stored in
  EEPROM emulation in NVS (`KNX_FLASH_SIZE=1024` in `platformio.ini`, ample
  for the 8 group objects and 5-byte parameter block of this product). Do not
  raise it to 4096: Arduino-ESP32 `EEPROM.commit()` writes one single NVS blob,
  and NVS rejects blobs above ~4000 bytes — `commit()` then fails silently and
  nothing (including the individual address) survives a reboot. Keep the
  number of linked group addresses moderate.
- The stack (`OpenKNX/knx` and `OpenKNX/tpuart`) is GPL-3.0.
- The product is not KNX-certified (test manufacturer ID, no conformance
  test); for private/test use only.

## MQTT

Bridge state is published retained under the MQTT root path (`nukihub` by
default): `knx/connected` (`1`/`0`), `knx/chip` (e.g. `NCN5130`) and
`knx/baudRate` (e.g. `19200`). The `esp32-knx-ets` and `esp32-s3-knx-ets`
builds additionally publish `knx/etsConfigured` (`1`/`0`), `knx/etsProgMode`
(`1`/`0`) and `knx/individualAddress` (e.g. `1.1.250`; published once an
individual address is assigned, even before the full application download;
`0.0.0` only while no address is assigned, `0x0000` or `0xFFFF`).

## Limitations

- Standard TP frames only. Telegrams this bridge sends are short DPT1/DPT5
  standard frames; incoming extended frames are ignored. (This applies to
  the telegrams the bridge sends itself; the ETS variant otherwise uses the
  full Bau07B0 transport/management layers.)
- The manual `esp32-knx` build handles group telegrams only — no
  point-to-point/transport layer, no ETS programming, no KNX IP. The
  `esp32-knx-ets` and `esp32-s3-knx-ets` builds add full ETS/Bau07B0
  programming, but still no KNX IP.
- `esp32-knx` and `esp32-knx-ets` target the classic ESP32 (ESP32-WROOM-32);
  `esp32-s3-knx-ets` targets ESP32-S3 boards with 4 MB flash and Quad SPI
  PSRAM such as the Waveshare ESP32-S3-Zero (no `esp32-s3-oct` or
  `esp32-s3-nopsram` KNX build yet). All other chips keep using their regular
  builds without KNX support.
