# HKIA Flight Info

**English** · [繁體中文](README.zh-HK.md) · [Changelog](CHANGELOG.md)

**Release 2.0.0 for the ZECTRIX NOTE4C.** Follow live passenger departures and arrivals at Hong Kong International Airport (HKIA), check airline Terminal 1 / Terminal 2 check-in aisles, browse offline airfield and public transport maps, and view live Hong Kong Observatory (HKO) weather at Chek Lap Kok (`VHHH`). The firmware reads public HKIA and HKO feeds directly over HTTPS — **no API key or account is required**.

The ZECTRIX NOTE4C renders five pages on its 400 × 300 four-color (black, white, yellow, red) e-paper display. After Wi-Fi setup, it starts on **PAX DEP**. Press **Down** for the next page or **Up** for the previous page (wrapping in either direction). All flight and weather timestamps use Hong Kong Time (UTC+8).

| Page | Information |
| --- | --- |
| 1 · **PAX DEP** | Live passenger departures (9 per page, up to 30), gate & terminal badges, color-coded boarding / final call / closed / delayed pills |
| 2 · **PAX ARR** | Live passenger arrivals (9 per page, up to 30), origin codes, ETA in 24-hour HKT, baggage belt badges, and midnight rollover dividers |
| 3 · **AIRLINES** | Live HKIA carrier check-in directory (up to 36 operating airlines with `T1`/`T2` badges, top check-in aisles, daily departures) plus a 27-airline built-in offline check-in guide |
| 4 · **MAPS** | Two built-in offline graphics: Airfield Boarding Gates (`07C/25C` & `07R/25L` runways, Y-shaped T1, Sky Bridge, APM) and Hong Kong Public Transport (`Airport Express`, `GTC L3` buses, `24h` taxis, `SkyPier E2`) |
| 5 · **WEATHER** | Live HKO Chek Lap Kok (`VHHH`) instrument view: temperature bar, 10-block humidity gauge, dynamic 16-point wind compass with `RWY 07/25` axis, and `0–60 km/h` wind/gust bar |

![All NOTE4C v2.0.0 dashboard pages](previews/flight-pages.png)

[Download firmware v2.0.0 (`NOTE4C-HKG-v2.0.0.bin`)](firmware/NOTE4C-HKG-v2.0.0.bin?raw=1) · [Latest alias (`NOTE4C-HKG.bin`)](firmware/NOTE4C-HKG.bin?raw=1) · [Airlines check-in page](previews/airlines-page.png) · [Airfield & public transport maps](previews/airport-maps.png) · [Wi-Fi setup on device](previews/wifi-setup-example.png) · [Wi-Fi setup on phone](previews/wifi-network-picker.png)

## Install the supplied firmware

