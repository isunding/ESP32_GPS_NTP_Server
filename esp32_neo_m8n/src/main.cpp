/*
 * ESP32 + u-blox NEO-M8N-0-10
 * ------------------------------------------------------------------
 *  ● UART2 (GPIO16/17) 读取 NMEA 0183，解析 GGA / RMC / VTG / ZDA / GSV
 *  ● GPS 校时：NMEA 授时 + PPS 秒脉冲高精度对时（误差 < 1 ms）
 *  ● 定位：经纬度 / 海拔 / 速度 / 航向 / HDOP / 卫星 / 轨迹记录 / GPX / CSV
 *  ● 局域网 NTP 服务器 (UDP 123, stratum 1)，给电脑 / 手机 / 路由器授时
 *  ● Wi-Fi 默认仅 STA + Modem-sleep 省电；AP 热点默认关闭，可在设置页/长按 BOOT 3 秒临时开启
 *  ● 低功耗：AP 默认关闭；Wi-Fi Modem-sleep 仅在无 HTTP/OTA/NTP 访问 30 秒后开启，有访问立即唤醒（CPU 固定 240 MHz）
 *  ● Web 仪表盘（单页，内嵌在固件里，无需外网即可打开）
 *  ● OTA：网页上传 .bin 或 espota (ArduinoOTA) 推送
 *
 * 接线：GPS TXD -> GPIO16 (RX2)   GPS RXD -> GPIO17 (TX2)
 *       GPS PPS -> GPIO5 (可选)    GND -> GND    VCC -> 3V3
 *       OLED SDA -> GPIO21          OLED SCL -> GPIO22   VCC -> 3V3  GND -> GND
 *       LED1(授时/心跳) -> GPIO2    LED2(定位指示) -> GPIO4   各串 220Ω~1kΩ 到 GND
 */
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <esp32-hal-cpu.h>
#include <WiFiUdp.h>
#include <Preferences.h>
#include <Wire.h>
#include <Update.h>
#include <ArduinoOTA.h>
#include <time.h>
#include <sys/time.h>
#include <esp_system.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "web_page.h"
#include "oled_font.h"
#include "oled_font_gps.h"
#include "oled_font_big.h"

/* ---------------- 引脚（可在 platformio.ini build_flags 覆盖） ---------------- */
#ifndef GPS_RX_PIN
#define GPS_RX_PIN 16
#endif
#ifndef GPS_TX_PIN
#define GPS_TX_PIN 17
#endif
#ifndef PPS_PIN
#define PPS_PIN 5
#endif
#ifndef LED_PIN
#define LED_PIN 2    // D2：授时/心跳指示灯（有 PPS 随秒脉冲闪，无 PPS 时 1Hz 慢闪）
#endif
#ifndef LED2_PIN
#define LED2_PIN 4   // D4：定位指示灯（已定位常亮，未定位熄灭）
#endif
#ifndef OLED_SDA
#define OLED_SDA 21
#endif
#ifndef OLED_SCL
#define OLED_SCL 22
#endif
#ifndef BOOT_BTN_PIN
#define BOOT_BTN_PIN 0   // 板载 BOOT 键（GPIO0）：长按 3 秒强制打开配置热点 AP
#endif
#ifndef OTA_PASS
#define OTA_PASS "gpsota"
#endif

static const char *FW_VER = "1.0.0";
static const char *AP_PASS = "gps12345";
static const char *MDNS_NAME = "gps";
/* 网络临时授时用的公共 NTP 地址：直接写 IP，避免 DNS 查询阻塞主循环（hostByName 可能卡 5~10 秒） */
static const IPAddress NTP_SEED_IPS[] = {
  IPAddress(203, 107, 6, 88),    // ntp.aliyun.com
  IPAddress(120, 25, 115, 20),   // ntp1.aliyun.com
  IPAddress(162, 159, 200, 1),   // time.cloudflare.com
  IPAddress(216, 239, 35, 0),    // time.google.com
};
static const uint8_t NTP_SEED_IP_N = sizeof(NTP_SEED_IPS) / sizeof(NTP_SEED_IPS[0]);
/* 出厂默认 Wi-Fi（留空：首次启动打开配置热点，由用户在网页填写） */
static const char *DEF_WIFI_SSID = "";
static const char *DEF_WIFI_PASS = "";

/* ---------------- 配置（NVS） ---------------- */
struct Config {
  String ssid;
  String pass;
  uint32_t baud = 9600;
  int16_t tzMin = 480;
  bool autoBaud = true;
  uint8_t oledType = 0;  // 0=SSD1306, 1=SH1106（1.3"等 132 列控制器）
  bool oledOn = true;    // OLED 屏幕显示开关（关闭后熄屏，但 I2C 检测保持）
  bool ledOn = true;     // LED 指示灯开关（授时心跳 LED1 / 定位指示 LED2）
  bool apOn = false;     // 配置热点 AP 开关（默认关闭，仅在配网/临时直连时开启）
  bool wifiPs = true;    // Wi-Fi 省电（Modem-sleep）
  uint8_t coordFmt = 0;  // 坐标显示格式：0=十进制度(dd)，1=度分秒(dms)
};
static Config cfg;
static Preferences prefs;

static void loadConfig() {
  prefs.begin("gpscfg", true);
  bool firstBoot = !prefs.isKey("ssid");  // 首次烧录（NVS 里还没有 ssid）默认开一次热点，方便配网
  cfg.ssid = prefs.getString("ssid", DEF_WIFI_SSID);
  cfg.pass = prefs.getString("pass", DEF_WIFI_PASS);
  cfg.baud = prefs.getUInt("baud", 9600);
  cfg.tzMin = prefs.getShort("tz", 480);
  cfg.autoBaud = prefs.getBool("auto", true);
  cfg.oledType = prefs.getUChar("oled", 0);
  cfg.oledOn = prefs.getBool("oledOn", true);
  cfg.ledOn = prefs.getBool("ledOn", true);
  cfg.apOn = prefs.getBool("apOn", firstBoot);
  cfg.wifiPs = prefs.getBool("wifiPs", true);
  cfg.coordFmt = prefs.getUChar("coordFmt", 0);
  prefs.end();
  if (cfg.baud < 1200 || cfg.baud > 921600) cfg.baud = 9600;
  if (cfg.tzMin < -720 || cfg.tzMin > 840) cfg.tzMin = 480;
  if (cfg.oledType > 1) cfg.oledType = 0;
  if (cfg.coordFmt > 1) cfg.coordFmt = 0;
}

static void saveConfig() {
  prefs.begin("gpscfg", false);
  prefs.putString("ssid", cfg.ssid);
  prefs.putString("pass", cfg.pass);
  prefs.putUInt("baud", cfg.baud);
  prefs.putShort("tz", cfg.tzMin);
  prefs.putBool("auto", cfg.autoBaud);
  prefs.putUChar("oled", cfg.oledType);
  prefs.putBool("oledOn", cfg.oledOn);
  prefs.putBool("ledOn", cfg.ledOn);
  prefs.putBool("apOn", cfg.apOn);
  prefs.putBool("wifiPs", cfg.wifiPs);
  prefs.putUChar("coordFmt", cfg.coordFmt);
  prefs.end();
}

/* ---------------- 全局对象 ---------------- */
static WebServer server(80);
static WiFiUDP ntpUdp;
static char apName[28];
static uint8_t oledAddr = 0;      // OLED I2C 地址（0 = 未检测到）
static bool oledReady = false;
static bool oledSendInit();       // 按当前 cfg.oledType 初始化屏幕（定义在 OLED 段）
static void oledSetPower(bool on); // 开/关屏幕显示（定义在 OLED 段）

/* ---------------- 时间工具 ---------------- */
static inline int64_t sysEpochUs() {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  return (int64_t)tv.tv_sec * 1000000LL + (int64_t)tv.tv_usec;
}

static inline void setSysEpoch(int64_t sec, int32_t usec) {
  if (usec < 0) usec = 0;
  if (usec > 999999) usec = 999999;
  struct timeval tv;
  tv.tv_sec = (time_t)sec;
  tv.tv_usec = (suseconds_t)usec;
  settimeofday(&tv, nullptr);
}

static inline bool timeKnown() { return time(nullptr) > 1700000000; }

static int64_t daysFromCivil(int y, int m, int d) {
  y -= m <= 2;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153u * (unsigned)(m + (m > 2 ? -3 : 9)) + 2u) / 5u + (unsigned)d - 1u;
  const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
  return (int64_t)era * 146097LL + (int64_t)doe - 719468LL;
}

static bool validDateYMD(int y, int mo, int d) {
  static const int mdays[12] = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (y < 2020 || y > 2099 || mo < 1 || mo > 12 || d < 1) return false;
  int dd = mdays[mo - 1];
  if (mo == 2) dd = ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0) ? 29 : 28;
  return d <= dd;
}

static int64_t epochFromUTC(int y, int mo, int d, int h, int mi, int s) {
  if (!validDateYMD(y, mo, d) || h < 0 || h > 23 || mi < 0 || mi > 59 || s < 0 || s > 59) return -1;
  return daysFromCivil(y, mo, d) * 86400LL + (int64_t)h * 3600 + mi * 60 + s;
}

static bool parseTimeOfDay(const char *s, int &h, int &m, int &sec, int &ms) {
  if (!s || strlen(s) < 6) return false;
  for (int i = 0; i < 6; i++)
    if (!isdigit((unsigned char)s[i])) return false;
  h = (s[0] - '0') * 10 + (s[1] - '0');
  m = (s[2] - '0') * 10 + (s[3] - '0');
  sec = (s[4] - '0') * 10 + (s[5] - '0');
  if (h > 23 || m > 59 || sec > 60) return false;
  if (sec == 60) sec = 59;  // 闰秒按 59 处理
  ms = 0;
  if (strlen(s) > 7 && s[6] == '.') {
    int mul = 100;
    for (int i = 7; s[i] && isdigit((unsigned char)s[i]) && mul > 0; i++) {
      ms += (s[i] - '0') * mul;
      mul /= 10;
    }
  }
  return true;
}

static bool parseDateDDMMYY(const char *s, int &d, int &mo, int &y) {
  if (!s || strlen(s) != 6) return false;
  for (int i = 0; i < 6; i++)
    if (!isdigit((unsigned char)s[i])) return false;
  d = (s[0] - '0') * 10 + (s[1] - '0');
  mo = (s[2] - '0') * 10 + (s[3] - '0');
  y = 2000 + (s[4] - '0') * 10 + (s[5] - '0');
  return true;
}

/* ---------------- GPS 数据 ---------------- */
struct GpsData {
  bool timeValid = false;
  int64_t epochSec = 0;
  int msFrac = 0;
  uint32_t lastNavMs = 0;
  uint32_t timeSyncs = 0;

  bool posValid = false;
  uint32_t lastPosMs = 0;
  uint8_t fix = 0;
  double lat = 0, lon = 0;
  float alt = 0, hdop = 99.9f, speedKmh = 0, course = 0;
  uint8_t satsUsed = 0;
};
static GpsData gps;

enum SteerSrc : uint8_t { SRC_NONE = 0, SRC_SNTP, SRC_NMEA, SRC_PPS };
static SteerSrc steerSrc = SRC_NONE;

/* ---------------- PPS ---------------- */
static volatile uint32_t ppsSeq = 0;
static volatile uint32_t ppsEdgeMicros = 0;
static uint32_t ppsSeenSeq = 0;
static uint32_t ppsCount = 0;
static uint32_t ppsLastEdgeMs = 0;
static bool ppsSynced = false;
static uint32_t ppsLockCount = 0;
static int64_t ppsLastTargetSec = 0;
static float ppsLastErrMs = 0.0f;
static bool ppsHadLock = false;       // 是否曾经锁定过（区分首次锁定与重锁）
static uint32_t ppsLostCount = 0;     // PPS 失锁次数
static uint32_t ppsRelockCount = 0;   // PPS 重新锁定次数（不含首次）
static uint32_t ppsLockStartMs = 0;   // 本轮连续锁定起始时刻（失锁归零）
static const uint8_t PPS_ERR_N = 30;  // 误差统计窗口（最近 30 次修正）
static float ppsErrRing[PPS_ERR_N];
static uint8_t ppsErrIdx = 0, ppsErrCnt = 0;

static void IRAM_ATTR onPps() {
  ppsSeq = ppsSeq + 1;
  ppsEdgeMicros = micros();
}

/* ---------------- 卫星 ---------------- */
#define SAT_MAX 64
struct SatInfo {
  uint8_t sys = 0, prn = 0, elev = 0, snr = 0;
  int16_t az = 0;
  uint32_t lastMs = 0;
  bool present = false;
};
static SatInfo sats[SAT_MAX];

static uint8_t talkerToSys(const char *t) {
  if (t[0] == 'G' && t[1] == 'P') return 1;  // GPS
  if (t[0] == 'G' && t[1] == 'L') return 2;  // GLONASS
  if (t[0] == 'G' && t[1] == 'A') return 3;  // Galileo
  if (t[0] == 'G' && t[1] == 'B') return 4;  // BeiDou
  if (t[0] == 'G' && t[1] == 'Q') return 5;  // QZSS
  if (t[0] == 'G' && t[1] == 'N') return 6;  // 混合
  return 0;
}

static void updateSat(uint8_t sys, uint8_t prn, int elev, int az, int snr) {
  int idx = -1, empty = -1, oldest = -1;
  for (int i = 0; i < SAT_MAX; i++) {
    if (sats[i].present && sats[i].sys == sys && sats[i].prn == prn) {
      idx = i;
      break;
    }
    if (!sats[i].present && empty < 0) empty = i;
    if (sats[i].present && (int32_t)(sats[i].lastMs - sats[oldest < 0 ? i : oldest].lastMs) < 0) oldest = i;
  }
  if (idx < 0) idx = (empty >= 0) ? empty : (oldest >= 0 ? oldest : 0);
  sats[idx].present = true;
  sats[idx].sys = sys;
  sats[idx].prn = prn;
  sats[idx].elev = (uint8_t)constrain(elev, 0, 90);
  sats[idx].az = (int16_t)constrain(az, 0, 360);
  sats[idx].snr = (uint8_t)constrain(snr, 0, 99);
  sats[idx].lastMs = millis();
}

static uint16_t activeSatCount(uint32_t up) {
  uint16_t n = 0;
  for (int i = 0; i < SAT_MAX; i++)
    if (sats[i].present && (uint32_t)(up - sats[i].lastMs) < 12000) n++;
  return n;
}

/* ---------------- 原始 NMEA 环形缓冲 ---------------- */
#define RAW_N 24
#define RAW_LEN 96
static char rawRing[RAW_N][RAW_LEN];
static uint8_t rawIdx = 0, rawCnt = 0;

static void rawPush(const char *line) {
  if (line[0] != '$') return;
  strncpy(rawRing[rawIdx], line, RAW_LEN - 1);
  rawRing[rawIdx][RAW_LEN - 1] = 0;
  rawIdx = (rawIdx + 1) % RAW_N;
  if (rawCnt < RAW_N) rawCnt++;
}

