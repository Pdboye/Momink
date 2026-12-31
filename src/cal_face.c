/*
 * 墨印 · MoInk — 日历版面（R1.5.0 功能1；R2.4.0 暖纸月历整版重做）
 *
 * R2.4.0：暖纸样式（WARM）改为与控制页日历预览 **1:1 同款**的暖纸月历 ——
 *   大月号 + 年（左上）/ 农历干支行 + 生肖行（右上，红色）/ 星期表头（列 0 = 周日，
 *   周末红）/ 月格（数字 d32 + 农历小字 c16，今日 = 黄色圆角块）/ 底部今日宜忌
 *   （宜黑 忌红 节日行）。农历 / 节气 / 干支 / 生肖 / 建除全部在固件本地推算
 *   （lunar.c，数据源与页面预览同源），换日无网也不缺字。其余三套样式
 *   （红格 / 翻页牌 / 打卡点阵）保持 R1.5.0 原样不动。
 *
 * 四套（历史版式）都是情绪板方案的 1:1 复刻（见 spark-output/context/board.json 的 device_mapping），
 * 样式名在代码里叫 WARM/GRID/FLAP/PUNCH，因为 "A1" 已经是面板驱动模式名（a1_mode）：
 *   红格 CAL_STYLE_GRID = 方案 A1，vibe_images/moinkp-a1_1791121137322_2b831f8d.png
 *     白底，顶行小字「年 / 整月名」（黑），超大日期 + 星期（**红**），
 *     下面月格：**外框大圆角描边** + 直角内部分格线，今日 = 圆角红底反白，
 *     节假日 = 圆角黄底黑字（色块与格线之间留白，圆角才读得出来）。
 *   翻页牌 CAL_STYLE_FLAP = 方案 C，vibe_images/moinkp-c1_1791121231686_be3a5195.png
 *     整页 16 px 黑圆角外框 + 底边一条芥末带（带子盖住外框下沿，与参考图一致）；
 *     左上黑圆角牌 = 白色大日期 + 一条横切中缝 + 左右两个铰粒（四色下缝只能画黑，
 *     牌本身是黑的，缝读得出来的唯一地方就是切断白字那一段）；右栏月名（黑）+
 *     年 / 星期（**红**）；下半 = 圆角描边月格，**列 0 = 周日**、列间一条细竖线，
 *     周末与节假日的数字为红，今日 = 贴着数字的描边胶囊，节假日 = 数字下一个红点。
 *   打卡点阵 CAL_STYLE_PUNCH = 方案 D，vibe_images/moinkp-d1_1791121267322_5034f832.png
 *     顶部黑圆角牌（月面白、年芥末）；牌下悬垂一个红色大日期（既不压牌也不压框），
 *     同一水平线左边是星期；下面大圆角框里**每行 5 个圆、按自然日顺序**排
 *     （不按周对齐），状态优先级 今日红 > 已过黑 > 节日芥末 > 未至描边
 *     （已过优先，连休不会把上半月刷成一片黄）；框底一行图例，四颗点与四态对应。
 *   四套共用同一批字模、同一条中线、同一张月格算术与同一份节假日表，
 *   差别只在配色、字号档位和「今日 / 节假日」怎么标。凡带框的地方都是大 R 角。
 *
 * 面板只有 K/W/Y/R 四色、没有灰度，也读不到参考图的奶油白：暖纸的奶黄底用
 * Y/W 斜纹（4 格上 3 格黄）在观看距离上混色（块内一律黑字 —— 白字压在斜纹上
 * 边缘会起毛，而且白对纯黄只有 1.07:1 的对比，根本读不出）；红格的红 / 黄是实色。
 * 参考图里节假日格内那行小字节日名（"Indigenous Peoples' Day"）**不做**：
 * 设备最小字模 32 px ≈ 6 mm，塞进 74 px 宽的格子既放不下也读不清。
 *
 * 竖版画布 552x768 画好后旋进 768x552 的 2bpp 帧，全程只有一块 106 KB 缓冲。
 * 帧字节布局（与 epd_drv.c / 页面 packIdx 同一口径）：
 *   行 y 存在缓冲第 (H-1-y) 行（自下而上），行内字节按 x 倒序 = (RB-1-(x>>2))，
 *   像素 x 在该字节的 ((x&3)<<1) 位；色码 0K 1W 2Y 3R，白底 = 0x55。
 */
#include "cal_face.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "cal_font.h"
#include "cal_font2.h"
#include "lunar.h"

#define PHYS_W        EPD_CAL_W        /* 768 */
#define PHYS_H        EPD_CAL_H        /* 552 */
#define RB            (PHYS_W / 4)     /* 192 字节/行 */
#define FB_LEN        (RB * PHYS_H)

#define LW            PHYS_H           /* 竖版画布宽 552 */
#define LH            PHYS_W           /* 竖版画布高 768 */
#define MID           (LW / 2)         /* 276，所有行按这条中线左右对称 */

#define C_K 0
#define C_W 1
#define C_Y 2
#define C_R 3

/* R2.5.0：整屏月历档位（页面 calTake / cfg 的 ts tc hc ys yc ycen）。
   全局只由 calendar_show 在提交绘制前设一次；render_once 里 draw 是当场调用的，
   异步的是后面的 EPD 刷新，所以回调读到的始终是这一帧对应的档位。 */
/* 末位 = edge（描边色，默认白 1） */
static cal_style_t g_st = { 1, 0, 0, 1, 0, 1, 0, 3, 2, 1, 1, 3, 1, 2, 3, 1 };

void cal_face_set_style(const cal_style_t *st)
{
    static const cal_style_t def = { 1, 0, 0, 1, 0, 1, 0, 3, 2, 1, 1, 3, 1, 2, 3, 1 };
    if (!st) st = &def;
    g_st.ts    = (st->ts <= 2) ? st->ts : def.ts;
    g_st.tc    = (st->tc <= 2) ? st->tc : def.tc;
    g_st.hc    = (st->hc <= 2) ? st->hc : def.hc;
    g_st.ys    = (st->ys <= 2) ? st->ys : def.ys;
    g_st.yc    = (st->yc <= 2) ? st->yc : def.yc;
    g_st.ycen  = st->ycen ? 1 : 0;
    /* R2.5.9 四色任选（0黑 1白 2黄 3红），非法值回默认；末位 edge 默认白 */
    static const uint8_t dcol[10] = { 0, 3, 2, 1, 1, 3, 1, 2, 3, 1 };
    const uint8_t *in  = &st->bg;
    uint8_t       *out = &g_st.bg;
    for (int i = 0; i < 10; i++) out[i] = (in[i] <= 3) ? in[i] : dcol[i];
}

/*
 * 竖版贴横屏的两种装法。默认 0 = 把设备**逆时针**转 90°（右边那条边变成顶）读正；
 * 真机装反（字是倒的）就把这里改成 1 重编 —— 只有这一个开关，别处不用动。
 */
#define CAL_ROT_FLIP  0

/* ---------- 版式（逻辑坐标，改这里即可整体挪版） ----------
 * 四套样式的月格共用同一份纵向预算思路：表头贴着一段留白落在块下方，
 * 行高 = 剩余高度 / 实际行数（限幅），所以 5 行的月份不会被拉出半个空页。
 *
 * 暖纸：14 ┌ 奶黄斜纹块 268（**圆角 44**；月+年 70 / 大日期 86..206 / 星期 256）282
 *        ├ 表头 334
 *        └ 月格 354 .. ≤754（5~6 行，无格线）
 * 红格：14 ┌ 顶行「年 / 月」52
 *        ├ 超大红日期 66..246 / 红星期 290
 *        ├ 表头 344
 *        └ 月格 358 .. ≤754（5~6 行，**外框圆角 34** + 直角格线 + 圆角色块）
 * 翻页牌：0 ┌ 黑外框 16（圆角 34）
 *        ├ 黑牌 40,50 237x319（白色大日期 + 中缝 209 + 左右铰粒）
 *        │    右栏 299..510：月名基线 96 / 红年 312 / 红星期 362
 *        ├ 月格框 40,392 473x339（圆角 26）：表头基线 437、行带 450..710、点道 10
 *        └ 底部芥末带 746..767（22 高）
 * 打卡点阵：黑牌 24,26 505x95（圆角 26；月面白基线 90 / 年芥末）
 *        ├ 悬垂红大日期 右边缘 507、盒顶 122（墨迹 128..191，上下各让开 8 / 11）
 *        ├ 星期基线 174 @ u 48
 *        └ 框 30,202 493x539（圆角 30）：5 列 x 7 行圆，图例基线 700
 */

#define MARGIN        14           /* 四周留白（不画外框） */
#define NUM_H         24           /* d32 数字墨迹高（基线以上），行内垂直居中按它算 */

/* 月格列几何（两套共用）：7 列 x 74 = 518，左右各留 17 */
#define GRID_U        (MARGIN + 3)
#define GRID_CELL_W   74
#define GRID_COLS     7
#define LINE_T        2                      /* 格线宽 ≈ 0.4 mm，1 px 在纸上会断 */
#define BOT_MARGIN    14

/* 暖纸月历（R2.4.0，与控制页预览 1:1；画布 552x768，坐标由预览公式取整） */
#define WM_X0         33                     /* W*0.06 月格/宜忌左沿 */
#define WM_COLW       486                    /* (W-2*X0)=486，列宽 = 486/7 ≈ 69.4 */
#define WM_COL_CX(c)  (WM_X0 + (WM_COLW * (c) + 243) / 7)   /* 列心（与预览 x0+cw*c+cw/2 同式） */
#define WM_MON_TOP    23                     /* H*0.030 大月号盒顶 */
#define WM_MON_CX     166                    /* W*0.30 大月号 / 年 的中心 x */
#define WM_YR_BASE    169                    /* 年（l24）：预览 top=H*0.190=146 + 字高 */
#define WM_LUN_CX     397                    /* W*0.72 农历行 / 生肖行中心 x */
#define WM_LUN_BASE   79                     /* 农历干支行（c24）：预览 top=H*0.075≈58 + 21 */
#define WM_ANI_BASE   117                    /* 生肖行：预览 top=H*0.125=96 + 21 */
#define WM_HEAD_BASE  217                    /* 星期表头：预览 yTop=H*0.255≈196 + 21 */
#define WM_YY         230                    /* 月格首行：yTop + H*0.045 */
#define WM_ROWH       68                     /* H*0.088 = 67.6 行高 */
#define WM_TODAY_W    61                     /* 今日块宽 = cw*0.88 */
#define WM_TODAY_H    53                     /* 今日块高 = rowH*0.78 */
#define WM_TODAY_R    11                     /* rowH*0.16 圆角 */
#define WM_FY0        714                    /* H*0.93 宜忌末行 top */
#define WM_FSTEP      25                     /* W*0.045 = 24.8 行距 */

/* 红格：整页白底 */
#define GD_L1_BASE    52                     /* 顶行「年 / 月」 */
#define GD_BIG_V      (GD_L1_BASE + 14)      /* 66  超大红日期盒顶（180 高） */
#define GD_L3_BASE    (GD_BIG_V + CAL_B180_H + 44)  /* 290 红星期 */
#define GD_WD_BASE    344                    /* 表头 */
#define GD_GRID_V     (GD_WD_BASE + 14)      /* 358 月格顶 */
#define GD_ROW_MAX    84
#define GD_GRID_R     34                     /* 月格外框圆角 ≈ 6.5 mm */
#define GD_CELL_R     18                     /* 今日 / 节假日色块圆角 */
#define CHIP_PAD      5                      /* 色块与格线之间留的白，圆角才看得见 */

