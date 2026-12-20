# How To

This guide covers wiring, building, flashing and configuring both hardware variants. For the ESP32-S3 variant, all display and LED wiring is optional; the firmware still runs without OLED or TFT attached.

## 1. Requirements

- PlatformIO Core or PlatformIO IDE (VS Code).
- USB data cable and, where required, a USB-to-UART driver for the board.
- GNSS module with an antenna placed outdoors or near a south-facing window.
- Optional: 0.96"/1.3" I2C OLED, GMT024 2.4" SPI TFT, LEDs and resistors.

## 2. Wiring

### 2.1 ESP32 + NEO-M8N

| Module | Module pin | ESP32 pin | Notes |
|---|---|---|---|
| NEO-M8N | TXD | GPIO16 (D16 / RX2) | cross-connected |
| NEO-M8N | RXD | GPIO17 (D17 / TX2) | cross-connected |
| NEO-M8N | PPS | GPIO5 | optional, 3.3 V output |
| NEO-M8N | VCC / GND | 3V3 / GND | common ground required |
| OLED | SDA / SCL | GPIO21 / GPIO22 | 3V3 |
| LED1 (timing) | anode + 220 Ω–1 kΩ | GPIO2 | cathode to GND |
| LED2 (fix) | anode + 220 Ω–1 kΩ | GPIO4 | cathode to GND |

Do not use GPIO1/3 (UART0), GPIO6–11 (SPI flash) or input-only pins for outputs.

### 2.2 ESP32-S3 N16R8 + ATGM336H

| Module | Module pin | ESP32-S3 pin | Notes |
|---|---|---|---|
| ATGM336H | TXD | GPIO17 | UART2 RX, cross-connected |
| ATGM336H | RXD | GPIO18 | UART2 TX, cross-connected |
| ATGM336H | PPS | GPIO16 | optional, 3.3 V output |
| ATGM336H | VCC / GND | 3V3 / GND | see module board rating; common ground |
| OLED | SDA / SCL | GPIO8 / GPIO9 | optional, 3V3 |
| TFT GMT024 | SCL | GPIO12 | SPI clock (FSPI) |
| TFT GMT024 | SDA | GPIO11 | MOSI |
| TFT GMT024 | CS | GPIO10 | chip select, active low |
| TFT GMT024 | DC / RS | GPIO13 | data/command |
| TFT GMT024 | RES / RST | GPIO14 | reset, active low |
| TFT GMT024 | BLK | GPIO15 | backlight, high = on; may also connect to 3V3 |
| TFT GMT024 | VCC / GND | 3V3 / GND | common ground required |
| LED1 (timing) | anode + 220 Ω–1 kΩ | GPIO4 | cathode to GND |
| LED2 (fix) | anode + 220 Ω–1 kΩ | GPIO5 | cathode to GND |

The TFT control pins are grouped on one side of the board: GPIO10–15. Keep the wires short (under ~15 cm). If the screen shows noise or fails to initialize, lower `TFT_SPI_HZ` in `platformio.ini` from `27000000` to `16000000`.

If the backlight module includes its own current limiting, BLK can be driven by GPIO15. If in doubt, connect BLK to 3V3 through the module's documented resistor/limit and leave GPIO15 unconnected; the display then stays lit whenever powered.

Avoid on ESP32-S3 N16R8: GPIO26–37 (flash/PSRAM), GPIO19/20 (native USB), GPIO43/44 (UART0), GPIO0/3/45/46 (strapping). GPIO48 is used by the on-board RGB LED in this firmware; if your board uses GPIO38 or another pin, set `RGB_LED_PIN` in `platformio.ini`.

## 3. Build and flash

```bash
cd esp32s3_n16r8_atgm336h
pio run -e esp32s3
pio run -e esp32s3 -t upload --upload-port COMx
pio device monitor --port COMx -b 115200
```

For the original configuration:

