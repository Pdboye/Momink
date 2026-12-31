#ifndef MOINK_KEYS_H
#define MOINK_KEYS_H

#include <stdint.h>
#include "esp_http_server.h"

/*
 * R2.5.0 实体按键（NVS 命名空间 "keys"）
 *
 * 两个按键各配一个 GPIO（按下接 GND，内部上拉）与一个动作：
 *   0 = 无动作 / 1 = 轮播下一张（RSS 开启时 = 换下一个源）/ 2 = 显示今天（兼容旧配置）
 *   / 3 = 日历显示今天 / 4 = RSS：换下一个源（R3.2.2）
 * 醒着时由 main.c 的 button_task 每 50ms 调 keys_poll()：低电平保持 >=80ms、
 * 松手（低→高）那一刻才执行一次，避免长按连发。模拟点击走 /api/key/sim。
 */

void keys_init(void);
void keys_register(httpd_handle_t server);

/* 每 50ms 调用一次；松手触发。 */
void keys_poll(void);

/* k=0 按键A / k=1 按键B；模拟一次按键，无动作时不做事。
 * keys_sim_ex 可模拟长按（RSS 阅读模式里长按 = 进/退文章详情）。 */
void keys_sim(int k);
void keys_sim_ex(int k, int long_press);

/* 供 /api/key/sim 回包与开机分流使用。 */
const char *keys_act_name(int k);   /* 动作名（含「无动作」） */
int keys_func(int k);               /* 配置里的动作号，未配返回 0 */
int keys_gpio(int k);               /* 配置里的 GPIO，未配返回 -1 */
uint64_t keys_wake_mask(void);      /* 0..5 中已配置的唤醒脚位掩码 */
int keys_woken_key(void);           /* 开机时低电平的自定义按键 0/1，否则 -1 */

#endif /* MOINK_KEYS_H */
