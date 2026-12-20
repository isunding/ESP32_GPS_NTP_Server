# ESP32 + NEO-M8N-0-10 · GPS 校时 / 定位 / NTP / 多页面 Web / OTA

把 ESP32 放在**室外/窗边**接 GPS 天线收星，通过 Wi-Fi 在**室内**打开网页或调用 API 看定位、校时、取数、调试、OTA 升级。

```
┌──────────────┐ UART2 (TX/RX) ┌──────────────┐
│ NEO-M8N-0-10 │──────────────▶│    ESP32     │──Wi-Fi──▶ 室内路由器 ──▶ 手机/电脑浏览器（7 个页面）
│ GPS 天线(室外)│  PPS(可选)    │ Web/NTP/API  │◀──Wi-Fi── 室内路由器 ◀── curl / Python
└──────────────┘               │ OLED 0.96"   │
                               │ LED1 / LED2  │
                               └──────────────┘
```

## 一、接线（ESP32 DevKit，30/38 针通用）

| 外设 | 外设引脚 | ESP32 端子 | 说明 |
|---|---|---|---|
| NEO-M8N | **TXD** | **GPIO16（D16 / RX2）** | GPS 发 → ESP32 收，**交叉接** |
| NEO-M8N | **RXD** | **GPIO17（D17 / TX2）** | ESP32 发 → GPS 收，交叉接 |
| NEO-M8N | VCC | 3V3 | NEO-M8N 是 3.3V 模块；带 LDO 的底板可接 5V/VIN（看底板丝印） |
| NEO-M8N | GND | GND | 必须共地 |
| NEO-M8N | PPS（可选） | **GPIO5** | 秒脉冲，接上后校时精度 < 1 ms；不接也能用 NMEA 授时（约 ±100 ms） |
| 0.96" OLED (SSD1306 128×64) | **SDA** | **GPIO21（D21）** | 默认 I2C 引脚；地址 0x3C（部分 0x3D，固件自动识别） |
| 0.96" OLED | **SCL** | **GPIO22（D22）** | |
| 0.96" OLED | VCC / GND | 3V3 / GND | 模块一般支持 3.3–5V，建议接 3V3 |
| LED1（授时/心跳） | 阳极串 220Ω~1kΩ | **GPIO2（D2）** | 无 PPS 时 1Hz 慢闪；有 PPS 时每秒随秒脉冲闪一下；板载 LED 一般就在 D2 |
| LED2（定位指示） | 阳极串 220Ω~1kΩ | **GPIO4（D4）** | 定位有效常亮，未定位熄灭 |

**D2 / D4 用作 LED 的说明**
- **D2(GPIO2) 可以接 LED**：它就是多数 ESP32 开发板的板载 LED 脚。但 GPIO2 是启动配置（strapping）脚，外接 LED 请串 220Ω~1kΩ 电阻到 GND，不要加上拉/大电流负载，否则可能影响启动或串口下载。
- **D4(GPIO4) 可以接 LED**：普通 GPIO，无启动限制，固件默认把它作为「定位指示灯」。它原本预留给 PPS 输入，现在 PPS 改到 **GPIO5**；不用 PPS 时 GPIO5 悬空即可。
- 其它注意：GPIO1/GPIO3（UART0）被 USB 串口（COM 口下载/日志）占用，不要接 GPS；GPIO6–11 接内部 Flash 不能用；GPIO34–39 只能输入。
- 所有引脚都能在 `platformio.ini` 的 `build_flags` 覆盖：`GPS_RX_PIN / GPS_TX_PIN / PPS_PIN / LED_PIN / LED2_PIN / OLED_SDA / OLED_SCL / OTA_PASS`。

## 二、功能

