# Architecture

## Overview

Both firmware variants are single-file Arduino/PlatformIO applications (`src/main.cpp`) running a cooperative main loop. There is no RTOS application task; time-critical work is handled by a GPIO interrupt for the PPS edge, and everything else is polled from `loop()`.

```
GNSS module ──UART──▶ NMEA parser ──▶ time/position/satellite state
     │                                     │
     └──PPS pulse──▶ GPIO ISR ─────────────┤
                                           ├──▶ NTP server (UDP 123)
Wi-Fi STA / AP ◀──▶ Web server + OTA       ├──▶ Displays (OLED / TFT)
                                           ├──▶ RGB + LED indicators
AGNSS gateway ──HTTP──▶ validate/cache ───▶ UART injection
```

The ESP32-S3 variant adds BeiDou sentence parsing, PCAS configuration, AGNSS cache management and two display subsystems. The ESP32 variant adds UBX configuration for NEO-M8N.

## Main modules

### GNSS input and timing

- UART2 receives NMEA 0183 at the configured baud rate (default 9600; optional auto-baud).
- Supported sentence groups: GGA, RMC, VTG, ZDA, GSA, GSV. The S3 parser accepts `$GN`, `$GP`, `$BD` and `$GB` talkers; the ESP32 variant targets GPS/GNSS talkers.
- `GGA`/`RMC`/`ZDA` update UTC time, position, fix state, altitude, speed and HDOP.
- `GSV` maintains a satellite table (system, PRN, elevation, azimuth, SNR).
- PPS input triggers an ISR that timestamps the edge with `micros()`. The loop aligns the system clock to the nearest PPS edge and tracks the correction in milliseconds.
- If PPS is absent, NMEA time is used directly. Before GPS time is available, SNTP/network seed time can provide a temporary clock.

### NTP server

- `WiFiUDP` listens on port 123.
- Replies use stratum 1 with reference ID `GPS` while GNSS time is fresh (less than 5 seconds old); stale time is not served.
- Recent requests are kept in a fixed-size in-memory log (100 entries) exposed on the NTP page and JSON API.

### Web server and embedded frontend

- `WebServer` on port 80 serves pages, CSS, JS and JSON APIs.
- `tools/embed_web.py` runs as a PlatformIO pre-build script and packs `web/` assets into `src/web_page.h`. The firmware streams assets from flash; no filesystem is needed for the UI.
- The dashboard polls `/api/status`, `/api/sats`, `/api/position`, `/api/debug` and related endpoints.

### Storage

- `Preferences` (NVS) stores Wi-Fi credentials, baud rate, time zone, display/LED switches, TFT rotation and coordinate format.
- ESP32 variant uses the default partition table with two OTA slots.
- ESP32-S3 variant uses `partitions_s3_16mb.csv`:

| Partition | Type | Offset | Size | Purpose |
|---|---|---|---|---|
| nvs | data/nvs | 0x9000 | 20 KB | device configuration |
| otadata | data/ota | 0xE000 | 8 KB | OTA slot selection |
| app0 | app/ota_0 | 0x10000 | 3 MB | firmware slot A |
| app1 | app/ota_1 | 0x310000 | 3 MB | firmware slot B |
| agnss | data/spiffs | 0x610000 | 1 MB | AGNSS ephemeris cache |

### OTA

- `ArduinoOTA` and an HTTP multipart handler in the web server share the OTA password (`OTA_PASS`, default `gpsota`).
- A successful upload is verified by the update library and the device reboots into the new slot.

### Displays

- **OLED (both variants)**: 128x64 SSD1306 or SH1106 over I2C. The firmware renders a 1 KB page-addressed framebuffer, uses 12 px text glyphs plus 16/24 px digit glyphs, and refreshes only changed pages.
- **TFT (ESP32-S3 variant)**: ST7789V 240x320 over SPI, write-only. A 150 KB RGB565 framebuffer and a matching shadow buffer are allocated in PSRAM. The UI has five pages (clock, satellites, position, network, system), cycles every 5 seconds and renders once per second. Each frame is compared row by row against the shadow buffer; only changed row ranges are transferred to the panel, which keeps normal updates small and avoids full-screen refresh flicker. Rotation is set through MADCTL bit MX/MY (0x00 or 0xC0).
- **TFT fonts**: `tools/gen_tft_font.py` pre-renders Noto Sans SC Medium 26 px (UI) and Bahnschrift 64 px (clock) into 4bpp antialiased glyph tables in `src/tft_font.h`. Glyphs store tight bounding boxes with offsets and advance widths; drawing blends each pixel against the framebuffer.

### Status LEDs (ESP32-S3 variant)

`updateLed()` drives two external LEDs and the on-board WS2812. RGB states are evaluated by priority: system fault, network fault, AP mode, GPS time states. Transitions to PPS lock start a one-shot 10-second green indication; subsequent idle state turns the LED off. The settings LED switch disables all three outputs.

### AGNSS (ESP32-S3 variant)

1. A request is sent to the CASIC gateway (`121.41.40.95:2621`) with GNSS selection `gps,bds` and `cmd=full` (when a position is known) or `cmd=eph`.
2. The response contains an ASCII header with data length followed by binary CASIC frames.
3. Each frame is validated: `0xBA 0xCE` sync, length, alignment, bounds and 32-bit word checksum. Ephemeris and ionosphere/UTC frames are counted.
4. Valid data is injected into ATGM336H over UART2 and stored in `/agnss/agnss.bin` in the `agnss` SPIFFS partition with magic, length, CRC32, timestamp and statistics.
5. Automatic refresh runs when the cache is missing or older than 2 hours after STA connects; failures retry after 5 minutes. Cached data can be replayed without network.

