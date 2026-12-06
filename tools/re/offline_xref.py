# 离线逆向辅助：读取 slice_image.py 切出的映像前段（+可选 dump_rva.py 取回的块），按 RVA 反汇编并建立 call / rip 引用索引。
# 用法：python -i offline_xref.py  然后  pdis(0x247D00, 0x200)、callers(0x5C0C90)、refs(0xC894E8)
# 环境变量：DSS_RE_HEAD（切片文件，默认 artifacts/re/DivaMegaMix.head.bin）、DSS_RE_CHUNKS（块目录）、DSS_RE_INDEX（索引缓存）
import os as _os0
_ROOT=_os0.path.abspath(_os0.path.join(_os0.path.dirname(__file__),'..','..'))
_HEAD=_os0.environ.get('DSS_RE_HEAD',_os0.path.join(_ROOT,'artifacts','re','DivaMegaMix.head.bin'))
_CHUNKS=_os0.environ.get('DSS_RE_CHUNKS',_os0.path.join(_ROOT,'artifacts','re','chunks'))
_INDEX=_os0.environ.get('DSS_RE_INDEX',_os0.path.join(_ROOT,'artifacts','re','xref_index.pkl'))
import capstone, struct, re, functools
BASE = 0x140000000
DATA = open(_HEAD,'rb').read()
SECS = [(0x1000, 0xb23a00, 0x600), (0xb25000, 0x273000, 0xb24000), (0xd98000, 0x85a00, 0xd96800)]
CODE = (0x1000, 0x1000 + 0xb23a00)
import glob as _glob, os as _os
CHUNKS = []
for _p in _glob.glob(_os0.path.join(_CHUNKS,'*.bin')):
    _b = open(_p,'rb').read(); CHUNKS.append((int(_os.path.basename(_p)[:-4],16), _b))
def _chunk(rva):
    for a, b in CHUNKS:
        if a <= rva < a + len(b): return b, rva - a
    return None, None
def off(rva):
    for va, sz, raw in SECS:
        if va <= rva < va + sz: return raw + rva - va
    return None
def read(rva, n):
    o = off(rva)
    if o is not None: return DATA[o:o+n]
    b, k = _chunk(rva)
    return b[k:k+n] if b is not None else None
def u32(rva): return struct.unpack('<I', read(rva,4))[0]
def u64(rva): return struct.unpack('<Q', read(rva,8))[0]
def cstr(rva, n=200):
    b = read(rva, n); return b.split(b'\0')[0].decode('latin1') if b else None
md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64); md.detail = False
def dis(rva, n=0x200, stop_ret=False, maxins=10000):
    out = []; buf = read(rva, n)
    if buf is None: print(f"!! {rva:x} 不在已加载范围"); return out
    for i in md.disasm(buf, rva):
        out.append(i)
        if stop_ret and i.mnemonic in ('ret','int3') : break
        if len(out) >= maxins: break
    return out
def fmt(i, ann=True):
    s = f"{i.address:08x}: {i.mnemonic:6s} {i.op_str}"
    if ann:
        m = re.search(r'\[rip ([+-]) 0x([0-9a-f]+)\]', i.op_str)
        if m:
            t = i.address + i.size + (int(m.group(2),16) if m.group(1)=='+' else -int(m.group(2),16))
            s += f"   ; ->{t:x}"
            c = cstr(t, 80)
            if c and len(c) >= 3 and all(32 <= ord(ch) < 127 for ch in c): s += f' "{c}"'
    return s
def pdis(rva, n=0x200, stop_ret=False):
    for i in dis(rva, n, stop_ret): print(fmt(i))
def find_bytes(pat, start=0, end=None):
    res = []; 
    for m in re.finditer(re.escape(pat), DATA):
        o = m.start()
        for va, sz, raw in SECS:
            if raw <= o < raw + sz: res.append(va + o - raw)
    return res
CODE_BYTES = DATA[0x600:0x600+0xb23a00]
def xrefs_rip(target):
    """查找 code 段内 rip 相对寻址(disp32)指向 target 的位置（粗扫：任意 4 字节 disp 满足 next_ip+disp==target，再精确反汇编校验）"""
    res = []
    cb = CODE_BYTES
    # 扫描每个可能的 disp32 位置 p（rva = 0x1000+p），指令末尾在 p+4(+imm)
    for p in range(0, len(cb)-4):
        d = struct.unpack_from('<i', cb, p)[0]
        rva = 0x1000 + p
        for tail in (4, 5, 8):  # disp 后可能跟 imm8/imm32
            if rva + tail + d == target:
                res.append((rva, tail))
    return res

import pickle, os, collections
IDX = _INDEX
_ripre = re.compile(r'\[rip ([+-]) 0x([0-9a-f]+)\]')
def build_index():
    calls = collections.defaultdict(list); refs = collections.defaultdict(list)
    o0 = off(CODE[0]); total = CODE[1]-CODE[0]
    pos = 0
    md2 = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    md2.skipdata = True
    for (addr, size, mn, ops) in md2.disasm_lite(DATA[o0:o0+total], CODE[0]):
        if mn in ('call','jmp') and ops.startswith('0x'):
            calls[int(ops,16)].append(addr)
        elif mn.startswith('j') and ops.startswith('0x'):
            pass
        m = _ripre.search(ops)
        if m:
            t = addr + size + (int(m.group(2),16) if m.group(1)=='+' else -int(m.group(2),16))
            refs[t].append(addr)
    pickle.dump((dict(calls), dict(refs)), open(IDX,'wb'))
if not os.path.exists(IDX): build_index()
CALLS, REFS = pickle.load(open(IDX,'rb'))
def callers(t): return CALLS.get(t, [])
def refs(t): return REFS.get(t, [])
def func_start(rva, maxback=0x4000):
    """粗略：向前找 int3/ret 对齐填充后的函数起点"""
    a = rva
    while a > rva - maxback:
        b = read(a-1,1)[0]
        if b == 0xCC and a % 16 == 0: return a
        a -= 1
    return None
