#include "stage_thumbnail.h"
#include "utf8_util.h"
#include <webp/decode.h>
#include <webp/encode.h>
#include <Windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cctype>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <deque>
#include <fstream>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_map>
#include <vector>

namespace diva::stageswap {
namespace {
using Microsoft::WRL::ComPtr;

constexpr size_t kMaxCachedTextures=32;
constexpr int kMapRetryFrames=30;

std::string Upper(std::string_view s) {
    std::string out(s);
    for(char& c:out) c=static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return out;
}

std::wstring LowerExt(const fs::path& p) {
    auto ext=p.extension().wstring();
    for(auto& c:ext) c=static_cast<wchar_t>(std::towlower(c));
    return ext;
}

// 接受 <舞台名>.webp / .jpg / .jpeg，返回大写舞台名。
std::string StageOfFile(const fs::path& p) {
    std::error_code ec;
    if(!fs::is_regular_file(p,ec)) return {};
    const auto ext=LowerExt(p);
    if(ext!=L".webp" && ext!=L".jpg" && ext!=L".jpeg") return {};
    return Upper(diva::Utf8(p.stem().wstring()));
}

struct DecodedTexture {
    bool ready=false;
    bool failed=false;
    int width=0,height=0;
    std::vector<uint8_t> rgba;
    ComPtr<ID3D11ShaderResourceView> srv;
    uint64_t lastUse=0;
};

struct EncodeJob {
    std::string stage;
    std::vector<uint8_t> pixels;
    int width=0,height=0,rowPitch=0;
    CapturePixelFormat format=CapturePixelFormat::Rgba8;
    bool fullFrame=false;
};

bool DecodeWebp(const fs::path& path,DecodedTexture& out) {
    std::ifstream in(path,std::ios::binary|std::ios::ate);
    if(!in) return false;
    const auto sz=in.tellg();
    if(sz<=0 || sz>32*1024*1024) return false;
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    in.seekg(0);
    if(!in.read(reinterpret_cast<char*>(buf.data()),sz)) return false;
    int w=0,h=0;
    uint8_t* rgba=WebPDecodeRGBA(buf.data(),buf.size(),&w,&h);
    if(!rgba || w<=0 || h<=0 || w>4096 || h>4096) { if(rgba) WebPFree(rgba); return false; }
    out.rgba.assign(rgba,rgba+static_cast<size_t>(w)*h*4);
    WebPFree(rgba);
    out.width=w;
    out.height=h;
    return true;
}

bool DecodeJpeg(IWICImagingFactory* factory,const fs::path& path,DecodedTexture& out) {
    if(!factory) return false;
    ComPtr<IWICBitmapDecoder> decoder;
    if(FAILED(factory->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,&decoder))) return false;
    ComPtr<IWICBitmapFrameDecode> frame;
    if(FAILED(decoder->GetFrame(0,&frame))) return false;
    UINT w=0,h=0;
    if(FAILED(frame->GetSize(&w,&h)) || w==0 || h==0 || w>4096 || h>4096) return false;
    ComPtr<IWICFormatConverter> conv;
    if(FAILED(factory->CreateFormatConverter(&conv))) return false;
    if(FAILED(conv->Initialize(frame.Get(),GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,nullptr,0.0,WICBitmapPaletteTypeCustom))) return false;
    out.rgba.resize(static_cast<size_t>(w)*h*4);
    if(FAILED(conv->CopyPixels(nullptr,w*4,static_cast<UINT>(out.rgba.size()),out.rgba.data()))) return false;
    out.width=static_cast<int>(w);
    out.height=static_cast<int>(h);
    return true;
}

bool EncodeWebp(const fs::path& path,const std::vector<uint8_t>& rgba,int w,int h) {
    uint8_t* encoded=nullptr;
    const size_t size=WebPEncodeRGBA(rgba.data(),w,h,w*4,kThumbWebpQuality,&encoded);
    if(!encoded || size==0) { if(encoded) WebPFree(encoded); return false; }
    std::ofstream out(path,std::ios::binary|std::ios::trunc);
    const bool ok=out && out.write(reinterpret_cast<const char*>(encoded),static_cast<std::streamsize>(size)).good();
    WebPFree(encoded);
    return ok;
}

bool FormatOf(DXGI_FORMAT f,bool hdr10,bool scrgb,CapturePixelFormat& out) {
    switch(f) {
    case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: out=CapturePixelFormat::Rgba8; return true;
    case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: case DXGI_FORMAT_B8G8R8X8_UNORM:
        out=CapturePixelFormat::Bgra8; return true;
    case DXGI_FORMAT_R10G10B10A2_UNORM: out=hdr10?CapturePixelFormat::Rgb10A2Pq:CapturePixelFormat::Rgb10A2; return true;
    case DXGI_FORMAT_R16G16B16A16_FLOAT: (void)scrgb; out=CapturePixelFormat::Rgba16F; return true;
    default: return false;
    }
}
}

