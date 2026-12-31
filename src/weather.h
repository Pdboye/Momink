#ifndef MOINK_WEATHER_H
#define MOINK_WEATHER_H

#include <stdint.h>
#include <stdbool.h>

/*
 * 设备自主天气（R3.1.0）
 *
 * 设备自己用 STA 走 HTTPS 拉 Open-Meteo daily 预报（免 key），解析后交给
 * calendar 写 NVS + 重绘日历。全程不需要手机参与。
 *
 * 为什么不 gzip：daily 15 天 CSV 仅约 300 字节，直接收；gzip Inflater 的
 * 字典状态在 C3（无 PSRAM）上是内存峰值源，能省则省。
 * CSV 行格式：YYYY-MM-DD,code,tmax,tmin （见 Open-Meteo format=csv）。
 */

#define WEATHER_DAYS_MAX 15

/* 抓取结果（逐日，下标 0 = 首日）。tmax/tmin 单位 0.1℃。 */
typedef struct {
    uint32_t date0;                       /* 首日 yyyymmdd */
    uint8_t  n;                           /* 有效天数 <= WEATHER_DAYS_MAX */
    uint8_t  code[WEATHER_DAYS_MAX];      /* WMO weather code 0..99 */
    int16_t  lo[WEATHER_DAYS_MAX];        /* 最低温 ×10 */
    int16_t  hi[WEATHER_DAYS_MAX];        /* 最高温 ×10 */
} weather_forecast_t;

/* 经纬度：E7 定点（度 × 1e7），与 EPD / Open-Meteo 通用。 */
typedef struct {
    int32_t lat_e7;
    int32_t lon_e7;
} weather_loc_t;

/* 初始化（目前仅清零内部状态，幂等）。 */
void weather_init(void);

/* 是否需要抓取：调用方已确认 STA 拿到 IP、时钟可信后调用。
   已按 6h 周期 + 失败退避判定；手动强制拉取由调用方直接跳过本判断。 */
bool weather_due(uint32_t now_mono);

/* 阻塞式抓取一次（内部自带连接/应答超时，最坏约 15~20 秒）。
   要求调用前 WiFi STA 已起且拿到 IP。成功返回 true 并填充 out。 */
bool weather_fetch(const weather_loc_t *loc, weather_forecast_t *out);

/* 抓取失败时记录退避起点（now_mono）。 */
void weather_mark_failure(uint32_t now_mono);

/* 抓取成功后复位退避、记录成功时刻（now_mono）。 */
void weather_mark_success(uint32_t now_mono);

/* 距上次成功的单调秒数（未成功过返回一个很大的值）。 */
uint32_t weather_age_s(uint32_t now_mono);

#endif /* MOINK_WEATHER_H */
