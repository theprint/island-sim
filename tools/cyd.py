"""MiniWorld serial helper.

  python tools/cyd.py COM3 shot out.png        grab a screenshot from the device
  python tools/cyd.py COM3 cmd "s"             send a console command and print the reply
  python tools/cyd.py COM3 cmd "t 160 120" shot out.png   chain steps

Needs pyserial and Pillow.
"""
import sys
import time

import serial
from PIL import Image


def read_reply(ser, wait=1.5):
    end = time.time() + wait
    out = b""
    while time.time() < end:
        chunk = ser.read(4096)
        if chunk:
            out += chunk
            end = time.time() + 0.4
    return out.decode("utf-8", "replace")


def shot(ser, path):
    ser.reset_input_buffer()
    ser.write(b"p\n")
    buf = b""
    t0 = time.time()
    while b"SHOT " not in buf and time.time() - t0 < 5:
        buf += ser.read(256)
    i = buf.find(b"SHOT ")
    if i < 0:
        raise SystemExit("no screenshot header received")
    buf = buf[i:]
    while b"\n" not in buf:
        buf += ser.read(64)
    header, rest = buf.split(b"\n", 1)
    w, h = (int(v) for v in header.split()[1:3])
    need = w * h * 2
    data = rest
    t0 = time.time()
    while len(data) < need and time.time() - t0 < 15:
        data += ser.read(need - len(data))
    if len(data) < need:
        raise SystemExit(f"short screenshot: {len(data)}/{need} bytes")
    img = Image.new("RGB", (w, h))
    px = img.load()
    for y in range(h):
        for x in range(w):
            o = (y * w + x) * 2
            v = (data[o] << 8) | data[o + 1]
            px[x, y] = (((v >> 11) & 31) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31)
    img = img.resize((w * 2, h * 2), Image.NEAREST)
    img.save(path)
    read_reply(ser, 0.5)
    print("saved", path)


def main():
    port = sys.argv[1]
    ser = serial.Serial()
    ser.port, ser.baudrate, ser.timeout = port, 921600, 0.2
    ser.dtr = False  # don't reset the board when opening the port
    ser.rts = False
    ser.open()
    args = sys.argv[2:]
    i = 0
    while i < len(args):
        if args[i] == "shot":
            shot(ser, args[i + 1]); i += 2
        elif args[i] == "cmd":
            ser.write(args[i + 1].encode() + b"\n")
            print(read_reply(ser, 3.0 if args[i + 1].startswith("f") else 1.0), end="")
            i += 2
        elif args[i] == "wait":
            time.sleep(float(args[i + 1])); i += 2
        else:
            raise SystemExit("unknown step " + args[i])


if __name__ == "__main__":
    main()
