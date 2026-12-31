/*
 * rss.c —— RSS / Atom 自主订阅（R3.2.0）
 *
 * 与 R2.5.0 的关键区别：不再把整个 XML 收进 24KB 静态缓冲（C3 无 PSRAM，那是
 * OOM 的根因），而是边收边解析：esp_http_client_perform 的 ON_DATA 回调把字节
 * 喂给一个极小状态机，只保留最多 3 条标题（3 × 128B），内存恒定 < 2KB。
 *
 * 屏幕归属：与日历 / 相册轮播三方互斥，谁后开谁赢（R1.5.2 的同一套约定）。
 */
#include "rss.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_attr.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include "cal_face.h"
#include "calendar.h"
#include "carousel.h"
#include "frame.h"
#include "netif_ap.h"
#include "power.h"
#include "settings.h"

static const char *TAG = "rss";

#define NVS_NS            "rss"
#define FEEDS_BUF         ((RSS_URL_MAX + 2) * RSS_FEEDS_MAX)   /* 728 */
#define TITLE_BYTES       160                                   /* R3.3.0：128→160，够折 2 行 38 汉字 */
#define TITLE_NUM         5                                     /* R3.3.0：3→5 条，铺满整屏不留白 */
#define HTTP_TIMEOUT_MS   30000   /* R3.6.0：15000→30000。ithome 源约 200KB，弱 WiFi / USB 供电下
                                     15 秒可能拉不完，整源超时会误判 fail=5。 */
#define STA_WAIT_MS       15000
#define RSS_TASK_STACK    14336        /* R3.2.1：与 weather 同级，TLS + 整屏绘制都要留余量 */

#define FAIL_NONE         0
#define FAIL_NO_FEED      1
#define FAIL_NO_WIFI      3            /* 未配 STA / 连不上 */
#define FAIL_FETCH        5            /* HTTP / 解析失败 */

static struct {
    uint8_t  on;
    uint32_t int_s;
    uint8_t  cur;          /* 下一次轮到的订阅源下标 */
    uint8_t  fail;         /* 最近一次结果：0 / 1 / 3 / 5 */
    uint8_t  last_ok;      /* 最近一次是否成功 */
    uint32_t last_ts;      /* 最近一次尝试的墙上时间（伪 UTC 秒，0 = 时钟不可信） */
} s_rss;

/* 跨深睡节奏基准（与 carousel 的 s_beat_at_s 同构）。 */
RTC_DATA_ATTR static uint32_t s_beat_at_s;

static nvs_handle_t s_nvs;
static bool s_nvs_ok;
static volatile int s_busy;
/* R3.2.1：定时自醒那一拍要同步等拉取跑完（回睡前必须刷完），但 TLS + 绘制不能压在
   app_main（主任务栈 3584）上 —— 用任务 + 信号量把同步语义挪进大栈任务。 */
static volatile int s_sync_wait;
static volatile int s_sync_r;
static SemaphoreHandle_t s_sync_sem;

static char s_feeds[FEEDS_BUF + 1];          /* 每行一个 URL */
static char s_titles[TITLE_NUM][TITLE_BYTES];
static char s_host[64];                      /* 当前源主机名（卡片标题） */

static int wall_now(void)
{
    time_t now = time(NULL);
    return (now >= 1577836800L) ? (int)now : 0;
}

/* ---------------- NVS ---------------- */

static void persist_cfg(void)
{
    if (!s_nvs_ok) return;
    nvs_set_u8(s_nvs, "on", s_rss.on);
    nvs_set_u32(s_nvs, "int_s", s_rss.int_s);
    nvs_set_u8(s_nvs, "cur", s_rss.cur);
    nvs_commit(s_nvs);
}

static void persist_status(void)
{
    if (!s_nvs_ok) return;
    nvs_set_u32(s_nvs, "last_ts", s_rss.last_ts);
    nvs_set_u8(s_nvs, "last_ok", s_rss.last_ok);
    nvs_set_u8(s_nvs, "fail", s_rss.fail);
    nvs_commit(s_nvs);
}

static void feeds_load(void)
{
    s_feeds[0] = '\0';
    if (!s_nvs_ok) return;
    size_t len = sizeof(s_feeds) - 1;
    if (nvs_get_blob(s_nvs, "feeds", s_feeds, &len) != ESP_OK) { s_feeds[0] = '\0'; return; }
    if (len > sizeof(s_feeds) - 1) len = sizeof(s_feeds) - 1;
    s_feeds[len] = '\0';
}

static void feeds_save(const char *buf)
{
    if (!s_nvs_ok) return;
    nvs_set_blob(s_nvs, "feeds", buf, strlen(buf));
    nvs_commit(s_nvs);
}

