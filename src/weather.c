#include "weather.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>

#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"

static const char *TAG = "weather";

/* Open-Meteo daily CSV（免 key）。timezone=auto 让 Open-Meteo 按经纬度给出当地日历日，
   与固件「墙上日期」口径一致。forecast_days=15 固定 15 天。 */
#define WEATHER_URL_FMT \
    "https://api.open-meteo.com/v1/forecast" \
    "?latitude=%d.%07d&longitude=%d.%07d" \
    "&daily=weather_code,temperature_2m_max,temperature_2m_min" \
    "&forecast_days=15&timezone=auto&format=csv"

#define WEATHER_BODY_MAX 1536      /* 15 行 CSV 约 300B，留足余量；栈上分配 */
#define WEATHER_TIMEOUT_MS 15000

/* 更新周期 6h；失败退避 5min，逐次翻倍到 2h。均走 RTC 内存，跨深睡有效。 */
#define WEATHER_UPDATE_S    (6u * 60u * 60u)
#define WEATHER_RETRY_BASE  (5u * 60u)
#define WEATHER_RETRY_MAX   (2u * 60u * 60u)

RTC_DATA_ATTR static uint32_t s_ok_mono;      /* 上次成功拉取的单调秒（掉电归 0） */
RTC_DATA_ATTR static uint32_t s_fail_mono;    /* 上次失败的单调秒 */
RTC_DATA_ATTR static uint8_t  s_fail_shift;   /* 失败退避指数 */

/* 跨深睡的单调秒由 power_mono_s() 提供；weather 模块不直接依赖 power，避免循环，
   由调用方把 now_mono 传进来。 */

void weather_init(void)
{
    /* 状态在 RTC 内存里，掉电由 IDF 清零；这里不主动清，保留跨深睡的周期记录。 */
}

uint32_t weather_age_s(uint32_t now_mono)
{
    if (s_ok_mono == 0 || now_mono < s_ok_mono) return 0xffffffffu;
    return now_mono - s_ok_mono;
}

bool weather_due(uint32_t now_mono)
{
    if (s_ok_mono == 0 || now_mono < s_ok_mono) return true;   /* 从未拉过 / 掉电复位 */
    /* 失败退避优先：失败后按阶梯等，未到点不重试。 */
    if (s_fail_mono != 0 && now_mono >= s_fail_mono) {
        uint32_t win = WEATHER_RETRY_BASE << (s_fail_shift > 5 ? 5 : s_fail_shift);
        if (win > WEATHER_RETRY_MAX) win = WEATHER_RETRY_MAX;
        if (now_mono - s_fail_mono < win) return false;
    }
    return (now_mono - s_ok_mono) >= WEATHER_UPDATE_S;
}

void weather_mark_success(uint32_t now_mono)
{
    s_ok_mono = now_mono;
    s_fail_mono = 0;
    s_fail_shift = 0;
}

void weather_mark_failure(uint32_t now_mono)
{
    s_fail_mono = now_mono;
    if (s_fail_shift < 5) s_fail_shift++;
}

/* ---------- HTTP ---------- */

typedef struct {
    char   body[WEATHER_BODY_MAX];
    size_t len;
    bool   too_large;
} weather_http_body_t;

static esp_err_t on_http_data(esp_http_client_event_t *ev)
{
    if (!ev || ev->event_id != HTTP_EVENT_ON_DATA || !ev->data || ev->data_len <= 0 ||
        !ev->user_data) return ESP_OK;
    weather_http_body_t *b = (weather_http_body_t *)ev->user_data;
    size_t n = (size_t)ev->data_len;
    if (b->too_large || n > sizeof(b->body) - b->len) {
        b->too_large = true;
        return ESP_FAIL;
    }
    memcpy(b->body + b->len, ev->data, n);
    b->len += n;
    return ESP_OK;
}

/* 把 e7 定点（度×1e7）拆成整数部分和小数 7 位。经度可能为负（西经），此处目标市场
   东经为主，但保留符号处理。 */
static void split_e7(int32_t e7, int *whole, int *frac)
{
    bool neg = e7 < 0;
    int32_t a = neg ? -e7 : e7;
    if (neg) a = -a; /* 保留负号到 whole，URL 里 "-x.yyyyyyy" 合法 */
    *whole = (int)(a / 10000000);
    *frac  = (int)(a % 10000000);
}

/* ---------- CSV 解析 ---------- */

/* 跳过表头：定位第一个以 "2020..2099-" 开头的行。 */
static char *find_first_data_row(char *body, size_t len)
{
    body[len] = '\0';
    char *p = body;
    while (p && *p) {
        char *eol = strchr(p, '\n');
        /* 数据行首四位是年份数字，且第 5 位是 '-'。 */
        if (isdigit((unsigned char)p[0]) && isdigit((unsigned char)p[1]) &&
            isdigit((unsigned char)p[2]) && isdigit((unsigned char)p[3]) && p[4] == '-') {
            return p;
        }
        if (!eol) break;
        p = eol + 1;
    }
    return NULL;
}