/* ---------------- 轨迹 ---------------- */
#define TRACK_MAX 3000
struct TrackPt {
  int32_t latE7, lonE7;
  uint32_t sec;
};
static TrackPt track[TRACK_MAX];
static int trackHead = 0, trackCount = 0;
static double trackDist = 0.0;
static float trackMaxKmh = 0.0f;
static uint32_t lastTrackPushMs = 0;

static double haversineM(double lat1, double lon1, double lat2, double lon2) {
  const double D2R = 0.017453292519943295;
  double p1 = lat1 * D2R, p2 = lat2 * D2R;
  double dp = (lat2 - lat1) * D2R, dl = (lon2 - lon1) * D2R;
  double a = sin(dp / 2) * sin(dp / 2) + cos(p1) * cos(p2) * sin(dl / 2) * sin(dl / 2);
  if (a > 1.0) a = 1.0;
  return 2.0 * 6371000.0 * asin(sqrt(a));
}

static void resetTrack() {
  trackHead = 0;
  trackCount = 0;
  trackDist = 0.0;
  trackMaxKmh = 0.0f;
}

static void pushTrack() {
  TrackPt p;
  p.latE7 = (int32_t)llround(gps.lat * 1e7);
  p.lonE7 = (int32_t)llround(gps.lon * 1e7);
  p.sec = (uint32_t)time(nullptr);
  if (trackCount < TRACK_MAX) {
    track[(trackHead + trackCount) % TRACK_MAX] = p;
    trackCount++;
  } else {
    track[trackHead] = p;
    trackHead = (trackHead + 1) % TRACK_MAX;
  }
  lastTrackPushMs = millis();
}

static void onPositionUpdate() {
  uint32_t now = millis();
  gps.lastPosMs = now;

  if (trackCount == 0) {
    pushTrack();
  } else if ((uint32_t)(now - lastTrackPushMs) >= 950) {
    const TrackPt &lp = track[(trackHead + trackCount - 1) % TRACK_MAX];
    double d = haversineM(lp.latE7 / 1e7, lp.lonE7 / 1e7, gps.lat, gps.lon);
    uint32_t dtMs = now - lastTrackPushMs;
    if (d >= 1.0 || dtMs >= 5000) {
      if (dtMs <= 60000 && d < 2000.0) trackDist += d;  // 明显跳点不计入里程
      pushTrack();
    }
  }
  if (gps.speedKmh > trackMaxKmh && gps.speedKmh < 500.0f) trackMaxKmh = gps.speedKmh;
}

/* ---------------- NMEA 解析 ---------------- */
static uint32_t curBaud = 9600;  // 当前 GPS 串口波特率（自动识别时会变动）
static uint32_t nmeaOk = 0, nmeaBad = 0;
static uint32_t rxBytes = 0;     // UART2 收到的原始字节总数（诊断用）
static uint32_t lastLineOkMs = 0;

/* GPS 授时成功率（最近 60 秒滑动窗口，每秒一格，记该秒内是否有有效授时） */
static bool gpsSyncThisSec = false;
static uint8_t gpsHitRing[60];
static uint8_t gpsHitIdx = 0;
static uint32_t gpsHitCount = 0, gpsHitWin = 0, gpsHitTickMs = 0;

static void pollGpsSyncStats() {
  uint32_t now = millis();
  if ((uint32_t)(now - gpsHitTickMs) < 1000) return;
  if ((uint32_t)(now - gpsHitTickMs) > 3000) gpsHitTickMs = now;  // 阻塞后重新对齐
  else gpsHitTickMs += 1000;
  uint8_t old = gpsHitRing[gpsHitIdx];
  uint8_t cur = gpsSyncThisSec ? 1 : 0;
  gpsHitRing[gpsHitIdx] = cur;
  gpsHitCount = gpsHitCount + cur - old;
  gpsHitIdx = (uint8_t)((gpsHitIdx + 1) % 60);
  if (gpsHitWin < 60) gpsHitWin++;
  gpsSyncThisSec = false;
}

static bool parseCoord(const char *val, const char *hemi, double limit, double &out) {
  if (!val || !*val || !hemi || !*hemi) return false;
  char h = hemi[0];
  if (h != 'N' && h != 'S' && h != 'E' && h != 'W') return false;
  double v = atof(val);
  if (!(v >= 0.0)) return false;
  int deg = (int)(v / 100.0);
  double mn = v - deg * 100.0;
  if (mn >= 60.0) return false;
  double d = deg + mn / 60.0;
  if (d > limit) return false;
  if (h == 'S' || h == 'W') d = -d;
  out = d;
  return true;
}

static int hexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

static bool verifyChecksum(const char *s) {
  if (s[0] != '$') return false;
  const char *star = strchr(s, '*');
  if (!star || !star[1] || !star[2]) return false;
  uint8_t cs = 0;
  for (const char *p = s + 1; p < star; p++) cs ^= (uint8_t)(*p);
  int h1 = hexVal(star[1]), h2 = hexVal(star[2]);
  if (h1 < 0 || h2 < 0) return false;
  return cs == (uint8_t)(h1 * 16 + h2);
}

static void applyGpsTime(int64_t sec, int msFrac) {
  if (sec < 1577836800LL || sec > 4102444800LL) return;  // 2020..2100
  gps.epochSec = sec;
  gps.msFrac = msFrac;
  gps.timeValid = true;
  gps.lastNavMs = millis();
  gps.timeSyncs++;
  gpsSyncThisSec = true;
  bool ppsRecent = ppsCount > 0 && (uint32_t)(millis() - ppsLastEdgeMs) < 2500;
  if (!ppsRecent) {
    // 没有 PPS 时用 NMEA 报文里的时间直接校时（精度约 ±100ms）
    setSysEpoch(sec, msFrac * 1000);
    steerSrc = SRC_NMEA;
  }
}

static void parseGGA(char **f, int nf) {
  if (nf < 10) return;
  int fix = atoi(f[6]);
  int used = atoi(f[7]);
  float hdop = (float)atof(f[8]);
  gps.fix = (fix > 0 && fix <= 8) ? (uint8_t)fix : 0;
  gps.satsUsed = (uint8_t)constrain(used, 0, 99);
  gps.hdop = (hdop > 0.0f && hdop < 100.0f) ? hdop : 99.9f;

  double lat, lon;
  bool ok = fix > 0 && parseCoord(f[2], f[3], 90.0, lat) && parseCoord(f[4], f[5], 180.0, lon);
  if (ok) {
    gps.lat = lat;
    gps.lon = lon;
    gps.alt = (float)atof(f[9]);
    gps.posValid = true;
    onPositionUpdate();
  } else {
    gps.posValid = false;
  }
}

static void parseRMC(char **f, int nf) {
  if (nf < 10) return;
  bool active = (f[2][0] == 'A');
  if (active) {
    int d = 0, mo = 0, y = 0, h = 0, mi = 0, s = 0, ms = 0;
    if (parseDateDDMMYY(f[9], d, mo, y) && parseTimeOfDay(f[1], h, mi, s, ms)) {
      int64_t e = epochFromUTC(y, mo, d, h, mi, s);
      if (e > 0) applyGpsTime(e, ms);
    }
    double lat, lon;
    if (parseCoord(f[3], f[4], 90.0, lat) && parseCoord(f[5], f[6], 180.0, lon)) {
      gps.lat = lat;
      gps.lon = lon;
      float sp = (float)atof(f[7]) * 1.852f;
      if (sp >= 0.0f && sp < 600.0f) gps.speedKmh = sp;
      gps.course = (float)atof(f[8]);
      // 如果模块没有输出 GGA，RMC 也能独立定位
      if ((uint32_t)(millis() - gps.lastPosMs) > 800) {
        if (gps.fix == 0) gps.fix = 1;
        gps.posValid = true;
        onPositionUpdate();
      }
    }
  } else if (f[2][0] == 'V') {
    gps.posValid = false;
  }
}

static void parseVTG(char **f, int nf) {
  if (nf < 8 || !gps.posValid) return;
  float kmh = (float)atof(f[7]);
  if (kmh >= 0.0f && kmh < 600.0f) gps.speedKmh = kmh;
  if (f[1][0]) gps.course = (float)atof(f[1]);
}

static void parseZDA(char **f, int nf) {
  if (nf < 5) return;
  int h = 0, mi = 0, s = 0, ms = 0;
  int d = atoi(f[2]), mo = atoi(f[3]), y = atoi(f[4]);
  if (parseTimeOfDay(f[1], h, mi, s, ms)) {
    int64_t e = epochFromUTC(y, mo, d, h, mi, s);
    if (e > 0) applyGpsTime(e, ms);
  }
}

static void parseGSV(char **f, int nf) {
  uint8_t sys = talkerToSys(f[0] + 1);
  if (!sys) return;
  for (int i = 4; i + 3 < nf; i += 4) {
    if (!f[i][0] || !f[i + 1][0]) continue;
    int prn = atoi(f[i]);
    if (prn <= 0 || prn > 99) continue;
    int elev = atoi(f[i + 1]);
    int az = atoi(f[i + 2]);
    int snr = f[i + 3][0] ? atoi(f[i + 3]) : 0;
    updateSat(sys, (uint8_t)prn, elev, az, snr);
  }
}

static void handleLine(const char *line) {
  rawPush(line);
  if (!verifyChecksum(line)) {
    nmeaBad++;
    return;
  }
  nmeaOk++;
  lastLineOkMs = millis();
  if (curBaud != cfg.baud) {
    cfg.baud = curBaud;
    saveConfig();
  }

  char work[180];
  strncpy(work, line, sizeof(work) - 1);
  work[sizeof(work) - 1] = 0;
  char *star = strchr(work, '*');
  if (star) *star = 0;

  char *f[24];
  int nf = 0;
  char *p = work;
  f[nf++] = p;
  while (*p && nf < 24) {
    if (*p == ',') {
      *p = 0;
      f[nf++] = p + 1;
    }
    p++;
  }
  if (nf < 2) return;
  const char *type = f[0] + 3;  // "$GP" 之后
  if (strncmp(f[0], "$G", 2) != 0) return;
  if (!strcmp(type, "GGA")) parseGGA(f, nf);
  else if (!strcmp(type, "RMC")) parseRMC(f, nf);
  else if (!strcmp(type, "VTG")) parseVTG(f, nf);
  else if (!strcmp(type, "ZDA")) parseZDA(f, nf);
  else if (!strcmp(type, "GSV")) parseGSV(f, nf);
}

/* ---------------- GPS 串口 ---------------- */
static const uint32_t BAUD_TABLE[] = {9600, 38400, 115200, 57600, 4800, 230400, 460800, 921600};
static const uint8_t BAUD_N = sizeof(BAUD_TABLE) / sizeof(BAUD_TABLE[0]);
static uint8_t baudIdx = 0;
static char nmeaBuf[192];
static int nmeaLen = 0;

static void startGpsSerial(uint32_t baud, bool save) {
  Serial2.end();
  delay(30);
  Serial2.begin(baud, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);
  curBaud = baud;
  nmeaLen = 0;
  lastLineOkMs = millis();
  for (uint8_t i = 0; i < BAUD_N; i++) {
    if (BAUD_TABLE[i] == baud) {
      baudIdx = i;
      break;
    }
  }
  if (save && cfg.baud != baud) {
    cfg.baud = baud;
    saveConfig();
  }
  Serial.printf("[gps] UART2 RX=%d TX=%d @ %lu 8N1\n", GPS_RX_PIN, GPS_TX_PIN, (unsigned long)baud);
}

static void pollGps() {
  while (Serial2.available()) {
    int c = Serial2.read();
    if (c < 0) break;
    rxBytes++;
    if (c == '\n' || c == '\r') {
      if (nmeaLen > 0) {
        nmeaBuf[nmeaLen] = 0;
        handleLine(nmeaBuf);
        nmeaLen = 0;
      }
    } else if (nmeaLen < (int)sizeof(nmeaBuf) - 1) {
      nmeaBuf[nmeaLen++] = (char)c;
    } else {
      nmeaLen = 0;  // 溢出，丢弃
    }
  }
  // 自动波特率：长时间没有合法 NMEA 就轮询下一个波特率
  if (cfg.autoBaud && (uint32_t)(millis() - lastLineOkMs) > 4000) {
    baudIdx = (baudIdx + 1) % BAUD_N;
    startGpsSerial(BAUD_TABLE[baudIdx], false);
  }
}

/* ---------------- PPS 对时 ---------------- */
static void pollPps() {
  uint32_t nowMs = millis();
  // 失锁检测：超过 2.5 秒没有 PPS 边沿 → 清零锁定状态、锁龄归零、丢失次数 +1
  bool ppsActive = ppsCount > 0 && (uint32_t)(nowMs - ppsLastEdgeMs) < 2500;
  if (ppsSynced && !ppsActive) {
    ppsSynced = false;
    ppsLostCount++;
    ppsLockStartMs = 0;
    Serial.println("[pps] lock lost");
  }
  if (ppsSeq == ppsSeenSeq) return;
  ppsSeenSeq = ppsSeq;
  ppsCount++;
  ppsLastEdgeMs = nowMs;

  if (!gps.timeValid) return;
  if ((uint32_t)(nowMs - gps.lastNavMs) > 1600) return;  // 报文太旧，不对时
  int64_t targetSec = gps.epochSec + 1;
  if (targetSec == ppsLastTargetSec) return;
  int64_t targetUs = targetSec * 1000000LL;
  double errMs = (double)(targetUs - sysEpochUs()) / 1000.0;
  if (errMs < -2000.0 || errMs > 2000.0) errMs = 0.0;

  ppsLastTargetSec = targetSec;
  ppsLastErrMs = (float)errMs;
  // 锁定/重锁与连续锁龄
  if (!ppsSynced) {
    if (ppsHadLock) ppsRelockCount++;
    ppsHadLock = true;
    ppsLockStartMs = nowMs;
    ppsSynced = true;
    Serial.println("[pps] locked");
  } else {
    // 误差统计（最近 30 次）：只统计已锁定后的逐秒跟踪误差，
    // 首次入锁那一次是串口延迟造成的初始大修正（可达数百 ms），不计入平均/最大
    ppsErrRing[ppsErrIdx] = (float)errMs;
    ppsErrIdx = (uint8_t)((ppsErrIdx + 1) % PPS_ERR_N);
    if (ppsErrCnt < PPS_ERR_N) ppsErrCnt++;
  }
  ppsLockCount++;
  steerSrc = SRC_PPS;
  gpsSyncThisSec = true;
  setSysEpoch(targetSec, 0);
}

/* 最近 ppsErrCnt 次 PPS 修正误差的平均绝对值 / 最大绝对值 */
static void ppsErrStats(float &avgAbs, float &maxAbs) {
  avgAbs = 0.0f;
  maxAbs = 0.0f;
  if (ppsErrCnt == 0) return;
  float sum = 0.0f;
  for (uint8_t i = 0; i < ppsErrCnt; i++) {
    float a = fabsf(ppsErrRing[i]);
    sum += a;
    if (a > maxAbs) maxAbs = a;
  }
  avgAbs = sum / (float)ppsErrCnt;
}

/* ---------------- 网络临时授时（GPS 未定位前的兜底，只做一次） ---------------- */
static WiFiUDP seedUdp;
static bool seedUdpBegun = false, seedPending = false, sntpSeeded = false;
static uint32_t seedSentMs = 0, seedNextMs = 0;
static uint8_t seedIpIdx = 0;