void rss_init(void)
{
    memset(&s_rss, 0, sizeof(s_rss));
    s_rss.int_s = RSS_INT_DEFAULT_S;

    if (nvs_open(NVS_NS, NVS_READWRITE, &s_nvs) != ESP_OK) {
        ESP_LOGW(TAG, "nvs open failed; rss config will not persist");
        s_nvs_ok = false;
        s_feeds[0] = '\0';
        return;
    }
    s_nvs_ok = true;

    uint8_t u8 = 0;
    uint32_t u32 = 0;
    if (nvs_get_u8(s_nvs, "on", &u8) == ESP_OK) s_rss.on = u8 ? 1 : 0;
    if (nvs_get_u32(s_nvs, "int_s", &u32) == ESP_OK &&
        (u32 == 0 || (u32 >= RSS_INT_MIN_S && u32 <= RSS_INT_MAX_S)))
        s_rss.int_s = u32;
    if (nvs_get_u8(s_nvs, "cur", &u8) == ESP_OK) s_rss.cur = u8;
    if (nvs_get_u8(s_nvs, "fail", &u8) == ESP_OK) s_rss.fail = u8;
    if (nvs_get_u8(s_nvs, "last_ok", &u8) == ESP_OK) s_rss.last_ok = u8 ? 1 : 0;
    if (nvs_get_u32(s_nvs, "last_ts", &u32) == ESP_OK) s_rss.last_ts = u32;

    feeds_load();
    ESP_LOGI(TAG, "init on=%u int=%us cur=%u fail=%u feeds=%uB",
             (unsigned)s_rss.on, (unsigned long)s_rss.int_s,
             (unsigned)s_rss.cur, (unsigned)s_rss.fail,
             (unsigned)strlen(s_feeds));
}

/* ---------------- 订阅源列表 ---------------- */

static int feeds_count(void)
{
    int n = 0;
    const char *p = s_feeds;
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len > 0) n++;
        if (!nl) break;
        p = nl + 1;
    }
    return n;
}

/* 取第 idx 条（0 起）URL；成功返回 1。 */
static int feed_at(int idx, char *dst, size_t cap)
{
    const char *p = s_feeds;
    int k = 0;
    while (p && *p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len > 0) {
            if (k == idx) {
                if (len > cap - 1) len = cap - 1;
                memcpy(dst, p, len);
                dst[len] = '\0';
                return 1;
            }
            k++;
        }
        if (!nl) break;
        p = nl + 1;
    }
    return 0;
}

static int is_http_url(const char *s)
{
    return strncmp(s, "http://", 7) == 0 || strncmp(s, "https://", 8) == 0 ||
           strncmp(s, "HTTP://", 7) == 0 || strncmp(s, "HTTPS://", 8) == 0;
}

/* 从 URL 取主机名作卡片标题（去协议、去路径、去端口）。 */
static void url_host(const char *url, char *dst, size_t cap)
{
    const char *p = strstr(url, "://");
    p = p ? p + 3 : url;
    size_t n = 0;
    while (*p && *p != '/' && *p != ':' && *p != '?' && n < cap - 1) {
        dst[n++] = *p++;
    }
    dst[n] = '\0';
    if (n == 0) { snprintf(dst, cap, "RSS"); }
}

static int sta_configured(void)
{
    const moink_settings_t *st = settings_get();
    return st->sta_enable && st->sta_ssid[0];
}

/* ---------------- 流式 XML 解析 ---------------- */

typedef struct {
    int  n;              /* 已收非空标题数 */
    int  cur_len;
    uint8_t in_item;
    uint8_t in_title;
    uint8_t in_tag;
    uint8_t in_comment;
    uint8_t comment_dash;
    uint8_t in_ent;
    uint8_t ent_len;
    uint8_t cdata;
    uint8_t cd_pend;
    uint8_t tag_len;
    char tag[16];
    char ent[12];
} rss_parser_t;