```bash
cd esp32_neo_m8n
pio run -e esp32dev
pio run -e esp32dev -t upload --upload-port COMx
```

The S3 project also includes `tools/flash_all.py` for a full chip erase before flashing. The repository does not include prebuilt binaries.

### Full erase and clean flash (ESP32-S3)

```bash
python tools/flash_all.py --port COMx
```

This erases the entire 16 MB flash (including any factory demo and old NVS), then writes bootloader, partition table, OTA data and firmware. If automatic download mode fails, hold BOOT, press and release RST, then release BOOT and run:

```bash
python tools/flash_all.py --port COMx --manual
```

Do not override flash mode, frequency or size when flashing the S3 image; the script explicitly keeps the parameters stored in the image header.

## 4. First-time configuration

1. Power the board. With an empty NVS the device opens the access point `GPS-Clock-XXXX` (password `gps12345`, address `192.168.4.1`).
2. Connect a phone or computer to that access point and open `http://192.168.4.1/settings`.
3. Select your router SSID, enter the password and save. Optionally turn off "Enable configuration AP".
4. After joining the router, open `http://<device-ip>/` or `http://gps.local/`.
5. Place the GNSS antenna outdoors with a clear view of the sky. Cold start typically takes 30–60 seconds outdoors.

If the device is already on the router and Wi-Fi details need to be changed, hold the BOOT button for 3 seconds to reopen the access point, or use "Clear Wi-Fi" on the settings page.

## 5. Displays and LEDs

### OLED

Select SSD1306 or SH1106 in settings. Both can coexist with the TFT on the S3 board. The OLED switch only turns off the OLED panel.

### TFT (ESP32-S3)

The TFT shows five auto-cycling pages: clock, satellites, position, network, system.

- Turn the display on or off on the settings page. Turning it off sends display-off and pulls BLK low.
- Set "TFT screen orientation" to "Rotate 180°" if the panel is mounted upside down. The setting is stored in NVS and applied immediately.
- If red and blue are swapped, set `TFT_BGR=1` in `platformio.ini` and rebuild.
- If black and white are inverted, set `TFT_INVERT=0` and rebuild.
- The serial log should print `[tft] ST7789 240x320 ready`. If PSRAM allocation fails, the TFT is skipped and the log reports the failure.

Fonts are generated from Noto Sans SC Medium (26 px interface text) and Bahnschrift (64 px clock) with 4-bit antialiasing. To regenerate after changing the character set:

```bash
python tools/gen_tft_font.py
```

The script expects the two fonts to be installed in Windows; edit the font paths in the script for other systems.

### RGB status LED (ESP32-S3)

| State | RGB indication |
|---|---|
| Boot / searching | red steady |
| No valid time after 30 s | blue slow blink (1 Hz) |
| Temporary NMEA time | blue steady |
| NMEA time continuous for 10 s | green slow blink (1 Hz) |
| PPS locked and NTP available | green steady for 10 s, then off |
| Idle after completion | off |
| AP configuration mode (no STA) | purple slow blink (1 Hz) |
| Network fault (STA configured, not connected after 45 s) | red slow blink (1 Hz) |
| System fault (NTP bind, SPIFFS or PSRAM failure) | red fast blink (2 Hz) |

The LED switch in settings disables the RGB LED and both external LEDs.

## 6. GNSS configuration and AGNSS (ESP32-S3)

- Settings page: "Apply BeiDou + GPS dual mode + 1 Hz" sends `$PCAS04,3`, `$PCAS02,1000` and `$PCAS00`. "Restore default output" restores the standard NMEA set and saves.
- AGNSS: "Download and inject ephemeris" fetches GPS + BeiDou ephemeris from the CASIC gateway, validates the frames and injects them over UART2. The data is cached in the 1 MB `agnss` SPIFFS partition. "Replay Flash cache" injects the cached data without network access.
- The cache refreshes automatically when STA is connected and the cache is missing or older than 2 hours; failed attempts retry after 5 minutes.
- The public trial account has a per-hour limit; availability of the external AGNSS service can change. GPS still works without AGNSS, only with a longer cold start.

