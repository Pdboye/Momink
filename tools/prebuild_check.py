# -*- coding: utf-8 -*-
"""MoInk 编译前自检（R2.4.0a）。

修两件事：
1) 项目路径含中文 —— PlatformIO 的 ESP-IDF 构建在 Windows 下会在含中文的
   路径里生成 GBK 编码的 build.ninja，随后它自己按 UTF-8 读，直接崩：
   UnicodeDecodeError: 'utf-8' codec can't decode byte ... (espidf.py,
   extract_linker_script_fragments)。拦截并提示移到纯英文路径。
2) 旧构建缓存损坏 —— 之前在别的路径（尤其中文路径）编译失败过，.pio 缓存
   里的 build.ninja 已经坏了；检测到解不开就整目录清掉。
"""
import os
import shutil
import sys


def main():
    proj = os.path.abspath(os.getcwd())

    # 1) 路径检查
    try:
        proj.encode("ascii")
    except UnicodeEncodeError:
        print()
        print("[MoInk] 错误：项目路径包含中文或特殊字符：")
        print("        " + proj)
        print()
        print("[MoInk] 在 Windows 上编译 ESP-IDF 项目，路径里不能有中文。")
        print("        请把整个项目文件夹移动到纯英文路径，例如：")
        print("            C:\\MoInk\\MoInk-R2.4.0")
        print("        然后再运行 一键编译.bat")
        print()
        return 1

    # 2) 缓存自检：build.ninja 解不开（含 GBK）就清缓存
    pio_dir = os.path.join(proj, ".pio")
    if os.path.isdir(pio_dir):
        for root, _dirs, files in os.walk(pio_dir):
            if "build.ninja" in files:
                ninja = os.path.join(root, "build.ninja")
                try:
                    with open(ninja, "rb") as fp:
                        fp.read().decode("utf-8")
                except UnicodeDecodeError:
                    shutil.rmtree(pio_dir, ignore_errors=True)
                    print("[MoInk] 检测到损坏的旧构建缓存(.pio)，已自动清理，"
                          "本次会全量重新编译")
                    break
    return 0


if __name__ == "__main__":
    sys.exit(main())
