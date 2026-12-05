# HKIA Flight Info（香港國際機場航班資訊板）

[English](README.md) · **繁體中文** · [更新日誌 (Changelog)](CHANGELOG.md)

**ZECTRIX NOTE4C 韌體 2.0.0 版本。** 直接透過 HTTPS 讀取香港國際機場（HKIA）及香港天文台（HKO）公開數據，無須任何 API Key 或帳號，在 400 × 300 四色（黑、白、黃、紅）電子紙螢幕上即時顯示離港／抵港航班、航空公司登機櫃位分段、離線機場及公共交通圖，以及赤鱲角機場即時天氣。

完成 Wi-Fi 設定後，裝置預設開啟 **PAX DEP（離港航班）**。按 **下側鍵 (Down)** 切換至下一頁，按 **上側鍵 (Up)** 切換至上一頁（雙向循環），所有時間均採用香港時間（UTC+8）。

| 頁面 | 顯示內容 |
| --- | --- |
| 1 · **PAX DEP** | 即時離港客運航班（每頁 9 班，最多 30 班）、登機閘口及客運大樓標籤、彩色狀態徽章（登機中／最後召集／閘口關閉／延誤） |
| 2 · **PAX ARR** | 即時抵港客運航班（每頁 9 班，最多 30 班）、出發機場、24 小時制預計抵港時間（ETA）、行李認領帶標籤及跨午夜日期分隔線 |
| 3 · **AIRLINES** | 即時香港機場航空公司櫃位一覽（最多 36 間營運航空公司，顯示 `T1`/`T2` 客運大樓、主要登機段及當日離港班次），離線時自動切換至內置 27 間航空公司指引 |
| 4 · **MAPS** | 兩張離線向量圖：機場登機閘口圖（`07C/25C` 中跑道與 `07R/25L` 南跑道、Y 形 T1、天際走廊、無人駕駛列車）及香港公共交通資訊圖（機場快綫、`GTC L3` 巴士、24 小時紅／綠／藍的士、海天中轉大樓 `E2`） |
| 5 · **WEATHER** | 香港天文台赤鱲角（`VHHH`）氣象儀表：氣溫條、10 格濕度計、動態 16 方位風向羅盤（標示 `RWY 07/25` 跑道軸線）及 `0–60 km/h` 風速／陣風條 |

![NOTE4C v2.0.0 五大功能頁面預覽](previews/flight-pages.png)

[下載韌體 v2.0.0（`NOTE4C-HKG-v2.0.0.bin`）](firmware/NOTE4C-HKG-v2.0.0.bin?raw=1) · [最新版連結（`NOTE4C-HKG.bin`）](firmware/NOTE4C-HKG.bin?raw=1) · [航空公司櫃位頁](previews/airlines-page.png) · [機場及公共交通圖](previews/airport-maps.png) · [機身 Wi-Fi 設定畫面](previews/wifi-setup-example.png)

## 燒錄韌體

適用於 **ZECTRIX NOTE4C 四色開發套件（PCB v1.0，ESP32-S3 N16R8 + SSD2683 面板）**。首次安裝前建議先備份原機 16 MiB Flash。

1. 以支援數據傳輸的 USB-C 線連接電腦，將 `PORT` 替換為實際序列埠（macOS 如 `/dev/cu.usbmodem…`，Windows 如 `COM4`）：

   ```sh
   python3 -m esptool --chip esp32s3 --port PORT read-flash 0x0 0x1000000 note4c-original.bin
   python3 -m esptool --chip esp32s3 --port PORT verify-flash 0x0 note4c-original.bin
   ```

