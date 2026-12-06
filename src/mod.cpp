#include "catalog_runtime.h"
#include "host.h"
#include "i18n.h"
#include "native_hooks.h"
#include "utf8_util.h"
#include <Windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <cstdio>
#include <fstream>
#include <mutex>

namespace {
namespace ss=diva::stageswap;
std::filesystem::path g_home;

void Log(const std::string& text) {
    static std::mutex mutex;
    std::lock_guard lock(mutex);
    SYSTEMTIME time{};
    GetLocalTime(&time);
    char prefix[48]{};
    std::snprintf(prefix,sizeof(prefix),"%04d-%02d-%02d %02d:%02d:%02d.%03d ",
                  time.wYear,time.wMonth,time.wDay,time.wHour,time.wMinute,time.wSecond,time.wMilliseconds);
    std::ofstream out(g_home/"stage-swap-diagnostics.log",std::ios::app|std::ios::binary);
    out<<prefix<<text<<"\n";
}

// 游戏语言可读后让 language=auto 的界面跟随游戏语言（只做一次）。
void SyncGameLanguageOnce() {
    static bool synced=false;
    if(synced) return;
    const auto lang=ss::Catalog().GameLanguage();
    if(lang.empty()) return;
    synced=true;
    if(diva::ApplyGameLanguage(g_home,lang)) {
        for(const auto& line:diva::LocaleDiagnostics()) Log(line);
        ss::App().view.fontDirty=true;
    }
}
}

extern "C" {
__declspec(dllexport) void Init() {
    HMODULE self=nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&Init),&self);
    wchar_t path[32768]{};
    GetModuleFileNameW(self,path,32768);
    wchar_t executable[32768]{};
    GetModuleFileNameW(nullptr,executable,32768);
    g_home=std::filesystem::path(path).parent_path();
    const auto gameDir=std::filesystem::path(executable).parent_path();

    ss::InitRuntime(g_home,Log);
    diva::InitLocale(g_home);
    for(const auto& line:diva::LocaleDiagnostics()) Log(line);

    auto& host=ss::App();
    host.diagnostic=Log;
    host.Init(g_home,gameDir);
    auto& v=host.view;
    v.diagnostic=Log;
    v.readCatalog=[] { return ss::Catalog().Snapshot(); };
    v.readSongSelect=[] { return ss::Catalog().ReadSongSelect(); };
    v.peekPreview=[](int32_t pv) { auto& h=ss::App(); return h.previewCache.Peek(h.device,pv); };
    v.readLastSwap=[] { return ss::GetLastSwap(); };
    v.readStatus=[] { return ss::GetRuntimeStatus(); };
    v.saveSettings=[](const ss::SwapSettings& s) { return ss::SaveSettings(g_home/"settings.ini",s); };
    v.onFirstOpen=[] { SyncGameLanguageOnce(); };
    v.onOpen=[] {
        // 打开时重读 settings.ini，吸收手动编辑；保留当前歌曲。
        auto& view=ss::App().view;
        const int32_t pv=view.SourceSong();
        view.ReloadSettings();
        if(pv>0) view.SetSourceSong(pv);
        ss::Catalog().Request();
    };
}

__declspec(dllexport) void PostInit() {
    ss::InstallHooks();
    const auto status=ss::GetRuntimeStatus();
    ss::Catalog().Initialize(status.base,ss::App().view.game);
}

__declspec(dllexport) void D3DInit(IDXGISwapChain* chain,ID3D11Device* device,ID3D11DeviceContext* context) {
    ss::App().Attach(chain,device,context);
}

__declspec(dllexport) void OnFrame(IDXGISwapChain* chain) {
    auto& host=ss::App();
    auto& catalog=ss::Catalog();
    const auto sel=catalog.ReadSongSelect();
    {
        // 记录选曲状态机变化（只在变化时写一行），用于实机核对确认窗口对应的状态值。
        static int32_t lastState=-2,lastPv=-2;
        if(sel.selectorState!=lastState) {
            if(sel.selectorState>=0 || lastState>=0)
                Log("选曲状态 "+std::to_string(lastState)+" -> "+std::to_string(sel.selectorState)
                    +"，PV"+std::to_string(sel.pvId)+(sel.confirming?"（确认窗口）":""));
            lastState=sel.selectorState;
            lastPv=sel.pvId;
        }
        (void)lastPv;
    }
    if(sel.inSongSelect || sel.confirming) {
        // 进入选曲后就开始后台建目录，打开面板时通常已就绪。
        catalog.Request();
        SyncGameLanguageOnce();
    }
    catalog.Tick();
    ss::TickRuntime();
    host.PumpInputMessages();
    host.Frame(chain);
}

__declspec(dllexport) void OnResize(IDXGISwapChain* chain) {
    (void)chain;
}
}