static void pollSeedTime() {
  if (gps.timeValid || sntpSeeded) return;
  if (WiFi.status() != WL_CONNECTED) return;
  uint32_t now = millis();

  if (!seedPending && (int32_t)(now - seedNextMs) >= 0) {
    // 轮换固定 IP 直接发 NTP 请求：不做 DNS 解析，保证 loop 永不阻塞
    IPAddress ip = NTP_SEED_IPS[seedIpIdx];
    seedIpIdx = (uint8_t)((seedIpIdx + 1) % NTP_SEED_IP_N);
    if (!seedUdpBegun) {
      seedUdp.begin(2390);
      seedUdpBegun = true;
    }
    uint8_t pkt[48];
    memset(pkt, 0, sizeof(pkt));
    pkt[0] = 0x1B;  // LI=0 VN=3 Mode=3(client)
    seedUdp.beginPacket(ip, 123);
    seedUdp.write(pkt, sizeof(pkt));
    seedUdp.endPacket();
    seedPending = true;
    seedSentMs = now;
    seedNextMs = now + 5000;
  }

  if (seedPending) {
    int len = seedUdp.parsePacket();
    if (len >= 48) {
      uint8_t buf[48];
      int n = seedUdp.read(buf, sizeof(buf));
      if (n >= 48) {
        uint32_t sec = ((uint32_t)buf[40] << 24) | ((uint32_t)buf[41] << 16) | ((uint32_t)buf[42] << 8) | buf[43];
        uint32_t frac = ((uint32_t)buf[44] << 24) | ((uint32_t)buf[45] << 16) | ((uint32_t)buf[46] << 8) | buf[47];
        int64_t unixSec = (int64_t)sec - 2208988800LL;
        if (unixSec > 1577836800LL && unixSec < 4102444800LL) {
          int32_t usec = (int32_t)(((uint64_t)frac * 1000000ULL) >> 32);
          setSysEpoch(unixSec, usec);
          sntpSeeded = true;
          steerSrc = SRC_SNTP;
          Serial.println("[time] seeded from network NTP (temporary)");
        }
        seedPending = false;
      }
    } else if ((uint32_t)(now - seedSentMs) > 3000) {
      seedPending = false;
    }
  }
}

/* ---------------- NTP 服务器 (UDP 123) ---------------- */
static uint32_t ntpServed = 0;

/* NTP 授时记录环形缓冲：只保留最近 100 条，超过自动覆盖最旧一条 */
#define NTP_LOG_N 100
struct NtpLogRec {
  uint32_t seq;
  int64_t epochMs;
  uint32_t ip;
  uint16_t port;
  uint8_t stratum;
  uint8_t src;  // 0=PPS, 1=NMEA, 2=SNTP, 3=RTC
};
static NtpLogRec ntpLog[NTP_LOG_N];
static uint8_t ntpLogHead = 0, ntpLogCount = 0;

static const char *ntpSrcName(uint8_t s) {
  switch (s) {
    case 0: return "PPS";
    case 1: return "NMEA";
    case 2: return "SNTP";
    default: return "RTC";
  }
}

static void ntpLogAdd(uint32_t ip, uint16_t port, int64_t epochMs, uint8_t src) {
  NtpLogRec &r = ntpLog[ntpLogHead];
  r.seq = ntpServed;
  r.epochMs = epochMs;
  r.ip = ip;
  r.port = port;
  r.stratum = 1;
  r.src = src;
  ntpLogHead = (uint8_t)((ntpLogHead + 1) % NTP_LOG_N);
  if (ntpLogCount < NTP_LOG_N) ntpLogCount++;
}

static inline void put32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24);
  p[1] = (uint8_t)(v >> 16);
  p[2] = (uint8_t)(v >> 8);
  p[3] = (uint8_t)(v);
}

static inline void putTs(uint8_t *p, int64_t unixSec, int32_t usec) {
  int64_t s = unixSec + 2208988800LL;
  uint32_t frac = (uint32_t)(((uint64_t)(uint32_t)usec << 32) / 1000000ULL);
  put32(p, (uint32_t)s);
  put32(p + 4, frac);
}

static bool gpsTimeFresh() {
  return gps.timeValid && (uint32_t)(millis() - gps.lastNavMs) < 5000;
}

static void noteAccess();   // 定义见下方「低功耗」区：升频 + 关闭 Wi-Fi 休眠 + 重置空闲计时

static void pollNtpServer() {
  int len = ntpUdp.parsePacket();
  if (len <= 0) return;
  uint8_t req[48];
  int n = ntpUdp.read(req, sizeof(req));
  if (n < 48) return;
  if ((req[0] & 0x07) != 3) return;       // 只应答 client 模式
  if (!gpsTimeFresh()) return;             // 没有 GPS 授时不应答，避免给出错误时间
  noteAccess();                            // NTP 请求也算访问：CPU 升回 240 MHz、Wi-Fi 退出休眠、重新计时 30 秒

  struct timeval tv0;
  gettimeofday(&tv0, nullptr);
  uint32_t t0 = micros();

  uint8_t r[48];
  memset(r, 0, sizeof(r));
  uint8_t vn = req[0] & 0x38;
  if (!vn) vn = 0x20;
  r[0] = (uint8_t)(vn | 0x04);  // LI=0, 版本同请求, Mode=4(server)
  r[1] = 1;                      // stratum 1
  r[2] = req[2];                 // poll
  r[3] = 0xEC;                   // precision = -20
  put32(r + 4, 0);               // root delay
  put32(r + 8, 0x00000020);      // root dispersion ≈ 0.5 ms
  r[12] = 'G'; r[13] = 'P'; r[14] = 'S'; r[15] = ' ';  // reference id "GPS "
  putTs(r + 16, gps.epochSec, 0);                      // reference timestamp
  memcpy(r + 24, req + 40, 8);                         // originate = client transmit
  putTs(r + 32, (int64_t)tv0.tv_sec, (int32_t)tv0.tv_usec);

  struct timeval tv1;
  gettimeofday(&tv1, nullptr);
  uint32_t t1 = micros();
  int32_t txUsec = (int32_t)tv1.tv_usec + (int32_t)(t1 - t0);
  int64_t txSec = (int64_t)tv1.tv_sec;
  while (txUsec >= 1000000) { txUsec -= 1000000; txSec++; }
  putTs(r + 40, txSec, txUsec);

  IPAddress rip = ntpUdp.remoteIP();
  uint16_t rport = ntpUdp.remotePort();
  ntpUdp.beginPacket(rip, rport);
  ntpUdp.write(r, sizeof(r));
  ntpUdp.endPacket();
  ntpServed++;
  // 记录本次授时（用于网页记录表与 CSV 下载）
  uint32_t ip32 = ((uint32_t)rip[0] << 24) | ((uint32_t)rip[1] << 16) | ((uint32_t)rip[2] << 8) | (uint32_t)rip[3];
  uint8_t srcCode = 1;  // NMEA
  if (steerSrc == SRC_PPS && ppsCount > 0 && (uint32_t)(millis() - ppsLastEdgeMs) < 3000) srcCode = 0;
  else if (steerSrc == SRC_SNTP) srcCode = 2;
  int64_t txMs = txSec * 1000LL + txUsec / 1000;
  ntpLogAdd(ip32, rport, txMs, srcCode);
}

/* ---------------- Wi-Fi ---------------- */
static bool staWasConnected = false;
static uint32_t lastWifiAttempt = 0;
static bool wifiSleepOn = false;   // 当前 Wi-Fi Modem-sleep 是否开启（只在空闲省电状态开启）
static uint32_t wifiApplyAt = 0;          // 延迟应用 Wi-Fi 配置（先让 HTTP 响应发出去）
static bool wifiApplyRestartSta = false;

static inline bool wifiApActive() { return (WiFi.getMode() & WIFI_MODE_AP) != 0; }

static void wifiBeginSta() {
  lastWifiAttempt = millis();
  if (cfg.ssid.length() == 0) {
    WiFi.disconnect();
    return;
  }
  WiFi.disconnect();
  WiFi.begin(cfg.ssid.c_str(), cfg.pass.c_str());
  Serial.printf("[wifi] connecting to \"%s\"\n", cfg.ssid.c_str());
}

/* 应用 AP / Wi-Fi 省电设置：默认仅 STA（不开 AP）；cfg.apOn=true 或尚未配置 Wi-Fi 时才开热点。
 * 返回 true 表示模式切换后需要重新连接 STA。 */
static bool wifiApplyConfig() {
  bool restartSta = false;
  bool needAp = cfg.apOn || cfg.ssid.length() == 0;
  bool apUp = wifiApActive();
  if (needAp && !apUp) {
    if (WiFi.getMode() != WIFI_AP_STA) WiFi.mode(WIFI_AP_STA);
    WiFi.softAP(apName, AP_PASS);
    Serial.printf("[wifi] AP on \"%s\" pass \"%s\" ip=%s\n", apName, AP_PASS, WiFi.softAPIP().toString().c_str());
    restartSta = true;
  } else if (!needAp && apUp) {
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_STA);
    Serial.println("[wifi] AP off (STA only)");
    restartSta = true;
  }
  // Wi-Fi Modem-sleep 不常开：仅在空闲 30 秒后启用（见 pollCpuFreq），有访问立即关闭，
  // 避免 DTIM 休眠把网页/OTA 的 TCP 往返拖到秒级（表现为「网页打不开」）。
  wifiSleepOn = false;
  WiFi.setSleep(false);
  Serial.printf("[wifi] modem-sleep off (active; idle will apply wifiPs=%s)\n", cfg.wifiPs ? "on" : "off");
  return restartSta;
}

static void wifiScheduleApply(bool restartSta) {
  wifiApplyAt = millis() + 250;
  if (wifiApplyAt == 0) wifiApplyAt = 1;
  wifiApplyRestartSta = restartSta;
}

static void pollWifiApply() {
  if (!wifiApplyAt || (int32_t)(millis() - wifiApplyAt) < 0) return;
  wifiApplyAt = 0;
  bool restart = wifiApplyConfig() || wifiApplyRestartSta;
  wifiApplyRestartSta = false;
  if (restart) wifiBeginSta();
}

static void pollWifi() {
  if (cfg.ssid.length() == 0) return;
  if (WiFi.status() == WL_CONNECTED) {
    if (!staWasConnected) {
      staWasConnected = true;
      Serial.printf("[wifi] connected ip=%s rssi=%d\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());
    }
  } else {
    if (staWasConnected) {
      staWasConnected = false;
      Serial.println("[wifi] connection lost");
    }
    if ((uint32_t)(millis() - lastWifiAttempt) > 15000) wifiBeginSta();
  }
}

/* ---------------- 低功耗：AP 关闭时 Wi-Fi 空闲休眠（不再自动降 CPU 主频） ---------------- */
/* 说明：本工程使用 Arduino-ESP32 3.x（ESP-IDF 5.x）核心。实测在 Wi-Fi STA 连接期间调用
 * setCpuFrequencyMhz(80) 后，Wi-Fi TCP 吞吐会骤降（/api/status 0.2 s → 14~18 s，网页等同打不开，
 * 且升回 240 MHz 也无法恢复，需重启），因此取消自动降频，CPU 固定 240 MHz。
 * 省电策略改为：热点 AP 默认关闭 + 空闲 30 秒后仅开启 Wi-Fi Modem-sleep；任何访问（HTTP / OTA / NTP）
 * 立即退出 Modem-sleep 并重新计时 30 秒，30 秒无访问再进入休眠。 */
static const uint32_t CPU_IDLE_DOWN_MS = 30000;
static uint32_t lastAccessMs = 0;
static bool idleLowPower = false;   // true = 空闲省电状态（Wi-Fi Modem-sleep 已开启）

/* 活跃时关闭、空闲时按 cfg.wifiPs 开启 Wi-Fi Modem-sleep；避免空闲休眠拖慢正在进行的网页/OTA 传输 */
static void wifiSleepSet(bool on) {
  on = on && cfg.wifiPs;
  if (on == wifiSleepOn) return;
  WiFi.setSleep(on);
  wifiSleepOn = on;
  Serial.printf("[wifi] modem-sleep %s\n", on ? "ON (idle)" : "OFF (active)");
}

/* 任意网页/API/OTA/NTP 访问：重置空闲计时并退出 Wi-Fi 休眠 */
static void noteAccess() {
  lastAccessMs = millis();
  wifiSleepSet(false);
  if (idleLowPower) {
    idleLowPower = false;
    Serial.println("[power] 有访问，已退出空闲省电（Wi-Fi 唤醒）");
  }
}

static void pollCpuFreq() {
  if (idleLowPower) return;
  if ((uint32_t)(millis() - lastAccessMs) < CPU_IDLE_DOWN_MS) return;
  idleLowPower = true;
  Serial.printf("[power] %lu 秒无访问，进入空闲省电（CPU %lu MHz，Modem-sleep %s）\n",
                (unsigned long)(CPU_IDLE_DOWN_MS / 1000), (unsigned long)ESP.getCpuFreqMHz(),
                cfg.wifiPs ? "开" : "关（设置已关闭）");
  wifiSleepSet(true);   // 空闲后才打开 Modem-sleep（30 秒无网页/API/NTP/OTA 访问）
}

/* BOOT 键（GPIO0）长按 3 秒：强制打开配置热点（AP 已关闭且 STA 失联时的兜底入口） */
static void pollBootButton() {
  static uint32_t pressedAt = 0;
  static bool fired = false;
  if (digitalRead(BOOT_BTN_PIN) != LOW) {
    pressedAt = 0;
    fired = false;
    return;
  }
  if (!pressedAt) {
    pressedAt = millis();
    if (!pressedAt) pressedAt = 1;
    return;
  }
  if (!fired && (uint32_t)(millis() - pressedAt) >= 3000) {
    fired = true;
    if (!cfg.apOn || !wifiApActive()) {
      cfg.apOn = true;
      saveConfig();
      wifiScheduleApply(false);
      Serial.println("[wifi] BOOT held 3s -> AP on");
    }
  }
}

/* ---------------- JSON 小工具 ---------------- */
static String jsonEsc(const String &in) {
  String o;
  o.reserve(in.length() + 8);
  for (size_t i = 0; i < in.length(); i++) {
    char c = in[i];
    if (c == '"' || c == '\\') {
      o += '\\';
      o += c;
    } else if (c == '\n') {
      o += "\\n";
    } else if (c == '\r') {
      o += "\\r";
    } else if ((uint8_t)c < 0x20) {
      char b[8];
      snprintf(b, sizeof(b), "\\u%04x", (unsigned char)c);
      o += b;
    } else {
      o += c;
    }
  }
  return o;
}

static void sendJson(int code, const String &body) {
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.sendHeader("Access-Control-Allow-Headers", "*");
  server.sendHeader("Cache-Control", "no-store");
  server.send(code, "application/json; charset=utf-8", body);
}

static const char *srcStr() {
  uint32_t up = millis();
  if (gps.timeValid && (uint32_t)(up - gps.lastNavMs) < 5000) {
    if (steerSrc == SRC_PPS && ppsCount > 0 && (uint32_t)(up - ppsLastEdgeMs) < 3000) return "PPS";
    return "NMEA";
  }
  if (timeKnown()) {
    if (steerSrc == SRC_SNTP) return "SNTP";
    return "RTC";
  }
  return "none";
}

/* ---------------- Web 处理 ---------------- */
static void sendPage(PGM_P page) {
  server.sendHeader("Cache-Control", "no-cache");
  server.send_P(200, "text/html; charset=utf-8", page);
}
static void handleRoot() { sendPage(INDEX_HTML); }
static void handlePositionPage() { sendPage(POSITION_HTML); }
static void handleSatsPage() { sendPage(SATS_HTML); }
static void handleNtpPage() { sendPage(NTP_HTML); }
static void handleMapPage() { sendPage(MAP_HTML); }
static void handleSettingsPage() { sendPage(SETTINGS_HTML); }
static void handleDebugPage() { sendPage(DEBUG_HTML); }
static void sendWebAsset(const char *ct, const char *const *parts, uint8_t count) {
  server.sendHeader("Cache-Control", "no-cache");
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, ct, "");
  for (uint8_t i = 0; i < count; i++) server.sendContent_P(parts[i]);
  server.sendContent("");
}
static void handleStyleCss() { sendWebAsset("text/css; charset=utf-8", STYLE_CSS_PARTS, STYLE_CSS_N); }
static void handleAppJs() { sendWebAsset("application/javascript; charset=utf-8", APP_JS_PARTS, APP_JS_N); }

