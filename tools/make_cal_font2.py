#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""R2.4.0 月历字模生成器：c24/c20/c16 三档汉字（Noto Sans CJK Bold，1bpp 点阵）。
数据源与页面预览一致（冬青黑体换 Noto，观感相同）。缺字 = 空位，不画花屏。
    python3 tools/make_cal_font2.py     # 输出 src/cal_font2.h / src/cal_font2.c
"""
import os, sys
try:
    from PIL import Image, ImageDraw, ImageFont
except ImportError:
    sys.exit("需要 Pillow")

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CJK = ("/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc", 2)  # SC 子字体
THRESHOLD = 110

WEEK = "日一二三四五六"
GAN  = "甲乙丙丁戊己庚辛壬癸"
ZHI  = "子丑寅卯辰巳午未申酉戌亥"
ANI  = "鼠牛虎兔龙蛇马羊猴鸡狗猪"
MON  = "正二三四五六七八九十冬腊闰月"
DAYC = "初十廿卅一二三四五六七八九"
TERM = "小大寒立春雨水惊蛰分清谷夏满芒至暑秋处白露冬雪"
FESTS = "元旦情人节妇女植树愚劳动青年儿童建党建军教师国庆平安夜圣诞龙抬端午七夕中元中秋重阳腊八"
YIJI = "宜忌出行上任见贵扫除疗病祭祀祈福开市修饰平治订盟安床捕捉造屋栽植破屋坏垣求医交易入学纳财进人口筑堤埋葬修补动土仓官赴任服药栽种诉讼嫁娶葬争水"
EXTRA = "前危头定宵当成执收放明星期篇闭降零霜"

# R2.5.7：z24 从「GB2312 一级全库 3755 字」精简为「常用字表 + 固件固定语」。
#   R2.5.0 为 RSS 任意标题烘了全库，24px 点阵 ~270KB，而绝大多数字永远用不到，
#   还把 app 槽撑到 96% —— 这是字库体积的绝对大头。
#   现在只保留：① 现代汉语高频常用字（覆盖日常 / 新闻标题绝大多数场景）；
#   ② 运行时从 cal_face.c / rss.c 的字符串字面量里扫描出全部汉字（固件固定语
#      零缺字的机器保证，日历「今日X月X日周X」/ 农历干支 / RSS 卡提示语 /
#      页眉「RSS 订阅 第X页共X页」一个不漏）；③ ASCII 与中文标点。
#   缺字仍是留空位、不画花屏（cal_font2_z24_get 返回 NULL），符合用户「满足日历
#   需求和常用中英文字库即可、不用所有中文字」的要求。
COMMON = (
    "的一是在不了有和人这中大上国个我以要他时来用们生到作地于出就分对成会可主发年动同工也能下过子说产种面而方后多定行学法所民得经十三之进着等部度家电力里如水化高自二理起小物现实加量都两体制机当使点从业本去把性好应开它合还因由其些然前外天政四日那社义事平形相全表间样与关各重新线内数正心反你明看原又么利比或但质气第向道命此变条只没结解问意建月公无系军很情者最立代想已通并提直题党程展五果料象员革位入常文总次品式活设及管特件长求老头基资边流路级少图山统接知较将组见计别她手角期根论运农指几九区强放决西被干做必战先回则任取据处队南给色光门即保治北造百规热领七海口东导器压志世金增争济阶油思术极交受联什认六共权收证改清己美再采转更单风切打白教速花带安场身车例真务具万每目至达走积示议声报斗完类八离华名确才科张信马节话米整空元况今集温传土许步群广石记需段研界拉林律叫且究观越织装影算低持音众书布复容儿须际商非验连断深难近矿千周委素技备半办青省列习响约支般史感劳便团往酸历市克何除消构府称太准精值号率族维划选标写存候毛亲快效斯院查江型眼王按格养易置派层片始却专状育厂京识适属圆包火住调满县局照参红细引听该铁价严首底液官德随病苏失尔死讲配女黄推显谈罪神艺席含企望密批营项防举球英氧势告李台落木帮轮破亚师围注远字材排供河态封另施减树溶怎止案言士均武固叶鱼波视仅费紧爱左章早朝害续轻服试食充兵源判护司足某练差致板田降黑犯负击范继兴似余坚曲输修故城夫够送笔船占右财吃富春职觉汉画功巴跟虽杂飞检吸助升阳互初创抗考投坏策古径换未跑留钢曾端责站简述钱副尽帝射草冲承独令限阿宣环双请超微让控州良轴找否纪益依优顶础载倒房突坐粉敌略客袁冷胜绝析块剂测丝协重诉念陈仍罗盐友洋错苦夜刑移频逐靠混母短皮终聚汽村云哪既距卫停烈央察烧行迅境若印洲刻括激孔搞甚室待核校散侵甲游久菜味旧模湖货损预阻毫普稳乙妈植息扩银语挥酒守拿序纸医缺雨吗针刘啊急唱误训愿审附获茶鲜粮斤孩脱硫肥善龙演父渐血欢械掌歌沙著攻谓盾讨晚粒乱燃矛乎杀药宁鲁贵钟煤读班伯香介迫句丰培握兰担弦蛋沉假穿执答乐谁顺烟缩征脸喜松脚困异免背福买染井概慢怕磁倍祖皇促静补评翻肉践尼衣宽扬棉希伤操垂秋宜氢套笔督振架亮末宪庆编牛触映雷销诗座居抓裂胞呼娘景威绿晶厚盟衡鸡孙延危胶屋乡临陆顾掉灯岁措束耐剧玉赵跳哥季课凯胡额款绍卷齐伟蒸殖永宗苗川炉岩贯诺养巧鳞度的日电冬树产画"
)


def scan_source_cjk():
    """扫描固件源码字符串字面量里的全部汉字 —— 固定语零缺字的机器保证。"""
    import re
    out = set()
    for fn in ("cal_face.c", "rss.c", "calendar.c", "lunar.c"):
        path = os.path.join(ROOT, "src", fn)
        if not os.path.isfile(path):
            continue
        text = open(path, encoding="utf-8").read()
        for lit in re.findall(r'"((?:\\.|[^"\\])*)"', text):
            for ch in lit:
                if "\u4e00" <= ch <= "\u9fff":
                    out.add(ch)
    return "".join(sorted(out))

def gb2312_level1():
    """GB2312 一级汉字 3755 字（16~55 区）：覆盖现代汉语文本 99% 以上用字。
    R3.2.0：RSS 文章标题是任意文本，不能再靠常用字表碰运气。24px 点阵约 270KB，
    app 槽 2.875MB（当前约 1.4MB）放得下。"""
    out = []
    for hi in range(0xB0, 0xD8):
        for lo in range(0xA1, 0xFF):
            try:
                ch = bytes([hi, lo]).decode("gb2312")
            except Exception:
                continue
            out.append(ch)
            if len(out) >= 3755:
                return "".join(out)
    return "".join(out)


SETS = [
    dict(name="c24", w=24, h=24, chars=WEEK+GAN+ZHI+ANI+MON+DAYC+"年"),
    dict(name="c20", w=20, h=20, chars=YIJI+EXTRA),
    # R2.7.0：c16 增补天气角标用字（每格左上角 2 字：晴/多云/阴/雾/细雨/下雨/冻雨/落雪/阵雨/阵雪/雷雨）
    dict(name="c16", w=16, h=16, chars=DAYC+TERM+FESTS+EXTRA+"晴多云阴雾细雨落阵雷冻下"),
    # 大月号：页面预览 88px 粗体数字（墨迹 ~62px 高），烘进 50x64 盒
    dict(name="m", w=50, h=64, chars="0123456789", fontsize=88),
    # R2.5.7：RSS / 日历正文常用字（常用字表 + 固件固定语扫描 + 二级农历字 + ASCII + 标点）。
    #   不再烘 GB2312 一级全库 3755 字 —— 体积大头且绝大多数字用不到。
    dict(name="z24", w=24, h=24, chars=gb2312_level1() + COMMON + scan_source_cjk() + "廿卅仨兩" +
         "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ" +
         ".-°/:,;!?()[]{}'\"+*&%#@=_<>|~" +  # R3.4.0：ASCII 标点补齐（天气行「更新16:21」的冒号、RSS 标题常见英文标点）
         "，。、：；！？—…《》“”‘’·（）【】％＋－×÷＝℃"),
]


def render(set_):
    path, idx = CJK
    font = ImageFont.truetype(path, set_["fontsize"] if "fontsize" in set_ else set_["h"], index=idx)
    chars = "".join(dict.fromkeys(set_["chars"]))   # 去重保序
    glyph_w, glyph_h, stride = set_["w"], set_["h"], (set_["w"] + 7) // 8
    glyphs, cps = {}, []
    for ch in chars:
        img = Image.new("L", (glyph_w*2, glyph_h*2), 255)
        dr = ImageDraw.Draw(img)
        dr.text((glyph_w//2, glyph_h//2), ch, font=font, fill=0, anchor="mm")
        # 简单阈值抖动到 1bpp（THRESHOLD 略低于 128：小字多吃墨防断笔）
        px = img.load()
        best = None
        for scale_step in (0, 1, -1, 2, -2):
            pass
        rows = bytearray(stride * glyph_h)
        # 找墨迹包围盒并居中裁进 WxH
        xs, ys = [], []
        for yy in range(img.height):
            for xx in range(img.width):
                if px[xx, yy] < 160: xs.append(xx); ys.append(yy)
        if xs:
            x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
            iw, ih = x1-x0+1, y1-y0+1
            if iw > glyph_w or ih > glyph_h:
                # 超盒：按比例缩到盒内
                k = min(glyph_w/iw, glyph_h/ih)
                img2 = img.resize((max(1,int(img.width*k)), max(1,int(img.height*k))), Image.LANCZOS)
                px2 = img2.load()
                xs, ys = [], []
                for yy in range(img2.height):
                    for xx in range(img2.width):
                        if px2[xx, yy] < 160: xs.append(xx); ys.append(yy)
                if xs:
                    x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
                    iw, ih = x1-x0+1, y1-y0+1
                img = img2
            ox = (glyph_w - iw)//2; oy = (glyph_h - ih)//2
            for yy in range(ih):
                for xx in range(iw):
                    if px[x0+xx, y0+yy] < THRESHOLD:
                        rows[oy*0]  # noqa
                        ri = oy + yy; ci = ox + xx
                        if 0 <= ri < glyph_h and 0 <= ci < glyph_w:
                            rows[ri*stride + (ci >> 3)] |= 0x80 >> (ci & 7)
        glyphs[ch] = bytes(rows)
        cps.append(ch)
    return cps, glyphs, glyph_w, glyph_h, stride

def main():
    out_h = []
    out_c = []
    out_h.append('''/* 由 tools/make_cal_font2.py 生成，勿手改。
 * R2.4.0 月历三档汉字（c24 表头/农历行、c20 宜忌、c16 月格小字），
 * 1bpp 行主序 MSB 优先，字形在盒内居中；取值 cal_font2_<name>_get(cp)，缺字 NULL。
 */
#ifndef MOINK_CAL_FONT2_H
#define MOINK_CAL_FONT2_H

#include <stdint.h>
''')
    out_c.append('#include "cal_font2.h"\n\n#include <string.h>\n')
    for st in SETS:
        cps, glyphs, w, h, stride = render(st)
        name = st["name"]
        n = len(cps)
        out_h.append('#define CAL_%s_W %d\n#define CAL_%s_H %d\n#define CAL_%s_STRIDE %d\n'
                     % (name.upper(), w, name.upper(), h, name.upper(), stride))
        out_h.append('const uint8_t *cal_font2_%s_get(uint32_t cp);\n' % name)
        out_c.append('static const uint8_t f2_%s_data[%d][%d] = {\n' % (name, n, stride*h))
        for ch in cps:
            rows = glyphs[ch]
            out_c.append('    {')
            for r in range(h):
                row = rows[r*stride:(r+1)*stride]
                out_c.append(','.join('0x%02x' % b for b in row))
                out_c.append(',')
            out_c.append('},\n')
        out_c.append('};\n')
        out_c.append('static const char16_t_style_%s[] = {' % name)  # placeholder removed below
        out_c.pop()
        # 码点表（R3.2.0：按 cp 升序 + 二分查找；扩到全库后线性扫会拖慢排版）
        pairs = sorted((ord(ch), i) for i, ch in enumerate(cps))
        out_c.append('static const struct { uint16_t cp; uint16_t idx; } f2_%s_map[%d] = {\n'
                     % (name, n))
        for cp, i in pairs:
            out_c.append('    { 0x%04x, %d },\n' % (cp, i))
        out_c.append('};\n')
        out_c.append('''const uint8_t *cal_font2_%s_get(uint32_t cp)
{
    if (cp > 0xffffu) return NULL;
    unsigned lo = 0, hi = (unsigned)(sizeof(f2_%s_map) / sizeof(f2_%s_map[0]));
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2;
        if (f2_%s_map[mid].cp == (uint16_t)cp) return f2_%s_data[f2_%s_map[mid].idx];
        if (f2_%s_map[mid].cp < (uint16_t)cp) lo = mid + 1;
        else hi = mid;
    }
    return NULL;
}
''' % (name, name, name, name, name, name, name))
        print(name, n, "glyphs")
    out_h.append('#endif /* MOINK_CAL_FONT2_H */\n')
    io_hdr = open(os.path.join(ROOT, "src/cal_font2.h"), "w", encoding="utf-8", newline="\n")
    io_hdr.write("".join(out_h)); io_hdr.close()
    io_c = open(os.path.join(ROOT, "src/cal_font2.c"), "w", encoding="utf-8", newline="\n")
    io_c.write("".join(out_c)); io_c.close()

if __name__ == "__main__":
    main()
