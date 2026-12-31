/*
 * 墨印 · MoInk — 日历自动改日期（R1.5.0，功能1）
 *
 * 见 calendar.h 的契约说明。实现要点：
 *   - 不自己算日历：页面把「手机屏幕上的日期读数」当 UTC 秒数推过来，固件
 *     settimeofday() 之后一律用 gmtime_r() 还原 —— libc 负责 civil 换算，
 *     固件里没有一个字节的时区 / 闰年 / 日序算法。
 *   - 走时靠 RTC（CONFIG_ESP_TIME_FUNCS_USE_RTC_TIMER=y）：深睡期间 RTC 继续计数，
 *     醒来 gettimeofday() 就是接着走的墙上时间；掉电重上电回 1970，由窗口校验挡住。
 *   - 一天只刷一次：RTC 内存里记「已处理的天号」（epoch 天），处理过就等明天。
 *     失败也算处理过 —— 否则夜间会 30 秒一次反复空醒刷屏（比漏刷一天严重得多）。
 *   - 帧绘制借 frame.c 的持锁绘制入口（frame_render_display / frame_render_queue），
 *     与传图 / 轮播共用同一块帧缓冲和同一把锁，不额外占 106 KB。
 */
#include "calendar.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "esp_sntp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include "cal_face.h"
#include "carousel.h"
#include "frame.h"
#include "netif_ap.h"
#include "power.h"
#include "settings.h"
#include "weather.h"
#include "rss.h"

static const char *TAG = "calendar";

#define NVS_NS "moink"
#define SECONDS_OF_DAY 86400

static struct {
    uint8_t  on;          /* 开关：到换日时刻自己醒来改日期 */
    uint32_t tod_s;       /* 换日时刻，自当天 00:00 起算的秒数 */
    uint8_t  lang;        /* 版面语言：CAL_LANG_ZH / CAL_LANG_EN */
    uint8_t  style;       /* 版面样式：0 .. CAL_STYLE_N-1（暖纸/红格/翻页牌/打卡点阵） */
    /* R2.5.0：暖纸整屏自定义档位，默认与页面 calTake 的回退值一致 */
    uint8_t  ts, tc, hc, ys, yc, ycen;
    /* R2.5.9：深色样式四色任选（0黑 1白 2黄 3红）*/
    uint8_t  cbg, cmon, cday, clun, cgrid, chol, ctoday, cyi, cji;
    uint8_t  cedge;       /* R2.6.0：月/日大字描边色 0黑 1白 2黄 3红 */
    int32_t  tz_s;        /* 时区偏移秒（东为正）：SNTP 的真 UTC 加它才等于页面口径的墙上日期 */
    /* R2.6.1：天气（页面 fetch Open-Meteo 后推给设备；设备只存+渲染，无 TLS）。 */
    uint8_t  w_on;        /* 1 = 日历大字下方画天气行 */
    int16_t  w_temp;      /* 温度 ×10（如 255=25.5℃ / -55=-5.5℃），范围限 -400..600 */
    uint8_t  w_code;      /* WMO weather code 0..99 */
    uint32_t w_ts;        /* 拉取时刻（wall epoch 秒），供页面判断是否过期 */
    /* R2.7.0：15 天逐日预报。页面 fetch Open-Meteo daily 后推给设备。
       w_date0 = 首日 yyyymmdd（如 20261214），w_n = 有效天数（<=15）。
       w_lo/w_hi = 每天最低/最高温×10；w_dcode = 每天 WMO code。
       数组下标 0 对应 w_date0，逐日 +1（跨月由渲染侧按日期匹配）。 */
    uint32_t w_date0;
    uint8_t  w_n;
    int16_t  w_lo[15];
    int16_t  w_hi[15];
    uint8_t  w_dcode[15];
    /* R3.1.0：设备自主拉天气的经纬度（度×1e7，如北京 399000000/1164000000）。
       默认北京；页面配置后落 NVS。w_on 仍作天气行总开关。 */
    int32_t  w_lat_e7;
    int32_t  w_lon_e7;
    /* R3.2.0：最近一次天气拉取状态。0=成功/正常；3 未连 STA；4 未校时；
       5 请求/解析失败。随配置持久化，开机就能反映上一次的结果。 */
    uint8_t  w_fail;
} s_cal;

#define MOINK_WDAYS 15

/* 已成功上屏的天号（epoch 天）。落 NVS（cal_day）：跨复位 / 掉电仍有效。它只回答
   「今天刷过没有」，不回答「屏上此刻挂着什么」—— 后者在掉电 / 复位 / OTA 重启之后是
   未知的（墨水屏双稳态，不上电也保留旧图），所以开机那一次不许拿它否决回屏（R1.5.3①）。 */
static int32_t s_shown_day = -1;

/* 本次开机尝试过上屏的天号，只在 RAM 里。挡的是 idle_monitor_task 每秒一次的 catchup：
   画失败不再烧天号（R1.5.3②）之后，没有这道闸就会对着一块坏屏每秒重刷。 */
static int32_t s_try_day = -1;

/* 本次开机「知不知道屏上挂着什么」。掉电 / 复位 / OTA 重启后是不知道的（双稳态留旧图），
   而上屏成功一次之后就知道了 —— 后面每一次补刷（校时成功、页面推日期、存配置）都要沿用
   这个答案，不能各自判断。开机时往往还没校上时（RTC 回 1970，无从判断今天），真正把日期
   追平的是校时之后的那一次补刷，所以这个判定必须活到那一步。 */
static bool s_screen_unknown;

/* 没校上时不许「不带定时器就睡死」：退避阶梯 1 h 起、每失败一次翻倍、12 h 封顶。
   计数器走 RTC 内存（跨深睡有效），刚掉电重上电时它是随机值，用之前一律夹到上界。 */
#define NTP_RETRY_BASE_S    3600
#define NTP_RETRY_MAX_S     43200
#define NTP_RETRY_MAX_SHIFT 4               /* 1h<<4 = 16 h，早已过封顶，阶梯到此 */
RTC_DATA_ATTR static uint8_t s_ntp_fail;

static nvs_handle_t s_nvs;
static bool s_nvs_ok;

static int today_num(int32_t *out);
static int calendar_show(int async);
/* R3.1.0：calendar_sntp_run 校时成功后会调天气拉取，其定义在本文稍后，先声明。 */
int calendar_weather_auto(int force);
/* R3.2.1：天气一律在独立大栈任务里跑（TLS + 绘制不能压在调用者栈上），先声明。 */
static int weather_start(int force, int wait);

/* ---------- NVS ---------- */

static void persist_cfg(void)
{
    if (!s_nvs_ok) return;
    nvs_set_u8(s_nvs, "cal_on", s_cal.on);
    nvs_set_u32(s_nvs, "cal_tod_s", s_cal.tod_s);
    nvs_set_u8(s_nvs, "cal_lang", s_cal.lang);
    nvs_set_u8(s_nvs, "cal_style", s_cal.style);
    nvs_set_u8(s_nvs, "cal_ts", s_cal.ts);
    nvs_set_u8(s_nvs, "cal_tc", s_cal.tc);
    nvs_set_u8(s_nvs, "cal_hc", s_cal.hc);
    nvs_set_u8(s_nvs, "cal_ys", s_cal.ys);
    nvs_set_u8(s_nvs, "cal_yc", s_cal.yc);
    nvs_set_u8(s_nvs, "cal_ycen", s_cal.ycen);
    /* R2.5.9 四色任选 */
    nvs_set_u8(s_nvs, "cal_cbg",    s_cal.cbg);
    nvs_set_u8(s_nvs, "cal_cmon",   s_cal.cmon);
    nvs_set_u8(s_nvs, "cal_cday",   s_cal.cday);
    nvs_set_u8(s_nvs, "cal_clun",   s_cal.clun);
    nvs_set_u8(s_nvs, "cal_cgrid",  s_cal.cgrid);
    nvs_set_u8(s_nvs, "cal_chol",   s_cal.chol);
    nvs_set_u8(s_nvs, "cal_ctoday", s_cal.ctoday);
    nvs_set_u8(s_nvs, "cal_cyi",    s_cal.cyi);
    nvs_set_u8(s_nvs, "cal_cji",    s_cal.cji);
    nvs_set_u8(s_nvs, "cal_cedge",  s_cal.cedge);
    nvs_set_i32(s_nvs, "cal_tz", s_cal.tz_s);
    /* R2.6.1 天气 */
    nvs_set_u8(s_nvs, "cal_won",   s_cal.w_on);
    nvs_set_i16(s_nvs, "cal_wtemp", s_cal.w_temp);
    nvs_set_u8(s_nvs, "cal_wcode", s_cal.w_code);
    nvs_set_u32(s_nvs, "cal_wts",  s_cal.w_ts);
    /* R3.1.0 设备自主天气经纬度 */
    nvs_set_i32(s_nvs, "cal_wlat", s_cal.w_lat_e7);
    nvs_set_i32(s_nvs, "cal_wlon", s_cal.w_lon_e7);
    /* R3.2.0 天气拉取状态 */
    nvs_set_u8(s_nvs, "cal_wfail", s_cal.w_fail);
    /* R2.7.0：15 天预报整块存（date0 + n + lo/hi/code 三段），一条 blob 搞定 */
    {
        struct {
            uint32_t date0;
            uint8_t  n;
            uint8_t  pad[3];
            int16_t  lo[MOINK_WDAYS];
            int16_t  hi[MOINK_WDAYS];
            uint8_t  code[MOINK_WDAYS];
        } b;
        memset(&b, 0, sizeof(b));
        b.date0 = s_cal.w_date0; b.n = s_cal.w_n;
        memcpy(b.lo, s_cal.w_lo, sizeof(b.lo));
        memcpy(b.hi, s_cal.w_hi, sizeof(b.hi));
        memcpy(b.code, s_cal.w_dcode, sizeof(b.code));
        nvs_set_blob(s_nvs, "cal_w15", &b, sizeof(b));
    }
    nvs_commit(s_nvs);
}

