# ESP32-S3 N16R8 + ATGM336H GPS 校时/定位服务器（无屏简易版）

> 从 S3 完整版同步，编译时关闭 OLED 与 TFT（`ENABLE_OLED=0`、`ENABLE_TFT=0`），不包含屏幕驱动与字库；GPS、NTP、Web、AGNSS 和 LED/RGB 状态灯功能与完整版一致。下方屏幕接线与设置说明仅作完整版参考，本版本无需连接任何屏幕。

> 本目录是原 `GPS_project`（ESP32 + NEO-M8N）的独立副本分支，原工程保持不动。
> 适配 **ESP32-S3 N16R8（16MB Flash + 8MB OPI PSRAM） + ATGM336H（北斗 + GPS）**，新增 **AGNSS 星历下载/注入/Flash 缓存**。

## 1. 功能

- UART2 读取 ATGM336H NMEA 0183（`$GNGGA/$GNRMC/$GNVTG/$GNZDA/$GPGSV/$BDGSV` 等），支持 GPS + 北斗卫星显示
- GPS 校时：NMEA 授时 + PPS 秒脉冲对时（±100 ms → < 1 ms）
- 定位：经纬度 / 海拔 / 速度 / 航向 / HDOP / 卫星天空图 / 轨迹记录 / GPX / CSV
- 局域网 NTP 服务器（UDP 123, stratum 1）
- ATGM336H 配置：PCAS 指令下发 GPS+北斗双模 + 1Hz + 保存，恢复默认输出，查询模块版本
- **AGNSS 星历**：联网从在线 AGNSS 网关下载 GPS+北斗星历 → 校验 CASIC 帧 → 经 UART2 注入模块 → 缓存到 16MB Flash 的 `agnss` 分区；联网自动更新（2 小时），支持手动与无网回注缓存
- Web 仪表盘（内嵌固件，无需外网）、Wi-Fi OTA（网页上传 / espota）、OLED、**2.4 寸 TFT（GMT024 / ST7789 240×320，支持 180° 翻转）**
- **板载 WS2812 RGB 状态灯** + 外部 LED1/LED2 同步指示授时、定位与故障状态
- 固定 240MHz CPU，空闲 30 秒后 Wi-Fi Modem-sleep 省电

## 2. 接线（ESP32-S3 DevKitC-1 N16R8）

> S3 开发板丝印一般直接是 GPIO 编号（如 `17`、`18`），不是老 ESP32 的 `D16/D17`。

| 外设 | 外设引脚 | ESP32-S3 引脚 | 说明 |
|---|---|---|---|
| ATGM336H | TXD | **GPIO17**（UART2 RX） | 交叉接：模块发 → 板子收 |
| ATGM336H | RXD | **GPIO18**（UART2 TX） | 交叉接：板子发 → 模块收 |
| ATGM336H | PPS（可选） | **GPIO16** | 秒脉冲输入，接上后授时精度到毫秒级 |
| ATGM336H | VCC | **3V3** | ATGM336H 核心 2.7–3.6V，推荐 3V3；底板明确标 3.3–5V 时可接 5V |
| ATGM336H | GND | **GND** | 必须共地 |
| OLED SSD1306 | SDA / SCL | **GPIO8 / GPIO9** | 0.96"/1.3" I2C，3V3 供电（可选，可与 TFT 同时使用） |
| TFT GMT024（8pin SPI） | SCL / SCK | **GPIO12** | ST7789V 240×320，3.3V | 
| TFT GMT024 | SDA / MOSI | **GPIO11** | 数据输入 |
| TFT GMT024 | CS | **GPIO10** | 片选（低有效） |
| TFT GMT024 | DC / RS | **GPIO13** | 数据/指令选择 |
| TFT GMT024 | RES / RST | **GPIO14** | 复位（低有效） |
| TFT GMT024 | BLK / BL | **GPIO15** | 背光，高电平点亮；也可直接接 3V3 常亮 |
| TFT GMT024 | VCC / GND | **3V3 / GND** | 逻辑与背光供电，GND 必须共地 |
| LED1 授时/心跳 | 阳极串 220Ω~1kΩ | **GPIO4** | 高电平点亮，阴极到 GND |
| LED2 定位指示 | 阳极串 220Ω~1kΩ | **GPIO5** | 高电平点亮，阴极到 GND |
| 板载 RGB 状态灯 | — | **GPIO48** | WS2812（部分兼容板为 GPIO38/2，改 `RGB_LED_PIN`） |
| BOOT 键 | — | GPIO0（板载） | 长按 3 秒强制打开配置热点 |

**TFT 引脚集中排列在开发板同侧**：GPIO10–15（依次为 CS、MOSI、SCK、DC、RES、BLK），其中 SCK=12 / MOSI=11 使用 FSPI 默认引脚，杜邦线尽量短（<15cm）；如排线较长或花屏，把 `platformio.ini` 的 `TFT_SPI_HZ` 降到 16000000。