/* 翻页牌：整页黑框 + 左上黑牌 + 右栏 + 竖线分列月格 + 底边芥末带 */
#define FL_FRAME_R    34                     /* 外框圆角 ≈ 6.5 mm */
#define FL_FRAME_T    16                     /* 外框描边 ≈ 2.1 mm，参考图就是粗框 */
#define FL_BAND_H     22                     /* 底边芥末带：盖住外框下沿，与参考图一致 */
#define FL_TX         40
#define FL_TY         50
#define FL_TW         237
#define FL_TH         319
#define FL_TR         28                     /* 黑牌圆角 */
#define FL_SEAM       7                      /* 中缝：牌是黑的，只有切断白字才读得出 */
#define FL_PIN_W      26
#define FL_PIN_H      23
#define FL_RX         (FL_TX + FL_TW + 22)   /* 299 右栏左沿，栏宽 211 */
#define FL_MON_BASE   96                     /* 月名（EN 只能 32 档：48 档最长 305 > 211） */
#define FL_YR_BASE    312                    /* 红年 */
#define FL_WD_BASE    362                    /* 红星期，基线几乎压在牌的下沿上 */
#define FL_GX         40                     /* 月格框 */
#define FL_GY         392
#define FL_GW         473
#define FL_GH         339
#define FL_GR         26
#define FL_GT         4
#define FL_PAD        18
#define FL_PITCH      62                     /* 7 列 x 62 = 434，左右各余 18 / 21 */
#define FL_HEAD_BASE  437                    /* 列头基线（周日开头） */
#define FL_ROW0       (FL_GY + 58)           /* 450 首个行带顶 */
#define FL_ROW1       (FL_GY + FL_GH - 20)   /* 711 末个行带底 */
#define FL_RULE_T     2
#define FL_LANE       10                     /* 行带底部留给红点的道，数字不占 */
#define FL_DOT_R      4
#define FL_CHIP_R     8
#define FL_CHIP_T     3
#define FL_CHIP_X     7                      /* 描边胶囊离数字墨迹的间隙 */
#define FL_CHIP_Y     4                      /* 最大安全值：6 行月行距 43，再大会压红点道 */

/* 打卡点阵：黑牌 + 悬垂红日期 + 每行 5 圆 + 图例 */
#define PD_PL_U       24
#define PD_PL_V       26
#define PD_PL_W       505
#define PD_PL_H       95
#define PD_PL_R       26
#define PD_PL_BASE    90                     /* 牌内一行：月面（白）+ 年（芥末）同一基线 */
#define PD_PL_GAP     18                     /* 月面与年之间空的距离 */
#define PD_DAY_U1     507                    /* 悬垂大日期右边缘（墨迹落在 504） */
#define PD_DAY_V      122                    /* b64 盒顶 76 高，墨迹 128..191 */
#define PD_WD_U       48
#define PD_WD_BASE    174                    /* 与悬垂日期同一水平带 */
#define PD_BX         30                     /* 身体大圆角框 */
#define PD_BY         202
#define PD_BW         493
#define PD_BH         539
#define PD_BR         30
#define PD_BT         5
#define PD_COLS       5
#define PD_INSET      30                     /* 圆心离框边的水平余量 */
#define PD_PITCH      ((PD_BW - 2 * PD_INSET) / PD_COLS)   /* 86：列心距 */
#define PD_TOP        240                    /* 首行圆心的带上沿 */
#define PD_BOT        648                    /* 末行圆心的带下沿：再往下留给图例 */
#define PD_PY_MAX     70
#define PD_LG_BASE    700                    /* 图例基线 */
#define PD_LG_DOT_R   10
#define PD_LG_TEXT_GAP 8
#define PD_LG_ITEM_GAP 16

/* ---------- 像素原语 ---------- */

static inline void px(uint8_t *fb, int u, int v, uint8_t c)
{
    if ((unsigned)u >= LW || (unsigned)v >= LH) return;   /* 画布外直接丢，越界不可能 */
#if CAL_ROT_FLIP
    const int x = v, y = LW - 1 - u;
#else
    const int x = LH - 1 - v, y = u;
#endif
    uint8_t *p = &fb[(PHYS_H - 1 - y) * RB + (RB - 1 - (x >> 2))];
    const int sh = (x & 3) << 1;
    *p = (uint8_t)((*p & ~(3 << sh)) | (c << sh));
}

static void fill_rect(uint8_t *fb, int u, int v, int w, int h, uint8_t c)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            px(fb, u + i, v + j, c);
}

/* 落在圆角矩形内的判断：(i,j) 是盒内坐标。四角各按半径 r 的圆弧裁掉。 */
static int in_round_rect(int i, int j, int w, int h, int r)
{
    const int dx = (i < r) ? r - i : ((i >= w - r) ? i - (w - 1 - r) : 0);
    const int dy = (j < r) ? r - j : ((j >= h - r) ? j - (h - 1 - r) : 0);
    return dx * dx + dy * dy <= r * r;
}

static void fill_round_rect(uint8_t *fb, int u, int v, int w, int h, int r, uint8_t c)
{
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            if (in_round_rect(i, j, w, h, r)) px(fb, u + i, v + j, c);
}

/* 圆角矩形描边：线宽 t 从外沿向内收，内外两条弧同心（r-t 才不会露出缺口）。 */
static void stroke_round_rect(uint8_t *fb, int u, int v, int w, int h, int r, int t, uint8_t c)
{
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            if (in_round_rect(i, j, w, h, r) &&
                !in_round_rect(i - t, j - t, w - 2 * t, h - 2 * t, r - t))
                px(fb, u + i, v + j, c);
}

static void fill_circle(uint8_t *fb, int uc, int vc, int r, uint8_t c)
{
    for (int j = -r; j <= r; j++)
        for (int i = -r; i <= r; i++)
            if (i * i + j * j <= r * r)
                px(fb, uc + i, vc + j, c);
}

/* 圆环：外半径 r、线宽 t，从外沿向内收（D 的「未至」圆圈）。 */
static void stroke_circle(uint8_t *fb, int uc, int vc, int r, int t, uint8_t c)
{
    const int ri = r - t;
    for (int j = -r; j <= r; j++)
        for (int i = -r; i <= r; i++) {
            const int d2 = i * i + j * j;
            if (d2 <= r * r && (ri <= 0 || d2 > ri * ri)) px(fb, uc + i, vc + j, c);
        }
}

/* ---------- 混排：一行里拉丁 / 汉字各取一档字模，按同一条基线站 ---------- */

enum { T_L48 = 0, T_L32, T_L24, T_D32, T_C32, T_C24, T_C20, T_C16, T_Z24, T_M, T_N };

typedef struct {
    int w, h, stride;
    int voff;      /* 盒顶相对基线的偏移（负数）：拉丁 = -BASELINE，汉字按盒高收 3 */
} tbl_t;

static const tbl_t TBL[T_N] = {
    { CAL_L48_W, CAL_L48_H, CAL_L48_STRIDE, -CAL_L48_BASELINE },
    { CAL_L32_W, CAL_L32_H, CAL_L32_STRIDE, -CAL_L32_BASELINE },
    { CAL_L24_W, CAL_L24_H, CAL_L24_STRIDE, -CAL_L24_BASELINE },
    { CAL_D32_W, CAL_D32_H, CAL_D32_STRIDE, -CAL_D32_BASELINE },
    { CAL_C32_W, CAL_C32_H, CAL_C32_STRIDE, -(CAL_C32_H - 3) },
    { CAL_C24_W, CAL_C24_H, CAL_C24_STRIDE, -(CAL_C24_H - 3) },
    { CAL_C20_W, CAL_C20_H, CAL_C20_STRIDE, -(CAL_C20_H - 3) },
    { CAL_C16_W, CAL_C16_H, CAL_C16_STRIDE, -(CAL_C16_H - 3) },
    { 24, 24, 3, -(24 - 3) },               /* z24：GB2312 一级全库（RSS 卡） */
    /* 大月号数字：盒整体按盒顶对齐（voff = -H），基线取「盒顶 + H」 */
    { CAL_M_W, CAL_M_H, CAL_M_STRIDE, -CAL_M_H },
};

typedef struct { uint32_t cp; uint8_t tbl; } seg_t;

#define SEG_CAP 40

static const uint8_t *seg_get(int t, uint32_t cp, int *adv)
{
    switch (t) {
    case T_L48: return cal_font_l48_get(cp, adv);
    case T_L32: return cal_font_l32_get(cp, adv);
    case T_L24: return cal_font_l24_get(cp, adv);
    case T_D32: return cal_font_d32_get(cp, adv);
    case T_C24: *adv = (cp == ' ') ? 10 : CAL_C24_W;   /* 空格走窄档，贴近预览 */
                return (cp == ' ') ? NULL : cal_font2_c24_get(cp);
    case T_C20: *adv = (cp == ' ') ? 10 : CAL_C20_W;
                return (cp == ' ') ? NULL : cal_font2_c20_get(cp);
    case T_C16: *adv = CAL_C16_W; return cal_font2_c16_get(cp);
    /* R3.3.0：ASCII 用 20px 步进（字形 24 盒居中），标题里英文/数字不再像打字机那样散 */
    case T_Z24: *adv = (cp == ' ') ? 12 : (cp < 0x80 ? 20 : 24);
                return (cp == ' ') ? NULL : cal_font2_z24_get(cp);
    case T_M:   *adv = CAL_M_W;   return (cp >= '0' && cp <= '9') ? cal_font2_m_get(cp) : NULL;
    default:    *adv = CAL_C32_W; return cal_font_c32_get(cp);
    }
}

/* 追加一段 ASCII（拉丁表只烘 ASCII + 空格 / 间隔号 / 斜杠）。 */
static int segs_str(seg_t *s, int cap, int n, int tbl, const char *str)
{
    for (; *str && n < cap; str++, n++) { s[n].cp = (uint32_t)(unsigned char)*str; s[n].tbl = (uint8_t)tbl; }
    return n;
}

static int segs_cps(seg_t *s, int cap, int n, int tbl, const uint32_t *cps, int k)
{
    for (int i = 0; i < k && n < cap; i++, n++) { s[n].cp = cps[i]; s[n].tbl = (uint8_t)tbl; }
    return n;
}

/* 追加一段 UTF-8 中文（农历干支 / 节气 / 宜忌都是 const char* 字面量，只含 BMP 码点） */
static int segs_u8(seg_t *s, int cap, int n, int tbl, const char *str)
{
    while (*str && n < cap) {
        uint32_t cp = (unsigned char)*str++;
        int ext = (cp >= 0xE0) ? 2 : (cp >= 0xC0) ? 1 : 0;
        cp &= (ext == 2) ? 0x0F : (ext == 1) ? 0x1F : 0x7F;
        while (ext-- && *str) cp = (cp << 6) | (*str++ & 0x3F);
        s[n].cp = cp; s[n].tbl = (uint8_t)tbl; n++;
    }
    return n;
}

/* 追加一个整数（不补零、不截断） */
static int segs_num(seg_t *s, int cap, int n, int tbl, int v)
{
    char buf[8];
    int k = snprintf(buf, sizeof(buf), "%d", v);
    if (k < 0) k = 0;
    return segs_str(s, cap, n, tbl, buf);
}

static int run_w(const seg_t *s, int n, int gap)
{
    int w = 0;
    for (int i = 0; i < n; i++) {
        int adv;
        seg_get(s[i].tbl, s[i].cp, &adv);
        w += adv + ((i + 1 < n) ? gap : 0);
    }
    return w;
}