/* 注册 HTTP 路由：任何访问都先 noteAccess()（拉高 CPU 主频并重置空闲计时） */
static void addRoute(const char *uri, HTTPMethod method, WebServer::THandlerFunction fn) {
  server.on(uri, method, [fn]() {
    noteAccess();
    fn();
  });
}

static void handleStatus() {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  int64_t nowMs = (int64_t)tv.tv_sec * 1000LL + (int64_t)tv.tv_usec / 1000;
  uint32_t up = millis();
  bool posFresh = gps.posValid && (uint32_t)(up - gps.lastPosMs) < 5000;

  String s;
  s.reserve(4800);
  char b[384];

  snprintf(b, sizeof(b), "{\"known\":%s,\"now\":%lld,\"tz\":%d,\"coordFmt\":\"%s\",\"src\":\"%s\",\"gpsAge\":%ld",
           timeKnown() ? "true" : "false", (long long)nowMs, (int)cfg.tzMin,
           (cfg.coordFmt == 1) ? "dms" : "dd", srcStr(),
           gps.timeValid ? (long)(uint32_t)(up - gps.lastNavMs) : -1L);
  s += b;

  uint32_t syncRate = gpsHitWin ? (uint32_t)((gpsHitCount * 100UL + gpsHitWin / 2) / gpsHitWin) : 0;
  snprintf(b, sizeof(b), ",\"gpsSec\":%lld,\"gpsMs\":%d,\"gpsSyncs\":%lu,\"gpsSyncHits\":%lu,\"gpsSyncWin\":%lu,\"gpsSyncRate\":%u",
           (long long)gps.epochSec, gps.msFrac, (unsigned long)gps.timeSyncs,
           (unsigned long)gpsHitCount, (unsigned long)gpsHitWin, (unsigned)syncRate);
  s += b;

  float avgAbsMs = 0.0f, maxAbsMs = 0.0f;
  ppsErrStats(avgAbsMs, maxAbsMs);
  bool ppsActive = ppsCount > 0 && (uint32_t)(up - ppsLastEdgeMs) < 2500;
  uint32_t lockAgeSec = (ppsSynced && ppsLockStartMs) ? (uint32_t)((up - ppsLockStartMs) / 1000) : 0;
  snprintf(b, sizeof(b),
           ",\"pps\":{\"active\":%s,\"cnt\":%lu,\"synced\":%s,\"errMs\":%.3f,\"lockCnt\":%lu,"
           "\"lockAgeSec\":%lu,\"lost\":%lu,\"relock\":%lu,\"avgAbsMs\":%.3f,\"maxAbsMs\":%.3f,\"ageMs\":%ld}",
           ppsActive ? "true" : "false", (unsigned long)ppsCount, ppsSynced ? "true" : "false",
           (double)ppsLastErrMs, (unsigned long)ppsLockCount,
           (unsigned long)lockAgeSec, (unsigned long)ppsLostCount, (unsigned long)ppsRelockCount,
           (double)avgAbsMs, (double)maxAbsMs,
           ppsCount ? (long)(uint32_t)(up - ppsLastEdgeMs) : -1L);
  s += b;

  snprintf(b, sizeof(b),
           ",\"gps\":{\"fix\":%u,\"lat\":%.7f,\"lon\":%.7f,\"alt\":%.1f,\"sats\":%u,\"hdop\":%.2f,\"speed\":%.2f,\"course\":%.1f}",
           (unsigned)(posFresh ? gps.fix : 0), posFresh ? gps.lat : 0.0, posFresh ? gps.lon : 0.0,
           posFresh ? (double)gps.alt : 0.0, (unsigned)(posFresh ? gps.satsUsed : 0),
           posFresh ? (double)gps.hdop : 99.9, posFresh ? (double)gps.speedKmh : 0.0,
           posFresh ? (double)gps.course : 0.0);
  s += b;

  bool sta = (WiFi.status() == WL_CONNECTED);
  s += ",\"wifi\":{\"sta\":";
  s += sta ? "true" : "false";
  s += ",\"ip\":\"";
  s += sta ? WiFi.localIP().toString() : String("");
  s += "\",\"ssid\":\"";
  s += jsonEsc(sta ? WiFi.SSID() : String(""));
  s += "\",\"rssi\":";
  s += sta ? WiFi.RSSI() : 0;
  s += ",\"mac\":\"";
  s += WiFi.macAddress();
  s += "\",\"ap\":\"";
  s += String(apName);
  s += "\",\"apIp\":\"";
  s += WiFi.softAPIP().toString();
  s += "\",\"apClients\":";
  s += WiFi.softAPgetStationNum();
  s += ",\"apOn\":";
  s += wifiApActive() ? "true" : "false";
  s += ",\"wifiPs\":";
  s += cfg.wifiPs ? "true" : "false";
  s += "}";

  snprintf(b, sizeof(b), ",\"sys\":{\"up\":%lu,\"heap\":%lu,\"baud\":%lu,\"nmea\":%lu,\"bad\":%lu,\"satsView\":%u,\"oled\":%s,\"oledOn\":%s,\"cpuMHz\":%u,\"ledOn\":%s,\"ver\":\"%s\"}",
           (unsigned long)(uint32_t)(up / 1000), (unsigned long)ESP.getFreeHeap(), (unsigned long)curBaud,
           (unsigned long)nmeaOk, (unsigned long)nmeaBad, (unsigned)activeSatCount(up),
           oledReady ? "true" : "false", cfg.oledOn ? "true" : "false",
           (unsigned)ESP.getCpuFreqMHz(), cfg.ledOn ? "true" : "false", FW_VER);
  s += b;

  snprintf(b, sizeof(b), ",\"track\":{\"n\":%d,\"dist\":%.1f,\"max\":%.1f}", trackCount, trackDist, (double)trackMaxKmh);
  s += b;

  snprintf(b, sizeof(b), ",\"ntp\":{\"served\":%lu,\"stratum\":%d}", (unsigned long)ntpServed, gpsTimeFresh() ? 1 : 0);
  s += b;

  s += ",\"sats\":[";
  bool first = true;
  for (int i = 0; i < SAT_MAX; i++) {
    SatInfo &st = sats[i];
    if (!st.present || (uint32_t)(up - st.lastMs) > 12000) continue;
    snprintf(b, sizeof(b), "%s[%u,%u,%u,%d,%u]", first ? "" : ",", (unsigned)st.sys, (unsigned)st.prn,
             (unsigned)st.elev, (int)st.az, (unsigned)st.snr);
    s += b;
    first = false;
  }
  s += "]}";

  sendJson(200, s);
}

static void handleTrackJson() {
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "application/json", "");
  char b[80];
  String chunk;
  chunk.reserve(1100);
  snprintf(b, sizeof(b), "{\"n\":%d,\"pts\":[", trackCount);
  chunk += b;
  for (int i = 0; i < trackCount; i++) {
    const TrackPt &p = track[(trackHead + i) % TRACK_MAX];
    snprintf(b, sizeof(b), "%s[%.7f,%.7f]", i ? "," : "", p.latE7 / 1e7, p.lonE7 / 1e7);
    chunk += b;
    if (chunk.length() > 900) {
      server.sendContent(chunk);
      chunk = "";
    }
  }
  chunk += "]}";
  server.sendContent(chunk);
  server.sendContent("");
}

static void handleTrackGpx() {
  server.sendHeader("Content-Disposition", "attachment; filename=\"gps-track.gpx\"");
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "application/gpx+xml; charset=utf-8", "");
  server.sendContent_P("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<gpx version=\"1.1\" creator=\"ESP32-NEO-M8N\" xmlns=\"http://www.topografix.com/GPX/1/1\">\n<trk><name>GPS Track</name><trkseg>\n");
  char b[160];
  String chunk;
  chunk.reserve(900);
  for (int i = 0; i < trackCount; i++) {
    const TrackPt &p = track[(trackHead + i) % TRACK_MAX];
    time_t ts = (time_t)p.sec;
    struct tm tmv;
    gmtime_r(&ts, &tmv);
    snprintf(b, sizeof(b), "<trkpt lat=\"%.7f\" lon=\"%.7f\"><time>%04d-%02d-%02dT%02d:%02d:%02dZ</time></trkpt>\n",
             p.latE7 / 1e7, p.lonE7 / 1e7, tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    chunk += b;
    if (chunk.length() > 700) {
      server.sendContent(chunk);
      chunk = "";
    }
  }
  chunk += "</trkseg></trk>\n</gpx>\n";
  server.sendContent(chunk);
  server.sendContent("");
}

static void handleTrackCsv() {
  server.sendHeader("Content-Disposition", "attachment; filename=\"gps-track.csv\"");
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "text/csv; charset=utf-8", "");
  server.sendContent_P("time_utc,lat,lon\n");
  char b[96];
  String chunk;
  chunk.reserve(900);
  for (int i = 0; i < trackCount; i++) {
    const TrackPt &p = track[(trackHead + i) % TRACK_MAX];
    time_t ts = (time_t)p.sec;
    struct tm tmv;
    gmtime_r(&ts, &tmv);
    snprintf(b, sizeof(b), "%04d-%02d-%02dT%02d:%02d:%02dZ,%.7f,%.7f\n", tmv.tm_year + 1900, tmv.tm_mon + 1,
             tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec, p.latE7 / 1e7, p.lonE7 / 1e7);
    chunk += b;
    if (chunk.length() > 700) {
      server.sendContent(chunk);
      chunk = "";
    }
  }
  server.sendContent(chunk);
  server.sendContent("");
}

static void handleNmea() {
  String s;
  s.reserve(rawCnt * 100 + 8);
  int start = (rawIdx - rawCnt + RAW_N) % RAW_N;
  for (int i = 0; i < rawCnt; i++) {
    s += rawRing[(start + i) % RAW_N];
    s += "\n";
  }
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/plain; charset=utf-8", s);
}

/* ---------------- NTP 授时记录（网页表格 / CSV 下载） ---------------- */
static void fmtUtcLocal(int64_t epochMs, char *utc, size_t uN, char *loc, size_t lN) {
  time_t sec = (time_t)(epochMs / 1000);
  int ms = (int)(epochMs % 1000);
  if (ms < 0) { ms += 1000; sec--; }
  struct tm tmv;
  gmtime_r(&sec, &tmv);
  snprintf(utc, uN, "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ",
           tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
           tmv.tm_hour, tmv.tm_min, tmv.tm_sec, ms);
  time_t lsec = (time_t)((int64_t)sec + (int64_t)cfg.tzMin * 60);
  struct tm ltm;
  gmtime_r(&lsec, &ltm);
  snprintf(loc, lN, "%04d-%02d-%02d %02d:%02d:%02d",
           ltm.tm_year + 1900, ltm.tm_mon + 1, ltm.tm_mday,
           ltm.tm_hour, ltm.tm_min, ltm.tm_sec);
}

static void handleNtpLogJson() {
  String s;
  s.reserve((size_t)ntpLogCount * 110 + 64);
  char b[224], utc[32], loc[24];
  snprintf(b, sizeof(b), "{\"count\":%u,\"max\":%u,\"records\":[", (unsigned)ntpLogCount, (unsigned)NTP_LOG_N);
  s += b;
  int start = (ntpLogHead + NTP_LOG_N - ntpLogCount) % NTP_LOG_N;
  for (int i = (int)ntpLogCount - 1, first = 1; i >= 0; i--) {
    const NtpLogRec &r = ntpLog[(start + i) % NTP_LOG_N];
    fmtUtcLocal(r.epochMs, utc, sizeof(utc), loc, sizeof(loc));
    snprintf(b, sizeof(b),
             "%s{\"seq\":%lu,\"ts\":%lld,\"utc\":\"%s\",\"local\":\"%s\",\"ip\":\"%u.%u.%u.%u\","
             "\"port\":%u,\"stratum\":%u,\"src\":\"%s\"}",
             first ? "" : ",", (unsigned long)r.seq, (long long)r.epochMs, utc, loc,
             (unsigned)((r.ip >> 24) & 0xFF), (unsigned)((r.ip >> 16) & 0xFF),
             (unsigned)((r.ip >> 8) & 0xFF), (unsigned)(r.ip & 0xFF),
             (unsigned)r.port, (unsigned)r.stratum, ntpSrcName(r.src));
    s += b;
    first = 0;
  }
  s += "]}";
  sendJson(200, s);
}

static void handleNtpLogCsv() {
  String s;
  s.reserve((size_t)ntpLogCount * 96 + 160);
  s += "\xEF\xBB\xBF";  // UTF-8 BOM，Excel 直接打开中文表头
  s += "序号,UTC时间,本地时间,客户端IP,客户端端口,层级,授时源\r\n";
  int start = (ntpLogHead + NTP_LOG_N - ntpLogCount) % NTP_LOG_N;
  char b[160], utc[32], loc[24];
  for (int i = 0; i < (int)ntpLogCount; i++) {
    const NtpLogRec &r = ntpLog[(start + i) % NTP_LOG_N];
    fmtUtcLocal(r.epochMs, utc, sizeof(utc), loc, sizeof(loc));
    snprintf(b, sizeof(b), "%lu,%s,%s,%u.%u.%u.%u,%u,%u,%s\r\n",
             (unsigned long)r.seq, utc, loc,
             (unsigned)((r.ip >> 24) & 0xFF), (unsigned)((r.ip >> 16) & 0xFF),
             (unsigned)((r.ip >> 8) & 0xFF), (unsigned)(r.ip & 0xFF),
             (unsigned)r.port, (unsigned)r.stratum, ntpSrcName(r.src));
    s += b;
  }
  server.sendHeader("Content-Disposition", "attachment; filename=\"ntp_log.csv\"");
  server.sendHeader("Cache-Control", "no-store");
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.send(200, "text/csv; charset=utf-8", s);
}