**避让引脚（N16R8 必须注意）**：GPIO26–37（Flash + 八线 OPI PSRAM，33–37 不可用）、GPIO19/20（原生 USB）、GPIO43/44（UART0/COM 下载）、GPIO0/3/45/46（启动 strapping）、GPIO48/38（部分板板载 RGB 灯，本固件默认占用 GPIO48 作为 RGB 状态灯）。

- ATGM336H TXD/RXD 为 3.3V TTL，与 S3 直连即可；PPS 是模块输出 → 板子输入，不要接反。
- 烧录/日志使用板上 **UART/COM** 那个 Type-C 口（板载 USB 转串口芯片）。若接原生 `USB` 口，需要编译时加 `-DARDUINO_USB_CDC_ON_BOOT=1`。

## 3. 编译与烧录

### 显示与指示灯

**2.4 寸 TFT（GMT024-8p10p-SPI，ST7789V 240×320）**：5 屏轮播（时间 / 卫星 / 定位 / 网络 / 系统），帧缓冲放 PSRAM，每秒渲染一次并逐行比较上一帧，只推送变化的行段，避免整屏刷新闪屏。设置页可开关显示、选择「正向 / 翻转 180°」（保存后立即生效，无需重启）。颜色异常时在 `platformio.ini` 调整 `TFT_BGR`（红蓝互换改 1）或 `TFT_INVERT`（颜色反相改 0）。字库由 `tools/gen_tft_font.py` 生成：Noto Sans SC Medium 26px + Bahnschrift 64px，4bpp 抗锯齿，存于 `src/tft_font.h`。

**板载 RGB 状态灯（默认 GPIO48）**：

| 状态 | 灯效 |
|---|---|
| 初始化 / 寻星（前 30 秒） | 红常亮 |
| 30 秒后仍无有效授时（找不到卫星） | 蓝慢闪 1Hz |
| 临时授时（NMEA 时间有效，未满 10 秒） | 蓝常亮 |
| NMEA 连续授时 10 秒（未 PPS 锁定） | 绿慢闪 1Hz |
| PPS 锁定且 NTP 服务正常 | 绿常亮 10 秒后熄灭 |
| 待机 | 熄灭 |
| 配网热点模式（仅 AP） | 紫慢闪 1Hz |
| 联网故障（已配 STA，开机 45 秒未连上路由器） | 红慢闪 1Hz |
| 系统故障（NTP 端口绑定失败 / SPIFFS 挂载失败 / PSRAM 未识别） | 红快闪 2Hz |

设置页关闭「LED 指示灯」后，外部 LED1/LED2 与 RGB 灯同时熄灭。外部 LED1（GPIO4）随 PPS 闪 35ms、无 PPS 时 1Hz 慢闪；LED2（GPIO5）定位有效常亮。

```powershell
# 进入分支目录
cd E:\Project\GPS_project\S3_ATGM336H

# 生成离线网页预览（可选）
python tools/build_preview.py

# 编译（首次全量约 1–3 分钟）
python -m platformio run -e esp32s3

# 首次烧录：整片擦除板载 demo（不备份 demo/旧 NVS）+ 写入 S3 固件
python tools/flash_all.py --port COMx
# 自动进入下载模式失败时：按住 BOOT → 短按 EN(RST) → 松开 BOOT，然后
python tools/flash_all.py --port COMx --manual

# 串口日志
python -m platformio device monitor --port COMx
```

- 构建产物：`.pio/build_gps/esp32s3/firmware.bin`
- 整片擦除参数：`erase-flash` → S3 偏移 `bootloader 0x0 / partitions 0x8000 / boot_app0 0xe000 / firmware 0x10000`，`qio / 80m / 16MB`
- 首次烧录会清空 NVS：上电后配置热点会开启（`GPS-Clock-XXXX` / `gps12345` / `192.168.4.1`），配网后关闭热点即可。

### 16MB 分区表（`partitions_s3_16mb.csv`）

| 名称 | 类型 | 偏移 | 大小 | 用途 |
|---|---|---|---|---|
| nvs | data/nvs | 0x9000 | 20KB | 设备配置 |
| otadata | data/ota | 0xE000 | 8KB | OTA 槽选择 |
| app0 | app/ota_0 | 0x10000 | 3MB | 固件槽 A |
| app1 | app/ota_1 | 0x310000 | 3MB | 固件槽 B（OTA 双槽） |
| agnss | data/spiffs | 0x610000 | 1MB | AGNSS 星历缓存（SPIFFS） |

## 4. ATGM336H 配置（PCAS）

设置页「ATGM336H 配置与 AGNSS 星历」或直接访问 API：

| API | 作用 |
|---|---|
| `GET /api/gps_cfg` | 发送 `$PCAS04,3`（GPS+北斗双模）、`$PCAS02,1000`（1Hz）、`$PCAS00`（保存），掉电保持 |
| `GET /api/gps_restore` | 重新开启标准 NMEA 语句集合（`$PCAS03,1,1,1,1,1,1,1,1`）+ 双模 + 1Hz + 保存（不清星历） |
| `GET /api/gps_info` | 发送 `$PCAS06,0*1B` 并返回 700ms 内模块文本回复（查询版本） |