struct StageThumbnails::Impl {
    fs::path packDir,cacheDir;
    std::function<void(const std::string&)> log;

    mutable std::mutex mutex;
    std::condition_variable cv;
    bool stop=false;
    std::thread worker;
    std::unordered_map<std::string,fs::path> pack,cache; // 大写舞台名 → 实际文件（优先 .webp，兼容 .jpg）
    std::set<std::string> blankStages; // 纯黑/空场 WebP（体积 < 600 字节）
    std::deque<std::string> decodeQueue;
    std::deque<EncodeJob> encodeQueue;
    std::unordered_map<std::string,DecodedTexture> textures;
    std::set<std::string> attempted;
    uint64_t useCounter=0;
    bool encoding=false;

    // 采集状态（只在游戏线程访问）。
    ComPtr<ID3D11Texture2D> staging;
    std::string pendingStage;
    CapturePixelFormat pendingFormat=CapturePixelFormat::Rgba8;
    bool pendingFullFrame=false;
    int pendingFrames=0;

    void Log(const std::string& t) { if(log) log(t); }

    void Scan() {
        std::error_code ec;
        blankStages.clear();
        for(auto* dir:{&packDir,&cacheDir}) {
            auto& map=dir==&packDir?pack:cache;
            if(!fs::exists(*dir,ec)) continue;
            for(const auto& e:fs::directory_iterator(*dir,ec)) {
                const auto name=StageOfFile(e.path());
                if(name.empty()) continue;
                const bool isWebp=LowerExt(e.path())==L".webp";
                auto it=map.find(name);
                if(it==map.end() || (isWebp && LowerExt(it->second)!=L".webp")) map[name]=e.path();
            }
        }
        auto checkBlank=[&](const std::string& name,const fs::path& p) {
            if(LowerExt(p)!=L".webp") return;
            std::error_code fec;
            const auto sz=fs::file_size(p,fec);
            if(!fec && sz>0 && sz<600) blankStages.insert(name);
            else blankStages.erase(name);
        };
        for(const auto& [name,p]:cache) checkBlank(name,p);
        for(const auto& [name,p]:pack) checkBlank(name,p);
    }

    fs::path PathOf(const std::string& stage) const {
        if(auto it=pack.find(stage);it!=pack.end()) return it->second;
        if(auto it=cache.find(stage);it!=cache.end()) return it->second;
        return {};
    }

