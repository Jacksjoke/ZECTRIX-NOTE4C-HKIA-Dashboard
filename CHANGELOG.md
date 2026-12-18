# Changelog

All notable changes to **HKIA Flight Info** (`ZECTRIX-NOTE4C-HKIA-Dashboard`) are documented in this file.

## [3.0.0] - 2026-12-18

### Added
- **First-Time Install Welcome Index Poster (`screen_welcome`):** Minimalist double-framed poster displayed once on fresh installation before Wi-Fi is configured, featuring the `[HKG]` aviation wings crest, custom Chek Lap Kok / Lantau skyline silhouette (climbing jet, Sky Bridge, Terminal 1 vaulted concourse, ATC Tower, Terminal 2), `Press any button to start setup` CTA pill, and `V3.0.0` tag. Waits in Wi-Fi-OFF light sleep without overlaying the dashboard battery widget.
- **Automatic Live Page Cycling (`AUTO`):** Rotates `PAX DEP → PAX ARR → AIRLINES → WEATHER → PAX DEP` automatically every `5 min` by default (configurable `3 / 5 / 10 / 15 min`), auto-pauses on manual button activity for `10 min` (configurable `5 / 10 / 15 min`), displays live masthead state badges (solid yellow `AUTO` = active, hollow yellow-bordered `AUTO` = paused), and applies a 90 s anti-double-refresh coalescing guard before upcoming switches.
- **On-Device Interactive Settings Menu (`screen_settings`):** Opened from any page via **Hold `OK` ≥ 10 s** (triggers live at 10 s while held, with release disarmed). Provides card-based vector-icon controls for:
  - `Auto-Switch Live Pages` (ON/OFF rounded toggle switch)
  - `Auto-Switch Interval` (`3 / 5 / 10 / 15 min`)
  - `Manual Pause Auto-Resume` (`5 / 10 / 15 min`)
  - `Sync HKIA & HKO Data Now` (`Run Now`)
  - `Launch Wi-Fi QR Setup AP` (`QR AP`, via safe one-shot NVS `setup_once` boot flag — no RESET pinhole required; cancellable back via `Hold OK 1–5 s` when saved Wi-Fi exists)
  - Live `Connected: <SSID> (<IP>)` / Standby network status banner, `[UP/DN] Move [OK] Select [Hold OK] Back` keycap footer, and 3-minute auto-exit timeout. Preferences persist in NVS.
- **Three-Runway System (3RS), T2 Concourse & L4 Bus Gates on Map 1:** Upgraded the offline Airfield Boarding Gates map with HKIA's **Third / North Runway (`07L/25R`)**, **T2 Concourse** (`Upcoming` red badge + red dashed underground APM tunnel), and Terminal 1 East Hall **Level 4 Remote Bus Gates (`511–515` & `520–524`)**.
- **Bidirectional Subpage Navigation:** Added **Hold `UP` `1–5 s`** (previous 9 rows, wrapping to last subpage) and **Hold `DOWN` `1–5 s`** (next 9 rows, wrapping to 1–9) on `PAX DEP`, `PAX ARR`, and `AIRLINES`.

### Changed & Optimized
- **Unified `OK` button naming & ergonomic hold windows:**
  - Renamed all on-screen `Front` / `FRONT` prompts to **`OK`** (`[OK] Select`, `[Hold OK] Back`, `OK Transport >`, `OK Gates >`, `Hold OK Refresh`, `OK Scan`).
  - Scoped `Hold OK 1–5 s` on the dashboard to **HKO Weather live refresh** (and Save & Back in Settings / Cancel in Wi-Fi QR setup), with safe dead zones (`5–10 s` on `OK`, `> 5 s` on `UP`/`DOWN`) to prevent accidental refreshes or page flips on cancelled holds.
  - Moved Auto-Switch ON/OFF exclusively into the Settings menu; updated HTTP `User-Agent` to `NOTE4C-HKG/3.0` and `PROJECT_VER` to `3.0.0`.
