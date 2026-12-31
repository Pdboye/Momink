/*
 * keys.c —— 实体按键（R2.5.0）
 *
 * 见 keys.h。GPIO 配置落自己的 NVS 命名空间 "keys"，与 moink/settings 无关；
 * 恢复出厂由 settings_factory_reset() 的 nvs_erase_all() 一并清掉。
 */
#include "keys.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_log.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"

#include "calendar.h"
#include "carousel.h"
#include "rss.h"

#define NVS_NS        "keys"
#define KEY_NONE      0
#define KEY_CAROUSEL  1
#define KEY_RSS       2   /* R2.6.0：RSS 已删，值 2 复用为「显示今天」 */
#define KEY_CALENDAR  3
#define KEY_RSS_NEXT  4   /* R3.2.2：RSS 换下一个源 */
#define KEY_MAX_GPIO  21
#define POLL_TICKS_80MS 2            /* button_task 50ms 一拍，两拍才算按住 */
#define POLL_TICKS_LONG 16           /* 50ms x 16 = 800ms 以上算长按（RSS 阅读模式用） */

static const char *TAG = "keys";

static struct {
    int gpio[2];
    int func[2];
    uint8_t configured[2];
} s_key = { .gpio = { -1, -1 }, .func = { KEY_CAROUSEL, KEY_RSS } };

/* button_task 每次调用累加；低->高跳变且累计 >=2 拍才触发。 */
static uint8_t s_low_ticks[2];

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

static void keys_apply(void)
{
    /* 先拆旧脚并恢复默认（去掉上拉），再挂新脚；同一脚重复配置也不会残留上拉。 */
    for (int k = 0; k < 2; k++) {
        if (s_key.configured[k] && s_key.gpio[k] >= 0)
            gpio_reset_pin((gpio_num_t)s_key.gpio[k]);
    }
    gpio_config_t cfg = {
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    for (int k = 0; k < 2; k++) {
        s_low_ticks[k] = 0;
        s_key.configured[k] = 0;
        if (s_key.gpio[k] < 0) continue;
        cfg.pin_bit_mask = 1ULL << s_key.gpio[k];
        if (gpio_config(&cfg) == ESP_OK) s_key.configured[k] = 1;
        else ESP_LOGW(TAG, "GPIO%d input config failed", s_key.gpio[k]);
    }
}

void keys_init(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        int32_t g;
        uint8_t f;
        if (nvs_get_i32(h, "key_a_gpio", &g) == ESP_OK) s_key.gpio[0] = (g >= -1 && g <= KEY_MAX_GPIO) ? (int)g : -1;
        if (nvs_get_u8(h, "key_a_func", &f) == ESP_OK)  s_key.func[0]  = (f <= KEY_RSS_NEXT) ? (int)f : KEY_NONE;
        if (nvs_get_i32(h, "key_b_gpio", &g) == ESP_OK) s_key.gpio[1] = (g >= -1 && g <= KEY_MAX_GPIO) ? (int)g : -1;
        if (nvs_get_u8(h, "key_b_func", &f) == ESP_OK)  s_key.func[1]  = (f <= KEY_RSS_NEXT) ? (int)f : KEY_NONE;
        nvs_close(h);
    }
    keys_apply();
    ESP_LOGI(TAG, "A gpio=%d func=%d | B gpio=%d func=%d",
             s_key.gpio[0], s_key.func[0], s_key.gpio[1], s_key.func[1]);
}

static void keys_do(int k, int long_press)
{
    if (k < 0 || k > 1) return;
    switch (s_key.func[k]) {
    case KEY_CAROUSEL:
        /* R3.2.2：RSS 开着时（与轮播互斥）同一个「下一张」键改成换下一个 RSS 源。 */
        if (rss_on()) {
            if (rss_next_async() != 0) ESP_LOGW(TAG, "rss next failed");
        } else if (carousel_advance_now() != 0) {
            ESP_LOGW(TAG, "carousel advance failed");
        }
        break;
    case KEY_RSS_NEXT:
        (void)long_press;
        if (rss_next_async() != 0) ESP_LOGW(TAG, "rss next failed");
        break;
    case KEY_RSS:   /* 兼容旧配置里存的值 2：RSS 下线后改作「显示今天」 */
        (void)long_press;
        if (calendar_show_today_async() != 0) ESP_LOGW(TAG, "calendar show failed");
        break;
    case KEY_CALENDAR:
        if (calendar_show_today_async() != 0) ESP_LOGW(TAG, "calendar show failed");
        break;
    default:
        break;
    }
}

void keys_poll(void)
{
    for (int k = 0; k < 2; k++) {
        if (!s_key.configured[k]) { s_low_ticks[k] = 0; continue; }
        if (gpio_get_level((gpio_num_t)s_key.gpio[k]) == 0) {
            if (s_low_ticks[k] < 255) s_low_ticks[k]++;
        } else {
            if (s_low_ticks[k] >= POLL_TICKS_80MS) {
                int longp = (s_low_ticks[k] >= POLL_TICKS_LONG);
                ESP_LOGI(TAG, "key %c released: func %d %s", 'A' + k, s_key.func[k],
                         longp ? "(long)" : "");
                keys_do(k, longp);          /* 松手触发；>=800ms 记长按 */
            }
            s_low_ticks[k] = 0;
        }
    }
}

void keys_sim_ex(int k, int long_press) { keys_do(k, long_press); }
void keys_sim(int k) { keys_do(k, 0); }

