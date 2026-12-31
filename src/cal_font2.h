/* 由 tools/make_cal_font2.py 生成，勿手改。
 * R2.4.0 月历三档汉字（c24 表头/农历行、c20 宜忌、c16 月格小字），
 * 1bpp 行主序 MSB 优先，字形在盒内居中；取值 cal_font2_<name>_get(cp)，缺字 NULL。
 */
#ifndef MOINK_CAL_FONT2_H
#define MOINK_CAL_FONT2_H

#include <stdint.h>
#define CAL_C24_W 24
#define CAL_C24_H 24
#define CAL_C24_STRIDE 3
const uint8_t *cal_font2_c24_get(uint32_t cp);
#define CAL_C20_W 20
#define CAL_C20_H 20
#define CAL_C20_STRIDE 3
const uint8_t *cal_font2_c20_get(uint32_t cp);
#define CAL_C16_W 16
#define CAL_C16_H 16
#define CAL_C16_STRIDE 2
const uint8_t *cal_font2_c16_get(uint32_t cp);
#define CAL_M_W 50
#define CAL_M_H 64
#define CAL_M_STRIDE 7
const uint8_t *cal_font2_m_get(uint32_t cp);
#define CAL_Z24_W 24
#define CAL_Z24_H 24
#define CAL_Z24_STRIDE 3
const uint8_t *cal_font2_z24_get(uint32_t cp);
#endif /* MOINK_CAL_FONT2_H */