static void handleConfigGet() {
  String s;
  s.reserve(256);
  char b[128];
  snprintf(b, sizeof(b), "{\"ssid\":\"%s\",\"hasPass\":%s,\"baud\":%lu,\"tz\":%d,\"autoBaud\":%s,",
           jsonEsc(cfg.ssid).c_str(), cfg.pass.length() ? "true" : "false", (unsigned long)cfg.baud,
           (int)cfg.tzMin, cfg.autoBaud ? "true" : "false");
  s += b;
  s += "\"ap\":\"";
  s += apName;
  s += "\",\"apPass\":\"";
  s += AP_PASS;
  s += "\",\"mdns\":\"";
  s += MDNS_NAME;
  s += ".local\",\"oled\":\"";
  s += (cfg.oledType == 1) ? "sh1106" : "ssd1306";
  s += "\",\"oledOn\":";
  s += cfg.oledOn ? "true" : "false";
  s += ",\"ledOn\":";
  s += cfg.ledOn ? "true" : "false";
  s += ",\"apOn\":";
  s += cfg.apOn ? "true" : "false";
  s += ",\"apRunning\":";
  s += wifiApActive() ? "true" : "false";
  s += ",\"wifiPs\":";
  s += cfg.wifiPs ? "true" : "false";
  s += ",\"coordFmt\":\"";
  s += (cfg.coordFmt == 1) ? "dms" : "dd";
  s += "\"}";
  sendJson(200, s);
}

static void handleConfigPost() {
  String ssid = server.hasArg("ssid") ? server.arg("ssid") : cfg.ssid;
  String pass = server.hasArg("pass") ? server.arg("pass") : "";
  int baud = server.hasArg("baud") ? server.arg("baud").toInt() : (int)cfg.baud;
  int tz = server.hasArg("tz") ? server.arg("tz").toInt() : (int)cfg.tzMin;
  bool autoBaud = server.hasArg("autoBaud") ? (server.arg("autoBaud") == "1") : cfg.autoBaud;

  ssid.trim();
  if (baud < 1200 || baud > 921600) baud = (int)cfg.baud;
  if (tz < -720 || tz > 840) tz = cfg.tzMin;

  bool wifiChanged = (ssid != cfg.ssid) || (pass.length() > 0 && pass != cfg.pass);
  bool baudChanged = (baud != (int)curBaud) || (baud != (int)cfg.baud);
  bool autoChanged = (autoBaud != cfg.autoBaud);
  uint8_t newOled = cfg.oledType;
  if (server.hasArg("oled")) newOled = (server.arg("oled") == "sh1106") ? 1 : 0;
  bool newOledOn = cfg.oledOn;
  if (server.hasArg("oledOn")) {
    String v = server.arg("oledOn");
    newOledOn = !(v == "0" || v == "off" || v == "false");
  }
  uint8_t newCoordFmt = cfg.coordFmt;
  if (server.hasArg("coordFmt")) {
    String v = server.arg("coordFmt");
    newCoordFmt = (v == "dms" || v == "1") ? 1 : 0;
  }
  bool newLedOn = cfg.ledOn;
  if (server.hasArg("ledOn")) {
    String v = server.arg("ledOn");
    newLedOn = !(v == "0" || v == "off" || v == "false");
  }
  bool newApOn = cfg.apOn;
  if (server.hasArg("apOn")) {
    String v = server.arg("apOn");
    newApOn = !(v == "0" || v == "off" || v == "false");
  }
  bool newWifiPs = cfg.wifiPs;
  if (server.hasArg("wifiPs")) {
    String v = server.arg("wifiPs");
    newWifiPs = !(v == "0" || v == "off" || v == "false");
  }
  bool oledChanged = (newOled != cfg.oledType) || (newOledOn != cfg.oledOn);
  bool apChanged = (newApOn != cfg.apOn);
  bool psChanged = (newWifiPs != cfg.wifiPs);

  cfg.ssid = ssid;
  if (pass.length() > 0) cfg.pass = pass;
  if (ssid.length() == 0) cfg.pass = "";
  cfg.tzMin = (int16_t)tz;
  cfg.autoBaud = autoBaud;
  cfg.oledType = newOled;
  cfg.oledOn = newOledOn;
  cfg.ledOn = newLedOn;
  cfg.apOn = newApOn;
  cfg.wifiPs = newWifiPs;
  cfg.coordFmt = newCoordFmt;
  saveConfig();
  if (oledChanged) oledSendInit();  // 仅在屏幕驱动/开关变化时重新初始化屏幕

  if (baudChanged) {
    cfg.baud = (uint32_t)baud;
    saveConfig();
    startGpsSerial((uint32_t)baud, true);
  } else if (autoChanged) {
    lastLineOkMs = millis();
  }
  bool netChanged = wifiChanged || apChanged || psChanged;
  if (netChanged) wifiScheduleApply(wifiChanged || apChanged);  // 等响应发完再切换 Wi-Fi 模式

  String resp = "{\"ok\":true,\"msg\":\"";
  resp += netChanged ? "已保存，Wi-Fi 设置正在应用（热点/STA 可能短暂重连）" : "已保存并应用";
  resp += "\"}";
  sendJson(200, resp);
}

/* GET /api/oled?type=sh1106|ssd1306&on=1|0  切换屏幕驱动 / 开关显示（无需重启） */
static void handleOledSwitch() {
  bool dirty = false, typeChanged = false, onChanged = false;
  if (server.hasArg("type")) {
    uint8_t t = (server.arg("type") == "sh1106") ? 1 : 0;
    if (t != cfg.oledType) { cfg.oledType = t; dirty = true; typeChanged = true; }
  }
  if (server.hasArg("on")) {
    String v = server.arg("on");
    bool on = !(v == "0" || v == "off" || v == "false");
    if (on != cfg.oledOn) { cfg.oledOn = on; dirty = true; onChanged = true; }
  }
  if (dirty) {
    saveConfig();
    if (typeChanged) oledSendInit();        // 内部按 cfg.oledOn 决定是否清屏刷新/熄屏
    else if (onChanged) oledSetPower(cfg.oledOn);
  }
  String s = "{\"ok\":true,\"oled\":\"";
  s += (cfg.oledType == 1) ? "sh1106" : "ssd1306";
  s += "\",\"on\":";
  s += cfg.oledOn ? "true" : "false";
  s += ",\"ready\":";
  s += oledReady ? "true" : "false";
  s += "}";
  sendJson(200, s);
}

/* GET /api/coord?fmt=dd|dms  切换坐标显示格式（十进制度 / 度分秒） */
static void handleCoordSwitch() {
  if (server.hasArg("fmt")) {
    String v = server.arg("fmt");
    cfg.coordFmt = (v == "dms" || v == "1") ? 1 : 0;
    saveConfig();
  }
  String s = "{\"ok\":true,\"coordFmt\":\"";
  s += (cfg.coordFmt == 1) ? "dms" : "dd";
  s += "\"}";
  sendJson(200, s);
}

static void handleScan() {
  WiFi.scanDelete();
  int n = WiFi.scanNetworks(false, true);
  String out;
  out.reserve(1200);
  out += "[";
  bool first = true;
  int limit = (n > 24) ? 24 : n;
  for (int i = 0; i < limit; i++) {
    String ssid = WiFi.SSID(i);
    if (ssid.length() == 0) continue;
    bool dup = false;
    for (int j = 0; j < i; j++)
      if (WiFi.SSID(j) == ssid && WiFi.RSSI(j) >= WiFi.RSSI(i)) dup = true;
    if (dup) continue;
    char b[128];
    snprintf(b, sizeof(b), "%s{\"ssid\":\"%s\",\"rssi\":%d,\"enc\":%d}", first ? "" : ",", jsonEsc(ssid).c_str(),
             (int)WiFi.RSSI(i), (int)WiFi.encryptionType(i));
    out += b;
    first = false;
  }
  out += "]";
  WiFi.scanDelete();
  sendJson(200, out);
}

static void handleAction() {
  String cmd = server.hasArg("cmd") ? server.arg("cmd") : "";
  if (cmd == "reset_track") {
    resetTrack();
    sendJson(200, "{\"ok\":true,\"msg\":\"轨迹已清除\"}");
  } else if (cmd == "clear_wifi") {
    cfg.ssid = "";
    cfg.pass = "";
    cfg.apOn = true;              // 清除后强制打开热点，便于重新配网
    saveConfig();
    wifiScheduleApply(true);      // 等响应发完再切换到 AP 模式
    Serial.println("[wifi] config cleared, AP will be enabled");
    sendJson(200, "{\"ok\":true,\"msg\":\"WiFi 配置已清除，热点已开启（192.168.4.1）\"}");
  } else if (cmd == "reboot") {
    sendJson(200, "{\"ok\":true,\"msg\":\"设备重启中\"}");
    delay(250);
    ESP.restart();
  } else {
    sendJson(400, "{\"ok\":false,\"msg\":\"未知命令\"}");
  }
}

/* ---------------- 附加开放 API（室内 Wi-Fi 取数 / 调试） ---------------- */
static const char API_INDEX_JSON[] PROGMEM =
    "{\"name\":\"ESP32 GPS Time & Position Server\",\"base\":\"/api\",\"cors\":true,"
    "\"timezone\":\"all times in UTC unless noted; local = UTC + tz(minutes)\","
    "\"endpoints\":["
    "{\"method\":\"GET\",\"path\":\"/api/status\",\"desc\":\"full status: time, gps, pps, wifi, sats, track, ntp, sys\"},"
    "{\"method\":\"GET\",\"path\":\"/api/time\",\"params\":{\"fmt\":\"json(default) | unix\"},\"desc\":\"current GPS-synced time; unix returns plain text seconds.milliseconds\"},"
    "{\"method\":\"GET\",\"path\":\"/api/position\",\"desc\":\"lat, lon, alt, speedKmh, course, fix, fixText, sats, hdop, localTime\"},"
    "{\"method\":\"GET\",\"path\":\"/api/sats\",\"desc\":\"satellites in view: sys, prn, elev, az, snr\"},"
    "{\"method\":\"GET\",\"path\":\"/api/track\",\"desc\":\"track points [[lat,lon],...]\"},"
    "{\"method\":\"GET\",\"path\":\"/api/track.gpx\",\"desc\":\"track download as GPX 1.1\"},"
    "{\"method\":\"GET\",\"path\":\"/api/track.csv\",\"desc\":\"track download as CSV: time_utc,lat,lon\"},"
    "{\"method\":\"GET\",\"path\":\"/api/nmea\",\"desc\":\"last 24 raw NMEA sentences (text/plain)\"},"
    "{\"method\":\"GET\",\"path\":\"/api/debug\",\"desc\":\"diagnostics: heap, reset reason, wifi, gps uart counters, pps\"},"
    "{\"method\":\"GET\",\"path\":\"/api/config\",\"desc\":\"read config (ssid, hasPass, baud, tz, autoBaud, ap, mdns)\"},"
    "{\"method\":\"POST\",\"path\":\"/api/config\",\"body\":\"application/x-www-form-urlencoded: ssid, pass(optional), baud, tz, autoBaud=1|0\",\"desc\":\"save config; wifi reconnects if ssid/pass changed\"},"
    "{\"method\":\"GET\",\"path\":\"/api/scan\",\"desc\":\"Wi-Fi scan result [{ssid,rssi,enc}]\"},"
    "{\"method\":\"GET\",\"path\":\"/api/gps_psm\",\"desc\":\"push GPS-only + 1Hz Power Save config to NEO-M8N via UART2 (per-message ACK checked, saved to module flash)\"},"
    "{\"method\":\"GET\",\"path\":\"/api/gps_restore\",\"desc\":\"restore NEO-M8N default config: multi-GNSS GPS+GLONASS+SBAS+QZSS, 1Hz, continuous full power (per-message ACK checked, saved to module flash)\"},"
    "{\"method\":\"POST\",\"path\":\"/api/action\",\"body\":\"application/x-www-form-urlencoded: cmd=reset_track|reboot|clear_wifi\"},"
    "{\"method\":\"POST\",\"path\":\"/api/ota\",\"params\":{\"key\":\"OTA password (default gpsota)\"},\"body\":\"multipart/form-data file field 'firmware' (.bin)\",\"desc\":\"firmware update over Wi-Fi\"}"
    "]}";

static const char *fixName(uint8_t f) {
  static const char *names[] = {"none", "gps", "dgps", "pps", "rtk_fixed", "rtk_float", "estimated", "manual", "simulated"};
  return (f <= 8) ? names[f] : "unknown";
}

static const char *sysName(uint8_t s) {
  switch (s) {
    case 1: return "GPS";
    case 2: return "GLO";
    case 3: return "GAL";
    case 4: return "BDS";
    case 5: return "QZSS";
    case 6: return "GNSS";
    default: return "UNK";
  }
}

static void handleApiIndex() {
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "application/json; charset=utf-8", API_INDEX_JSON);
}

static void handleApiTime() {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  int64_t nowMs = (int64_t)tv.tv_sec * 1000LL + (int64_t)tv.tv_usec / 1000;
  String fmt = server.hasArg("fmt") ? server.arg("fmt") : "";
  if (fmt == "unix" || fmt == "plain" || fmt == "text") {
    char b[40];
    snprintf(b, sizeof(b), "%lld.%03ld\n", (long long)tv.tv_sec, (long)(tv.tv_usec / 1000));
    server.sendHeader("Access-Control-Allow-Origin", "*");
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "text/plain; charset=utf-8", b);
    return;
  }

  time_t us = (time_t)tv.tv_sec;
  struct tm tmu;
  gmtime_r(&us, &tmu);
  char iso[32];
  strftime(iso, sizeof(iso), "%Y-%m-%dT%H:%M:%SZ", &tmu);

  int64_t localMs = nowMs + (int64_t)cfg.tzMin * 60000LL;
  time_t ls = (time_t)(localMs / 1000);
  struct tm tml;
  gmtime_r(&ls, &tml);
  char loc[32];
  strftime(loc, sizeof(loc), "%Y-%m-%dT%H:%M:%S", &tml);

  uint32_t up = millis();
  bool ppsActive = ppsCount > 0 && (uint32_t)(up - ppsLastEdgeMs) < 2500;
  char b[420];
  snprintf(b, sizeof(b),
           "{\"unix\":%lld,\"unixMs\":%lld,\"iso\":\"%s\",\"local\":\"%s\",\"tz\":%d,\"valid\":%s,\"src\":\"%s\","
           "\"gpsAge\":%ld,\"pps\":{\"active\":%s,\"synced\":%s,\"errMs\":%.3f},\"gpsSec\":%lld}",
           (long long)tv.tv_sec, (long long)nowMs, iso, loc, (int)cfg.tzMin, timeKnown() ? "true" : "false", srcStr(),
           gps.timeValid ? (long)(uint32_t)(up - gps.lastNavMs) : -1L, ppsActive ? "true" : "false",
           ppsSynced ? "true" : "false", (double)ppsLastErrMs, (long long)gps.epochSec);
  sendJson(200, String(b));
}

