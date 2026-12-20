# ESP32 GPS NTP Server

Two hardware configurations of a standalone GPS/GNSS time and position server for the local network. Each configuration is a complete PlatformIO project with its own pins, partition table and firmware features.

| Configuration | Hardware | Firmware | Main additions |
|---|---|---|---|
| [`esp32_neo_m8n/`](esp32_neo_m8n/) | ESP32 DevKit + u-blox NEO-M8N | 1.0.0 | NMEA + PPS timing, UBX low-power configuration, OLED, OTA |
| [`esp32s3_n16r8_atgm336h/`](esp32s3_n16r8_atgm336h/) | ESP32-S3 N16R8 + ATGM336H (BDS + GPS) | 2.2.0 | BeiDou parsing, PCAS configuration, AGNSS ephemeris cache, 2.4" ST7789 TFT, RGB status LED |
| [`esp32s3_n16r8_atgm336h_noscreen/`](esp32s3_n16r8_atgm336h_noscreen/) | ESP32-S3 N16R8 + ATGM336H, no display | 2.2.0-noscreen | Same S3 firmware with OLED/TFT compiled out, RGB status LED kept |

Both configurations provide:

- GPS/GNSS time synchronization from NMEA, refined to sub-millisecond accuracy by the 1PPS pulse
- UDP 123 NTP server (stratum 1) for PCs, phones, routers and other LAN clients
- Position, satellite, track and NTP statistics through an embedded web dashboard
- Wi-Fi OTA update, mDNS (`gps.local`), optional configuration access point

## Repository layout

```
.
├── README.md                        This file (English / 中文)
├── CHANGELOG.md                     Version history (English / 中文)
├── ARCHITECTURE.md                  Firmware architecture (English / 中文)
├── HOWTO.md                         Wiring, build, flash, configuration (English / 中文)
├── LICENSE                          MIT
├── esp32_neo_m8n/                   ESP32 + NEO-M8N project
└── esp32s3_n16r8_atgm336h/          ESP32-S3 + ATGM336H project
```

The per-project `README.md` files document pin tables and board-specific details. Start with [`HOWTO.md`](HOWTO.md) for a new build.

## Quick start

```bash
git clone https://github.com/isunding/ESP32_GPS_NTP_Server.git
cd ESP32_GPS_NTP_Server/esp32s3_n16r8_atgm336h   # or esp32_neo_m8n
pio run -e esp32s3                               # esp32dev for the esp32_neo_m8n project
pio run -e esp32s3 -t upload --upload-port COMx
```

On first boot, Wi-Fi credentials are empty by default. The device opens the configuration hotspot `GPS-Clock-XXXX` (password `gps12345`, address `192.168.4.1`). Set the router SSID and password on the settings page, then access the device at `http://gps.local/` or its LAN IP.

## Hardware summary

### ESP32 + NEO-M8N

| Signal | ESP32 pin |
|---|---|
| GPS TXD / RXD | GPIO16 / GPIO17 |
| GPS PPS (optional) | GPIO5 |
| OLED SDA / SCL | GPIO21 / GPIO22 |
| LED1 timing heartbeat | GPIO2 |
| LED2 position fix | GPIO4 |

### ESP32-S3 N16R8 + ATGM336H

| Signal | ESP32-S3 pin |
|---|---|
| GPS TXD / RXD | GPIO17 / GPIO18 |
| GPS PPS | GPIO16 |
| OLED SDA / SCL | GPIO8 / GPIO9 |
| TFT GMT024 SCL / SDA / CS / DC / RES / BLK | GPIO12 / GPIO11 / GPIO10 / GPIO13 / GPIO14 / GPIO15 |
| LED1 / LED2 | GPIO4 / GPIO5 |
| On-board RGB LED (WS2812) | GPIO48 |
| BOOT button | GPIO0 |

S3 RGB status LED: red while booting/searching; blue blinking when no fix after 30 s; blue solid during temporary NMEA time; green blinking after 10 s of stable NMEA time; green solid for 10 s on PPS lock, then off; red fast blink for system fault; red slow blink for network fault. See [`esp32s3_n16r8_atgm336h/README.md`](esp32s3_n16r8_atgm336h/README.md) for the complete state table.