## 7. OTA updates

- Web: open `/settings`, select the built `.bin`, enter the OTA password (default `gpsota`) and upload. For the S3 project the file is `.pio/build_gps/esp32s3/firmware.bin`.
- PlatformIO: `pio run -e esp32ota -t upload --upload_port <device-ip>`.

Do not power off during an update. The dual-slot partition table keeps the current firmware if verification fails.

## 8. Troubleshooting

| Symptom | Check |
|---|---|
| No NMEA data | 3V3 and ground, TX/RX cross-connection, baud rate, GPIO17/18 on S3 or GPIO16/17 on ESP32; check `/api/debug` `rxBytes`. |
| No PPS lock | PPS wired to GPIO16 (S3) or GPIO5 (ESP32); PPS appears only after a position fix. |
| No OLED | SDA/SCL pins, 3V3, address 0x3C/0x3D; try 100 kHz I2C. |
| TFT blank | All six control pins, 3V3 and ground, BLK high; check serial log for `[tft]` line. |
| TFT noisy or wrong colors | Lower `TFT_SPI_HZ`, adjust `TFT_BGR` / `TFT_INVERT`. |
| TFT upside down | Settings → TFT screen orientation → Rotate 180°. |
| Cannot connect to Wi-Fi | Hold BOOT 3 s for AP mode; confirm 2.4 GHz network; check password; use `gps.local` or the IP shown on the AP/OLED. |
| AGNSS fails | Check internet access to port 2621; inspect `/api/agnss_status`; retry later if rate limited. |

---

# 操作指南

本指南覆盖两套硬件的接线、编译、烧录和配置。ESP32-S3 版本的 OLED、TFT 与 LED 均为可选，未接屏幕也能正常运行。

## 1. 准备

- PlatformIO Core 或 VS Code 的 PlatformIO 插件。
- USB 数据线；部分开发板需要 USB 转串口驱动。
- GNSS 模块及天线，天线放在室外或朝南窗边。
- 可选：0.96/1.3 寸 I2C OLED、GMT024 2.4 寸 SPI TFT、LED 和限流电阻。

## 2. 接线

### 2.1 ESP32 + NEO-M8N

| 模块 | 模块引脚 | ESP32 引脚 | 说明 |
|---|---|---|---|
| NEO-M8N | TXD | GPIO16（D16 / RX2） | 交叉接 |
| NEO-M8N | RXD | GPIO17（D17 / TX2） | 交叉接 |
| NEO-M8N | PPS | GPIO5 | 可选，3.3V 输出 |
| NEO-M8N | VCC / GND | 3V3 / GND | 必须共地 |
| OLED | SDA / SCL | GPIO21 / GPIO22 | 3V3 |
| LED1（授时） | 阳极串 220Ω~1kΩ | GPIO2 | 阴极接 GND |
| LED2（定位） | 阳极串 220Ω~1kΩ | GPIO4 | 阴极接 GND |

GPIO1/3（UART0）、GPIO6–11（SPI Flash）以及仅输入引脚不要用作输出。

### 2.2 ESP32-S3 N16R8 + ATGM336H

