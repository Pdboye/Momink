/* 宿主机渲染 harness：调用 cal_face_draw 画 2bpp 帧，按 epd 布局解码成 PNG */
#include <stdio.h>
#include <stdlib.h>
#include "cal_face.h"

#define PHYS_W 768
#define PHYS_H 552
#define RB (PHYS_W / 4)

int main(int argc, char **argv)
{
    int y = (argc > 1) ? atoi(argv[1]) : 2026;
    int m = (argc > 2) ? atoi(argv[2]) : 12;
    int d = (argc > 3) ? atoi(argv[3]) : 4;
    int style = (argc > 4) ? atoi(argv[4]) : 0;

    /* 星期几（Zeller/gmtime 口径 0=周日） */
    static const int t[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    int yy = (m < 3) ? y - 1 : y;
    int wd = (yy + yy / 4 - yy / 100 + yy / 400 + t[m - 1] + d) % 7;

    uint8_t *fb = malloc(RB * PHYS_H);
    cal_date_t cd = { y, m, d, wd, CAL_LANG_ZH, style };
    if (cal_face_draw(fb, &cd) != 0) { fprintf(stderr, "draw fail\n"); return 1; }

    FILE *f = fopen("/tmp/cal_out.ppm", "wb");
    fprintf(f, "P6\n%d %d\n255\n", PHYS_W, PHYS_H);
    /* 布局：行 y 存在第 (PHYS_H-1-y) 行，字节 (RB-1-(x>>2))，位 ((x&3)<<1) */
    for (int row = 0; row < PHYS_H; row++) {
        int v = PHYS_H - 1 - row;
        for (int x = 0; x < PHYS_W; x++) {
            int sh = (x & 3) << 1;
            uint8_t c = (fb[v * RB + (RB - 1 - (x >> 2))] >> sh) & 3;
            unsigned char rgb[3];
            switch (c) {
            case 0: rgb[0] = 30; rgb[1] = 26; rgb[2] = 22; break;      /* K */
            case 1: rgb[0] = 255; rgb[1] = 253; rgb[2] = 244; break;   /* W 暖纸白 */
            case 2: rgb[0] = 247; rgb[1] = 220; rgb[2] = 143; break;   /* Y */
            default: rgb[0] = 176; rgb[1] = 69; rgb[2] = 31; break;    /* R */
            }
            fwrite(rgb, 1, 3, f);
        }
    }
    fclose(f);
    printf("ok wd=%d -> /tmp/cal_out.ppm\n", wd);
    return 0;
}
