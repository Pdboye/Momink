/* 由 tools/make_lunar_from_page.py 生成（数据 1:1 取自控制页内嵌 solarlunar v2.0.7）。
 * 农历 / 节气 / 干支 / 生肖的本地推算 —— 整屏日历要在无网换日时刻自己渲染，
 * 且必须与页面预览（同一份数据源）逐字一致。
 * 覆盖 1900..2100；lunar_info 201 项（每项一个公历年），lterm_info 201 项
 * （每项 30 个 hex 字符，压着 24 个节气的 [日,时] —— 与 solarlunar getTerm 同构）。
 */
#ifndef MOINK_LUNAR_H
#define MOINK_LUNAR_H

#include <stdint.h>

typedef struct {
    int lYear, lMonth, lDay;
    int isLeap;        /* 0/1 */
    int term;          /* 节气序号 0..23（lunar_term），当日无节气 = -1 */
    int gzYearStem, gzYearBranch;   /* 立春校正后的年干支下标 0..9 / 0..11 */
    int animal;        /* 生肖下标 0..11 */
} lunar_date_t;

/* 公历 -> 农历。y/m/d 合法（1900..2100，且不在 1900-01-31 前）返回 0，否则 -1。 */
int lunar_from_solar(int y, int m, int d, lunar_date_t *out);

/* 建除十二神下标 0..11（与页面 gcalLines 同口径：农历日减一 mod 12）。
   yi/ji 词组各 3 条（UTF-8），查表见 lunar_jian_yi / lunar_jian_ji。 */
const char *lunar_jian_yi(int jian, int k);   /* k = 0..2 */
const char *lunar_jian_ji(int jian, int k);

/* R2.5.9：月干支 / 日干支（新深色日历底部信息栏）。
   lunar_gz_month：*gm 干 0..9，*gb 支 0..11（子0）；成功返回 0。
   lunar_gz_day：返回六十甲子序号 0..59（干 = v%10，支 = v%12）；失败 -1。 */
int lunar_gz_month(int y, int m, int d, int *gm, int *gb);
int lunar_gz_day(int y, int m, int d);

#endif /* MOINK_LUNAR_H */