static void run_draw(uint8_t *fb, const seg_t *s, int n, int u, int base_v, int gap, uint8_t c)
{
    for (int i = 0; i < n; i++) {
        const tbl_t *m = &TBL[s[i].tbl];
        int adv;
        const uint8_t *rows = seg_get(s[i].tbl, s[i].cp, &adv);
        if (rows) {
            const int top = base_v + m->voff;
            for (int y = 0; y < m->h; y++) {
                const uint8_t *r = rows + y * m->stride;
                for (int x = 0; x < m->w; x++)
                    if (r[x >> 3] & (0x80 >> (x & 7))) px(fb, u + x, top + y, c);
            }
        }
        u += adv + gap;
    }
}

/* 居中画一行 */
static void run_center(uint8_t *fb, const seg_t *s, int n, int base_v, int gap, uint8_t c)
{
    run_draw(fb, s, n, MID - run_w(s, n, gap) / 2, base_v, gap, c);
}

/* 超宽截尾：从尾向前丢字符，直到整行不超过 maxw（不会截出半个汉字）。 */
static void clip_segs(seg_t *s, int *n, int maxw)
{
    while (*n > 0 && run_w(s, *n, 0) > maxw) (*n)--;
}

/* 定宽大数字：按盒顶对齐、整组从 u0 起排（个位不补零）。 */
static void draw_big_at(uint8_t *fb, int day, int vtop, const uint8_t *digits,
                        int gw, int gh, int gstride, int box_w, int u0, uint8_t c)
{
    const int nd = (day < 10) ? 1 : 2;
    int v = day;
    for (int i = nd - 1; i >= 0; i--) {
        const uint8_t *rows = digits + (v % 10) * gh * gstride;
        const int gu = u0 + i * box_w;
        v /= 10;
        for (int y = 0; y < gh; y++) {
            const uint8_t *r = rows + y * gstride;
            for (int x = 0; x < gw; x++)
                if (r[x >> 3] & (0x80 >> (x & 7))) px(fb, gu + x, vtop + y, c);
        }
    }
}

/* 大号日期：定宽数字表按盒顶对齐、整组水平居中。 */
static void draw_big(uint8_t *fb, int day, int vtop, const uint8_t *digits,
                     int gw, int gh, int gstride, int box_w, uint8_t c)
{
    draw_big_at(fb, day, vtop, digits, gw, gh, gstride, box_w,
                MID - ((day < 10) ? 1 : 2) * box_w / 2, c);
}

/* ---------- 月历算术 ---------- */

static int days_in_month(int y, int m)
{
    static const uint8_t t[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int n = t[m - 1];
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) n = 29;
    return n;
}

/* 本月 1 号落在第几列。列 0 = **周一**（两张参考图都是 M T W T F S S）。 */
static int first_col(int wday, int day)
{
    const int w1 = ((wday - (day - 1)) % 7 + 7) % 7;    /* 1 号是周几（0 = 周日） */
    return (w1 + 6) % 7;
}

/* 列号 -> gmtime 口径的周几（0 = 周日） */
static int col_wday(int col)
{
    return (col + 1) % 7;
}

/* 翻页牌的列 0 = **周日**（参考图是 S M T W T F S），此时列号本身就是周几。 */
static int first_col_sun(int wday, int day)
{
    return ((wday - (day - 1)) % 7 + 7) % 7;
}

/* ---------- 法定节假日（红点 / 黄格） ----------
 * 只有区间表，没有农历算法：设备端算不出春节 / 端午 / 中秋落在公历哪天。
 * 表照 398Inch 那份 2026 年安排移植（元旦 / 春节 / 清明 / 劳动 / 端午 / 中秋 / 国庆），
 * 年底国务院公布下一年安排后往这张表里加几行、重编固件即可；表里没有的年份
 * 就是「没有节假日可标」，周末不自动上色 —— 参考图里也只有一两个红点。
 */
typedef struct { uint16_t y; uint8_t m, d0, d1; } hol_t;

static const hol_t HOLS[] = {
    { 2026,  1,  1,  1 },      /* 元旦 */
    { 2026,  2, 15, 23 },      /* 春节 */
    { 2026,  4,  4,  6 },      /* 清明 */
    { 2026,  5,  1,  5 },      /* 劳动节 */
    { 2026,  6, 19, 21 },      /* 端午 */
    { 2026,  9, 25, 27 },      /* 中秋 */
    { 2026, 10,  1,  7 },      /* 国庆节 */
    { 2027,  1,  1,  1 },      /* 元旦（固定日） */
};

static int is_holiday(int y, int m, int d)
{
    for (size_t i = 0; i < sizeof(HOLS) / sizeof(HOLS[0]); i++)
        if (HOLS[i].y == y && HOLS[i].m == m && d >= HOLS[i].d0 && d <= HOLS[i].d1)
            return 1;
    return 0;
}

/* ---------- 文案表 ---------- */

/* 汉字码点（写死数值，不依赖执行字符集） */
static const uint32_t c_month[] = { 0x6708 };                             /* 月 */
static const uint32_t c_xingqi[] = { 0x661F, 0x671F };                    /* 星期 */
static const uint32_t c_wd[] = { 0x65E5, 0x4E00, 0x4E8C, 0x4E09,          /* 日 一 二 三 */
                                 0x56DB, 0x4E94, 0x516D };                /* 四 五 六 */
/* D 的图例四项（已过 / 今天 / 节日 / 未至）——汉字码点，缺字会在版面上留空位 */
static const uint32_t c_lg_past[] = { 0x5DF2, 0x8FC7 };                  /* 已过 */
static const uint32_t c_lg_today[] = { 0x4ECA, 0x5929 };                 /* 今天 */
static const uint32_t c_lg_hol[] = { 0x8282, 0x65E5 };                   /* 节日 */
static const uint32_t c_lg_next[] = { 0x672A, 0x81F3 };                  /* 未至 */

static const char *en_monfull[12] = { "JANUARY", "FEBRUARY", "MARCH", "APRIL", "MAY", "JUNE",
                                      "JULY", "AUGUST", "SEPTEMBER", "OCTOBER", "NOVEMBER",
                                      "DECEMBER" };
static const char *en_wday[7] = { "SUNDAY", "MONDAY", "TUESDAY", "WEDNESDAY",
                                  "THURSDAY", "FRIDAY", "SATURDAY" };
static const char *en_wday1[7] = { "M", "T", "W", "T", "F", "S", "S" };   /* 按列号，周一打头 */
/* 翻页牌的列头按**周日**打头，且必须两字母 —— 单字母 S/T/F 三列会撞车 */
static const char *en_head_sun[7] = { "Su", "Mo", "Tu", "We", "Th", "Fr", "Sa" };

/* 行「年 / 整月名」：EN = 2026 / OCTOBER；ZH = 2026 / 10月（红格顶行，小一档） */
static int ln_year_mon(seg_t *s, const cal_date_t *d, int en)
{
    int n;
    if (en) {
        char buf[24];
        snprintf(buf, sizeof(buf), "%d / %s", d->year, en_monfull[d->month - 1]);
        n = segs_str(s, SEG_CAP, 0, T_L32, buf);
    } else {
        n = segs_num(s, SEG_CAP, 0, T_L32, d->year);
        n = segs_str(s, SEG_CAP, n, T_L32, " / ");
        n = segs_num(s, SEG_CAP, n, T_L32, d->month);
        n = segs_cps(s, SEG_CAP, n, T_C32, c_month, 1);
    }
    return n;
}

/* 行「月名」：EN = OCTOBER；ZH = 10月（用户定的写法：数字 + 月，不用「十月」）。
 * 档位由调用方给 —— 翻页牌右栏只有 211 px，48 档最长的 SEPTEMBER 是 305，只能降 32。 */
static int ln_month(seg_t *s, const cal_date_t *d, int en, int tbl)
{
    int n;
    if (en) n = segs_str(s, SEG_CAP, 0, tbl, en_monfull[d->month - 1]);
    else {
        n = segs_num(s, SEG_CAP, 0, tbl, d->month);
        n = segs_cps(s, SEG_CAP, n, T_C32, c_month, 1);
    }
    return n;
}

/* 行「星期」：EN = MONDAY（档位同上，汉字只有 32 一档）；ZH = 星期一 */
static int ln_weekday(seg_t *s, int wd, int en, int tbl)
{
    int n;
    if (en) n = segs_str(s, SEG_CAP, 0, tbl, en_wday[wd]);
    else {
        n = segs_cps(s, SEG_CAP, 0, T_C32, c_xingqi, 2);
        n = segs_cps(s, SEG_CAP, n, T_C32, &c_wd[wd], 1);
    }
    return n;
}

/* 表头一列的字：EN 单字母 M T W T F S S；ZH 一 二 … 六 日 */
static int ln_head(seg_t *s, int col, int en)
{
    int n;
    if (en) n = segs_str(s, SEG_CAP, 0, T_L32, en_wday1[col]);
    else    n = segs_cps(s, SEG_CAP, 0, T_C32, &c_wd[col_wday(col)], 1);
    return n;
}

/* 翻页牌的表头：列 0 = 周日，列号本身就是周几；EN 用两字母（单字母 S / T 会撞车） */
static int ln_head_sun(seg_t *s, int col, int en)
{
    int n;
    if (en) n = segs_str(s, SEG_CAP, 0, T_L32, en_head_sun[col]);
    else    n = segs_cps(s, SEG_CAP, 0, T_C32, &c_wd[col], 1);
    return n;
}

/* 行高：剩余高度平分给实际行数（不满 6 行的月份因此更疏朗，不会拖出半页空白）。 */
static int row_h_of(int rows, int avail, int cap)
{
    int h = avail / rows;
    if (h > cap) h = cap;
    if (h < 56) h = 56;
    return h;
}

/* ---------- 版面：暖纸（R2.4.0，与控制页预览 1:1 的暖纸月历） ---------- */

/* 农历文案（UTF-8；下标口径与 lunar.c / 页面 solarlunar 完全一致） */
static const char *const S_GAN[10] = { "甲","乙","丙","丁","戊","己","庚","辛","壬","癸" };
static const char *const S_ZHI[12] = { "子","丑","寅","卯","辰","巳","午","未","申","酉","戌","亥" };
static const char *const S_ANI[12] = { "鼠","牛","虎","兔","龙","蛇","马","羊","猴","鸡","狗","猪" };
static const char *const S_LMON[12] = { "正","二","三","四","五","六","七","八","九","十","冬","腊" };
static const char *const S_LDAY[30] = {
    "初一","初二","初三","初四","初五","初六","初七","初八","初九","初十",
    "十一","十二","十三","十四","十五","十六","十七","十八","十九","二十",
    "廿一","廿二","廿三","廿四","廿五","廿六","廿七","廿八","廿九","三十"
};
/* 顺序与 solarlunar lunarTerm 一致（小寒打头，getTerm n=1..24 对应 S_TERM[n-1]） */
static const char *const S_TERM[24] = {
    "小寒","大寒","立春","雨水","惊蛰","春分","清明","谷雨","立夏","小满",
    "芒种","夏至","小暑","大暑","立秋","处暑","白露","秋分","寒露","霜降",
    "立冬","小雪","大雪","冬至"
};

