#ifndef MOINK_CAL_FACE_H
#define MOINK_CAL_FACE_H

#include <stdint.h>

/*
 * 日历版面（R1.5.0 功能1，四套样式）
 *
 *   CAL_STYLE_WARM「暖纸」 参考图 vibe_images/moinkp-b1_1791121171918_484127fb.png
 *     顶部奶黄块（块内三行全黑字：整月名+年 / 大号日期 / 星期）+ 白区无格线月格；
 *     今日 = 黑底反白圆，节假日 = 数字下方红点。
 *   CAL_STYLE_GRID「红格」 参考图 vibe_images/moinkp-a1_1791121137322_2b831f8d.png
 *     白底 + 顶行小字「年 / 月」+ 超大红色日期与红色星期 + 细线格月格；
 *     今日 = 整格红底反白，节假日 = 整格黄底黑字。
 *   CAL_STYLE_FLAP「翻页牌」 参考图 vibe_images/moinkp-c1_1791121231686_be3a5195.png
 *     整页 16 px 黑圆角外框 + 底部芥末带；左上黑圆角牌里白色大日期被一条中缝切断
 *     （左右各一个铰粒），右栏 = 月名 + 红色「年 / 星期」；下半圆角框月格，
 *     **列 0 = 周日**、列间细竖线，周末与节假日数字为红，今日 = 贴字描边胶囊，
 *     节假日 = 数字下方一个红点（点有专属道，压不到下一行）。
 *   CAL_STYLE_PUNCH「打卡点阵」 参考图 vibe_images/moinkp-d1_1791121267322_5034f832.png
 *     顶部黑圆角牌（月面白 / 年面芥末）+ 牌下悬垂的红色大日期 + 左侧星期；
 *     下面大圆角框里**每行 5 个圆按自然日排**（不按周对齐），状态优先级
 *     今日红 > 已过黑 > 节日芥末 > 未至描边（已过优先，连休不会把上半月刷黄）；
 *     框底图例 ● 已过 ● 今天 ● 节日 ○ 未至。
 *   四套共用字模、月历算术和节假日表（cal_face.c 里的 HOLS，按年填区间），
 *   差别在配色、字号档位与「今日 / 节假日」怎么标。
 *   样式名取自情绪板的方案 B1 / A1 / C / D（文件名后缀），但 C 标识符刻意不叫 B1/A1 ——
 *   本项目里 A1 已经是墨水屏驱动模式的名字（a1_mode / 「A1 驱动」），撞名会读晕。
 *
 * 画布是**竖版逻辑坐标**（u 向右 0..551、v 向下 0..767），落进设备帧时按 90°
 * 旋转直接写入 768x552 的 2bpp 缓冲 —— 不存在第二块缓冲，也不做整幅旋转。
 * 设备保持横屏帧契约不变（api=2），用户把机器竖过来贴即可。
 *
 * 字全部来自 tools/make_cal_font.py 烘出的 1bpp 点阵（设备端没有字体引擎）。
 * 一张版面只说一种语言：EN 用拉丁档（l48 / l32 / l24），ZH 用 32 px 汉字 + 数字，
 * 不出现「英文月份 + 中文表头」这种混排。
 */

/* 设备帧几何：与传图 / 轮播同一块缓冲、同一种 2bpp 布局。 */
#define EPD_CAL_W   768
#define EPD_CAL_H   552

/* 版面语言：与 NVS 的 cal_lang 同值，页面 / 固件 / 版面三方共用这一个口径。 */
#define CAL_LANG_ZH 0
#define CAL_LANG_EN 1

/* 版面样式：与 NVS 的 cal_style 同值。默认深色大字（R2.5.9 起为新默认）。 */
#define CAL_STYLE_WARM   0
#define CAL_STYLE_GRID   1
#define CAL_STYLE_FLAP   2      /* C 翻页牌 + 竖列周 */
#define CAL_STYLE_PUNCH  3      /* D 打卡点阵 */
#define CAL_STYLE_NEO    4      /* R2.5.9 深色大字（用户 PS 参考图） */
#define CAL_STYLE_N      5      /* 合法值 = 0 .. CAL_STYLE_N-1，页面与固件同一口径 */