static void persist_day(void)
{
    if (!s_nvs_ok) return;
    nvs_set_i32(s_nvs, "cal_day", s_shown_day);
    nvs_commit(s_nvs);
}

void calendar_init(void)
{
    s_cal.on = 1;      /* R3.3.0：默认自动换日（页面已去掉开关） */
    s_cal.tod_s = CAL_TOD_DEFAULT_S;
    s_cal.lang = CAL_LANG_ZH;
    s_cal.style = CAL_STYLE_NEO;               /* R2.5.9：默认新深色大字样式 */
    s_cal.ts = 1; s_cal.tc = 0; s_cal.hc = 0;
    s_cal.ys = 1; s_cal.yc = 0; s_cal.ycen = 0;
    s_cal.cbg = 0; s_cal.cmon = 3; s_cal.cday = 2; s_cal.clun = 1;
    s_cal.cgrid = 1; s_cal.chol = 3; s_cal.ctoday = 1;
    s_cal.cyi = 2; s_cal.cji = 3; s_cal.cedge = 1;
    s_cal.tz_s = CAL_TZ_DEFAULT_S;
    /* R2.6.1 天气：默认关，等页面首次推送/配置后开启 */
    s_cal.w_on = 1;    /* R3.3.0：默认显示天气（页面已去掉开关） */
    s_cal.w_temp = 0; s_cal.w_code = 0; s_cal.w_ts = 0;
    /* R3.1.0 默认北京经纬度（度×1e7） */
    s_cal.w_lat_e7 = 399000000;
    s_cal.w_lon_e7 = 1164000000;
    /* R2.7.0：15 天预报默认空 */
    s_cal.w_date0 = 0; s_cal.w_n = 0;
    memset(s_cal.w_lo, 0, sizeof(s_cal.w_lo));
    memset(s_cal.w_hi, 0, sizeof(s_cal.w_hi));
    memset(s_cal.w_dcode, 0, sizeof(s_cal.w_dcode));

    if (nvs_open(NVS_NS, NVS_READWRITE, &s_nvs) != ESP_OK) {
        ESP_LOGW(TAG, "nvs open failed; calendar disabled");
        return;
    }
    s_nvs_ok = true;

    uint8_t u8;
    if (nvs_get_u8(s_nvs, "cal_on", &u8) == ESP_OK) s_cal.on = u8 ? 1 : 0;
    if (nvs_get_u8(s_nvs, "cal_lang", &u8) == ESP_OK)
        s_cal.lang = (u8 == CAL_LANG_EN) ? CAL_LANG_EN : CAL_LANG_ZH;
    if (nvs_get_u8(s_nvs, "cal_style", &u8) == ESP_OK)
        s_cal.style = (u8 < CAL_STYLE_N) ? u8 : CAL_STYLE_NEO;
    /* R2.5.9 一次性迁移：页面早已删除样式选择，NVS 里的 0 只可能是旧版默认
       （暖纸）。升到本版统一切到新深色大字样式并写回，用户无需重存设置。 */
    if (s_cal.style == CAL_STYLE_WARM && s_nvs_ok) {
        s_cal.style = CAL_STYLE_NEO;
        nvs_set_u8(s_nvs, "cal_style", s_cal.style);
        nvs_commit(s_nvs);
    }
    if (nvs_get_u8(s_nvs, "cal_ts", &u8) == ESP_OK)   s_cal.ts   = (u8 <= 2) ? u8 : 1;
    if (nvs_get_u8(s_nvs, "cal_tc", &u8) == ESP_OK)   s_cal.tc   = (u8 <= 2) ? u8 : 0;
    if (nvs_get_u8(s_nvs, "cal_hc", &u8) == ESP_OK)   s_cal.hc   = (u8 <= 2) ? u8 : 0;
    if (nvs_get_u8(s_nvs, "cal_ys", &u8) == ESP_OK)   s_cal.ys   = (u8 <= 2) ? u8 : 1;
    if (nvs_get_u8(s_nvs, "cal_yc", &u8) == ESP_OK)   s_cal.yc   = (u8 <= 2) ? u8 : 0;
    if (nvs_get_u8(s_nvs, "cal_ycen", &u8) == ESP_OK) s_cal.ycen = u8 ? 1 : 0;
    /* R2.5.9 四色任选（0..3），未存过 = 参考图默认 */
    if (nvs_get_u8(s_nvs, "cal_cbg",    &u8) == ESP_OK) s_cal.cbg    = (u8 <= 3) ? u8 : 0;
    if (nvs_get_u8(s_nvs, "cal_cmon",   &u8) == ESP_OK) s_cal.cmon   = (u8 <= 3) ? u8 : 3;
    if (nvs_get_u8(s_nvs, "cal_cday",   &u8) == ESP_OK) s_cal.cday   = (u8 <= 3) ? u8 : 2;
    if (nvs_get_u8(s_nvs, "cal_clun",   &u8) == ESP_OK) s_cal.clun   = (u8 <= 3) ? u8 : 1;
    if (nvs_get_u8(s_nvs, "cal_cgrid",  &u8) == ESP_OK) s_cal.cgrid  = (u8 <= 3) ? u8 : 1;
    if (nvs_get_u8(s_nvs, "cal_chol",   &u8) == ESP_OK) s_cal.chol   = (u8 <= 3) ? u8 : 3;
    if (nvs_get_u8(s_nvs, "cal_ctoday", &u8) == ESP_OK) s_cal.ctoday = (u8 <= 3) ? u8 : 1;
    if (nvs_get_u8(s_nvs, "cal_cyi",    &u8) == ESP_OK) s_cal.cyi    = (u8 <= 3) ? u8 : 2;
    if (nvs_get_u8(s_nvs, "cal_cji",    &u8) == ESP_OK) s_cal.cji    = (u8 <= 3) ? u8 : 3;
    if (nvs_get_u8(s_nvs, "cal_cedge",  &u8) == ESP_OK) s_cal.cedge  = (u8 <= 3) ? u8 : 1;
    /* R2.6.1 天气回读 */
    if (nvs_get_u8(s_nvs, "cal_won", &u8) == ESP_OK) s_cal.w_on = u8 ? 1 : 0;
    int16_t i16;
    if (nvs_get_i16(s_nvs, "cal_wtemp", &i16) == ESP_OK && i16 >= -400 && i16 <= 600)
        s_cal.w_temp = i16;
    if (nvs_get_u8(s_nvs, "cal_wcode", &u8) == ESP_OK) s_cal.w_code = u8;
    uint32_t v;
    if (nvs_get_u32(s_nvs, "cal_wts", &v) == ESP_OK) s_cal.w_ts = v;
    /* R3.1.0 经纬度回读（度×1e7），限合理范围 */
    int32_t lat, lon;
    if (nvs_get_i32(s_nvs, "cal_wlat", &lat) == ESP_OK &&
        lat >= -900000000 && lat <= 900000000) s_cal.w_lat_e7 = lat;
    if (nvs_get_i32(s_nvs, "cal_wlon", &lon) == ESP_OK &&
        lon >= -1800000000 && lon <= 1800000000) s_cal.w_lon_e7 = lon;
    /* R3.2.0 天气拉取状态回读 */
    if (nvs_get_u8(s_nvs, "cal_wfail", &u8) == ESP_OK) s_cal.w_fail = u8;
    /* R2.7.0：15 天预报回读 */
    {
        struct {
            uint32_t date0;
            uint8_t  n;
            uint8_t  pad[3];
            int16_t  lo[MOINK_WDAYS];
            int16_t  hi[MOINK_WDAYS];
            uint8_t  code[MOINK_WDAYS];
        } b;
        size_t blen = sizeof(b);
        if (nvs_get_blob(s_nvs, "cal_w15", &b, &blen) == ESP_OK && blen == sizeof(b)) {
            if (b.n <= MOINK_WDAYS) {
                s_cal.w_date0 = b.date0; s_cal.w_n = b.n;
                memcpy(s_cal.w_lo, b.lo, sizeof(b.lo));
                memcpy(s_cal.w_hi, b.hi, sizeof(b.hi));
                memcpy(s_cal.w_dcode, b.code, sizeof(b.code));
            }
        }
    }
    if (nvs_get_u32(s_nvs, "cal_tod_s", &v) == ESP_OK && v <= CAL_TOD_MAX_S)
        s_cal.tod_s = v;
    int32_t dv;
    if (nvs_get_i32(s_nvs, "cal_day", &dv) == ESP_OK) s_shown_day = dv;
    int32_t tz;
    if (nvs_get_i32(s_nvs, "cal_tz", &tz) == ESP_OK &&
        tz >= -CAL_TZ_MAX_S && tz <= CAL_TZ_MAX_S)
        s_cal.tz_s = tz;

    /* 互斥的开机兜底：R1.5.1 及更早允许两个同时开（谁后显示谁盖掉对方），升到本版
       第一次开机时按「日历开着 = 屏幕归日历管」保留日历、关掉轮播。carousel_init()
       在本函数之前跑完，所以这里读到的是已加载的轮播状态。 */
    if (s_cal.on && carousel_switch_on()) {
        carousel_set_off();
        ESP_LOGW(TAG, "calendar and carousel were both on; carousel turned off");
    }
    if (s_cal.on && rss_on()) {
        rss_set_off();
        ESP_LOGW(TAG, "calendar and rss were both on; rss turned off");
    }

    int y, mo, d, hh, mm, ss, wd;
    if (calendar_today(&y, &mo, &d, &hh, &mm, &ss, &wd)) {
        /* 这里只加载配置：屏和帧缓冲还没就绪。今天没上过屏的话，由 main.c 在
           frame_init() 之后调 calendar_boot_catchup() 补刷（方案 B）。 */
        ESP_LOGI(TAG, "on=%u tod=%lus lang=%u style=%u  wall=%04d-%02d-%02d %02d:%02d:%02d wd=%d next_in=%lus",
                 s_cal.on, (unsigned long)s_cal.tod_s, (unsigned)s_cal.lang,
                 (unsigned)s_cal.style,
                 y, mo, d, hh, mm, ss, wd,
                 (unsigned long)calendar_next_in_s());
    } else {
        ESP_LOGW(TAG, "on=%u tod=%lus lang=%u style=%u  wall clock NOT synced (等页面推日期，日历暂不参与定时)",
                 s_cal.on, (unsigned long)s_cal.tod_s, (unsigned)s_cal.lang,
                 (unsigned)s_cal.style);
    }
}

