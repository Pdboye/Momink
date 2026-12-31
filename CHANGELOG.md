# 更新日志（CHANGELOG）

本项目遵循 [Keep a Changelog](https://keepachangelog.com/zh-CN/1.1.0/) 与语义化版本约定。
完整历史（R1.2.0 起）见 [docs/CHANGELOG.md](docs/CHANGELOG.md)。

## [R3.6.0] - 2026-12-21

### Fixed
- 新增 `/api/key/sim`（GET+POST），修复「模拟按键换图」一直 404 的问题；与真实按键共用 `keys_do()` 路径。
- 手机 HEIC 照片上传增加 `createImageBitmap(File)` → canvas → JPEG 兜底解码；仍不支持时给出明确提示（另存为 JPEG）。
- RSS 拉取加固：超时 15s → 30s、失败自动重试一次、缓冲 2048、通用 UA、`Connection: close`。
- 加入轮播进度达 100% 时明确提示「设备正在写入轮播槽」，消除「100% 后卡住」的误导。

### Notes
- 分区表 / 帧格式 / API 版本零变动。网页与热点速度主要受 USB 供电与 NVS 残留配置影响。

## [R3.5.1] - 2026-12-19

### Fixed
- `weather_apply`：天气拉取时间戳变化只落 NVS、不再单独触发整屏重绘，避免刷屏队列堆积拖慢页面。
- `weather_start`：wait 前先 drain 残留信号量，消除超时后的误判。
- `app_main` 启动关键节点增加 ERROR 级诊断日志。

## [R3.5.0] - 2026-12-19

### Changed
- 「加入轮播」只入列不刷屏（`?car=1`）；页面删除「换下一张」与「到换图间隔就换下一张」，换图统一走机身按键。
- 天气经纬度纳入日历设置一起保存；新增 `calendar_weather_daily_tick()`，天气随日历每日自动更新。

## [R3.4.0] - 2026-12-18

### Changed
- 日历版式按参考图重排（天气行/表头/月格/今日框互不粘连）；字库补 ASCII 标点冒号。
- 页面图文底栏加入轮播入口、上传图标缩小；换日时刻改时/分输入；配色三行与三按钮同行；网络页删注释与「上屏入口」。

### Fixed
- RSS 订阅源保存与拉取测试：固件增 GET 别名与 body 排空，页面加 POST→GET 回退与 9s 超时；热点有客户端时兜底窗口放宽到 600s，页面加 `/api/ping` 心跳。

## [R3.3.0] - 2026-12-18

### Changed
- RSS 文字卡版式重做（最多 5 条、贪心折行、页脚日期）；「加入轮播」改走 `/api/frame?car=1`；日历自动换日与天气默认开启。

## [R3.2.2] - 2026-12-18

### Fixed
- 修复 ESP-IDF 6.1 下 `esp_crt_bundle` PSA 验签失败导致天气与 RSS HTTPS 握手全败的问题。
- 恢复 RSS 换源能力（`/api/rss/next` 与机身按键动作 4）；修 R3.2.2 传轮播队列挂死。

## [R3.2.1] - 2026-12-17

### Fixed
- 修 R3.2.0 小栈任务内做 TLS + 整屏绘制导致的栈溢出重启；天气与 RSS 改独立 14KB 任务执行。

## [R3.0.0] - 2026-12-16

### Changed
- **破坏性变更**：分区表合并为单 factory app，删除 otadata；移除 OTA 与控制页热更新；必须整包线刷 `merged.bin`。
- 日历天气升级为 Open-Meteo 15 天逐日预报。

> 各版本预编译固件与控制页单文件见 GitHub Releases（创建仓库后按 [docs/RELEASE.md](docs/RELEASE.md) 发布）。