typedef struct { uint8_t m, d; const char *name; } fest_t;
static const fest_t S_FEST_SOL[] = {              /* 公历节日 = 页面 GCAL_FEST */
    {  1,  1, "元旦" },  {  2, 14, "情人节" }, {  3,  8, "妇女节" }, {  3, 12, "植树节" },
    {  4,  1, "愚人节" },{  5,  1, "劳动节" }, {  5,  4, "青年节" }, {  6,  1, "儿童节" },
    {  7,  1, "建党节" },{  8,  1, "建军节" }, {  9, 10, "教师节" }, { 10,  1, "国庆节" },
    { 12, 24, "平安夜" },{ 12, 25, "圣诞节" },
};
static const fest_t S_FEST_LUN[] = {              /* 农历节日 = 页面 GCAL_LFEST */
    {  1,  1, "春节" },  {  1, 15, "元宵" },   {  2,  2, "龙抬头" },{  5,  5, "端午" },
    {  7,  7, "七夕" },  {  7, 15, "中元" },   {  8, 15, "中秋" },  {  9,  9, "重阳" },
    { 12,  8, "腊八" },
};

static const char *fest_sol_lookup(int m, int d)
{
    for (size_t i = 0; i < sizeof(S_FEST_SOL) / sizeof(S_FEST_SOL[0]); i++)
        if (S_FEST_SOL[i].m == m && S_FEST_SOL[i].d == d) return S_FEST_SOL[i].name;
    return NULL;
}

static const char *fest_lun_lookup(int lm, int ld)
{
    for (size_t i = 0; i < sizeof(S_FEST_LUN) / sizeof(S_FEST_LUN[0]); i++)
        if (S_FEST_LUN[i].m == lm && S_FEST_LUN[i].d == ld) return S_FEST_LUN[i].name;
    return NULL;
}

static void draw_warm(uint8_t *fb, const cal_date_t *d, int wd, int en)
{
    (void)en;                       /* R2.4.0：月历固定中文（页面已删语言选项） */
    seg_t ln[SEG_CAP];
    int n;
    lunar_date_t lu;
    const int has_lu = (lunar_from_solar(d->year, d->month, d->day, &lu) == 0);

    /* R2.5.0 档位：ts 只改年份（l24/l32/l48）与农历行（c20/c24/c32）的字号，
       月号沿用 m 档（设备字库没有第二档 88px 数字）；tc 改上部三行配色。 */
    const int yr_tbl  = (g_st.ts == 0) ? T_L24 : (g_st.ts == 1) ? T_L32 : T_L48;
    const int lun_tbl = (g_st.ts == 0) ? T_C20 : (g_st.ts == 1) ? T_C24 : T_C32;
    const uint8_t c_mon = (g_st.tc == 2) ? C_R : C_K;
    const uint8_t c_yr  = (g_st.tc == 2) ? C_R : C_K;
    const uint8_t c_lun = (g_st.tc == 1) ? C_K : C_R;
    const uint8_t c_hol = (g_st.hc == 0) ? C_R : (g_st.hc == 1) ? C_K : C_Y;

    /* 左上：大月号（预览 88px 粗体数字 → m 档，盒顶 23，组居中 x=166）+ 年 */
    char mb[4];
    snprintf(mb, sizeof(mb), "%d", d->month);
    n = segs_str(ln, SEG_CAP, 0, T_M, mb);
    run_draw(fb, ln, n, WM_MON_CX - run_w(ln, n, 0) / 2, WM_MON_TOP + CAL_M_H, 0, c_mon);

    n = segs_num(ln, SEG_CAP, 0, yr_tbl, d->year);
    run_draw(fb, ln, n, WM_MON_CX - run_w(ln, n, 0) / 2, WM_YR_BASE, 0, c_yr);

    /* 右上：农历干支行「丙午年 十月廿六」+ 生肖行「马年」 */
    if (has_lu) {
        n = segs_u8(ln, SEG_CAP, 0, lun_tbl, S_GAN[lu.gzYearStem]);
        n = segs_u8(ln, SEG_CAP, n, lun_tbl, S_ZHI[lu.gzYearBranch]);
        n = segs_u8(ln, SEG_CAP, n, lun_tbl, "年 ");
        if (lu.isLeap) n = segs_u8(ln, SEG_CAP, n, lun_tbl, "闰");
        n = segs_u8(ln, SEG_CAP, n, lun_tbl, S_LMON[lu.lMonth - 1]);
        n = segs_u8(ln, SEG_CAP, n, lun_tbl, "月");
        n = segs_u8(ln, SEG_CAP, n, lun_tbl, S_LDAY[lu.lDay - 1]);
        run_draw(fb, ln, n, WM_LUN_CX - run_w(ln, n, 0) / 2, WM_LUN_BASE, 0, c_lun);

        n = segs_u8(ln, SEG_CAP, 0, lun_tbl, S_ANI[lu.animal]);
        n = segs_u8(ln, SEG_CAP, n, lun_tbl, "年");
        run_draw(fb, ln, n, WM_LUN_CX - run_w(ln, n, 0) / 2, WM_ANI_BASE, 0, c_lun);
    }

    /* R2.5.1 需求4：星期表头上方一行醒目「今日 X月X日 周X」。
       中部整月格不够醒目，单列一行让用户一眼知道今天几号；字号 C24（适中，
       用户要求不用太大），配色跟随周末/今日档 c_hol。年(基线169)与表头(基线217)
       之间留出 183..193，取基线 193 不压两端。 */
    /* 汉字用 z24 GB2312 全库（c24 农历专用库缺「今 / 周」）；数字用 l24 紧凑。 */
    n = segs_u8(ln, SEG_CAP, 0, T_Z24, "今日 ");
    n = segs_num(ln, SEG_CAP, n, T_L24, d->month);
    n = segs_u8(ln, SEG_CAP, n, T_Z24, "月");
    n = segs_num(ln, SEG_CAP, n, T_L24, d->day);
    n = segs_u8(ln, SEG_CAP, n, T_Z24, "日 周");
    n = segs_cps(ln, SEG_CAP, n, T_Z24, &c_wd[wd], 1);
    run_draw(fb, ln, n, MID - run_w(ln, n, 0) / 2, WM_HEAD_BASE - 28, 0, c_hol);

    /* 星期表头：列 0 = 周日（与预览 getDay 同口径），周末红 */
    const int dim = days_in_month(d->year, d->month);
    const int col0 = first_col_sun(wd, d->day);
    const int rows = (col0 + dim + GRID_COLS - 1) / GRID_COLS;
    for (int c = 0; c < GRID_COLS; c++) {
        n = segs_cps(ln, SEG_CAP, 0, T_C24, &c_wd[c], 1);
        run_draw(fb, ln, n, WM_COL_CX(c) - run_w(ln, n, 0) / 2, WM_HEAD_BASE, 0,
                 (c == 0 || c == GRID_COLS - 1) ? C_R : C_K);
    }

    /* 月格：数字 d32 + 农历小字 c16（农历节日 > 节气 > 农历日，与预览同优先级）；
       今日 = 黄色圆角块；今日与周末数字红。节假日红点不画（预览就没有）。 */
    for (int day = 1; day <= dim; day++) {
        const int cell = col0 + day - 1;
        const int row = cell / GRID_COLS, col = cell % GRID_COLS;
        if (row >= rows) break;                     /* 数据不自洽时截断，不越界画 */
        const int cx = WM_COL_CX(col);
        const int cy = WM_YY + row * WM_ROWH;
        const int is_today = (day == d->day);

        if (is_today)
            fill_round_rect(fb, cx - WM_TODAY_W / 2, cy - 7, WM_TODAY_W, WM_TODAY_H,
                            WM_TODAY_R, C_Y);

        lunar_date_t l2;
        const char *small = NULL;
        if (lunar_from_solar(d->year, d->month, day, &l2) == 0) {
            small = fest_lun_lookup(l2.lMonth, l2.lDay);
            if (!small && l2.term >= 0) small = S_TERM[l2.term];
            if (!small) small = S_LDAY[l2.lDay - 1];
        }

        char buf[12];   /* 避免新GCC -Wformat-truncation: %d 最坏11字节 */
        snprintf(buf, sizeof(buf), "%d", day);
        n = segs_str(ln, SEG_CAP, 0, T_D32, buf);
        run_draw(fb, ln, n, cx - run_w(ln, n, 0) / 2, cy + 23, 0,
                 (is_today || col == 0 || col == GRID_COLS - 1) ? c_hol : C_K);
        if (small) {
            n = segs_u8(ln, SEG_CAP, 0, T_C16, small);
            run_draw(fb, ln, n, cx - run_w(ln, n, 0) / 2, cy + 41, 0, C_K);
        }
    }

    /* 底部：今日宜忌（yc 配色 / ys 字号 / ycen 居中），行数定起始，贴住预览 fy */
    if (has_lu) {
        const int jian = (lu.lDay - 1) % 12;
        const int yj_tbl = (g_st.ys == 0) ? T_C16 : (g_st.ys == 1) ? T_C20 : T_C24;
        const int yj_step = (g_st.ys == 0) ? 19 : (g_st.ys == 1) ? WM_FSTEP : 30;
        const int yj_baseline = (g_st.ys == 0) ? 13 : (g_st.ys == 1) ? 17 : 20;
        const uint8_t yc_yi   = (g_st.yc == 2) ? C_R : C_K;
        const uint8_t yc_ji   = (g_st.yc == 1) ? C_K : C_R;
        const uint8_t yc_fest = (g_st.yc == 2) ? C_R : C_K;
        const char *lbuf[3];
        uint8_t lcol[3];
        char fest[48], yi[64], ji[64];
        int nl = 0;

        /* R2.5.1 需求5：底部空间还有，第一行改为「每天都有内容」——
           有公历节日显示"节日 X"，否则显示"农历 X月X日"；当日有节气一律追加，
           让下部信息多样，不再出现只有宜/忌两行的空档。 */
        const char *fs = fest_sol_lookup(d->month, d->day);
        if (fs) snprintf(fest, sizeof(fest), "节日 %s", fs);
        else if (lu.isLeap) snprintf(fest, sizeof(fest), "农历 闰%s月%s", S_LMON[lu.lMonth - 1], S_LDAY[lu.lDay - 1]);
        else snprintf(fest, sizeof(fest), "农历 %s月%s", S_LMON[lu.lMonth - 1], S_LDAY[lu.lDay - 1]);
        if (lu.term >= 0) {
            char tbuf[24];
            snprintf(tbuf, sizeof(tbuf), " %s", S_TERM[lu.term]);
            strncat(fest, tbuf, sizeof(fest) - strlen(fest) - 1);
        }
        lbuf[nl] = fest; lcol[nl++] = yc_fest;
        snprintf(yi, sizeof(yi), "宜 %s %s %s", lunar_jian_yi(jian, 0),
                 lunar_jian_yi(jian, 1), lunar_jian_yi(jian, 2));
        lbuf[nl] = yi; lcol[nl++] = yc_yi;
        if (lunar_jian_ji(jian, 2)[0])
            snprintf(ji, sizeof(ji), "忌 %s %s %s", lunar_jian_ji(jian, 0),
                     lunar_jian_ji(jian, 1), lunar_jian_ji(jian, 2));
        else
            snprintf(ji, sizeof(ji), "忌 %s %s", lunar_jian_ji(jian, 0),
                     lunar_jian_ji(jian, 1));
        lbuf[nl] = ji; lcol[nl++] = yc_ji;

        const int fy = WM_FY0 - nl * yj_step;
        for (int i = 0; i < nl; i++) {
            /* R2.5.1：首行是「农历/节日 + 节气」标题行，含 c 字库缺的常用字，
               统一用 z24 全库；宜/忌两行继续跟随 ys 字号档位。 */
            const int row_tbl = (i == 0) ? T_Z24 : yj_tbl;
            n = segs_u8(ln, SEG_CAP, 0, row_tbl, lbuf[i]);
            const int base = fy + i * yj_step + yj_baseline;
            if (g_st.ycen) run_center(fb, ln, n, base, 0, lcol[i]);
            else           run_draw(fb, ln, n, WM_X0, base, 0, lcol[i]);
        }
    }
}