/* ---------- 墙上时间 ---------- */

/* 取 RTC 走时的「伪 UTC 秒」（页面口径：本地日历读数当 UTC 打包）。 */
static int wall_epoch(int64_t *out)
{
    struct timeval tv;
    if (gettimeofday(&tv, NULL) != 0) return 0;
    *out = (int64_t)tv.tv_sec;
    return 1;
}

int calendar_clock_synced(void)
{
    int64_t now;
    if (!wall_epoch(&now)) return 0;
    return (now >= CAL_MIN_EPOCH && now <= CAL_MAX_EPOCH) ? 1 : 0;
}

int calendar_today(int *y, int *mo, int *d, int *hh, int *mm, int *ss, int *wd)
{
    int64_t now;
    if (!wall_epoch(&now) || now < CAL_MIN_EPOCH || now > CAL_MAX_EPOCH) return 0;
    time_t t = (time_t)now;
    struct tm g;
    if (gmtime_r(&t, &g) == NULL) return 0;
    if (y)  *y  = g.tm_year + 1900;
    if (mo) *mo = g.tm_mon + 1;
    if (d)  *d  = g.tm_mday;
    if (hh) *hh = g.tm_hour;
    if (mm) *mm = g.tm_min;
    if (ss) *ss = g.tm_sec;
    if (wd) *wd = g.tm_wday;                 /* 0 = 周日，与页面日历表一致 */
    return 1;
}

uint32_t calendar_next_in_s(void)
{
    if (!s_cal.on) return 0;
    int64_t now;
    if (!wall_epoch(&now) || now < CAL_MIN_EPOCH || now > CAL_MAX_EPOCH) {
        /* 时钟不可信时绝不拿 1970 上屏 —— 但也不能因此就「不参与定时」而睡死（R1.5.3③）：
           有 STA 出口就按退避窗口再醒一次去校时，1 h 起、每失败一次翻倍、12 h 封顶。
           没有出口才真返回 0（醒了也白醒）。 */
        const moink_settings_t *st = settings_get();
        if (!st->sta_enable || !st->sta_ssid[0]) return 0;
        uint8_t n = s_ntp_fail > NTP_RETRY_MAX_SHIFT ? NTP_RETRY_MAX_SHIFT : s_ntp_fail;
        uint32_t win = NTP_RETRY_BASE_S << n;
        return win > NTP_RETRY_MAX_S ? NTP_RETRY_MAX_S : win;
    }

    int32_t day = (int32_t)(now / SECONDS_OF_DAY);
    int32_t sod = (int32_t)(now % SECONDS_OF_DAY);
    if (day == s_shown_day)                  /* 今天已经刷过了 */
        return (uint32_t)(SECONDS_OF_DAY - sod + (int32_t)s_cal.tod_s);
    if (sod < (int32_t)s_cal.tod_s)
        return (uint32_t)((int32_t)s_cal.tod_s - sod);
    return 1;                                /* 已过换日时刻且今天还没刷 */
}

/* 今天的 epoch 天号；时钟不可信返回 0。 */
static int today_num(int32_t *out)
{
    int64_t now;
    if (!wall_epoch(&now) || now < CAL_MIN_EPOCH || now > CAL_MAX_EPOCH) return 0;
    *out = (int32_t)(now / SECONDS_OF_DAY);
    return 1;
}

/* frame_task 还没创建时（开机早期），补刷必须**当场刷完才返回**：异步入口只是把画好的
   帧交给显示任务并记上「今天已上屏」，可那时任务还不存在 —— 那一帧永远上不了屏，而
   NVS 里的天号已经烧掉，这一天再也不会重试。R1.5.7② 的 frame_pending_display() 护栏
   正是为它设的，代价是「换日那一拍」被拦着不许早睡，落回正常启动、开热点、把整段空闲
   窗口烧完（L5 实测 196 秒）。R1.5.8 于是把这一拍改成同步：刷完即睡。
   闸门由 main.c 掌管：定时自醒分支起 SNTP 之前拉起来（校完时那次补刷走的是同一条路），
   frame_task 创建前落下去；之后的 HTTP / 后台任务照旧异步，不把应答挂 15~25 秒。 */
static int s_display_sync;
void calendar_display_sync(int on) { s_display_sync = on ? 1 : 0; }

/* 方案 B：日历开着 + 时钟可用 + 今天该刷 → 补刷当天。
   三个入口共用：开机（帧缓冲就绪后）、页面推来日期、换日时刻到点而设备正醒着。
   force = 「屏上此刻挂着什么未知」（掉电 / 复位 / OTA 重启），此时不许拿
   s_shown_day 当理由不回屏（R1.5.3①）；s_try_day 保证一次开机最多试一次，
   失败也不被同一个清醒窗口里的 catchup 重试刷爆。 */
static void catchup_today(int force)
{
    if (!s_cal.on) return;
    int32_t today;
    if (!today_num(&today)) return;
    if (s_try_day == today) return;
    if (!force && s_shown_day == today) return;
    ESP_LOGI(TAG, "day %ld %s on panel, catching up", (long)today,
             force ? "content unknown" : "missing");
    (void)calendar_show(!s_display_sync);
}

void calendar_boot_catchup(int screen_unknown)
{
    s_screen_unknown = screen_unknown != 0;
    catchup_today(s_screen_unknown);
}
void calendar_awake_tick(void)                 { catchup_today(0); }

int calendar_on(void) { return s_cal.on; }

/* 互斥副作用：相册轮播被打开 → 日历让出这块屏。只改配置，不动屏、不清帧，
   用户随时可以再打开日历（那时轮到轮播被关）。 */
int calendar_set_off(void)
{
    if (!s_cal.on) return 0;
    s_cal.on = 0;
    persist_cfg();
    ESP_LOGW(TAG, "calendar turned off (相册轮播开启，同一块屏只能有一个主人)");
    return 1;
}

/* ---------- SNTP 自动校时（R1.5.2，P3） ----------
 *
 * 为什么必须自己算：lwip 的默认 sntp_sync_time() 是 weak 的，它把**真 UTC** 直接
 * settimeofday 进系统 —— 本项目的口径却是「把手机屏幕上的日期当 UTC 打包」（见文件头），
 * 两者差一个时区。所以这里覆盖它，把页面告知的偏移加回去，屏上日期才和手机一致。
 */