/* 解析 "YYYY-MM-DD" -> yyyymmdd。 */
static uint32_t parse_ymd(const char *s)
{
    int y = atoi(s);
    int mo = atoi(s + 5);
    int d = atoi(s + 8);
    if (y < 2020 || y > 2099 || mo < 1 || mo > 12 || d < 1 || d > 31) return 0;
    return (uint32_t)(y * 10000 + mo * 100 + d);
}

/* 解析温度字符串（可负、可小数）为 ×10 整数。避免用 atof（省 newlib 浮点）。 */
static int parse_t10(const char *s)
{
    bool neg = false;
    if (*s == '-') { neg = true; s++; }
    int whole = 0;
    while (isdigit((unsigned char)*s)) { whole = whole * 10 + (*s - '0'); s++; }
    int tenth = 0;
    if (*s == '.' || *s == ',') {
        s++;
        if (isdigit((unsigned char)*s)) { tenth = *s - '0'; s++; } /* 只取 1 位小数 → ×10 */
    }
    int v = whole * 10 + tenth;
    return neg ? -v : v;
}

/*
 * 抓一次天气并解析；成功通过 out 返回。
 * 返回 true = 拿到 >=1 天有效数据。
 */
bool weather_fetch(const weather_loc_t *loc, weather_forecast_t *out)
{
    if (!loc || !out) return false;
    int wlat, flat, wlon, flon;
    split_e7(loc->lat_e7, &wlat, &flat);
    split_e7(loc->lon_e7, &wlon, &flon);

    char url[256];
    int n = snprintf(url, sizeof(url), WEATHER_URL_FMT,
                     wlat, flat, wlon, flon);
    if (n <= 0 || (size_t)n >= sizeof(url)) return false;

    /* R3.2.1：1.5KB 报文缓冲从栈挪到静态区。weather_fetch 的调用者里有校时任务
       （3072B 栈）与主任务（3584B 栈），栈上再放 1.5KB + mbedtls 握手必溢出 ——
       这就是 R3.2.0「热点连上几秒就断」的根因（栈溢出 canary 复位）。
       上层已用 s_wx_busy 串行化，单实例静态安全。 */
    static weather_http_body_t body;
    memset(&body, 0, sizeof(body));
    /* R3.2.2：不挂证书包（esp-x509-crt-bundle 在本 IDF 构建验签恒失败，-141），
       配合 CONFIG_ESP_TLS_SKIP_SERVER_CERT_VERIFY 直连 HTTPS。 */
    esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = WEATHER_TIMEOUT_MS,
        .disable_auto_redirect = false,
        .event_handler = on_http_data,
        .user_data = &body,
        .method = HTTP_METHOD_GET,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        ESP_LOGW(TAG, "http init failed (heap?)");
        return false;
    }
    /* 明确不要 gzip：省 C3 内存峰值。 */
    esp_http_client_set_header(client, "Accept-Encoding", "identity");
    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    if (err != ESP_OK || status != 200 || body.too_large || body.len == 0) {
        ESP_LOGW(TAG, "fetch failed: %s http=%d bytes=%u",
                 esp_err_to_name(err), status, (unsigned)body.len);
        return false;
    }

    char *row = find_first_data_row(body.body, body.len);
    if (!row) {
        ESP_LOGW(TAG, "no data row in CSV");
        return false;
    }

    weather_forecast_t f;
    memset(&f, 0, sizeof(f));
    uint32_t first = 0;
    int count = 0;
    /* 逐行：date,code,tmax,tmin。日期升序，w_date0 取第一行。 */
    char *p = row;
    while (p && *p && count < WEATHER_DAYS_MAX) {
        char *eol = strchr(p, '\n');
        if (eol) *eol = '\0';
        /* 去掉行尾 \r */
        size_t l = strlen(p);
        if (l && p[l - 1] == '\r') p[l - 1] = '\0';

        char *c1 = strchr(p, ',');
        char *c2 = c1 ? strchr(c1 + 1, ',') : NULL;
        char *c3 = c2 ? strchr(c2 + 1, ',') : NULL;
        if (c1 && c2 && c3) {
            *c1 = *c2 = *c3 = '\0';
            uint32_t ymd = parse_ymd(p);
            if (ymd) {
                if (first == 0) first = ymd;
                int code = atoi(c1 + 1);
                int hi = parse_t10(c2 + 1);
                int lo = parse_t10(c3 + 1);
                if (code < 0 || code > 99) code = 0;
                if (hi < -400 || hi > 600) hi = 0;
                if (lo < -400 || lo > 600) lo = 0;
                f.code[count] = (uint8_t)code;
                f.hi[count]  = (int16_t)hi;
                f.lo[count]  = (int16_t)lo;
                count++;
            }
        }
        if (!eol) break;
        p = eol + 1;
    }
    if (count == 0 || first == 0) {
        ESP_LOGW(TAG, "CSV parsed 0 rows");
        return false;
    }
    f.date0 = first;
    f.n = (uint8_t)count;
    *out = f;
    ESP_LOGI(TAG, "fetched %d days from %lu (today c=%u lo=%d hi=%d)",
             count, (unsigned long)first, f.code[0], f.lo[0], f.hi[0]);
    return true;
}
