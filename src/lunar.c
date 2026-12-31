#include "lunar.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const uint32_t lunar_info[201] = {
    19416, 19168, 42352, 21717, 53856, 55632, 91476, 22176, 39632, 21970,
    19168, 42422, 42192, 53840, 119381, 46400, 54944, 44450, 38320, 84343,
    18800, 42160, 46261, 27216, 27968, 109396, 11104, 38256, 21234, 18800,
    25958, 54432, 59984, 28309, 23248, 11104, 100067, 37600, 116951, 51536,
    54432, 120998, 46416, 22176, 107956, 9680, 37584, 53938, 43344, 46423,
    27808, 46416, 86869, 19872, 42416, 83315, 21168, 43432, 59728, 27296,
    44710, 43856, 19296, 43748, 42352, 21088, 62051, 55632, 23383, 22176,
    38608, 19925, 19152, 42192, 54484, 53840, 54616, 46400, 46752, 103846,
    38320, 18864, 43380, 42160, 45690, 27216, 27968, 44870, 43872, 38256,
    19189, 18800, 25776, 29859, 59984, 27480, 23232, 43872, 38613, 37600,
    51552, 55636, 54432, 55888, 30034, 22176, 43959, 9680, 37584, 51893,
    43344, 46240, 47780, 44368, 21977, 19360, 42416, 86390, 21168, 43312,
    31060, 27296, 44368, 23378, 19296, 42726, 42208, 53856, 60005, 54576,
    23200, 30371, 38608, 19195, 19152, 42192, 118966, 53840, 54560, 56645,
    46496, 22224, 21938, 18864, 42359, 42160, 43600, 111189, 27936, 44448,
    84835, 37744, 18936, 18800, 25776, 92326, 59984, 27424, 108228, 43744,
    37600, 53987, 51552, 54615, 54432, 55888, 23893, 22176, 42704, 21972,
    21200, 43448, 43344, 46240, 46758, 44368, 21920, 43940, 42416, 21168,
    45683, 26928, 29495, 27296, 44368, 84821, 19296, 42352, 21732, 53600,
    59752, 54560, 55968, 92838, 22224, 19168, 43476, 42192, 53584, 62034,
    54560,
};

