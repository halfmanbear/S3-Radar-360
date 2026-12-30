# Recovery and serial programming

You don't need any of this to install or update S3-Radar-360: see the [README](../README.md#install-the-firmware). This page covers:
- serial backups and restores;
- moving a radar off the v0.15 layout;
- development uploads;
- reading the serial log.

## Stock flash layout

GeekMagic's RD03 layout, checked against a factory flash dump of radar21en V0.4.63. S3-Radar-360 builds against the same table ([partitions/rd03.csv](../partitions/rd03.csv)) and never writes the bootloader or the partition table.

| Partition | Type | Offset | Size |
|---|---|---:|---:|
| nvs | data/nvs | 0x9000 | 24 KiB |
| otadata | data/ota | 0xF000 | 8 KiB |
| phy_init | data/phy | 0x11000 | 4 KiB |
| ota_0 | app | 0x20000 | 5 MiB |
| ota_1 | app | 0x520000 | 5 MiB |
| storage | data/LittleFS (0x83) | 0xA20000 | 5.875 MiB |

otadata takes two 4 KiB sectors, 0xF000–0x10FFF, so phy_init starts at 0x11000, not 0x10000. GeekMagic keeps its settings, Wi-Fi and API keys in NVS under `radar_cfg`, `radar_auth` and `radar_budget`. S3-Radar-360 uses its own NVS namespaces next to them.

On start-up the firmware compares the running partition table with this layout, and the flash size with 16 MB. If they differ, it runs without map storage and refuses firmware updates.

## The P1 header

Open the case to reach the 6-pin **P1** header. Identify pin 1 by GND and check the board markings before wiring.

| 1 | 2 | 3 | 4 | 5 | 6 |
|---|---|---|---|---|---|
| **GND** | **TX** (GPIO 43) | **RX** (GPIO 44) | **3.3V** | **IO0** (BOOT) | **EN** (reset) |

| Adapter | P1 |
|---|---|
| GND | GND (pin 1) |
| RXD | TX (pin 2) |
| TXD | RX (pin 3) |
| RTS (optional) | EN (pin 6): esptool can then reset the board itself |
| *(jumper to GND)* | IO0 (pin 5), only to enter download mode |

