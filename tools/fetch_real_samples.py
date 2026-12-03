#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""下载真实 CAD 样本，用于 STEP 解析的端到端回归。

为什么不把这些文件提交进仓库：
  - 体积（本文件约 1.2MB）；
  - 版权（第三方设计，非本项目所有）。

自检（selftest）在检测到 sw_wobble.step 存在时会额外跑 4 条断言，
不存在就打印「[跳过]」，不会失败。

用法：
    python tools/fetch_real_samples.py
"""

import os
import sys
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

SAMPLES = [
    {
        "name": "sw_wobble.step",
        "desc": "SolidWorks 2019 装配体（英寸单位、无 PCURVE、6 个铆钉实例）",
        "urls": [
            "https://cdn.jsdelivr.net/gh/TGSRoboticsTeam/Resources@master/am-4291%20Wobble%20Goal.STEP",
            "https://raw.githubusercontent.com/TGSRoboticsTeam/Resources/master/am-4291%20Wobble%20Goal.STEP",
        ],
        "min_size": 900_000,          # 少于这个多半是错误页
        "check": b"NEXT_ASSEMBLY_USAGE_OCCURRENCE",
    },
]


def fetch(item):
    dst = os.path.join(ROOT, item["name"])
    if os.path.exists(dst) and os.path.getsize(dst) >= item["min_size"]:
        print("[已有] %s (%d 字节)" % (item["name"], os.path.getsize(dst)))
        return True
    for url in item["urls"]:
        try:
            print("[下载] %s <- %s" % (item["name"], url))
            req = urllib.request.Request(url, headers={"User-Agent": "pcb_case_tool/fixture"})
            with urllib.request.urlopen(req, timeout=120) as r:
                data = r.read()
        except Exception as exc:                       # noqa: BLE001 - 换个镜像重试
            print("       失败: %s" % exc)
            continue
        if len(data) < item["min_size"]:
            print("       内容太小（%d 字节），跳过该镜像" % len(data))
            continue
        if item["check"] not in data:
            print("       内容不像预期文件（缺少 %s），跳过该镜像" % item["check"].decode())
            continue
        with open(dst, "wb") as f:
            f.write(data)
        print("[完成] %s (%d 字节)" % (item["name"], len(data)))
        return True
    return False


def main():
    ok = True
    for item in SAMPLES:
        print("-" * 60)
        print(item["desc"])
        if not fetch(item):
            ok = False
            print("[失败] %s 未能获取" % item["name"])
    print("-" * 60)
    if ok:
        print("样本就绪。现在运行 ./build/selftest.exe 会额外执行真实文件断言。")
        print("注意：这些文件不要提交到仓库（体积与版权）。")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
