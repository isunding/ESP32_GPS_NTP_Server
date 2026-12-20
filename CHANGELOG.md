# Changelog

All notable changes to the firmware and repository are recorded here. Dates use ISO 8601.

## 2026-12-20 — Repository consolidation

### Added
- Repository layout with two self-contained PlatformIO projects: `esp32_neo_m8n/` and `esp32s3_n16r8_atgm336h/`.
- Bilingual documentation: `README.md`, `CHANGELOG.md`, `ARCHITECTURE.md`, `HOWTO.md`.
- Expanded `.gitignore` for PlatformIO build output and local tooling.

### Changed
- Removed personal Wi-Fi default credentials from both firmware projects. Defaults are now empty; first boot opens the configuration access point.
- Sanitized repository copies only; the developer's local working copies are unchanged.

## 2026-12-20 — No-screen ESP32-S3 build

### Added
- `esp32s3_n16r8_atgm336h_noscreen/` project. OLED and TFT code, fonts and buffers are compiled out with `ENABLE_OLED=0` and `ENABLE_TFT=0`; GPS/NTP/Web/AGNSS and LED status remain.
- Firmware version `2.2.0-s3-atgm336h-noscreen`. Flash use 40.6% (1,295,968-byte binary), RAM 34.2%.

## 2026-12-20 — ESP32-S3 firmware 2.2.0

### Added
- GMT024-8p10p-SPI 2.4" TFT support (ST7789V, 240x320, SPI). Five auto-cycling pages: clock, satellites, position, network, system.
- PSRAM framebuffer (150 KB) with full-frame transfer and content-hash skip when nothing changed.
- Settings option `TFT screen orientation`: normal or rotated 180°, applied immediately without reboot. API fields `tftOn` and `tftRot`.
- TFT on/off control in the settings page, including backlight control on GPIO15.
- `tools/gen_tft_font.py` and `src/tft_font.h`: antialiased 4bpp fonts generated from Noto Sans SC Medium 26px for UI text and Bahnschrift 64px for the clock.

### Changed
- TFT refresh compares against a PSRAM shadow buffer and transfers only changed row ranges; render interval changed to 1 second. This reduces SPI traffic and removes visible full-screen flashes on periodic updates.
- Firmware version string updated to `2.2.0-s3-atgm336h`.
- Web settings page shows TFT state in device information.

## 2026-12-20 — ESP32-S3 firmware 2.1.0

### Added
- On-board WS2812 RGB status LED (default GPIO48, `RGB_LED_PIN` overridable):
  - red steady during boot and satellite search;
  - blue slow blink after 30 s without valid time;
  - blue steady during temporary NMEA time;
  - green slow blink after 10 s of continuous NMEA timing;
  - green steady for 10 s when PPS is locked and the NTP service is available, then off;
  - red fast blink for system faults (NTP bind, SPIFFS, PSRAM);
  - red slow blink for network faults after 45 s without STA connection;
  - purple slow blink in AP configuration mode.
- LED switch in settings now controls RGB and both external LEDs together.

### Fixed
- AP name generation now reads the MAC with `esp_read_mac()` before Wi-Fi mode is configured, avoiding `GPS-Clock-0000`.

## 2026-12-20 — ESP32-S3 firmware 2.0.0

### Added
- ESP32-S3 N16R8 port with 16 MB flash layout: dual OTA slots (3 MB each) and a 1 MB `agnss` SPIFFS partition.
- ATGM336H support, including BeiDou NMEA sentences (`$BD*` / `$GB*`).
- PCAS NMEA commands for GPS + BeiDou dual mode, 1 Hz update rate, configuration save and version query.
- AGNSS ephemeris download from the CASIC gateway, frame validation, UART injection and SPIFFS cache. Automatic refresh every 2 hours; manual download and cache replay via web/API.
- Flasher fixes: preserve image flash parameters (`keep`), work around flash-mode mismatch on S3 boots.

## 2026-12-19 — ESP32 + NEO-M8N firmware 1.0.0

### Added
- Base firmware: NMEA + PPS time synchronization, UDP 123 NTP server, position and track logging, web dashboard, SSD1306/SH1106 OLED, OTA updates.
- UBX power-save configuration for NEO-M8N.
- Initial repository files and MIT license.

---

# 更新记录

## 2026-12-20 — 仓库整理

