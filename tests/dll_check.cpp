// 宿主检查: 确认 DLL 可在非游戏进程加载且导出 DML 所需入口（不调用 PostInit，不触碰任何游戏地址）。
#include <Windows.h>
#include <cstdio>

int wmain(int argc,wchar_t** argv) {
    if(argc<2) { std::printf("用法: DllCheck <dll>\n"); return 2; }
    HMODULE m=LoadLibraryW(argv[1]);
    if(!m) { std::printf("加载失败: %lu\n",GetLastError()); return 1; }
    const char* names[]={"Init","PostInit","D3DInit","OnFrame","OnResize"};
    int failed=0;
    for(const char* n:names) {
        if(!GetProcAddress(m,n)) { std::printf("缺少导出: %s\n",n); ++failed; }
    }
    FreeLibrary(m);
    if(failed) return 1;
    std::printf("导出检查通过\n");
    return 0;
}
