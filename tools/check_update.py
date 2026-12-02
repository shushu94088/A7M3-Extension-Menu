#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""check_update.py - 检查 GitHub 是否有新版本（稳定版控制台 [9] 调用）
   - 读取本文件里的 VERSION（与包版本同步）
   - 查 GitHub API releases/latest（失败再退 tags）
   - 只做只读网络请求；离线/代理异常时给出清晰提示
"""
import json
import os
import re
import sys
import urllib.request

VERSION = "2.10"
REPO = "shushu94088/A7M3-Extension-Menu"
API_RELEASE = "https://api.github.com/repos/%s/releases/latest" % REPO
API_TAGS = "https://api.github.com/repos/%s/tags?per_page=1" % REPO
PAGE = "https://github.com/%s" % REPO


def norm(v):
    v = (v or "").strip().lower()
    if v.startswith("v"):
        v = v[1:]
    m = re.match(r"^(\d+)(?:\.(\d+))?(?:\.(\d+))?", v)
    if not m:
        return None
    return tuple(int(x or 0) for x in m.groups())


def fetch(url, timeout=8):
    req = urllib.request.Request(url, headers={
        "User-Agent": "A7M3-Extension-Menu/%s (update-check)" % VERSION,
        "Accept": "application/vnd.github+json",
    })
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return json.loads(r.read().decode("utf-8", "replace"))


def main():
    print("当前版本: v%s" % VERSION)
    print("检查仓库: %s" % PAGE)
    latest = None
    body = ""
    url = PAGE
    try:
        j = fetch(API_RELEASE)
        latest = j.get("tag_name") or ""
        body = (j.get("body") or "").strip()
        url = j.get("html_url") or PAGE
    except Exception:
        try:
            j = fetch(API_TAGS)
            if isinstance(j, list) and j:
                latest = j[0].get("name") or ""
                url = PAGE + "/releases"
        except Exception as e:
            print("")
            print("[!] 无法连接 GitHub（%s）" % type(e).__name__)
            print("    常见原因: 网络/代理不可用、公司防火墙、DNS 异常。")
            print("    可手动打开: %s 查看是否有新版本" % PAGE)
            return 1
    if not latest:
        # 仓库没有 release/tag 时，回退到最新 commit（只读查询）
        try:
            j = fetch("https://api.github.com/repos/%s/commits?per_page=1" % REPO)
            if isinstance(j, list) and j:
                c = j[0]
                sha = (c.get("sha") or "")[:8]
                date = ((c.get("commit") or {}).get("committer") or {}).get("date", "")
                msg = ((c.get("commit") or {}).get("message") or "").splitlines()
                msg = msg[0] if msg else ""
                print("")
                print("[i] 仓库暂无版本 tag/release，显示最新提交:")
                print("    最新提交: %s   %s" % (sha, date))
                print("    提交说明: %s" % msg[:120])
                print("    仓库地址: %s" % PAGE)
                print("    本地包: v%s —— 若你的包是从 GitHub 下载的，可对比提交时间/说明判断是否更新。" % VERSION)
                return 0
        except Exception:
            pass
        print("[!] 未能解析最新版本，请手动打开: %s" % PAGE)
        return 1
    cands = [x for x in (norm(latest), norm(VERSION)) if x]
    if not cands or len(cands) < 2:
        print("最新版本: %s" % latest)
        return 0
    if cands[0] <= cands[1]:
        print("")
        print("[OK] 已是最新版本（最新: %s ｜ 本地: v%s）" % (latest, VERSION))
        return 0
    print("")
    print("[*] 发现新版本: %s  （本地 v%s）" % (latest, VERSION))
    if body:
        lines = [l for l in body.splitlines() if l.strip()]
        print("    更新说明（节选）:")
        for l in lines[:12]:
            print("    " + l[:120])
    print("    下载/查看: %s" % url)
    print("    升级方法: 下载新压缩包，解压到新文件夹后重新注入（无需卸载旧版）。")
    return 0


if __name__ == "__main__":
    sys.exit(main())
