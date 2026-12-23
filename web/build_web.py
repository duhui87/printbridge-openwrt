#!/usr/bin/env python3
"""Assemble the embedded web UI for the OpenWrt/Linux port.

Reads the upstream browser assets from web-src/ and writes web/:
  web/index.html            inlined HTML/JS with remaining ESP32-only UI hidden
  web/pdf.gz                (copied)
  web/worker.gz             (copied)
  web/assets/bingo-wechat.jpg
"""
import os
import re
import shutil
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.normpath(os.path.join(ROOT, "..", "web-src"))
OUT = ROOT
VERSION = "2.4.2-openwrt"


def read(name):
    with open(os.path.join(SRC, name), "r", encoding="utf-8") as f:
        return f.read()


def write(rel, data):
    path = os.path.join(OUT, rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(data)


def fail(msg):
    sys.stderr.write("build_web.py: " + msg + "\n")
    sys.exit(1)


NEW_REPORT_WIFI = r"""function reportWifi(v){
 const ok=v.phase==='online'&&v.ip&&v.ip!=='0.0.0.0';
 $('phase').textContent=ok?'OpenWrt 已连接 · '+(v.ssid||'LAN'):'等待网络连接';
 $('banner').className=ok?'yes':'wait';
 $('lan').textContent=ok?'同一局域网内的手机或电脑可打开下方地址；也可访问 '+location.host+'/。':'未检测到局域网 IP，请在 OpenWrt 系统设置中检查网络接口。';
 $('addr').hidden=!ok;
 if(ok){
  const url=location.origin+'/';
  if($('addr').textContent!==url){$('addr').textContent=url;$('addr').href=url}
 }
 const qr=$('qrbox');
 if(ok){
  const text=location.origin+'/#k='+encodeURIComponent(key);
  if(qrFor!==text){renderQR(text);qrFor=text}
  qr.hidden=false;
 }else qr.hidden=true;
 $('setup').hidden=true;
 $('wifiSec').hidden=true;
 $('aphelp').textContent='';
}"""


def patch_index(html):
    # Inline the assets at the upstream placeholders.
    for marker, name in (
        ("/*QR*/", "qr.min.js"),
        ("/*ENCODER*/", "encode.js"),
        ("/*PLUGIN*/", "plugin.js"),
        ("/*PANEL*/", "panel.js"),
    ):
        if marker not in html:
            fail("missing placeholder " + marker)
        content = read(name)
        if name == "panel.js":
            old = "const manual=!!(v.ap&&ui.chosen&&ui.hasDl);"
            new = "const manual=!!(ui.chosen&&ui.hasDl);"
            if old not in content:
                fail("panel.js manualUI pattern not found")
            content = content.replace(old, new, 1)
            content = content.replace(
                "开发板尚未连上可上网的 Wi-Fi，请先完成上方配网；或连板子热点 '+apname+' 打开 192.168.4.1 手动导入本地驱动文件。",
                "路由器尚未获得局域网地址或无法联网；请检查 OpenWrt 网络设置，或上传本地官方插件文件。",
            )
            where_old = (" $('where').textContent=(v.ap?\n"
                         "  '首次使用请先准备打印机官方驱动：选择品牌和型号后点击上方按钮联网获取，或在下方选择对应型号的官方插件（.plugin）校验后保存到开发板。':\n"
                         "  '首次使用请先准备打印机官方驱动：选择品牌和型号后点击上方按钮自动获取，或连板子热点 '+apname+' 打开 192.168.4.1 手动导入。')+\n"
                         "  'HP LaserJet 1022 / 1022n / 1022nw 无需下载驱动。';")
            where_new = (" $('where').textContent=\n"
                         "  '首次使用请先准备打印机官方驱动：选择品牌和型号后点击上方按钮自动获取，或选择对应型号的官方插件（.plugin）校验后保存。'+\n"
                         "  'HP LaserJet 1022 / 1022n / 1022nw 无需下载驱动。';")
            if where_old not in content:
                fail("panel.js where-text block not found")
            content = content.replace(where_old, where_new, 1)
        html = html.replace(marker, content, 1)

    # Replace the Wi-Fi status renderer with the LAN/OpenWrt status renderer.
    pattern = re.compile(r"function reportWifi\(v\)\{.*?\n\}\nasync function scan\(\)",
                         re.DOTALL)
    if not pattern.search(html):
        fail("reportWifi block not found in index.html")
    html = pattern.sub(lambda m: NEW_REPORT_WIFI + "\nasync function scan()",
                       html, count=1)

    # Hide the ESP32 Wi-Fi and OTA sections; their DOM stays for compatibility
    # with the shared panel.js code.
    wifi_sec = '<section id="wifiSec" hidden>'
    if wifi_sec not in html:
        fail("wifiSec section not found")
    ota_old = '<section><details><summary>固件升级</summary>'
    if ota_old not in html:
        fail("OTA section not found")
    html = html.replace(ota_old, '<section hidden><details><summary>固件升级</summary>', 1)

    # Update the subtitle for the OpenWrt port.
    html = html.replace("ESP32-S3　 /　局域网打印", "OpenWrt　 /　局域网打印", 1)
    html = html.replace("{{PROJECT_VER}}", VERSION)
    return html


def main():
    html = patch_index(read("index.html"))
    write("index.html", html)
    for name in ("pdf.gz", "worker.gz"):
        os.makedirs(OUT, exist_ok=True)
        shutil.copyfile(os.path.join(SRC, name), os.path.join(OUT, name))
    os.makedirs(os.path.join(OUT, "assets"), exist_ok=True)
    shutil.copyfile(os.path.join(SRC, "assets", "bingo-wechat.jpg"),
                    os.path.join(OUT, "assets", "bingo-wechat.jpg"))
    print("web UI built at", os.path.join(OUT, "index.html"))


if __name__ == "__main__":
    main()