1. **GPS 校时**：NMEA（RMC/ZDA）授时约 ±100 ms；PPS 秒脉冲高精度对时 < 1 ms（显示每次修正量）；GPS 未定位时网络 NTP 临时兜底，定位后自动切回 GPS 时间。
2. **局域网 NTP 服务器**：UDP 123，stratum 1，refId "GPS"；失锁超过 5 秒不应答，避免发出错误时间。
3. **实时定位**：经纬度（十进制度 + 度分秒）、海拔、速度、航向、HDOP、定位质量、参与解算/在视卫星数。
4. **卫星天空图**：仰角/方位角/信噪比，多系统（GPS/北斗/GLONASS/Galileo/QZSS），卫星列表按 SNR 排序。
5. **轨迹记录**：RAM 环形缓冲 3000 点，自动累计里程、最高速度；地图（Leaflet/OSM，离线自动回退内置轨迹图）；导出 **GPX / CSV**。
6. **Wi-Fi（低功耗默认）**：默认仅 STA 连接室内路由器；热点 `GPS-Clock-XXXX`（密码 `gps12345`，地址 `192.168.4.1`）默认关闭，可在设置页勾选「开启配置热点 AP」、清除 Wi-Fi 或长按 BOOT 3 秒临时开启；`http://gps.local`（mDNS）；Wi-Fi 扫描。**Modem-sleep 只在无网页/API/NTP/OTA 访问 30 秒后才开启**，任一请求到达立刻退出休眠（避免 DTIM 休眠把网页请求拖到秒级超时）；OTA 传输期间固定关闭 Modem-sleep 提速。
7. **空闲省电 / Wi-Fi 唤醒**：无网页/API/NTP/OTA 访问 30 秒后进入空闲省电（仅开启 Wi-Fi Modem-sleep；AP 默认关闭），任一 HTTP 请求或 NTP 请求到达立即退出休眠并重新计时 30 秒（首个请求可能慢 1–2 秒）。**CPU 固定 240 MHz**：实测 Arduino-ESP32 3.x（IDF 5.x）下 Wi-Fi STA 连接时 `setCpuFrequencyMhz(80)` 会导致 TCP 吞吐骤降（`/api/status` 0.2 s → 14–18 s，网页等同打不开，升回 240 也无法恢复），因此取消自动降频。
8. **M8N 低功耗配置直接下发**：设置页「下发 GPS-only + 1 Hz 省电配置」或 `GET /api/gps_psm`，经 UART2 发 4 条 UBX（逐条校验 ACK）并写入模块 Flash；跟踪电流约 30 mA → 12 mA（会关闭 GLONASS/北斗/Galileo）。
9. **界面细节**：所有页面说明文字收进标题后的圆圈问号 `.help-q`（悬停或点按/聚焦显示气泡，动态说明如授时源同样挂问号）；首页大时钟右侧新增圆盘时钟（SVG，时/分/秒针平滑走动，未定位时变暗）；顶部标题栏右侧时间每 4 秒在「本地 / UTC」之间上下滚动切换。
10. **多页面 Web 仪表盘**（顶部导航栏切换，每页独立 URL，资源内嵌固件，无需外网）：
   | 页面 | 路径 | 内容 |
   |---|---|---|
   | 总览 | `/` | 大时钟 + 圆盘时钟、授时源/PPS、定位/卫星/授时/网络四张摘要卡片 |
   | 定位 | `/position` | 经纬度 + 度分秒、海拔/速度/航向/HDOP/卫星数/定位质量 |
   | 卫星 | `/sats` | 天空图 + 卫星列表（PRN/仰角/方位/SNR 条形图） |
   | 授时 | `/ntp` | 校时状态、系统时钟、NTP 服务器地址与各系统对时命令、精度说明 |
   | 地图 | `/map` | 地图/轨迹图切换、跟随、里程/最高速度、GPX/CSV、清除轨迹 |
   | 设置 | `/settings` | Wi-Fi 扫描/配网、Wi-Fi 省电/热点开关、GPS 波特率、时区、OLED/LED 开关、坐标格式、GPS 低功耗下发、重启、清 WiFi、设备信息、**OTA 升级** |
   | 调试 | `/debug` | 开放 API 列表、原始 NMEA 数据流（2 秒刷新）、诊断 JSON |
   公共资源：`/style.css`、`/app.js`；导航栏右侧有 GPS 状态点和本地时钟。
11. **开放 API**（CORS 已开启）：见下表，室内脚本/程序取数。
12. **OTA 无线升级**：网页上传 `.bin`（密码 `gpsota`）或 PlatformIO `espota` 推送；双 OTA 槽位分区，失败不影响当前固件。
13. **0.96" OLED**（两页每 5 秒轮播）：
    - 第 1 页：UTC 时间 + 授时源、纬度/经度、卫星数/HDOP、海拔/速度、日期与定位状态；
    - 第 2 页：Wi-Fi SSID/IP/RSSI、热点名、NTP 应答次数、轨迹点数。

