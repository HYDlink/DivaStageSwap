import pefile, hashlib
GAME = r"E:\SteamLibrary\steamapps\common\Hatsune Miku Project DIVA Mega Mix Plus\DivaMegaMix.exe"
pe = pefile.PE(GAME, fast_load=True)
print("TimeDateStamp", pe.FILE_HEADER.TimeDateStamp, "SizeOfImage", pe.OPTIONAL_HEADER.SizeOfImage)
for s in pe.sections:
    print(s.Name.rstrip(b"\0").decode(), hex(s.VirtualAddress), hex(s.Misc_VirtualSize), hex(s.PointerToRawData), hex(s.SizeOfRawData))