#define NTP_SERVER_PRIMARY  "ntp.aliyun.com"
#define NTP_SERVER_FALLBACK "cn.pool.ntp.org"
#define NTP_IP_WAIT_MS      10000   /* 等 STA 拿到 IP */
#define NTP_REPLY_MS        12000   /* 单台服务器的应答预算（含随机启动延时 + DNS） */
#define NTP_MIN_AGE_S       43200   /* 距上次校时至少 12 小时才再校（12h < 每天一次自醒） */

/* 上次校时成功的单调时刻：RTC 内存，跨深睡有效、掉电归 0 —— 归 0 正是我们要的：
   掉电后 RTC 内存没了、时钟也是 1970，那次开机一定会被判定需要校时。 */
RTC_DATA_ATTR static uint32_t s_sntp_at_s;
static volatile bool s_sntp_done;

void sntp_sync_time(struct timeval *tv)
{
    int64_t wall = (int64_t)tv->tv_sec + s_cal.tz_s;
    if (wall < CAL_MIN_EPOCH || wall > CAL_MAX_EPOCH) {
        ESP_LOGW(TAG, "sntp reply out of date window (%lld), ignored", (long long)wall);
        return;
    }
    struct timeval w = { .tv_sec = (time_t)wall, .tv_usec = tv->tv_usec };
    if (settimeofday(&w, NULL) != 0) {
        ESP_LOGW(TAG, "sntp settimeofday failed");
        return;
    }
    /* weak 默认实现里这两步是它自己做的，覆盖后得自己补上。 */
    esp_sntp_set_sync_status(SNTP_SYNC_STATUS_COMPLETED);
    s_sntp_done = true;
    ESP_LOGI(TAG, "sntp: utc %lld + tz %llds -> wall %lld",
             (long long)tv->tv_sec, (long long)s_cal.tz_s, (long long)wall);
}

int calendar_sntp_needed(void)
{
    if (!s_cal.on) return 0;                       /* 日历没开，校了也没人用 */
    const moink_settings_t *st = settings_get();
    if (!st->sta_enable || !st->sta_ssid[0]) return 0;   /* 没有互联网出口 */
    if (!calendar_clock_synced()) return 1;               /* 掉电后 1970：非校不可 */
    return (power_mono_s() - s_sntp_at_s >= NTP_MIN_AGE_S) ? 1 : 0;
}