    void WorkerLoop() {
        const HRESULT co=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        ComPtr<IWICImagingFactory> factory;
        CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory));
        while(true) {
            std::string decode;
            EncodeJob job;
            bool haveJob=false;
            {
                std::unique_lock lock(mutex);
                cv.wait(lock,[&]{ return stop || !decodeQueue.empty() || !encodeQueue.empty(); });
                if(stop) break;
                if(!encodeQueue.empty()) {
                    job=std::move(encodeQueue.front());
                    encodeQueue.pop_front();
                    haveJob=true;
                } else {
                    decode=decodeQueue.front();
                    decodeQueue.pop_front();
                }
            }
            if(haveJob) { RunEncode(job); continue; }
            DecodedTexture decoded;
            fs::path path;
            { std::lock_guard lock(mutex); path=PathOf(decode); }
            const bool ok=!path.empty() && (LowerExt(path)==L".webp"?DecodeWebp(path,decoded):DecodeJpeg(factory.Get(),path,decoded));
            if(!ok) decoded.failed=true;
            else decoded.ready=true;
            std::lock_guard lock(mutex);
            if(auto it=textures.find(decode);it!=textures.end()) {
                decoded.lastUse=it->second.lastUse;
                it->second=std::move(decoded);
            }
        }
        if(SUCCEEDED(co)) CoUninitialize();
    }

    void RunEncode(EncodeJob& job) {
        bool ok=false;
        std::string why;
        fs::path target;
        const auto file=ThumbnailFileName(job.stage);
        if(file.empty()) why="舞台名不能用作文件名";
        else {
            const auto rgba=ConvertToRgba8(job.pixels.data(),job.rowPitch,job.width,job.height,job.format);
            job.pixels.clear();
            job.pixels.shrink_to_fit();
            const CaptureRect crop=job.fullFrame?ThumbnailFullRect(job.width,job.height):ThumbnailCropRect(job.width,job.height);
            const auto thumb=ResizeBox(rgba,job.width,job.height,crop,kThumbWidth,kThumbHeight);
            std::error_code ec;
            fs::create_directories(cacheDir,ec);
            target=cacheDir/diva::Wide(file);
            auto temp=target;
            temp+=L".tmp";
            if(thumb.empty()) why="缩放失败";
            else if(!EncodeWebp(temp,thumb,kThumbWidth,kThumbHeight)) { why="WebP 编码失败"; fs::remove(temp,ec); }
            else if(!MoveFileExW(temp.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) { why="写入失败"; fs::remove(temp,ec); }
            else {
                ok=true;
                const auto size=fs::file_size(target,ec);
                Log("已生成舞台缩略图 "+job.stage+"（"+std::to_string(job.width)+"x"+std::to_string(job.height)+" -> "
                    +std::to_string(kThumbWidth)+"x"+std::to_string(kThumbHeight)+"，"+std::to_string(ec?0:size/1024)+" KB）："+diva::Utf8(target.wstring()));
            }
        }
        if(!ok) Log("舞台缩略图 "+job.stage+" 生成失败："+why);
        std::lock_guard lock(mutex);
        encoding=false;
        if(ok) {
            cache[job.stage]=target;
            std::error_code fec;
            const auto sz=fs::file_size(target,fec);
            if(!fec && sz>0 && sz<600) blankStages.insert(job.stage);
            else blankStages.erase(job.stage);
            textures.erase(job.stage); // 若之前缓存了“无图”结果，重新解码
        }
    }

    void EvictLocked() {
        while(textures.size()>kMaxCachedTextures) {
            auto oldest=textures.begin();
            for(auto it=textures.begin();it!=textures.end();++it) if(it->second.lastUse<oldest->second.lastUse) oldest=it;
            textures.erase(oldest);
        }
    }
};

StageThumbnails::StageThumbnails():impl_(std::make_unique<Impl>()) {}
StageThumbnails::~StageThumbnails() { Shutdown(); }

void StageThumbnails::Initialize(const fs::path& modHome,std::function<void(const std::string&)> log) {
    auto& d=*impl_;
    std::lock_guard lock(d.mutex);
    d.packDir=modHome/L"thumbnails";
    d.cacheDir=modHome/L"thumbnail_cache";
    d.log=std::move(log);
    d.pack.clear();
    d.cache.clear();
    d.Scan();
    d.Log("舞台缩略图：预置包 "+std::to_string(d.pack.size())+" 张，本地补抓 "+std::to_string(d.cache.size())+" 张。");
    if(!d.worker.joinable()) {
        d.stop=false;
        d.worker=std::thread([this]{ impl_->WorkerLoop(); });
    }
}