/* ---------- R2.5.9 版面：深色大字（用户 PS 参考图，字体/字模不变） ----------
 * 版式：黑底 / 顶部超大「MM DD」（月红 日黄 白描边，T_M 2x 放大）/
 * 中部周一打头 7 列月历（下月日期灰字补位、节气节日、今日白框+今角标）/
 * 底部双栏：左「农历X月X日 星期X + 年干支[生肖] + 月干支日干支」右「宜/忌」。
 * 颜色全部四色任选（g_st.bg/mon/day/lun/grid/hol/today/yi/ji）。 */
#define NEO_DIG_SCALE   2                 /* T_M 50x64 -> 100x128 */
#define NEO_DIG_W       (CAL_M_W * NEO_DIG_SCALE)
#define NEO_DIG_H       (CAL_M_H * NEO_DIG_SCALE)
#define NEO_GAP         18                /* 数字间距 */
#define NEO_TOP_V       34                /* R3.4.0：大字上移 6px，给下面的天气行腾出行距 */
#define NEO_EDGE_R      3                 /* 大字描边半径（px），参考图约 6px 白边 */
#define NEO_WEATHER_V   204               /* R3.4.0：天气行基线（大字底 164 下留 22px，与表头隔开 38px） */
#define NEO_WD_BASE     254               /* R3.4.0：星期表头基线，从「网格顶 - 16」里解耦，单独给天气行让位 */
#define NEO_GRID_TOP    292               /* R3.4.0：月历首行顶，5 行 292..692（行距 80），表头与行间留 21px */
#define NEO_ROW_H       80                /* R3.4.0：行距 84→80，与收窄的格内排版配合，行间仍有 14px 呼吸 */
#define NEO_BADGE_V     (-2)              /* 天气角标基线 = cy-2（墨迹 cy-18..cy-2，与日期/今日框各留 6~10px） */
#define NEO_NUM_V       32                /* 日期数字基线 = cy + 32（墨迹 cy+8..cy+31，与角标不再重叠） */
#define NEO_LUN_V       50                /* 农历小字基线 = cy + 50（墨迹 cy+37..cy+52） */
#define NEO_TODAY_Y     4                 /* 今日框顶 = cy + 4（只框住日期+农历，不再压住角标） */
#define NEO_TODAY_H     54                /* 今日框高（参考图尺寸，原 72 偏大） */
#define NEO_TODAY_W_PAD 6                 /* 今日框左右各收 3px（原样保持 cw-6 的观感） */
#define NEO_FOOT_V      684               /* R3.2.0：底部信息栏顶，随月格收拢上移一点 */

/* R2.6.1：WMO weather code -> 中文短文案（写进字面量供字库扫描器收录）。 */
static const char *neo_weather_text(int code)
{
    if (code == 0) return "晴";
    if (code == 1 || code == 2) return "多云";
    if (code == 3) return "阴";
    if (code == 45 || code == 48) return "雾";
    if (code >= 51 && code <= 57) return "毛毛雨";
    if (code >= 61 && code <= 65) return "雨";
    if (code >= 66 && code <= 67) return "冻雨";
    if (code >= 71 && code <= 77) return "雪";
    if (code >= 80 && code <= 82) return "阵雨";
    if (code >= 85 && code <= 86) return "阵雪";
    if (code >= 95) return "雷阵雨";
    return "晴";
}

/* R2.7.0：WMO code -> 2 字天气简称（每格左上角角标用，恰好两字保证对齐）。
   写进字面量供 make_cal_font2.py 扫描收录。 */
static const char *neo_weather_short(int code)
{
    if (code == 0) return "晴";
    if (code == 1 || code == 2) return "多云";
    if (code == 3) return "阴";
    if (code == 45 || code == 48) return "雾";
    if (code >= 51 && code <= 57) return "细雨";
    if (code >= 61 && code <= 65) return "下雨";
    if (code >= 66 && code <= 67) return "冻雨";
    if (code >= 71 && code <= 77) return "落雪";
    if (code >= 80 && code <= 82) return "阵雨";
    if (code >= 85 && code <= 86) return "阵雪";
    if (code >= 95) return "雷雨";
    return "晴";
}

/* R2.7.0：把 yyyymmdd 加上 i 天（只往前，跨月跨年），返回新的 yyyymmdd。 */
static uint32_t ymd_add_days(uint32_t ymd, int i)
{
    int y = (int)(ymd / 10000), m = (int)((ymd / 100) % 100), d = (int)(ymd % 100);
    while (i-- > 0) {
        d++;
        if (d > days_in_month(y, m)) { d = 1; m++; if (m > 12) { m = 1; y++; } }
    }
    return (uint32_t)(y * 10000 + m * 100 + d);
}

/* R2.7.0：某公历日 (y,m,d) 在 15 天预报里的天气码；不在范围内返回 -1。 */
static int wcode_for_day(const cal_date_t *d, int y, int m, int day)
{
    if (!d->w_on || !d->w_dcode || d->w_n == 0 || !d->w_date0) return -1;
    uint32_t ymd = (uint32_t)(y * 10000 + m * 100 + day);
    for (int i = 0; i < d->w_n && i < 15; i++) {
        if (ymd_add_days(d->w_date0, i) == ymd) return d->w_dcode[i];
    }
    return -1;
}

/* 放大绘制一个字模（最近邻整数倍），带描边色。
   R2.6.0：必须「先画完整圈描边、再画全部主体」两遍走。旧版逐像素边画描边边画主体，
   后处理像素的描边会盖掉先处理像素的主体 —— 表现就是大字只剩描边色（白）。 */
static void glyph_scaled(uint8_t *fb, const uint8_t *rows, int w, int h, int stride,
                         int u, int v, int sc, uint8_t c, uint8_t outline)
{
    static const int off[8][2] =
        { {-1,0},{1,0},{0,-1},{0,1},{-1,-1},{1,-1},{-1,1},{1,1} };
    /* 第一遍：仅描边 */
    if (outline != c) {
        for (int y = 0; y < h; y++) {
            const uint8_t *r = rows + y * stride;
            for (int x = 0; x < w; x++) {
                if (!(r[x >> 3] & (0x80 >> (x & 7)))) continue;
                for (int j = 0; j < sc; j++)
                    for (int i = 0; i < sc; i++) {
                        const int pu = u + x * sc + i, pv = v + y * sc + j;
                        for (int k = 0; k < 8; k++)
                            px(fb, pu + off[k][0], pv + off[k][1], outline);
                    }
            }
        }
    }
    /* 第二遍：主体（覆盖描边落在自身字内的部分，保证字色是 c） */
    for (int y = 0; y < h; y++) {
        const uint8_t *r = rows + y * stride;
        for (int x = 0; x < w; x++) {
            if (!(r[x >> 3] & (0x80 >> (x & 7)))) continue;
            for (int j = 0; j < sc; j++)
                for (int i = 0; i < sc; i++)
                    px(fb, u + x * sc + i, v + y * sc + j, c);
        }
    }
}

/* 只画某字模的放大描边（8 邻域），不画主体。供顶部大字「先全部描边」那一遍用。 */
static void glyph_outline(uint8_t *fb, const uint8_t *rows, int w, int h, int stride,
                          int u, int v, int sc, uint8_t outline)
{
    const int R = NEO_EDGE_R;
    for (int y = 0; y < h; y++) {
        const uint8_t *r = rows + y * stride;
        for (int x = 0; x < w; x++) {
            if (!(r[x >> 3] & (0x80 >> (x & 7)))) continue;
            for (int j = 0; j < sc; j++)
                for (int i = 0; i < sc; i++) {
                    const int pu = u + x * sc + i, pv = v + y * sc + j;
                    for (int dy = -R; dy <= R; dy++)
                        for (int dx = -R; dx <= R; dx++)
                            px(fb, pu + dx, pv + dy, outline);
                }
        }
    }
}
/* 顶部大字组：单个数字到位。R2.6.0 描边色跟随 g_st.edge（不再写死白）。 */
static void neo_digit(uint8_t *fb, char ch, int u, int vtop, uint8_t c, int outline_pass)
{
    if (ch < '0' || ch > '9') return;
    const uint8_t *rows = cal_font2_m_get(ch);
    if (!rows) return;
    if (outline_pass)
        glyph_outline(fb, rows, CAL_M_W, CAL_M_H, CAL_M_STRIDE,
                      u, vtop, NEO_DIG_SCALE, g_st.edge);
    else
        glyph_scaled(fb, rows, CAL_M_W, CAL_M_H, CAL_M_STRIDE,
                     u, vtop, NEO_DIG_SCALE, c, c);  /* 主体遍：描边色=字色，第一遍跳过，只画主体 */
}
/* 顶部一组数字（月两位 / 日两位）。两遍：先全部描边，再全部主体，
   避免相邻数字之间后者的描边盖掉前者的字色。 */
static void neo_big_at(uint8_t *fb, const char *num, int u0, int vtop, uint8_t c)
{
    const int gap = NEO_GAP;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; num[i]; i++)
            neo_digit(fb, num[i], u0 + i * (NEO_DIG_W + gap), vtop, c, pass == 0);
}

