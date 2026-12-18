# HKIA Flight Info — Release V3.0.0

> **Target hardware:** ZECTRIX NOTE4C Dev Kit (PCB v1.0 · ESP32-S3 N16R8 · 4.2" 4-color SSD2683 e-paper)  
> **SDK:** ESP-IDF v5.5.3 · **Release date:** 2026-12-18

## Highlights

- **First-Time Install Welcome Index Poster:** Minimalist double-framed poster displayed once on fresh installation before Wi-Fi is configured, featuring the `[HKG]` aviation wings crest and a custom Chek Lap Kok / Lantau skyline silhouette (climbing jet, Sky Bridge, Terminal 1 vaulted concourse, ATC Tower, Terminal 2). Waits in ultra-low-power Wi-Fi-OFF light sleep until any button starts setup.
- **Automatic Live Page Cycling (`AUTO`):** Rotates `PAX DEP → PAX ARR → AIRLINES → WEATHER → PAX DEP` every `5 min` by default (configurable `3 / 5 / 10 / 15 min`), auto-pauses on manual button presses for `10 min` (configurable `5 / 10 / 15 min`), shows solid/hollow `AUTO` masthead badges, and coalesces upcoming switches within a 90 s guard window to avoid wasted refreshes.
- **On-Device Interactive Settings Menu (`Hold OK ≥ 10 s`):** Opens live at the 10-second mark (with release disarmed) from any page without needing a RESET pinhole — toggle Auto-Switch ON/OFF, adjust cycle & auto-resume intervals, trigger `Sync HKIA & HKO Data Now`, launch the **Wi-Fi QR Setup AP** directly (cancellable back when Wi-Fi is saved), and inspect live `Connected: <SSID> (<IP>)` / Standby status. All settings persist in NVS.
- **Upgraded 3RS Airfield Gate Map (Map 1):** Adds HKIA's **Third / North Runway (`07L/25R`)**, **T2 Concourse** with solid red **`Upcoming`** badge and underground APM tunnel, plus Terminal 1 East Hall **Level 4 Remote Bus Gates (`511–515` & `520–524`)**.
- **Unified `OK` Controls & Bidirectional Subpage Paging:** Renamed all on-screen `Front` labels to **`OK`**; added **Hold `UP`/`DOWN` `1–5 s`** for previous/next subpage on `PAX DEP`, `PAX ARR`, and `AIRLINES`, and scoped **Hold `OK` `1–5 s`** to HKO Weather live refresh (with safe dead zones for cancelled holds).
- **Network, Gzip & Clock Reliability Fixes:** Fixed intermittent `INVALID AIRPORT DATA` (contiguous PSRAM gzip decompression + automatic retry + `WIFI_PS_MIN_MODEM` during active TLS fetch + midnight/leftover-bucket parser tolerance), fixed HKO `304` keep-alive stalls & shortened weather polling to `5 min` (`60 s` retry if CSVs are staggered mid-publish), added continuous HTTP `Date:` clock alignment against light-sleep RC drift, and enabled `CONFIG_USJ_NO_AUTO_LS_ON_CONNECTION=y` for reliable USB serial access when plugged into a computer.

![NOTE4C V3.0.0 Welcome Index and Settings UI](https://raw.githubusercontent.com/Jacksjoke/ZECTRIX-NOTE4C-HKIA-Dashboard/main/previews/welcome-settings.png)

![NOTE4C V3.0.0 dashboard pages](https://raw.githubusercontent.com/Jacksjoke/ZECTRIX-NOTE4C-HKIA-Dashboard/main/previews/flight-pages.png)

## Firmware Downloads & Checksums

| File | Flash Address | Size | SHA-256 |
| --- | --- | ---: | --- |
| `NOTE4C-HKG-v3.0.0.bin` (`NOTE4C-HKG.bin`) | `0x0000` (merged full-flash image) | `1,080,912` bytes (`1,055.6 KB`) | `94fcd3b1ce370b6116e123a01a9cd1b076212e4210623a630f44fbc4a7b34072` |

### Quick Flash

- **Web Updater:** Open [ZECTRIX Firmware Updater](https://www.zectrix.com/en/firmware-updater.html) in desktop Chrome or Edge, select **`NOTE4C-HKG-v3.0.0.bin`**, clear *Keep device settings* on first install, confirm address **`0x0000`**, and flash.
- **CLI (`esptool`):**
  ```sh
  python3 -m esptool --chip esp32s3 --port PORT --baud 460800 write-flash 0x0 NOTE4C-HKG-v3.0.0.bin
  ```

## Controls Quick Reference

| Action | `PAX DEP` / `PAX ARR` / `AIRLINES` | `MAPS` | `WEATHER` | `Settings` |
| --- | --- | --- | --- | --- |
| **Tap `UP` / `DOWN`** | Previous / Next main page | Previous / Next page | Previous / Next page | Move cursor |
| **Hold `UP` / `DOWN` (`1–5 s`)** | **Previous / Next subpage** (9 rows, wraps) | — | — | Move cursor |
| **Tap `OK`** | Next subpage | Toggle **Map 1 ↔ Map 2** | — | Select / toggle |
| **Hold `OK` (`1–5 s`)** | — | — | **Refresh HKO Weather** | **Save & Back** |
| **Hold `OK` (`≥ 10 s`)** | **Open Settings** *(fires live at 10 s)* | **Open Settings** | **Open Settings** | Save & Back |

## Estimated Battery Life (24 h Discrete-Event Simulation · 2,000 mAh LiPo)

| Mode | Daily Energy vs Manual `PAX DEP` | Estimated Runtime |
| --- | --- | --- |
| **`V3.0.0` Auto-Switch (5 min default)** | **+0.4% to +2.8%** | **~9.1 – 15.3 days** |
| **`V3.0.0` Auto-Switch (10 min)** | **-5% to -7%** | **~9.7 – 16.2 days** |
| **`V3.0.0` Manual `PAX DEP` / `PAX ARR`** | Baseline (`0%`) | **~9.3 – 15.4 days** |
| **`V3.0.0` Manual `MAPS` / `AIRLINES`** | Wi-Fi OFF idle | **~20 – 28+ days** |

## Verification Status

- [x] `idf.py build` passes with zero warnings in `main/` (`hkg_board 3.0.0`, ESP-IDF `v5.5.3`, 34% app partition free)
- [x] Merged image byte size (`1,080,912` B) and SHA-256 verified
- [x] Host JSON parser, streaming gzip, key FSM & subpage wrap tests pass under `-Wall -Wextra -Werror -fsanitize=address,undefined`
- [x] All 13 rendered `400 × 300` 4-color screen states visually inspected pixel-by-pixel
- [x] Security & privacy audit confirms zero API keys, credentials, or personal/local paths in repo, previews, and `.bin`
- [ ] Physical on-device hardware verification (SSD2683 refresh, `Hold OK 10 s`, light-sleep GPIO wake, real Wi-Fi & LiPo discharge test)

## 繁體中文摘要

- **首次安裝歡迎封面頁：** 全新安裝時顯示赤鱲角機場天際線封面（`HKIA Flight Info · V3.0.0`），關閉 Wi-Fi 輕度睡眠待機，按任意鍵即進入 Wi-Fi 配網。
- **自動輪播與機身互動設定（`Hold OK ≥ 10 s`）：** 預設每 5 分鐘自動輪播 `PAX DEP → PAX ARR → AIRLINES → WEATHER`，手動操作後暫停 10 分鐘自動恢復；長按 **OK 鍵 10 秒** 開啟設定選單，可直接調整輪播開關／間隔、立即同步、檢視 SSID／IP 及免戳 RESET 啟動 Wi-Fi QR 配網。
- **三跑道（3RS）機場閘口圖升級：** 新增北跑道 `07L/25R`、T2 客運廊（`Upcoming` 紅底徽章及地下 APM 虛線）及東大堂 L4 巴士閘口 `511–515`／`520–524`。
- **統一 `OK` 按鍵及雙向子頁翻頁：** 全機提示文字改為 `OK`；長按 `UP`/`DOWN` `1–5 秒` 支援航班及航空公司頁上下子頁翻頁，長按 `OK` `1–5 秒` 即時重新整理天文台天氣。
- **數據更新穩定性與校時修正：** 修正 ROM gzip 分段解壓引致之偶發性 `INVALID AIRPORT DATA`（改用 PSRAM 連續解壓、自動重試與跨午夜容錯）；修正天文台 `304` 連線卡住並縮短天氣輪詢至 `5 分鐘`（資料錯開時 `60 秒` 重試）；透過 HTTPS `Date:` 標頭自動校正輕度睡眠時鐘漂移，並於插線時保持 USB 序列埠連線。

**Full Changelog:** https://github.com/Jacksjoke/ZECTRIX-NOTE4C-HKIA-Dashboard/compare/V2.0.0...V3.0.0