static void parser_cp(rss_parser_t *p, uint32_t cp)
{
    if (!p->in_title) return;
    char tmp[4];
    int k = 0;
    if (cp < 0x80) { tmp[k++] = (char)cp; }
    else if (cp < 0x800) {
        tmp[k++] = (char)(0xC0 | (cp >> 6));
        tmp[k++] = (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        tmp[k++] = (char)(0xE0 | (cp >> 12));
        tmp[k++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[k++] = (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x110000) {
        tmp[k++] = (char)(0xF0 | (cp >> 18));
        tmp[k++] = (char)(0x80 | ((cp >> 12) & 0x3F));
        tmp[k++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[k++] = (char)(0x80 | (cp & 0x3F));
    }
    for (int i = 0; i < k; i++) {
        if (p->cur_len < TITLE_BYTES - 1)
            s_titles[p->n][p->cur_len++] = tmp[i];
    }
}

static void parser_ch(rss_parser_t *p, char c)
{
    if (!p->in_title) return;
    if (p->cur_len < TITLE_BYTES - 1) s_titles[p->n][p->cur_len++] = c;
}

static void parser_entity(rss_parser_t *p)
{
    p->ent[p->ent_len] = '\0';
    const char *e = p->ent;
    if (strcmp(e, "amp") == 0) { parser_ch(p, '&'); return; }
    if (strcmp(e, "lt") == 0) { parser_ch(p, '<'); return; }
    if (strcmp(e, "gt") == 0) { parser_ch(p, '>'); return; }
    if (strcmp(e, "quot") == 0) { parser_ch(p, '"'); return; }
    if (strcmp(e, "apos") == 0) { parser_ch(p, '\''); return; }
    if (e[0] == '#') {
        const char *q = e + 1;
        int base = 10;
        if (*q == 'x' || *q == 'X') { base = 16; q++; }
        if (*q) {
            uint32_t cp = (uint32_t)strtoul(q, NULL, base);
            if (cp > 0 && cp < 0x110000) { parser_cp(p, cp); return; }
        }
    }
    parser_ch(p, '&');
    for (const char *q = e; *q; q++) parser_ch(p, *q);
}

static void parser_finish_title(rss_parser_t *p)
{
    char *t = s_titles[p->n];
    int l = p->cur_len;
    while (l > 0 && (t[l - 1] == ' ' || t[l - 1] == '\t' ||
                     t[l - 1] == '\r' || t[l - 1] == '\n')) l--;
    /* 截断处若落在多字节 UTF-8 中间，退回到完整字符边界 */
    int k = l;
    while (k > 0 && (((unsigned char)t[k - 1]) & 0xC0) == 0x80) k--;
    if (k > 0) {
        unsigned char b = (unsigned char)t[k - 1];
        int need = (b >= 0xF0) ? 4 : (b >= 0xE0) ? 3 : (b >= 0xC0) ? 2 : 1;
        if (k - 1 + need > l) l = k - 1;
    }
    int s = 0;
    while (s < l && (t[s] == ' ' || t[s] == '\t' || t[s] == '\r' || t[s] == '\n')) s++;
    if (s > 0) {
        memmove(t, t + s, (size_t)(l - s));
        l -= s;
    }
    t[l] = '\0';
    p->cur_len = 0;
    p->in_title = 0;
    p->in_ent = 0;
    p->cdata = 0;
    p->cd_pend = 0;
    if (l > 0 && p->n < TITLE_NUM) p->n++;
}

static void parser_tag(rss_parser_t *p)
{
    const char *t = p->tag;
    int len = p->tag_len;

    if (len > 0 && t[0] == '!') {
        if (len >= 3 && t[1] == '-' && t[2] == '-') {
            p->in_comment = 1;
            p->comment_dash = 0;
        } else if (len >= 8 && strncasecmp(t, "![CDATA[", 8) == 0) {
            p->cdata = 1;
            p->cd_pend = 0;
        }
        return;
    }
    if (len > 0 && t[0] == '?') return;

    int closing = 0;
    int i = 0;
    if (len > 0 && t[0] == '/') { closing = 1; i = 1; }
    if (!closing && len > 0 && t[len - 1] == '/') return;   /* 自封闭标签 */

    char name[12];
    int k = 0;
    for (; i < len && k < (int)sizeof(name) - 1; i++) {
        char c = t[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '/' || c == '=') break;
        name[k++] = (char)tolower((unsigned char)c);
    }
    name[k] = '\0';

    if (p->in_title) {
        if (closing && strcmp(name, "title") == 0) parser_finish_title(p);
        return;                                             /* 标题内嵌标签直接跳过 */
    }
    if (closing) {
        if (strcmp(name, "item") == 0 || strcmp(name, "entry") == 0) p->in_item = 0;
        return;
    }
    if (strcmp(name, "item") == 0 || strcmp(name, "entry") == 0) {
        p->in_item = 1;
    } else if (strcmp(name, "title") == 0 && p->in_item && p->n < TITLE_NUM) {
        p->in_title = 1;
        p->cur_len = 0;
        p->cdata = 0;
        p->cd_pend = 0;
        p->in_ent = 0;
        s_titles[p->n][0] = '\0';
    }
}

static void parser_feed(rss_parser_t *p, const char *data, int len)
{
    if (p->n >= TITLE_NUM && !p->in_title) return;          /* 已够 3 条，后续不再解析 */
    for (int idx = 0; idx < len; idx++) {
        char c = data[idx];

        if (p->in_tag) {
            if (c == '>') {
                p->in_tag = 0;
                p->tag[p->tag_len] = '\0';
                parser_tag(p);
            } else if (p->tag_len < (int)sizeof(p->tag) - 1) {
                p->tag[p->tag_len++] = c;
                /* CDATA / 注释在开标签处就切换状态：内容可能含 '>' 与 '<'，
                   不能等到第一个 '>' 才识别（否则 <![CDATA[Second <b>... 会被吞掉）。 */
                if (p->tag_len == 8 && strncasecmp(p->tag, "![CDATA[", 8) == 0) {
                    p->in_tag = 0;
                    p->cdata = 1;
                    p->cd_pend = 0;
                } else if (p->tag_len == 3 && p->tag[0] == '!' &&
                           p->tag[1] == '-' && p->tag[2] == '-') {
                    p->in_tag = 0;
                    p->in_comment = 1;
                    p->comment_dash = 0;
                }
            }
            continue;
        }
        if (p->in_comment) {
            if (c == '-') { if (p->comment_dash < 2) p->comment_dash++; }
            else if (c == '>' && p->comment_dash >= 2) {
                p->in_comment = 0; p->comment_dash = 0;
            } else p->comment_dash = 0;
            continue;
        }
        if (p->cdata) {
            if (c == '<') {                 /* CDATA 里夹的 HTML 标签：跳过标签本身 */
                p->in_tag = 1;
                p->tag_len = 0;
            } else if (c == ']') {
                if (p->cd_pend < 2) p->cd_pend++;
                else parser_ch(p, ']');
            } else if (c == '>' && p->cd_pend >= 2) {
                p->cdata = 0; p->cd_pend = 0;
            } else {
                while (p->cd_pend > 0) { parser_ch(p, ']'); p->cd_pend--; }
                parser_ch(p, c);
            }
            continue;
        }
        if (p->in_ent) {
            if (c == ';' || p->ent_len >= (int)sizeof(p->ent) - 1) {
                if (c == ';') {
                    p->ent[p->ent_len] = '\0';
                    parser_entity(p);
                    p->in_ent = 0;
                } else {
                    p->ent[p->ent_len] = '\0';
                    parser_ch(p, '&');
                    for (int j = 0; j < p->ent_len; j++) parser_ch(p, p->ent[j]);
                    p->in_ent = 0;
                    if (c == '<') { p->in_tag = 1; p->tag_len = 0; }
                    else if (p->in_title) parser_ch(p, c);
                }
            } else {
                p->ent[p->ent_len++] = c;
            }
            continue;
        }
        if (c == '<') {
            p->in_tag = 1;
            p->tag_len = 0;
            continue;
        }
        if (p->in_title && c == '&') {
            p->in_ent = 1;
            p->ent_len = 0;
            continue;
        }
        if (p->in_title) parser_ch(p, c);
    }
}

/* ---------------- HTTPS 拉取（流式） ---------------- */

typedef struct {
    rss_parser_t p;
    uint32_t bytes;
} rss_http_t;

static esp_err_t rss_http_event(esp_http_client_event_t *ev)
{
    if (!ev || ev->event_id != HTTP_EVENT_ON_DATA || !ev->data || ev->data_len <= 0)
        return ESP_OK;
    rss_http_t *h = (rss_http_t *)ev->user_data;
    if (!h) return ESP_OK;
    h->bytes += (uint32_t)ev->data_len;
    if (h->bytes > 512u * 1024u) return ESP_FAIL;           /* 超大源兜底，不无限拉 */
    parser_feed(&h->p, (const char *)ev->data, ev->data_len);
    return ESP_OK;
}

/* 拉一个源并解析出前 3 条标题（写入 s_titles）。返回标题条数（0 = 失败）。 */
static int rss_fetch(const char *url)
{
    /* R3.6.0：TLS 握手偶发失败 / 弱 WiFi 下拉不满整源 → 失败重试一次（最多两次尝试）。
       每次尝试都从零重建解析状态与标题缓冲，避免上次半途数据污染结果。 */
    for (int attempt = 0; attempt < 2; attempt++) {
        rss_http_t h;
        memset(&h, 0, sizeof(h));
        memset(s_titles, 0, sizeof(s_titles));

        /* R3.2.2：不挂证书包（esp-x509-crt-bundle 在本 IDF 构建验签恒失败，-141），
           配合 CONFIG_ESP_TLS_SKIP_SERVER_CERT_VERIFY 直连 HTTPS。 */
        esp_http_client_config_t cfg = {
            .url = url,
            .timeout_ms = HTTP_TIMEOUT_MS,
            .disable_auto_redirect = false,
            .event_handler = rss_http_event,
            .user_data = &h,
            .method = HTTP_METHOD_GET,
            .buffer_size = 2048,          /* R3.6.0：ON_DATA 分片缓冲，够放整段 title */
        };
        esp_http_client_handle_t client = esp_http_client_init(&cfg);
        if (!client) {
            ESP_LOGW(TAG, "http init failed (heap?)");
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        esp_http_client_set_header(client, "Accept-Encoding", "identity");
        esp_http_client_set_header(client, "User-Agent",
                                   "Mozilla/5.0 (compatible; MoInk/3.6 RSS Reader)");
        esp_http_client_set_header(client, "Connection", "close");
        esp_err_t err = esp_http_client_perform(client);
        int status = esp_http_client_get_status_code(client);
        esp_http_client_cleanup(client);

        if (h.p.n > 0) {
            ESP_LOGI(TAG, "fetched %d titles (%lu bytes, http=%d) from %s (attempt %d)",
                     h.p.n, (unsigned long)h.bytes, status, url, attempt + 1);
            return h.p.n;
        }
        ESP_LOGW(TAG, "fetch %s attempt %d failed: %s http=%d bytes=%lu titles=0",
                 url, attempt + 1, esp_err_to_name(err), status, (unsigned long)h.bytes);
        if (attempt == 0) vTaskDelay(pdMS_TO_TICKS(800));  /* 重试前稍等，避开瞬时拥塞 */
    }
    return 0;
}

/* ---------------- 上屏 ---------------- */

static void rss_show(const char *title, const char *const *lines, int n,
                     int sync_display, int plain)
{
    cal_text_card_t card = { .lines = lines, .n = n, .title = title,
                             .plain = (uint8_t)(plain ? 1 : 0) };
    int r;
    if (sync_display)
        r = frame_render_display(EPD_CAL_W, EPD_CAL_H, cal_face_draw_text_card, &card);
    else
        r = frame_render_queue(EPD_CAL_W, EPD_CAL_H, cal_face_draw_text_card, &card);
    if (r != 0) ESP_LOGW(TAG, "card display failed (%d)", r);
}

/* 拉取一次完整流程：选源 -> 等网 -> 流式拉 -> 记状态 -> 上屏。
   sync_display = 1 用于定时自醒路径（frame_task 尚不存在，必须当场刷完）。 */
static int rss_pull_once(int sync_display)
{
    int nf = feeds_count();
    int cur = (nf > 0) ? (s_rss.cur % nf) : 0;
    char url[RSS_URL_MAX + 2];
    int have = (nf > 0) ? feed_at(cur, url, sizeof(url)) : 0;

    uint8_t fail = FAIL_NONE;
    int n = 0;
    s_host[0] = '\0';

    if (!have) {
        fail = FAIL_NO_FEED;
    } else if (!sta_configured()) {
        fail = FAIL_NO_WIFI;
    } else {
        url_host(url, s_host, sizeof(s_host));
        if (!netif_sta_up()) {
            netif_ap_init();
            for (int w = 0; w < STA_WAIT_MS && !netif_sta_up(); w += 200)
                vTaskDelay(pdMS_TO_TICKS(200));
        }
        if (!netif_sta_up()) {
            fail = FAIL_NO_WIFI;
        } else {
            n = rss_fetch(url);
            if (n <= 0) fail = FAIL_FETCH;
        }
    }

    /* 每次尝试都轮到下一个源（多源轮播）；失败的源下轮跳过，下次再试。 */
    if (nf > 0) s_rss.cur = (uint8_t)((cur + 1) % nf);
    s_rss.last_ts = (uint32_t)wall_now();
    s_rss.last_ok = (fail == FAIL_NONE) ? 1 : 0;
    s_rss.fail = fail;
    persist_status();

    if (fail == FAIL_NONE) {
        const char *lines[TITLE_NUM];
        for (int i = 0; i < TITLE_NUM; i++) lines[i] = s_titles[i];
        rss_show(s_host[0] ? s_host : "RSS 订阅", lines, n, sync_display, 0);
        return 0;
    }

    const char *lines[3];
    const char *title;
    if (fail == FAIL_NO_FEED) {
        title = "RSS 未配置";
        lines[0] = "还没有订阅源";
        lines[1] = "请到控制页网络页填 RSS 地址";
        lines[2] = "按机身键换下一个源";
    } else if (fail == FAIL_NO_WIFI) {
        title = "RSS 需要联网";
        lines[0] = "请先在设置里连上家里WiFi";
        lines[1] = "RSS 需配好局域网 WiFi";
        lines[2] = "按机身键或控制页重试";
    } else {
        title = "RSS 拉取失败";
        lines[0] = "换个源或稍后再试";
        lines[1] = s_host[0] ? s_host : "网络或解析错误";
        lines[2] = "按机身键换下一个源";
    }
    rss_show(title, lines, 3, sync_display, 1);
    return 0;
}

static void rss_pull_task(void *arg)
{
    int sync = (int)(intptr_t)arg;
    int r = rss_pull_once(sync);
    ESP_LOGI(TAG, "pull done r=%d fail=%u", r, (unsigned)s_rss.fail);
    s_sync_r = r;
    s_busy = 0;
    if (s_sync_wait && s_sync_sem) xSemaphoreGive(s_sync_sem);
    vTaskDelete(NULL);
}

/* ---------------- 节奏与触发 ---------------- */

int rss_on(void) { return s_rss.on; }

int rss_set_off(void)
{
    if (!s_rss.on) return 0;
    s_rss.on = 0;
    persist_cfg();
    ESP_LOGW(TAG, "rss turned off (mutual exclusion: 同一块屏只让一个主人用)");
    return 1;
}

esp_err_t rss_set_int(uint32_t v)
{
    if (v != 0 && (v < RSS_INT_MIN_S || v > RSS_INT_MAX_S))
        return ESP_ERR_INVALID_ARG;
    s_rss.int_s = v;
    s_beat_at_s = power_mono_s();      /* 改节奏 = 从此刻重新起算 */
    persist_cfg();
    ESP_LOGI(TAG, "rss interval = %lus", (unsigned long)v);
    return ESP_OK;
}

uint32_t rss_next_in_s(void)
{
    if (!s_rss.on || s_rss.int_s == 0) return 0;
    if (feeds_count() == 0) return 0;
    uint32_t el = power_mono_s() - s_beat_at_s;
    return (el >= s_rss.int_s) ? 1 : (s_rss.int_s - el);
}

int rss_busy(void) { return s_busy; }

int rss_pull_async(void)
{
    if (s_busy) return -1;
    s_busy = 1;
    if (xTaskCreate(rss_pull_task, "rss", RSS_TASK_STACK, (void *)0, 3, NULL) != pdPASS) {
        ESP_LOGW(TAG, "pull task not created (heap?)");
        s_busy = 0;
        return -1;
    }
    return 0;
}

/* R3.2.2：换下一个源（按键 / 控制页按钮）。cur 在每次拉取后已指向下一个源，
   这里只需把周期起点挪到此刻并起一次拉取任务。 */
int rss_next_async(void)
{
    if (!s_rss.on) return -1;
    if (s_busy) return -1;
    s_beat_at_s = power_mono_s();
    ESP_LOGI(TAG, "next requested -> feed %u", (unsigned)s_rss.cur);
    return rss_pull_async();
}

int rss_boot_tick(void)
{
    if (!s_rss.on || feeds_count() == 0) return -1;
    s_beat_at_s = power_mono_s();      /* 先消费这一拍，失败也不连环重试 */

    /* R3.2.1：起独立大栈任务同步拉取（sync_display=1 当场刷完），主任务只等信号量。
       R3.2.0 在这里直接 rss_pull_once(1)：主任务栈 3584 上跑 TLS + 整屏绘制，
       和天气在校时任务里踩的是同一个栈溢出坑（热点连上几秒就断）。 */
    if (s_busy) return -1;
    if (!s_sync_sem) s_sync_sem = xSemaphoreCreateBinary();
    s_sync_r = -1;
    s_sync_wait = 1;
    s_busy = 1;
    if (xTaskCreate(rss_pull_task, "rss", RSS_TASK_STACK, (void *)(intptr_t)1, 3, NULL) != pdPASS) {
        ESP_LOGW(TAG, "boot tick: pull task not created (heap?)");
        s_busy = 0;
        s_sync_wait = 0;
        return -1;
    }
    if (s_sync_sem && xSemaphoreTake(s_sync_sem, pdMS_TO_TICKS(60000)) != pdTRUE)
        ESP_LOGW(TAG, "boot tick: pull task unfinished after 60s");
    s_sync_wait = 0;
    return (s_sync_r == 0) ? 0 : -1;
}

void rss_auto_tick(void)
{
    if (s_busy) return;
    if (rss_next_in_s() != 1) return;
    s_beat_at_s = power_mono_s();
    if (rss_pull_async() != 0) {
        ESP_LOGW(TAG, "auto tick: pull task not started");
    }
}

/* ---------------- HTTP 接口 ---------------- */

/* R3.4.0：请求体读取重写 ——
   ① HTTPD_SOCK_ERR_TIMEOUT 只重试不当作结束（旧实现一次超时就退成空 body）；
   ② content_len 超过缓冲的尾巴必须排掉：httpd 默认 keep-alive 关闭，但浏览器会在
      同一连接上连发请求，残留 body 字节会被当成下一个请求行，表现为「保存失败」。 */
static void read_body(httpd_req_t *req, char *buf, size_t n)
{
    size_t total = req->content_len;
    size_t cap = (total > n - 1) ? n - 1 : total;
    size_t got = 0, drained = 0;
    buf[0] = '\0';
    while (got < cap) {
        int k = httpd_req_recv(req, buf + got, cap - got);
        if (k == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (k <= 0) {
            ESP_LOGW(TAG, "body recv err %d (got %u/%u)", k, (unsigned)got, (unsigned)total);
            break;
        }
        got += (size_t)k;
    }
    buf[got] = '\0';
    while (got + drained < total) {
        char sink[32];
        size_t want = total - got - drained;
        if (want > sizeof(sink)) want = sizeof(sink);
        int k = httpd_req_recv(req, sink, want);
        if (k == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (k <= 0) break;
        drained += (size_t)k;
    }
}

/* ---------------- 查询串取值（R3.4.0：GET 别名与明文 POST 共用同一套逻辑） ---------------- */

static int hexv(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 0;
}

static void url_decode(char *dst, const char *src, size_t cap)
{
    size_t o = 0;
    for (const char *p = src; p && *p && o + 1 < cap; p++) {
        if (*p == '%' && isxdigit((unsigned char)p[1]) && isxdigit((unsigned char)p[2])) {
            dst[o++] = (char)((hexv(p[1]) << 4) | hexv(p[2]));
            p += 2;
        } else if (*p == '+') {
            dst[o++] = ' ';
        } else {
            dst[o++] = *p;
        }
    }
    dst[o] = '\0';
}

/* 取查询串里 key 的值并做 URL 解码；有值返回 1。 */
static int query_decode(httpd_req_t *req, const char *key, char *out, size_t cap)
{
    char qs[480];
    if (httpd_req_get_url_query_str(req, qs, sizeof(qs)) != ESP_OK) return 0;
    char raw[400];
    if (httpd_query_key_value(qs, key, raw, sizeof(raw)) != ESP_OK) return 0;
    url_decode(out, raw, cap);
    return 1;
}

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

/* JSON 字符串转义，返回写入后的偏移。 */
static size_t json_esc(const char *src, char *dst, size_t cap)
{
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)src; p && *p && o + 7 < cap; p++) {
        if (*p == '"' || *p == '\\') { dst[o++] = '\\'; dst[o++] = (char)*p; }
        else if (*p == '\n') { dst[o++] = '\\'; dst[o++] = 'n'; }
        else if (*p == '\r') { dst[o++] = '\\'; dst[o++] = 'r'; }
        else if (*p == '\t') { dst[o++] = '\\'; dst[o++] = 't'; }
        else if (*p < 0x20) o += (size_t)snprintf(dst + o, cap - o, "\\u%04x", *p);
        else dst[o++] = (char)*p;
    }
    dst[o] = '\0';
    return o;
}

/* GET /api/rss/state */
static esp_err_t state_handler(httpd_req_t *req)
{
    static char buf[4096];   /* R3.3.0：5 条 160B 标题 + feeds 转义，3072 不够 */
    static char esc[FEEDS_BUF * 2 + 8];
    int nf = feeds_count();
    json_esc(s_feeds, esc, sizeof(esc));

    int off = snprintf(buf, sizeof(buf),
        "{\"on\":%u,\"int_s\":%lu,\"next_in_s\":%lu,\"cur\":%u,\"nfeeds\":%d,"
        "\"busy\":%d,\"last_ts\":%lu,\"last_ok\":%u,\"fail\":%u,\"feeds\":\"%s\",\"titles\":[",
        (unsigned)s_rss.on, (unsigned long)s_rss.int_s,
        (unsigned long)rss_next_in_s(), (unsigned)s_rss.cur, nf,
        s_busy ? 1 : 0, (unsigned long)s_rss.last_ts,
        (unsigned)s_rss.last_ok, (unsigned)s_rss.fail, esc);
    if (off < 0) off = 0;
    for (int i = 0; i < TITLE_NUM && (size_t)off < sizeof(buf) - 160; i++) {
        char tbuf[TITLE_BYTES * 2 + 8];
        json_esc(s_titles[i], tbuf, sizeof(tbuf));
        int w = snprintf(buf + off, sizeof(buf) - (size_t)off, "%s\"%s\"",
                         i ? "," : "", tbuf);
        if (w > 0) off += w;
    }
    if ((size_t)off < sizeof(buf) - 4) {
        int w = snprintf(buf + off, sizeof(buf) - (size_t)off, "]}");
        if (w > 0) off += w;
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, buf, (size_t)off);
}

/* ---------------- /api/rss/cfg  on=0|1&int_s=秒 ---------------- */

/* 解析 "on=0|1&int_s=秒"（POST body 与 GET 查询串同格式）。
   返回 0 正常 / -1 参数越界。*changed_out 标记是否有实际改动。 */
static int cfg_apply(const char *kv, int *cal_off_out, int *car_off_out, int *changed_out)
{
    int v, changed = 0;
    if (kv_int(kv, "on", &v)) {
        uint8_t nv = v ? 1 : 0;
        if (nv != s_rss.on) { s_rss.on = nv; changed = 1; }
    }
    if (kv_int(kv, "int_s", &v)) {
        uint32_t want = (v < 0) ? 0 : (uint32_t)v;
        if (want != s_rss.int_s) {
            if (rss_set_int(want) != ESP_OK) return -1;
            changed = 1;
        }
    }
    int cal_off = 0, car_off = 0;
    if (s_rss.on) {
        cal_off = calendar_set_off();
        car_off = carousel_set_off();
    }
    if (cal_off || car_off) changed = 1;
    *cal_off_out = cal_off;
    *car_off_out = car_off;
    *changed_out = changed;
    return 0;
}

static esp_err_t cfg_reply(httpd_req_t *req, int cal_off, int car_off)
{
    persist_cfg();
    char buf[192];
    int n = snprintf(buf, sizeof(buf),
        "{\"on\":%u,\"int_s\":%lu,\"next_in_s\":%lu,\"cal_off\":%d,\"car_off\":%d}",
        (unsigned)s_rss.on, (unsigned long)s_rss.int_s,
        (unsigned long)rss_next_in_s(), cal_off, car_off);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    ESP_LOGI(TAG, "cfg saved on=%u int=%lus cal_off=%d car_off=%d",
             (unsigned)s_rss.on, (unsigned long)s_rss.int_s, cal_off, car_off);
    return httpd_resp_send(req, buf, n);
}

/* POST /api/rss/cfg  body = on=0|1&int_s=秒 */
static esp_err_t cfg_handler(httpd_req_t *req)
{
    power_activity();
    static char body[192];
    read_body(req, body, sizeof(body));
    ESP_LOGI(TAG, "POST /api/rss/cfg len=%u body=\"%s\"", (unsigned)req->content_len, body);

    int cal_off = 0, car_off = 0, changed = 0;
    if (cfg_apply(body, &cal_off, &car_off, &changed) != 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad int_s");
        return ESP_OK;
    }
    if (!changed) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no changes");
        return ESP_OK;
    }
    return cfg_reply(req, cal_off, car_off);
}

/* R3.4.0：GET 别名 —— 与 POST 等价，走查询串而不是请求体。
   页面在 POST 失败（网络/代理/浏览器拦截 body）时会自动回退到这条。 */
static esp_err_t cfg_get_handler(httpd_req_t *req)
{
    power_activity();
    char qs[160] = "";
    httpd_req_get_url_query_str(req, qs, sizeof(qs));
    ESP_LOGI(TAG, "GET /api/rss/cfg?%s", qs);

    int cal_off = 0, car_off = 0, changed = 0;
    if (cfg_apply(qs, &cal_off, &car_off, &changed) != 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad int_s");
        return ESP_OK;
    }
    if (!changed) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "no changes");
        return ESP_OK;
    }
    return cfg_reply(req, cal_off, car_off);
}

/* ---------------- /api/rss/feeds  每行一个 http(s) URL ---------------- */

/* 解析文本 → 规范化入库。返回保留的源数。 */
static int feeds_apply(const char *txt)
{
    static char out[FEEDS_BUF + 1];
    size_t used = 0;
    int count = 0;
    out[0] = '\0';
    const char *p = txt;
    while (p && *p && count < RSS_FEEDS_MAX) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        const char *line = p;
        while (len > 0 && (*line == ' ' || *line == '\t')) { line++; len--; }
        while (len > 0 && (line[len - 1] == ' ' || line[len - 1] == '\t' ||
                           line[len - 1] == '\r')) len--;
        if (len > 0 && len < RSS_URL_MAX) {
            char tmp[RSS_URL_MAX];
            memcpy(tmp, line, len);
            tmp[len] = '\0';
            if (is_http_url(tmp) && used + len + 2 <= sizeof(out)) {
                if (used) out[used++] = '\n';
                memcpy(out + used, line, len);
                used += len;
                out[used] = '\0';
                count++;
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    memcpy(s_feeds, out, used + 1);
    feeds_save(s_feeds);
    if (s_rss.fail == FAIL_NO_FEED && count > 0) s_rss.fail = 0;
    return count;
}

static esp_err_t feeds_reply(httpd_req_t *req, int count)
{
    char buf[64];
    int n = snprintf(buf, sizeof(buf), "{\"ok\":1,\"count\":%d}", count);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, buf, n);
}

/* POST /api/rss/feeds  请求体（text/plain）= 每行一个 http(s) URL */
static esp_err_t feeds_handler(httpd_req_t *req)
{
    power_activity();
    static char body[FEEDS_BUF * 2];
    read_body(req, body, sizeof(body));
    int count = feeds_apply(body);
    ESP_LOGI(TAG, "POST /api/rss/feeds len=%u -> count=%d feeds=%uB",
             (unsigned)req->content_len, count, (unsigned)strlen(s_feeds));
    return feeds_reply(req, count);
}

/* R3.4.0：GET 别名  /api/rss/feeds?u=<urlencoded 每行一个>（POST 失败时页面回退） */
static esp_err_t feeds_get_handler(httpd_req_t *req)
{
    power_activity();
    static char q[FEEDS_BUF + 1];
    if (!query_decode(req, "u", q, sizeof(q))) {
        ESP_LOGW(TAG, "GET /api/rss/feeds: missing u");
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "missing u");
        return ESP_OK;
    }
    int count = feeds_apply(q);
    ESP_LOGI(TAG, "GET /api/rss/feeds -> count=%d feeds=%uB",
             count, (unsigned)strlen(s_feeds));
    return feeds_reply(req, count);
}

/* ---------------- /api/rss/pull  立即拉一次（异步） ---------------- */

static esp_err_t pull_handler(httpd_req_t *req)
{
    power_activity();
    if (rss_pull_async() != 0) {
        httpd_resp_set_status(req, "409 Conflict");
        httpd_resp_set_type(req, "text/plain");
        return httpd_resp_sendstr(req, "busy");
    }
    ESP_LOGI(TAG, "pull requested");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":1}");
}

/* ---------------- /api/rss/next  换下一个源并立刻拉取（异步） ---------------- */

static esp_err_t next_handler(httpd_req_t *req)
{
    power_activity();
    if (!rss_on()) {
        httpd_resp_set_status(req, "409 Conflict");
        httpd_resp_set_type(req, "text/plain");
        return httpd_resp_sendstr(req, "off");
    }
    if (rss_next_async() != 0) {
        httpd_resp_set_status(req, "409 Conflict");
        httpd_resp_set_type(req, "text/plain");
        return httpd_resp_sendstr(req, "busy");
    }
    ESP_LOGI(TAG, "next requested");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":1}");
}

void rss_register(httpd_handle_t server)
{
    static const httpd_uri_t routes[] = {
        { .uri = "/api/rss/state", .method = HTTP_GET,  .handler = state_handler    },
        { .uri = "/api/rss/cfg",   .method = HTTP_POST, .handler = cfg_handler      },
        { .uri = "/api/rss/cfg",   .method = HTTP_GET,  .handler = cfg_get_handler  },
        { .uri = "/api/rss/feeds", .method = HTTP_POST, .handler = feeds_handler    },
        { .uri = "/api/rss/feeds", .method = HTTP_GET,  .handler = feeds_get_handler},
        { .uri = "/api/rss/pull",  .method = HTTP_POST, .handler = pull_handler     },
        { .uri = "/api/rss/pull",  .method = HTTP_GET,  .handler = pull_handler     },
        { .uri = "/api/rss/next",  .method = HTTP_POST, .handler = next_handler     },
        { .uri = "/api/rss/next",  .method = HTTP_GET,  .handler = next_handler     },
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
        if (httpd_register_uri_handler(server, &routes[i]) != ESP_OK)
            ESP_LOGE(TAG, "register %s (%d) failed", routes[i].uri, routes[i].method);
    }
}