PCAS 指令无 ACK，以下发后的 NMEA 输出（`$GNxxx`、`$GPGSV`、`$BDGSV`）验证是否生效。

## 5. AGNSS 星历功能

- 服务：中科微在线 AGNSS 网关 `121.41.40.95:2621`（`www.gnss-aide.com`），默认试用账号 `user=freetrial;pwd=123456`（1000 次/小时，可在源码/编译宏 `AGNSS_USER/AGNSS_PASS/AGNSS_HOST/AGNSS_PORT` 覆盖）。
- 请求：有定位（或缓存过历史位置）时 `cmd=full;lat=..;lon=..;alt=..;`（位置误差 < 100km），否则 `cmd=eph;`，并带 `gnss=gps,bds;`。
- 响应：ASCII 头 `AGNSS data from CASIC.\nDataLength: N.\nLimitation: x/1000.\n` + N 字节 CASIC 二进制体。
- 校验：逐帧检查 `0xBA 0xCE` 同步头、载荷长度 16 位小端、4 字节对齐、范围、32 位字累加校验和；统计 GPS 星历 `0x08/0x07`、北斗星历 `0x08/0x02`、电离层/UTC 帧与 `AID-INI 0x0B/0x01`。
- 注入：校验通过后原样经 UART2 发给模块（`cmd=full` 的 AID-INI 含时间，立即发送），监听 CASIC ACK-ACK/NACK。
- 缓存：有效包写入 `agnss` 分区 `/agnss/agnss.bin`（含魔数、长度、CRC32、保存时间、星历统计、最近位置）；上电自动加载，无网时可回注。
- 自动策略：STA 连上路由器后，缓存缺失或超过 2 小时自动下载；失败 5 分钟后重试。
- API：`GET /api/agnss`（下载+注入）、`GET /api/agnss?src=cache`（回注缓存）、`GET /api/agnss_status`（缓存与最近结果）。

> 说明：AGNSS 为第三方在线服务，可用性/账号策略可能变化；失败不影响模块自身冷/温启动定位。

## 6. 其他 API 与脚本

- 常用 API 列表：`/api`、`/api/status`、`/api/time`、`/api/position`、`/api/sats`、`/api/debug`（含 `psramKB`、`antenna`、`agnss` 缓存信息）、`/api/nmea`、`/api/gps_cfg`、`/api/gps_restore`、`/api/gps_info`、`/api/agnss`、`/api/agnss_status`、`/api/uarttest`
- `python tools/build_progress.py [--upload]`：带进度条编译/上传
- `python tools/ota_push.py <设备IP>` / `tools/ota_push.ps1`：Wi-Fi 推送 OTA
- `python tools/watch_and_flash.py --port COMx`：等待手动进入下载模式后擦除烧录

## 7. 常见问题

- **收不到 NMEA**：检查 3V3 供电、共地、GPS TXD→GPIO17 / RXD→GPIO18 是否交叉；调试页看 `rxBytes` 是否增长；必要时用 `/api/uarttest` 短接 GPIO17↔GPIO18 做自环测试。
- **卫星页没有北斗**：确认固件为 S3/ATGM336H 分支并已下发双模配置；原始 NMEA 中应出现 `$BDGSV`（或 `$GBGSV`）与 `$BDGSA`。
- **OLED 不亮**：确认 SDA=GPIO8、SCL=GPIO9、3V3 供电，I2C 地址 0x3C/0x3D。
- **TFT 不亮 / 白屏**：确认 VCC=3V3、GND 共地、SCK=GPIO12、MOSI=GPIO11、CS=GPIO10、DC=GPIO13、RST=GPIO14、BLK=GPIO15（或直接接 3V3）；串口日志应有 `[tft] ST7789 240x320 ready`。若日志无这一行，检查 PSRAM 是否正常（`/api/debug` 的 `psramKB`）。
- **TFT 花屏或颜色不对**：把 SPI 频率降到 `TFT_SPI_HZ=16000000`；红蓝互换改 `TFT_BGR=1`；黑白反相改 `TFT_INVERT=0`；显示方向颠倒可在设置页选择「翻转 180°」。
- **屏幕内容上下颠倒**：设置页「TFT 屏幕方向」选「翻转 180°」并保存，无需重新烧录。
- **AGNSS 失败**：确认设备 STA 已联网（能访问外网 121.41.40.95:2621）；`/api/agnss_status` 查看 `last.msg`；免费试用账号可能限流或不定期失效。
- **PPS 无脉冲**：ATGM336H 定位后才输出 PPS；确认接 GPIO16 且模块为 3.3V 电平；未接 PPS 时 NMEA 授时仍可用（约 ±100 ms）。