static void handleApiPosition() {
  uint32_t up = millis();
  bool fresh = gps.posValid && (uint32_t)(up - gps.lastPosMs) < 5000;
  int64_t localMs = sysEpochUs() / 1000 + (int64_t)cfg.tzMin * 60000LL;
  time_t ls = (time_t)(localMs / 1000);
  struct tm tml;
  gmtime_r(&ls, &tml);
  char loc[32] = "";
  strftime(loc, sizeof(loc), "%Y-%m-%d %H:%M:%S", &tml);

  char b[480];
  snprintf(b, sizeof(b),
           "{\"valid\":%s,\"fix\":%u,\"fixText\":\"%s\",\"lat\":%.7f,\"lon\":%.7f,\"alt\":%.2f,\"speedKmh\":%.2f,"
           "\"course\":%.1f,\"sats\":%u,\"hdop\":%.2f,\"ageMs\":%ld,\"localTime\":\"%s\",\"tz\":%d}",
           fresh ? "true" : "false", (unsigned)(fresh ? gps.fix : 0), fresh ? fixName(gps.fix) : "none",
           fresh ? gps.lat : 0.0, fresh ? gps.lon : 0.0, fresh ? (double)gps.alt : 0.0,
           fresh ? (double)gps.speedKmh : 0.0, fresh ? (double)gps.course : 0.0,
           (unsigned)(fresh ? gps.satsUsed : 0), fresh ? (double)gps.hdop : 99.9,
           gps.posValid ? (long)(uint32_t)(up - gps.lastPosMs) : -1L, loc, (int)cfg.tzMin);
  sendJson(200, String(b));
}

static void handleApiSats() {
  uint32_t up = millis();
  String s;
  s.reserve(1800);
  char b[160];
  snprintf(b, sizeof(b), "{\"inView\":%u,\"used\":%u,\"sats\":[", (unsigned)activeSatCount(up),
           (unsigned)(gps.posValid ? gps.satsUsed : 0));
  s += b;
  bool first = true;
  for (int i = 0; i < SAT_MAX; i++) {
    SatInfo &st = sats[i];
    if (!st.present || (uint32_t)(up - st.lastMs) > 12000) continue;
    snprintf(b, sizeof(b), "%s{\"sys\":\"%s\",\"prn\":%u,\"elev\":%u,\"az\":%d,\"snr\":%u}", first ? "" : ",",
             sysName(st.sys), (unsigned)st.prn, (unsigned)st.elev, (int)st.az, (unsigned)st.snr);
    s += b;
    first = false;
  }
  s += "]}";
  sendJson(200, s);
}

static void handleApiDebug() {
  uint32_t up = millis();
  bool sta = (WiFi.status() == WL_CONNECTED);
  char b[1024];
  uint32_t lastOkAge = (uint32_t)(up - lastLineOkMs);
  float avgAbsMs = 0.0f, maxAbsMs = 0.0f;
  ppsErrStats(avgAbsMs, maxAbsMs);
  uint32_t syncRate = gpsHitWin ? (uint32_t)((gpsHitCount * 100UL + gpsHitWin / 2) / gpsHitWin) : 0;
  uint32_t lockAgeSec = (ppsSynced && ppsLockStartMs) ? (uint32_t)((up - ppsLockStartMs) / 1000) : 0;
  snprintf(b, sizeof(b),
           "{\"fw\":\"%s\",\"chip\":\"%s\",\"cpuMHz\":%u,\"flashKB\":%u,\"heapFree\":%u,\"heapMin\":%u,"
           "\"resetReason\":%d,\"uptimeSec\":%lu,\"baud\":%lu,\"autoBaud\":%s,\"nmeaOk\":%lu,\"nmeaBad\":%lu,"
           "\"rxBytes\":%lu,\"rxIdle\":%d,"
           "\"lastLineOkAgeMs\":%lu,\"ppsCount\":%lu,\"ppsSynced\":%s,\"ppsLockCnt\":%lu,"
           "\"ppsLostCnt\":%lu,\"ppsRelockCnt\":%lu,\"ppsLockAgeSec\":%lu,\"ppsAvgAbsMs\":%.3f,\"ppsMaxAbsMs\":%.3f,"
           "\"gpsSyncHits\":%lu,\"gpsSyncWin\":%lu,\"gpsSyncRate\":%u,"
           "\"wifi\":{\"sta\":%s,\"rssi\":%d,\"ssid\":\"%s\",\"ip\":\"%s\",\"ap\":\"%s\",\"apIp\":\"%s\",\"apClients\":%u,\"apOn\":%s,\"wifiPs\":%s},"
           "\"timeAgeMs\":%ld,\"posAgeMs\":%ld,\"trackPoints\":%d,\"ntpServed\":%lu}",
           FW_VER, ESP.getChipModel(), (unsigned)ESP.getCpuFreqMHz(), (unsigned)(ESP.getFlashChipSize() / 1024),
           (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap(), (int)esp_reset_reason(),
           (unsigned long)(uint32_t)(up / 1000), (unsigned long)curBaud, cfg.autoBaud ? "true" : "false",
           (unsigned long)nmeaOk, (unsigned long)nmeaBad, (unsigned long)rxBytes,
           (int)gpio_get_level((gpio_num_t)GPS_RX_PIN), (unsigned long)lastOkAge,
           (unsigned long)ppsCount, ppsSynced ? "true" : "false", (unsigned long)ppsLockCount,
           (unsigned long)ppsLostCount, (unsigned long)ppsRelockCount, (unsigned long)lockAgeSec,
           (double)avgAbsMs, (double)maxAbsMs,
           (unsigned long)gpsHitCount, (unsigned long)gpsHitWin, (unsigned)syncRate,
           sta ? "true" : "false", sta ? WiFi.RSSI() : 0, jsonEsc(sta ? WiFi.SSID() : String("")).c_str(),
           sta ? WiFi.localIP().toString().c_str() : "", apName, WiFi.softAPIP().toString().c_str(),
           (unsigned)WiFi.softAPgetStationNum(), wifiApActive() ? "true" : "false", cfg.wifiPs ? "true" : "false",
           gps.timeValid ? (long)(uint32_t)(up - gps.lastNavMs) : -1L,
           gps.posValid ? (long)(uint32_t)(up - gps.lastPosMs) : -1L, trackCount, (unsigned long)ntpServed);
  sendJson(200, String(b));
}

/* ---------------- GPS 低功耗配置直接下发（经 ESP32 UART2 → NEO-M8N） ---------------- */
/* 等 u-blox UBX-ACK-ACK / UBX-ACK-NAK（匹配 cls/id）。返回 1=ACK，0=NAK，-1=超时 */
static int gpsWaitAck(uint8_t cls, uint8_t id, uint32_t timeoutMs) {
  const uint8_t patAck[8] = {0xB5, 0x62, 0x05, 0x01, 0x02, 0x00, cls, id};
  const uint8_t patNak[8] = {0xB5, 0x62, 0x05, 0x00, 0x02, 0x00, cls, id};
  uint8_t win[8];
  int n = 0;
  uint32_t t0 = millis();
  while ((uint32_t)(millis() - t0) < timeoutMs) {
    while (Serial2.available()) {
      uint8_t b = (uint8_t)Serial2.read();
      if (n < 8) win[n++] = b;
      else { memmove(win, win + 1, 7); win[7] = b; }
      if (n == 8) {
        if (!memcmp(win, patAck, 8)) return 1;
        if (!memcmp(win, patNak, 8)) return 0;
      }
    }
    delay(1);
  }
  return -1;
}

static int gpsSendUbxFrame(const uint8_t *f, size_t n, uint32_t timeoutMs) {
  while (Serial2.available()) Serial2.read();   // 清掉旧数据
  Serial2.write(f, n);
  Serial2.flush();
  return gpsWaitAck(f[2], f[3], timeoutMs);
}

/* GET /api/gps_psm：向 NEO-M8N 下发 GPS-only + 1 Hz Power Save 配置并写入模块 Flash
 * 顺序：CFG-GNSS(GPS-only) → CFG-RATE(1Hz) → CFG-PMS(1Hz) → CFG-CFG(save)，逐条等 ACK */
static void handleGpsPsm() {
  static const uint8_t fGnss[] = {0xB5,0x62,0x06,0x3E,0x0C,0x00,0x00,0x20,0x20,0x01,0x00,0x08,0x10,0x00,0x01,0x00,0x01,0x00,0xAB,0xF1};
  static const uint8_t fRate[] = {0xB5,0x62,0x06,0x08,0x06,0x00,0xE8,0x03,0x01,0x00,0x01,0x00,0x01,0x39};
  static const uint8_t fPms[]  = {0xB5,0x62,0x06,0x86,0x08,0x00,0x00,0x03,0x00,0x00,0x00,0x00,0x00,0x00,0x97,0x6F};
  static const uint8_t fSave[] = {0xB5,0x62,0x06,0x09,0x0D,0x00,0x00,0x00,0x00,0x00,0xFF,0xFF,0x00,0x00,0x00,0x00,0x00,0x00,0x17,0x31,0xBF};
  struct Step { const char *name; const uint8_t *frame; size_t len; uint16_t gapMs; };
  static const Step steps[] = {
    {"CFG-GNSS GPS-only", fGnss, sizeof(fGnss), 500},
    {"CFG-RATE 1Hz",      fRate, sizeof(fRate), 100},
    {"CFG-PMS 1Hz PSM",   fPms,  sizeof(fPms),  100},
    {"CFG-CFG save",      fSave, sizeof(fSave), 100},
  };
  nmeaLen = 0;
  String s;
  s.reserve(520);
  s = "{\"ok\":";
  bool allOk = true;
  String body;
  body.reserve(420);
  body = ",\"baud\":";
  body += (unsigned long)curBaud;
  body += ",\"steps\":[";
  for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
    int r = gpsSendUbxFrame(steps[i].frame, steps[i].len, 600);
    if (r != 1) allOk = false;
    char b[128];
    snprintf(b, sizeof(b), "%s{\"name\":\"%s\",\"ack\":%s,\"result\":\"%s\"}",
             i ? "," : "", steps[i].name, (r == 1) ? "true" : "false",
             (r == 1) ? "ACK" : (r == 0 ? "NAK" : "TIMEOUT"));
    body += b;
    delay(steps[i].gapMs);
  }
  body += "],\"msg\":\"";
  body += allOk ? "已下发并保存：GPS-only + 1 Hz Power Save（4/4 ACK）"
                : "部分指令失败，请确认 GPS 已定位/波特率与接线正确";
  body += "\"}";
  s += allOk ? "true" : "false";
  s += body;
  nmeaLen = 0;                    // 丢弃 UBX 二进制残片，避免污染 NMEA 行缓冲
  lastLineOkMs = millis();        // 避免自动波特率在刚下发后立刻跳档
  Serial.printf("[gps] PSM config push: %s\n", allOk ? "all ACK" : "some failed");
  sendJson(allOk ? 200 : 502, s);
}

/* GET /api/gps_restore：把 NEO-M8N 恢复为出厂默认配置（多星座 GPS+GLONASS+SBAS+QZSS、1 Hz、全性能连续模式）
 * 顺序：CFG-CFG(clear+load 出厂默认) → CFG-RATE(1Hz) → CFG-PMS(Full power) → CFG-CFG(save)，逐条等 ACK
 * 说明：CFG-CFG clearMask=0xFFFF 会把所有配置项恢复到固件默认（含 GNSS 默认星座、消息输出、波特率 9600）。 */
static void handleGpsRestore() {
  static const uint8_t fDefault[] = {0xB5,0x62,0x06,0x09,0x0D,0x00,0xFF,0xFF,0x00,0x00,0x00,0x00,0x00,0x00,0xFF,0xFF,0x00,0x00,0x17,0x2F,0xAE};
  static const uint8_t fRate[]    = {0xB5,0x62,0x06,0x08,0x06,0x00,0xE8,0x03,0x01,0x00,0x01,0x00,0x01,0x39};
  static const uint8_t fPmsFull[] = {0xB5,0x62,0x06,0x86,0x08,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x94,0x5A};
  static const uint8_t fSave[]    = {0xB5,0x62,0x06,0x09,0x0D,0x00,0x00,0x00,0x00,0x00,0xFF,0xFF,0x00,0x00,0x00,0x00,0x00,0x00,0x17,0x31,0xBF};
  struct Step { const char *name; const uint8_t *frame; size_t len; uint16_t gapMs; };
  static const Step steps[] = {
    {"CFG-CFG 恢复出厂默认", fDefault, sizeof(fDefault), 600},
    {"CFG-RATE 1Hz",        fRate,    sizeof(fRate),    200},
    {"CFG-PMS Full power",  fPmsFull, sizeof(fPmsFull), 200},
    {"CFG-CFG save",        fSave,    sizeof(fSave),    100},
  };
  nmeaLen = 0;
  String s;
  s.reserve(560);
  s = "{\"ok\":";
  bool allOk = true;
  String body;
  body.reserve(460);
  body = ",\"baud\":";
  body += (unsigned long)curBaud;
  body += ",\"steps\":[";
  for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
    int r = gpsSendUbxFrame(steps[i].frame, steps[i].len, 800);
    if (r != 1) allOk = false;
    char b[128];
    snprintf(b, sizeof(b), "%s{\"name\":\"%s\",\"ack\":%s,\"result\":\"%s\"}",
             i ? "," : "", steps[i].name, (r == 1) ? "true" : "false",
             (r == 1) ? "ACK" : (r == 0 ? "NAK" : "TIMEOUT"));
    body += b;
    delay(steps[i].gapMs);
  }
  body += "],\"msg\":\"";
  body += allOk ? "已恢复模块默认配置：多星座（GPS+GLONASS+SBAS+QZSS）+ 1 Hz 全性能连续模式，并写入 Flash"
                : "部分指令失败，请确认 GPS 波特率与接线正常后重试";
  body += "\"}";
  s += allOk ? "true" : "false";
  s += body;
  nmeaLen = 0;                    // 丢弃 UBX 二进制残片，避免污染 NMEA 行缓冲
  lastLineOkMs = millis();        // 避免自动波特率在刚下发后立刻跳档
  Serial.printf("[gps] restore default config: %s\n", allOk ? "all ACK" : "some failed");
  sendJson(allOk ? 200 : 502, s);
}

/* GET /api/uarttest：UART2 自环测试（需先用杜邦线短接 GPIO16↔GPIO17，并拔掉 GPS TX）
 * 发送一串测试数据并读回，验证 ESP32 的 UART2/引脚本身是否正常。 */
static void handleUartTest() {
  bool savedAuto = cfg.autoBaud;
  uint32_t savedBaud = curBaud;
  cfg.autoBaud = false;
  Serial2.end();
  delay(30);
  Serial2.begin(9600, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);
  delay(20);
  while (Serial2.available()) Serial2.read();
  const char *msg = "UART2-LOOPBACK-9600-TEST\r\n";
  Serial2.write((const uint8_t *)msg, strlen(msg));
  Serial2.flush();
  char got[64];
  int n = 0;
  uint32_t t0 = millis();
  while ((uint32_t)(millis() - t0) < 600) {
    while (Serial2.available() && n < (int)sizeof(got) - 1) got[n++] = (char)Serial2.read();
    delay(1);
  }
  got[n] = 0;
  Serial2.end();
  delay(20);
  cfg.autoBaud = savedAuto;
  startGpsSerial(savedBaud, false);
  String s = "{\"ok\":true,\"baud\":9600,\"sent\":";
  s += (int)strlen(msg);
  s += ",\"received\":";
  s += n;
  s += ",\"loopback\":";
  s += (n == (int)strlen(msg) && !strcmp(got, msg)) ? "true" : "false";
  s += ",\"got\":\"";
  s += jsonEsc(String(got));
  s += "\",\"rxIdle\":";
  s += (int)gpio_get_level((gpio_num_t)GPS_RX_PIN);
  s += "}";
  sendJson(200, s);
}