static int sntp_try(const char *server)
{
    s_sntp_done = false;
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_set_sync_mode(SNTP_SYNC_MODE_IMMED);
    esp_sntp_setservername(0, server);
    esp_sntp_init();
    for (int waited = 0; waited < NTP_REPLY_MS && !s_sntp_done; waited += 200) {
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    esp_sntp_stop();
    if (!s_sntp_done) ESP_LOGW(TAG, "sntp: %s silent within %d ms", server, NTP_REPLY_MS);
    return s_sntp_done ? 1 : 0;
}

void calendar_sntp_run(void)
{
    for (int waited = 0; waited < NTP_IP_WAIT_MS && !netif_sta_up(); waited += 200) {
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    if (!netif_sta_up()) {
        ESP_LOGW(TAG, "sntp: STA still has no IP after %d ms, clock untouched", NTP_IP_WAIT_MS);
        s_ntp_fail++;
        return;
    }
    if (!sntp_try(NTP_SERVER_PRIMARY) && !sntp_try(NTP_SERVER_FALLBACK)) {
        s_ntp_fail++;
        return;
    }

    s_ntp_fail = 0;             /* 校上了，退避阶梯从头再来 */
    s_sntp_at_s = power_mono_s();
    int y, mo, d, hh, mm, ss, wd;
    if (calendar_today(&y, &mo, &d, &hh, &mm, &ss, &wd)) {
        ESP_LOGI(TAG, "sntp: wall = %04d-%02d-%02d %02d:%02d (next_in=%lus)",
                 y, mo, d, hh, mm, (unsigned long)calendar_next_in_s());
    }
    /* 校完顺手检查「今天是不是还没上屏」：掉电重装 + 已过换日时刻 这种组合靠这一步补。 */
    catchup_today(s_screen_unknown);

    /* R3.1.0：校时成功 = 时钟可信 + STA 已连，正是设备自主拉天气的窗口。
       这里同步拉（阻塞几秒），确保定时自醒路径在回睡前拿到天气；内部按 6h 周期
       + 失败退避判定，未到期会立即跳过。天气变化会再触发一次日历重绘。 */
    if (s_cal.w_on && s_cal.on) (void)weather_start(0, 1);   /* R3.2.1：大栈任务 + 等待 */
}

static void sntp_task(void *arg)
{
    (void)arg;
    calendar_sntp_run();
    vTaskDelete(NULL);
}

void calendar_sntp_autostart(void)
{
    if (!calendar_sntp_needed()) return;
    /* R3.2.1：3072 → 8192。校时任务里还要跑「校完补刷当天」的整屏绘制（帧缓冲画
       一帧的栈开销按 4096 预算设计），原来 3KB 撑不住。 */
    if (xTaskCreate(sntp_task, "sntp", 8192, NULL, 3, NULL) != pdPASS) {
        ESP_LOGW(TAG, "sntp task not created (heap?), clock untouched");
    }
}

/* ---------------- R3.1.0 设备自主天气 ---------------- */

void calendar_weather_cfg(int *on, int32_t *lat_e7, int32_t *lon_e7)
{
    if (on) *on = s_cal.w_on;
    if (lat_e7) *lat_e7 = s_cal.w_lat_e7;
    if (lon_e7) *lon_e7 = s_cal.w_lon_e7;
}

int calendar_weather_set_cfg(int on, int32_t lat_e7, int32_t lon_e7)
{
    int changed = 0;
    if (on >= 0) {
        uint8_t nv = on ? 1 : 0;
        if (nv != s_cal.w_on) { s_cal.w_on = nv; changed = 1; }
    }
    if (lat_e7 >= -900000000 && lat_e7 <= 900000000 && lat_e7 != s_cal.w_lat_e7) {
        s_cal.w_lat_e7 = lat_e7; changed = 1;
    }
    if (lon_e7 >= -1800000000 && lon_e7 <= 1800000000 && lon_e7 != s_cal.w_lon_e7) {
        s_cal.w_lon_e7 = lon_e7; changed = 1;
    }
    if (changed) persist_cfg();
    return changed;
}

/* R3.5.0：换日这一拍顺序拉天气时，禁止 weather_apply / weather_set_fail 各自再刷屏
   —— 那时 frame_task 还没创建，calendar_show(1) 会排队却没人消费；拉完由调用方
   calendar_boot_tick() 统一刷一次带新天气的日历。 */
static volatile int s_weather_no_repaint;

/* 把抓到的 15 天数组写进 s_cal + 持久化 + 重绘。返回 1=有变化。
   force_apply=1 时即使数据一样也重绘（手动刷新场景）。 */
static int weather_apply(const weather_forecast_t *f, int force_apply)
{
    int changed = 0;
    if (f->date0 != s_cal.w_date0) { s_cal.w_date0 = f->date0; changed = 1; }
    if (f->n != s_cal.w_n) { s_cal.w_n = f->n; changed = 1; }
    int n = f->n > MOINK_WDAYS ? MOINK_WDAYS : f->n;
    for (int i = 0; i < n; i++) {
        if (s_cal.w_dcode[i] != f->code[i]) { s_cal.w_dcode[i] = f->code[i]; changed = 1; }
        if (s_cal.w_lo[i] != f->lo[i]) { s_cal.w_lo[i] = f->lo[i]; changed = 1; }
        if (s_cal.w_hi[i] != f->hi[i]) { s_cal.w_hi[i] = f->hi[i]; changed = 1; }
    }
    if (n > 0) {
        s_cal.w_code = s_cal.w_dcode[0];
        int16_t mid = (int16_t)((s_cal.w_lo[0] + s_cal.w_hi[0]) / 2);
        if (mid != s_cal.w_temp) { s_cal.w_temp = mid; changed = 1; }
    }
    /* R3.5.0：拉取时刻也算一次变化 —— 即使预报数据跟昨天一模一样，「更新于 HH:MM」
       也要刷新并落 NVS。旧代码只改内存里的 w_ts、却因 changed==0 直接 return，既不落盘
       也不重绘，用户看到的就是「日历换了日子、天气那行一动不动」。
       R3.5.1：w_ts 变化只落盘（下次日历重绘时带上新时刻），**不单独触发整屏重绘** ——
       否则每次天气拉取（校时 12h / 换日 / 手动 fetch）都会为「仅时间戳变化」再刷一次
       15~25 秒的墨水屏，多个来源叠加会把 frame_task 的刷屏队列塞满、拖慢页面预览请求。
       只有预报数据真变（changed）或显式 force_apply 才重绘。 */
    int64_t now = 0;
    int ts_changed = 0;
    if (wall_epoch(&now) && (uint32_t)now != s_cal.w_ts) { s_cal.w_ts = (uint32_t)now; ts_changed = 1; }
    if (!changed && !force_apply) {
        if (ts_changed) persist_cfg();   /* 只更新时间戳，落盘即可，不刷屏 */
        return 0;
    }
    persist_cfg();
    if (!s_weather_no_repaint && s_cal.on && calendar_clock_synced()) (void)calendar_show(1);
    return 1;
}

/* R3.2.0：记录天气拉取结果状态；变化时持久化并（天气开着时）重绘一次，
   让「获取失败 / 更新于 HH:MM」尽快上屏。code: 0 成功，3/4/5 各类失败。 */
static void weather_set_fail(uint8_t code)
{
    if (s_cal.w_fail == code) return;
    s_cal.w_fail = code;
    persist_cfg();
    if (!s_weather_no_repaint && s_cal.on && calendar_clock_synced()) (void)calendar_show(1);
}

int calendar_weather_auto(int force)
{
    if (!s_cal.w_on) return -1;                    /* 天气没开 */
    if (!s_cal.on) return -2;                      /* 日历没开，没处显示 */
    if (!netif_sta_up()) { weather_set_fail(3); return -3; }        /* STA 没连 */
    if (!calendar_clock_synced()) { weather_set_fail(4); return -4; } /* 时钟没校 */

    weather_loc_t loc = { .lat_e7 = s_cal.w_lat_e7, .lon_e7 = s_cal.w_lon_e7 };
    uint32_t now = power_mono_s();
    if (!force && !weather_due(now)) return 1;     /* 未到更新周期，跳过（非错误） */

    weather_forecast_t f;
    memset(&f, 0, sizeof(f));
    if (!weather_fetch(&loc, &f)) {
        weather_mark_failure(now);
        weather_set_fail(5);
        return -5;
    }
    weather_mark_success(now);
    weather_apply(&f, force);
    weather_set_fail(0);                           /* 成功：清除失败标志 */
    return 0;
}

/* R3.2.1：天气 = TLS 握手（堆上走 mbedtls）+ 1.5KB 报文 + 失败时立刻整屏重绘，
   必须在独立大栈任务里跑。R3.2.0 在 calendar_sntp_run 里直接调 calendar_weather_auto：
   校时任务栈只有 3072 字节，叠加 TLS 与 weather_set_fail → calendar_show 的帧缓冲
   绘制直接栈溢出（CANARY 复位）→ 设备几秒一重启，热点连上就断。 */
#define WEATHER_TASK_STACK    14336
#define WEATHER_SYNC_WAIT_MS  60000

static volatile int s_wx_busy;
static SemaphoreHandle_t s_wx_sem;

/* arg：bit0 = force（忽略 6h 周期），bit1 = 调用者等它跑完 */
static void weather_job(void *arg)
{
    int flags = (int)(intptr_t)arg;
    int r = calendar_weather_auto((flags & 1) ? 1 : 0);
    ESP_LOGI(TAG, "weather %s result=%d", (flags & 1) ? "force" : "auto", r);
    s_wx_busy = 0;
    if ((flags & 2) && s_wx_sem) xSemaphoreGive(s_wx_sem);
    vTaskDelete(NULL);
}

/* 起一次天气任务（同一时刻只跑一个）。wait=1 时阻塞到跑完或超时：
   调用方只付出信号量等待，TLS 与绘制都在 14KB 任务里。返回 0 = 已起任务。 */
static int weather_start(int force, int wait)
{
    if (s_wx_busy) return -1;
    int flags = (force ? 1 : 0) | (wait ? 2 : 0);
    if (wait && !s_wx_sem) s_wx_sem = xSemaphoreCreateBinary();
    /* R3.5.1：wait 前先 drain 掉上一次超时遗留的 give（二值信号量残留会让本次
       xSemaphoreTake 立即返回、误以为天气任务已跑完）。 */
    if (wait && s_wx_sem) xSemaphoreTake(s_wx_sem, 0);
    s_wx_busy = 1;
    if (xTaskCreate(weather_job, "weather", WEATHER_TASK_STACK,
                    (void *)(intptr_t)flags, 3, NULL) != pdPASS) {
        ESP_LOGW(TAG, "weather task not created (heap?)");
        s_wx_busy = 0;
        return -1;
    }
    if (wait && s_wx_sem) {
        if (xSemaphoreTake(s_wx_sem, pdMS_TO_TICKS(WEATHER_SYNC_WAIT_MS)) != pdTRUE)
            ESP_LOGW(TAG, "weather job unfinished after %d ms", WEATHER_SYNC_WAIT_MS);
    }
    return 0;
}

void calendar_weather_autostart(void)
{
    if (!s_cal.w_on || !s_cal.on) return;
    if (!netif_sta_up()) return;
    if (!weather_due(power_mono_s())) return;
    (void)weather_start(0, 0);
}

/* R3.5.0：换日时刻「每天拉一次天气」——与日历同一拍。
   旧版天气只在「校时成功」「正常启动」两处按 6h due 拉；换日 tick 做完就回深睡、
   根本不拉天气，于是出现「日历换了日子、天气那行一动不动」。这里在换日那一拍
   显式联网 force 拉一次，抑制 weather_apply/fail 各自刷屏，拉完由调用方
   calendar_boot_tick() 统一刷一次带新天气的日历（只刷一遍屏，省电）。
   返回 0=已拉到（数据入 s_cal），非 0=跳过/失败（日历照常刷旧天气/失败提示）。 */
int calendar_weather_daily_tick(void)
{
    int r = 0;
    if (!s_cal.w_on || !s_cal.on) return -1;

    /* 当天已成功拉过就跳过：校时那步（每 12h）成功时已拉一次，w_ts 是今天的话
       不必在换日拍重复联网。这样「每天至少一次」且大多数日子换日拍零开销。 */
    int32_t today = 0;
    if (s_cal.w_ts > 0 && today_num(&today) &&
        (int32_t)(s_cal.w_ts / SECONDS_OF_DAY) == today) return 1;

    s_weather_no_repaint = 1;       /* 本拍所有天气变化都不各自刷屏，统一交给 boot_tick */
    do {
        /* 换日 tick 默认不起 WiFi；这里临时起一次（幂等）+ 等 STA 拿 IP。 */
        netif_ap_init();
        for (int waited = 0; waited < NTP_IP_WAIT_MS && !netif_sta_up(); waited += 200) {
            vTaskDelay(pdMS_TO_TICKS(200));
        }
        if (!netif_sta_up()) { weather_set_fail(3); r = -3; break; }
        /* 时钟不可信就没法拉（Open-Meteo 按日期取数）；换日拍若还没校时，补一次。 */
        if (!calendar_clock_synced()) {
            if (calendar_sntp_needed()) calendar_sntp_run();
            if (!calendar_clock_synced()) { weather_set_fail(4); r = -4; break; }
        }
        (void)weather_start(1, 1);  /* force=1 忽略 6h due；wait=1 同步等结果入 s_cal */
        r = 0;
    } while (0);
    s_weather_no_repaint = 0;
    return r;
}

/* 渲染并上屏当天日历。0 = 成功。天号只在成功时记（R1.5.3②），失败留给下一次开机重试。 */
static int calendar_show(int async)
{
    int y, mo, d, hh, mm, ss, wd;
    if (!calendar_today(&y, &mo, &d, &hh, &mm, &ss, &wd)) return -1;

    int64_t now = 0;
    (void)wall_epoch(&now);
    s_try_day = (int32_t)(now / SECONDS_OF_DAY);

    cal_date_t date = { .year = y, .month = mo, .day = d, .wday = wd,
                        .lang = s_cal.lang, .style = s_cal.style,
                        .w_on = s_cal.w_on, .w_temp = s_cal.w_temp, .w_code = s_cal.w_code,
                        .w_date0 = s_cal.w_date0, .w_n = s_cal.w_n,
                        .w_lo = s_cal.w_lo, .w_hi = s_cal.w_hi, .w_dcode = s_cal.w_dcode,
                        .w_ts = s_cal.w_ts, .w_fail = s_cal.w_fail };
    cal_style_t st = { .ts = s_cal.ts, .tc = s_cal.tc, .hc = s_cal.hc,
                       .ys = s_cal.ys, .yc = s_cal.yc, .ycen = s_cal.ycen,
                       .bg = s_cal.cbg, .mon = s_cal.cmon, .day = s_cal.cday,
                       .lun = s_cal.clun, .grid = s_cal.cgrid, .hol = s_cal.chol,
                       .today = s_cal.ctoday, .yi = s_cal.cyi, .ji = s_cal.cji,
                       .edge = s_cal.cedge };
    cal_face_set_style(&st);
    int r = async ? frame_render_queue(EPD_CAL_W, EPD_CAL_H, cal_face_draw, &date)
                  : frame_render_display(EPD_CAL_W, EPD_CAL_H, cal_face_draw, &date);

    if (r == 0) {
        s_shown_day = (int32_t)(now / SECONDS_OF_DAY);
        s_screen_unknown = false;   /* 从这一刻起，屏上挂着的就是当天日历 */
        persist_day();          /* 落 NVS：复位 / 掉电后仍知道今天刷过没有 */
        ESP_LOGI(TAG, "calendar %04d-%02d-%02d displayed (%s)", y, mo, d,
                 async ? "queued" : "now");
    } else {
        /* 偶发的 EPD busy / 排队失败烧掉天号 = 这一天从此不再补，所以要留着下次试。
           同一个清醒窗口里的重复尝试由 s_try_day 挡住。 */
        ESP_LOGW(TAG, "calendar %04d-%02d-%02d draw/display failed, day left open",
                 y, mo, d);
    }
    return r;
}

int calendar_boot_tick(void) { return calendar_show(0); }

/* 按键「日历显示今天」动作：无条件按当前配置重刷（异步排队，不挂调用方）。
   calendar_show 是 static，这里给 keys.c 一个明确入口，避免借用 display_sync 闸门
   （那个闸门只改变 catchup 的同步/异步，并且会被「今天已刷过」挡住）。 */
int calendar_show_today_async(void) { return calendar_show(1); }

/* ---------- 请求体 / 参数解析（与 main.c、carousel.c 同一套路） ---------- */

static int kv_int(const char *qs, const char *key, int *out)
{
    size_t klen = strlen(key);
    const char *p = qs;
    while (p && *p) {
        const char *amp = strchr(p, '&');
        size_t seg = amp ? (size_t)(amp - p) : strlen(p);
        if (seg > klen && strncmp(p, key, klen) == 0 && p[klen] == '=') {
            *out = atoi(p + klen + 1);
            return 1;
        }
        p = amp ? amp + 1 : NULL;
    }
    return 0;
}

/* R2.7.0：从 query string 取逗号分隔的整数串，解进 int 数组，返回实际个数。
   用于 15 天天气数组（c/lo/hi）。最多读 cap 个，多余的忽略。 */
static int kv_csv(const char *qs, const char *key, int *out, int cap)
{
    size_t klen = strlen(key);
    const char *p = qs;
    while (p && *p) {
        const char *amp = strchr(p, '&');
        size_t seg = amp ? (size_t)(amp - p) : strlen(p);
        if (seg > klen && strncmp(p, key, klen) == 0 && p[klen] == '=') {
            const char *v = p + klen + 1, *end = amp ? amp : p + seg;
            int n = 0;
            while (v < end && n < cap) {
                /* 跳到本段数字起点 */ 
                char *next = NULL;
                long x = strtol(v, &next, 10);
                if (next == v) { if (*v) v++; continue; }
                out[n++] = (int)x;
                v = next;
                while (v < end && *v == ',') v++;
            }
            return n;
        }
        p = amp ? amp + 1 : NULL;
    }
    return 0;
}

/* 64 位版：秒级时间戳过 2038 就会翻负，int 解析必须换成这个。 */
static int kv_ll(const char *qs, const char *key, long long *out)
{
    size_t klen = strlen(key);
    const char *p = qs;
    while (p && *p) {
        const char *amp = strchr(p, '&');
        size_t seg = amp ? (size_t)(amp - p) : strlen(p);
        if (seg > klen && strncmp(p, key, klen) == 0 && p[klen] == '=') {
            *out = strtoll(p + klen + 1, NULL, 10);
            return 1;
        }
        p = amp ? amp + 1 : NULL;
    }
    return 0;
}

static void read_body(httpd_req_t *req, char *buf, size_t n)
{
    size_t len = req->content_len;
    size_t cap = (len > n - 1) ? n - 1 : len;
    size_t got = 0;
    while (got < len) {
        if (got < cap) {
            int k = httpd_req_recv(req, buf + got, cap - got);
            if (k <= 0) break;
            got += (size_t)k;
        } else {
            char sink[32];
            int k = httpd_req_recv(req, sink, sizeof(sink));
            if (k <= 0) break;
            got += (size_t)k;
        }
    }
    size_t kept = (got < cap) ? got : cap;
    buf[kept] = '\0';
}

/* 统一的日期状态应答：页面据此回显「今天是几号 / 下次几点改」。
 * car_off 只在 /api/calendar/cfg 的成功应答里为 1（= 这次保存顺手关掉了相册轮播），
 * 其他应答恒为 0，字段本身始终存在，页面不必分辨新旧固件。 */
static void reply_state_ex(httpd_req_t *req, int car_off)
{
    int y = 0, mo = 0, d = 0, hh = 0, mm = 0, ss = 0, wd = 0;
    int synced = calendar_today(&y, &mo, &d, &hh, &mm, &ss, &wd);
    int64_t now = 0;
    if (!synced || !wall_epoch(&now)) now = 0;

    char buf[1536];
    int n = snprintf(buf, sizeof(buf),
        "{\"synced\":%d,\"t\":%lld,\"y\":%d,\"m\":%d,\"d\":%d,"
        "\"hh\":%d,\"mm\":%d,\"ss\":%d,\"wd\":%d,"
        "\"on\":%u,\"tod_s\":%lu,\"lang\":%u,\"style\":%u,"
        "\"ts\":%u,\"tc\":%u,\"hc\":%u,\"ys\":%u,\"yc\":%u,\"ycen\":%u,"
        "\"cbg\":%u,\"cmon\":%u,\"cday\":%u,\"clun\":%u,"
        "\"cgrid\":%u,\"chol\":%u,\"ctoday\":%u,\"cyi\":%u,\"cji\":%u,\"cedge\":%u,"
        "\"shown_day\":%ld,\"next_in_s\":%lu,"
        "\"tz_min\":%ld,\"sntp_at\":%lu,\"mono\":%lu,"
        "\"ntp_try\":%u,\"car_off\":%d,"
        "\"w_on\":%u,\"w_temp\":%d,\"w_code\":%u,\"w_ts\":%lu,"
        "\"w_lo\":%d,\"w_hi\":%d,\"w_date0\":%lu,\"w_n\":%u,"
        "\"w_lat\":%ld,\"w_lon\":%ld,\"w_age\":%lu,\"sta\":%u,\"w_fail\":%u,\"w15\":\"",
        synced ? 1 : 0, (long long)now, y, mo, d, hh, mm, ss, wd,
        (unsigned)s_cal.on, (unsigned long)s_cal.tod_s, (unsigned)s_cal.lang,
        (unsigned)s_cal.style,
        (unsigned)s_cal.ts, (unsigned)s_cal.tc, (unsigned)s_cal.hc,
        (unsigned)s_cal.ys, (unsigned)s_cal.yc, (unsigned)s_cal.ycen,
        (unsigned)s_cal.cbg, (unsigned)s_cal.cmon, (unsigned)s_cal.cday,
        (unsigned)s_cal.clun, (unsigned)s_cal.cgrid, (unsigned)s_cal.chol,
        (unsigned)s_cal.ctoday, (unsigned)s_cal.cyi, (unsigned)s_cal.cji,
        (unsigned)s_cal.cedge,
        (long)s_shown_day,
        (unsigned long)calendar_next_in_s(),
        (long)(s_cal.tz_s / 60), (unsigned long)s_sntp_at_s,
        (unsigned long)power_mono_s(), (unsigned)s_ntp_fail, car_off,
        (unsigned)s_cal.w_on, (int)s_cal.w_temp, (unsigned)s_cal.w_code,
        (unsigned long)s_cal.w_ts,
        (int)s_cal.w_lo[0], (int)s_cal.w_hi[0],
        (unsigned long)s_cal.w_date0, (unsigned)s_cal.w_n,
        (long)s_cal.w_lat_e7, (long)s_cal.w_lon_e7,
        (unsigned long)weather_age_s(power_mono_s()), netif_sta_up() ? 1 : 0,
        (unsigned)s_cal.w_fail);
    if (n < 0 || n >= (int)sizeof(buf)) n = (int)strlen(buf);
    /* R3.1.0：把 15 天数组打包成紧凑串 "date0|code,code,..|lo,..|hi,.."，
       供页面回读后重建预览（页面不再自己 fetch Open-Meteo）。 */
    {
        size_t used = strlen(buf);
        size_t cap = sizeof(buf) - used;
        char *p = buf + used;
        int w = snprintf(p, cap, "%lu", (unsigned long)s_cal.w_date0);
        if (w > 0) p += w;
        for (int i = 0; i < (int)s_cal.w_n && i < MOINK_WDAYS && (size_t)(p - buf) < sizeof(buf) - 40; i++) {
            w = snprintf(p, sizeof(buf) - (size_t)(p - buf), ",%u", (unsigned)s_cal.w_dcode[i]);
            if (w <= 0) break;
            p += w;
        }
        w = snprintf(p, sizeof(buf) - (size_t)(p - buf), "|");
        if (w > 0) p += w;
        for (int i = 0; i < (int)s_cal.w_n && i < MOINK_WDAYS && (size_t)(p - buf) < sizeof(buf) - 40; i++) {
            w = snprintf(p, sizeof(buf) - (size_t)(p - buf), "%s%d", i ? "," : "", (int)s_cal.w_lo[i]);
            if (w <= 0) break;
            p += w;
        }
        w = snprintf(p, sizeof(buf) - (size_t)(p - buf), "|");
        if (w > 0) p += w;
        for (int i = 0; i < (int)s_cal.w_n && i < MOINK_WDAYS && (size_t)(p - buf) < sizeof(buf) - 40; i++) {
            w = snprintf(p, sizeof(buf) - (size_t)(p - buf), "%s%d", i ? "," : "", (int)s_cal.w_hi[i]);
            if (w <= 0) break;
            p += w;
        }
        strcat(buf, "\"}");
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, buf, strlen(buf));
}

static void reply_state(httpd_req_t *req) { reply_state_ex(req, 0); }

/* ---------------- GET /api/time ---------------- */

static esp_err_t time_get_handler(httpd_req_t *req)
{
    power_activity();
    reply_state(req);
    return ESP_OK;
}

/* ---------------- POST /api/time  t=秒（页面按本地日历读数打包的伪 UTC 秒）
 *                     tz_min=分钟（可选，东为正）：页面顺带告知手机时区，供 SNTP 换算
 * -------------------------------------------------------------------------- */

static esp_err_t time_post_handler(httpd_req_t *req)
{
    power_activity();

    char body[64];
    read_body(req, body, sizeof(body));

    long long t;
    if (!kv_ll(body, "t", &t)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "missing t");
        return ESP_OK;
    }
    if (t < (long long)CAL_MIN_EPOCH || t > (long long)CAL_MAX_EPOCH) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad time");
        return ESP_OK;
    }

    /* 时区偏移越界时只忽略它、不拒绝日期：屏上日期对不对比时区对不对重要得多。 */
    int tzmin;
    if (kv_int(body, "tz_min", &tzmin)) {
        if (tzmin >= -(CAL_TZ_MAX_S / 60) && tzmin <= CAL_TZ_MAX_S / 60) {
            s_cal.tz_s = (int32_t)tzmin * 60;
            persist_cfg();
        } else {
            ESP_LOGW(TAG, "tz_min=%d out of range, kept %lds", tzmin, (long)s_cal.tz_s);
        }
    }

    struct timeval tv = { .tv_sec = (time_t)t, .tv_usec = 0 };
    if (settimeofday(&tv, NULL) != 0) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "clock set failed");
        return ESP_OK;
    }
    ESP_LOGI(TAG, "wall clock set to %lld (from page, tz=%lds)", t, (long)s_cal.tz_s);
    catchup_today(s_screen_unknown);
    reply_state(req);
    return ESP_OK;
}

