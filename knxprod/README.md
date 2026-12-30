# Creating the KNX product file (knxprod) for the esp32-knx-ets / esp32-s3-knx-ets builds

ETS does not import raw product-database XML — it imports signed `.knxprod`
files. This directory contains the source from which the `.knxprod` is built:

| File | Purpose |
|---|---|
| `nuki_hub_knx_ets.xml` | ETS product-database source (project schema 11). **This is the file to edit and commit.** |
| `check_knxprod.py` | Verifies the XML matches the firmware constants in `src/KnxBridge.cpp`. |
| `nuki_hub_knx_ets.knxprod` | Generated, signed product file for ETS import. **Generated — never edit by hand; regenerate from the XML.** |

Product identity defined here and in the firmware (both must match, otherwise
ETS refuses the download with a manufacturer/application mismatch):

- Manufacturer `0x00FA` — the KNX Association test ID for unregistered/test
  products. ETS shows this product under manufacturer "KNX Association" and
  (ETS ≥ 6.3) warns about the unregistered product, but it downloads normally.
- Product: "Nuki Hub KNX ETS Bridge (ESP32 + nanoBCU)" (catalog/application
  name: "Nuki Hub KNX ETS Bridge"), order no. `NUKIHUB-ETS`; the same product
  file covers classic ESP32-WROOM-32 (`esp32-knx-ets`) and ESP32-S3 boards
  such as the Waveshare ESP32-S3-Zero (`esp32-s3-knx-ets`).
- Application program: number `20040` (`0x4E48`), version `2`, mask `MV-07B0`
  (Bau07B0, KNX TP1)
- Group objects 1–8 (Action, Unlock, Unlatch, Lock'n'Go, State, Binary locked,
  Door sensor, Battery) and a 5-byte parameter block at offset 0:
  - Byte 0: "Send status telegrams on startup/connect" (default Enabled)
  - Byte 1: "Action / input GA polarity" (default Normal: Action 1 = lock,
    0 = unlock; opener 1 = Ring-to-Open on; input GAs write 1; Inverted flips
    Action and input GA values)
  - Byte 2 (bits 0..2): "Allow unlock/unlatch/lock'n'go via KNX" (all default
    Enabled; complements the web ACL, Action GA is always allowed)
  - Byte 3: "Ignore repeated identical input telegrams" (default Disabled)
  - Byte 4: "Delay status telegrams after startup/connect (0-255 s)" (default
    `0`; during the delay group objects are still updated for bus reads)

