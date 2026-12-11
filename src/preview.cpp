#include "host.h"
#include "stage_catalog.h"
#include "i18n.h"
#include "ui_theme.h"
#include "utf8_util.h"
#include <imgui.h>
#include <shellapi.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {
class OffscreenSwapChain final : public IDXGISwapChain {
public:
    OffscreenSwapChain(ID3D11Device* device,HWND window,UINT width,UINT height):device_(device),window_(window) { Resize(width,height); }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid,void** object) override {
        if(!object) return E_POINTER;
        if(riid==__uuidof(IUnknown) || riid==__uuidof(IDXGIObject) || riid==__uuidof(IDXGIDeviceSubObject) || riid==__uuidof(IDXGISwapChain)) {
            *object=this; AddRef(); return S_OK;
        }
        *object=nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override { const ULONG left=--refs_; if(!left) delete this; return left; }
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID,UINT,const void*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID,const IUnknown*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID,UINT*,void*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetParent(REFIID,void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetDevice(REFIID riid,void** object) override { return device_->QueryInterface(riid,object); }
    HRESULT STDMETHODCALLTYPE Present(UINT,UINT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetBuffer(UINT index,REFIID riid,void** surface) override {
        return index?DXGI_ERROR_INVALID_CALL:buffer_->QueryInterface(riid,surface);
    }
    HRESULT STDMETHODCALLTYPE SetFullscreenState(BOOL,IDXGIOutput*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetFullscreenState(BOOL* fs,IDXGIOutput** target) override {
        if(fs) *fs=FALSE;
        if(target) *target=nullptr;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDesc(DXGI_SWAP_CHAIN_DESC* desc) override {
        if(!desc) return E_POINTER;
        D3D11_TEXTURE2D_DESC td{};
        buffer_->GetDesc(&td);
        *desc={};
        desc->BufferDesc.Width=td.Width;
        desc->BufferDesc.Height=td.Height;
        desc->BufferDesc.Format=td.Format;
        desc->SampleDesc.Count=1;
        desc->BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc->BufferCount=1;
        desc->OutputWindow=window_;
        desc->Windowed=TRUE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ResizeBuffers(UINT,UINT width,UINT height,DXGI_FORMAT,UINT) override {
        D3D11_TEXTURE2D_DESC td{};
        buffer_->GetDesc(&td);
        return Resize(width?width:td.Width,height?height:td.Height);
    }
    HRESULT STDMETHODCALLTYPE ResizeTarget(const DXGI_MODE_DESC*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetContainingOutput(IDXGIOutput**) override { return DXGI_ERROR_UNSUPPORTED; }
    HRESULT STDMETHODCALLTYPE GetFrameStatistics(DXGI_FRAME_STATISTICS*) override { return DXGI_ERROR_UNSUPPORTED; }
    HRESULT STDMETHODCALLTYPE GetLastPresentCount(UINT* count) override { if(count) *count=0; return S_OK; }
private:
    HRESULT Resize(UINT width,UINT height) {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=width; desc.Height=height; desc.MipLevels=1; desc.ArraySize=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM; desc.SampleDesc.Count=1;
        desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        buffer_.Reset();
        return device_->CreateTexture2D(&desc,nullptr,&buffer_);
    }
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11Texture2D> buffer_;
    HWND window_;
    ULONG refs_=1;
};

bool Screenshot(IDXGISwapChain* chain,ID3D11Device* device,ID3D11DeviceContext* context,const std::filesystem::path& path) {
    ComPtr<ID3D11Texture2D> back,staging;
    if(FAILED(chain->GetBuffer(0,IID_PPV_ARGS(&back)))) return false;
    D3D11_TEXTURE2D_DESC desc{};
    back->GetDesc(&desc);
    desc.Usage=D3D11_USAGE_STAGING; desc.BindFlags=0; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ; desc.MiscFlags=0;
    if(FAILED(device->CreateTexture2D(&desc,nullptr,&staging))) return false;
    context->CopyResource(staging.Get(),back.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if(FAILED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped))) return false;

    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapFrameEncode> frame;
    HRESULT hr=CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory));
    if(SUCCEEDED(hr)) hr=factory->CreateStream(&stream);
    if(SUCCEEDED(hr)) hr=stream->InitializeFromFilename(path.c_str(),GENERIC_WRITE);
    if(SUCCEEDED(hr)) hr=factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder);
    if(SUCCEEDED(hr)) hr=encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache);
    if(SUCCEEDED(hr)) hr=encoder->CreateNewFrame(&frame,nullptr);
    if(SUCCEEDED(hr)) hr=frame->Initialize(nullptr);
    if(SUCCEEDED(hr)) hr=frame->SetSize(desc.Width,desc.Height);
    WICPixelFormatGUID format=GUID_WICPixelFormat32bppRGBA;
    if(SUCCEEDED(hr)) hr=frame->SetPixelFormat(&format);
    std::vector<BYTE> pixels;
    BYTE* data=static_cast<BYTE*>(mapped.pData);
    if(format==GUID_WICPixelFormat32bppBGRA) {
        pixels.resize(static_cast<size_t>(mapped.RowPitch)*desc.Height);
        std::memcpy(pixels.data(),data,pixels.size());
        for(UINT y=0;y<desc.Height;++y) {
            for(UINT x=0;x<desc.Width;++x) {
                std::swap(pixels[static_cast<size_t>(y)*mapped.RowPitch+x*4],pixels[static_cast<size_t>(y)*mapped.RowPitch+x*4+2]);
            }
        }
        data=pixels.data();
    }
    if(SUCCEEDED(hr)) hr=frame->WritePixels(desc.Height,mapped.RowPitch,mapped.RowPitch*desc.Height,data);
    if(SUCCEEDED(hr)) hr=frame->Commit();
    if(SUCCEEDED(hr)) hr=encoder->Commit();
    context->Unmap(staging.Get(),0);
    return SUCCEEDED(hr);
}


LRESULT CALLBACK PreviewWindow(HWND hwnd,UINT message,WPARAM w,LPARAM l) {
    if(message==WM_DESTROY) { PostQuitMessage(0); return 0; }
    if(message==WM_GETMINMAXINFO) {
        // 会话 0 桌面分辨率很小：允许窗口超出桌面，保证客户区就是请求的分辨率（否则截图被非等比拉伸）。
        auto* info=reinterpret_cast<MINMAXINFO*>(l);
        info->ptMaxTrackSize={16384,16384};
        info->ptMaxSize={16384,16384};
        return 0;
    }
    return diva::stageswap::App().Message(hwnd,message,w,l);
}

std::string ReadAll(const std::filesystem::path& p) {
    std::ifstream in(p,std::ios::binary);
    std::ostringstream b; b<<in.rdbuf();
    auto s=b.str();
    if(s.size()>=3 && static_cast<unsigned char>(s[0])==0xEF) s.erase(0,3);
    return s;
}

// 由真实 pv_field.txt（可多份）与舞台名表构建与运行时同构的目录，供离线截图。
std::shared_ptr<diva::stageswap::StageCatalog> BuildCatalog(const std::vector<std::filesystem::path>& fields,const std::filesystem::path& stageNames,const std::filesystem::path& reference,const std::filesystem::path& aliases) {
    using namespace diva::stageswap;
    auto cat=std::make_shared<StageCatalog>();
    std::map<std::string,int32_t> byName;
    {
        std::istringstream in(ReadAll(stageNames));
        std::string line; int32_t i=0;
        while(std::getline(in,line)) {
            while(!line.empty() && (line.back()=='\r' || line.back()==' ')) line.pop_back();
            CatalogStage st; st.index=i; st.name=line; cat->stages.push_back(st); byName[line]=i; ++i;
        }
    }
    std::map<int32_t,std::map<int,int32_t>> songFields;
    for(const auto& f:fields) {
        std::istringstream in(ReadAll(f));
        std::string line;
        while(std::getline(in,line)) {
            int pv=0,field=0; char name[128]{};
            if(sscanf_s(line.c_str(),"pv_%d.field.%d.stage=%127s",&pv,&field,name,static_cast<unsigned>(sizeof(name)))!=3) continue;
            const auto it=byName.find(name);
            songFields[pv][field]=it==byName.end()?-1:it->second;
        }
    }
    const auto ref=ParseSongReference(ReadAll(reference));
    for(const auto& [pv,map]:songFields) {
        CatalogSong s; s.pvId=pv;
        if(const auto r=ref.find(pv);r!=ref.end()) s.name=r->second.original;
        const int maxField=map.rbegin()->first;
        s.fieldStages.assign(static_cast<size_t>(maxField+1),-1);
        for(const auto& [f,st]:map) s.fieldStages[static_cast<size_t>(f)]=st;
        cat->songs.push_back(std::move(s));
    }
    FinalizeCatalog(*cat,ref,aliases.empty()?std::map<std::string,std::string>{}:ParseStageAliases(ReadAll(aliases)));
    cat->ready=true;
    cat->generation=1;
    return cat;
}
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int) {
    namespace ss=diva::stageswap;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    int argc=0;
    auto* argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    wchar_t exePath[32768]{};
    GetModuleFileNameW(nullptr,exePath,32768);
    std::filesystem::path home=std::filesystem::path(exePath).parent_path();
    std::filesystem::path output=std::filesystem::current_path()/"artifacts/preview.png";
    std::filesystem::path game,bridge,stageNames,reference,aliases;
    std::vector<std::filesystem::path> fieldFiles;
    bool smoke=false,confirm=false,focusGallery=false;
    int tab=0,width=1920,height=1080;
    int32_t pv=45;
    std::string language,theme,select,search,favorites,perSource,hot,studioMode,previewSlot;
    for(int i=1;i<argc;++i) {
        std::wstring arg=argv[i];
        auto next=[&]{ return std::wstring(argv[++i]); };
        if(arg==L"--smoke") smoke=true;
        else if(arg==L"--confirm") confirm=true;
        else if(arg==L"--focus") focusGallery=true;
        else if(i+1<argc) {
            if(arg==L"--home") home=next();
            else if(arg==L"--output") output=next();
            else if(arg==L"--language") language=diva::Utf8(next());
            else if(arg==L"--theme") theme=diva::Utf8(next());
            else if(arg==L"--game") game=next();
            else if(arg==L"--bridge") bridge=next();
            else if(arg==L"--pv-field") fieldFiles.push_back(next());
            else if(arg==L"--stage-names") stageNames=next();
            else if(arg==L"--reference") reference=next();
            else if(arg==L"--pv") pv=std::stoi(next());
            else if(arg==L"--tab") tab=std::stoi(next());
            else if(arg==L"--select") select=diva::Utf8(next());
            else if(arg==L"--search") search=diva::Utf8(next());
            else if(arg==L"--aliases") aliases=next();
            else if(arg==L"--favorites") favorites=diva::Utf8(next());   // 逗号分隔舞台名
            else if(arg==L"--per-source") perSource=diva::Utf8(next()); // 源舞台名：进入逐个映射模式
            else if(arg==L"--hot") hot=diva::Utf8(next());
            else if(arg==L"--slot") previewSlot=diva::Utf8(next());
            else if(arg==L"--studio") studioMode=diva::Utf8(next());      // running | finished | waiting：模拟摄影棚进度条              // 模拟 PV 播中：已预加载舞台，逗号分隔（第一个为原曲）
            else if(arg==L"--size") { const auto s=next(); swscanf_s(s.c_str(),L"%dx%d",&width,&height); }
        }
    }
    if(argv) LocalFree(argv);

    diva::InitLocale(home,language);
    if(const auto parsedTheme=diva::ParseUiTheme(theme)) diva::SetUiTheme(*parsedTheme);
    const auto catalog=BuildCatalog(fieldFiles,stageNames,reference,aliases);

    WNDCLASSW wc{};
    wc.lpfnWndProc=PreviewWindow;
    wc.hInstance=instance;
    wc.lpszClassName=L"DivaStageSwapPreview";
    RegisterClassW(&wc);
    const DWORD style=smoke?WS_OVERLAPPEDWINDOW:(WS_OVERLAPPEDWINDOW|WS_VISIBLE);
    RECT frame{0,0,width,height};
    AdjustWindowRect(&frame,WS_OVERLAPPEDWINDOW,FALSE);
    HWND window=CreateWindowW(wc.lpszClassName,L"DivaStageSwap Preview",style,0,0,frame.right-frame.left,frame.bottom-frame.top,nullptr,nullptr,instance,nullptr);
    SetWindowPos(window,nullptr,0,0,frame.right-frame.left,frame.bottom-frame.top,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOMOVE);

    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGISwapChain> chain;
    if(smoke) {
        if(FAILED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context))) return 1;
        chain=new OffscreenSwapChain(device.Get(),window,static_cast<UINT>(width),static_cast<UINT>(height));
        chain->Release();
    } else {
        DXGI_SWAP_CHAIN_DESC desc{};
        desc.BufferCount=1;
        desc.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.OutputWindow=window;
        desc.SampleDesc.Count=1;
        desc.Windowed=TRUE;
        if(FAILED(D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&desc,&chain,&device,nullptr,&context))) return 1;
    }

    auto& host=ss::App();
    host.preview=true;
    host.diagnostic=[](const std::string& s){ OutputDebugStringW(diva::Wide(s+"\n").c_str()); };
    host.Init(home,game.empty()?home:game);
    host.view.home=home;
    host.view.game=game.empty()?home:game;
    // 预览不写真实设置文件：保存只改内存；预置独立舞台槽位样本。
    {
        ss::StageSlotData g1; g1.name="夜场"; g1.stage="STGD2NS050"; g1.scope=ss::SwapScope::All;
        host.view.settings.globalSlots.push_back(g1);
        ss::SongSlotConfig c45; c45.active={ss::StageSlotKind::Song,0};
        ss::StageSlotData s45; s45.stage="STGNS001"; s45.scope=ss::SwapScope::All;
        c45.slots.push_back(s45);
        host.view.settings.songSlots[45]=c45;
        ss::SongSlotConfig c1; c1.active={ss::StageSlotKind::Song,0};
        ss::StageSlotData s1; s1.stage="STGD2NS050"; s1.scope=ss::SwapScope::Main;
        c1.slots.push_back(s1);
        host.view.settings.songSlots[1]=c1;
        ss::SongSlotConfig cDemo; cDemo.active={ss::StageSlotKind::Song,0};
        ss::StageSlotData sDemoA; sDemoA.name="星夜"; sDemoA.stage="STGPV006S02"; sDemoA.scope=ss::SwapScope::All;
        ss::StageSlotData sDemoB; sDemoB.stage="STGNS001"; sDemoB.scope=ss::SwapScope::All;
        cDemo.slots.push_back(sDemoA);
        cDemo.slots.push_back(sDemoB);
        if(previewSlot=="orig") cDemo.active={ss::StageSlotKind::Orig,0};
        else if(previewSlot=="2") cDemo.active={ss::StageSlotKind::Song,1};
        else if(previewSlot=="g1") cDemo.active={ss::StageSlotKind::Global,0};
        host.view.settings.songSlots[pv]=cDemo;
    }
    std::atomic<int> loading{0};
    host.view.saveSettings=[](const ss::SwapSettings&){ return true; };
    for(size_t a=0;a<favorites.size();) {
        const size_t b=favorites.find(',',a);
        const auto name=favorites.substr(a,b==std::string::npos?std::string::npos:b-a);
        if(!name.empty()) ss::ToggleFavorite(host.view.settings,name);
        if(b==std::string::npos) break;
        a=b+1;
    }
    // --hot：模拟 PV 播放中的热切状态（只读快照；请求只记录到日志）。
    ss::HotSwitchState hotState;
    if(!hot.empty()) {
        hotState.inPv=true; hotState.started=true; hotState.available=true; hotState.pvId=pv; hotState.hotStage=-1;
        bool first=true;
        for(size_t a=0;a<=hot.size();) {
            const size_t b=hot.find(',',a);
            const auto name=hot.substr(a,b==std::string::npos?std::string::npos:b-a);
            if(const auto* st=catalog->FindStageByName(name)) {
                ss::HotSwitchStage e; e.stage=st->index; e.ready=true; e.original=first; e.pool=!first;
                if(first) hotState.displayedStage=st->index;
                hotState.stages.push_back(e);
                first=false;
            }
            if(b==std::string::npos) break;
            a=b+1;
        }
        hotState.available=hotState.stages.size()>1;
    }
    host.view.readHotSwitch=[&hotState]{ return hotState; };
    ss::StudioState studio;
    studio.supported=true;
    if(studioMode=="running") { studio.running=true; studio.total=1010; studio.done=318; studio.failed=4; studio.batchIndex=41; studio.batchCount=127; studio.current="STGPV239S01"; studio.startTick=GetTickCount64()-14*60*1000; }
    else if(studioMode=="finished") { studio.finished=true; studio.total=1010; studio.done=996; studio.failed=14; }
    else if(studioMode=="waiting") studio.waitingStart=true;
    if(!studioMode.empty()) host.view.settings.thumbnailStudio=true;
    host.view.readStudio=[studio]{ return studio; };
    host.view.requestHotSwitch=[&hotState](int32_t stage){ hotState.hotStage=stage; if(stage>=0) hotState.displayedStage=stage; return true; };
    host.view.peekThumbnail=[&](const std::string& stage){ auto img=host.thumbnails.Peek(host.device,stage); if(img.loading) ++loading; return img; };
    host.view.thumbnailSource=[&](const std::string& stage){ return host.thumbnails.SourceOf(stage); };
    host.view.thumbnailCounts=[&]{ return std::pair<size_t,size_t>{host.thumbnails.PackCount(),host.thumbnails.CacheCount()}; };
    host.view.readCatalog=[catalog]{ return std::shared_ptr<const ss::StageCatalog>(catalog); };
    // --confirm：模拟选歌确认后的模式选择窗口（状态 8），面板应以旁观模式自动弹出。
    host.view.readSongSelect=[pv,confirm,hot]{ ss::SongSelectState s; s.inSongSelect=!confirm && hot.empty(); s.confirming=confirm; s.selectorState=confirm?8:6; s.pvId=pv; return s; };
    host.view.peekPreview=[&](int32_t id){ auto img=host.previewCache.Peek(host.device,id); if(img.loading) ++loading; return img; };
    host.view.readLastSwap=[pv]{ ss::LastSwap l; l.valid=true; l.pvId=pv; l.target="STGNS001"; l.replacedFields=20; l.totalFields=25; return l; };
    host.view.readStatus=[]{ ss::RuntimeStatus s; s.buildSupported=true; s.hooksInstalled=true; return s; };
    if(const auto parsedTheme=diva::ParseUiTheme(theme)) { diva::SetUiTheme(*parsedTheme); host.view.styleDirty=true; }
    host.view.open=(tab>=0 && !confirm) || !hot.empty();
    if(!perSource.empty()) if(const auto* st=catalog->FindStageByName(perSource)) host.view.PreviewPerSource(st->index);
    if(focusGallery) host.view.PreviewFocusGallery(true);
    host.view.PreviewTab(std::max(tab,0));
    if(!search.empty()) host.view.PreviewSearch(search);

    host.Attach(chain.Get(),device.Get(),context.Get());
    if(!bridge.empty()) {
        // 指定桥接 DLL 目录时用真实 CPK 解码选曲背景。
        host.previewCache.Shutdown();
        host.previewCache.Initialize(bridge,host.view.game,host.diagnostic);
    }
    MSG msg{};
    int frames=0;
    const auto start=GetTickCount64();
    bool selected=false;
    while(msg.message!=WM_QUIT) {
        if(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); continue; }
        if(!selected && frames==2) {
            selected=true;
            if(!select.empty()) if(const auto* st=catalog->FindStageByName(select)) host.view.PreviewSelect(st->index);
        }
        ComPtr<ID3D11Texture2D> back;
        ComPtr<ID3D11RenderTargetView> rtv;
        if(SUCCEEDED(chain->GetBuffer(0,IID_PPV_ARGS(&back))) && SUCCEEDED(device->CreateRenderTargetView(back.Get(),nullptr,&rtv))) {
            const float clear[4]{0.11f,0.16f,0.20f,1.0f};
            context->ClearRenderTargetView(rtv.Get(),clear);
        }
        loading=0;
        host.Frame(chain.Get());
        chain->Present(smoke?0:1,0);
        ++frames;
        if(smoke) {
            // 等预览图解码完成（最多 20 秒）再截图。
            const bool done=frames>=6 && (loading==0 || GetTickCount64()-start>20000);
            if(done) {
                std::error_code ec;
                std::filesystem::create_directories(output.parent_path(),ec);
                if(!Screenshot(chain.Get(),device.Get(),context.Get(),output)) return 1;
                break;
            }
            if(loading) Sleep(20);
        }
    }
    host.Shutdown();
    return 0;
}