/* R2.5.0：样式档位越界钳到合法区间（页面也做同样 clamp，两边不能漂）。 */
static uint8_t clamp_style(int v, int max)
{
    if (v < 0) return 0;
    if (v > max) return (uint8_t)max;
    return (uint8_t)v;
}

/* ------- POST /api/calendar/cfg  on=0|1 & tod_s=秒 & lang=0中|1英 & style=0..CAL_STYLE_N-1
 *        & ts/tc/hc/ys/yc=0..2 & ycen=0|1 ------- */

static esp_err_t cfg_handler(httpd_req_t *req)
{
    power_activity();

    char body[128];
    read_body(req, body, sizeof(body));

    int v, changed = 0, face_changed = 0;
    int was_on = s_cal.on;
    if (kv_int(body, "on", &v)) {
        uint8_t nv = v ? 1 : 0;
        if (nv != s_cal.on) { s_cal.on = nv; changed = 1; }
    }
    if (kv_int(body, "tod_s", &v)) {
        if (v < 0 || v > CAL_TOD_MAX_S) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad tod_s");
            return ESP_OK;
        }
        if ((uint32_t)v != s_cal.tod_s) {
            s_cal.tod_s = (uint32_t)v;
            /* 时刻改了：当天若已刷过就保持，未刷过则按新时刻重新判到期（next_in 自算）。 */
            changed = 1;
        }
    }
    if (kv_int(body, "lang", &v)) {
        uint8_t nv = (v == CAL_LANG_EN) ? CAL_LANG_EN : CAL_LANG_ZH;
        if (nv != s_cal.lang) { s_cal.lang = nv; changed = 1; face_changed = 1; }
    }
    if (kv_int(body, "style", &v)) {
        uint8_t nv = (v >= 0 && v < CAL_STYLE_N) ? (uint8_t)v : CAL_STYLE_WARM;
        if (nv != s_cal.style) { s_cal.style = nv; changed = 1; face_changed = 1; }
    }
    /* R2.5.0 整屏自定义档位：任一变化都算版面变化，立刻重刷当天。 */
    if (kv_int(body, "ts", &v)) {
        uint8_t nv = clamp_style(v, 2);
        if (nv != s_cal.ts) { s_cal.ts = nv; changed = 1; face_changed = 1; }
    }
    if (kv_int(body, "tc", &v)) {
        uint8_t nv = clamp_style(v, 2);
        if (nv != s_cal.tc) { s_cal.tc = nv; changed = 1; face_changed = 1; }
    }
    if (kv_int(body, "hc", &v)) {
        uint8_t nv = clamp_style(v, 2);
        if (nv != s_cal.hc) { s_cal.hc = nv; changed = 1; face_changed = 1; }
    }
    if (kv_int(body, "ys", &v)) {
        uint8_t nv = clamp_style(v, 2);
        if (nv != s_cal.ys) { s_cal.ys = nv; changed = 1; face_changed = 1; }
    }
    if (kv_int(body, "yc", &v)) {
        uint8_t nv = clamp_style(v, 2);
        if (nv != s_cal.yc) { s_cal.yc = nv; changed = 1; face_changed = 1; }
    }
    if (kv_int(body, "ycen", &v)) {
        uint8_t nv = clamp_style(v, 1);
        if (nv != s_cal.ycen) { s_cal.ycen = nv; changed = 1; face_changed = 1; }
    }
    /* R2.5.9 深色样式四色任选（0黑 1白 2黄 3红） */
    static const struct { const char *k; uint8_t *f; uint8_t def; } CKEYS[] = {
        { "cbg",    &s_cal.cbg,    0 },
        { "cmon",   &s_cal.cmon,   3 },
        { "cday",   &s_cal.cday,   2 },
        { "clun",   &s_cal.clun,   1 },
        { "cgrid",  &s_cal.cgrid,  1 },
        { "chol",   &s_cal.chol,   3 },
        { "ctoday", &s_cal.ctoday, 1 },
        { "cyi",    &s_cal.cyi,    2 },
        { "cji",    &s_cal.cji,    3 },
        { "cedge",  &s_cal.cedge,  1 },
    };
    for (size_t ci = 0; ci < sizeof(CKEYS) / sizeof(CKEYS[0]); ci++) {
        if (kv_int(body, CKEYS[ci].k, &v)) {
            uint8_t nv = (v >= 0 && v <= 3) ? (uint8_t)v : CKEYS[ci].def;
            if (nv != *CKEYS[ci].f) { *CKEYS[ci].f = nv; changed = 1; face_changed = 1; }
        }
    }
    /* 互斥（R1.5.2）：日历被打开 → 相册轮播让出这块屏，谁后开谁赢。这个副作用要算
       一次变更，否则「日历本身没改、只为了夺回屏幕而点保存」会被 400 no changes 挡掉。 */
    int car_off = 0;
    if (s_cal.on) car_off = carousel_set_off();
    if (car_off) changed = 1;
    if (s_cal.on && rss_set_off()) changed = 1;   /* R3.2.0：日历开启 → RSS 让出屏幕 */

    if (!changed) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no changes");
        return ESP_OK;
    }
    persist_cfg();
    /* 换语言 / 换样式立刻看得见；刚开启日历也立刻把当天刷上屏（方案 B：
       日历开着 = 屏幕归日历管）。都是异步排队，不挂 HTTP 应答。
       turned_on 走强制重刷而不是 catchup_today：轮播可能正占着屏，开日历就得夺回来，
       哪怕 cal_day 已经记着「今天刷过」。 */
    int turned_on = s_cal.on && !was_on;
    if ((face_changed || turned_on) && s_cal.on) (void)calendar_show(1);
    else catchup_today(s_screen_unknown);
    reply_state_ex(req, car_off);
    return ESP_OK;
}