static const char lterm_info[201][31] = {
    "9778397bd097c36b0b6fc9274c91aa",
    "97b6b97bd19801ec9210c965cc920e",
    "97bcf97c3598082c95f8c965cc920f",
    "97bd0b06bdb0722c965ce1cfcc920f",

    "b027097bd097c36b0b6fc9274c91aa",
    "97b6b97bd19801ec9210c965cc920e",
    "97bcf97c359801ec95f8c965cc920f",
    "97bd0b06bdb0722c965ce1cfcc920f",

    "b027097bd097c36b0b6fc9274c91aa",
    "97b6b97bd19801ec9210c965cc920e",
    "97bcf97c359801ec95f8c965cc920f",
    "97bd0b06bdb0722c965ce1cfcc920f",

    "b027097bd097c36b0b6fc9274c91aa",
    "9778397bd19801ec9210c965cc920e",
    "97b6b97bd19801ec95f8c965cc920f",
    "97bd09801d98082c95f8e1cfcc920f",

    "97bd097bd097c36b0b6fc9210c8dc2",
    "9778397bd197c36c9210c9274c91aa",
    "97b6b97bd19801ec95f8c965cc920e",
    "97bd09801d98082c95f8e1cfcc920f",

    "97bd097bd097c36b0b6fc9210c8dc2",
    "9778397bd097c36c9210c9274c91aa",
    "97b6b97bd19801ec95f8c965cc920e",
    "97bcf97c3598082c95f8e1cfcc920f",

    "97bd097bd097c36b0b6fc9210c8dc2",
    "9778397bd097c36c9210c9274c91aa",
    "97b6b97bd19801ec9210c965cc920e",
    "97bcf97c3598082c95f8c965cc920f",

    "97bd097bd097c35b0b6fc920fb0722",
    "9778397bd097c36b0b6fc9274c91aa",
    "97b6b97bd19801ec9210c965cc920e",
    "97bcf97c3598082c95f8c965cc920f",

    "97bd097bd097c35b0b6fc920fb0722",
    "9778397bd097c36b0b6fc9274c91aa",
    "97b6b97bd19801ec9210c965cc920e",
    "97bcf97c359801ec95f8c965cc920f",

    "97bd097bd097c35b0b6fc920fb0722",
    "9778397bd097c36b0b6fc9274c91aa",
    "97b6b97bd19801ec9210c965cc920e",
    "97bcf97c359801ec95f8c965cc920f",

    "97bd097bd097c35b0b6fc920fb0722",
    "9778397bd097c36b0b6fc9274c91aa",
    "97b6b97bd19801ec9210c965cc920e",
    "97bcf97c359801ec95f8c965cc920f",

    "97bd097bd07f595b0b6fc920fb0722",
    "9778397bd097c36b0b6fc9210c8dc2",
    "9778397bd19801ec9210c9274c920e",
    "97b6b97bd19801ec95f8c965cc920f",

    "97bd07f5307f595b0b0bc920fb0722",
    "7f0e397bd097c36b0b6fc9210c8dc2",
    "9778397bd097c36c9210c9274c920e",
    "97b6b97bd19801ec95f8c965cc920f",

    "97bd07f5307f595b0b0bc920fb0722",
    "7f0e397bd097c36b0b6fc9210c8dc2",
    "9778397bd097c36c9210c9274c91aa",
    "97b6b97bd19801ec9210c965cc920e",

    "97bd07f1487f595b0b0bc920fb0722",
    "7f0e397bd097c36b0b6fc9210c8dc2",
    "9778397bd097c36b0b6fc9274c91aa",
    "97b6b97bd19801ec9210c965cc920e",

    "97bcf7f1487f595b0b0bb0b6fb0722",
    "7f0e397bd097c35b0b6fc920fb0722",
    "9778397bd097c36b0b6fc9274c91aa",
    "97b6b97bd19801ec9210c965cc920e",

    "97bcf7f1487f595b0b0bb0b6fb0722",
    "7f0e397bd097c35b0b6fc920fb0722",
    "9778397bd097c36b0b6fc9274c91aa",
    "97b6b97bd19801ec9210c965cc920e",

    "97bcf7f1487f531b0b0bb0b6fb0722",
    "7f0e397bd097c35b0b6fc920fb0722",
    "9778397bd097c36b0b6fc9274c91aa",
    "97b6b97bd19801ec9210c965cc920e",

    "97bcf7f1487f531b0b0bb0b6fb0722",
    "7f0e397bd07f595b0b6fc920fb0722",
    "9778397bd097c36b0b6fc9274c91aa",
    "97b6b97bd19801ec9210c9274c920e",

    "97bcf7f0e47f531b0b0bb0b6fb0722",
    "7f0e397bd07f595b0b0bc920fb0722",
    "9778397bd097c36b0b6fc9210c91aa",
    "97b6b97bd197c36c9210c9274c920e",

    "97bcf7f0e47f531b0b0bb0b6fb0722",
    "7f0e397bd07f595b0b0bc920fb0722",
    "9778397bd097c36b0b6fc9210c8dc2",
    "9778397bd097c36c9210c9274c920e",

    "97b6b7f0e47f531b0723b0b6fb0722",
    "7f0e37f5307f595b0b0bc920fb0722",
    "7f0e397bd097c36b0b6fc9210c8dc2",
    "9778397bd097c36b0b70c9274c91aa",

    "97b6b7f0e47f531b0723b0b6fb0721",
    "7f0e37f1487f595b0b0bb0b6fb0722",
    "7f0e397bd097c35b0b6fc9210c8dc2",
    "9778397bd097c36b0b6fc9274c91aa",

    "97b6b7f0e47f531b0723b0b6fb0721",
    "7f0e27f1487f595b0b0bb0b6fb0722",
    "7f0e397bd097c35b0b6fc920fb0722",
    "9778397bd097c36b0b6fc9274c91aa",

    "97b6b7f0e47f531b0723b0b6fb0721",
    "7f0e27f1487f531b0b0bb0b6fb0722",
    "7f0e397bd097c35b0b6fc920fb0722",
    "9778397bd097c36b0b6fc9274c91aa",

    "97b6b7f0e47f531b0723b0b6fb0721",
    "7f0e27f1487f531b0b0bb0b6fb0722",
    "7f0e397bd097c35b0b6fc920fb0722",
    "9778397bd097c36b0b6fc9274c91aa",

    "97b6b7f0e47f531b0723b0b6fb0721",
    "7f0e27f1487f531b0b0bb0b6fb0722",
    "7f0e397bd07f595b0b0bc920fb0722",
    "9778397bd097c36b0b6fc9274c91aa",

    "97b6b7f0e47f531b0723b0787b0721",
    "7f0e27f0e47f531b0b0bb0b6fb0722",
    "7f0e397bd07f595b0b0bc920fb0722",
    "9778397bd097c36b0b6fc9210c91aa",

    "97b6b7f0e47f149b0723b0787b0721",
    "7f0e27f0e47f531b0723b0b6fb0722",
    "7f0e397bd07f595b0b0bc920fb0722",
    "9778397bd097c36b0b6fc9210c8dc2",

    "977837f0e37f149b0723b0787b0721",
    "7f07e7f0e47f531b0723b0b6fb0722",
    "7f0e37f5307f595b0b0bc920fb0722",
    "7f0e397bd097c35b0b6fc9210c8dc2",

    "977837f0e37f14998082b0787b0721",
    "7f07e7f0e47f531b0723b0b6fb0721",
    "7f0e37f1487f595b0b0bb0b6fb0722",
    "7f0e397bd097c35b0b6fc9210c8dc2",

    "977837f0e37f14998082b0787b06bd",
    "7f07e7f0e47f531b0723b0b6fb0721",
    "7f0e27f1487f531b0b0bb0b6fb0722",
    "7f0e397bd097c35b0b6fc920fb0722",

    "977837f0e37f14998082b0787b06bd",
    "7f07e7f0e47f531b0723b0b6fb0721",
    "7f0e27f1487f531b0b0bb0b6fb0722",
    "7f0e397bd097c35b0b6fc920fb0722",

    "977837f0e37f14998082b0787b06bd",
    "7f07e7f0e47f531b0723b0b6fb0721",
    "7f0e27f1487f531b0b0bb0b6fb0722",
    "7f0e397bd07f595b0b0bc920fb0722",

    "977837f0e37f14998082b0787b06bd",
    "7f07e7f0e47f531b0723b0b6fb0721",
    "7f0e27f1487f531b0b0bb0b6fb0722",
    "7f0e397bd07f595b0b0bc920fb0722",

    "977837f0e37f14998082b0787b06bd",
    "7f07e7f0e47f149b0723b0787b0721",
    "7f0e27f0e47f531b0b0bb0b6fb0722",
    "7f0e397bd07f595b0b0bc920fb0722",

    "977837f0e37f14998082b0723b06bd",
    "7f07e7f0e37f149b0723b0787b0721",
    "7f0e27f0e47f531b0723b0b6fb0722",
    "7f0e397bd07f595b0b0bc920fb0722",

    "977837f0e37f14898082b0723b02d5",
    "7ec967f0e37f14998082b0787b0721",
    "7f07e7f0e47f531b0723b0b6fb0722",
    "7f0e37f1487f595b0b0bb0b6fb0722",

    "7f0e37f0e37f14898082b0723b02d5",
    "7ec967f0e37f14998082b0787b0721",
    "7f07e7f0e47f531b0723b0b6fb0722",
    "7f0e37f1487f531b0b0bb0b6fb0722",

    "7f0e37f0e37f14898082b0723b02d5",
    "7ec967f0e37f14998082b0787b06bd",
    "7f07e7f0e47f531b0723b0b6fb0721",
    "7f0e37f1487f531b0b0bb0b6fb0722",

    "7f0e37f0e37f14898082b072297c35",
    "7ec967f0e37f14998082b0787b06bd",
    "7f07e7f0e47f531b0723b0b6fb0721",
    "7f0e27f1487f531b0b0bb0b6fb0722",

    "7f0e37f0e37f14898082b072297c35",
    "7ec967f0e37f14998082b0787b06bd",
    "7f07e7f0e47f531b0723b0b6fb0721",
    "7f0e27f1487f531b0b0bb0b6fb0722",

    "7f0e37f0e366aa89801eb072297c35",
    "7ec967f0e37f14998082b0787b06bd",
    "7f07e7f0e47f149b0723b0787b0721",
    "7f0e27f1487f531b0b0bb0b6fb0722",

    "7f0e37f0e366aa89801eb072297c35",
    "7ec967f0e37f14998082b0723b06bd",
    "7f07e7f0e47f149b0723b0787b0721",
    "7f0e27f0e47f531b0723b0b6fb0722",

    "7f0e37f0e366aa89801eb072297c35",
    "7ec967f0e37f14998082b0723b06bd",
    "7f07e7f0e37f14998083b0787b0721",
    "7f0e27f0e47f531b0723b0b6fb0722",

    "7f0e37f0e366aa89801eb072297c35",
    "7ec967f0e37f14898082b0723b02d5",
    "7f07e7f0e37f14998082b0787b0721",
    "7f07e7f0e47f531b0723b0b6fb0722",

    "7f0e36665b66aa89801e9808297c35",
    "665f67f0e37f14898082b0723b02d5",
    "7ec967f0e37f14998082b0787b0721",
    "7f07e7f0e47f531b0723b0b6fb0722",

    "7f0e36665b66a449801e9808297c35",
    "665f67f0e37f14898082b0723b02d5",
    "7ec967f0e37f14998082b0787b06bd",
    "7f07e7f0e47f531b0723b0b6fb0721",

    "7f0e36665b66a449801e9808297c35",
    "665f67f0e37f14898082b072297c35",
    "7ec967f0e37f14998082b0787b06bd",
    "7f07e7f0e47f531b0723b0b6fb0721",

    "7f0e26665b66a449801e9808297c35",
    "665f67f0e37f1489801eb072297c35",
    "7ec967f0e37f14998082b0787b06bd",
    "7f07e7f0e47f531b0723b0b6fb0721",

    "7f0e27f1487f531b0b0bb0b6fb0722",

};

