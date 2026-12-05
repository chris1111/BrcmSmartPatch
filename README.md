# BrcmSmartPatch

Firmware loader for Broadcom USB Bluetooth controllers on Hackintosh (OpenCore).
It replaces **BrcmPatchRAM3 + BrcmFirmwareData** and fixes Bluetooth that is
missing after a **shutdown (cold boot)** but works after a restart.

Version 1.1.0 - 99 devices, 97 firmwares.

## The problem it solves

Broadcom RAMUSB Bluetooth chips (BCM20702, BCM20703, BCM43142, BCM4335, BCM4350,
BCM4371...) start from ROM and need their firmware uploaded on every power-up.

- **Restart:** the chip stays powered, the firmware is still in its RAM, Bluetooth works.
- **Shutdown:** the chip starts from ROM again; if the upload fails, Bluetooth is gone
  (firmware `v0 c0`, `bluetoothd` restarting in a loop).

BrcmSmartPatch makes the upload robust:

1. Waits for the controller: `HCI_Reset` is retried (up to 10 times, 300 ms apart)
   until the chip answers.
2. Uploads the firmware (`Download_Minidriver`, `Write_RAM` records, `Launch_RAM`)
   and checks that the controller answers afterwards.
3. On success, resets the USB port once so macOS enumerates an already patched chip -
   the same state as after a restart - and hands the device over to macOS.
4. On failure, resets the USB port and tries again (max 3 times per boot).
5. After sleep/wake, if the chip is re-enumerated, the firmware is uploaded again.

Tested on an HP ProBook 650 G1 with an Azurewave AW-CE123H (BCM94352, `0a5c:21fb`)
on macOS Sequoia and Tahoe: cold boot, restart and sleep/wake.

## Requirements