## 三、首次使用（室外放模块，室内调试）

1. 编译烧录（见「五」）。
2. 接好 GPS、OLED、LED；把 GPS 模块/天线放到**室外或朝南窗台**（陶瓷天线面朝天空，远离金属、电源适配器、手机），线尽量短；USB 5V 供电（室内充电头 + 延长线 / 充电宝均可）。
3. 上电默认 9600 波特率，固件也支持自动识别波特率（9600/38400/57600/115200/230400/460800/921600）。
4. **配网**：首次烧录（NVS 无 `ssid`）默认开热点 `GPS-Clock-XXXX`（密码 `gps12345`）→ 打开 `http://192.168.4.1` → 「设置」页扫描选择路由器、填密码，按需取消勾选「开启配置热点 AP」→ 保存并应用。之后热点关闭，设备仅以 STA 连接，设置页可见设备 IP（如 `10.0.0.101`）。若已关闭热点且 Wi-Fi 失联：长按 BOOT 键 3 秒，或清除配置后重开热点。
5. 之后室内手机/电脑访问 `http://<设备IP>/` 或 `http://gps.local/`（Windows 需装 Bonjour 或直接 IP）。
6. 首次定位（冷启动）室外开阔处通常 30–60 秒；室内靠窗可能 1–3 分钟或定不到位，属正常现象。定位后 OLED 第 1 页出现经纬度、LED2 常亮、网页出现位置与轨迹。
7. 部署位置要同时兼顾「看得到天空」和「Wi-Fi 覆盖」：窗台、阳台外侧、屋檐下防水盒；网页右上角显示 RSSI，信号弱时换位置/换 2.4G 信道，或让室内电脑直连设备热点。

## 四、开放 API（室内 Wi-Fi 取数 / 调试）

Base：`http://<设备IP>`（或 `http://gps.local`），全部接口带 CORS，返回 JSON（除注明外）。

| 方法 | 路径 | 说明 |
|---|---|---|
| GET | `/api` | 接口索引（机器可读接口清单） |
| GET | `/api/status` | 全部状态：时间、定位、PPS、Wi-Fi、卫星、轨迹、NTP、系统 |
| GET | `/api/time` | 校时结果：`unix/unixMs/iso/local/tz/src/valid/gpsAge/pps`；`?fmt=unix` 返回纯文本秒 |
| GET | `/api/position` | 定位：`valid/fix/fixText/lat/lon/alt/speedKmh/course/sats/hdop/ageMs/localTime` |
| GET | `/api/sats` | 卫星：`inView/used/sats[{sys,prn,elev,az,snr}]` |
| GET | `/api/track` | 轨迹 `{n, pts:[[lat,lon],...]}` |
| GET | `/api/track.gpx` · `/api/track.csv` | 轨迹导出（GPX 1.1 / CSV：`time_utc,lat,lon`） |
| GET | `/api/nmea` | 最近 24 条原始 NMEA（text/plain） |
| GET | `/api/debug` | 诊断：芯片、Flash、堆内存、复位原因、Wi-Fi、串口计数、PPS、轨迹 |
| GET | `/api/config` | 读取配置：`ssid/hasPass/baud/tz/autoBaud/oledOn/ledOn/apOn/apRunning/wifiPs/ap/apPass/mdns` |
| POST | `/api/config` | 表单：`ssid, pass(留空不改), baud, tz(分钟), autoBaud=1|0, oledOn=1|0, ledOn=1|0, apOn=1|0, wifiPs=1|0`，保存并应用（Wi-Fi 模式切换延后 250 ms，先回响应） |
| GET | `/api/gps_psm` | 经 UART2 向 NEO-M8N 下发 GPS-only + 1 Hz PSM（4 条 UBX 逐条等 ACK，并保存到模块 Flash）；返回 `steps[{name,ack,result}]` |
| GET | `/api/gps_restore` | 把 NEO-M8N 恢复为出厂默认：多星座 GPS+GLONASS+SBAS+QZSS、1 Hz、全性能连续模式（CFG-CFG 恢复默认 → CFG-RATE → CFG-PMS Full power → 保存，逐条 ACK） |
| GET | `/api/scan` | 扫描附近 Wi-Fi：`[{ssid,rssi,enc}]`（阻塞 2~3 秒） |
| POST | `/api/action` | 表单 `cmd=reset_track` / `reboot` / `clear_wifi`（清除后打开热点） |
| POST | `/api/ota?key=gpsota` | multipart 上传固件（字段名 `firmware`），成功后自动重启 |