/* R2.4.0b: 删掉 gan/zhi/animals/n_str1..3 —— 固件渲染走字模点阵（cal_font2），
   不需要汉字名字符串；留着会被 ESP-IDF 的 -Werror=unused-const-variable 判死。
const char *const lunar_term[24] = { ... } 保留：接口导出，供调试/扩展用。 */
const char *const lunar_term[24] = { "小寒","大寒","立春","雨水","惊蛰","春分","清明","谷雨","立夏","小满","芒种","夏至","小暑","大暑","立秋","处暑","白露","秋分","寒露","霜降","立冬","小雪","大雪","冬至" };
/* 建除宜忌（与页面 GCAL_JIAN_YI / GCAL_JIAN_JI 逐条一致） */
static const char *const jian_yi[12][3] = {
    { "出行","上任","见贵" }, { "扫除","疗病","出行" }, { "祭祀","祈福","开市" },
    { "修饰","平治","祭祀" }, { "祭祀","订盟","安床" }, { "捕捉","造屋","栽植" },
    { "破屋","坏垣","求医" }, { "安床","祭祀","祈福" }, { "开市","交易","入学" },
    { "纳财","进人口","捕捉" }, { "祭祀","开市","入学" }, { "筑堤","埋葬","修补" }
};
static const char *const jian_ji[12][3] = {
    { "动土","开仓","" }, { "求官","赴任","" }, { "服药","栽种","" },
    { "栽种","动土","" }, { "诉讼","出行","" }, { "开市","交易","" },
    { "嫁娶","开市","" }, { "出行","安葬","" }, { "诉讼","争执","" },
    { "出行","安葬","" }, { "安葬","放水","" }, { "开市","出行","" }
};
const char *lunar_jian_yi(int jian, int k){ return jian_yi[jian][k]; }
const char *lunar_jian_ji(int jian, int k){ return jian_ji[jian][k]; }

