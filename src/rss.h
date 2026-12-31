#ifndef MOINK_RSS_H
#define MOINK_RSS_H

#include <stdint.h>
#include "esp_err.h"
#include "esp_http_server.h"

/*
 * RSS 订阅（R3.2.0，设备直连）
 *
 * 设备自己用 STA 走 HTTPS 拉 RSS / Atom（免页面参与），流式解析 XML：边收边
 * 只提取 <item>/<entry> 的 <title>，不缓存完整报文（历史 R2.5.0 的 24KB 静态
 * 报文缓冲正是 C3 堆溢出的根因）。每次只收前 3 条标题，绘成文本卡上屏。
 *
 * 配置（NVS 命名空间 "rss"）：
 *   feeds   每行一个 http(s) 订阅地址，最多 RSS_FEEDS_MAX 条
 *   on      开关（1 = 屏幕归 RSS 管）
 *   int_s   自动更新周期秒数（0 = 不参与定时）
 *   cur     下次轮到的源下标（多源轮换）
 *   last_ts / last_ok / fail  最近一次拉取状态（页面回显 / 排障）
 *
 * 与日历 / 相册轮播互斥（同一块屏只有一个主人）：rss 开后关掉它们，反之
 * calendar_set_off / carousel_set_off 的调用方也会调 rss_set_off()。
 *
 * 定时节奏（power.h 约定）：rss_next_in_s() 0 = 不参与 / 1 = 已到期 /
 * >1 = 距到期秒数；app_main 的 auto_wake 分支调 rss_boot_tick()（同步刷屏），
 * idle_monitor_task 每秒调 rss_auto_tick()（背起任务异步拉取）。
 */

#define RSS_FEEDS_MAX   4
#define RSS_URL_MAX     180
#define RSS_INT_MIN_S   900      /* 最小 15 分钟：每次要起 WiFi 拉取，再短电池扛不住 */
#define RSS_INT_MAX_S   86400
#define RSS_INT_DEFAULT_S 3600

/* 读 NVS 配置（在 settings / calendar / carousel 之前或之后均可，需 nvs_flash_init 后）。 */
void rss_init(void);

/* 开关。 */
int rss_on(void);
/* 关掉 RSS 并落 NVS（互斥副作用，只改配置不动屏）。返回 1 = 本次真的从开变关。 */
int rss_set_off(void);
/* 设周期并持久化；越界返回 ESP_ERR_INVALID_ARG 且状态不变；0 = 关闭定时。 */
esp_err_t rss_set_int(uint32_t v);

/* 定时节奏（power.h 约定）。 */
uint32_t rss_next_in_s(void);

/* 定时唤醒且到期：同步等 STA + 拉取 + 同步刷屏（15~25s 全刷）。
   返回 0 = 这一拍已消费（成功或已显示错误卡）；-1 = 未开启 / 无法绘制。 */
int rss_boot_tick(void);

/* 醒着窗口兜底：到期就消费一拍并起后台任务异步拉取（不阻塞 idle_monitor）。 */
void rss_auto_tick(void);

/* 立即拉一次（异步任务，页面手动 / 按键触发用）。0 = 已起任务，-1 = 忙 / 创建失败。 */
int rss_pull_async(void);

/* R3.2.2：换源 —— 立刻拉「下一个源」（cur 在一次拉取后已指向下一个）。
   0 = 已起任务，-1 = RSS 未开启 / 正忙。周期从此刻重新起算。 */
int rss_next_async(void);

/* 是否有拉取任务在跑（页面轮询状态用）。 */
int rss_busy(void);

/* 注册 /api/rss/{state,cfg,feeds,pull,next} 五个路由。 */
void rss_register(httpd_handle_t server);

#endif /* MOINK_RSS_H */
