#!/usr/bin/env python3
"""Buat latar belakang UI 1920x1080 (format piksel framebuffer PS4) dari gambar artwork.
Kiri: artwork diburamkan + digelapkan (tempat menu). Kanan: artwork tajam 1080x1080.
Pemakaian: make_bg.py gambar.png keluaran.raw"""
import sys
from PIL import Image, ImageFilter, ImageEnhance

W, H = 1920, 1080
src, out = sys.argv[1], sys.argv[2]
img = Image.open(src).convert("RGB")

# latar: artwork cover-fit, buram, gelap, sedikit tint ungu
side = max(W / img.width, H / img.height)
big = img.resize((int(img.width * side) + 1, int(img.height * side) + 1), Image.LANCZOS)
left = (big.width - W) // 2
top = (big.height - H) // 2
base = big.crop((left, top, left + W, top + H)).filter(ImageFilter.GaussianBlur(26))
base = ImageEnhance.Brightness(base).enhance(0.38)
tint = Image.new("RGB", (W, H), (28, 6, 46))
base = Image.blend(base, tint, 0.38)

# artwork tajam persegi di kanan, tepi kirinya memudar halus ke panel
sq = img.resize((H, H), Image.LANCZOS)
X0 = W - H                      # 840
mask = Image.new("L", (H, H), 255)
ramp = 150
px = mask.load()
for x in range(ramp):
    v = int(255 * (x / ramp) ** 1.5)
    for y in range(H):
        px[x, y] = v
base.paste(sq, (X0, 0), mask)

# simpan sebagai kata 32-bit little-endian: 0x80RRGGBB  => byte B,G,R,0x80
raw = bytearray(W * H * 4)
data = base.tobytes()
j = 0
for i in range(0, len(data), 3):
    raw[j] = data[i + 2]; raw[j + 1] = data[i + 1]; raw[j + 2] = data[i]; raw[j + 3] = 0x80
    j += 4
open(out, "wb").write(raw)
print("ditulis", out, len(raw), "byte")
