# HKIA Flight Info — Release vX.Y.Z

> **Target hardware:** ZECTRIX NOTE4C Dev Kit (PCB v1.0 · ESP32-S3 N16R8 · 4.2" 4-color SSD2683 e-paper)  
> **SDK:** ESP-IDF v5.5.3 · **Release date:** YYYY-MM-DD

## Highlights

- **Feature / UI:** Brief summary of headline user-facing change.
- **Power / Performance:** Brief summary of battery, memory, or network improvement.
- **Reliability / Fixes:** Brief summary of bug fixes.

## Firmware Downloads & Checksums

| File | Flash Address | Size | SHA-256 |
| --- | --- | ---: | --- |
| `NOTE4C-HKG-vX.Y.Z.bin` | `0x0000` (merged full-flash image) | `X,XXX,XXX` bytes (`X,XXX.X KB`) | `<sha256-merged>` |
| `hkg_board.bin` *(optional app-only)* | `0x10000` (keeps existing NVS Wi-Fi) | `X,XXX,XXX` bytes (`XX%` free) | `<sha256-app>` |

### Quick Flash

- **Web Updater:** Open [ZECTRIX Firmware Updater](https://www.zectrix.com/en/firmware-updater.html) in Chrome/Edge, choose `NOTE4C-HKG-vX.Y.Z.bin`, set address **`0x0000`**, and flash.
- **CLI (`esptool`):**
  ```sh
  python3 -m esptool --chip esp32s3 --port PORT --baud 460800 write-flash 0x0 NOTE4C-HKG-vX.Y.Z.bin
  ```

## What's Changed

### Added
- 

### Changed & Optimized
- 

### Fixed
- 

### Removed
- 

## Verification Checklist

- [ ] `idf.py build` passes cleanly with zero warnings in `main/` (`PROJECT_VER` updated in `CMakeLists.txt`)
- [ ] `idf.py merge-bin` image matches documented byte size and SHA-256
- [ ] Host differential & sanitizer tests pass (`-Wall -Wextra -Werror -fsanitize=address,undefined`)
- [ ] All rendered 400 × 300 4-color previews visually inspected
- [ ] Security audit confirms zero API keys, credentials, or local paths in repo and `.bin`
- [ ] On-device NOTE4C hardware check (SSD2683 refresh, GPIO wakeup, Wi-Fi portal, battery reading)

## 繁體中文摘要

- **新功能：** 
- **效能與省電：** 
- **修正項目：** 

**Full Changelog:** https://github.com/Jacksjoke/ZECTRIX-NOTE4C-HKIA-Dashboard/compare/V<PREV>...VX.Y.Z