- Power the board from **USB-C only**. Leave P1's 3.3V pin unconnected; never power it from the adapter as well.
- The adapter must use **3.3 V** logic. A 5 V adapter can damage the ESP32-S3.
- **Never** run `espefuse burn_*` commands. Burning eFuses is irreversible.
- If RTS is wired to EN, opening the serial port resets the board. During a [trial installation](../README.md#the-trial), that counts as an unconfirmed restart and returns the radar to GeekMagic.

### Download mode

1. Connect IO0 to GND and leave it connected.
2. Power the board on, or reset it (touch EN to GND, or let esptool pulse RTS).
3. Run the esptool command. Remove the IO0 jumper before the radar should start normally.

Install esptool 4.x in a Python virtual environment: `python3 -m pip install "esptool>=4.5,<5"`. `PORT` below is the adapter's serial port, such as `/dev/cu.usbserial-0001` on a Mac or `COM5` on Windows.

## Back up the whole flash

Do this before experimenting, ideally while the radar still runs GeekMagic's firmware. Read the flash twice and compare the two files:

```bash
esptool.py --chip esp32s3 --port PORT --baud 460800 read_flash 0 0x1000000 radar_full_16MB.bin
esptool.py --chip esp32s3 --port PORT --baud 460800 read_flash 0 0x1000000 radar_full_16MB-2.bin
cmp radar_full_16MB.bin radar_full_16MB-2.bin && shasum -a 256 radar_full_16MB.bin
```

The backup contains your Wi-Fi password and GeekMagic's API keys. Keep it private, keep a second copy off the computer, and never upload it. If a long read fails with `Corrupt data`, lower the baud rate.

## Restore a backup

Writing the backup returns the radar exactly to the state it was in when you read it: bootloader, partition table, both firmware slots, settings and maps.

```bash
esptool.py --chip esp32s3 --port PORT --baud 460800 write_flash --flash_mode keep --flash_freq keep --flash_size keep 0x0 radar_full_16MB.bin
esptool.py --chip esp32s3 --port PORT --baud 460800 verify_flash --flash_mode keep --flash_freq keep --flash_size keep 0x0 radar_full_16MB.bin
```

`verify_flash` has the chip hash its own flash and compares that with the file, so it does not depend on a 16 MiB serial transfer. Then remove the IO0 jumper and reset.

## Moving from v0.15 or earlier

S3-Radar-360 v0.15 and earlier were serial installs with their own partition table: app slots at 0x10000 and 0x310000 and a raw map partition. The firmware from v0.16 does not support that layout. Updates and map storage are off on it. To move over:

1. [Restore the stock backup](#restore-a-backup) you made before the first installation. This erases the v0.15 settings and maps.
2. Check that GeekMagic's firmware starts and its web page opens.
3. [Install S3-Radar-360](../README.md#install-the-firmware) through GeekMagic's web page, and keep it.

Without a stock backup, there is no supported way to get GeekMagic's original layout back. Don't write another radar's backup: it contains that radar's settings and keys.

## Developer serial upload

`pio run -e rd03 -t upload` runs [scripts/dev_serial_upload.py](../scripts/dev_serial_upload.py) in place of the framework's default upload. That default would write an Arduino bootloader, a new partition table and `boot_app0.bin` at 0xE000, which on this layout is inside NVS. The script:

1. reads the partition table from the radar and stops unless it matches the build's table byte for byte;
2. writes `s3-radar-360-rd03-install.bin` to `ota_0` (0x20000);
3. erases otadata, so the bootloader starts `ota_0`, and resets.

Nothing else is written. GeekMagic's settings, its storage and `ota_1` are kept. An app started this way is **not** a trial: with otadata erased, nothing selects the other slot. If `ota_1` still holds GeekMagic's firmware, **Return to original firmware** still works. To test the trial path itself, restore stock and use `scripts/stock_install.py`.

Usually a `.pru` over the LAN is quicker: `python3 scripts/ota_upload.py <address> .pio/build/rd03/s3-radar-360-rd03.pru`.

## Serial log

With IO0 not grounded, open the adapter's port at 115200 baud (for example `pio device monitor -b 115200 -p PORT`). S3-Radar-360 prints a line about the installation at start-up:

```
install: running ota_0, state 1, original firmware 0.4.63 - TRIAL
```

`state` is the otadata state of the running slot. 1 means pending verification, a trial. 2 means valid, kept. GeekMagic's firmware prints little more than `Version 0.4.63`.

## Rollback behaviour, as tested

These results come from an RD03 running stock V0.4.63 (bootloader built with ESP-IDF 5.5.0):
- GeekMagic's updater writes the image to the other slot and selects it as a new image.
- The bootloader starts it in the pending state. This shows the bootloader was built with rollback support.
- S3-Radar-360 (Arduino core 2.0.14, ESP-IDF 4.4.6) overrides `verifyRollbackLater()`, so the Arduino core does not confirm the image before `setup()`.
- A reset before the image is kept makes the bootloader start the original firmware. Its settings are unchanged.
- A bootloader without rollback support would leave the image NEW, not pending. In that case only, the firmware stores the otadata sequence number of its trial in NVS, and a second start of the same trial returns to GeekMagic. The record is not used with a pending image. After the bootloader aborts a trial, GeekMagic's next install can be given the same sequence number again.
- Returning to GeekMagic marks S3-Radar-360's slot invalid. The bootloader then starts the original firmware from the otadata entry GeekMagic last confirmed.
- The Arduino core erases the whole NVS partition only when `nvs_flash_init()` reports no free pages or a newer format. The stock NVS uses the same page format (0xFE) and keeps an empty page, so it is left alone.