/*
 * R2.5.0：暖纸月历整屏自定义档位（与页面 drawCalPreview 同口径）。
 * ts 上部字号 0小/1标准/2大；tc 上部配色 0默认/1全黑/2全红；
 * hc 周末与今日数字配色 0红/1黑/2黄；ys 宜忌字号 0/1/2；
 * yc 宜忌配色 0宜黑忌红/1全黑/2全红；ycen 宜忌三行居中。
 * R2.5.9 新增四色任选（0黑 1白 2黄 3红，与 C_K/C_W/C_Y/C_R 同值），只用于深色样式：
 * bg 背景 / mon 月份 / day 日期 / lun 农历行 / grid 普通日期 / hol 周末节假日 /
 * today 今日角标 / yi 宜 / ji 忌。
 */
typedef struct {
    uint8_t ts, tc, hc, ys, yc, ycen;
    uint8_t bg, mon, day, lun, grid, hol, today, yi, ji;
    uint8_t edge;   /* R2.6.0：上部月/日大字的描边色（0黑 1白 2黄 3红），与字色独立可调 */
} cal_style_t;
/* NULL = 恢复默认（深色大字参考图配色）。 */
void cal_face_set_style(const cal_style_t *st);

typedef struct {
    int year;    /* 公历年 */
    int month;   /* 1..12 */
    int day;     /* 1..31 */
    int wday;    /* 0 = 周日（gmtime 口径） */
    int lang;    /* CAL_LANG_ZH / CAL_LANG_EN */
    int style;   /* CAL_STYLE_WARM / GRID / FLAP / PUNCH（0 .. CAL_STYLE_N-1） */
    /* R2.6.1：天气（页面 fetch Open-Meteo 后推给设备；设备只存 + 渲染，无 TLS）。
       w_on=0 不画天气行；w_temp = 温度×10（如 255=25.5℃，-55=-5.5℃）；
       w_code = WMO weather code（0晴 1/2多云 3阴 45/48雾 51..67雨 71..77雪 80..82阵雨 95..99雷）。 */
    int w_on;
    int w_temp;      /* 今日温度×10（顶部天气行用，取当日 lo/hi 中值） */
    int w_code;      /* 今日 WMO code */
    /* R2.7.0：15 天逐日预报（指针，调用方保证渲染期间有效）。
       w_date0 = 首日 yyyymmdd；w_n = 有效天数；三数组下标 0 对应 w_date0。
       为 NULL 或 w_n=0 时只画顶部今日天气行，不画格内角标。 */
    uint32_t w_date0;
    uint8_t  w_n;
    const int16_t *w_lo;
    const int16_t *w_hi;
    const uint8_t *w_dcode;
    /* R3.2.0：天气拉取状态，供顶部天气行显示「更新于 HH:MM」/「获取失败」。
       w_ts = 最近一次成功拉取的 wall 秒（本地时分 = (w_ts % 86400)/3600 等）。
       w_fail = 0 正常/成功；3 未连 STA；4 未校时；5 请求或解析失败。 */
    uint32_t w_ts;
    uint8_t  w_fail;
} cal_date_t;

/*
 * 把当天日历画进 2bpp 帧缓冲（长度必须为 EPD_CAL_W/4*EPD_CAL_H = 105984 字节）。
 * 内部自行清底，调用方不必预填。user = const cal_date_t *，不可为 NULL。
 * 成功返回 0。
 */
/* R3.2.0：RSS 拉取结果文本卡（异步绘制回调的 user 指针）。 */
typedef struct {
    const char *const *lines;   /* 文章标题（列表卡）或提示文案（提示卡），最多 5 条 */
    int n;                      /* 条数，最多 5 */
    const char *title;          /* 顶部标题（源主机名），可为空 */
    uint8_t plain;              /* R3.3.0：1 = 居中提示卡（失败 / 未配置）；0 = 标题列表卡 */
} cal_text_card_t;

int cal_face_draw_text_card(uint8_t *fb, void *user);

int cal_face_draw(uint8_t *fb, void *user);

#endif /* MOINK_CAL_FACE_H */