```bash
curl http://192.168.1.50/api/time
curl http://192.168.1.50/api/time?fmt=unix
curl http://192.168.1.50/api/position
curl http://192.168.1.50/api/status
curl http://192.168.1.50/api/track.gpx -o track.gpx

# 室内定时落盘 CSV（只依赖 Python 标准库）
python examples/pull_data.py http://192.168.1.50 --watch
python examples/pull_data.py http://192.168.1.50 --csv gps_log.csv --interval 5
```

时间为 UTC；`local/localTime` = UTC + `tz`（默认东八区 +480 分钟）。

### 用 ESP32 给室内电脑 / 手机校时

设备定位后自动应答 NTP（UDP 123）。「授时」页会按当前 IP 生成命令：

```bat
:: Windows（管理员；确保 Windows Time 服务已启动）
w32tm /config /manualpeerlist:"192.168.1.50" /syncfromflags:manual /update
w32tm /resync
```

```bash
# Linux
sudo chronyc add server 192.168.1.50 iburst
# 或临时：sudo ntpdate 192.168.1.50
# macOS
sudo sntp -sS 192.168.1.50
```

## 五、编译（带进度显示的独立窗口）、烧录与 OTA

环境：PlatformIO（`python -m platformio`，esp32dev + Arduino 框架）。**构建目录为 `.pio/build_gps`**（`platformio.ini` 的 `build_dir`），输出 `.pio/build_gps/esp32dev/firmware.bin`、`firmware.elf`。

**带进度显示的构建窗口（推荐）**：
- **双击 `build_window.bat`**：弹出独立的黑色控制台窗口，显示实时进度条：
  ```
  [######################....]  86%  00:49  链接 97/97  firmware.elf
  ```
  包含进度百分比、已用时、当前阶段（准备/编译/归档/链接/生成固件/完成）、已编译文件数与当前文件名；结束后显示 RAM/Flash 占用、固件路径与大小，并停住等待回车。完整日志同时写入 `build.log`，失败会列出错误摘要。
- 双击 `build.bat`：在自身窗口显示同样的进度。
- 双击 `build_flash.bat`：编译 + 烧录（会提示先按 BOOT 进下载模式）。
- 命令行：`python tools/build_progress.py`（输出重定向/无 TTY 时自动改为每 10% 打印一行）。

**PlatformIO 原生命令**（同样可用）：
```bash
cd E:/Project/GPS_project
python -m platformio run                       # 编译（增量约 15-30 秒，全量约 1 分钟）
python -m platformio run -t upload             # 烧录（自动搜索 COM 口）
python -m platformio device monitor            # 串口监视 115200
```
> 说明：修改 `platformio.ini` 的 `build_flags` 会触发全量重编译；只改网页/代码是增量。首次编译约 1 分钟，之后只改 `main.cpp` 约 15 秒、只改网页约 15 秒（仅重编 main.cpp 并链接）。

**串口下载模式**：本机 ESP32 自动下载电路未能拉起下载模式，esptool 报 `Wrong boot mode detected (0x13)` / `No serial data received`。烧录/擦除前请手动进入下载模式：**按住 BOOT 键不放 → 短按一下 EN(RST) 键 → 松开 BOOT**，然后：
- 双击 **`flash_all.bat`**：整片擦除（`--erase-all`，不备份旧固件）+ 一次性写入 bootloader / 分区表 / boot_app0 / firmware（脚本用 `--before no-reset`，不会把已进入的下载模式复位掉）。串口号默认 COM3，可改 `tools/flash_all.py --port COMx`。
- 或先整片擦除再单独烧录：`python -m esptool --port COM3 --before no-reset erase-flash`（擦除后需重新按 BOOT+EN 进下载模式）→ `python -m platformio run -t upload`。