### 新增
- 仓库拆分为两个独立 PlatformIO 工程：`esp32_neo_m8n/` 与 `esp32s3_n16r8_atgm336h/`。
- 中英文双语文档：`README.md`、`CHANGELOG.md`、`ARCHITECTURE.md`、`HOWTO.md`。
- `.gitignore` 增加 PlatformIO 构建目录和本地工具缓存。

### 修改
- 两套固件均移除个人 Wi-Fi 默认凭据，改为空默认值；首次烧录上电会打开配置热点。
- 仅清理仓库副本，开发者本地工作目录未改动。

## 2026-12-20 — 无屏 ESP32-S3 版本

### 新增
- `esp32s3_n16r8_atgm336h_noscreen/` 工程：通过 `ENABLE_OLED=0`、`ENABLE_TFT=0` 在编译时去掉 OLED/TFT 代码、字库与帧缓冲，保留 GPS/NTP/Web/AGNSS 与 LED 状态灯。
- 固件版本 `2.2.0-s3-atgm336h-noscreen`，Flash 占用 40.6%（固件 1,295,968 字节），RAM 34.2%。

## 2026-12-20 — ESP32-S3 固件 2.2.0

### 新增
- 支持 GMT024-8p10p-SPI 2.4 寸 TFT（ST7789V，240×320，SPI），5 屏轮播：时间、卫星、定位、网络、系统。
- PSRAM 帧缓冲 150 KB，整屏刷新，内容哈希不变时跳过 SPI 发送。
- 设置页新增「TFT 屏幕方向」：正向 / 翻转 180°，保存后立即生效，无需重启；API 增加 `tftOn`、`tftRot`。
- 设置页可开关 TFT，并控制 GPIO15 背光。
- `tools/gen_tft_font.py` 与 `src/tft_font.h`：使用 Noto Sans SC Medium 26px（界面）与 Bahnschrift 64px（时钟）生成 4bpp 抗锯齿字库。

### 修改
- TFT 刷新改为与 PSRAM 影子缓冲逐行比较，只传输发生变化的行段；渲染间隔改为 1 秒，减少 SPI 流量并消除周期整屏刷新闪屏。
- 固件版本更新为 `2.2.0-s3-atgm336h`。
- 设置页设备信息显示 TFT 状态。

## 2026-12-20 — ESP32-S3 固件 2.1.0

### 新增
- 板载 WS2812 RGB 状态灯（默认 GPIO48，可用 `RGB_LED_PIN` 覆盖）：
  - 初始化 / 寻星：红常亮；
  - 30 秒无有效授时：蓝慢闪；
  - 临时授时：蓝常亮；
  - NMEA 连续授时 10 秒：绿慢闪；
  - PPS 锁定且 NTP 正常：绿常亮 10 秒后熄灭；
  - 系统故障（NTP 绑定 / SPIFFS / PSRAM）：红快闪；
  - 已配置 STA 但 45 秒未连接：红慢闪；
  - AP 配网模式：紫慢闪。
- 设置页 LED 开关同时控制 RGB 与两路外部 LED。

### 修复
- AP 名称改用 `esp_read_mac()` 读取 MAC，避免 Wi-Fi 模式初始化前得到 `GPS-Clock-0000`。

## 2026-12-20 — ESP32-S3 固件 2.0.0

### 新增
- ESP32-S3 N16R8 移植，16 MB Flash 分区：双 OTA 槽（各 3 MB）+ 1 MB `agnss` SPIFFS 缓存分区。
- ATGM336H 支持，解析北斗 NMEA（`$BD*` / `$GB*`）。
- PCAS 指令配置 GPS+北斗双模、1Hz、保存与版本查询。
- AGNSS 星历下载、CASIC 帧校验、UART 注入和 SPIFFS 缓存；每 2 小时自动更新，支持网页/API 手动下载与回注缓存。
- 烧录工具修正：保留镜像 Flash 参数（`keep`），解决 S3 因 Flash 模式不匹配导致的启动异常。

## 2026-12-19 — ESP32 + NEO-M8N 固件 1.0.0

### 新增
- 基础固件：NMEA + PPS 授时、UDP 123 NTP 服务器、定位与轨迹、Web 仪表盘、SSD1306/SH1106 OLED、OTA 升级。
- NEO-M8N UBX 低功耗配置。
- 初始仓库文件与 MIT 许可证。