/* ---------------- POST /api/calendar/weather  页面推天气 ----------------
 * 页面用浏览器 fetch Open-Meteo（CORS）拿到 daily 预报后推给设备；
 * 设备只存 NVS + 渲染，不跑 TLS（C3 无 PSRAM，彻底规避握手内存峰值）。
 * R2.7.0 body（15 天逐日）：
 *   on=0|1 & d=yyyymmdd(首日) & c=code,code,... & lo=temp*10,... & hi=temp*10,...
 * 兼容 R2.6.1 单日：仍接受 t=温度×10（作今日温度），c=单值（作今日 code）。
 * 天气变化立刻重刷当天。 */

static esp_err_t weather_handler(httpd_req_t *req)
{
    power_activity();

    char body[512];
    read_body(req, body, sizeof(body));

    int v, changed = 0;
    if (kv_int(body, "on", &v)) {
        uint8_t nv = v ? 1 : 0;
        if (nv != s_cal.w_on) { s_cal.w_on = nv; changed = 1; }
    }
    /* R3.1.0：设备自主天气的经纬度（页面按度×1e7 推整数 wlat/wlon）。 */
    if (kv_int(body, "wlat", &v) && v >= -900000000 && v <= 900000000) {
        if (v != s_cal.w_lat_e7) { s_cal.w_lat_e7 = v; changed = 1; }
    }
    if (kv_int(body, "wlon", &v) && v >= -1800000000 && v <= 1800000000) {
        if (v != s_cal.w_lon_e7) { s_cal.w_lon_e7 = v; changed = 1; }
    }
    /* R3.1.0：页面点「让设备立即自己拉一次」——只置标记，稍后在任务里做（不挂 HTTP）。 */
    int do_fetch = 0;
    if (kv_int(body, "fetch", &v) && v) do_fetch = 1;

    /* R2.7.0：15 天数组。三串各自解析，长度取最小的一致值。 */
    int codes[MOINK_WDAYS], lo[MOINK_WDAYS], hi[MOINK_WDAYS];
    int nc = kv_csv(body, "c", codes, MOINK_WDAYS);
    int nl = kv_csv(body, "lo", lo, MOINK_WDAYS);
    int nh = kv_csv(body, "hi", hi, MOINK_WDAYS);
    int v2;
    if (kv_int(body, "d", &v2) && v2 >= 20200101 && v2 <= 20991231) {
        if ((uint32_t)v2 != s_cal.w_date0) { s_cal.w_date0 = (uint32_t)v2; changed = 1; }
    }
    if (nc > 0) {
        int n = nc;
        if (nl > 0 && nl < n) n = nl;
        if (nh > 0 && nh < n) n = nh;
        if (n > MOINK_WDAYS) n = MOINK_WDAYS;
        if (n != (int)s_cal.w_n) { s_cal.w_n = (uint8_t)n; changed = 1; }
        for (int i = 0; i < n; i++) {
            int cc = (codes[i] >= 0 && codes[i] <= 99) ? codes[i] : 0;
            int a = lo[i], b = hi[i];
            if (a < -400 || a > 600) a = 0;
            if (b < -400 || b > 600) b = 0;
            if (s_cal.w_dcode[i] != (uint8_t)cc) { s_cal.w_dcode[i] = (uint8_t)cc; changed = 1; }
            if (s_cal.w_lo[i] != (int16_t)a) { s_cal.w_lo[i] = (int16_t)a; changed = 1; }
            if (s_cal.w_hi[i] != (int16_t)b) { s_cal.w_hi[i] = (int16_t)b; changed = 1; }
        }
        /* 今日（下标 0）同步到旧字段，供顶部天气行与 /api/time 回显复用。 */
        s_cal.w_code = s_cal.w_dcode[0];
        /* 顶部今日温度用最低/最高的中间值近似（今日温口感），兼容旧字段语义。 */
        int16_t mid = (int16_t)((s_cal.w_lo[0] + s_cal.w_hi[0]) / 2);
        if (mid != s_cal.w_temp) { s_cal.w_temp = mid; changed = 1; }
    } else {
        /* 兼容旧版单日推送 */
        if (kv_int(body, "t", &v)) {
            if (v < -400 || v > 600) v = 0;
            if ((int16_t)v != s_cal.w_temp) { s_cal.w_temp = (int16_t)v; changed = 1; }
        }
        if (kv_int(body, "c", &v)) {
            uint8_t nv = (v >= 0 && v <= 99) ? (uint8_t)v : 0;
            if (nv != s_cal.w_code) { s_cal.w_code = nv; changed = 1; }
        }
    }
    if (changed) {
        int64_t now = 0;
        if (wall_epoch(&now)) s_cal.w_ts = (uint32_t)now;
        persist_cfg();
        /* 日历开着且时钟可用就重刷当天，让天气立刻上屏（异步，不挂 HTTP 应答）。 */
        if (s_cal.on && calendar_clock_synced()) (void)calendar_show(1);
    }
    reply_state(req);
    /* R3.1.0：页面让设备自己立即拉一次天气 —— 起一次性后台任务（含网络等待，
       不能挂在 HTTP 应答里）。强制模式忽略 6h 周期。 */
    if (do_fetch) (void)weather_start(1, 0);
    return ESP_OK;
}