static void draw_neo(uint8_t *fb, const cal_date_t *d, int wd, int en)
{
    (void)en;
    seg_t ln[SEG_CAP];
    int n;
    lunar_date_t lu;
    const int has_lu = (lunar_from_solar(d->year, d->month, d->day, &lu) == 0);

    const uint8_t col_mon  = g_st.mon,  col_day = g_st.day;
    const uint8_t col_lun  = g_st.lun,  col_grid = g_st.grid;
    const uint8_t col_hol  = g_st.hol,  col_today = g_st.today;
    const uint8_t col_yi   = g_st.yi,   col_ji = g_st.ji;

    /* 顶部：超大月 + 日（各两位，月红日黄），"MM DD"整体居中 */
    char mb[3], db[3];
    snprintf(mb, sizeof(mb), "%02d", d->month);
    snprintf(db, sizeof(db), "%02d", d->day);
    const int total = 4 * NEO_DIG_W + 3 * NEO_GAP;
    const int u0 = MID - total / 2;
    neo_big_at(fb, mb, u0, NEO_TOP_V, col_mon);
    neo_big_at(fb, db, u0 + 2 * (NEO_DIG_W + NEO_GAP), NEO_TOP_V, col_day);

    /* R2.7.0：天气行（大字下方居中）。参考图版式「今日天气 多云 7°/15°」：
       标签 + 今日天气字 + 最低°/最高°。开启且有预报数据时画，颜色用农历色。
       优先用 15 天数组的第 0 天（今日）低/高温；无数组时回退旧单日温度。 */
    if (d->w_on) {
        /* 先确认「今天」在 15 天数组里的下标；找不到 = 没有今日预报。 */
        int today_i = -1;
        if (d->w_n > 0 && d->w_lo && d->w_hi && d->w_dcode) {
            uint32_t ymd = (uint32_t)(d->year * 10000 + d->month * 100 + d->day);
            for (int i = 0; i < d->w_n && i < 15; i++) {
                if (ymd_add_days(d->w_date0, i) == ymd) { today_i = i; break; }
            }
        }
        /* R3.2.0：有今日预报就显示天气 + 低/高温 + 更新时刻；
           没有就明确显示「天气获取失败」（红色醒目），不再画误导性的「晴 0°/0°」。 */
        if (today_i >= 0) {
            int today_code = d->w_dcode[today_i];
            int lo10 = d->w_lo[today_i], hi10 = d->w_hi[today_i];
            n = segs_u8(ln, SEG_CAP, 0, T_Z24, "今日天气");
            n = segs_u8(ln, SEG_CAP, n, T_Z24, " ");
            n = segs_u8(ln, SEG_CAP, n, T_Z24, neo_weather_text(today_code));
            n = segs_u8(ln, SEG_CAP, n, T_Z24, " ");
            if (lo10 < 0) { n = segs_u8(ln, SEG_CAP, n, T_Z24, "-"); lo10 = -lo10; }
            n = segs_num(ln, SEG_CAP, n, T_Z24, lo10 / 10);
            n = segs_u8(ln, SEG_CAP, n, T_Z24, "°");
            n = segs_u8(ln, SEG_CAP, n, T_Z24, "/");
            if (hi10 < 0) { n = segs_u8(ln, SEG_CAP, n, T_Z24, "-"); hi10 = -hi10; }
            n = segs_num(ln, SEG_CAP, n, T_Z24, hi10 / 10);
            n = segs_u8(ln, SEG_CAP, n, T_Z24, "°");
            /* 追赶不上今日（旧缓存）时 w_ts 仍是上次成功时刻，照常显示更新时间。 */
            if (d->w_ts > 0) {
                int uh = (int)((d->w_ts % 86400) / 3600);
                int um = (int)((d->w_ts % 3600) / 60);
                char ub[24];
                snprintf(ub, sizeof(ub), " 更新%02d:%02d", uh, um);
                n = segs_u8(ln, SEG_CAP, n, T_Z24, ub);
            }
            run_center(fb, ln, n, NEO_WEATHER_V, 0, col_lun);
        } else {
            n = segs_u8(ln, SEG_CAP, 0, T_Z24, "天气获取失败");
            run_center(fb, ln, n, NEO_WEATHER_V, 0, col_hol);
        }
    }

    /* 中部：周一打头 7 列。表头 + 5 行月格（本月 + 下月补位），格子留白均匀 */
    const int dim  = days_in_month(d->year, d->month);
    const int col0 = first_col(wd, d->day);            /* 列 0 = 周一 */
    const int rows = 5;
    const int gx0 = 20, gw = LW - 2 * gx0;             /* 网格左右沿 */
    const int cw = gw / GRID_COLS;

    for (int c = 0; c < GRID_COLS; c++) {
        n = segs_cps(ln, SEG_CAP, 0, T_C24, &c_wd[col_wday(c)], 1);
        run_draw(fb, ln, n, gx0 + cw * c + (cw - run_w(ln, n, 0)) / 2,
                 NEO_WD_BASE, 0, (c >= 5) ? col_hol : col_lun);
    }

    for (int cell = 0; cell < rows * GRID_COLS; cell++) {
        const int col = cell % GRID_COLS, row = cell / GRID_COLS;
        const int cx = gx0 + cw * col + cw / 2;
        const int cy = NEO_GRID_TOP + row * NEO_ROW_H;
        /* 日期：本月 1..dim，之后取下月补位日 */
        int day, mon2 = d->month, yr2 = d->year, next = 0;
        if (cell >= col0 && cell - col0 < dim) {
            day = cell - col0 + 1;
        } else if (cell < col0) {
            /* 上月尾巴（参考图首格 30 = 上月最后一天）：粗略取上月天数 */
            int pm = d->month - 1, py = d->year;
            if (pm < 1) { pm = 12; py--; }
            day = days_in_month(py, pm) - (col0 - cell) + 1;
            mon2 = pm; yr2 = py; next = -1;
        } else {
            next = 1;
            day = cell - col0 - dim + 1;
            mon2 = d->month + 1;
            if (mon2 > 12) { mon2 = 1; yr2++; }
        }
        const int is_today = (!next && day == d->day);
        const int is_hol   = (!next && is_holiday(d->year, d->month, day));

        /* 今日 = 描边框（参考图样式）。R3.4.0：只框住日期数字 + 农历小字（框高 56，
           原 72 把上面的天气角标也圈进去了，且底部压到下一行）；顶对齐 cy+4。 */
        if (is_today)
            stroke_round_rect(fb, cx - cw / 2 + 3, cy + NEO_TODAY_Y,
                              cw - NEO_TODAY_W_PAD, NEO_TODAY_H, 9, 2, col_today);

        /* R3.2.0：每格顶部 2 字天气角标（如「晴/多云/小雨」），就画在日期数字
           正上方。日期由 (yr2,mon2,day) 反查 15 天预报；今日格只用白框标记，「今」
           字已删除（用户要求）。字体字号不变。 */
        int wcode = wcode_for_day(d, yr2, mon2, day);
        if (wcode >= 0) {
            n = segs_u8(ln, SEG_CAP, 0, T_C16, neo_weather_short(wcode));
            run_draw(fb, ln, n, cx - run_w(ln, n, 0) / 2, cy + NEO_BADGE_V, 0,
                     (next || col >= 5 || is_hol) ? col_lun : col_grid);
        }

        lunar_date_t l2;
        const char *small = NULL;
        if (lunar_from_solar(yr2, mon2, day, &l2) == 0) {
            small = fest_lun_lookup(l2.lMonth, l2.lDay);
            if (!small && l2.term >= 0) small = S_TERM[l2.term];
            if (!small) small = S_LDAY[l2.lDay - 1];
        }

        char buf[12];
        snprintf(buf, sizeof(buf), "%d", day);
        n = segs_str(ln, SEG_CAP, 0, T_D32, buf);
        /* R2.6.0：补位日（上月尾 / 下月头）用农历色显示，不再用 C_K 黑字画在黑底上
           （旧版补位等于隐形，用户以为没画）。用 col_lun 与本月 col_grid 区分。 */
        uint8_t dcol = next ? col_lun : ((col >= 5 || is_hol) ? col_hol : col_grid);
        if (is_today) dcol = col_today;
        run_draw(fb, ln, n, cx - run_w(ln, n, 0) / 2, cy + NEO_NUM_V, 0, dcol);
        if (small) {
            n = segs_u8(ln, SEG_CAP, 0, T_C16, small);
            /* R2.6.1：补位农历也用农历色（原 C_K 黑字画黑底 = 隐形）；本月沿用周末/节日配色。 */
            run_draw(fb, ln, n, cx - run_w(ln, n, 0) / 2, cy + NEO_LUN_V, 0,
                     next ? col_lun : ((col >= 5 || is_hol) ? col_hol : col_lun));
        }
    }

    /* 底部双栏（左 ≤340px / 右从 348 起）：左 = 农历 / 星期 / 干支两行，
       右 = 宜 / 忌（标签色块 + 事项，超宽截断）。统一 z24（字体不变）。 */
    if (has_lu) {
        const int rx = 290;   /* R2.6.0 左右对称分界，右栏从此起 */
        char l2s[40], l3[40];
        int gm = -1, gb = -1, gd = lunar_gz_day(d->year, d->month, d->day);
        lunar_gz_month(d->year, d->month, d->day, &gm, &gb);

        /* 第 1 行：农历日期 + 星期X */
        n = segs_u8(ln, SEG_CAP, 0, T_Z24, lu.isLeap ? "农历闰" : "农历");
        n = segs_u8(ln, SEG_CAP, n, T_Z24, S_LMON[lu.lMonth - 1]);
        n = segs_u8(ln, SEG_CAP, n, T_Z24, "月");
        n = segs_u8(ln, SEG_CAP, n, T_Z24, S_LDAY[lu.lDay - 1]);
        n = segs_u8(ln, SEG_CAP, n, T_Z24, " 星期");
        n = segs_cps(ln, SEG_CAP, n, T_Z24, &c_wd[wd], 1);
        clip_segs(ln, &n, rx - gx0 - 12);
        run_draw(fb, ln, n, gx0 + 4, NEO_FOOT_V + 22, 0, col_lun);

        /* 第 2 行：年干支 + 生肖 + 月干支 + 日干支 */
        snprintf(l2s, sizeof(l2s), "%s%s%s年", S_GAN[lu.gzYearStem],
                 S_ZHI[lu.gzYearBranch], S_ANI[lu.animal]);
        n = segs_u8(ln, SEG_CAP, 0, T_Z24, l2s);
        if (gm >= 0 && gb >= 0) {
            snprintf(l3, sizeof(l3), " %s%s月", S_GAN[gm], S_ZHI[gb]);
            n = segs_u8(ln, SEG_CAP, n, T_Z24, l3);
        }
        if (gd >= 0) {
            snprintf(l3, sizeof(l3), " %s%s日", S_GAN[gd % 10], S_ZHI[gd % 12]);
            n = segs_u8(ln, SEG_CAP, n, T_Z24, l3);
        }
        clip_segs(ln, &n, rx - gx0 - 12);
        run_draw(fb, ln, n, gx0 + 4, NEO_FOOT_V + 54, 0, col_lun);

        /* 右栏：宜 / 忌。R2.6.0 左右对称：左栏 x=24..~286、右栏 x=290..540，
           各占约半屏；旧版 rx=348 把右栏挤到 200px，宜忌事项只露出两个词。 */
        const int jian = (lu.lDay - 1) % 12;
        char yi[64], ji[64];
        snprintf(yi, sizeof(yi), "%s %s %s", lunar_jian_yi(jian, 0),
                 lunar_jian_yi(jian, 1), lunar_jian_yi(jian, 2));
        snprintf(ji, sizeof(ji), "%s %s", lunar_jian_ji(jian, 0), lunar_jian_ji(jian, 1));

        fill_round_rect(fb, rx, NEO_FOOT_V + 4, 26, 24, 3, col_yi);
        n = segs_u8(ln, SEG_CAP, 0, T_Z24, "宜");
        run_draw(fb, ln, n, rx + 6, NEO_FOOT_V + 26, 0,
                 (col_yi == C_K) ? C_W : C_K);
        n = segs_u8(ln, SEG_CAP, 0, T_Z24, yi);
        clip_segs(ln, &n, LW - rx - 44);
        run_draw(fb, ln, n, rx + 34, NEO_FOOT_V + 26, 0, col_yi);

        fill_round_rect(fb, rx, NEO_FOOT_V + 36, 26, 24, 3, col_ji);
        n = segs_u8(ln, SEG_CAP, 0, T_Z24, "忌");
        run_draw(fb, ln, n, rx + 6, NEO_FOOT_V + 58, 0,
                 (col_ji == C_K) ? C_W : C_K);
        n = segs_u8(ln, SEG_CAP, 0, T_Z24, ji);
        clip_segs(ln, &n, LW - rx - 44);
        run_draw(fb, ln, n, rx + 34, NEO_FOOT_V + 58, 0, col_ji);
    }
}

/* ---------- 版面：红格 ---------- */