**OTA（Wi-Fi 推送固件，设备在室外也能升级）**：
- 网页：设置页底部「固件升级 (OTA)」选择 `.pio/build_gps/esp32dev/firmware.bin`，输入密码 `gpsota`，点「上传并升级」，完成后自动重启。
- espota：`python -m platformio run -e esp32ota -t upload --upload_port <设备IP>`（默认带 `--auth=gpsota`）。
- 分区表 `default.csv` 保留两个 OTA 槽（各 1.25 MB），当前固件约 1.15 MB（Flash 89.7%，RAM 29.4%），仍可 OTA。

## 六、目录结构

```
platformio.ini             # 平台/构建目录(.pio/build_gps)/分区/引脚/OTA
build_window.bat           # 【推荐】弹出独立窗口，显示实时编译进度条
build.bat                  # 当前窗口显示编译进度
build_flash.bat            # 编译 + 烧录
flash_all.bat              # 整片擦除（不备份）+ 写入完整固件（需先 BOOT+EN 进下载模式）
tools/build_progress.py    # 进度条构建脚本（解析 PlatformIO 输出 + build.log）
tools/embed_web.py         # PlatformIO 预构建：web/ → src/web_page.h（9 个内嵌资源）
tools/build_preview.py     # 生成离线演示预览 web/preview/*.html（演示数据，无网络依赖）
tools/gen_font.py          # PIL 生成 OLED 5x7 点阵字体 src/font5x7.h
src/main.cpp               # 固件：NMEA/PPS 校时、NTP 服务器、Web/API、OLED、LED、OTA
src/web_page.h             # 自动生成（各页面 HTML、style.css、app.js）
src/font5x7.h              # 自动生成（OLED 字体）
web/style.css              # 全站样式（顶部导航 + 卡片）
web/app.js                 # 前端逻辑（按 body[data-page] 分页面初始化 + 公共轮询/时钟）
web/pages/index.html       # 总览
web/pages/position.html    # 定位
web/pages/sats.html        # 卫星
web/pages/ntp.html         # 授时
web/pages/map.html         # 地图与轨迹
web/pages/settings.html    # 设置 + OTA
web/pages/debug.html       # 调试 + API + NMEA
web/preview/               # 离线预览（python tools/build_preview.py 生成）
examples/pull_data.py      # 室内取数示例（Python 标准库）
```

**改网页流程**：编辑 `web/pages/*.html`、`web/style.css`、`web/app.js` → `python tools/build_preview.py` 本地离线看效果（演示数据）→ 编译烧录/OTA 后即生效（`embed_web.py` 会自动重新内嵌）。
**改固件流程**：编辑 `src/main.cpp` → 双击 `build_window.bat`（或 OTA 推送 `firmware.bin`）。

## 七、常见问题

- **esptool 连不上 / Wrong boot mode**：按住 BOOT + 短按 EN 进下载模式；或换数据线（有些线只能供电）。
- **网页没有位置/时间**：GPS 必须放在室外或靠南窗台看到天空；检查 GPS TXD→GPIO16、RXD→GPIO17 是否交叉、共地、3V3 供电；「调试」页看有没有 `$GP...`/`$GN...` 语句；固件自动尝试常见波特率。
- **有 NMEA 但无经纬度**：正在收星未定位，看卫星页是否有在视卫星；供电要足（3.3V ≥100mA），天线朝天空。
- **OLED 不亮**：确认 SDA=GPIO21、SCL=GPIO22、3.3V/GND；地址 0x3C/0x3D 自动识别；部分 0.96" 屏是 SH1106（列偏移 2 像素），需把代码里列地址 `0x00/0x10` 改为 `0x02/0x12`。
- **地图空白**：浏览器访问 OSM 瓦片需外网；页面会自动切到「轨迹图」，定位/校时/API/OTA 只依赖局域网。地图页默认按网络可用性自动选择：无法加载 Leaflet 时「地图」按钮置灰。
- **网页样式/数据没更新**：`/style.css`、`/app.js` 带 `no-cache`，但仍可能被浏览器强缓存，强制刷新（Ctrl+F5）即可；OTA 升级后建议刷新页面。
- **编译卡住/很慢**：历史构建目录 `.pio/build/` 已弃用（改用 `.pio/build_gps`），可手动删除；用 `build_window.bat` 看进度；修改 `build_flags` 会全量编译约 1 分钟。
- **安全**：API 无鉴权（局域网开放），OTA 需密码；不要把 HTTP 端口暴露到公网。