/* ---------------- POST /api/calendar/show  立刻把当天日历上屏 ---------------- */

static esp_err_t show_handler(httpd_req_t *req)
{
    power_activity();

    if (!calendar_clock_synced()) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "clock not set");
        return ESP_OK;
    }
    /* 异步：15~25 秒的整屏刷新不能挂在 HTTP 应答上。 */
    if (calendar_show(1) != 0) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "draw failed");
        return ESP_OK;
    }
    reply_state(req);
    return ESP_OK;
}

/* ---------------- GET /api/calendar/preview  真实帧预览（R3.1.0） ----------------
 * 用当前日历配置渲染一帧到帧缓冲（不上屏、不排队），再分块回传原始 2bpp。
 * 页面用与轮播帧相同的解码口径把它画成彩色 PNG，做到所见即所得。
 * 未校时/日历关着时：回 400，页面回退到 JS 模拟预览。 */
static esp_err_t preview_handler(httpd_req_t *req)
{
    power_activity();
    if (!calendar_clock_synced()) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "clock not set");
        return ESP_OK;
    }
    int y, mo, d, hh, mm, ss, wd;
    if (!calendar_today(&y, &mo, &d, &hh, &mm, &ss, &wd)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no date");
        return ESP_OK;
    }
    cal_date_t date = { .year = y, .month = mo, .day = d, .wday = wd,
                        .lang = s_cal.lang, .style = s_cal.style,
                        .w_on = s_cal.w_on, .w_temp = s_cal.w_temp, .w_code = s_cal.w_code,
                        .w_date0 = s_cal.w_date0, .w_n = s_cal.w_n,
                        .w_lo = s_cal.w_lo, .w_hi = s_cal.w_hi, .w_dcode = s_cal.w_dcode,
                        .w_ts = s_cal.w_ts, .w_fail = s_cal.w_fail };
    cal_style_t st = { .ts = s_cal.ts, .tc = s_cal.tc, .hc = s_cal.hc,
                       .ys = s_cal.ys, .yc = s_cal.yc, .ycen = s_cal.ycen,
                       .bg = s_cal.cbg, .mon = s_cal.cmon, .day = s_cal.cday,
                       .lun = s_cal.clun, .grid = s_cal.cgrid, .hol = s_cal.chol,
                       .today = s_cal.ctoday, .yi = s_cal.cyi, .ji = s_cal.cji,
                       .edge = s_cal.cedge };
    cal_face_set_style(&st);
    if (frame_snapshot_render(EPD_CAL_W, EPD_CAL_H, cal_face_draw, &date) != 0) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "render failed");
        return ESP_OK;
    }
    uint8_t *fb = frame_buf();
    size_t len = frame_buf_len();
    if (!fb || len == 0) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no buffer");
        return ESP_OK;
    }
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    /* 帧缓冲前 EPD_CAL_W/4*EPD_CAL_H 字节即本帧（800x600 档前部同构）。分块发送，
       避免单次大缓冲；httpd 任务串行处理请求，chunk 静态缓冲无并发。 */
    size_t n = (size_t)(EPD_CAL_W / 4) * EPD_CAL_H;
    if (n > len) n = len;
    static uint8_t chunk[4096];
    size_t off = 0;
    while (off < n) {
        size_t k = n - off;
        if (k > sizeof(chunk)) k = sizeof(chunk);
        memcpy(chunk, fb + off, k);
        if (httpd_resp_send_chunk(req, (const char *)chunk, k) != ESP_OK) return ESP_FAIL;
        off += k;
    }
    return httpd_resp_send_chunk(req, NULL, 0);
}

/* ---------- 路由注册 ---------- */

void calendar_register(httpd_handle_t server)
{
    static const httpd_uri_t URIS[] = {
        { .uri = "/api/time",           .method = HTTP_GET,  .handler = time_get_handler },
        { .uri = "/api/time",           .method = HTTP_POST, .handler = time_post_handler },
        { .uri = "/api/calendar/cfg",   .method = HTTP_POST, .handler = cfg_handler },
        { .uri = "/api/calendar/weather", .method = HTTP_POST, .handler = weather_handler },
        { .uri = "/api/calendar/show",  .method = HTTP_POST, .handler = show_handler },
        { .uri = "/api/calendar/preview", .method = HTTP_GET, .handler = preview_handler },
    };
    for (size_t i = 0; i < sizeof(URIS) / sizeof(URIS[0]); i++) {
        if (httpd_register_uri_handler(server, &URIS[i]) != ESP_OK)
            ESP_LOGW(TAG, "register %s failed", URIS[i].uri);
    }
}