/* ---------------- OTA ---------------- */
static inline void ledWrite(int v);
static bool otaOk = false;
static bool otaAuthorized = false;
static String otaMsg;
static uint32_t otaRebootAt = 0;
/* OTA 期间临时关闭 Wi-Fi Modem-sleep（DTIM 休眠会让每包往返 ~百毫秒，1.2 MB 固件要传 4 分钟）；
 * 关闭后 espota/网页上传可提速一个数量级（约 10–30 秒），结束后恢复 cfg.wifiPs。 */
static bool otaWiFiBoosted = false;
static void otaWifiBoost(bool on) {
  if (on) {
    if (!otaWiFiBoosted) { WiFi.setSleep(false); wifiSleepOn = false; otaWiFiBoosted = true; Serial.println("[ota] wifi sleep off (boost)"); }
  } else if (otaWiFiBoosted) {
    WiFi.setSleep(false); wifiSleepOn = false; otaWiFiBoosted = false; noteAccess(); Serial.println("[ota] wifi sleep restored (active; idle will re-enable)");
  }
}

static void handleOtaUpload() {
  HTTPUpload &up = server.upload();
  if (up.status == UPLOAD_FILE_START) {
    noteAccess();
    otaOk = false;
    otaMsg = "";
    otaAuthorized = (server.arg("key") == OTA_PASS);
    if (!otaAuthorized) {
      otaMsg = "OTA 密码错误";
      Serial.println("[ota] rejected: bad key");
      return;
    }
    Serial.printf("[ota] upload start: %s\n", up.filename.c_str());
    otaWifiBoost(true);
    if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) {
      otaMsg = Update.errorString();
      Serial.printf("[ota] begin failed: %s\n", otaMsg.c_str());
    }
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (!otaAuthorized || !Update.isRunning()) return;
    if (Update.write(up.buf, up.currentSize) != up.currentSize) {
      otaMsg = Update.errorString();
      Serial.printf("[ota] write failed: %s\n", otaMsg.c_str());
      Update.abort();
    }
  } else if (up.status == UPLOAD_FILE_END) {
    if (!otaAuthorized) return;
    otaWifiBoost(false);
    if (Update.isRunning() && Update.end(true)) {
      otaOk = true;
      otaMsg = "固件校验通过，正在重启";
      Serial.printf("[ota] success, %u bytes\n", (unsigned)up.totalSize);
    } else {
      if (otaMsg.length() == 0) otaMsg = Update.errorString();
      if (Update.isRunning()) Update.abort();
      Serial.printf("[ota] failed: %s\n", otaMsg.c_str());
    }
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    if (Update.isRunning()) Update.abort();
    otaWifiBoost(false);
    otaMsg = "上传被中止";
  }
}

static void handleOtaDone() {
  server.sendHeader("Connection", "close");
  String body = "{\"ok\":";
  body += (otaOk && otaAuthorized) ? "true" : "false";
  body += ",\"msg\":\"";
  body += jsonEsc(otaMsg.length() ? otaMsg : String("升级失败"));
  body += "\"}";
  server.sendHeader("Connection", "close");
  sendJson((otaOk && otaAuthorized) ? 200 : 400, body);
  if (otaOk && otaAuthorized) otaRebootAt = millis();
}

static void setupOta() {
  ArduinoOTA.setHostname(MDNS_NAME);
  ArduinoOTA.setPassword(OTA_PASS);
  ArduinoOTA.onStart([]() {
    noteAccess();
    otaWifiBoost(true);
    Serial.println("[ota] ArduinoOTA start");
    ledWrite(1);
  });
  ArduinoOTA.onEnd([]() { otaWifiBoost(false); Serial.println("\n[ota] ArduinoOTA end"); });
  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    noteAccess();
    static uint8_t last = 255;
    uint8_t p = total ? (uint8_t)(progress * 100 / total) : 0;
    if (p / 10 != last) {
      last = p / 10;
      Serial.printf("[ota] %u%%\n", p);
    }
  });
  ArduinoOTA.onError([](ota_error_t error) { otaWifiBoost(false); Serial.printf("[ota] ArduinoOTA error %u\n", (unsigned)error); });
  ArduinoOTA.begin();
}

/* ---------------- 0.96" OLED（SSD1306/SH1106 128x64，I2C: SDA=GPIO21 SCL=GPIO22） ----------------
 * 字库：src/oled_font.h（12px 文本 + 16px 数字大字）+ src/oled_font_gps.h（GPS 专用中文 12px）
 * 4 屏轮播：1 时间定位 / 2 定位信息 / 3 网络 / 4 系统信息；按页脏检测，只刷新变化的页 */
static uint8_t oledBuf[1024];     // 8 pages x 128 cols（帧缓冲）
static uint8_t oledShadow[1024];  // 屏幕上一次成功刷新的内容（用于按页脏检测）
static bool oledShadowValid = false;
static uint8_t oledPage = 0;      // 0..3 当前页
static uint32_t oledLastMs = 0, oledPageMs = 0;

static void oledFlush();
static void oledClear();
static void oledDrawPage(uint32_t now);

static void oledWriteCmds(const uint8_t *cmds, size_t n) {
  Wire.beginTransmission(oledAddr);
  Wire.write((uint8_t)0x00);
  for (size_t i = 0; i < n; i++) Wire.write(cmds[i]);
  Wire.endTransmission();
}

/* 按当前 cfg.oledType 发送初始化序列并清屏（供开机与网页切换驱动复用） */
static bool oledSendInit() {
  if (oledAddr == 0) return false;
  oledReady = false;
  // SSD1306 初始化序列
  static const uint8_t initSsd1306[] = {
      0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40, 0x8D, 0x14, 0x20, 0x02, 0xA1,
      0xC8, 0xDA, 0x12, 0x81, 0xCF, 0xD9, 0xF1, 0xDB, 0x40, 0xA4, 0xA6, 0x2E, 0xAF};
  // SH1106 初始化序列（132 列控制器，无 0x20/0x8D，改为 DC-DC 0xAD 0x8B）
  static const uint8_t initSh1106[] = {
      0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40, 0xAD, 0x8B, 0xA1, 0xC8,
      0xDA, 0x12, 0x81, 0xCF, 0xD9, 0xF1, 0xDB, 0x40, 0xA4, 0xA6, 0x2E, 0xAF};
  if (cfg.oledType == 1) oledWriteCmds(initSh1106, sizeof(initSh1106));
  else oledWriteCmds(initSsd1306, sizeof(initSsd1306));
  delay(50);
  oledReady = true;
  oledShadowValid = false;  // 强制下一帧整屏刷新
  if (cfg.oledOn) {
    oledClear();
    oledFlush();  // 清空显存，避免上电随机内容
  } else {
    static const uint8_t offCmd = 0xAE;
    oledWriteCmds(&offCmd, 1);  // 屏幕开关关闭：只初始化不点亮
  }
  Serial.printf("[oled] %s 128x64 ready at 0x%02X (SDA=%d SCL=%d, 100kHz)%s\n",
                cfg.oledType == 1 ? "SH1106" : "SSD1306", oledAddr, OLED_SDA, OLED_SCL,
                cfg.oledOn ? "" : " display OFF");
  return true;
}

/* 开/关显示：0xAF 开、0xAE 关；打开时立即刷新一帧 */
static void oledSetPower(bool on) {
  cfg.oledOn = on;
  if (!oledReady) return;
  uint8_t c = on ? 0xAF : 0xAE;
  oledWriteCmds(&c, 1);
  if (on) {
    oledLastMs = 0;
    oledPageMs = millis();
    oledDrawPage(millis());
  }
  Serial.printf("[oled] display %s\n", on ? "ON" : "OFF");
}

static bool oledInit() {
  Wire.setBufferSize(160);
  Wire.begin(OLED_SDA, OLED_SCL);
  Wire.setClock(100000);  // 杜邦线/弱上拉屏用 100kHz，400kHz 易花屏
  delay(20);
  const uint8_t addrs[2] = {0x3C, 0x3D};
  for (int i = 0; i < 2 && oledAddr == 0; i++) {
    Wire.beginTransmission(addrs[i]);
    if (Wire.endTransmission() == 0) oledAddr = addrs[i];
  }
  if (oledAddr == 0) {
    Serial.printf("[oled] not found on I2C (SDA=%d SCL=%d), continue without display\n", OLED_SDA, OLED_SCL);
    return false;
  }
  return oledSendInit();
}

/* 按页脏检测刷新：只把与 oledShadow 不同的页通过 I2C 发送，减少 100kHz 总线占用 */
static void oledFlush() {
  if (!oledReady) return;
  const uint8_t colOff = (cfg.oledType == 1) ? 2 : 0;  // SH1106 可见区从第 2 列开始
  bool forceAll = !oledShadowValid;
  for (uint8_t page = 0; page < 8; page++) {
    const uint8_t *row = &oledBuf[page * 128];
    if (!forceAll && memcmp(row, &oledShadow[page * 128], 128) == 0) continue;

    // 1) 命令传输：页地址 + 列地址（页寻址模式）
    Wire.beginTransmission(oledAddr);
    Wire.write((uint8_t)0x00);  // 控制字节：Co=0, D/C#=0 → 后续为命令
    Wire.write((uint8_t)(0xB0 | page));
    Wire.write((uint8_t)(0x00 | (colOff & 0x0F)));
    Wire.write((uint8_t)(0x10 | (colOff >> 4)));
    if (Wire.endTransmission() != 0) return;

    // 2) 数据传输：必须单独发控制字节 0x40（D/C#=1），16 字节分块最稳
    for (uint8_t off = 0; off < 128; off += 16) {
      Wire.beginTransmission(oledAddr);
      Wire.write((uint8_t)0x40);  // 控制字节：Co=0, D/C#=1 → 后续为 GDDRAM 数据
      Wire.write((const uint8_t *)(row + off), 16);
      if (Wire.endTransmission() != 0) return;
    }
    memcpy(&oledShadow[page * 128], row, 128);
  }
  oledShadowValid = true;
}

static void oledClear() { memset(oledBuf, 0, sizeof(oledBuf)); }

/* ---------- 像素 / 12px 文本（中文+ASCII） / 16px 数字大字 ---------- */
static inline void oledSetPx(int x, int y) {
  if (x < 0 || x >= 128 || y < 0 || y >= 64) return;
  oledBuf[(y >> 3) * 128 + x] |= (uint8_t)(1u << (y & 7));
}

static uint32_t oledUtf8Next(const char *&s) {
  unsigned char c = (unsigned char)*s++;
  if (c < 0x80) return c;
  if ((c & 0xE0) == 0xC0 && s[0]) {
    uint32_t cp = ((uint32_t)(c & 0x1F) << 6) | ((unsigned char)s[0] & 0x3F);
    s++;
    return cp;
  }
  if ((c & 0xF0) == 0xE0 && s[0] && s[1]) {
    uint32_t cp = ((uint32_t)(c & 0x0F) << 12) | (((unsigned char)s[0] & 0x3F) << 6) | ((unsigned char)s[1] & 0x3F);
    s += 2;
    return cp;
  }
  return '?';
}

static const oled_glyph12_t *oledLookup12(uint32_t cp) {
  // 先查 GPS 扩展中文字库（保证同一行中文风格一致），再查基础 12px 字库
  for (size_t i = 0; i < sizeof(s_font12_gps) / sizeof(s_font12_gps[0]); i++) {
    if (s_font12_gps[i].cp == cp) return &s_font12_gps[i];
  }
  for (size_t i = 0; i < sizeof(s_font12) / sizeof(s_font12[0]); i++) {
    if (s_font12[i].cp == cp) return &s_font12[i];
  }
  return nullptr;
}

static uint8_t oledText12Width(const char *text) {
  uint16_t w = 0;
  const char *p = text;
  while (*p) {
    uint32_t cp = oledUtf8Next(p);
    const oled_glyph12_t *g = oledLookup12(cp);
    if (g) w += g->width;
    else if (cp == ' ') w += 6;
    else w += 6;
  }
  return (uint8_t)(w > 255 ? 255 : w);
}

static uint8_t oledText12(uint8_t x, uint8_t y, const char *text) {
  const char *p = text;
  while (*p) {
    uint32_t cp = oledUtf8Next(p);
    const oled_glyph12_t *g = oledLookup12(cp);
    if (!g) {
      if (cp == ' ') { x += 6; continue; }
      g = oledLookup12('?');
      if (!g) { x += 6; continue; }
    }
    for (uint8_t row = 0; row < 12; row++) {
      uint16_t bits = g->rows[row];
      for (uint8_t col = 0; col < g->width; col++) {
        if (bits & (uint16_t)(1u << col)) oledSetPx(x + col, y + row);
      }
    }
    x += g->width;
    if (x >= 127) break;
  }
  return x;
}

static void oledText12Center(uint8_t y, const char *text) {
  uint8_t w = oledText12Width(text);
  oledText12((uint8_t)(w < 128 ? (128 - w) / 2 : 0), y, text);
}

static void oledText12Right(uint8_t y, const char *text) {
  uint8_t w = oledText12Width(text);
  oledText12((uint8_t)(w < 128 ? 128 - w : 0), y, text);
}

static const oled_digit_t *oledLookupDigit(char c) {
  for (size_t i = 0; i < sizeof(s_digit_font) / sizeof(s_digit_font[0]); i++) {
    if (s_digit_font[i].ch == c) return &s_digit_font[i];
  }
  return nullptr;
}

static uint8_t oledNum16Width(const char *str) {
  uint16_t w = 0;
  for (const char *p = str; *p; p++) {
    const oled_digit_t *g = oledLookupDigit(*p);
    w += g ? g->width : 4;
  }
  return (uint8_t)(w > 255 ? 255 : w);
}

static uint8_t oledNum16(uint8_t x, uint8_t y, const char *str) {
  for (const char *p = str; *p; p++) {
    const oled_digit_t *g = oledLookupDigit(*p);
    if (!g) { x += 4; continue; }
    for (uint8_t row = 0; row < 16; row++) {
      uint16_t bits = g->rows[row];
      for (uint8_t col = 0; col < g->width; col++) {
        if (bits & (uint16_t)(1u << col)) oledSetPx(x + col, y + row);
      }
    }
    x += g->width;
    if (x >= 127) break;
  }
  return x;
}

/* 24px 数字大字（OLED 首页本地时间）：比例宽度，字间留 1px 间隙 */
static const oled_digit24_t *oledLookupDigit24(char c) {
  for (size_t i = 0; i < sizeof(s_digit24_font) / sizeof(s_digit24_font[0]); i++) {
    if (s_digit24_font[i].ch == c) return &s_digit24_font[i];
  }
  return nullptr;
}