2. **網頁燒錄器（推薦）：** 以桌面版 Chrome 或 Edge 開啟 [ZECTRIX 韌體更新工具](https://www.zectrix.com/en/firmware-updater.html)，選擇 **`firmware/NOTE4C-HKG-v2.0.0.bin`**（或 `NOTE4C-HKG.bin`），首次安裝請取消勾選 **Keep device settings**，確認地址為 **`0x0000`** 後刷寫並重新啟動。
3. **命令列燒錄（`esptool`）：**

   ```sh
   python3 -m esptool --chip esp32s3 --port PORT --baud 460800 write-flash 0x0 firmware/NOTE4C-HKG-v2.0.0.bin
   ```

- **檔案大小：** `1,074,112` bytes（`1,048.9 KB`，較 `v1.0.0` 縮減 `125.1 KB`）
- **SHA-256：** `af28c393f19d3e6a9aabba6040c297aff175c54b54f33d2989e444f4a8e29fcc`

## 按鍵操作

| 按鍵操作 | 功能 |
| --- | --- |
| 短按 **下鍵 (Down)** | 下一頁：`PAX DEP → PAX ARR → AIRLINES → MAPS → WEATHER` |
| 短按 **上鍵 (Up)** | 上一頁（循環切換） |
| 在航班頁短按 **正面鍵 (Front)** | 翻閱下 9 班航班（最多 30 班） |
| 在航空公司頁短按 **正面鍵 (Front)** | 翻閱下 9 間航空公司（最多 36 間即時／27 間離線指引） |
| 在地圖頁短按 **正面鍵 (Front)** | 切換 **登機閘口圖** ↔ **公共交通資訊圖** |
| 長按 **正面鍵 (Front)** ≥ 1 秒 | 立即向 HKIA／HKO 重新擷取最新資料 |
| 按住 **上鍵 (Up)** 同時按 RESET | 進入 Wi-Fi 配網模式（支援手機自動彈出 Captive Portal 登入頁） |

## v2.0.0 核心改良重點

- **全新界面及五大頁面：** 主標題改為 `HKIA Flight Info`，新增 **AIRLINES（航空公司登機段）** 頁面並以紅色 `T2` 徽章標示二號客運大樓航空公司；重繪機場跑道與 Y 形客運大樓地圖、公共交通路線圖及赤鱲角風向羅盤。
- **系統級省電架構：** 啟用 ESP-IDF Tickless Idle 與自動輕度睡眠（Light Sleep）、GPIO 中斷喚醒（支援 `GPIO0`/`18`/`39` 及面板 `BUSY`）、面板斷電前停用 SPI3 及防倒灌腳位保護、低電量自動關機（`<3250 mV`／`<3150 mV`），並在 `MAPS` 及 `AIRLINES` 閒置時自動關閉 Wi-Fi。
- **高效串流網絡與記憶體優化：** 移除 `cJSON`，改用零 DOM 串流 JSON 解析器搭配 ESP32-S3 ROM 串流 gzip 解壓（約 `177 KB → 21 KB`）及 `If-None-Match` (`304`)；天文台 3 份 CSV 共用單一 TLS Keep-Alive 連線；內置香港天文台 `Hongkong Post Root CA 3` 憑證及香港本地 NTP 時間伺服器（`stdtime.gov.hk`）。

## 預估電池續航對比（理論估算，1,000 mAh 電池）

| 使用情境 | `v1.0.0` 原版 | `v2.0.0` 優化版 | 預估提升 |
| --- | --- | --- | --- |
| **離港／抵港航班**（每 4 分鐘更新） | 約 18 – 26 小時 | **約 2.5 – 4 天** | **約 3.5 – 4 倍** |
| **機場天氣**（每 10 分鐘更新） | 約 24 – 36 小時 | **約 4 – 6 天** | **約 4 – 5 倍** |
| **航空公司／機場地圖**（Wi-Fi 自動休眠） | 約 1.5 – 2.5 天（僅地圖） | **約 10 – 14+ 天** | **約 6 – 8 倍** |

> 註：上述為功耗模型推算值；實際續航表現、電子紙刷新及按鍵喚醒仍需於實體 NOTE4C 硬件上進行實測驗證。

## 從原始碼編譯

使用 **ESP-IDF v5.5.3** 啟動環境後於專案根目錄執行：

```sh
idf.py build
idf.py merge-bin -o "$(pwd)/firmware/NOTE4C-HKG-v2.0.0.bin"
```
