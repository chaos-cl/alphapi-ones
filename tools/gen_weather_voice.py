#!/usr/bin/env python3
"""天气语音播报生成器 —— Mac 端 TTS → 板载 tech.dat.

流程: 拉取 Open-Meteo 7 天预报 → 组装中文播报词 → macOS `say`(婷婷) 生成
语音 → afconvert 转 22050Hz/16bit → Python 降采样为 8bit 无符号 WAV(与板载
*.dat 同格式) → 经 mpremote 上传覆盖板上 tech.dat。

之后板子上按 A 键(key_map[1]) → playSound('tech') 即播放最新天气语音。

用法: .venv/bin/python tools/gen_weather_voice.py [城市]   (默认郑州)
"""

import json
import struct
import subprocess
import sys
import urllib.request
import wave
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MPREMOTE = str(ROOT / ".venv" / "bin" / "mpremote")
PORT = "/dev/cu.usbmodemAlphaPi_ONES2"
RATE = 22050

WMO = {
    0: "晴", 1: "多云", 2: "多云", 3: "阴", 45: "雾", 48: "雾",
    51: "小雨", 53: "小雨", 55: "小雨", 61: "雨", 63: "中雨", 65: "大雨",
    66: "冻雨", 67: "冻雨", 71: "小雪", 73: "中雪", 75: "大雪", 77: "雪",
    80: "阵雨", 81: "阵雨", 82: "强阵雨", 85: "阵雪", 86: "阵雪",
    95: "雷雨", 96: "雷雨", 99: "雷雨",
}


def fetch(lat, lon):
    url = ("https://api.open-meteo.com/v1/forecast?latitude=%s&longitude=%s"
           "&daily=weather_code,temperature_2m_max,temperature_2m_min,"
           "precipitation_probability_max&timezone=Asia%%2FShanghai&forecast_days=7"
           % (lat, lon))
    d = json.loads(urllib.request.urlopen(url, timeout=20).read())
    dl = d["daily"]
    return [{
        "code": dl["weather_code"][i],
        "tmax": round(dl["temperature_2m_max"][i]),
        "tmin": round(dl["temperature_2m_min"][i]),
        "pop": dl["precipitation_probability_max"][i],
    } for i in range(len(dl["time"]))]


def compose_text(city, days):
    w = lambda c: WMO.get(c, "天气")
    seg = ["%s今天%s，气温%d到%d度" % (city, w(days[0]["code"]),
                                     days[0]["tmin"], days[0]["tmax"])]
    if days[0]["pop"] > 0:
        seg[0] += "，降水概率百分之%d" % days[0]["pop"]
    if len(days) > 1:
        seg.append("明天%s，%d到%d度" % (w(days[1]["code"]),
                                        days[1]["tmin"], days[1]["tmax"]))
    if len(days) > 2:
        seg.append("后天%s，%d到%d度" % (w(days[2]["code"]),
                                        days[2]["tmin"], days[2]["tmax"]))
    return "。".join(seg) + "。"


def tts(text, out_aiff):
    """macOS say: 优先中文语音 Tingting(婷婷), 失败回退默认"""
    r = subprocess.run(["say", "-v", "Tingting", "-o", out_aiff, text],
                       capture_output=True, text=True)
    if r.returncode != 0:
        print("  Tingting 不可用, 使用默认语音:", r.stderr.strip()[:80])
        subprocess.run(["say", "-o", out_aiff, text], check=True)


def to_wav8(aiff_path, out_wav):
    """aiff → 22050Hz/16bit wav (afconvert) → 板载 8bit 格式.

    响度处理链 (用户标定的标准, 所有板载音频必须经过):
      1. 峰值归一化到 71% (≈23135/32767)
      2. ×6.3 增益 (+16dB)
      3. tanh 软限幅 (重压缩广播风格, 峰值 125/128 不破音)
    经魅族15 拆机扬声器实测验收 (RMS 15 → 62)。
    """
    tmp16 = "/tmp/weather_voice_16.wav"
    subprocess.run(["afconvert", aiff_path, "-f", "WAVE", "-d",
                    "LEI16@%d" % RATE, "-c", "1", tmp16], check=True)
    wav = wave.open(tmp16, "rb")
    n = wav.getnframes()
    frames = wav.readframes(n)
    wav.close()
    samples = struct.unpack("<%dh" % n, frames)

    import math
    peak = max(abs(s) for s in samples) or 1
    norm = 23135.0 / peak                      # 峰值归一化到 71%
    out = bytearray()
    for s in samples:
        v = (s * norm * 6.3) / 32767.0
        v = math.tanh(v)
        b = int(v * 126) + 128
        out.append(max(0, min(255, b)))

    hdr = (b"RIFF" + struct.pack("<I", 36 + len(out)) + b"WAVEfmt " +
           struct.pack("<IHHIIHH", 16, 1, 1, RATE, RATE, 1, 8) +
           b"data" + struct.pack("<I", len(out)))
    Path(out_wav).write_bytes(hdr + bytes(out))
    vals = [b - 128 for b in out]
    rms = (sum(v * v for v in vals) / len(vals)) ** 0.5
    return len(out) / RATE, rms


def main():
    city = sys.argv[1] if len(sys.argv) > 1 else "郑州"
    lat, lon = 34.7466, 113.6254
    if city != "郑州":
        try:
            geo = json.loads(urllib.request.urlopen(
                "http://ip-api.com/json/?fields=lat,lon", timeout=10).read())
            lat, lon = geo["lat"], geo["lon"]
        except Exception:
            pass
    days = fetch(lat, lon)
    text = compose_text(city, days)
    print("播报词:", text)

    aiff = "/tmp/weather_voice.aiff"
    tts(text, aiff)
    dur, rms = to_wav8(aiff, "/tmp/weather_voice.wav")
    print("语音时长 %.1f 秒, RMS=%d (+16dB 处理链)" % (dur, rms))

    print("上传覆盖板上 tech.dat ...")
    subprocess.run([MPREMOTE, "connect", PORT, "fs", "cp",
                    "/tmp/weather_voice.wav", ":tech.dat"], check=True)
    print("完成! 板上按 A 键(key_map[1]) 播报天气。")


if __name__ == "__main__":
    main()