Use a **four-color NOTE4C Dev Kit, PCB v1.0**, with an ESP32-S3 N16R8 and SSD2683 panel. Installation replaces the running firmware and partition layout. Back up the full 16 MiB flash before your first install. [ZECTRIX NOTE4C quick start](https://wiki.zectrix.com/en/hardware/note4c/quick-start)

1. Connect a USB-C **data** cable. With `esptool` installed, replace `PORT` below with your serial port (e.g. `/dev/cu.usbmodem…` on macOS or `COM4` on Windows).
2. Read and verify a full backup before flashing (keep the 16,777,216-byte image for recovery):

   ```sh
   python3 -m esptool --chip esp32s3 --port PORT read-flash 0x0 0x1000000 note4c-original.bin
   python3 -m esptool --chip esp32s3 --port PORT verify-flash 0x0 note4c-original.bin
   ```

3. **Web Updater:** Open the [ZECTRIX firmware updater](https://www.zectrix.com/en/firmware-updater.html) in desktop Chrome or Edge, select **`firmware/NOTE4C-HKG-v2.0.0.bin`** (or `NOTE4C-HKG.bin`), clear **Keep device settings** for a fresh install, leave the updater's Wi-Fi fields empty, confirm address **`0x0000`**, install, and restart.
4. **CLI (`esptool`):** Alternatively, flash the merged image directly at `0x0`:

   ```sh
   python3 -m esptool --chip esp32s3 --port PORT --baud 460800 write-flash 0x0 firmware/NOTE4C-HKG-v2.0.0.bin
   ```

If the port does not appear, hold the round **front BOOT** button, tap the left **RESET** pinhole, release BOOT, and re-select the port. A normal reset returns to the dashboard. [Espressif flash commands](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/esptool/basic-commands.html)

| File | Flash Address | Size | SHA-256 |
| --- | --- | ---: | --- |
| [`firmware/NOTE4C-HKG-v2.0.0.bin`](firmware/NOTE4C-HKG-v2.0.0.bin?raw=1) (`NOTE4C-HKG.bin`) | `0x0000` (merged full image) | `1,074,112` bytes (`1,048.9 KB`) | `af28c393f19d3e6a9aabba6040c297aff175c54b54f33d2989e444f4a8e29fcc` |

*(Compared with `v1.0.0`'s `1,199,248` bytes, `v2.0.0` is `125.1 KB` smaller even with the new Airlines page, redesigned graphics, and bundled HKO root CA.)*

## Connect to Wi-Fi

On first boot, scan the **Wi-Fi QR code on the NOTE4C** with your phone camera and accept the prompt to join the temporary **HKG-Board-xxxx** WPA2 setup network (a fresh random password is generated per session).

- **Automatic Captive Portal:** The firmware runs a lightweight UDP port-53 DNS responder and HTTP 404 redirect so iOS, Android, macOS, and Windows automatically open the setup page without typing an IP address. You can also open `http://192.168.4.1` manually.
- **Instant Network List:** Visible **2.4 GHz** networks are pre-scanned in STA mode before AP startup and listed strongest-first. Tap your network, enter the password if prompted, and choose **Save and restart** (handled cleanly on the main task after the HTTP response completes).
- **On-Device Controls:** **Up** and **Down** cycle between the QR code and groups of five nearby networks (with 3-bar signal strength icons and `WPA`/`Open`/`Unsupp` pills); **Front** rescans when viewing the network list.
- **Re-entering Setup Later:** Hold the **upper side button (Up)**, tap RESET, and keep holding Up until the Wi-Fi setup screen appears.

## Use the board

| Action | Result |
| --- | --- |
| Lower side button (**Down**) | Next page: `PAX DEP → PAX ARR → AIRLINES → MAPS → WEATHER → PAX DEP` |
| Upper side button (**Up**) | Previous page (wraps from `PAX DEP` to `WEATHER`) |
| Tap **Front** on `PAX DEP` / `PAX ARR` | Next 9 flights (up to 30), wrapping back to 1–9 |
| Tap **Front** on `AIRLINES` | Next 9 airlines (up to 36 live / 27 offline guide), wrapping back to 1–9 |
| Tap **Front** on `MAPS` | Toggle between **Boarding gates** (Map 1) and **Public transport** (Map 2) |
| Hold **Front** ≥ 1 s on `PAX DEP`, `PAX ARR`, `AIRLINES`, or `WEATHER` | Trigger an immediate live network refresh |

### Flight boards (`PAX DEP` & `PAX ARR`)

Both passenger boards display up to 30 upcoming flights from the current Hong Kong minute through the next 24 hours, 9 rows per screen with pagination dots and high-contrast status pills:

- **Visual hierarchy:** Active gates and belts highlight in yellow pills; **Boarding** appears as a bordered yellow pill; **Final Call**, **Gate Closed**, **Cancelled**, and **Diverted** stand out as solid red pills with white text. When flights cross midnight, a yellow date badge (`05 Dec`) marks the rollover row.
- **Smart timing & expiry:** The large 24-hour HKT clock shows HKIA's revised estimate when available, otherwise the scheduled time. Confirmed departures (`Dep`/`Departed`), arrivals (`Landed`/`At gate`), and elapsed minutes are automatically pruned by the device clock even while offline.
- **Polling & bandwidth:** Polls the active board every **240 seconds (4 minutes)** using HTTP `Accept-Encoding: gzip` (decompressed on the fly via ESP32-S3 ROM `tinfl_decompress`, cutting ~177 KB JSON down to ~21 KB) and `If-None-Match` (`304 Not Modified`) to skip unchanged payloads. Coinciding flight expiry and poll deadlines merge into a single e-paper refresh.

### Airlines (`AIRLINES`)

The Airlines page summarizes operating carriers and their check-in locations at HKIA:

- **Zero extra traffic:** Live airline summaries (`T1`/`T2` primary terminal, top 3 most-used check-in aisles such as `A/C/D`, `U`, `Q/R`, and daily departure counts) are extracted directly during the existing `PAX DEP` streaming parse.
- **Clear terminal warnings:** Hong Kong's four home carriers (`CX`, `UO`, `HX`, `HB`) use solid black/yellow code badges; **Terminal 2** carriers (`UO`, `HX`, `HB`, `5J`, `AK`, etc.) display bold **red `T2`** badges so passengers immediately spot T2 check-in counters; check-in aisles sit in high-contrast yellow pills.
- **Offline Check-in Guide & Wi-Fi sleep:** If `PAX DEP` has not been fetched yet or the network is unavailable, a curated 27-airline HKIA check-in directory displays automatically (`GUIDE` badge). Once rendered, the Airlines page suspends Wi-Fi while idle (hold **Front** to force a live refresh).

### Airport Maps (`MAPS`)

Both maps are rendered entirely offline from firmware primitives and **suspend Wi-Fi (`esp_wifi_stop`)** while displayed to maximize battery life:

1. **Map 1 · Boarding gates:** Stylized tarmac runways (**Centre `07C/25C`** and **South `07R/25L`**) with threshold markings and dashed centerlines, red-tipped aviation North compass, 3D-shadowed chamfered concourses (`Midfield 201–230`, `Satellite 13–21`, `T2 Security`), 14-vertex Y-shaped **Terminal 1** (`T1 West 40–80` & `T1 East 1–12 / 22–36`) with jetbridge stubs, elevated yellow **Sky Bridge** (`~5m walk`) spanning a taxiway with a taxiing jet silhouette, and the red **APM** spine with circular station hubs.
2. **Map 2 · Public transport:** Full-width **Airport Express (MTR)** 4-station route graph (`Airport → Tsing Yi 14m → Kowloon 21m → Central 24m`, `05:54–00:48`, `EVERY 10m`), **Public Buses (`GTC L3`)** covering `A11-A47` (`HK, Kln & NT`, `45–60m`), `S1 / S64` (`Tung Chung MTR`, `12m`), night buses `N / NA` (`00–05h`), and `B4` (`HZMB Port`, `24h`), color-coded **24h HK Taxis** (`Urban`, `NT`, `Lantau`), and **SkyPier `E2`** (`Macau / GBA ferry`).

[HKIA official map](https://www.hongkongairport.com/en/map/) · [HKIA passenger access guide](https://www.hongkongairport.com/en/passenger-guide/airport-facilities-services/special-needs-access) · [HKIA Terminal 2 access](https://www.hongkongairport.com/en/media-centre/news-stories-updates/HKIA_T2_Departure)

### Airport Weather (`WEATHER`)

Reads three Hong Kong Observatory regional datasets directly over a **single keep-alive HTTPS session** (with `If-None-Match` 304 support) every **10 minutes** for the **Chek Lap Kok (`VHHH`)** station:

- **Visual instruments:** Temperature card with thermal bar, Relative Humidity card with 10-block meter, and a 16-point meteorological wind compass overlaid with HKIA's **RWY 07/25** axis plus a `0–60 km/h` mean wind + red peak gust bar.
- **Long-term TLS trust:** Uses Espressif's common CA bundle plus `Hongkong Post Root CA 3` ([`certs/hkpost_root_ca3.pem`](certs/hkpost_root_ca3.pem)) to ensure reliable HKO certificate verification.

[HKO temperature](https://data.weather.gov.hk/weatherAPI/hko_data/regional-weather/latest_1min_temperature.csv) · [HKO humidity](https://data.weather.gov.hk/weatherAPI/hko_data/regional-weather/latest_1min_humidity.csv) · [HKO wind and gusts](https://data.weather.gov.hk/weatherAPI/hko_data/regional-weather/latest_10min_wind.csv) · [HKO open data catalogue](https://www.hko.gov.hk/en/abouthko/opendata_intro.htm)

## Hardware, power & optimizations

- **ESP-IDF Power Management (`v2.0.0`):** Enables FreeRTOS tickless idle (`CONFIG_FREERTOS_USE_TICKLESS_IDLE=y`) and **automatic light sleep** (`esp_pm_configure`: 240 MHz active / 40 MHz min, `light_sleep_enable = true`) paired with `WIFI_PS_MAX_MODEM` (`listen_interval = 10`).
- **Interrupt-driven buttons & display BUSY:** Replaces 20 ms polling loops with level-triggered GPIO wakeup interrupts on `BTN_FRONT` (`GPIO0`), `BTN_DOWN` (`GPIO18`), `BTN_UP` (`GPIO39`), and panel `BUSY` (`GPIO8`, 45 s timeout) with `gpio_sleep_sel_dis()` so the SoC sleeps deeply between presses and during ~12 s e-paper refreshes.
- **Panel & SPI power hygiene:** The 30,000-byte framebuffer is allocated in internal DMA RAM (`MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA`), transmitted via interrupt-driven `spi_device_transmit()`. After each refresh, the panel enters deep sleep, SPI3 is torn down, `RESET`/`DC`/`CS`/`CLK`/`MOSI` are parked LOW (eliminating GPIO back-feeding), and the panel power rail switches off.
- **Zero-DOM streaming JSON & ROM gzip:** Replaces `cJSON` with a streaming RFC 8259 JSON state machine (~6 KB working heap, zero DOM tree) fed by ESP32-S3 ROM `tinfl_decompress` + `esp_rom_crc32_le` streaming RFC 1952 gzip decompression.
- **Battery telemetry & protection:** Uses a 12-sample trimmed-mean calibrated ADC reading on `GPIO4` (dropping min/max outliers). If voltage falls below `3250 mV` twice consecutively or below `3150 mV` once, the board renders `0%`, suspends Wi-Fi, and cleanly latches off `GPIO17` (`POWER_HOLD`) to protect the LiPo cell.
- **Single-refresh boot & HK SNTP:** Boots directly into the live dashboard without a blocking 12-second "Connecting" pre-paint, and syncs time across `stdtime.gov.hk`, `hk.pool.ntp.org`, and `pool.ntp.org`.

## Estimated battery life

The table below compares **analytical power estimates** across firmware generations (assuming a 1,000 mAh / 3.7 V LiPo cell, ~12 s e-paper refresh, and stable 2.4 GHz Wi-Fi). **Physical discharge runtime on a NOTE4C kit has not yet been measured.**

| Usage Scenario | `v1.0.0` (Baseline) | `v2.0.0` (Optimized) | Estimated Gain |
| --- | --- | --- | --- |
| **PAX DEP / PAX ARR** (4-min poll, active flights) | ~18 – 26 hours | **~2.5 – 4 days** | **~3.5× – 4×** |
| **WEATHER** (10-min HKO poll) | ~24 – 36 hours | **~4 – 6 days** | **~4× – 5×** |
| **AIRLINES** (cached live / guide, Wi-Fi suspended) | — | **~10 – 14+ days** | Wi-Fi OFF idle |
| **MAPS** (fully offline, Wi-Fi suspended) | ~1.5 – 2.5 days | **~10 – 14+ days** | **~6× – 8×** |

## Build from source

Compiled with **ESP-IDF v5.5.3** for target `esp32s3` (16 MiB flash, octal PSRAM, native USB serial, `-Os` size optimization). [Espressif toolchain setup](https://docs.espressif.com/projects/esp-idf/en/v5.5.3/esp32s3/get-started/linux-macos-setup.html)

```sh
idf.py build
idf.py merge-bin -o "$(pwd)/firmware/NOTE4C-HKG-v2.0.0.bin"
```

For development on a kit already using this partition table, run `idf.py -p PORT flash monitor` (`Ctrl+]` exits the monitor).

## Verification

- **ESP-IDF target build:** Built cleanly with ESP-IDF `v5.5.3` for `esp32s3` with zero warnings in `main/`. Linker map verified `vApplicationSleep`, `esp_light_sleep_start`, ROM `tinfl_decompress`, and removal of `cJSON`.
- **Host differential & sanitizer tests (`-Wall -Wextra -Werror -fsanitize=address,undefined`):**
  - Streaming JSON parser verified bit-for-bit against `cJSON` across 48 time windows and chunk sizes from `1 B` to `4096 B` on a live captured 176,848-byte HKIA departure feed, plus synthetic overnight/escaped/malformed payloads.
  - Streaming RFC 1952 gzip verified bit-for-bit (`21,107 B → 176,848 B`, 5.4× 32 KB ring-buffer wraps, `FNAME` + CRC32 + ISIZE checks).
  - All 11 rendered 400 × 300 4-color screen states inspected pixel-by-pixel directly from the compiled C framebuffer.
- **Pending on-device checks:** Physical SSD2683 display refresh, light-sleep wakeup across `GPIO0`/`18`/`39`, real Wi-Fi reconnect/captive portal behavior, and physical LiPo discharge runtime should be verified on the NOTE4C hardware kit.

## Licenses & acknowledgements

- Panel initialization sequence derives from the MIT-licensed [NOTE4C reference firmware](https://github.com/LazyYoun/youn-ink-fourcolor-firmware/tree/8907e59300fde3b77a385dba9f3070b0de17b4c8/firmware/main/boards/zectrix-s3-epaper-4.2) (see `licenses/NOTE4C-reference.txt`).
- Barlow Semi Condensed glyphs are licensed under the SIL Open Font License (`licenses/Barlow-OFL.txt`).
- QR code generation uses [Project Nayuki QR-Code-generator v1.8.0](https://github.com/nayuki/QR-Code-generator/tree/720f62bddb7226106071d4728c292cb1df519ceb/c) (MIT license in vendored source files).
- Built with ESP-IDF (`licenses/ESP-IDF-Apache-2.0.txt`). `cJSON` is no longer used in `v2.0.0`.
