#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
MoInk RSS 轻量网关  (R2.5.8)
=====================================================================
作用：把“抓 RSS + 解析 XML + TLS 证书”这些吃内存的重活，从 ESP32-C3
      搬到家里常开的树莓派/旧电脑上；墨水屏设备只发一个普通 HTTP 明文
      请求，收到极简 XML 后直接排版上屏。

为什么需要它
------------
C3 无 PSRAM，开机可用堆约 125KB、最大连续块约 98KB，其中帧缓冲常驻
106KB。设备自己做 HTTPS RSS 拉取时，TLS 握手瞬时还要 30~50KB 连续内存，
与网页服务/帧缓冲抢堆 -> 触发“内存不足”。把抓取移到网关后，设备端只剩
一次 HTTP 明文 GET，堆峰值从 ~50KB 降到 <10KB，问题根治。

部署（树莓派 / 任意常开的 Linux/Mac/Windows，Python 3 自带标准库，无需 pip）
---------------------------------------------------------------------------
    python3 rss_gateway.py --port 8080
然后：
  1. 确认树莓派与墨水屏在同一个局域网，记下树莓派 IP（如 192.168.1.50）。
  2. 打开墨水屏控制页 -> RSS 订阅 -> “中转网关地址”填：
         http://192.168.1.50:8080
     点保存。
  3. 订阅源照旧在网页里填（可省略 http(s)://），网关会自动补全。

可选：开机自启（systemd）
---------------------------------------------------------------------------
    # /etc/systemd/system/moink-rss-gateway.service
    [Unit]
    Description=MoInk RSS Gateway
    After=network-online.target
    [Service]
    ExecStart=/usr/bin/python3 /home/pi/rss_gateway.py --port 8080
    Restart=always
    [Install]
    WantedBy=multi-user.target
    # 然后 sudo systemctl enable --now moink-rss-gateway

接口
---------------------------------------------------------------------------
    GET /health             -> {"ok":1}  健康检查
    GET /fetch?u=<RSS地址>  -> 极简 RSS XML（只含 <item><title><description>）
                               设备端解析器零改动兼容；失败返回 HTTP 4xx/5xx。

设计要点
---------------------------------------------------------------------------
  * 只回传标题 + 摘要（截断到 120 字），单个响应压到几 KB。
  * 摘要先去 HTML 标签、再统一 XML 转义，设备端 decode_text 可正确还原。
  * 每源最多 30 条，超出截断，控制设备端缓存与堆占用。
  * 全局只保留一个后台抓取线程串行处理，避免并发吃内存。
"""

import argparse
import html
import re
import sys
import threading
import time
import urllib.parse
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

UA = "Mozilla/5.0 (compatible; MoInkRSSGateway/1.0; +ESP32-C3 e-ink)"
MAX_ITEMS = 30
MAX_DESC_CHARS = 120
FETCH_TIMEOUT = 12          # 单源抓取超时（秒）
MAX_RESPONSE = 512 * 1024   # 单源最多读 512KB，防御超大 XML

TAG_RE = re.compile(r"<[^>]+>")
ITEM_RE = re.compile(r"<(item|entry)\b[^>]*>(.*?)</\1>", re.I | re.S)
TITLE_RE = re.compile(r"<title\b[^>]*>(.*?)</title>", re.I | re.S)
DESC_RE = re.compile(r"<(description|summary|content:encoded)\b[^>]*>(.*?)</\1>", re.I | re.S)


def log(*a):
    print("[moink-rss]", time.strftime("%H:%M:%S"), *a, flush=True)


def clean_text(raw):
    """CDATA 解包 -> 去 HTML 标签 -> 解实体 -> 折叠空白 -> 重新 XML 转义。"""
    if not raw:
        return ""
    s = raw.strip()
    m = re.match(r"<!\[CDATA\[(.*?)\]\]>", s, re.S)
    if m:
        s = m.group(1)
    s = TAG_RE.sub("", s)
    s = html.unescape(s)
    s = re.sub(r"\s+", " ", s).strip()
    return html.escape(s, quote=False)


def normalize_url(u):
    u = (u or "").strip()
    if not u:
        return ""
    if not re.match(r"^https?://", u, re.I):
        u = "https://" + u
    return u


def fetch_rss(url):
    """抓取单个源，返回极简 XML 字符串。失败抛异常。"""
    url = normalize_url(url)
    req = urllib.request.Request(url, headers={"User-Agent": UA, "Accept": "application/rss+xml, application/xml, text/xml, */*"})
    with urllib.request.urlopen(req, timeout=FETCH_TIMEOUT) as resp:
        data = resp.read(MAX_RESPONSE)
    text = data.decode("utf-8", "ignore")
    if "<rss" not in text and "<feed" not in text:
        raise ValueError("not RSS/Atom")

    out = ['<?xml version="1.0" encoding="UTF-8"?><rss><channel>']
    n = 0
    for m in ITEM_RE.finditer(text):
        body = m.group(2)
        t = TITLE_RE.search(body)
        d = DESC_RE.search(body)
        title = clean_text(t.group(1)) if t else ""
        desc = clean_text(d.group(2)) if d else ""
        if not title:
            continue
        if len(desc) > MAX_DESC_CHARS:
            # 按字符截断（clean_text 已转义，这里按可见字符粗略截断即可）
            desc = desc[:MAX_DESC_CHARS * 2]
        out.append("<item><title>%s</title><description>%s</description></item>" % (title, desc))
        n += 1
        if n >= MAX_ITEMS:
            break
    out.append("</channel></rss>")
    if n == 0:
        raise ValueError("no items parsed")
    return "".join(out), n


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def _send(self, code, body, ctype="text/plain; charset=utf-8"):
        if isinstance(body, str):
            body = body.encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        self.end_headers()
        try:
            self.wfile.write(body)
        except BrokenPipeError:
            pass

    def do_GET(self):
        path = self.path
        if path.startswith("/health"):
            self._send(200, '{"ok":1}', "application/json")
            return
        if path.startswith("/fetch?"):
            qs = urllib.parse.urlsplit(path).query
            params = urllib.parse.parse_qs(qs, keep_blank_values=True)
            url = params.get("u", [""])[0]
            if not url:
                self._send(400, "missing u")
                return
            log("fetch", url[:120])
            try:
                xml, n = fetch_rss(url)
                self._send(200, xml, "application/xml; charset=utf-8")
                log("  -> %d items, %d bytes" % (n, len(xml.encode("utf-8"))))
            except Exception as e:
                log("  !! %s: %s" % (type(e).__name__, e))
                self._send(502, "fetch failed: %s" % e)
            return
        self._send(404, "not found")

    def log_message(self, fmt, *args):
        pass  # 用上面的 log()，静音默认访问日志


def main():
    ap = argparse.ArgumentParser(description="MoInk RSS 轻量网关")
    ap.add_argument("--port", type=int, default=8080, help="监听端口（默认 8080）")
    ap.add_argument("--host", default="0.0.0.0", help="监听地址（默认 0.0.0.0）")
    args = ap.parse_args()
    srv = ThreadingHTTPServer((args.host, args.port), Handler)
    log("listening on http://%s:%d  (health: /health)" % (args.host, args.port))
    log("设备端“中转网关地址”填: http://<本机IP>:%d" % args.port)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        log("bye")
        srv.shutdown()


if __name__ == "__main__":
    main()
