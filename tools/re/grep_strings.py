# 在任意二进制文件里按正则列出可打印字符串（只读）
import sys, re
data = open(sys.argv[1], 'rb').read()
pat = re.compile(sys.argv[2].encode())
seen = []
for m in re.finditer(rb'[\x20-\x7e]{4,}', data):
    s = m.group()
    if pat.search(s) and s not in seen:
        seen.append(s)
for s in seen[:int(sys.argv[3]) if len(sys.argv) > 3 else 60]:
    print(s.decode())
print('count', len(seen))
