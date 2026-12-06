# 在 DivaMegaMix.exe 全文件中查找字节串（只读），输出 RVA 与上下文
import sys, pefile, re
GAME = r"E:\SteamLibrary\steamapps\common\Hatsune Miku Project DIVA Mega Mix Plus\DivaMegaMix.exe"
pe = pefile.PE(GAME, fast_load=True)
data = open(GAME, 'rb').read()
for pat in sys.argv[1:]:
    b = pat.encode().decode('unicode_escape').encode('latin1')
    for m in list(re.finditer(re.escape(b), data))[:12]:
        o = m.start()
        try: rva = pe.get_rva_from_offset(o)
        except Exception: rva = None
        st = data.rfind(b'\0', 0, o) + 1
        print(pat, hex(rva) if rva else None, 'strstart', hex(pe.get_rva_from_offset(st)) if rva else None, data[st:st+48].split(b'\0')[0])