## License

MIT. See [`LICENSE`](LICENSE).

---

# 中文说明

本项目包含同一 GPS/GNSS 校时定位服务器的两套硬件配置，均为独立的 PlatformIO 工程，引脚、分区表和功能按硬件分别维护。

| 配置 | 硬件 | 固件版本 | 主要特性 |
|---|---|---|---|
| [`esp32_neo_m8n/`](esp32_neo_m8n/) | ESP32 DevKit + u-blox NEO-M8N | 1.0.0 | NMEA + PPS 校时、UBX 低功耗配置、OLED、OTA |
| [`esp32s3_n16r8_atgm336h/`](esp32s3_n16r8_atgm336h/) | ESP32-S3 N16R8 + ATGM336H（北斗 + GPS） | 2.2.0 | 北斗解析、PCAS 配置、AGNSS 星历缓存、2.4 寸 ST7789 TFT、RGB 状态灯 |
| [`esp32s3_n16r8_atgm336h_noscreen/`](esp32s3_n16r8_atgm336h_noscreen/) | ESP32-S3 N16R8 + ATGM336H，无屏 | 2.2.0-noscreen | 与 S3 版相同功能，编译时去掉 OLED/TFT，保留 RGB 状态灯 |

两套配置共同功能：

- 通过 NMEA 报文授时，并用 1PPS 秒脉冲把精度修正到毫秒以内
- 局域网 NTP 服务器（UDP 123，stratum 1），给电脑、手机、路由器授时
- 内嵌 Web 仪表盘：定位、卫星、轨迹、授时统计
- Wi-Fi OTA 升级、mDNS（`gps.local`）、可选的配置热点 AP

## 首次使用

```bash
git clone https://github.com/isunding/ESP32_GPS_NTP_Server.git
cd ESP32_GPS_NTP_Server/esp32s3_n16r8_atgm336h   # 或 esp32_neo_m8n
pio run -e esp32s3                               # esp32_neo_m8n 使用 -e esp32dev
pio run -e esp32s3 -t upload --upload-port COMx
```

固件默认不保存任何 Wi-Fi 凭据。首次烧录后设备自动打开配置热点 `GPS-Clock-XXXX`（密码 `gps12345`，地址 `192.168.4.1`）；在设置页填写路由器 SSID 和密码后保存，之后通过 `http://gps.local/` 或设备局域网 IP 访问。

## 硬件接线摘要

- **ESP32 + NEO-M8N**：GPS TXD→GPIO16，RXD→GPIO17，PPS→GPIO5；OLED SDA/SCL→GPIO21/22；LED1→GPIO2，LED2→GPIO4。
- **ESP32-S3 N16R8 + ATGM336H**：GPS TXD→GPIO17，RXD→GPIO18，PPS→GPIO16；OLED SDA/SCL→GPIO8/9；TFT GMT024 的 SCL→GPIO12、SDA→GPIO11、CS→GPIO10、DC→GPIO13、RES→GPIO14、BLK→GPIO15；LED1→GPIO4，LED2→GPIO5；板载 RGB→GPIO48；BOOT→GPIO0。

S3 板载 RGB 状态：开机/寻星红常亮；30 秒无卫星蓝慢闪；临时授时蓝常亮；NMEA 连续授时 10 秒绿慢闪；PPS 锁定且 NTP 正常绿常亮 10 秒后熄灭；系统故障红快闪；联网故障红慢闪。完整灯态表见 [`esp32s3_n16r8_atgm336h/README.md`](esp32s3_n16r8_atgm336h/README.md)。

## 文档

- [`HOWTO.md`](HOWTO.md)：接线、编译、烧录、配网、TFT 翻转、OTA 与故障排查
- [`ARCHITECTURE.md`](ARCHITECTURE.md)：固件模块、数据流、分区与接口
- [`CHANGELOG.md`](CHANGELOG.md)：版本记录

## 许可证

MIT，见 [`LICENSE`](LICENSE)。