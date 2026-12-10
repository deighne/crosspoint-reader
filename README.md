# Cosmic Comic

**Cosmic Comic** is an open-source e-reader firmware fork of [CrossPoint Reader](https://github.com/crosspoint-reader/crosspoint-reader), tailored for the **Xteink X4 Classic (`x4c`)** with a comic/manga-inspired UI, landscape home support, and reader UX improvements.

## What's New in Cosmic Comic

- **Comic Home & Unified UI**: Comic dock navigation, full-bleed cover art on Home, unified overlay menus (Settings, Library, Chapter Select, OPDS, Plugins, Reader Menu), and aligned status bar indicators.
- **Landscape Home Mode**: Supports both CW and CCW orientations with horizontal split cards and physical button alignment (configurable in Settings).
- **Reader & EPUB Fixes**: Orientation-aware tilt-to-turn (`gy` sign inversion for CW/CCW), long-press button action to toggle tilt-to-turn, EPUB `*:type="toc"` navigation support, and `cover.jpg` fallback detection.
- **Standalone OTA**: In-device OTA checks and installs releases directly from [`deighne/cosmic-comic`](https://github.com/deighne/cosmic-comic/releases).

## Inherited CrossPoint Capabilities

- **Formats & Reader Engine**: `.epub` (EPUB 2/3, embedded styles, hyphenation, kerning, tables, CJK ruby, footnotes, bookmarks, [StarDict](docs/dictionary.md) lookup, KOReader sync), `.xtc/.xtch`, `.txt`, and `.bmp`.
- **Library & Wireless**: Indexed title/author search, folder browser, file transfer web UI, EPUB optimizer, WebSocket uploads, WebDAV, Calibre wireless connect, OPDS browser, and SD-card plugins ([plugin guide](docs/sd-plugins.md)).
- **Customization**: Multiple themes, custom sleep screens, front/side button remapping, custom `.ttf`/`.otf`/`.ttc`/`.cpfont` SD-card fonts ([font guide](docs/sd-card-fonts.md)), and 34 UI languages.

---

## Installing Firmware

### OTA Update (from an existing CrossPoint / Cosmic Comic install)

On Wi-Fi, open **Settings → Check for Updates** to pull the latest `x4c` release from [`deighne/cosmic-comic`](https://github.com/deighne/cosmic-comic/releases), or upload `crosspoint-<version>-x4c.bin` (renamed to `firmware.bin` if using File Transfer) via the device's web interface.

### Web Installer (Custom `.bin`)

1. Download `crosspoint-<version>-x4c.bin` from [Releases](https://github.com/deighne/cosmic-comic/releases) (or build it yourself).
2. Connect your X4 Classic via USB-C and wake/unlock the device.
3. Open https://crosspointreader.com/#flash-tools, select your device, click **Custom .bin**, and upload the `.bin` file.

### Command Line (`esptool`)

1. Install [`esptool`](https://github.com/espressif/esptool): `pip install esptool`
2. Connect your device via USB-C and find its serial port (on macOS: `/dev/cu.usbmodem*`; on Linux: `/dev/ttyACM*`).
3. Flash the firmware:

```bash
esptool.py --chip esp32s3 --port /dev/ttyACM0 --baud 921600 write_flash 0x10000 crosspoint-<version>-x4c.bin
```

> ### ⚠️ USB-locked devices (Xteink Unlocker)
>
> Some third-party Xteink units (e.g., from AliExpress) ship with USB flashing locked; units bought directly from xteink.com are unlocked. Only use the unlocker at https://crosspointreader.com/#unlock-tool if the serial port does not appear—and note that the unlocker itself only officially supports CrossPoint and CrossInk.

---

## Development Quick Start

### Prerequisites

- [pioarduino PlatformIO Core](https://github.com/pioarduino/platformio-core) or [VS Code + pioarduino IDE](https://github.com/pioarduino/pioarduino-vscode-ide)
- Python 3.8+
- `clang-format` 21 (for formatting checks)

### Clone & Build

```bash
git clone --recursive https://github.com/deighne/cosmic-comic
cd cosmic-comic
pio run -e x4c
```

Flash over USB:

```bash
pio run -e x4c --target upload
```

Monitor serial logs:

```bash
python3 -m pip install pyserial colorama matplotlib
python3 scripts/debugging_monitor.py /dev/cu.usbmodem2101
```

### Pre-PR Checks

```bash
./bin/clang-format-fix
pio check -e default
pio run -e x4c
```

---

## Documentation & Internals

- [User Guide](./USER_GUIDE.md)
- [Web Server Usage](./docs/webserver.md) & [Endpoints](./docs/webserver-endpoints.md)
- [SD-Card Fonts](./docs/sd-card-fonts.md) & [SD-Card Plugins](./docs/sd-plugins.md)
- [File Formats & `.crosspoint/` SD Cache](./docs/file-formats.md)

---

## Upstream Attribution

Cosmic Comic is forked from [**CrossPoint Reader**](https://github.com/crosspoint-reader/crosspoint-reader). Upstream CrossPoint supports additional boards (X3, X4, X4Pro, Seeed reTerminal Sticky, M5PaperMono, Metalio E-Ink 4, EEGOREAD A4, Boox Picco) and includes community forks such as [CrossInk](https://github.com/uxjulia/CrossInk), [papyrix-reader](https://github.com/bigbag/papyrix-reader), [inx](https://github.com/obijuankenobiii/inx), and [Witch(hunt) Reader](https://github.com/jpirnay/witchhunt-reader).

Cosmic Comic and CrossPoint Reader are **not affiliated with Xteink or any device manufacturer**.
