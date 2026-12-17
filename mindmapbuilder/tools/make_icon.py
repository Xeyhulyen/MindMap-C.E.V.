"""生成应用图标 app.ico：圆角渐变底 + 节点图（与界面 logo 一致）"""
from PIL import Image, ImageDraw

S = 256
img = Image.new("RGBA", (S, S), (0, 0, 0, 0))

# 圆角矩形渐变
grad = Image.new("RGBA", (S, S), (0, 0, 0, 0))
d = ImageDraw.Draw(grad)
c0 = (96, 148, 255)
c1 = (130, 92, 255)
for y in range(S):
    for_x = y / (S - 1)
    r = int(c0[0] + (c1[0] - c0[0]) * for_x)
    g = int(c0[1] + (c1[1] - c0[1]) * for_x)
    b = int(c0[2] + (c1[2] - c0[2]) * for_x)
    d.line([(0, y), (S, y)], fill=(r, g, b, 255))

mask = Image.new("L", (S, S), 0)
md = ImageDraw.Draw(mask)
md.rounded_rectangle([8, 8, S - 8, S - 8], radius=58, fill=255)
img.paste(grad, (0, 0), mask)

dr = ImageDraw.Draw(img)
white = (255, 255, 255, 255)
# 节点图：左中 -> 上右 -> 下右
pts = [(72, 176), (150, 84), (186, 158)]
for a, b in ((0, 1), (1, 2)):
    dr.line([pts[a], pts[b]], fill=(255, 255, 255, 235), width=13)
for (x, y) in pts:
    dr.ellipse([x - 21, y - 21, x + 21, y + 21], fill=white)
# 中心节点颜色稍作强调
dr.ellipse([pts[1][0] - 21, pts[1][1] - 21, pts[1][0] + 21, pts[1][1] + 21], fill=white)

img.save("src/app-256.png")
img.save(
    "src/app.ico",
    sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)],
)
print("ok")
