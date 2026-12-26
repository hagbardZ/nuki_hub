# KNX bridge (ESP32-WROOM + OpenKNX nanoBCU)

With the `esp32-knx` build, an ESP32-WROOM-32 talks directly to KNX TP1 through an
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

The separate `esp32-knx-ets` build instead runs the full OpenKNX `knx` stack
(Bau07B0) on the same layer and is programmed from ETS like a regular KNX
device; see "[ETS programming (esp32-knx-ets build)](#ets-programming-esp32-knx-ets-build)".

## Hardware

| nanoBCU | ESP32-WROOM-32 | Notes |
|---|---|---|
| KNX+ (red) | KNX bus | Bus terminal |
| KNX− (black) | KNX bus | Bus terminal |
| TX | GPIO16 (UART2 RX) | nanoBCU → ESP32, 3.3 V TTL |
| RX | GPIO17 (UART2 TX) | ESP32 → nanoBCU, 3.3 V TTL |
| GND | GND | Common ground |
| SAV | optional | NCN5120 bus-voltage-loss save pin; not used by the firmware |
| 3V3 / 5V | **do not power the ESP32 from these** | see below |

The RX/TX pins are selectable in the web interface (defaults 16/17, UART2).
Do not use GPIO1/GPIO3 (USB serial/flashing) and avoid GPIO6–11 and 16/17 on
modules with PSRAM/flash wired there; on a plain ESP32-WROOM-32, 16/17 are fine.

**Power:** a nanoBCU supplies only about 100 mA. That is not enough for an
ESP32-WROOM with Wi-Fi/BLE active. Power the ESP32 separately (USB or a 5 V
supply on the 5 V/VIN pin) and connect only the UART signals and GND.

**Isolation:** if the ESP32 is powered from a supply that is not galvanically
related to the KNX bus supply, isolate the UART (e.g. an ADuM1201/ADuM121N
between ESP32 and nanoBCU). When the ESP32 is powered from the nanoBCU side,
no isolation is needed (but see the power note above).

**Baud rate:** the NCN5120 UART runs at 19200 baud 8E1; nanoBCU V2.10+ can be
strapped to 38400 baud 8E1. The firmware detects both automatically, no setting
is needed.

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
connection is established.

State octet (lock): `0` = unknown/undefined, `1` = uncalibrated, `2` = locked,
`3` = unlocked, `4` = unlatched, `5` = unlocked, lock'n'go active,
`6` = locking, `7` = unlocking, `8` = unlatching, `9` = motor blocked.
State octet (opener): `0` = unknown, `1` = uncalibrated, `2` = locked,
`8` = opening, `10` = open, `11` = Ring-to-Open active.

Example for a wall switch with a three-level GA structure: Action `1/2/1`,
State `1/2/2`, Binary locked `1/2/3`, Door sensor `1/2/4`.

## ETS programming (esp32-knx-ets build)

The separate `esp32-knx-ets` build variant is a regular ETS-programmable
KNX device (Bau07B0, mask 07B0, OpenKNX `knx` stack on the same nanoBCU
hardware): flash it instead of `esp32-knx` if you want to commission the
hub from ETS like any other KNX TP device. The manual `esp32-knx` build
above is unchanged and remains usable without ETS.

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
   programming button/LED pins (defaults: button GPIO0 — the usual BOOT
   button, LED GPIO2 — the usual onboard LED; `-1` disables each), enable
   the KNX bridge and Save (the hub reboots). The page now shows
   "Programmed with ETS: No" and "Individual address: not programmed" until
   the first download.
3. **Add to the project**: in ETS, add "Nuki Hub KNX ETS Bridge" to the
   topology on your TP line and assign the individual address (e.g.
   `1.1.250`).
4. **Link group objects** (same meanings/DPTs as the group address table
   above): Action, Unlock, Unlatch, Lock'n'Go (inputs, DPT 1.001), State
   (1 octet), Binary locked, Door sensor (DPT 1.001), Battery (DPT 5.001).
5. **Set the parameter** "Send status telegrams on startup/connect"
   (default Enabled; when disabled the device still answers bus reads but
   sends no unsolicited status telegrams after startup/connect).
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
  (`pio run -e esp32-knx-ets`), repack and re-import the `.knxprod`, then
  download the application (not just the individual address).
- **Download works but telegrams have no effect**: re-check the access-level
  ACL ("Access Level Configuration") for the lock actions, that the group
  objects are linked to the group addresses you send to, and that the
  correct lock/opener is enabled on the device (Action controls the opener
  only when no lock is enabled).
- **"Programmed with ETS" flips back to No after a firmware update**: the
  storage-layout version changed; program the device again as above.

Notes and limitations of the ETS variant:

- ETS owns the individual address, group addresses and parameters; the web
  interface no longer sets them. Before the first ETS download the device
  only responds in programming mode and does not bridge telegrams.
- ETS-downloaded tables/parameters are stored in NVS EEPROM emulation
  (4096 bytes); keep the number of linked group addresses moderate.
- The stack (`OpenKNX/knx` and `OpenKNX/tpuart`) is GPL-3.0.
- The product is not KNX-certified (test manufacturer ID, no conformance
  test); for private/test use only.

## MQTT

Bridge state is published retained under the MQTT root path (`nukihub` by
default): `knx/connected` (`1`/`0`), `knx/chip` (e.g. `NCN5130`) and
`knx/baudRate` (e.g. `19200`). The `esp32-knx-ets` build additionally
publishes `knx/etsConfigured` (`1`/`0`), `knx/etsProgMode` (`1`/`0`) and
`knx/individualAddress` (e.g. `1.1.250`, `0.0.0` while not programmed).

## Limitations

- Standard TP frames only. Telegrams this bridge sends are short DPT1/DPT5
  standard frames; incoming extended frames are ignored. (This applies to
  the telegrams the bridge sends itself; the ETS variant otherwise uses the
  full Bau07B0 transport/management layers.)
- The manual `esp32-knx` build handles group telegrams only — no
  point-to-point/transport layer, no ETS programming, no KNX IP. The
  `esp32-knx-ets` build adds full ETS/Bau07B0 programming, but still no
  KNX IP.
- These builds target the classic ESP32 (ESP32-WROOM-32); other chips keep
  using their regular builds without KNX support.
