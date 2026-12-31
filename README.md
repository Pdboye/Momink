# 墨印 · MoInk

> **把喜欢的瞬间，放在身边。**
> 基于 ESP32-C3 与华为拆机四色电子墨水屏（768×552，黑/白/黄/红）的电子照片 / 电子拍立得 / 日历挂件。

[![License: GPL-3.0](https://img.shields.io/badge/License-GPL--3.0-blue.svg)](LICENSE)
[![Platform: ESP32-C3](https://img.shields.io/badge/Platform-ESP32--C3-orange.svg)](platformio.ini)
[![Framework: ESP-IDF 6.1](https://img.shields.io/badge/Framework-ESP--IDF%206.1-red.svg)](platformio.ini)
[![Version: R3.6.0](https://img.shields.io/badge/Version-R3.6.0-brightgreen.svg)](src/version.h)

设备自带 WiFi 热点，手机连上即可在浏览器完成 **选图 → 裁剪 → 四色抖动 → 上屏 / 加入轮播**，无需 App、无需服务器；断电后画面永久保持。也可配入家庭 WiFi，通过局域网 IP 访问。

## ✨ 核心功能

| 功能 | 说明 |
|---|---|
| 🖼️ 四色电子照片 | 华为拆机 768×552 黑/白/黄/红墨水屏（2bpp，105,984 B 帧），图像合成 100% 在浏览器端完成 |
| ✂️ 浏览器端处理 | 内嵌 Cropper.js v1.6.2，支持裁剪 / 旋转 / EXIF 方向摆正；`eink-warm` 暖调算法 + 8 种抖动核 + 四色平局裁决量化器 |
| 📅 整屏四色月历 | 农历 / 节气 / 干支 / 生肖 / 宜忌由固件本地推算（`lunar.c`，1901–2100）；配色 9 档可选；中英可切；每天自动换日 |
| 🌤️ 设备自主天气 | 设备 STA 联网后自行 HTTPS 拉取 Open-Meteo 15 天逐日预报（免 key），随日历每日更新；经纬度随日历设置一并保存 |
| 📰 RSS 订阅上屏 | 设备端流式解析 RSS，自动轮换订阅源，支持定时自动上屏与机身按键换源 |
| 🔁 按键触发轮播 | 最多 8 张画面存设备 `store` 分区；「加入轮播」不立即刷屏，短按机身键换下一张；支持进度反馈与模拟按键接口 |
| ⌨️ 自定义实体按键 | 两路 GPIO + 动作映射（`/api/keys`），深睡低电平唤醒，支持 `/api/key/sim` 模拟触发 |
| ⚙️ 设备管理与诊断 | 热点名/密码、STA 联网、休眠与唤醒节奏、画面旋转 0°/180°、残影清理、电池电压、恢复出厂 |

> **版本说明**：R3.0.0 起分区表改为单 app 槽并移除 OTA 与网页热更新，控制页恒定随固件内嵌（`src/index_html.h`），因此**必须使用整包 `merged.bin` 线刷**。详见 [docs/CHANGELOG.md](docs/CHANGELOG.md)。

## 📦 硬件清单

| 部件 | 规格 |
|---|---|
| 主控 | ESP32-C3 SUPERMINI（RISC-V 单核，无 PSRAM） |
| 屏幕 | 华为拆机 768×552 四色电子墨水屏（2bpp） |
| 唤醒按键 | GPIO5 → GND（低电平，长按 8s 恢复出厂） |
| 电池检测 | GPIO0（ADC1_CH0，470k:100k 分压） |

| 信号 | GPIO | 用途 |
|---|---|---|
| 3.3V / GND | 3V3 / GND | 屏幕供电与地 |
| SCK / MOSI | 4 / 6 | SPI 时钟 / 数据 |
| CS / DC | 7 / 1 | 片选 / 数据命令 |
| RST / BUSY | 3 / 10 | 复位 / 忙信号 |
| 唤醒键 / 电池 ADC | 5 / 0 | 低电平唤醒 / 分压采样 |

> 引脚与帧协议锁定见 [docs/CONTRACT.md](docs/CONTRACT.md)。建议使用锂电池供电：ESP32 发射 WiFi 时峰值电流较大，仅靠 USB 供电可能导致热点启动慢或 RSS 拉取失败。

## 🚀 快速开始

### 1. 编译固件

需要 [PlatformIO Core](https://platformio.org/)（Python 3.11+）：

```bash
python3 -m pip install platformio
python3 -m platformio run -e moink
```

产物在 `.pio/build/moink/`：
- `firmware.bin` — app 镜像（0x10000）
- `merged.bin` — 整包镜像（bootloader 0x0 + 分区表 0x8000 + app 0x10000）

Windows 用户可直接双击 `一键编译.bat`，macOS / Linux 可运行 `./一键编译.sh`。

### 2. 刷机

```bash
python3 -m esptool --chip esp32c3 write_flash 0x0 .pio/build/moink/merged.bin
```

刷整包会清除 NVS（热点名、WiFi、按键、轮播设置需重新配置）。若仅更新应用且分区表未变，可只刷 app：

```bash
python3 -m esptool --chip esp32c3 write_flash 0x10000 .pio/build/moink/firmware.bin
```

### 3. 首次使用

1. 上电后连接热点 `MoInk-XXXX`（默认开放）；
2. 浏览器打开 `http://192.168.4.1`，选择照片 → 调图 → 上传上屏或「加入轮播」；
3. 在「日历 / 网络」页设置经纬度、STA 家庭 WiFi、RSS 订阅源。

### 4. 修改控制页后重新固化

`page/index.html` 是页面源码，`src/index_html.h` 是固件内嵌副本。改动页面后**必须**重新固化并核对版本一致：

```bash
python3 tools/make_index_header.py
```

脚本会断言页面 `<meta>` 中的版本与 `src/version.h` 的 `MOINK_VERSION` 一致，不一致会直接报错。

## 📁 目录结构

```
.
├── src/                     # ESP-IDF 固件源码（frame / calendar / weather / rss / carousel / keys ...）
│   ├── version.h            # 唯一版本号 MOINK_VERSION + 帧契约 MOINK_API_VERSION
│   └── index_html.h         # 由 page/index.html 固化生成的控制页
├── page/
│   ├── index.html           # 单文件控制页（HTML/CSS/JS）
│   └── vendor/              # Cropper.js v1.6.2（MIT）
├── tools/                   # 字模烘焙、页面固化、帧校验、算法门禁、mock 回归服务
├── docs/                    # 契约、入门教程、完整变更日志、发布流程
├── platformio.ini           # PlatformIO 构建配置（framework-espidf@4.60100.0）
├── partitions.csv           # 分区表
├── sdkconfig.defaults / sdkconfig.moink
├── LICENSE                  # GPL-3.0
└── NOTICE.md                # 第三方组件与致谢声明
```

## 📚 文档

| 文档 | 内容 |
|---|---|
| [docs/入门教程.md](docs/入门教程.md) | 新手图文教程 |
| [docs/CONTRACT.md](docs/CONTRACT.md) | 帧格式、色码、几何、引脚、API 锁定契约 |
| [docs/CHANGELOG.md](docs/CHANGELOG.md) | 完整版本更新记录 |
| [CHANGELOG.md](CHANGELOG.md) | 近期版本摘要 |
| [docs/RELEASE.md](docs/RELEASE.md) | 维护者发布流程 |
| [CONTRIBUTING.md](CONTRIBUTING.md) | 贡献指南 |
| [ROADMAP.md](ROADMAP.md) | **已知不足与期待大家继续优化的方向** |
| [SECURITY.md](SECURITY.md) | 安全策略 |

## ⚠️ 约定

- **色码固定**：`0x00=黑 0x01=白 0x02=黄 0x03=红`（实测标定，改动前必读 `docs/CONTRACT.md`）
- **帧协议**：16 字节帧头（魔数 / 版本 / 面板 / 尺寸 / CRC16-CCITT-FALSE）+ 2bpp 载荷，设备端逐字节校验
- 固件不做图像处理，所有像素由浏览器端合成后发送
- 请勿在固件中启用蓝牙：ESP32-C3 无 PSRAM，蓝牙会挤占 WiFi 缓冲

## 🙏 致谢与许可

说实话，这个项目并不是我们从头写出来的，而是在几位开源前辈的肩膀上做了一点整合与调试，能力所限，仍有很多不成熟之处。谨在此逐一致谢（完整声明见 [NOTICE.md](NOTICE.md)）：

- **[WorkBuddy](https://www.workbuddy.cn/)**（腾讯混元驱动的 AI 协作助手）—— **本次 R3.4.0 → R3.6.0 迭代、问题排查及开源规范化整理的主要功臣**：从界面重排、天气与 RSS 链路修复、按键路由补齐，到编译回归、文档与发布规范，几乎每一处改动背后都有它的协助；它仍可能有疏漏，一切以真机实测与社区反馈为准；
- **[atunverse/moink](https://github.com/atunverse/moink)** —— 最初的 MoInk 固件、屏幕驱动基线、帧协议与 **eink-warm** 暖调算法，感谢原作者开源硬件与代码；
- **[mccding/huaweimoink](https://github.com/mccding/huaweimoink)** —— **R1.5.8 基线**的固件与控制页（日历换日「刷完就睡」、深睡与唤醒节奏等），本项目 R2.x / R3.x 正是在这一版基础上继续往前挪的，底层大量机制仍沿用其设计；
- **[panyihang/3.98Inch-ESP32C3-EPD](https://github.com/panyihang/3.98Inch-ESP32C3-EPD)** —— 四色抖动色阶（**Sierra-3 / Sierra-2 抖动核**、四色平局裁决量化器）与节假日表的重要参考，让我们少走了很多弯路；
- 另有 Cropper.js（MIT）、Noto CJK、`solarlunar`、ESP-IDF 等组件与数据，详见 [NOTICE.md](NOTICE.md)。

若署名或出处有出入，恳请指正，我们一定及时更正。本项目以 **[GNU GPL-3.0](LICENSE)** 开源发布：你可以自由使用、修改和再分发，但衍生作品须同样以 GPL-3.0 开源，并保留原版权与许可声明。

## 🛠️ 还需要大家一起优化的地方

当前版本仍有一些已知不足和未竟的想法，我们水平有限，非常欢迎有兴趣的朋友一起提 Issue、提 PR、补实测数据或分享经验，详见 [ROADMAP.md](ROADMAP.md)。哪怕只是指出一个笔误、补一张实拍图，对社区都很有帮助。