| 模块 | 模块引脚 | ESP32-S3 引脚 | 说明 |
|---|---|---|---|
| ATGM336H | TXD | GPIO17 | UART2 RX，交叉接 |
| ATGM336H | RXD | GPIO18 | UART2 TX，交叉接 |
| ATGM336H | PPS | GPIO16 | 可选，3.3V 输出 |
| ATGM336H | VCC / GND | 3V3 / GND | 按模块底板标注供电，必须共地 |
| OLED | SDA / SCL | GPIO8 / GPIO9 | 可选，3V3 |
| TFT GMT024 | SCL | GPIO12 | SPI 时钟（FSPI） |
| TFT GMT024 | SDA | GPIO11 | MOSI |
| TFT GMT024 | CS | GPIO10 | 片选，低有效 |
| TFT GMT024 | DC / RS | GPIO13 | 数据/指令 |
| TFT GMT024 | RES / RST | GPIO14 | 复位，低有效 |
| TFT GMT024 | BLK | GPIO15 | 背光，高电平点亮；也可直接接 3V3 |
| TFT GMT024 | VCC / GND | 3V3 / GND | 必须共地 |
| LED1（授时） | 阳极串 220Ω~1kΩ | GPIO4 | 阴极接 GND |
| LED2（定位） | 阳极串 220Ω~1kΩ | GPIO5 | 阴极接 GND |

TFT 控制脚集中在开发板同一侧：GPIO10–15。杜邦线尽量短（不超过约 15 cm）；出现花屏或初始化失败时，把 `platformio.ini` 的 `TFT_SPI_HZ` 从 `27000000` 降到 `16000000`。

背光驱动能力取决于屏幕底板：若 BLK 由底板三极管控制，可直接接 GPIO15；若 BLK 直接驱动背光 LED 且底板没有限流，建议按模块说明串限流后接 3V3，GPIO15 留空（上电即常亮）。

ESP32-S3 N16R8 需避让：GPIO26–37（Flash/PSRAM）、GPIO19/20（原生 USB）、GPIO43/44（UART0）、GPIO0/3/45/46（启动脚）。固件默认用 GPIO48 驱动板载 RGB 灯；若开发板 RGB 在 GPIO38 等位置，修改 `platformio.ini` 的 `RGB_LED_PIN`。

## 3. 编译与烧录

```bash
cd esp32s3_n16r8_atgm336h
pio run -e esp32s3
pio run -e esp32s3 -t upload --upload-port COMx
pio device monitor --port COMx -b 115200
```

原配置使用 `esp32dev` 环境，目录为 `esp32_neo_m8n`。仓库不包含预编译固件。

S3 工程提供整片擦除烧录脚本：

```bash
python tools/flash_all.py --port COMx
```

脚本会擦除整片 16MB Flash（包括出厂 demo 和旧 NVS），再写入 bootloader、分区表、OTA 数据和固件。无法自动进入下载模式时，按住 BOOT、短按 RST、松开 BOOT，然后执行：

```bash
python tools/flash_all.py --port COMx --manual
```

烧录 S3 时不要覆盖镜像头中的 Flash 参数，脚本已固定使用 `keep`。

## 4. 首次配置

1. 上电后若 NVS 为空，设备自动打开热点 `GPS-Clock-XXXX`（密码 `gps12345`，地址 `192.168.4.1`）。
2. 手机或电脑连接热点，打开 `http://192.168.4.1/settings`。
3. 选择路由器 SSID、填写密码并保存，可按需取消「开启配置热点 AP」。
4. 连上路由器后访问 `http://<设备IP>/` 或 `http://gps.local/`。
5. 把 GNSS 天线放到室外开阔处，冷启动通常 30–60 秒定位。

设备已联网但需要更换 Wi-Fi 时，长按 BOOT 3 秒重新打开热点，或在设置页点击「清除 Wi-Fi」。

## 5. 显示与指示灯

### OLED

设置页选择 SSD1306 或 SH1106。S3 板可以同时连接 OLED 和 TFT；OLED 开关只关闭 OLED。

### TFT（ESP32-S3）

TFT 5 屏轮播：时间、卫星、定位、网络、系统。

- 设置页可开关 TFT；关闭时发送 display-off 并把 BLK 拉低。
- 屏幕倒装时把「TFT 屏幕方向」设为「翻转 180°」，保存后立即生效并写入 NVS。
- 红蓝互换：把 `platformio.ini` 的 `TFT_BGR` 改为 1 后重新编译。
- 黑白反相：把 `TFT_INVERT` 改为 0 后重新编译。
- 串口应输出 `[tft] ST7789 240x320 ready`；若 PSRAM 分配失败会跳过 TFT 并打印错误。

