# 贡献指南（CONTRIBUTING）

感谢你愿意为墨印 · MoInk 贡献代码、文档或硬件适配经验。本项目以 GPL-3.0 开源，所有贡献同样以 GPL-3.0 发布。

## 开始前

1. 阅读 [docs/CONTRACT.md](docs/CONTRACT.md)（帧格式、色码、引脚、API 锁定契约）与 [docs/入门教程.md](docs/入门教程.md)。
2. 想找点事做的话，可以先看看 [ROADMAP.md](ROADMAP.md) 里列出的已知不足与待优化方向，挑一项感兴趣的开 Issue 讨论。
3. 先开一个 Issue 讨论较大改动，避免与正在进行的工作冲突。
3. 确认改动不破坏以下硬约束：
   - 色码 `0x00=黑 0x01=白 0x02=黄 0x03=红`
   - 16 字节帧头 + 2bpp 载荷，`MOINK_API_VERSION` 仅在帧契约变化时递增
   - ESP32-C3 无 PSRAM，任何新增大缓冲必须评估堆峰值与 httpd 栈占用

## 开发与提交流程

```bash
# 1. 建分支
git checkout -b feat/你的功能名      # 或 fix/、docs/、refactor/

# 2. 编译验证
python3 -m platformio run -e moink

# 3. 若修改了 page/index.html，务必重新固化内嵌页
python3 tools/make_index_header.py

# 4. 前端回归（可选，需 Node.js）
node tools/mock_device_server.js
# 另开终端运行 playwright 回归

# 5. 提交
git add -A
git commit -m "feat(calendar): 支持天气坐标随日历设置保存"
```

### 提交信息格式（Conventional Commits）

```
<type>(<scope>): <简短描述>
```

常用 `type`：`feat` / `fix` / `docs` / `refactor` / `test` / `chore`；
`scope` 可用 `frame` / `calendar` / `weather` / `rss` / `carousel` / `keys` / `page` / `power` / `tools` / `docs`。

## 版本一致性检查（必做）

发布前必须核对三处版本一致：

| 位置 | 字段 |
|---|---|
| `src/version.h` | `MOINK_VERSION` |
| `page/index.html` | `<meta name="version" ...>` |
| `src/index_html.h` | 由 `tools/make_index_header.py` 生成，脚本会自动断言 |

## Pull Request 检查清单

- [ ] `python3 -m platformio run -e moink` 编译通过、无新增警告
- [ ] 改动页面后已运行 `tools/make_index_header.py` 且 `src/index_html.h` 一并提交
- [ ] 未提交 `.pio/`、`*.bin`、`*.zip`、日志文件等构建产物（发布件走 GitHub Releases）
- [ ] 未硬编码 WiFi 密码、Token、设备密钥等敏感信息
- [ ] 已在真机或 mock 服务上验证核心路径
- [ ] 更新了 `CHANGELOG.md` 与相关文档（如有用户可见变化）
- [ ] 新增/修改的源码文件头保留 GPL 声明与版权归属

## 报告问题

请使用 Bug report 模板，并尽量附带：
- 固件版本（设置页或 `/api/info` 的 `ver`）
- 硬件供电方式（锂电 / USB）与屏幕批次
- 串口日志（115200）与复现步骤
