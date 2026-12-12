[🇧🇷 Português](README.md) · 🇺🇸 English

# Brisa Vídeos

Video list and playback.

Part of **[Brisa OS](https://github.com/Brisa-OS/brisa-os)**, a lightweight, touch-first Linux system for the Ainol
Novo 7 tablet (Allwinner A13). Development happens in `brisa-os`; this repository is a copy synced on every
release, for those who want to study or reuse just this program. The interface text is in Brazilian Portuguese.

## Hardware

Brisa OS was built and tested on **one specific device**. Other hardware needs adapting (the DTS, U-Boot, drivers
and touch calibration are this tablet's), but the interface, the store and the apps do not depend on it: see
[which tablets are most likely to work](https://github.com/Brisa-OS/brisa-os/blob/main/docs/en/compatibility.md) and
[how to port it](https://github.com/Brisa-OS/brisa-os/blob/main/docs/en/porting.md).

| Item | Part |
|---|---|
| Tablet | **Ainol Novo 7 Rainbow** (7"), generic **SC3076N_V02** mainboard (revision V02, 2012; used by several brands) |
| SoC | **Allwinner A13** (sun5i): single **ARM Cortex-A8** core at 1 GHz, **Mali-400 MP1** GPU (Mesa/lima) |
| PMIC | X-Powers **AXP209** |
| RAM | **512 MB** DDR3 (2× SK Hynix H5TQ2G83EFR, 16-bit bus) |
| Storage | 4 GB **Hynix H27UBG8T2BTR** NAND (MLC, used in SLC mode = ~2 GB) + microSD |
| Display | 7" RGB LCD, **800×480**, LED backlight |
| Touch | capacitive, LT70020A1 sensor with a **Silead GSL1680** controller (I2C) |
| Wi-Fi | **Realtek RTL8188EUS** (USB, 802.11n; swapped in by the author, `rtl8xxxu` driver). Original: MediaTek MT7601U |
| Battery | 3.7 V, 2300 mAh |
| Buttons | Power, Volume −/+, Home (LRADC) |
| Ports | micro-USB OTG (also used in FEL mode for flashing), microSD, DC charger, headphones |

Details, board photos and the reverse-engineering diary (in Portuguese): [`docs/01-hardware.md`](https://github.com/Brisa-OS/brisa-os/blob/main/docs/01-hardware.md).

## Contents

- `src/`: source code (C + cairo + Xlib, using the shared library [brisa-base](https://github.com/Brisa-OS/brisa-base));
- `Config.in` and `*.mk`: Buildroot package (BR2_EXTERNAL of `brisa-os`);
- `raiz/` (when present): scripts installed into the system at the same path (e.g. `raiz/usr/bin/...`).

## Build

Inside `brisa-os`, the program is built by `scripts/03-build-linux.sh`. Standalone, on a Linux machine with X11:

```bash
gcc -O2 -I<path to brisa-base> src/*.c $(pkg-config --cflags --libs cairo x11) -lm
```

## Authors

Created together by **Alan Grossi** and **Claude** (Anthropic) in 2026: Alan defines the product, builds and tests
the hardware and approves every release; Claude, through Claude Code, writes the code, the build scripts and the
documentation. Commits carry both names.

## License

GPL-3.0.