ThumbnailSource StageThumbnails::SourceOf(std::string_view stage) const {
    const auto& d=*impl_;
    const auto up=Upper(stage);
    std::lock_guard lock(d.mutex);
    if(d.pack.contains(up)) return ThumbnailSource::Pack;
    if(d.cache.contains(up)) return ThumbnailSource::Cache;
    return ThumbnailSource::None;
}

bool StageThumbnails::IsBlank(std::string_view stage) const {
    const auto& d=*impl_;
    const auto up=Upper(stage);
    std::lock_guard lock(d.mutex);
    return d.blankStages.contains(up);
}

size_t StageThumbnails::PackCount() const { std::lock_guard lock(impl_->mutex); return impl_->pack.size(); }
size_t StageThumbnails::CacheCount() const { std::lock_guard lock(impl_->mutex); return impl_->cache.size(); }

PreviewImage StageThumbnails::Peek(ID3D11Device* device,std::string_view stage) {
    PreviewImage view{};
    auto& d=*impl_;
    const auto up=Upper(stage);
    std::lock_guard lock(d.mutex);
    if(!d.pack.contains(up) && !d.cache.contains(up)) { view.unavailable=true; return view; }
    ++d.useCounter;
    auto it=d.textures.find(up);
    if(it==d.textures.end()) {
        DecodedTexture placeholder;
        placeholder.lastUse=d.useCounter;
        d.textures.emplace(up,std::move(placeholder));
        d.EvictLocked();
        d.decodeQueue.push_front(up);
        d.cv.notify_one();
        view.loading=true;
        return view;
    }
    auto& e=it->second;
    e.lastUse=d.useCounter;
    if(e.failed) { view.unavailable=true; return view; }
    if(!e.ready) { view.loading=true; return view; }
    if(!e.srv && device && !e.rgba.empty()) {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=static_cast<UINT>(e.width);
        desc.Height=static_cast<UINT>(e.height);
        desc.MipLevels=1;
        desc.ArraySize=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count=1;
        desc.Usage=D3D11_USAGE_IMMUTABLE;
        desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA init{};
        init.pSysMem=e.rgba.data();
        init.SysMemPitch=static_cast<UINT>(e.width*4);
        ComPtr<ID3D11Texture2D> tex;
        if(SUCCEEDED(device->CreateTexture2D(&desc,&init,&tex)) && tex) device->CreateShaderResourceView(tex.Get(),nullptr,&e.srv);
        e.rgba.clear();
        e.rgba.shrink_to_fit();
        if(!e.srv) { e.failed=true; view.unavailable=true; return view; }
    }
    if(!e.srv) { view.unavailable=true; return view; }
    view.srv=e.srv.Get();
    view.width=e.width;
    view.height=e.height;
    view.contentW=e.width;
    view.contentH=e.height;
    return view;
}

bool StageThumbnails::Busy() const {
    const auto& d=*impl_;
    std::lock_guard lock(d.mutex);
    return d.encoding || d.staging.Get()!=nullptr;
}

bool StageThumbnails::Attempted(std::string_view stage) const {
    const auto& d=*impl_;
    std::lock_guard lock(d.mutex);
    return d.attempted.contains(Upper(stage));
}

