#include "catalog_runtime.h"
#include "host.h"
#include "i18n.h"
#include "native_hooks.h"
#include "native_layout.h"
#include "stage_policy.h"
#include "ui_color_output.h"
#include "utf8_util.h"
#include <Windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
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
    out.flush();
}

void WriteCrashLineRaw(const char* text) {
    const auto logPath=(g_home/"stage-swap-diagnostics.log").wstring();
    HANDLE h=CreateFileW(logPath.c_str(),FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h==INVALID_HANDLE_VALUE) return;
    DWORD written=0;
    WriteFile(h,text,static_cast<DWORD>(std::strlen(text)),&written,nullptr);
    FlushFileBuffers(h);
    CloseHandle(h);
}

void FormatAddrWithMod(uintptr_t addr,char* out,size_t outSize) {
    HMODULE mod=nullptr;
    if(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          reinterpret_cast<LPCWSTR>(addr),&mod) && mod) {
        char path[MAX_PATH]{};
        if(GetModuleFileNameA(mod,path,MAX_PATH)) {
            const char* base=std::strrchr(path,'\\');
            std::snprintf(out,outSize,"%s+0x%llX",base?base+1:path,static_cast<unsigned long long>(addr-reinterpret_cast<uintptr_t>(mod)));
            return;
        }
    }
    std::snprintf(out,outSize,"0x%llX",static_cast<unsigned long long>(addr));
}

LONG WINAPI CrashVehHandler(EXCEPTION_POINTERS* ep) {
    if(!ep || !ep->ExceptionRecord) return EXCEPTION_CONTINUE_SEARCH;
    const DWORD code=ep->ExceptionRecord->ExceptionCode;
    if(code!=EXCEPTION_ACCESS_VIOLATION && code!=EXCEPTION_ILLEGAL_INSTRUCTION && code!=EXCEPTION_INT_DIVIDE_BY_ZERO
       && code!=EXCEPTION_STACK_OVERFLOW && code!=0xC0000409u) return EXCEPTION_CONTINUE_SEARCH;
    static std::atomic<int> loggedCount{0};
    if(loggedCount.fetch_add(1)>=4) return EXCEPTION_CONTINUE_SEARCH;
    const auto* rec=ep->ExceptionRecord;
    const uintptr_t addr=reinterpret_cast<uintptr_t>(rec->ExceptionAddress);
    char modBuf[128]{};
    FormatAddrWithMod(addr,modBuf,sizeof(modBuf));
    char buf[1536]{};
    int n=std::snprintf(buf,sizeof(buf),"[VEH] 致命异常 code=0x%08lX addr=%s",static_cast<unsigned long>(code),modBuf);
    if(code==EXCEPTION_ACCESS_VIOLATION && rec->NumberParameters>=2) {
        n+=std::snprintf(buf+n,sizeof(buf)-n," (%s 0x%llX)",rec->ExceptionInformation[0]?"写":"读",
                         static_cast<unsigned long long>(rec->ExceptionInformation[1]));
    }
    void* frames[8]{};
    const USHORT captured=RtlCaptureStackBackTrace(0,8,frames,nullptr);
    n+=std::snprintf(buf+n,sizeof(buf)-n," stack=[");
    for(USHORT i=0;i<captured && n+48<static_cast<int>(sizeof(buf));++i) {
        char fbuf[96]{};
        FormatAddrWithMod(reinterpret_cast<uintptr_t>(frames[i]),fbuf,sizeof(fbuf));
        n+=std::snprintf(buf+n,sizeof(buf)-n,"%s%s",i?", ":"",fbuf);
    }
    std::snprintf(buf+n,sizeof(buf)-n,"]\n");
    WriteCrashLineRaw(buf);
    return EXCEPTION_CONTINUE_SEARCH;
}

// ---- 舞台缩略图（二期 M4）：仅摄影棚批量渲染采集（已移除带角色的游玩自动补抓） ----
// 返回本帧要采集的舞台名（空表示不采集）。
std::string DecideThumbnailCapture() {
    const auto studio=ss::GetStudioState();
    return (studio.running && studio.readyForCapture)?studio.current:std::string();
}