字库由 Noto Sans SC Medium 26px（界面）和 Bahnschrift 64px（时钟）生成，4bpp 抗锯齿。修改显示字集后重新生成：

```bash
python tools/gen_tft_font.py
```

脚本默认使用 Windows 字体路径，其他系统需在脚本中修改路径。

### RGB 状态灯（ESP32-S3）

| 状态 | 灯效 |
|---|---|
| 开机 / 寻星 | 红常亮 |
| 30 秒后仍无有效授时 | 蓝慢闪 1Hz |
| 临时授时 | 蓝常亮 |
| NMEA 连续授时 10 秒 | 绿慢闪 1Hz |
| PPS 锁定且 NTP 正常 | 绿常亮 10 秒后熄灭 |
| 完成后待机 | 熄灭 |
| AP 配网模式（无 STA） | 紫慢闪 1Hz |
| 联网故障（已配 STA，45 秒未连上） | 红慢闪 1Hz |
| 系统故障（NTP 绑定 / SPIFFS / PSRAM 异常） | 红快闪 2Hz |

设置页关闭「LED 指示灯」后，RGB 灯和两路外部 LED 同时熄灭。

## 6. GNSS 配置与 AGNSS（ESP32-S3）

- 设置页「下发 北斗+GPS 双模 + 1Hz」发送 `$PCAS04,3`、`$PCAS02,1000` 和 `$PCAS00` 保存；「恢复默认输出」恢复标准 NMEA 语句集合并保存。
- AGNSS「下载并注入星历」从 CASIC 网关下载 GPS + 北斗星历，校验后经 UART2 注入，并缓存到 1MB 的 `agnss` SPIFFS 分区；「回注 Flash 缓存」无网时注入缓存。
- STA 联网后，缓存缺失或超过 2 小时自动更新；失败 5 分钟后重试。
- 公共试用账号有每小时次数限制，外部 AGNSS 服务的可用性可能变化；不依赖 AGNSS 时只是冷启动更慢。

## 7. OTA 升级

- 网页：打开 `/settings`，选择编译生成的 `.bin`（S3 为 `.pio/build_gps/esp32s3/firmware.bin`），输入 OTA 密码（默认 `gpsota`）上传。
- 命令行：`pio run -e esp32ota -t upload --upload_port <设备IP>`。

升级过程中不要断电。双 OTA 分区在固件校验失败时保留当前固件。

## 8. 故障排查

| 现象 | 检查项 |
|---|---|
| 收不到 NMEA | 供电与共地、TX/RX 交叉、波特率、S3 的 GPIO17/18 或 ESP32 的 GPIO16/17；查看 `/api/debug` 的 `rxBytes`。 |
| PPS 未锁定 | 确认 PPS 接 S3 的 GPIO16 或 ESP32 的 GPIO5；模块定位后才有 PPS 输出。 |
| OLED 不亮 | SDA/SCL 引脚、3V3 供电、地址 0x3C/0x3D；必要时使用 100kHz I2C。 |
| TFT 不亮 | 六根控制线、3V3 和地、BLK 是否为高；查看串口 `[tft]` 日志。 |
| TFT 花屏或偏色 | 降低 `TFT_SPI_HZ`，调整 `TFT_BGR` / `TFT_INVERT`。 |
| 画面上下颠倒 | 设置页「TFT 屏幕方向」选择「翻转 180°」。 |
| 连不上 Wi-Fi | 长按 BOOT 3 秒打开热点；确认 2.4GHz 网络与密码；使用 `gps.local` 或设备显示的 IP。 |
| AGNSS 失败 | 检查能否访问外网 2621 端口；查看 `/api/agnss_status`；限流时稍后重试。 |