static void draw_grid(uint8_t *fb, const cal_date_t *d, int wd, int en)
{
    seg_t ln[SEG_CAP];
    int n;

    n = ln_year_mon(ln, d, en);
    run_center(fb, ln, n, GD_L1_BASE, 0, C_K);

    draw_big(fb, d->day, GD_BIG_V, &cal_font_b180_digits[0][0],
             CAL_B180_W, CAL_B180_H, CAL_B180_STRIDE, CAL_B180_W, C_R);

    n = ln_weekday(ln, wd, en, T_L48);
    run_center(fb, ln, n, GD_L3_BASE, 0, C_R);

    const int dim = days_in_month(d->year, d->month);
    const int col0 = first_col(wd, d->day);
    const int rows = (col0 + dim + GRID_COLS - 1) / GRID_COLS;

    /* 表头 */
    for (int i = 0; i < GRID_COLS; i++) {
        n = ln_head(ln, i, en);
        const int u = GRID_U + i * GRID_CELL_W + (GRID_CELL_W - run_w(ln, n, 0)) / 2;
        run_draw(fb, ln, n, u, GD_WD_BASE, 0, C_K);
    }

    const int row_h = row_h_of(rows, LH - BOT_MARGIN - GD_GRID_V, GD_ROW_MAX);
    const int gw = GRID_COLS * GRID_CELL_W, gh = rows * row_h;

    /* 外框是大圆角描边，格线只画在格与格之间 —— 最近的内部线离角弧还有一整格
       （74 px），不会被弧切到。 */
    stroke_round_rect(fb, GRID_U, GD_GRID_V, gw, gh, GD_GRID_R, LINE_T, C_K);
    for (int i = 1; i < GRID_COLS; i++)
        fill_rect(fb, GRID_U + i * GRID_CELL_W, GD_GRID_V, LINE_T, gh, C_K);
    for (int j = 1; j < rows; j++)
        fill_rect(fb, GRID_U, GD_GRID_V + j * row_h, gw, LINE_T, C_K);

    /* 今日 = 圆角红底反白；节假日 = 圆角黄底黑字（今日优先）。色块让开格线，
       四角才读得出是圆的。 */
    for (int day = 1; day <= dim; day++) {
        const int cell = col0 + day - 1;
        const int row = cell / GRID_COLS, col = cell % GRID_COLS;
        if (row >= rows) break;
        const int cu = GRID_U + col * GRID_CELL_W;
        const int cv = GD_GRID_V + row * row_h;
        const int is_today = (day == d->day);
        const int pad = LINE_T + CHIP_PAD;

        if (is_today)
            fill_round_rect(fb, cu + pad, cv + pad, GRID_CELL_W - 2 * pad,
                            row_h - 2 * pad, GD_CELL_R, C_R);
        else if (is_holiday(d->year, d->month, day))
            fill_round_rect(fb, cu + pad, cv + pad, GRID_CELL_W - 2 * pad,
                            row_h - 2 * pad, GD_CELL_R, C_Y);

        char buf[12];   /* 避免新GCC -Wformat-truncation: %d 最坏11字节 */
        snprintf(buf, sizeof(buf), "%d", day);
        const int dn = segs_str(ln, SEG_CAP, 0, T_D32, buf);
        const int w = run_w(ln, dn, 0);
        const int dbase = cv + (row_h + NUM_H) / 2;
        run_draw(fb, ln, dn, cu + (GRID_CELL_W - w) / 2, dbase, 0, is_today ? C_W : C_K);
    }
}

/* ---------- 版面：翻页牌 ---------- */

static void draw_flap(uint8_t *fb, const cal_date_t *d, int wd, int en)
{
    seg_t ln[SEG_CAP];
    int n;

    /* 整页黑外框 + 底边芥末带（带子盖住外框下沿，参考图就是这么画的） */
    stroke_round_rect(fb, 0, 0, LW, LH, FL_FRAME_R, FL_FRAME_T, C_K);
    fill_rect(fb, 0, LH - FL_BAND_H, LW, FL_BAND_H, C_Y);

    /* 左上黑牌：白色大日期。单日用 b180，双日降 b 才放得下（两枚 b180 会叠墨） */
    fill_round_rect(fb, FL_TX, FL_TY, FL_TW, FL_TH, FL_TR, C_K);
    if (d->day < 10)
        draw_big_at(fb, d->day, FL_TY + (FL_TH - CAL_B180_H) / 2,
                    &cal_font_b180_digits[0][0], CAL_B180_W, CAL_B180_H, CAL_B180_STRIDE,
                    CAL_B180_W, FL_TX + (FL_TW - CAL_B180_W) / 2, C_W);
    else
        draw_big_at(fb, d->day, FL_TY + (FL_TH - CAL_B_H) / 2,
                    &cal_font_b_digits[0][0], CAL_B_W, CAL_B_H, CAL_B_STRIDE,
                    CAL_B_W, FL_TX + (FL_TW - 2 * CAL_B_W) / 2, C_W);

    /* 中缝 + 左右铰粒：牌是黑的，缝读得出来的只有切断白字那一段 */
    const int midv = FL_TY + FL_TH / 2;            /* 209 */
    fill_rect(fb, FL_TX, midv - FL_SEAM / 2, FL_TW, FL_SEAM, C_K);
    fill_round_rect(fb, FL_TX - 10, midv - FL_PIN_H / 2, FL_PIN_W, FL_PIN_H, 6, C_K);
    fill_round_rect(fb, FL_TX + FL_TW - FL_PIN_W + 16, midv - FL_PIN_H / 2,
                    FL_PIN_W, FL_PIN_H, 6, C_K);

    /* 右栏：月名（黑，EN 降 32 档）/ 红年 / 红星期，挤在牌的下沿一带 */
    n = ln_month(ln, d, en, en ? T_L32 : T_L48);
    run_draw(fb, ln, n, FL_RX, FL_MON_BASE, 0, C_K);
    n = segs_num(ln, SEG_CAP, 0, T_L32, d->year);
    run_draw(fb, ln, n, FL_RX, FL_YR_BASE, 0, C_R);
    n = ln_weekday(ln, wd, en, T_L32);
    run_draw(fb, ln, n, FL_RX, FL_WD_BASE, 0, C_R);

    /* 月格：列 0 = 周日、列间细竖线。周末与节假日数字红，今日 = 贴数字的
       描边胶囊，节假日 = 行带底一个红点（与参考图一致：今日若是节假日，点照画） */
    const int dim = days_in_month(d->year, d->month);
    const int col0 = first_col_sun(wd, d->day);
    const int rows = (col0 + dim + GRID_COLS - 1) / GRID_COLS;
    const int rp = (FL_ROW1 - FL_ROW0) / rows;     /* 行距按行数吃满，红点不压下一行 */

    stroke_round_rect(fb, FL_GX, FL_GY, FL_GW, FL_GH, FL_GR, FL_GT, C_K);
    for (int i = 1; i < GRID_COLS; i++)
        fill_rect(fb, FL_GX + FL_PAD + FL_PITCH * i - FL_RULE_T / 2, FL_GY + 52,
                  FL_RULE_T, FL_GH - 66, C_K);

    for (int i = 0; i < GRID_COLS; i++) {
        n = ln_head_sun(ln, i, en);
        const int u = FL_GX + FL_PAD + i * FL_PITCH + (FL_PITCH - run_w(ln, n, 0)) / 2;
        run_draw(fb, ln, n, u, FL_HEAD_BASE, 0, (i == 0 || i == 6) ? C_R : C_K);
    }

    for (int day = 1; day <= dim; day++) {
        const int cell = col0 + day - 1;
        const int row = cell / GRID_COLS, col = cell % GRID_COLS;
        if (row >= rows) break;                    /* 数据不自洽时截断，不越界画 */
        const int bt = FL_ROW0 + rp * row;         /* 行带顶 */
        const int nt = bt + (rp - FL_LANE - NUM_H) / 2;   /* 数字盒顶，底部留点道 */
        const int hol = is_holiday(d->year, d->month, day);
        const int red = hol || col == 0 || col == 6;

        char buf[12];   /* 避免新GCC -Wformat-truncation: %d 最坏11字节 */
        snprintf(buf, sizeof(buf), "%d", day);
        const int dn = segs_str(ln, SEG_CAP, 0, T_D32, buf);
        const int w = run_w(ln, dn, 0);
        const int cu = FL_GX + FL_PAD + col * FL_PITCH;
        const int du = cu + (FL_PITCH - w) / 2;

        if (day == d->day)
            stroke_round_rect(fb, du - FL_CHIP_X, nt - FL_CHIP_Y, w + 2 * FL_CHIP_X,
                              NUM_H + 2 * FL_CHIP_Y, FL_CHIP_R, FL_CHIP_T, C_K);
        if (hol)
            fill_circle(fb, cu + FL_PITCH / 2, bt + rp - FL_LANE / 2 - 1,
                        FL_DOT_R, C_R);

        run_draw(fb, ln, dn, du, nt + NUM_H, 0, red ? C_R : C_K);
    }
}

/* ---------- 版面：打卡点阵 ---------- */

static void draw_punch(uint8_t *fb, const cal_date_t *d, int wd, int en)
{
    seg_t ln[SEG_CAP];
    int n;

    /* 顶部黑牌：月（白）+ 年（芥末）同一基线、整组居中 */
    fill_round_rect(fb, PD_PL_U, PD_PL_V, PD_PL_W, PD_PL_H, PD_PL_R, C_K);
    seg_t yr[SEG_CAP];
    const int mtbl = en ? T_L32 : T_L48;
    n = ln_month(ln, d, en, mtbl);
    const int mw = run_w(ln, n, 0);
    const int yn = segs_num(yr, SEG_CAP, 0, mtbl, d->year);
    const int yw = run_w(yr, yn, 0);
    const int x0 = MID - (mw + PD_PL_GAP + yw) / 2;
    run_draw(fb, ln, n, x0, PD_PL_BASE, 0, C_W);
    run_draw(fb, yr, yn, x0 + mw + PD_PL_GAP, PD_PL_BASE, 0, C_Y);

    /* 悬垂红大日期：右缘对齐 507，盒顶 122，墨迹 128..191，上下各让开牌 / 框 */
    draw_big_at(fb, d->day, PD_DAY_V, &cal_font_b64_digits[0][0],
                CAL_B64_W, CAL_B64_H, CAL_B64_STRIDE, CAL_B64_W,
                PD_DAY_U1 - ((d->day < 10) ? 1 : 2) * CAL_B64_W, C_R);

    /* 星期：与大日期同一水平带，左边 */
    n = ln_weekday(ln, wd, en, T_L48);
    run_draw(fb, ln, n, PD_WD_U, PD_WD_BASE, 0, C_K);

    /* 身体大圆角框 + 每行 5 圆按自然日顺序（不按周对齐） */
    stroke_round_rect(fb, PD_BX, PD_BY, PD_BW, PD_BH, PD_BR, PD_BT, C_K);

    const int dim = days_in_month(d->year, d->month);
    const int nrows = (dim + PD_COLS - 1) / PD_COLS;
    const int span = (PD_BOT - PD_TOP) / nrows;
    const int py = (span < PD_PY_MAX) ? span : PD_PY_MAX;   /* 行距 */
    const int cr = (py - 9) / 2;                            /* 圆半径（dia = py - 9） */

    for (int day = 1; day <= dim; day++) {
        const int r = (day - 1) / PD_COLS, c = (day - 1) % PD_COLS;
        const int cx = PD_BX + PD_INSET + PD_PITCH * c + PD_PITCH / 2;
        const int cy = PD_TOP + py * r + py / 2;
        const int hol = is_holiday(d->year, d->month, day);

        uint8_t fg;
        if (day == d->day)     { fill_circle(fb, cx, cy, cr, C_R); fg = C_W; }
        else if (day < d->day) { fill_circle(fb, cx, cy, cr, C_K); fg = C_W; }
        else if (hol)          { fill_circle(fb, cx, cy, cr, C_Y); fg = C_K; }
        else                   { stroke_circle(fb, cx, cy, cr, 3, C_K); fg = C_K; }

        char buf[12];   /* 避免新GCC -Wformat-truncation: %d 最坏11字节 */
        snprintf(buf, sizeof(buf), "%d", day);
        const int dn2 = segs_str(ln, SEG_CAP, 0, T_D32, buf);
        run_draw(fb, ln, dn2, cx - run_w(ln, dn2, 0) / 2, cy + NUM_H / 2, 0, fg);
    }

    /* 图例：四颗点与四态对应，整条居中落在框底。EN 用 24 档（32 档会顶穿框） */
    {
        const int ltbl = en ? T_L24 : T_C32;
        const int dr = en ? 8 : 12;
        const uint32_t *zh[4] = { c_lg_past, c_lg_today, c_lg_hol, c_lg_next };
        const char *ea[4] = { "PAST", "TODAY", "HOLIDAY", "NEXT" };
        int tw[4], wsum = 0;

        for (int i = 0; i < 4; i++) {
            const int k = en ? segs_str(ln, SEG_CAP, 0, ltbl, ea[i])
                             : segs_cps(ln, SEG_CAP, 0, ltbl, zh[i], 2);
            tw[i] = run_w(ln, k, 0);
            wsum += 2 * dr + PD_LG_TEXT_GAP + tw[i] + PD_LG_ITEM_GAP;
        }
        wsum -= PD_LG_ITEM_GAP;

        int lu = PD_BX + (PD_BW - wsum) / 2;
        const int dcy = PD_LG_BASE - 12;           /* 点心与文字视觉中心对齐 */
        for (int i = 0; i < 4; i++) {
            if (i == 0)      fill_circle(fb, lu + dr, dcy, dr, C_K);
            else if (i == 1) fill_circle(fb, lu + dr, dcy, dr, C_R);
            else if (i == 2) fill_circle(fb, lu + dr, dcy, dr, C_Y);
            else             stroke_circle(fb, lu + dr, dcy, dr, 3, C_K);

            const int k = en ? segs_str(ln, SEG_CAP, 0, ltbl, ea[i])
                             : segs_cps(ln, SEG_CAP, 0, ltbl, zh[i], 2);
            run_draw(fb, ln, k, lu + 2 * dr + PD_LG_TEXT_GAP, PD_LG_BASE, 0, C_K);
            lu += 2 * dr + PD_LG_TEXT_GAP + tw[i] + PD_LG_ITEM_GAP;
        }
    }
}