void TickThumbnails(IDXGISwapChain* chain) {
    auto& host=ss::App();
    if(!host.device || !host.deviceContext) return;
    const auto want=DecideThumbnailCapture();
    if(want.empty() && !host.thumbnails.Busy()) return;
    bool hdr10=false,scrgb=false;
    ID3D11Texture2D* back=nullptr;
    if(SUCCEEDED(chain->GetBuffer(0,IID_PPV_ARGS(&back))) && back) {
        D3D11_TEXTURE2D_DESC desc{};
        back->GetDesc(&desc);
        back->Release();
        const auto output=diva::ResolveUiColorOutput(host.view.uiOutputMode,desc.Format,diva::HasKnownDivaLuma());
        hdr10=output==diva::UiColorOutput::Hdr10;
        scrgb=output==diva::UiColorOutput::ScRgb;
    }
    const auto studio=ss::GetStudioState();
    host.thumbnails.TickCapture(chain,host.device,host.deviceContext,want,hdr10,scrgb,studio.running);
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
    AddVectoredExceptionHandler(1,CrashVehHandler);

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
    v.readCloudPath=[] { return ss::ResolveCloudSavePath(); };
    v.peekPreview=[](int32_t pv) { auto& h=ss::App(); return h.previewCache.Peek(h.device,pv); };
    v.readLastSwap=[] { return ss::GetLastSwap(); };
    v.readStatus=[] { return ss::GetRuntimeStatus(); };
    v.loadSettings=[] { return ss::LoadCurrentSettings(); };
    v.saveSettings=[](const ss::SwapSettings& s) { return ss::SaveCurrentSettings(s); };
    v.onFirstOpen=[] { SyncGameLanguageOnce(); };
    v.peekThumbnail=[](const std::string& stage) { auto& h=ss::App(); return h.thumbnails.Peek(h.device,stage); };
    v.thumbnailSource=[](const std::string& stage) { return ss::App().thumbnails.SourceOf(stage); };
    v.thumbnailBlank=[](const std::string& stage) { return ss::App().thumbnails.IsBlank(stage); };
    v.thumbnailCounts=[] { auto& t=ss::App().thumbnails; return std::pair<size_t,size_t>{t.PackCount(),t.CacheCount()}; };
    v.readHotSwitch=[] { return ss::GetHotSwitchState(); };
    v.requestHotSwitch=[](int32_t stage) { return ss::RequestHotSwitch(stage); };
    // 摄影棚批量渲染：开始时一次性取全部尚无缩略图的舞台（按舞台下标顺序，跳过 2D 背景与测试舞台）。
    ss::SetStudioCallbacks([] {
        std::vector<std::string> out;
        const auto cat=ss::Catalog().Snapshot();
        if(!cat || !cat->ready) { Log("摄影棚：舞台目录尚未就绪（先在选曲界面停留片刻再进 PV）。"); return out; }
        for(const auto& st:cat->stages) {
            if(st.kind==ss::StageKind::Back2d || st.kind==ss::StageKind::Test) continue;
            // 跳过无任何歌曲使用的废弃/占位舞台（如 STGNS027/028 缺少 .farc 资产，强行加载会直接触发游戏秒退）。
            if(st.usedBy.empty()) continue;
            if(ss::App().thumbnails.Has(st.name)) continue;
            out.push_back(st.name);
        }
        return out;
    },[](const std::string& stage) {
        auto& t=ss::App().thumbnails;
        if(t.Has(stage)) return ss::StudioCapture::Done;
        if(t.Attempted(stage) && !t.Busy()) return ss::StudioCapture::Failed;
        return ss::StudioCapture::Pending;
    });
    v.readStudio=[] { return ss::GetStudioState(); };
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
    ss::Catalog().Initialize(status.base,ss::App().view.game,g_home);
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
    // 缩略图采集在本 Mod 绘制界面之前进行（后缓冲里还没有本面板）。
    TickThumbnails(chain);
    host.PumpInputMessages();
    host.Frame(chain);
}

__declspec(dllexport) void OnResize(IDXGISwapChain* chain) {
    (void)chain;
}

// 供同进程 Mod（如 DivaExtraModuleSets）弱耦合查询某曲+某槽位当前绑定的舞台显示名。
// slotKind: 0=全曲设定(A-Z), 1=曲目单独设定(1-10)；slotIndex: 0-based。
// 返回 1 表示有替换舞台并写入 outBuf（UTF-8），0 表示无替换。
__declspec(dllexport) int StageSwapQuerySlotStage(
    int pvId,int slotKind,int slotIndex,
    char* outBuf,int bufSize,int* outIsSlotSpecific) {
    if(!outBuf || bufSize<=1) return 0;
    outBuf[0]='\0';
    if(outIsSlotSpecific) *outIsSlotSpecific=0;
    (void)slotKind; (void)slotIndex;
    const ss::SwapSettings settings=ss::LoadCurrentSettings();
    const ss::ResolvedTarget target=ss::ResolveTarget(settings,pvId);
    if(target.stage.empty()) return 0;
    if(outIsSlotSpecific) *outIsSlotSpecific=target.fromSlot?1:0;

    std::string display=target.stage;
    if(const auto cat=ss::Catalog().Snapshot();cat && cat->ready) {
        if(const auto* st=cat->FindStageByName(target.stage)) {
            // 与面板主标题一致：别名 > 本主 / 第一首实际使用者歌名。
            const int32_t pv=st->titlePv>0?st->titlePv:st->ownerPv;
            if(!st->alias.empty()) display=st->alias;
            else if(pv>0) {
                if(const auto* song=cat->FindSong(pv)) {
                    const std::string title=(diva::PrefersEnglishTitles() && !song->english.empty())
                        ?song->english:(!song->name.empty()?song->name:("PV"+std::to_string(pv)));
                    display=st->sceneNumber>0?(title+" · "+std::to_string(st->sceneNumber)):title;
                }
            }
            if(st->alias.empty() && !st->variant.empty()) display+=" ("+st->variant+")";
        }
    }
    const size_t n=std::min(display.size(),static_cast<size_t>(bufSize-1));
    std::memcpy(outBuf,display.data(),n);
    outBuf[n]='\0';
    return 1;
}

// 供同进程 Mod（如 DivaExtraModuleSets）查询舞台切换面板是否处于打开状态，用于自动隐藏冲突的 HUD 角标。
__declspec(dllexport) int StageSwapIsPanelOpen() {
    return ss::App().view.open?1:0;
}
}