static uint8_t oledNum24Width(const char *str) {
  uint16_t w = 0;
  for (const char *p = str; *p; p++) {
    const oled_digit24_t *g = oledLookupDigit24(*p);
    w += (g ? g->width : 4) + 1;
  }
  return (uint8_t)(w > 255 ? 255 : w);
}

static uint8_t oledNum24(uint8_t x, uint8_t y, const char *str) {
  for (const char *p = str; *p; p++) {
    const oled_digit24_t *g = oledLookupDigit24(*p);
    if (!g) { x += 4; continue; }
    for (uint8_t row = 0; row < OLED_DIGIT24_H; row++) {
      uint32_t bits = g->rows[row];
      for (uint8_t col = 0; col < g->width; col++) {
        if (bits & (1u << col)) oledSetPx(x + col, y + row);
      }
    }
    x += g->width + 1;
    if (x >= 127) break;
  }
  return x;
}
/* ---------- 5 屏内容：时间 / 卫星信息 / 定位信息 / 网络 / 系统信息 ---------- */
static const char *oledSourceTag() {
  const char *src = srcStr();
  return (strcmp(src, "none") == 0) ? "等待" : src;
}

static void oledDrawPage(uint32_t now) {
  char l[48], r[24];
  bool fresh = gps.timeValid && (uint32_t)(now - gps.lastNavMs) < 5000;
  bool posOk = gps.posValid && (uint32_t)(now - gps.lastPosMs) < 5000;
  time_t t = time(nullptr);
  struct tm tmv, tml;
  gmtime_r(&t, &tmv);
  time_t lt = t + (time_t)cfg.tzMin * 60;
  gmtime_r(&lt, &tml);
  bool known = t > 1700000000;
  oledClear();

  if (oledPage == 0) {
    /* ---- 第 1 屏：24px 本地大字时间 / 小 UTC 时间 / 本地日期+星期 ---- */
    oledText12(0, 0, "校时终端");
    oledText12Right(0, "1/5");
    if (known || fresh) snprintf(l, sizeof(l), "%02d:%02d:%02d", tml.tm_hour, tml.tm_min, tml.tm_sec);
    else snprintf(l, sizeof(l), "--:--:--");
    uint8_t tw = oledNum24Width(l);
    oledNum24((uint8_t)(tw <= 128 ? (128 - tw) / 2 : 0), 12, l);
    if (known) snprintf(l, sizeof(l), "UTC %02d:%02d:%02d", tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    else snprintf(l, sizeof(l), "UTC --:--:--");
    oledText12Center(37, l);
    if (known) {
      static const char *WDAY_CN[7] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
      snprintf(l, sizeof(l), "%04d-%02d-%02d %s", tml.tm_year + 1900, tml.tm_mon + 1, tml.tm_mday, WDAY_CN[tml.tm_wday % 7]);
    } else snprintf(l, sizeof(l), "---- -- --");
    oledText12Center(49, l);
  } else if (oledPage == 1) {
    /* ---- 第 2 屏：卫星信息（定位状态 / 卫星数 / HDOP / 授时源 / 最优信噪比） ---- */
    oledText12(0, 0, "卫星信息");
    oledText12Right(0, "2/5");
    oledText12(0, 12, posOk ? "定位 已定位" : "定位 未定位");
    snprintf(l, sizeof(l), "卫星%u/%u", (unsigned)gps.satsUsed, (unsigned)activeSatCount(now));
    oledText12(0, 24, l);
    if (posOk && gps.hdop > 0) snprintf(r, sizeof(r), "HDOP %.1f", (double)gps.hdop);
    else snprintf(r, sizeof(r), "HDOP --");
    oledText12Right(24, r);
    snprintf(l, sizeof(l), "授时源 %s", oledSourceTag());
    oledText12(0, 36, l);
    bool anySat = false;
    uint8_t bestSnr = 0;
    for (int i = 0; i < SAT_MAX; i++) {
      if (sats[i].present && (uint32_t)(now - sats[i].lastMs) < 12000) {
        anySat = true;
        if (sats[i].snr > bestSnr) bestSnr = sats[i].snr;
      }
    }
    if (anySat) snprintf(l, sizeof(l), "卫星信号 %udB", (unsigned)bestSnr);
    else snprintf(l, sizeof(l), "卫星信号 --");
    oledText12(0, 48, l);
  } else if (oledPage == 2) {
    /* ---- 第 3 屏：定位信息 ---- */
    oledText12(0, 0, "定位信息");
    oledText12Right(0, "3/5");
    if (posOk) {
      snprintf(l, sizeof(l), "纬度 %.6f° %c", fabs(gps.lat), gps.lat >= 0 ? 'N' : 'S');
      oledText12(0, 12, l);
      snprintf(l, sizeof(l), "经度 %.6f° %c", fabs(gps.lon), gps.lon >= 0 ? 'E' : 'W');
      oledText12(0, 24, l);
      snprintf(l, sizeof(l), "海拔 %.1f m", (double)gps.alt);
      oledText12(0, 36, l);
      snprintf(l, sizeof(l), "速度 %.1f km/h", (double)gps.speedKmh);
      oledText12(0, 48, l);
    } else {
      oledText12(0, 12, "纬度 ---");
      oledText12(0, 24, "经度 ---");
      oledText12(0, 36, "海拔 ---");
      oledText12(0, 48, "速度 ---");
    }
  } else if (oledPage == 3) {
    /* ---- 第 4 屏：网络 ---- */
    oledText12(0, 0, "网络");
    bool sta = (WiFi.status() == WL_CONNECTED);
    bool apUp = wifiApActive();
    oledText12Right(0, sta ? "已连接 4/5" : "未连接 4/5");
    if (sta) snprintf(l, sizeof(l), "地址 %s", WiFi.localIP().toString().c_str());
    else if (apUp) snprintf(l, sizeof(l), "地址 %s", WiFi.softAPIP().toString().c_str());
    else snprintf(l, sizeof(l), "地址 ---");
    oledText12(0, 12, l);
    if (sta) snprintf(l, sizeof(l), "信号 %ddBm", (int)WiFi.RSSI());
    else snprintf(l, sizeof(l), "信号 ---");
    oledText12(0, 24, l);
    oledText12Right(24, apUp ? "热点 开启" : "热点 关闭");
    snprintf(l, sizeof(l), "授时%lu次", (unsigned long)ntpServed);
    oledText12(0, 36, l);
    snprintf(r, sizeof(r), "轨迹%d点", (int)trackCount);
    oledText12Right(36, r);
    uint32_t upSec = (uint32_t)(now / 1000);
    snprintf(l, sizeof(l), "运行 %02lu:%02lu:%02lu", (unsigned long)(upSec / 3600), (unsigned long)((upSec / 60) % 60), (unsigned long)(upSec % 60));
    oledText12(0, 48, l);
  } else {
    /* ---- 第 5 屏：系统信息 / 授时精度 ---- */
    oledText12(0, 0, "系统信息");
    oledText12Right(0, "5/5");
    bool ppsActive = ppsCount > 0 && (uint32_t)(now - ppsLastEdgeMs) < 2500;
    snprintf(l, sizeof(l), "PPS %s", ppsSynced ? "已锁定" : (ppsActive ? "未锁定" : "未接入"));
    oledText12(0, 12, l);
    if (ppsSynced) snprintf(l, sizeof(l), "误差 %+.2f ms", (double)ppsLastErrMs);
    else snprintf(l, sizeof(l), "误差 ---");
    oledText12(0, 24, l);
    if (gpsHitWin) snprintf(l, sizeof(l), "成功率 %lu%%", (unsigned long)(gpsHitCount * 100 / gpsHitWin));
    else snprintf(l, sizeof(l), "成功率 ---");
    oledText12(0, 36, l);
    snprintf(l, sizeof(l), "NTP %lu次 轨迹%d点", (unsigned long)ntpServed, (int)trackCount);
    oledText12(0, 48, l);
  }
  oledFlush();
}

static void pollOled() {
  if (!oledReady || !cfg.oledOn) return;
  uint32_t now = millis();
  if (now - oledPageMs > 5000) {
    oledPageMs = now;
    oledPage = (uint8_t)((oledPage + 1) % 5);
    oledLastMs = 0;  // 立即重画新页
  }
  if (now - oledLastMs < 250) return;
  oledLastMs = now;
  oledDrawPage(now);
}

/* ---------------- LED ---------------- */
static uint32_t ledPulseSeq = 0;
static uint32_t ledPulseUntil = 0;

static inline void ledWrite(int v) { digitalWrite(LED_PIN, v ? HIGH : LOW); }
static inline void led2Write(int v) { digitalWrite(LED2_PIN, v ? HIGH : LOW); }

static void updateLed() {
  if (!cfg.ledOn) {          // 设置页 LED 开关关闭：两路指示灯全灭
    ledWrite(0);
    led2Write(0);
    return;
  }
  uint32_t up = millis();
  // LED1 (D2)：授时/心跳灯 —— 收到 PPS 时随秒脉冲闪 35ms；无 PPS 时 1Hz 慢闪
  if (ledPulseSeq != ppsSeq) {
    ledPulseSeq = ppsSeq;
    ledPulseUntil = up + 35;
    ledWrite(1);
  } else if (ledPulseUntil) {
    if ((int32_t)(up - ledPulseUntil) >= 0) {
      ledPulseUntil = 0;
      ledWrite(0);
    }
  } else if (ppsCount == 0) {
    ledWrite(((up / 500) & 1) ? 1 : 0);
  } else {
    ledWrite(0);
  }
  // LED2 (D4)：定位指示灯 —— 定位有效常亮，否则熄灭
  bool fixOk = gps.posValid && (uint32_t)(up - gps.lastPosMs) < 5000;
  led2Write(fixOk ? 1 : 0);
}

/* ---------------- setup / loop ---------------- */
void setup() {
  Serial.begin(115200);
  delay(150);
  Serial.println();
  Serial.println("==============================================");
  Serial.printf(" ESP32 GPS Time & Position Server  v%s\n", FW_VER);
  Serial.println("==============================================");

  pinMode(LED_PIN, OUTPUT);
  pinMode(LED2_PIN, OUTPUT);
  ledWrite(0);
  led2Write(0);
  pinMode(BOOT_BTN_PIN, INPUT_PULLUP);
  pinMode(PPS_PIN, INPUT_PULLDOWN);
  attachInterrupt(digitalPinToInterrupt(PPS_PIN), onPps, RISING);

  loadConfig();
  startGpsSerial(cfg.baud, false);
  oledInit();

  // Wi-Fi：默认仅 STA + Modem-sleep；AP 热点只在 cfg.apOn / 未配网 / 长按 BOOT 时开启
  uint8_t mac[6];
  WiFi.macAddress(mac);
  snprintf(apName, sizeof(apName), "GPS-Clock-%02X%02X", mac[4], mac[5]);
  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);
  WiFi.mode(WIFI_STA);
  wifiApplyConfig();

  if (MDNS.begin(MDNS_NAME)) {
    MDNS.addService("http", "tcp", 80);
    MDNS.addService("ntp", "udp", 123);
    Serial.printf("[mdns] http://%s.local/\n", MDNS_NAME);
  }
  wifiBeginSta();
  lastAccessMs = millis();   // 空闲省电计时从启动完成开始

  ntpUdp.begin(123);

  addRoute("/", HTTP_GET, handleRoot);
  addRoute("/index.html", HTTP_GET, handleRoot);
  addRoute("/position", HTTP_GET, handlePositionPage);
  addRoute("/position/", HTTP_GET, handlePositionPage);
  addRoute("/sats", HTTP_GET, handleSatsPage);
  addRoute("/sats/", HTTP_GET, handleSatsPage);
  addRoute("/ntp", HTTP_GET, handleNtpPage);
  addRoute("/ntp/", HTTP_GET, handleNtpPage);
  addRoute("/map", HTTP_GET, handleMapPage);
  addRoute("/map/", HTTP_GET, handleMapPage);
  addRoute("/settings", HTTP_GET, handleSettingsPage);
  addRoute("/settings/", HTTP_GET, handleSettingsPage);
  addRoute("/debug", HTTP_GET, handleDebugPage);
  addRoute("/debug/", HTTP_GET, handleDebugPage);
  addRoute("/style.css", HTTP_GET, handleStyleCss);
  addRoute("/app.js", HTTP_GET, handleAppJs);
  addRoute("/api", HTTP_GET, handleApiIndex);
  addRoute("/api/", HTTP_GET, handleApiIndex);
  addRoute("/api/status", HTTP_GET, handleStatus);
  addRoute("/api/time", HTTP_GET, handleApiTime);
  addRoute("/api/position", HTTP_GET, handleApiPosition);
  addRoute("/api/sats", HTTP_GET, handleApiSats);
  addRoute("/api/debug", HTTP_GET, handleApiDebug);
  addRoute("/api/track", HTTP_GET, handleTrackJson);
  addRoute("/api/track.gpx", HTTP_GET, handleTrackGpx);
  addRoute("/api/track.csv", HTTP_GET, handleTrackCsv);
  addRoute("/api/nmea", HTTP_GET, handleNmea);
  addRoute("/api/config", HTTP_GET, handleConfigGet);
  addRoute("/api/config", HTTP_POST, handleConfigPost);
  addRoute("/api/oled", HTTP_GET, handleOledSwitch);
  addRoute("/api/coord", HTTP_GET, handleCoordSwitch);
  addRoute("/api/ntp_log", HTTP_GET, handleNtpLogJson);
  addRoute("/api/ntp_log.csv", HTTP_GET, handleNtpLogCsv);
  addRoute("/api/gps_psm", HTTP_GET, handleGpsPsm);
  addRoute("/api/gps_restore", HTTP_GET, handleGpsRestore);
  addRoute("/api/uarttest", HTTP_GET, handleUartTest);
  addRoute("/api/scan", HTTP_GET, handleScan);
  addRoute("/api/action", HTTP_POST, handleAction);
  server.on("/api/ota", HTTP_POST,
            []() { noteAccess(); handleOtaDone(); },
            []() { noteAccess(); handleOtaUpload(); });
  server.onNotFound([]() {
    noteAccess();
    if (server.method() == HTTP_OPTIONS) {
      server.sendHeader("Access-Control-Allow-Origin", "*");
      server.sendHeader("Access-Control-Allow-Methods", "GET,POST,OPTIONS");
      server.sendHeader("Access-Control-Allow-Headers", "*");
      server.send(204, "text/plain", "");
    } else {
      server.send(404, "application/json", "{\"ok\":false,\"msg\":\"not found\"}");
    }
  });
  server.begin();
  Serial.println("[web] server started on port 80");

  setupOta();
  Serial.println("[ota] ready (web upload / espota, password protected)");
}

void loop() {
  pollGps();
  pollGpsSyncStats();
  pollPps();
  pollSeedTime();
  pollWifiApply();
  pollWifi();
  pollBootButton();
  pollCpuFreq();
  pollNtpServer();
  server.handleClient();
  ArduinoOTA.handle();

  if (gps.posValid && (uint32_t)(millis() - gps.lastPosMs) > 5000) gps.posValid = false;
  updateLed();
  pollOled();

  if (otaRebootAt && (uint32_t)(millis() - otaRebootAt) > 1500) ESP.restart();
}
