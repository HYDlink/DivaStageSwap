# 按 RVA 区间从 DivaMegaMix.exe 读取原始字节（只读），输出为 <rva_hex>.bin
import sys, pefile, os
GAME = r"E:\SteamLibrary\steamapps\common\Hatsune Miku Project DIVA Mega Mix Plus\DivaMegaMix.exe"
pe = pefile.PE(GAME, fast_load=True)
outdir = sys.argv[1]; os.makedirs(outdir, exist_ok=True)
with open(GAME, 'rb') as f:
    for spec in sys.argv[2:]:
        rva, size = [int(x, 16) for x in spec.split(':')]
        o = pe.get_offset_from_rva(rva)
        f.seek(o); b = f.read(size)
        open(os.path.join(outdir, f"{rva:x}.bin"), 'wb').write(b)
        print(f"{rva:x} {len(b)}")
