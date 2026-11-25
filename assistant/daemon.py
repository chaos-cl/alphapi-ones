#!/usr/bin/env python3
"""AlphaPi 语音助手 Mac 端守护进程.

独占板子串口, 轮询 'req' 标志: 板子按下 K1 录音后, 拉取录音槽 '3' →
DSP 降噪 → OpenAI 兼容 API 做 Whisper 转写 + LLM 问答 → 答案写回板上
'ans' 文件, 板子屏幕自动显示。

用法:
    .venv/bin/python assistant/daemon.py assistant/config.json
按 Ctrl+C 退出 (释放串口)。板端需已安装 assistant/board_app.py 为 main.py。
"""

import base64
import json
import math
import struct
import sys
import time
from pathlib import Path

import requests
import serial

ROOT = Path(__file__).resolve().parent.parent
PORT = "/dev/cu.usbmodemAlphaPi_ONES2"
OPTION = {"baudrate": 115200}


def drain(s, t=0.3):
    time.sleep(t)
    try:
        return s.read(65536)
    except Exception:
        return b""


class RawRepl:
    """极简 MicroPython raw-REPL 客户端 (适配本板 OK 前缀格式)"""

    def __init__(self, port):
        self.s = serial.Serial(port, **OPTION, timeout=2)

    def close(self):
        try:
            self.s.write(b"\x02")
            drain(self.s, 0.2)
            self.s.close()
        except Exception:
            pass

    def enter(self):
        drain(self.s, 0.3)
        self.s.write(b"\x03\x03\r\n")
        drain(self.s, 0.5)
        self.s.write(b"\x01")
        r = drain(self.s, 0.5)
        if b"raw REPL" not in r:
            self.s.write(b"\x02")
            drain(self.s, 0.3)
            self.s.write(b"\x03\x03\r\n")
            drain(self.s, 0.4)
            self.s.write(b"\x01")
            drain(self.s, 0.5)

    def exec(self, code: bytes, timeout=20):
        self.s.write(code + b"\x04")
        buf = b""
        deadline = time.time() + timeout
        while time.time() < deadline:
            n = self.s.in_waiting
            c = self.s.read(n if n else 1)
            if c:
                buf += c
                if buf.endswith(b"\x04\x04>") or buf.endswith(b"\x04>"):
                    break
        return buf

    def read_file(self, name, max_len=200000):
        r = self.exec(b"import ubinascii, sys\nf=open('" + name.encode() + b"','rb')")
        if b"Traceback" in r:
            return None
        out = bytearray()
        t0 = time.time()
        while time.time() - t0 < 60:
            r = self.exec(
                b"d=f.read(4096)\nif not d:\n    sys.stdout.write('END')\n"
                b"else:\n    sys.stdout.write(ubinascii.b2a_base64(d))\n")
            if b"END" in r:
                break
            if b"Traceback" in r:
                return None
            out += base64.b64decode(r[2:].split(b"\x04")[0].strip())
        return bytes(out)

    def write_text_file(self, name, text, chunk=400):
        self.exec(b"f=open('" + name.encode() + b"','wb')")
        data = text.encode("utf-8")
        for i in range(0, len(data), chunk):
            b64 = base64.b64encode(data[i:i + chunk]).decode()
            self.exec(b"f.write(ubinascii.a2b_base64('" + b64.encode() + b"'))")
        self.exec(b"f.close()")

    def flag(self, name):
        r = self.exec(b"import os,sys\nsys.stdout.write('Y' if '" +
                      name.encode() + b"' in os.listdir() else 'N')\n")
        return b"'Y'" in r or b"Y" == r[2:3]