void StageThumbnails::TickCapture(IDXGISwapChain* chain,ID3D11Device* device,ID3D11DeviceContext* context,
                                  const std::string& stage,bool hdr10,bool scrgb,bool fullFrame) {
    auto& d=*impl_;
    if(!chain || !device || !context) return;
    // 1. 已复制：无阻塞尝试读回。
    if(d.staging.Get()) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        const HRESULT hr=context->Map(d.staging.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&mapped);
        if(hr==DXGI_ERROR_WAS_STILL_DRAWING && ++d.pendingFrames<kMapRetryFrames) return;
        D3D11_TEXTURE2D_DESC desc{};
        d.staging->GetDesc(&desc);
        if(SUCCEEDED(hr)) {
            EncodeJob job;
            job.stage=d.pendingStage;
            job.width=static_cast<int>(desc.Width);
            job.height=static_cast<int>(desc.Height);
            job.rowPitch=static_cast<int>(mapped.RowPitch);
            job.format=d.pendingFormat;
            job.fullFrame=d.pendingFullFrame;
            job.pixels.assign(static_cast<const uint8_t*>(mapped.pData),static_cast<const uint8_t*>(mapped.pData)+static_cast<size_t>(mapped.RowPitch)*desc.Height);
            context->Unmap(d.staging.Get(),0);
            std::lock_guard lock(d.mutex);
            d.encoding=true;
            d.encodeQueue.push_back(std::move(job));
            d.cv.notify_one();
        } else {
            d.Log("舞台缩略图 "+d.pendingStage+" 读回失败（hr=0x"+[&]{ char b[16]; std::snprintf(b,sizeof(b),"%08X",static_cast<unsigned>(hr)); return std::string(b); }()+"）。");
        }
        std::lock_guard lock(d.mutex);
        d.staging.Reset();
        d.pendingStage.clear();
        return;
    }
    if(stage.empty()) return;
    const auto up=Upper(stage);
    {
        std::lock_guard lock(d.mutex);
        if(d.encoding || d.attempted.contains(up) || d.pack.contains(up) || d.cache.contains(up)) return;
        d.attempted.insert(up);
    }
    // 2. 发起：把后缓冲复制到暂存纹理（多重采样先解析）。
    ComPtr<ID3D11Texture2D> back;
    if(FAILED(chain->GetBuffer(0,IID_PPV_ARGS(&back))) || !back) return;
    D3D11_TEXTURE2D_DESC desc{};
    back->GetDesc(&desc);
    CapturePixelFormat format{};
    if(!FormatOf(desc.Format,hdr10,scrgb,format)) {
        d.Log("舞台缩略图：后缓冲格式 "+std::to_string(desc.Format)+" 暂不支持，跳过 "+up+"。");
        return;
    }
    D3D11_TEXTURE2D_DESC sd=desc;
    sd.BindFlags=0;
    sd.MiscFlags=0;
    sd.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    sd.Usage=D3D11_USAGE_STAGING;
    sd.SampleDesc.Count=1;
    sd.SampleDesc.Quality=0;
    sd.MipLevels=1;
    sd.ArraySize=1;
    ComPtr<ID3D11Texture2D> staging;
    if(FAILED(device->CreateTexture2D(&sd,nullptr,&staging)) || !staging) return;
    if(desc.SampleDesc.Count>1) {
        D3D11_TEXTURE2D_DESC rd=sd;
        rd.Usage=D3D11_USAGE_DEFAULT;
        rd.CPUAccessFlags=0;
        ComPtr<ID3D11Texture2D> resolved;
        if(FAILED(device->CreateTexture2D(&rd,nullptr,&resolved)) || !resolved) return;
        context->ResolveSubresource(resolved.Get(),0,back.Get(),0,desc.Format);
        context->CopyResource(staging.Get(),resolved.Get());
    } else {
        context->CopyResource(staging.Get(),back.Get());
    }
    std::lock_guard lock(d.mutex);
    d.staging=std::move(staging);
    d.pendingStage=up;
    d.pendingFormat=format;
    d.pendingFullFrame=fullFrame;
    d.pendingFrames=0;
}

void StageThumbnails::ResetGpu() {
    auto& d=*impl_;
    std::lock_guard lock(d.mutex);
    d.textures.clear();
    d.staging.Reset();
}

void StageThumbnails::Shutdown() {
    if(!impl_) return;
    auto& d=*impl_;
    {
        std::lock_guard lock(d.mutex);
        d.stop=true;
        d.decodeQueue.clear();
        d.encodeQueue.clear();
    }
    d.cv.notify_all();
    if(d.worker.joinable()) d.worker.join();
    std::lock_guard lock(d.mutex);
    d.textures.clear();
    d.staging.Reset();
}

}
