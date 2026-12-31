cmake_minimum_required(VERSION 3.16)

set(MOINK_SRCS
    "main.c" "epd_drv.c" "settings.c" "netif_ap.c" "captive.c"
    "frame.c" "power.c" "store.c" "carousel.c"
    "calendar.c" "cal_face.c" "cal_font.c" "cal_font2.c" "lunar.c"
    "keys.c" "weather.c" "rss.c")
# R2.4.0: overlay.c（老简约日历角标）已删除；新增 cal_font2.c（月历字模）+ lunar.c（农历推算）
# R2.6.0: 删除 rss.c（RSS 订阅下线）；保留 keys.c（实体按键）
# R2.5.1: 删除 todo.c（待办清单从未使用，整模块移除以节省 Flash/RAM）
# R2.7.0: 删除 ota_web.c（OTA 下线，仅线刷 factory app）。连带裁掉
#         app_update/esp-tls/spi_flash/esp_partition 依赖以缩体积。
# R3.1.0: 设备自主拉天气 —— 恢复 esp_http_client/esp-tls 依赖。
#         Open-Meteo daily 用 format=csv 直连（响应小、免 JSON 组件），
#         复用 SDK 证书 bundle（sdkconfig 已开启，CMN 40 CA）。

idf_component_register(
    SRCS ${MOINK_SRCS}
    INCLUDE_DIRS "."
    PRIV_REQUIRES driver nvs_flash esp_wifi esp_netif esp_event
                  esp_http_server esp_adc esp_hw_support
                  esp_timer lwip esp_http_client esp-tls
)

# PIO 的 ESP-IDF 集成不记录对生成头/版本头的隐式依赖（改了链接仍用旧内容），
# 故显式声明：改页必触发 main.c 重编；改版本号必触发全部源文件重编。
set_property(SOURCE main.c APPEND PROPERTY OBJECT_DEPENDS
             "${CMAKE_CURRENT_SOURCE_DIR}/index_html.h")
set_property(SOURCE ${MOINK_SRCS} APPEND PROPERTY OBJECT_DEPENDS
             "${CMAKE_CURRENT_SOURCE_DIR}/version.h")

# R1.2.0（FB-015）：控制页一律内嵌（唯一真源 = page/index.html），
# 原有的 MOINK_EMBED_PAGE 逃生开关与占位页已删除 —— 设备必须自带控制页，
# 否则首次连接无页面可用；「固件放不下」也早有实际余量（app 仅占槽位 6 成）。