def clean_dsp(raw: bytes, rate=22050):
    """去直流 → 200Hz 高通 → 噪声门 → 归一化, 返回 16bit PCM"""
    x = [b - 128 for b in raw]
    mean = sum(x) / len(x)
    x = [v - mean for v in x]
    a = math.exp(-2 * math.pi * 200.0 / rate)
    y = []
    py = px = 0.0
    for v in x:
        py = a * (py + v - px)
        px = v
        y.append(py)
    amps = sorted(abs(v) for v in y)
    gate = amps[len(amps) // 10] * 1.5
    y = [v * 0.2 if abs(v) < gate else v for v in y]
    peak = max(abs(v) for v in y) or 1.0
    g = 0.9 * 32767 / peak
    return struct.pack("<%dh" % len(y),
                       *[int(max(-32767, min(32767, v * g))) for v in y])


def asr(cfg, wav_path):
    """语音转写: whisper.cpp 本地推理"""
    import subprocess
    a = cfg["asr"]
    cmd = [a["binary"], "-m", a["model"], "-f", wav_path,
           "-l", a.get("language", "zh"), "-nt", "-np"]
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
    text = r.stdout.strip()
    lines = [ln.strip() for ln in text.splitlines() if ln.strip()]
    return " ".join(lines)


def chat(cfg, question, history):
    llm = cfg["llm"]
    msgs = [{"role": "system", "content": llm.get("system_prompt", "简洁回答")}]
    msgs += history[-6:]
    msgs.append({"role": "user", "content": question})
    r = requests.post(
        llm["base_url"].rstrip("/") + "/chat/completions",
        headers={"Authorization": "Bearer " + llm["api_key"]},
        json={"model": llm["model"], "messages": msgs, "max_tokens": 1024},
        timeout=120)
    r.raise_for_status()
    d = r.json()
    content = d["choices"][0]["message"].get("content", "")
    if not content.strip():
        content = d["choices"][0]["message"].get("reasoning_content", "(无输出)")
    return content


def main():
    cfg_path = sys.argv[1] if len(sys.argv) > 1 else str(ROOT / "assistant" / "config.json")
    cfg = json.loads(Path(cfg_path).read_text())
    if "你的 KEY" in json.dumps(cfg, ensure_ascii=False):
        sys.exit("请先把 api_key 填入 " + cfg_path)

    print("连接板子:", PORT)
    rr = RawRepl(PORT)
    rr.enter()
    rr.exec(b"f=open('3','rb')")
    rr.exec(b"f.close()")
    # 清残留
    rr.exec(b"import os\nif 'req' in os.listdir():\n    os.remove('req')\nif 'ans' in os.listdir():\n    os.remove('ans')\n")
    history = []
    print("就绪。在板子上按 K1 说话。Ctrl+C 退出。")
    try:
        while True:
            time.sleep(2)
            try:
                if not rr.flag("req"):
                    continue
            except Exception as e:
                print("串口异常, 重连:", e)
                rr.close()
                time.sleep(3)
                rr = RawRepl(PORT)
                rr.enter()
                continue
            print("收到录音请求, 拉取音频...")
            raw = rr.read_file("3")
            if not raw:
                rr.exec(b"import os\nos.remove('req')\n")
                continue
            pcm = clean_dsp(raw)
            wav_path = "/tmp/alphapi_asr.wav"
            hdr = (b"RIFF" + struct.pack("<I", 36 + len(pcm)) +
                   b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, 22050,
                                             44100, 2, 16) +
                   b"data" + struct.pack("<I", len(pcm)))
            open(wav_path, "wb").write(hdr + pcm)
            print("  音频 %d 字节, whisper 转写中..." % len(raw))
            try:
                q = asr(cfg, wav_path)
            except Exception as e:
                print("  ASR 失败:", e)
                rr.write_text_file("ans", "识别失败: " + str(e)[:80])
                rr.exec(b"import os\nos.remove('req')\n")
                continue
            try:
                q = asr(cfg, wav)
            except Exception as e:
                print("  ASR 失败:", e)
                rr.write_text_file("ans", "识别失败: " + str(e)[:80])
                rr.exec(b"import os\nos.remove('req')\n")
                continue
            print("  问:", q.strip()[:60])
            if not q.strip():
                rr.write_text_file("ans", "没听清, 再说一次?")
                rr.exec(b"import os\nos.remove('req')\n")
                continue
            print("  LLM 思考中...")
            try:
                a = chat(cfg, q.strip(), history)
            except Exception as e:
                a = "网络错误: " + str(e)[:80]
            history.append({"role": "user", "content": q.strip()})
            history.append({"role": "assistant", "content": a})
            print("  答:", a.strip()[:60])
            rr.write_text_file("ans", a)
            rr.exec(b"import os\nos.remove('req')\n")
    except KeyboardInterrupt:
        print("退出")
    finally:
        rr.close()


if __name__ == "__main__":
    main()