These parameters are downloaded once by Bau07B0 during ETS commissioning and
are static at runtime; runtime control would require additional group objects.
KNX-only configuration (without the web interface) is therefore only partial:
the TP-UART pins and programming button/LED pins must already work before the
first ETS download (firmware defaults: UART2 RX GPIO16 / TX GPIO17, button
GPIO0, LED GPIO2, KNX bridge `_enabled=false`), and BLE pairing/Nuki ID still
need a local path. For `esp32-knx-ets` (classic ESP32) that path is the usual
web interface with network/MQTT credentials as usual. For the low-power
`esp32-s3-knx-ets` build (`NUKI_KNX_LOW_POWER`), MQTT is always OFF and WiFi /
Web UI are enabled only when **GPIO4 is bridged to GND (strap LOW) at boot**
(WiFi STA + Web UI, or AP `NukiHub` on fresh NVS — use the AP only to save WiFi
STA credentials, then use the STA IP, because lock pairing and the Ultra PIN
are disabled while the AP is open). Pair the Ultra and set its PIN in the Web
UI on strap LOW, enable `KNXENA` ("Enable KNX bridge (nanoBCU on UART2)") in
"KNX Configuration", then remove the GPIO4 jumper and reboot for low-power
KNX-only operation. Full step-by-step procedure:
[KNX.md — Low-power setup and first pairing](../KNX.md#low-power-setup-and-first-pairing-esp32-s3-knx-ets-only).
Also note the programming LED default GPIO2 is not the onboard RGB LED of the
ESP32-S3-Zero (WS2812 on GPIO21), so use the Web UI programming-mode status or
the BOOT button (`GPIO0`) to confirm programming mode.

## Prerequisites

- **ETS** (5.x or 6.x) installed on the machine used for packing. The packing
  tools convert the XML using ETS's built-in converter and sign the result;
  without an ETS installation they cannot create the file.
- **OpenKNXproducer** *or* **Kaenx-Creator** (see below).

> Without ETS you can still validate the XML (steps 1–2), but packing is
> skipped: OpenKNXproducer prints `No ETS found, skipped knxprod creation!`
> and produces no file. This is expected on Linux/CI machines without ETS —
> pack the `.knxprod` on a Windows machine with ETS (e.g. for a release) and
> distribute it next to the firmware.

## Step 1: Verify the XML against the firmware

```bash
python3 knxprod/check_knxprod.py
```

This checks manufacturer ID, application number/version, mask, the eight
group objects with their flags/DPTs, and the parameter block against the
`KNX_ETS_*` constants in `src/KnxBridge.cpp`. It must pass before packing;
after any change to either side, re-run it.

## Step 2: Sanity-check with OpenKNXproducer (optional)

```text
OpenKNXproducer check nuki_hub_knx_ets.xml
```

All checks (Union-Integrity, Parameter/ComObject uniqueness, RefId
comparisons, Id format, memory size, …) must report `OK`. A trailing
`Validation against ... Xsd-File not found!` line only means the optional
XSD validation file was not found next to the XML; the sanity checks above
it are the relevant result (`-N` / `--NoXsd` skips the XSD search for the
`knxprod` verb).

## Step 3: Get OpenKNXproducer

From <https://github.com/OpenKNX/OpenKNXproducer/releases> download
`OpenKNXproducer-<version>.zip` and unpack it. Relevant binaries inside the
zip (self-contained, no separate .NET install needed):

- Windows: `tools/Windows/OpenKNXproducer-x64.exe`
- Linux: `tools/Linux/x64/OpenKNXproducer` (packing still needs ETS, see above)
- macOS: `tools/MacOS/x64/OpenKNXproducer`

## Step 4: Pack the .knxprod

Run from the repository root (adjust the producer path to your unpack dir):

```text
OpenKNXproducer knxprod -o knxprod/nuki_hub_knx_ets.knxprod knxprod/nuki_hub_knx_ets.xml
```

The `knxprod` verb converts the XML with the installed ETS converter, signs
it, and writes the `.knxprod`. Success looks like the file being written with
no `skipped`/`Error` lines; verify the result exists and is a readable zip:

```bash
ls -lh knxprod/nuki_hub_knx_ets.knxprod
python3 -c "import zipfile; print(zipfile.ZipFile('knxprod/nuki_hub_knx_ets.knxprod').namelist())"
```

Use the `create` verb instead only if you also want the generated C header
and full include processing:

```text
OpenKNXproducer create knxprod/nuki_hub_knx_ets.xml
```

The firmware does not consume the generated header (its constants are
maintained in `src/KnxBridge.cpp` and cross-checked by `check_knxprod.py`),
so for this project the `knxprod` verb above is the release path.

### Alternative: Kaenx-Creator

[Kaenx-Creator](https://github.com/OpenKNX/Kaenx-Creator) (Windows GUI) can
open `nuki_hub_knx_ets.xml` and export a `.knxprod` from its menus. Use it if
you prefer editing the product database graphically; the identity values
above must not change in the process (re-run `check_knxprod.py` afterwards).

## Step 5: Import into ETS and commission

1. ETS → Catalog → **Import** → select `nuki_hub_knx_ets.knxprod`. The product
   appears under manufacturer **KNX Association** (test ID `0x00FA`) as
   "Nuki Hub KNX ETS Bridge". ETS ≥ 6.3 shows an unregistered-product warning
   (yellow exclamation mark) and disallows copy/paste of the device; download
   and parameterization work normally.
2. Flash the `esp32-knx-ets` (classic ESP32) or `esp32-s3-knx-ets`
   (ESP32-S3, e.g. Waveshare ESP32-S3-Zero) firmware, pair the Nuki device,
   enable the KNX bridge in "KNX Configuration" (UART pins, programming
   button/LED pins), and reboot via Save. For ESP32-S3-Zero, the defaults
   GPIO16/GPIO17/GPIO0/GPIO2 are solder pads / BOOT button and must be wired
   before the first ETS download; flash over native USB/CDC (hold BOOT while
   connecting Type-C if auto-reset fails). For release packaging of
   `esp32-s3-knx-ets`, build `updater/release/esp32s3/updater.bin` first with
   `pio run -d updater -e updater_esp32-s3`. Runtime serial logs are on
   `/dev/ttyACM0` at 115200 baud (`ARDUINO_USB_CDC_ON_BOOT=1` in
   `boards/nuki-esp32-s3.json`). ETS storage in NVS uses `KNX_FLASH_SIZE=1024`
   (4096 fails silently because Arduino `EEPROM.commit()` exceeds the NVS
   single-blob limit of ~4000 bytes).
3. Add the device to the project topology on the TP line, assign the
   individual address, link group objects 1–8 to your group addresses, set
   the parameters if needed, then enable programming mode (physical button,
   web toggle link, or ETS) and download (individual address + application).
   See [`../KNX.md`](../KNX.md), "ETS programming (esp32-knx-ets /
   esp32-s3-knx-ets build)", for the full commissioning sequence and
   troubleshooting.

## Versioning rules

Change these **together in the XML, the firmware constants, and the packed
`.knxprod`**, then re-download the application in ETS:

| Change | Bump |
|---|---|
| Any change to application identity, group objects, DPTs/flags, parameter layout, or load procedures | `ApplicationVersion` in the XML **and** `KNX_ETS_APPLICATION_VERSION` in `src/KnxBridge.cpp`, then repack and re-import the `.knxprod` |
| Storage layout change that must invalidate previously downloaded ETS tables (e.g. group-object order/DPT changes) | Additionally `KNX_ETS_DEVICE_VERSION` in the firmware (forces "ETS has to reprogram PA and application" until re-download) |
| Using a real, assigned manufacturer ID instead of the `0x00FA` test ID | Manufacturer `RefId`, all `M-00FA_…` IDs, `KNX_ETS_MANUFACTURER_ID`, and the hardware-type/serial defaults in the firmware — and obtain KNX Association registration/certification before distributing under that ID |

Never reuse an application version for different content: ETS decides from
the version whether a re-download is needed, and the device stores the
downloaded prog-version (`00FA 4E48 <version>`) to compare.

## Troubleshooting packing

- **`No ETS found, skipped knxprod creation!`** — no ETS installation was
  found by the producer. Install ETS on that machine; there is no way to
  pack a signed `.knxprod` without the ETS converter.
- **`Xsd-File not found!`** — only the optional XSD validation was skipped.
  With ETS installed the conversion/signature step still runs; use `-N` to
  silence the search.
- **ETS refuses the download ("device is from another manufacturer /
  application")** — firmware and `.knxprod` identity mismatch. Re-run
  `python3 knxprod/check_knxprod.py`, rebuild the firmware
  (`pio run -e esp32-knx-ets` or `pio run -e esp32-s3-knx-ets`), repack, and
  re-import; then download the application again (not just the individual
  address).
- **ETS imports the product but the device never appears in programming
  mode** — this is a bus/device issue, not a product-file issue: check the
  nanoBCU wiring/power (see [`../KNX.md`](../KNX.md) "Hardware"), UART pins and programming
  button/LED pins in "KNX Configuration" (on Waveshare ESP32-S3-Zero, the
  defaults 16/17/0/2 are solder pads / BOOT button), and that the ETS
  interface is on the same TP line.