### PCAS configuration (ESP32-S3 variant)

The firmware sends CASIC NMEA command sentences over UART2: `$PCAS04,3` (GPS + BeiDou), `$PCAS02,1000` (1 Hz), `$PCAS03,...` (sentence set) and `$PCAS00` (save). PCAS commands have no acknowledgement; results are verified from subsequent NMEA output.

## Concurrency and timing constraints

- The main loop is cooperative. Long operations (AGNSS HTTP, OTA, full TFT flush) run in the loop and can add latency to HTTP responses.
- PPS edges are captured in an ISR, so display and network transfers do not lose the pulse timestamp.
- Wi-Fi modem sleep is enabled only after 30 seconds without HTTP, NTP or OTA activity; any request wakes the radio immediately.
- CPU frequency is fixed at 240 MHz. Dynamic frequency scaling caused severe TCP throughput degradation with Arduino-ESP32 3.x and is disabled.

---

# 架构说明

## 总体结构

两套固件都是单文件 Arduino/PlatformIO 应用（`src/main.cpp`），采用协作式主循环。没有额外的 RTOS 应用任务：PPS 边沿由 GPIO 中断记录时间戳，其余逻辑在 `loop()` 中轮询。

```
GNSS 模块 ──UART──▶ NMEA 解析 ──▶ 时间 / 位置 / 卫星状态
     │                                │
     └──PPS 脉冲──▶ GPIO 中断 ─────────┤
                                      ├──▶ NTP 服务器（UDP 123）
Wi-Fi STA / AP ◀──▶ Web 服务 + OTA     ├──▶ 显示（OLED / TFT）
                                      ├──▶ RGB 与 LED 状态灯
AGNSS 网关 ──HTTP──▶ 校验/缓存 ───────▶ UART 注入
```

ESP32-S3 版本增加北斗语句解析、PCAS 配置、AGNSS 缓存和两套显示子系统；ESP32 版本提供 NEO-M8N 的 UBX 配置。

## 主要模块

### GNSS 输入与授时

- UART2 接收 NMEA 0183，默认 9600 波特率，支持自动识别。
- 解析 GGA、RMC、VTG、ZDA、GSA、GSV。S3 版本同时接受 `$GN`、`$GP`、`$BD`、`$GB` 语句头。
- GGA/RMC/ZDA 更新 UTC 时间、位置、定位状态、海拔、速度和 HDOP；GSV 维护卫星表（系统、PRN、仰角、方位角、信噪比）。
- PPS 输入通过中断记录 `micros()` 时间戳，主循环把系统时钟对齐到最近的秒脉冲，并记录误差毫秒数。
- 未接 PPS 时直接使用 NMEA 时间；GPS 时间尚未有效时，可用网络 NTP 临时兜底。

### NTP 服务器

- `WiFiUDP` 监听 123 端口。
- GNSS 时间有效（5 秒内）时返回 stratum 1，参考标识 `GPS`；时间过旧时不应答。
- 最近 100 次请求记录在环形缓冲区，供 NTP 页面与 JSON 接口查询。

### Web 服务与内嵌前端

- `WebServer` 监听 80 端口，提供页面、CSS、JS 和 JSON API。
- 编译前脚本 `tools/embed_web.py` 把 `web/` 静态资源打包进 `src/web_page.h`，固件从 Flash 直接输出，不依赖文件系统。

### 存储

- `Preferences`（NVS）保存 Wi-Fi 凭据、波特率、时区、显示/LED 开关、TFT 方向和坐标格式。
- ESP32 版本使用默认双 OTA 分区表。
- ESP32-S3 版本使用 `partitions_s3_16mb.csv`：nvs 20KB、otadata 8KB、app0/app1 各 3MB、agnss 1MB（SPIFFS）。

### OTA 与显示

- OTA 由 `ArduinoOTA` 和网页上传接口共同提供，共用密码（默认 `gpsota`），校验通过后重启切换分区。
- OLED 为 128×64 页寻址帧缓冲，仅刷新变化页。
- TFT 使用 ST7789V 240×320，帧缓冲和上一帧影子缓冲都放在 PSRAM，5 页轮播、每秒渲染一次；逐行比较后只把发生变化的行段写入屏幕，正常刷新数据量很小，也避免整屏重写造成的闪屏；方向通过 MADCTL 实现 180° 翻转。
- TFT 字库由 `tools/gen_tft_font.py` 生成：界面使用 Noto Sans SC Medium 26px，时钟使用 Bahnschrift 64px，4bpp 抗锯齿，存于 `src/tft_font.h`。
- S3 的 `updateLed()` 按优先级判断系统故障、联网故障、AP 配网、GPS 授时状态；PPS 锁定只触发一次 10 秒绿色提示，随后熄灭。设置页 LED 开关同时关闭 RGB 和两路外部 LED。

### AGNSS 与 PCAS（ESP32-S3）

- 向中科微网关请求 GPS + 北斗星历，校验 CASIC 帧后经 UART2 注入模块，并写入 `agnss` 分区；STA 联网后缓存缺失或超过 2 小时自动更新，失败 5 分钟后重试。
- PCAS 指令用于设置双模、1Hz、语句集与保存；模块无 ACK，以随后的 NMEA 输出确认结果。

## 时序与并发

- 主循环协作运行；AGNSS HTTP、OTA、TFT 整屏刷新会占用主循环，可能增加网页响应延迟。
- PPS 边沿由中断捕获，显示和网络传输不会丢失脉冲时间戳。
- Wi-Fi 空闲 30 秒后才进入 Modem-sleep，任一请求立即唤醒。
- CPU 固定 240 MHz，避免 Arduino-ESP32 3.x 下降频导致的网络吞吐骤降。