const char *keys_act_name(int k)
{
    if (k < 0 || k > 1) return "无动作";
    switch (s_key.func[k]) {
    case KEY_CAROUSEL: return "轮播：下一张";
    case KEY_RSS:      return "日历：显示今天（兼容旧配置）";
    case KEY_CALENDAR: return "日历：显示今天";
    case KEY_RSS_NEXT: return "RSS：换下一个源";
    default:           return "无动作";
    }
}

int keys_func(int k) { return (k >= 0 && k <= 1) ? s_key.func[k] : KEY_NONE; }
int keys_gpio(int k) { return (k >= 0 && k <= 1) ? s_key.gpio[k] : -1; }

uint64_t keys_wake_mask(void)
{
    uint64_t mask = 0;
    for (int k = 0; k < 2; k++)
        if (s_key.gpio[k] >= 0 && s_key.gpio[k] <= 5) mask |= 1ULL << s_key.gpio[k];
    return mask;
}

int keys_woken_key(void)
{
    for (int k = 0; k < 2; k++)
        if (s_key.configured[k] && s_key.gpio[k] >= 0 && s_key.gpio[k] <= 5 &&
            gpio_get_level((gpio_num_t)s_key.gpio[k]) == 0)
            return k;
    return -1;
}

/* ---------------- /api/keys ---------------- */

static esp_err_t keys_get_handler(httpd_req_t *req)
{
    char buf[96];
    int n = snprintf(buf, sizeof(buf),
                     "{\"a_gpio\":%d,\"a_func\":%d,\"b_gpio\":%d,\"b_func\":%d}",
                     s_key.gpio[0], s_key.func[0], s_key.gpio[1], s_key.func[1]);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, buf, n);
}

static esp_err_t keys_post_handler(httpd_req_t *req)
{
    char body[128];
    size_t len = req->content_len > (long)(sizeof(body) - 1) ? sizeof(body) - 1 : (size_t)req->content_len;
    size_t got = 0;
    while (got < (size_t)req->content_len) {
        int k = httpd_req_recv(req, body + got, len - got);
        if (k <= 0) break;
        got += (size_t)k;
    }
    body[got] = '\0';

    int ag = -1, af = KEY_NONE, bg = -1, bf = KEY_NONE;
    if (!kv_int(body, "a_gpio", &ag) || !kv_int(body, "a_func", &af) ||
        !kv_int(body, "b_gpio", &bg) || !kv_int(body, "b_func", &bf)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "missing field");
        return ESP_OK;
    }
    if ((ag < -1 || ag > KEY_MAX_GPIO) || (bg < -1 || bg > KEY_MAX_GPIO) ||
        (af < 0 || af > KEY_RSS_NEXT) || (bf < 0 || bf > KEY_RSS_NEXT)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad gpio or func");
        return ESP_OK;
    }
    if (ag >= 0 && bg >= 0 && ag == bg) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "same gpio");
        return ESP_OK;
    }

    s_key.gpio[0] = ag; s_key.func[0] = af;
    s_key.gpio[1] = bg; s_key.func[1] = bf;
    keys_apply();

    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_i32(h, "key_a_gpio", (int32_t)ag);
        nvs_set_u8(h, "key_a_func", (uint8_t)af);
        nvs_set_i32(h, "key_b_gpio", (int32_t)bg);
        nvs_set_u8(h, "key_b_func", (uint8_t)bf);
        nvs_commit(h);
        nvs_close(h);
    } else {
        ESP_LOGW(TAG, "keys save failed (nvs)");
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":1}");
}

/* R3.6.0：模拟按键 HTTP 接口。页面「⏭ 模拟按键换图」按钮一直在调 /api/key/sim?k=0，
   但固件只注册了 /api/keys（复数），这个路由从未存在 → 一直 404「触发失败」。
   这里补上：解析 k（0/1），走与真实按键完全相同的 keys_sim()→keys_do() 路径，
   因此按钮行为与机身按键一致（含 RSS 开着时把「下一张」改成换下一个 RSS 源）。 */
static esp_err_t key_sim_handler(httpd_req_t *req)
{
    char qs[64], v[16];
    int k = 0;
    if (httpd_req_get_url_query_str(req, qs, sizeof(qs)) == ESP_OK &&
        httpd_query_key_value(qs, "k", v, sizeof(v)) == ESP_OK) {
        k = atoi(v);
    }
    if (k < 0 || k > 1) k = 0;
    int longp = 0;
    if (httpd_req_get_url_query_str(req, qs, sizeof(qs)) == ESP_OK &&
        httpd_query_key_value(qs, "long", v, sizeof(v)) == ESP_OK) {
        longp = atoi(v) ? 1 : 0;
    }
    keys_sim_ex(k, longp);
    char buf[96];
    int n = snprintf(buf, sizeof(buf), "{\"ok\":1,\"act\":\"%s\"}", keys_act_name(k));
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, buf, n);
}

void keys_register(httpd_handle_t server)
{
    static const httpd_uri_t routes[] = {
        { .uri = "/api/keys",     .method = HTTP_GET,  .handler = keys_get_handler,  .user_ctx = NULL },
        { .uri = "/api/keys",     .method = HTTP_POST, .handler = keys_post_handler, .user_ctx = NULL },
        { .uri = "/api/key/sim",  .method = HTTP_GET,  .handler = key_sim_handler,   .user_ctx = NULL },
        { .uri = "/api/key/sim",  .method = HTTP_POST, .handler = key_sim_handler,   .user_ctx = NULL },
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
        if (httpd_register_uri_handler(server, &routes[i]) != ESP_OK)
            ESP_LOGW(TAG, "register %s failed", routes[i].uri);
    }
}