/* ---------- R3.3.0：RSS 文字卡（竖版 552x768，自动换行 + 整屏适配） ----------
 * R3.2.0 版每条标题只画一行、裁到 LW-80：长标题被砍尾（"…我们更"），版面堆在上半截、
 * 下半整片留白，页脚用 T_C16 但 c16 没有数字/月/日/周，屏上只剩一个「五」字。
 * 现在：① 按 24px 字宽贪心折行（一条最多 2 行，不截半个汉字）；
 *       ② 最多 5 条，按可用高度自适应条间距并垂直居中，把整屏用起来；
 *       ③ 条目左侧画列表方块；④ 页脚改用 z24 画「M月D日 周X」，右下角。
 * plain=1 的提示卡（拉取失败 / 未配置）保持短句居中。 */

#define TC_X0        36                   /* 左右页边距 */
#define TC_CH        42                   /* 行高（24px 字 + 18 行距） */
#define TC_TOP       128                  /* 正文区顶（页眉分隔线下方） */
#define TC_BOT       692                  /* 正文区底（下方留给页脚） */
#define TC_MARK      8                    /* 列表方块边长 */
#define TC_INDENT    20                   /* 列表方块与正文的横向间距 */
#define TC_PER_LINES 2                    /* 单条标题最多折 2 行 */
#define TC_ITEMS_MAX 5

/* 量一个 UTF-8 字符在 z24 下的推进宽度；*bytes = 该字符的字节数 */
static int z24_step(const char *s, int *bytes)
{
    uint32_t cp = (unsigned char)*s++;
    int ext = (cp >= 0xE0) ? 2 : (cp >= 0xC0) ? 1 : 0;
    cp &= (ext == 2) ? 0x0F : (ext == 1) ? 0x1F : 0x7F;
    int b = 1;
    while (ext-- && *s) { cp = (cp << 6) | (*s++ & 0x3F); b++; }
    int adv;
    seg_get(T_Z24, cp, &adv);
    *bytes = b;
    return adv;
}

/* 贪心折行：每行不超过 maxw 像素，最多 max_lines 行（装不下的丢弃）。
   line_len[i] 写第 i 行的字节数；返回值 = 实际行数。 */
static int z24_wrap(const char *s, int maxw, int *line_len, int max_lines, int *trunc)
{
    int nl = 0, w = 0, used = 0, start = 0;
    const char *p = s;
    if (trunc) *trunc = 0;
    while (*p && nl < max_lines) {
        int b, adv = z24_step(p, &b);
        if (w > 0 && w + adv > maxw) {
            line_len[nl++] = used - start;
            start = used;
            if (nl >= max_lines) { if (trunc) *trunc = (*p != '\0'); return nl; }
            w = 0;
        }
        w += adv; used += b; p += b;
    }
    if (nl < max_lines && used > start) line_len[nl++] = used - start;
    if (nl == max_lines && *p && trunc) *trunc = 1;
    return nl;
}

/* 取 s 的前 bytes 字节转成 seg（折行后按行绘制用） */
static int segs_u8_n(seg_t *sg, int cap, int n, int tbl, const char *s, int bytes)
{
    int k = 0;
    while (k < bytes && s[k] && n < cap) {
        uint32_t cp = (unsigned char)s[k++];
        int ext = (cp >= 0xE0) ? 2 : (cp >= 0xC0) ? 1 : 0;
        cp &= (ext == 2) ? 0x0F : (ext == 1) ? 0x1F : 0x7F;
        while (ext-- && k < bytes) cp = (cp << 6) | ((unsigned char)s[k++] & 0x3F);
        sg[n].cp = cp; sg[n].tbl = (uint8_t)tbl; n++;
    }
    return n;
}

int cal_face_draw_text_card(uint8_t *fb, void *user)
{
    if (!fb || !user) return -1;
    const cal_text_card_t *card = (const cal_text_card_t *)user;
    seg_t ln[SEG_CAP];
    int n;

    memset(fb, 0x55, FB_LEN);                       /* 白底 */

    if (card->title && card->title[0]) {
        n = segs_u8(ln, SEG_CAP, 0, T_Z24, card->title);
        clip_segs(ln, &n, LW - 2 * TC_X0);
        run_center(fb, ln, n, 84, 0, C_K);
    }
    fill_rect(fb, TC_X0, 108, LW - 2 * TC_X0, 2, C_K);   /* 页眉分隔线 */

    int rows = card->n;
    if (rows < 0) rows = 0;
    if (rows > TC_ITEMS_MAX) rows = TC_ITEMS_MAX;

    if (rows > 0 && card->plain) {
        /* 提示卡：短句居中，整体垂直居中 */
        const int CH = 62;
        int y = (LH - rows * CH) / 2 + 20;
        for (int i = 0; i < rows; i++) {
            if (!card->lines[i] || !card->lines[i][0]) continue;
            n = segs_u8(ln, SEG_CAP, 0, T_Z24, card->lines[i]);
            clip_segs(ln, &n, LW - 2 * TC_X0);
            run_center(fb, ln, n, y + i * CH + 21, 0, C_K);
        }
    } else if (rows > 0) {
        /* 标题列表卡：折行 → 自适应条间距 → 垂直居中铺满 */
        const int x_text = TC_X0 + TC_INDENT;
        const int maxw = LW - x_text - TC_X0;
        int li[TC_ITEMS_MAX][TC_PER_LINES], cnt[TC_ITEMS_MAX], total = 0;
        int trunc[TC_ITEMS_MAX];
        for (int i = 0; i < rows; i++) {
            trunc[i] = 0;
            cnt[i] = (card->lines[i] && card->lines[i][0])
                     ? z24_wrap(card->lines[i], maxw, li[i], TC_PER_LINES, &trunc[i]) : 0;
            total += cnt[i];
        }
        if (total > 0) {
            int gap = 18;
            if (rows > 1) {
                int free_h = (TC_BOT - TC_TOP) - total * TC_CH;
                gap = free_h / (rows - 1);
                if (gap > 72) gap = 72;
                if (gap < 18) gap = 18;
            }
            int total_h = total * TC_CH + (rows - 1) * gap;
            int y = TC_TOP + ((TC_BOT - TC_TOP) - total_h) / 2;
            for (int i = 0; i < rows; i++) {
                const char *p = card->lines[i];
                for (int j = 0; j < cnt[i]; j++) {
                    n = segs_u8_n(ln, SEG_CAP, 0, T_Z24, p, li[i][j]);
                    /* 装不下 2 行的标题：末字换成省略号，读起来知道还有下文 */
                    if (trunc[i] && j == cnt[i] - 1 && n > 0) ln[n - 1].cp = 0x2026;
                    const int base = y + 21;
                    if (j == 0)   /* 条目首行左侧列表方块 */
                        fill_rect(fb, TC_X0, base - 15, TC_MARK, TC_MARK, C_K);
                    run_draw(fb, ln, n, x_text, base, 0, C_K);
                    p += li[i][j];
                    y += TC_CH;
                }
                y += gap;
            }
        }
    }

    /* 页脚：右下角当前日期。R3.2.0 用 T_C16，c16 字库没有数字/月/日/周，屏上只剩一个
       wday 汉字「五」；这里改用 z24 画完整「M月D日 周X」。时钟未同步（1970）不画。 */
    time_t now = time(NULL);
    struct tm tv;
    if (now >= 1577836800 && gmtime_r(&now, &tv) != NULL &&
        tv.tm_mon >= 0 && tv.tm_mon < 12 && tv.tm_wday >= 0 && tv.tm_wday <= 6) {
        n = segs_num(ln, SEG_CAP, 0, T_Z24, tv.tm_mon + 1);
        n = segs_u8(ln, SEG_CAP, n, T_Z24, "月");
        n = segs_num(ln, SEG_CAP, n, T_Z24, tv.tm_mday);
        n = segs_u8(ln, SEG_CAP, n, T_Z24, "日 周");
        n = segs_cps(ln, SEG_CAP, n, T_Z24, &c_wd[tv.tm_wday], 1);
        clip_segs(ln, &n, LW - 2 * TC_X0);
        run_draw(fb, ln, n, LW - TC_X0 - run_w(ln, n, 0), 736, 0, C_K);
    }
    return 0;
}

/* ---------- 入口 ---------- */

int cal_face_draw(uint8_t *fb, void *user)
{
    if (!fb || !user) return -1;
    const cal_date_t *d = (const cal_date_t *)user;
    if (d->month < 1 || d->month > 12 || d->day < 1 || d->day > 31) return -1;
    const int wd = (d->wday >= 0 && d->wday <= 6) ? d->wday : 0;
    const int en = (d->lang == CAL_LANG_EN);

    if (d->style == CAL_STYLE_NEO)
        memset(fb, 0x00, FB_LEN);                   /* 深色样式：全黑底 */
    else
        memset(fb, 0x55, FB_LEN);                   /* 其余：全白底，不画外框 */

    switch (d->style) {
    case CAL_STYLE_GRID:  draw_grid(fb, d, wd, en);  break;
    case CAL_STYLE_FLAP:  draw_flap(fb, d, wd, en);  break;
    case CAL_STYLE_PUNCH: draw_punch(fb, d, wd, en); break;
    case CAL_STYLE_NEO:   draw_neo(fb, d, wd, en);   break;
    default:              draw_warm(fb, d, wd, en);  break;
    }
    return 0;
}
