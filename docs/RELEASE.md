# 维护者发布流程（RELEASE）

## 1. 版本与一致性

1. 更新 `src/version.h` 的 `MOINK_VERSION`，并在顶部注释块追加本版变更说明。
2. 同步更新 `page/index.html` 的 `<meta name="version">`。
3. 重新固化内嵌页：
   ```bash
   python3 tools/make_index_header.py
   ```
   脚本会自动断言页面版本与 `MOINK_VERSION` 一致。
4. 更新 `CHANGELOG.md`；完整历史追加到 `docs/CHANGELOG.md`。

## 2. 构建与校验

```bash
python3 -m platformio run -e moink
```

产物：`.pio/build/moink/firmware.bin` 与 `.pio/build/moink/merged.bin`。

校验整包镜像（以 R3.6.0 为例）：

```bash
python3 - <<'PY'
from pathlib import Path
import hashlib
p = Path('.pio/build/moink/merged.bin')
b = p.read_bytes()
print('size:', len(b))
print('md5 :', hashlib.md5(b).hexdigest())
print('bootloader magic:', hex(b[0]), 'partition table magic:', hex(b[0x8000]))
PY
```

预期：`0x0 = 0xE9`、`0x8000 = 0xAA50`，`0x10000` 起与 `firmware.bin` 逐字节一致。

## 3. 提交与打 tag

```bash
git add -A
git commit -m "chore(release): R3.6.0"
git tag -a R3.6.0 -m "MoInk R3.6.0"
git push origin main --tags
```

## 4. 创建 GitHub Release

在 GitHub → Releases → Draft a new release：
- Tag 选 `R3.6.0`，标题 `MoInk R3.6.0`
- 正文粘贴本版更新说明（可从 `CHANGELOG.md` 摘取）
- 上传资产（**不要**把二进制固件提交进 git 仓库，只放在 Release 里）：

| 资产 | 用途 |
|---|---|
| `MoInk-R3.6.0-固件-merged.bin` | 整包线刷（0x0），首次刷 / 分区表变更时用 |
| `MoInk-R3.6.0-固件-app.bin` | 仅 app 升级（0x10000），分区表未变时用 |
| `MoInk-R3.6.0-page.html` | 控制页单文件，便于预览 |
| `MoInk-R3.6.0-源码.zip` | 免装工具链的源码包 |
| `SHA256SUMS.txt` | 上述文件的 SHA-256 校验值 |

生成校验文件：

```bash
sha256sum MoInk-R3.6.0-* > SHA256SUMS.txt
```

## 5. GPL-3.0 合规检查清单

- [ ] 仓库根目录保留完整 `LICENSE`（GPL-3.0）与 `NOTICE.md`
- [ ] README 与 `NOTICE.md` 已覆盖全部来源致谢（atunverse/moink、mccding/huaweimoink R1.5.8 基线、3.98Inch-ESP32C3-EPD 抖动算法、Cropper.js、字库与数据）
- [ ] `page/vendor/` 第三方库保留原版权头与 MIT 声明
- [ ] 发布二进制镜像时附带源码获取方式（本仓库地址或源码 zip）
- [ ] 源码中无硬编码 WiFi 密码、Token、个人密钥
- [ ] 未入库授权不明的第三方参考素材

## 6. 发布后

- 在 README 徽章中更新版本号
- 如有破坏性分区表变更，在 Release 正文顶部用醒目提示说明「必须整包线刷」
