# 把 DivaMegaMix.exe 的前若干节（代码/只读数据）按文件偏移切片，便于离线分析。不改游戏文件。
import sys
GAME = r"E:\SteamLibrary\steamapps\common\Hatsune Miku Project DIVA Mega Mix Plus\DivaMegaMix.exe"
out = sys.argv[1]
with open(GAME, "rb") as f:
    data = f.read(0xe1c200)
with open(out, "wb") as g:
    g.write(data)
print("wrote", len(data))
