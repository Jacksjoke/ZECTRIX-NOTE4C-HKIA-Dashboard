# HKIA Flight Info — Release V2.0.0

> **Target hardware:** ZECTRIX NOTE4C Dev Kit (PCB v1.0 · ESP32-S3 N16R8 · 4.2" 4-color SSD2683 e-paper)  
> **SDK:** ESP-IDF v5.5.3 · **Release date:** 2026-12-05

## Highlights

- **5-Page Aviation UI (`HKIA Flight Info`):** Redesigned 4-color e-paper interface with compact masthead, 9-row pill-badged FIDS departure/arrival boards, and a brand-new **AIRLINES** check-in page right after **PAX ARR**.
- **Airlines Check-In Directory (`AIRLINES`):** Extracts live HKIA operating carriers, `T1`/`T2` terminal badges (bold **red `T2`** warnings), top 3 check-in aisles (`A/C/D`, `U`, `Q/R`, `Q/QS/S`…), and daily departures directly from the `PAX DEP` stream with zero extra traffic — plus a built-in 27-airline offline check-in guide.
- **Redesigned Airfield & Public Transport Maps (`MAPS`):**
  - **Map 1 (Boarding Gates):** Stylized tarmac runways (`07C/25C` & `07R/25L`), aviation compass rose, 3D-shadowed Y-shaped Terminal 1 with jetbridge stubs, elevated yellow Sky Bridge over a taxiing jet silhouette, and circular-node red APM line.
  - **Map 2 (Public Transport):** Full-width 4-station **Airport Express** schematic (`Airport → Tsing Yi 14m → Kowloon 21m → Central 24m`, `05:54–00:48`, `EVERY 10m`), **GTC L3 Public Buses** (`A11-A47`, `S1 / S64`, `N / NA` night buses, `B4` HZMB Port), 24h color-coded HK Taxis, and **SkyPier `E2`**.
- **Aviation Weather Instrument (`WEATHER`):** Temperature bar, 10-block humidity meter, dynamic 16-point wind compass with `RWY 07/25` axis, and `0–60 km/h` wind/gust bar over a single keep-alive TLS session with `Hongkong Post Root CA 3`.
- **Deep Power, Network & Memory Optimizations:** Automatic light sleep + FreeRTOS tickless idle, GPIO interrupt wakeup (`GPIO0`/`18`/`39` & `BUSY`), SPI3 teardown + pin parking before panel rail off, Wi-Fi suspend on `MAPS` and `AIRLINES`, zero-DOM streaming JSON parser (removing `cJSON`), ESP32-S3 ROM streaming gzip (`~177 KB → ~21 KB`) + `If-None-Match` (`304`), automatic Captive Portal DNS, and low-battery clean shutdown (`<3250 mV` / `<3150 mV`).

![NOTE4C v2.0.0 dashboard pages](https://raw.githubusercontent.com/Jacksjoke/ZECTRIX-NOTE4C-HKIA-Dashboard/main/previews/flight-pages.png)

## Firmware Downloads & Checksums

| File | Flash Address | Size | SHA-256 |
| --- | --- | ---: | --- |
| `NOTE4C-HKG-v2.0.0.bin` (`NOTE4C-HKG.bin`) | `0x0000` (merged full-flash image) | `1,074,112` bytes (`1,048.9 KB`, `-125.1 KB` vs `v1.0.0`) | `af28c393f19d3e6a9aabba6040c297aff175c54b54f33d2989e444f4a8e29fcc` |

### Quick Flash

- **Web Updater:** Open [ZECTRIX Firmware Updater](https://www.zectrix.com/en/firmware-updater.html) in desktop Chrome or Edge, select **`NOTE4C-HKG-v2.0.0.bin`**, clear *Keep device settings* on first install, confirm address **`0x0000`**, and flash.
- **CLI (`esptool`):**
  ```sh
  python3 -m esptool --chip esp32s3 --port PORT --baud 460800 write-flash 0x0 NOTE4C-HKG-v2.0.0.bin
  ```

## Estimated Battery Life (Analytical Model · 1,000 mAh LiPo)

| Mode | `V1.0.0` | `V2.0.0` | Estimated Gain |
| --- | --- | --- | --- |
| **PAX DEP / PAX ARR** (4-min poll) | ~18 – 26 h | **~2.5 – 4 days** | **~3.5× – 4×** |
| **WEATHER** (10-min HKO poll) | ~24 – 36 h | **~4 – 6 days** | **~4× – 5×** |
| **AIRLINES / MAPS** (Wi-Fi suspended idle) | ~1.5 – 2.5 days *(Maps only)* | **~10 – 14+ days** | **~6× – 8×** |

## Verification Status

- [x] `idf.py build` passes with zero warnings in `main/` (`hkg_board v2.0.0`, ESP-IDF `v5.5.3`)
- [x] Merged image byte size (`1,074,112` B) and SHA-256 verified
- [x] Differential parser & streaming gzip tests pass bit-for-bit under `-Wall -Wextra -Werror -fsanitize=address,undefined`
- [x] All 11 rendered 400 × 300 4-color screen states visually inspected pixel-by-pixel
- [x] Security audit confirms zero API keys, credentials, or local paths in repo and `.bin`
- [ ] Physical on-device hardware verification (SSD2683 refresh, light-sleep GPIO wake, real Wi-Fi & LiPo discharge test)

## 繁體中文摘要

- **全新五大頁面界面（`HKIA Flight Info`）：** 統一航空標頭設計、9 行彩色徽章離／抵港航班表，並在 **PAX ARR** 後新增 **AIRLINES（航空公司登機段）** 頁面（紅色 `T2` 徽章標示二號客運大樓航空公司，內置離線指引）。
- **重新繪製機場與交通圖：** 登機閘口圖加入中／南跑道（`07C/25C`、`07R/25L`）、Y 形一號客運大樓及天際走廊；公共交通圖專注顯示機場快綫四站（`05:54–00:48`）、`GTC L3` 公共巴士（`A11-A47`、`S1/S64`、`N/NA` 通宵車、`B4` 港珠澳大橋口岸）、24 小時的士及海天中轉大樓 `E2`。
- **深度省電與串流優化：** 自動輕度睡眠、GPIO 中斷喚醒、面板斷電前 SPI3 防倒灌、地圖及航空公司頁閒置停用 Wi-Fi、零 DOM 串流 JSON + ROM gzip 解壓（縮減約 88% 流量）及低電量保護關機，韌體體積較 `V1.0.0` 再縮減 `125.1 KB`。

**Full Changelog:** https://github.com/Jacksjoke/ZECTRIX-NOTE4C-HKIA-Dashboard/compare/V1.0.0...V2.0.0