- **Battery impact verified via 24-hour discrete-event simulation:** Confirmed `V3.0.0` default 5-minute Auto-Switch draws nearly identical daily energy (`+0.4% to +2.8%`, `~9.1–15.3 days` estimated on NOTE4C's `2,000 mAh` cell) compared with manual `PAX DEP`, as 42% fewer HTTPS polls offset extra e-paper refreshes.

### Fixed
- **Intermittent `INVALID AIRPORT DATA` on HKIA feeds:** Replaced incremental TCP-chunk ROM `tinfl_decompress` (which could trigger miniz v9.1.15 bit-buffer rewind errors near the 8-byte RFC 1952 trailer) with contiguous PSRAM compressed buffering (~21 KB) + single-pass `flags = 0` decompression, 1 automatic retry on transient transfer/parse failures, and temporary `WIFI_PS_MIN_MODEM` during active TLS fetches.
- **Midnight rollover & leftover-bucket tolerance (`flights.c`):** Prevented a single malformed leftover row in yesterday's bucket from invalidating today's 450+ valid flights, and allowed graceful rollover when HKIA's CDN cache hasn't flipped date yet at midnight.
- **Stale HKO weather & `304 Not Modified` keep-alive stall:** Removed `esp_http_client_flush_response()` on bodiless HTTP `304` responses, shortened HKO weather polling to `5 min` (with `60 s` quick retry if HKO's 3 CSV files are staggered mid-publish), and synced the device clock from every HKIA/HKO HTTPS `Date:` header (plus 30-min SNTP re-triggers) to eliminate internal RC-oscillator light-sleep drift.
- **USB Serial/JTAG availability while connected:** Enabled `CONFIG_USJ_NO_AUTO_LS_ON_CONNECTION=y` so `/dev/cu.usbmodem*` remains reachable while plugged into a host computer without affecting battery light sleep when unplugged.
- Guarded `present_frame()` with `show_battery` so the Welcome poster retains ADC low-battery cutoff protection without drawing a black battery overlay across the poster border.
- Prevented unintended Wi-Fi rescans in `run_setup()` on non-`DETAILS` actions.

## [2.0.0] - 2026-12-05

### Added
- **Airlines page (`AIRLINES`)** placed directly after **PAX ARR** (`PAX DEP → PAX ARR → AIRLINES → MAPS → WEATHER`):
  - Extracts operating airlines, primary terminal (`T1`/`T2`), top 3 most-frequent check-in aisles (e.g. `CX: A/C/D`, `UO: U`, `HX: Q/R`, `HB: Q/QS/S`), and daily departure counts directly from the existing `PAX DEP` HKIA stream with zero extra HTTP requests.
  - Highlights Hong Kong's four home carriers (`CX`, `UO`, `HX`, `HB`) in black/yellow code badges and Terminal 2 carriers in solid **red `T2`** badges.
  - Includes an 85+ carrier IATA-to-name lookup table and a 27-airline built-in offline **Check-in Guide** fallback (`GUIDE` badge).
  - Suspends Wi-Fi while parked on `AIRLINES` (hold **Front** ≥ 1 s to trigger a live refresh).
- **Redesigned 4-color graphic UI (`HKIA Flight Info`):**
  - Unified 25 px aviation masthead (`[HKG]` badge, `HKIA Flight Info` title, contextual `OFFLINE` / `GUIDE` / `PORTAL` badge, yellow/red battery gauge) and 5-tab navigation bar.
  - 9-row FIDS flight boards with yellow/bordered gate & belt pills, solid red alert pills (`Final Call`, `Gate Closed`, `Cancelled`, `Diverted`), yellow `Boarding` pills, yellow midnight rollover badges, and footer pagination dots.
  - **Airfield Gate Map (Map 1):** Stylized black tarmac runways (`07C/25C` & `07R/25L`) with threshold markings and dashed centerlines, red-tipped aviation North compass rose, chamfered 3D-shadowed terminals (`Midfield`, `Satellite`, `T2`), 14-vertex Y-shaped **Terminal 1** with jetbridge stubs, elevated yellow **Sky Bridge** spanning over a dotted taxiway with a taxiing jet silhouette, circular-node red APM rail, and 3-item icon legend.
  - **Public Transport Map (Map 2):** Full-width 4-station **Airport Express (MTR)** route schematic (`Airport → Tsing Yi 14m → Kowloon 21m → Central 24m`, `05:54–00:48`, `EVERY 10m`), **Public Buses (`GTC L3`)** (`A11-A47`, `S1 / S64`, `N / NA` night buses, `B4` HZMB Port), color-coded **24h HK Taxis** (`Urban`, `NT`, `Lantau`), and **SkyPier `E2`** (`Macau / GBA ferry`) with custom vector pictograms.
  - **Aviation Weather Instrument (`VHHH`):** Temperature gauge bar, 10-block relative humidity bar, 16-point meteorological wind compass overlaid with HKIA's `RWY 07/25` axis, `GUST` badge, and `0–60 km/h` mean/gust bar.
  - **Guided Wi-Fi Setup Portal:** Corner-bracketed QR code with 1-2-3 steps, 3-bar RSSI icons and `WPA`/`Open`/`Unsupp` badges on the nearby networks screen, plus automatic **Captive Portal** (UDP port-53 DNS responder + HTTP 404 redirect) and pre-AP STA network scan caching.
- **Bundled `Hongkong Post Root CA 3`** (`certs/hkpost_root_ca3.pem`) appended to Espressif's common CA bundle for long-term HKO HTTPS validation.
- **Low-battery protection:** Cleanly draws `0%`, suspends Wi-Fi, and latches off `GPIO17` (`POWER_HOLD`) if battery voltage drops below `3250 mV` twice consecutively or below `3150 mV` once.
- **Traditional Chinese documentation** (`README.zh-HK.md`).

### Changed & Optimized
- **Power management:** Enabled FreeRTOS tickless idle and ESP-IDF automatic light sleep (`240/40 MHz`, `WIFI_PS_MAX_MODEM`, `listen_interval = 10`); replaced 20 ms button and `BUSY` polling loops with level-triggered GPIO wakeup interrupts (`GPIO0`, `GPIO18`, `GPIO39`, `GPIO8`) with `gpio_sleep_sel_dis()`.
- **Display & SPI hygiene:** Placed active framebuffer in internal DMA RAM (`MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA`), switched to interrupt-driven `spi_device_transmit()`, lowered `BUSY` timeout from `120 s` to `45 s`, and added SPI3 teardown + pin parking LOW before cutting panel rail power to eliminate GPIO back-feeding.
- **Zero-DOM streaming JSON & ROM gzip:** Removed `cJSON` and replaced it with a zero-DOM RFC 8259 streaming JSON state machine fed by ESP32-S3 ROM `tinfl_decompress` + `esp_rom_crc32_le` streaming RFC 1952 gzip decompression (~177 KB JSON → ~21 KB compressed) plus `If-None-Match` (`304 Not Modified`) and HTTP redirect handling.
- **Weather networking:** Reuses a single keep-alive TLS connection across all 3 HKO CSV endpoints with conditional `If-None-Match` requests.
- **Time sync & reliability:** Configured Hong Kong SNTP pool (`stdtime.gov.hk`, `hk.pool.ntp.org`, `pool.ntp.org`), single-refresh boot (removed blocking 12 s pre-paint), NVS erase-on-mismatch recovery, safe main-task `RESTART` queue handoff from the setup portal, and 12-sample trimmed-mean ADC battery sampling.
- **Binary size:** Reduced merged full-flash image from `1,199,248` bytes (`v1.0.0`) to `1,074,112` bytes (`-125.1 KB`) using `-Os`, `CONFIG_LOG_DEFAULT_LEVEL_WARN`, `DEFAULT_CMN` CA bundle, and zero-DOM parsing.

### Fixed
- Eliminated coinciding flight-expiry and poll double e-paper refreshes and dropped manual refresh requests during flight updates.
- Fixed potential HTTP restart race when saving Wi-Fi credentials in setup mode.

### Removed
- Removed `cJSON` dependency and `licenses/cJSON.txt`.

## [1.0.0] - 2026-11-26

- Initial stable four-page NOTE4C release (`PAX DEP`, `PAX ARR`, `MAPS`, `WEATHER`) with 4-minute polling, QR Wi-Fi onboarding, and ESP-IDF v5.5.3 support.