- OpenCore
- [Lilu](https://github.com/acidanthera/Lilu) + [BlueToolFixup](https://github.com/acidanthera/BrcmPatchRAM)
  (macOS 12 and later). BlueToolFixup patches the macOS Bluetooth stack for
  non-Apple controllers and is still required; BrcmSmartPatch only uploads the firmware.

## Installation

1. Copy `BrcmSmartPatch.kext` to `EFI/OC/Kexts/`.
2. In `config.plist` -> `Kernel` -> `Add`, **disable or remove** `BrcmPatchRAM3.kext`
   and `BrcmFirmwareData.kext` (never use them together with BrcmSmartPatch).
3. Add BrcmSmartPatch **before** BlueToolFixup:

```xml
<dict>
    <key>Arch</key>
    <string>Any</string>
    <key>BundlePath</key>
    <string>BrcmSmartPatch.kext</string>
    <key>Comment</key>
    <string>Broadcom Bluetooth firmware loader</string>
    <key>Enabled</key>
    <true/>
    <key>ExecutablePath</key>
    <string>Contents/MacOS/BrcmSmartPatch</string>
    <key>MaxKernel</key>
    <string></string>
    <key>MinKernel</key>
    <string></string>
    <key>PlistPath</key>
    <string>Contents/Info.plist</string>
</dict>
```

4. Shut down, power on, check Bluetooth.

Test a new build on a USB key with its own OpenCore EFI first, not on the EFI of
your main disk.

### Boot-arg

| Boot-arg | Effect |
|---|---|
| `-bsmoff` | Disables BrcmSmartPatch (does nothing at all) |

### Check that it is loaded

```
kmutil showloaded | grep BrcmSmartPatch
```

In the log, IOUSBHostFamily shows `BrcmSmartPatch selected configuration 1`
for each step on the device:

```
log show --last boot | grep BrcmSmartPatch
```

## Build

Requires Xcode or the Command Line Tools (no Xcode project needed).
Double-click `build.tool`, or run:

```
./build.tool
```

The kext is created in `build/BrcmSmartPatch.kext` and the `build` folder opens
in the Finder. The script checks that the versions in `Info.plist` and
`src/kext_info.c` match, validates `Info.plist` and the x86_64 binary, and shows
any compiler or linker warning at the end. `./build.tool clean` removes `build/`.

To regenerate `src/Firmwares.h` and the device personalities in `Info.plist`
after changing `firmware/` or `tools/devices-source.plist`:

```
python3 tools/gen_firmwares.py
```

## Supported devices

Same device list and firmwares as BrcmPatchRAM3 / BrcmFirmwareData 2.6.9.
Having the firmware does not guarantee that a card works on a given macOS version;
that also depends on BlueToolFixup and on the card itself. Only `0a5c:21fb` has
been tested on real hardware so far.

| VID:PID | Device | Firmware |
|---|---|---|
| `0489:e032` | Broadcom Bluetooth 4.0 USB | `BCM20702A1_001.002.014.1443.1485_v5581` |
| `0489:e042` | Broadcom Bluetooth 4.0 USB | `BCM20702A1_001.002.014.1443.1484_v5580` |
| `0489:e046` | Bluetooth USB module | `BCM20702A1_001.002.014.1443.1465_v5561` |
| `0489:e047` | Bluetooth USB module | `BCM20702A1_001.002.014.1055.1061_v5157` |
| `0489:e04f` | Broadcom Bluetooth 4.0 USB | `BCM20702A1_001.002.014.1443.1486_v5582` |
| `0489:e052` | Broadcom BCM20702 Bluetooth USB Device | `BCM20702A1_001.002.014.1502.1758_v5854` |
| `0489:e055` | Bluetooth USB module | `BCM43142A0_001.001.011.0311.0331_v4427` |
| `0489:e059` | Bluetooth USB module | `BCM20702A1_001.002.014.1443.1466_v5562` |
| `0489:e062` | BCM43142 Bluetooth Adapter | `BCM43142A0_001.001.011.0277.0280_v4376` |
| `0489:e079` | Broadcom Bluetooth 4.0 USB | `BCM4335C0_003.001.009.0066.0115_v4211` |
| `0489:e07a` | Broadcom Bluetooth 4.0 USB | `BCM20702A1_001.002.014.1483.1651_v5747` |
| `0489:e087` | Bluetooth USB module | `BCM20702A1_001.002.014.1443.1532_v5628` |
| `0489:e096` | Broadcom Bluetooth 4.0 USB | `BCM43142A0_001.001.011.0311.0340_v4436` |
| `0489:e0a1` | Broadcom Bluetooth 4.1 USB | `BCM20703A1_001.001.005.0214.0414_v4510` |
| `04ca:2003` | Broadcom Bluetooth 4.0 USB | `BCM20702A1_001.002.014.1443.1488_v5584` |
| `04ca:2004` | Bluetooth USB module | `BCM20702A1_001.002.014.1443.1489_v5585` |
| `04ca:2005` | Bluetooth Module | `BCM20702A1_001.002.014.1443.1490_v5586` |
| `04ca:2006` | Bluetooth Module | `BCM43142A0_001.001.011.0311.0327_v4423` |
| `04ca:2007` | Broadcom Bluetooth 4.0 | `BCM43142A0_001.001.011.0277.0279_v4375` |
| `04ca:2009` | Bluetooth USB module | `BCM43142A0_001.001.011.0311.0330_v4426` |
| `04ca:200a` | Bluetooth USB module | `BCM20702A1_001.002.014.1443.1492_v5588` |
| `04ca:200b` | Broadcom Bluetooth 4.0 USB | `BCM20702A1_001.002.014.1443.1493_v5589` |
| `04ca:200c` | Broadcom Bluetooth 4.0 USB | `BCM20702A1_001.002.014.1443.1494_v5590` |
| `04ca:200e` | Bluetooth USB module | `BCM20702A1_001.002.014.1443.1499_v5595` |
| `04ca:200f` | Broadcom Bluetooth 4.0 USB | `BCM20702A1_001.002.014.1443.1521_v5617` |
| `04ca:2012` | Broadcom Bluetooth 4.0 USB | `BCM43142A0_001.001.011.0311.0339_v4435` |
| `04ca:2016` | Broadcom Bluetooth 4.0 USB | `BCM4335C0_003.001.009.0066.0121_v4217` |
| `04f2:b49d` | Bluetooth USB module | `BCM43142A0_001.001.011.0277.0308_v4404` |
| `04f2:b4a1` | Bluetooth USB module | `BCM43142A0_001.001.011.0311.0316_v4412` |
| `050d:065a` | Belkin Bluetooth 4.0 USB Adapter | `BCM20702A1_001.002.014.1443.1482_v5578` |
| `0930:021e` | Broadcom BCM20702 Bluetooth USB Device | `BCM20702A1_001.002.014.1502.1759_v5855` |
| `0930:021f` | Bluetooth USB module | `BCM43142A0_001.001.011.0311.0335_v4431` |
| `0930:0221` | Broadcom BCM20702 Bluetooth 4.0 USB Device | `BCM20702A1_001.002.014.1502.1762_v5858` |
| `0930:0223` | Broadcom BCM20702 Bluetooth 4.0 USB Device | `BCM20702A1_001.002.014.1502.1763_v5859` |
| `0930:0225` | Broadcom Bluetooth 4.0 USB Device | `BCM43142A0_001.001.011.0311.0334_v4430` |
| `0930:0226` | Broadcom Bluetooth 4.0 USB Device | `BCM43142A0_001.001.011.0311.0334_v4430` |
| `0930:0229` | Broadcom Bluetooth 4.0 USB Device | `BCM4335C0_003.001.009.0066.0104_v4200` |
| `0a5c:2167` | BCM43142 Bluetooth 4.0 +HS USB Device | `BCM43142A0_001.001.011.0249.0265_v4361` |
| `0a5c:2168` | BCM43162 Bluetooth 4.0 +HS USB Device | `BCM4335C0_003.001.009.0066.0108_v4204` |
| `0a5c:2169` | Broadcom BCM20702 Bluetooth USB Device | `BCM20702A1_001.002.014.1443.1462_v5558` |
| `0a5c:216a` | Dell Wireless 1708 Bluetooth 4.0 LE Device | `BCM43142A0_001.001.011.0311.0336_v4432` |
| `0a5c:216b` | Broadcom 20702 Bluetooth 4.0 Adapter | `BCM20702A1_001.002.014.1502.1768_v5864` |
| `0a5c:216c` | Broadcom 43142 Bluetooth 4.0 Adapter | `BCM43142A0_001.001.011.0311.0328_v4424` |
| `0a5c:216d` | Broadcom 43142 Bluetooth 4.0 Adapter | `BCM43142A0_001.001.011.0311.0329_v4425` |
| `0a5c:216e` | Broadcom 43162 Bluetooth 4.0 Adapter | `BCM4335C0_003.001.009.0066.0105_v4201` |
| `0a5c:216f` | DW1560 Bluetooth 4.0 LE | `BCM20702A1_001.002.014.1443.1572_v5668` |
| `0a5c:21d3` | BCM43142 Bluetooth 4.0 +HS USB Device | `BCM43142A0_001.001.011.0197.0218_v4314` |
| `0a5c:21d6` | BCM43142 Bluetooth 4.0 +HS USB Device | `BCM43142A0_001.001.011.0197.0220_v4316` |
| `0a5c:21d7` | Dell Wireless 1704 Bluetooth v4.0+HS | `BCM43142A0_001.001.011.0311.0341_v4437` |
| `0a5c:21d8` | BCM43142 Bluetooth 4.0 +HS USB Device | `BCM43142A0_001.001.011.0197.0222_v4318` |
| `0a5c:21dc` | Broadcom 43142 Bluetooth 4.0 Adapter | `BCM43142A0_001.001.011.0161.0187_v4283` |
| `0a5c:21de` | Broadcom BCM20702 Bluetooth 4.0 +HS USB Device | `BCM20702A1_001.002.014.1443.1461_v5557` |
| `0a5c:21e1` | Broadcom 20702 Bluetooth 4.0 Adapter | `BCM20702A1_001.002.014.1502.1770_v5866` |
| `0a5c:21e3` | Broadcom 20702 Bluetooth 4.0 Adapter | `BCM20702A1_001.002.014.1502.1767_v5863` |
| `0a5c:21e6` | ThinkPad Bluetooth 4.0 | `BCM20702A1_001.002.014.1502.1757_v5853` |
| `0a5c:21e8` | Broadcom BCM20702 Bluetooth 4.0 USB Device | `BCM20702A1_001.002.014.1502.1764_v5860` |
| `0a5c:21ec` | Broadcom BCM20702 Bluetooth 4.0 USB Device | `BCM20702A1_001.002.014.1443.1460_v5556` |
| `0a5c:21f1` | Broadcom Bluetooth 4.0 Adapter | `BCM20702A1_001.002.014.1502.1765_v5861` |
| `0a5c:21f3` | Broadcom Bluetooth 4.0 | `BCM20702A1_001.002.014.1502.1761_v5857` |
| `0a5c:21f4` | Broadcom Bluetooth 4.0 | `BCM20702A1_001.002.014.1502.1760_v5856` |
| `0a5c:21fb` | Broadcom 20702 Bluetooth 4.0 Adapter | `BCM20702A1_001.002.014.1502.1766_v5862` |
| `0a5c:21fd` | Broadcom BCM20702 Bluetooth 4.0 +HS USB Device | `BCM20702A1_001.002.014.1443.1463_v5559` |
| `0a5c:21fe` | Broadcom 43142 Bluetooth 4.0 Adapter | `BCM43142A0_001.001.011.0161.0186_v4282` |
| `0a5c:640b` | Broadcom Bluetooth 4.0 Adapter | `BCM20702A1_001.002.014.1502.1769_v5865` |
| `0a5c:6410` | Dell Wireless 1830 Bluetooth 4.1 LE | `BCM20703A1_001.001.005.0214.0422_v4518` |
| `0a5c:6412` | Dell Wireless 1820A Bluetooth 4.1 LE | `BCM4350C5_003.006.007.0222.4689_v4689` |
| `0a5c:6413` | Broadcom Bluetooth 4.0 USB Device | `BCM4350C5_003.006.007.0120.2118_v6214` |
| `0a5c:6414` | Broadcom Bluetooth 4.1 USB | `BCM4350C5_003.006.007.0145.2724_v6820` |
| `0a5c:6417` | Broadcom 20702 Bluetooth 4.0 | `BCM20702A1_001.002.014.1502.1780_v5876` |
| `0a5c:6418` | Broadcom 4371 Bluetooth 4.1 Adapter | `BCM4371C2_001.003.015.0093.0116_v4212` |
| `0a5c:7460` | Broadcom BCM20703 Bluetooth USB Device | `BCM20703A1_001.001.005.0214.0473_v4569` |
| `0b05:17b5` | Bluetooth Module | `BCM20702A1_001.002.014.1443.1468_v5564` |
| `0b05:17cb` | ASUS USB-BT400 | `BCM20702A1_001.002.014.1443.1467_v5563` |
| `0b05:17cf` | Bluetooth USB module | `BCM20702A1_001.002.014.1443.1469_v5565` |
| `0b05:180a` | Bluetooth USB module | `BCM20702A1_001.002.014.1443.1714_v5810` |
| `0bb4:0306` | Broadcom BCM20703 Bluetooth USB Device | `BCM20703A1_001.001.005.0214.0481_v4577` |
| `105b:e065` | Broadcom Bluetooth 4.0 | `BCM43142A0_001.001.011.0311.0312_v4408` |
| `105b:e066` | Broadcom Bluetooth 4.0 USB | `BCM20702A1_001.002.014.1443.1487_v5583` |
| `13d3:3384` | Bluetooth USB module | `BCM20702A1_001.002.014.1443.1477_v5573` |
| `13d3:3388` | BCM43142 Bluetooth 4.0 +HS USB Device | `BCM43142A0_001.001.011.0311.0332_v4428` |
| `13d3:3389` | BCM43142 Bluetooth 4.0 +HS USB Device | `BCM43142A0_001.001.011.0311.0333_v4429` |
| `13d3:3392` | Bluetooth Module | `BCM20702A1_001.002.014.1443.1478_v5574` |
| `13d3:3404` | Bluetooth Module | `BCM20702A1_001.002.014.1443.1479_v5575` |
| `13d3:3411` | Broadcom BCM20702 Bluetooth 4.0 +HS USB Device | `BCM20702A1_001.002.014.1443.1450_v5546` |
| `13d3:3413` | Bluetooth USB module | `BCM20702A1_001.002.014.1443.1481_v5577` |
| `13d3:3418` | Bluetooth USB module | `BCM20702A1_001.002.014.1443.1480_v5576` |
| `13d3:3427` | Broadcom Bluetooth 4.0 USB Device | `BCM43142A0_001.001.011.0311.0334_v4430` |
| `13d3:3435` | Bluetooth USB module | `BCM20702A1_001.002.014.1443.1501_v5597` |
| `13d3:3456` | Bluetooth USB module | `BCM20702A1_001.002.014.1443.1502_v5598` |
| `13d3:3482` | Bluetooth USB module | `BCM43142A0_001.001.011.0311.0346_v4442` |
| `13d3:3484` | Bluetooth USB module | `BCM43142A0_001.001.011.0311.0347_v4443` |
| `13d3:3504` | Bluetooth USB module | `BCM4371C2_001.003.015.0093.0118_v4214` |
| `13d3:3508` | Bluetooth USB module | `BCM4371C2_001.003.015.0093.0117_v4213` |
| `13d3:3517` | Bluetooth USB module | `BCM20702A1_001.002.014.1502.1786_v5882` |
| `145f:01a3` | Trust Bluetooth 4.0 Adapter | `BCM20702A1_001.002.014.1443.1483_v5579` |
| `185f:2167` | Broadcom Bluetooth 4.0 USB | `BCM43142A0_001.001.011.0277.0292_v4388` |
| `19ff:0239` | Micro size USB to Bluetooth Dongle | `BCM20702B0_002.001.014.0527.0557_v4653` |
| `413c:8143` | DW1550 Bluetooth 4.0 LE | `BCM20702A1_001.002.014.1443.1449_v5545` |
| `413c:8197` | Dell Wireless 380 Bluetooth 4.0 Module | `BCM20702A1_001.002.014.1443.1447_v5543` |

## Credits

- **[RehabMan](https://github.com/RehabMan/OS-X-BrcmPatchRAM)** - BrcmPatchRAM
  (RehabMan fork), the device list and firmware collection this project is based on.
- **[acidanthera](https://github.com/acidanthera/BrcmPatchRAM)** - BrcmPatchRAM3,
  BrcmFirmwareData (source of the firmwares in `firmware/`), BlueToolFixup and Lilu.
- **the-darkvoid** - original BrcmPatchRAM.
- **headkaze** - BrcmPatchRAM changes for macOS Catalina and later.
- Firmware files are the property of Broadcom.

BrcmPatchRAM is licensed under GPL-2.0 or later; the device list and firmwares
used here come from it. BrcmSmartPatch is licensed under GPL-3.0.

## Author

[chris1111](https://github.com/chris1111)