/* ---------- 月历算术（与 solarlunar 同构） ---------- */

/* 公历 -> 天数（proleptic Gregorian），免时区免 time_t。 */
static long days_from_civil(int y, int m, int d)
{
    y -= (m <= 2);
    long era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (unsigned)((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1);
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (long)doe - 719468;
}

int leap_month(int y){ return lunar_info[y - 1900] & 0xf; }

int leap_days(int y)
{
    if (!leap_month(y)) return 0;
    return (lunar_info[y - 1900] & 0x10000) ? 30 : 29;
}

static int l_year_days(int y)
{
    int e = 348;
    for (unsigned f = 32768; f > 8; f >>= 1)
        if (lunar_info[y - 1900] & f) e++;
    return e + leap_days(y);
}

static int month_days(int y, int m)
{
    if (m > 12 || m < 1) return -1;
    return (lunar_info[y - 1900] & (0x10000 >> m)) ? 30 : 29;
}

/* 节气日（getTerm）：lterm_info[y-1900] 30 个 hex 字符 = 6 段每段 5 hex。
 * 与 solarlunar getTerm 同构：先把 5 hex **转成十进制字符串**，再按
 * [日][时2][日][时2] 取数位 —— 日 1 位、时 2 位，共 4 个节气/段。
 * （直接取 hex 字符会差几天，已在 2026-12 大雪/冬至对照中验证。） */
static int get_term(int y, int n)     /* n = 1..24，返回当日日期（无则 -1） */
{
    if (y < 1900 || y > 2100 || n < 1 || n > 24) return -1;
    const char *e = lterm_info[y - 1900];
    char hex[6];
    memcpy(hex, e + ((n - 1) / 4) * 5, 5);
    hex[5] = 0;
    unsigned long v = strtoul(hex, NULL, 16);
    char dec[16];
    snprintf(dec, sizeof(dec), "%lu", v);
    const int k = (n - 1) % 4;
    const int base = (k / 2) * 3;
    const int len = (int)strlen(dec);
    if (k % 2 == 0)
        return (base < len) ? dec[base] - '0' : -1;
    /* 时占 2 位，可能被十进制截短：JS parseInt 吃到几位算几位 */
    int val = 0, got = 0;
    for (int i = base + 1; i <= base + 2 && i < len; i++) { val = val * 10 + (dec[i] - '0'); got++; }
    return got ? val : -1;
}

int lunar_from_solar(int y, int m, int d, lunar_date_t *out)
{
    if (y < 1900 || y > 2100 || m < 1 || m > 12 || d < 1 || d > 31) return -1;
    if (y == 1900 && m == 1 && d < 31) return -1;
    /* 下面三个循环与 solarlunar solar2lunar 逐句同构（循环变量语义一致：退出时
       已自增到「最后减的年份/月份 + 1」），不做任何“翻译式”改写。 */
    long n = days_from_civil(y, m, d) - days_from_civil(1900, 1, 31);

    int r = 0, i;
    for (i = 1900; i < 2101 && n > 0; i++) { r = l_year_days(i); n -= r; }
    if (n < 0) { n += r; i--; }
    int yl = i;

    int leap = leap_month(yl), isLeap = 0;
    int r2 = 0, lm;
    for (lm = 1; lm < 13 && n > 0; lm++) {
        if (leap > 0 && lm == leap + 1 && !isLeap) {
            --lm; isLeap = 1;
            r2 = leap_days(yl);
        } else {
            r2 = month_days(yl, lm);
        }
        if (isLeap && lm == leap + 1) isLeap = 0;
        n -= r2;
    }
    if (n == 0 && leap > 0 && lm == leap + 1) {
        if (isLeap) isLeap = 0;
        else { isLeap = 1; --lm; }
    }
    if (n < 0) { n += r2; --lm; }

    out->lYear = yl;
    out->lMonth = lm;
    out->lDay = (int)n + 1;
    out->isLeap = isLeap;
    /* 节气：当天的两个候选（小寒起 2*f-1 / 2*f，lunar_term 下标 0..23） */
    int t1 = get_term(y, 2 * m - 1), t2 = get_term(y, 2 * m);
    out->term = (t1 == d) ? (2 * m - 2) : ((t2 == d) ? (2 * m - 1) : -1);
    /* 年干支：立春（第 3 个节气）之前算前一年（与 solarlunar gzYear 同口径） */
    int gz = y - 4;
    int lichun = get_term(y, 3);
    if (lichun > 0 &&
        days_from_civil(y, m, d) < days_from_civil(y, 2, lichun)) gz = y - 5;
    out->gzYearStem = ((gz % 10) + 10) % 10;
    out->gzYearBranch = ((gz % 12) + 12) % 12;
    out->animal = (((yl - 4) % 12) + 12) % 12;
    return 0;
}

/* ---------- R2.5.9：月干支 / 日干支（新深色日历版式底部用） ---------- */

/* 月干支：以 12 节（小寒 n=1 / 立春 n=3 / … / 大雪 n=23，均为奇数项）为月界，
   d >= 节气日换月（主流口径）。月支 = 节序 s 对应 (s+1)/2 mod 12（小寒→丑1 … 大雪→子0）。
   月干按「五虎遁」从节气年正月（寅月）起推：寅月干 = (节气年干*2 + 2)，逐月 +1。
   节气年：寅月（立春）起为 y 年；1 月的小寒前（子月）与小寒起的丑月都属 y-1 年。
   返回 0 成功（*gm 0..9 干，*gb 0..11 支）；参数非法返回 -1。 */
int lunar_gz_month(int y, int m, int d, int *gm, int *gb)
{
    if (y < 1900 || y > 2100 || m < 1 || m > 12 || d < 1 || d > 31) return -1;
    int s, yg;                          /* s = 当前节气月的节序(奇数 1..23)，yg = 节气年 */
    if (m == 1) {
        const int xh = get_term(y, 1);  /* 小寒 */
        if (xh > 0 && d >= xh) { s = 1;  yg = y - 1; }   /* 小寒起的丑月，属上年节气年 */
        else                   { s = 23; yg = y - 1; }   /* 小寒前的子月（上年大雪月） */
    } else {
        const int jie = 2 * m - 1;      /* 2 月立春=3 … 12 月大雪=23 */
        const int tday = get_term(y, jie);
        if (tday > 0 && d >= tday) { s = jie;     yg = y;     }
        else if (m == 2)           { s = 1;       yg = y - 1; }   /* 立春前 = 丑月 */
        else                       { s = jie - 2; yg = y;     }   /* 前一节月（同一年） */
        if (s <= 0) return -1;
    }
    const int branch = ((s + 1) / 2) % 12;
    const int stem_y = (((yg - 4) % 10) + 10) % 10;
    const int stem = (stem_y * 2 + 2 + ((branch - 2 + 12) % 12)) % 10;
    if (gm) *gm = stem;
    if (gb) *gb = branch;
    return 0;
}

/* 日干支：儒略日锚点法。锚 1900-01-01 = 甲戌（六十甲子序号 10），
   已用 2000-01-01 = 戊午（54）验证。返回 0..59（干 = v/10? 否——干 = v%10，支 = v%12）。 */
int lunar_gz_day(int y, int m, int d)
{
    if (y < 1900 || y > 2100) return -1;
    long n = days_from_civil(y, m, d) - days_from_civil(1900, 1, 1);
    return (int)(((n + 10) % 60) + 60) % 60;
}
