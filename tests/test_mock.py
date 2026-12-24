#!/usr/bin/env python3
"""End-to-end tests for the OpenWrt/Linux port using --mock mode."""
import gzip
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request

PORT = 18080
IPP_PORT = 18631
PIN = "test-pin-123"
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.path.join(ROOT, "printbridge")


def http(method, path, body=None, headers=None):
    req = urllib.request.Request(
        f"http://127.0.0.1:{PORT}{path}", data=body, method=method,
        headers=headers or {})
    try:
        with urllib.request.urlopen(req, timeout=10) as r:
            return r.status, dict(r.headers), r.read()
    except urllib.error.HTTPError as e:
        return e.code, dict(e.headers), e.read()


def post(path, body=b"", extra=None):
    h = {"X-Print-Key": PIN}
    if extra:
        h.update(extra)
    return http("POST", path, body, h)


def wait_up():
    end = time.time() + 8
    while time.time() < end:
        try:
            with socket.create_connection(("127.0.0.1", PORT), timeout=0.3):
                return
        except OSError:
            time.sleep(0.1)
    raise RuntimeError("daemon did not start")


def pwg_blank_page(width=2480, height=3508):
    h = bytearray(1796)
    def put(off, val):
        h[off:off + 4] = val.to_bytes(4, "big")
    put(276, 300)      # resolution
    put(280, 300)
    put(372, width)
    put(376, height)
    put(384, 8)        # bits per color
    put(388, 8)        # bits per pixel
    put(392, (width * 8 + 7) // 8)
    put(396, 0)
    put(400, 0)        # sgray_8
    rows = b"".join(b"\x00\x80" for _ in range(height))
    return b"RaS2" + bytes(h) + rows


def ipp_attr(tag, name, val):
    if isinstance(val, str):
        val = val.encode()
    if tag in (0x21, 0x23):
        val = int(val).to_bytes(4, "big")
    return bytes([tag]) + len(name).to_bytes(2, "big") + name.encode() + \
        len(val).to_bytes(2, "big") + val


def ipp_request(op, attrs, data=b"", req_id=1):
    body = b"\x01\x01" + op.to_bytes(2, "big") + req_id.to_bytes(4, "big")
    body += b"\x01" + attrs + b"\x03"
    if data:
        body += data
    return body


def ipp_call(op, attrs, data=b""):
    body = ipp_request(op, attrs, data)
    req = urllib.request.Request(
        f"http://127.0.0.1:{IPP_PORT}/ipp/print", data=body, method="POST",
        headers={"Content-Type": "application/ipp"})
    try:
        with urllib.request.urlopen(req, timeout=20) as r:
            return r.status, r.read()
    except urllib.error.HTTPError as e:
        return e.code, e.read()


def ipp_status(resp):
    return int.from_bytes(resp[2:4], "big")


def ipp_get_state(resp):
    idx = resp.find(b"job-state")
    if idx < 0:
        return None
    p = idx + len(b"job-state")
    vlen = int.from_bytes(resp[p:p + 2], "big")
    return int.from_bytes(resp[p + 2:p + 2 + vlen], "big")


def main():
    if not os.path.exists(BIN):
        raise SystemExit("build first: make")
    tmp = tempfile.mkdtemp(prefix="printbridge-test-")
    fw_dir = os.path.join(tmp, "fw")
    mock_dir = os.path.join(tmp, "mock")
    os.makedirs(mock_dir)
    env = dict(os.environ)
    conf = os.path.join(tmp, "printbridge.conf")
    with open(conf, "w") as f:
        f.write(f"mock=1\nmdns=0\nhttp_port={PORT}\nipp_port={IPP_PORT}\n"
                f"pin={PIN}\nweb_root={os.path.join(ROOT, 'web')}\n"
                f"fw_dir={fw_dir}\nmock_dir={mock_dir}\n"
                "hostname=testbridge\n")
    proc = subprocess.Popen([BIN, "--config", conf],
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    try:
        wait_up()
        # Static assets
        st, hdr, data = http("GET", "/")
        assert st == 200 and b"OpenWrt" in data and b"html" in data.lower()
        assert b"function reportWifi" in data and b"ui.chosen&&ui.hasDl" in data
        st, hdr, data = http("GET", "/pdf.mjs")
        assert st == 200 and hdr.get("Content-Encoding") == "gzip"
        assert gzip.decompress(data)
        st, hdr, data = http("GET", "/worker.mjs")
        assert st == 200 and hdr.get("Content-Encoding") == "gzip"
        assert gzip.decompress(data)
        st, hdr, data = http("GET", "/bingo-wechat.jpg")
        assert st == 200 and data[:2] == b"\xff\xd8"
        st, _, _ = http("GET", "/missing")
        assert st == 404

        # Auth
        st, _, _ = http("POST", "/state", b"")
        assert st == 403
        st, _, data = post("/state")
        assert st == 200
        state = json.loads(data)
        assert state["state"] == 2 and state["phase"] == "online"
        assert state["diagnostics"]["driverMatch"] is True
        assert state["diagnostics"]["driver"] == "hp1020"
        assert len(state["drivers"]) == 3
        assert state["diagnostics"]["autoDriver"] == ""

        # Web print -> async queue -> mock file + webResults receipt
        pjl = b"\x1b%-12345X@PJL JOB\n" + b"x" * 400 + b"\x1b%-12345X"
        st, _, data = post("/print", pjl)
        text = data.decode()
        assert st == 200 and text.startswith("已提交 #"), text
        ticket = int(text.split("#", 1)[1].split("，", 1)[0])
        deadline = time.time() + 5
        got = False
        while time.time() < deadline:
            _, _, d = post("/state")
            s = json.loads(d)
            if ticket in s["webResults"]:
                got = True
                break
            time.sleep(0.1)
        assert got, "web ticket not reported"
        files = [f for f in os.listdir(mock_dir) if f.endswith(".zjs")]
        assert len(files) == 1
        with open(os.path.join(mock_dir, files[0]), "rb") as f:
            assert f.read() == pjl

        # Invalid print payload
        st, _, data = post("/print", b"hello")
        assert st == 200 and data.decode().startswith("未提交")

        # Driver endpoints without triggering network downloads
        st, _, data = post("/driver", b"nope")
        j = json.loads(data)
        assert j["ok"] is False and j["key"] == ""
        st, _, data = post("/driver", b"hp1022")
        j = json.loads(data)
        assert j["ok"] is True and j["generation"] == 0
        st, _, data = post("/driver_cancel")
        assert st == 200 and "取消" in data.decode()
        st, _, data = post("/scan")
        assert json.loads(data) == []
        # Firmware OTA endpoints must not exist in this port.
        assert "ota" not in state["diagnostics"]
        st, _, _ = post("/ota_online")
        assert st == 404
        st, _, _ = post("/update")
        assert st == 404

        # Runtime manual upload rejects wrong size and bad checksum
        st, _, rdata = post("/runtime", b"x" * 128999,
                            {"X-Print-Model": "hp1020"})
        assert st == 200 and "校验" in rdata.decode()
        st, _, _ = post("/runtime", b"x" * 10, {"X-Print-Model": "hp1020"})
        assert st == 400
        st, _, _ = post("/runtime", b"x" * 10, {"X-Print-Model": "hp1022"})
        assert st == 400

        # IPP Get-Printer-Attributes
        attrs = (
            ipp_attr(0x47, "attributes-charset", "utf-8") +
            ipp_attr(0x48, "attributes-natural-language", "en") +
            ipp_attr(0x45, "printer-uri",
                     f"ipp://127.0.0.1:{IPP_PORT}/ipp/print")
        )
        st, resp = ipp_call(0x000B, attrs)
        assert st == 200 and ipp_status(resp) == 0
        assert b"printer-name" in resp and b"image/urf" in resp

        # IPP Print-Job with a generated PWG raster page
        pwg = pwg_blank_page()
        attrs2 = (
            ipp_attr(0x47, "attributes-charset", "utf-8") +
            ipp_attr(0x48, "attributes-natural-language", "en") +
            ipp_attr(0x45, "printer-uri",
                     f"ipp://127.0.0.1:{IPP_PORT}/ipp/print") +
            ipp_attr(0x42, "requesting-user-name", "tester") +
            ipp_attr(0x42, "job-name", "pwg-test") +
            ipp_attr(0x49, "document-format", "image/pwg-raster")
        )
        st, resp = ipp_call(0x0002, attrs2, pwg)
        assert st == 200 and ipp_status(resp) == 0, (st, ipp_status(resp))
        assert ipp_get_state(resp) == 9, ipp_get_state(resp)
        time.sleep(0.2)
        files = sorted(f for f in os.listdir(mock_dir) if f.endswith(".zjs"))
        assert len(files) == 2
        with open(os.path.join(mock_dir, files[-1]), "rb") as f:
            zjs = f.read()
        assert zjs.startswith(b"\x1b%-12345X@PJL JOB") and zjs.endswith(
            b"\x1b%-12345X")
        # State reports the IPP job counter and timings
        _, _, d = post("/state")
        s = json.loads(d)
        assert s["jobs"] == 2
        assert s["convert_ms"] >= 0 and s["usb_ms"] >= 0
        print("Mock HTTP/IPP end-to-end tests OK")
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    main()
