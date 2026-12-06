#include "stage_preview.h"
#include "utf8_util.h"
#include <Windows.h>
#include <toml.hpp>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>
#include <vector>

namespace diva::stageswap {
namespace {
using Microsoft::WRL::ComPtr;

constexpr size_t kMaxCachedThumbnails=32;
constexpr int kMaxPreviewWidth=1100; // 超过则按 2 的倍数盒式缩小，控制显存
constexpr size_t kMaxFileBytes=64u*1024u*1024u;

std::string LowerAscii(std::string s) {
    for(char& c:s) c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string NormalizeSlash(std::string s) {
    std::replace(s.begin(),s.end(),'\\','/');
    while(!s.empty() && s.front()=='/') s.erase(s.begin());
    return s;
}

std::optional<std::string> ReadFileBounded(const fs::path& p,size_t limit=kMaxFileBytes) {
    std::error_code ec;
    const auto sz=fs::file_size(p,ec);
    if(ec || sz==0 || sz>limit) return std::nullopt;
    std::ifstream in(p,std::ios::binary);
    if(!in.is_open()) return std::nullopt;
    std::string data(static_cast<size_t>(sz),'\0');
    if(!in.read(data.data(),static_cast<std::streamsize>(data.size()))) return std::nullopt;
    return data;
}

std::pair<std::string,std::string> SpriteArchiveNames(const std::string& fileName) {
    std::string stem=LowerAscii(NormalizeSlash(fileName));
    if(const auto slash=stem.find_last_of('/'); slash!=std::string::npos) stem=stem.substr(slash+1);
    for(const char* ext:{".farc",".bin"}) {
        const size_t n=std::strlen(ext);
        if(stem.size()>n && stem.compare(stem.size()-n,n,ext)==0) {
            stem.resize(stem.size()-n);
            break;
        }
    }
    return {"rom/2d/"+stem+".farc", stem+".bin"};
}

struct Bounds { int x=0,y=0,w=0,h=0; };

Bounds ComputeOpaqueBounds(const std::vector<unsigned char>& rgba,int w,int h) {
    int minX=w,minY=h,maxX=-1,maxY=-1;
    for(int y=0;y<h;++y) {
        const unsigned char* row=rgba.data()+static_cast<size_t>(y)*static_cast<size_t>(w)*4;
        for(int x=0;x<w;++x) {
            if(row[x*4+3]>=12) {
                if(x<minX) minX=x;
                if(y<minY) minY=y;
                if(x>maxX) maxX=x;
                if(y>maxY) maxY=y;
            }
        }
    }
    if(maxX<minX || maxY<minY) return {0,0,w,h};
    return {minX,minY,maxX-minX+1,maxY-minY+1};
}

struct BridgeApi {
    using OpenFn=void*(__cdecl*)(const char*);
    using CountFn=int(__cdecl*)(void*);
    using GetNameFn=int(__cdecl*)(void*,int,char*,int);
    using ReadEntryFn=int(__cdecl*)(void*,const char*,const unsigned char**,size_t*);
    using FreeFn=void(__cdecl*)(void*);
    using CloseFn=void(__cdecl*)(void*);
    using VersionFn=int(__cdecl*)();
    using SpriteDbFindFn=int(__cdecl*)(const unsigned char*,size_t,const char*,char*,int,int*);
    using SpriteDecodeFn=int(__cdecl*)(const unsigned char*,size_t,int,unsigned char**,size_t*,int*,int*);
    using FarcReadFn=int(__cdecl*)(const unsigned char*,size_t,const char*,unsigned char**,size_t*);

    HMODULE mod=nullptr;
    OpenFn open=nullptr;
    CountFn count=nullptr;
    GetNameFn getName=nullptr;
    ReadEntryFn readEntry=nullptr;
    FreeFn freeMem=nullptr;
    CloseFn close=nullptr;
    VersionFn version=nullptr;
    SpriteDbFindFn spriteDbFind=nullptr;
    SpriteDecodeFn spriteDecode=nullptr;
    FarcReadFn farcRead=nullptr;

    bool Load(const fs::path& pluginRoot,const std::function<void(const std::string&)>& log) {
        if(mod) return true;
        auto tryDir=[&](const fs::path& dir) -> HMODULE {
            std::error_code ec;
            const fs::path bridgePath=dir/L"MmlCpkBridge.dll";
            if(!fs::is_regular_file(bridgePath,ec)) return nullptr;
            const fs::path decPath=dir/L"DivaTextureDecoder.dll";
            if(!GetModuleHandleW(L"DivaTextureDecoder.dll") && fs::is_regular_file(decPath,ec)) {
                LoadLibraryExW(decPath.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
            }
            return LoadLibraryExW(bridgePath.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        };

        HMODULE loaded=nullptr;
        if(!pluginRoot.empty()) loaded=tryDir(pluginRoot);
        if(!loaded) loaded=GetModuleHandleW(L"MmlCpkBridge.dll");
        if(!loaded) {
            if(log) log("未找到 MmlCpkBridge.dll，舞台预览图不可用。");
            return false;
        }

        open=reinterpret_cast<OpenFn>(GetProcAddress(loaded,"DivaCpkOpen"));
        count=reinterpret_cast<CountFn>(GetProcAddress(loaded,"DivaCpkCount"));
        getName=reinterpret_cast<GetNameFn>(GetProcAddress(loaded,"DivaCpkGetName"));
        readEntry=reinterpret_cast<ReadEntryFn>(GetProcAddress(loaded,"DivaCpkReadEntry"));
        freeMem=reinterpret_cast<FreeFn>(GetProcAddress(loaded,"DivaCpkFree"));
        close=reinterpret_cast<CloseFn>(GetProcAddress(loaded,"DivaCpkClose"));
        version=reinterpret_cast<VersionFn>(GetProcAddress(loaded,"DivaCpkBridgeVersion"));
        spriteDbFind=reinterpret_cast<SpriteDbFindFn>(GetProcAddress(loaded,"DivaSpriteDatabaseFind"));
        spriteDecode=reinterpret_cast<SpriteDecodeFn>(GetProcAddress(loaded,"DivaSpriteDecode"));
        farcRead=reinterpret_cast<FarcReadFn>(GetProcAddress(loaded,"DivaFarcReadEntry"));
        if(!open || !count || !getName || !readEntry || !freeMem || !close || !version || !spriteDbFind || !spriteDecode || !farcRead || version()!=82380) {
            if(log) log("MmlCpkBridge.dll 版本或导出接口不匹配，舞台预览图不可用。");
            return false;
        }
        mod=loaded;
        return true;
    }
};

struct DecodedThumbnail {
    bool ready=false;
    bool failed=false;
    int width=0;
    int height=0;
    Bounds bounds{};
    std::vector<unsigned char> rgba;
    ComPtr<ID3D11ShaderResourceView> srv;
    uint64_t lastUse=0;
};

struct CpkEntryRef {
    fs::path cpkPath;
    std::string entryName;
};
}

struct SongPreviewCache::Impl {
    fs::path pluginRoot;
    fs::path gameRoot;
    std::function<void(const std::string&)> log;

    BridgeApi api;
    bool indexed=false;
    bool bridgeAvailable=false;

    // 按 DML 优先级从高到低排列的启用 Mod 根目录（每个包含 rom/2d/...）。
    std::vector<fs::path> modRoots;
    // 已读入内存的 Mod spr_db（高优先级在前）和官方 CPK spr_db。
    std::vector<std::string> modSprDbs;
    std::vector<std::string> officialSprDbs;
    // 官方 CPK 内 rom/2d/spr_sel_pv*.farc 索引（小写逻辑路径 -> CPK 条目）。
    std::unordered_map<std::string,CpkEntryRef> officialFarcs;

    std::mutex mutex;
    std::condition_variable cv;
    bool stop=false;
    std::thread worker;
    std::deque<int32_t> queue;
    std::unordered_map<int32_t,DecodedThumbnail> cache;
    uint64_t useCounter=0;

    void BuildIndexLockedFree() {
        if(indexed) return;
        indexed=true;
        if(!api.Load(pluginRoot,log)) {
            bridgeAvailable=false;
            return;
        }
        bridgeAvailable=true;

        // 1. 解析 DML config.toml 获取启用 Mod 列表（按 priority 顺序）。
        fs::path modsRoot=gameRoot/L"mods";
        std::vector<std::string> priorityList;
        try {
            const fs::path cfgPath=gameRoot/L"config.toml";
            std::error_code ec;
            if(fs::is_regular_file(cfgPath,ec)) {
                auto tbl=toml::parse_file(cfgPath.string());
                if(auto modsRel=tbl["mods"].value<std::string>(); modsRel && !modsRel->empty()) {
                    modsRoot=gameRoot/Wide(*modsRel);
                }
                if(auto* arr=tbl["priority"].as_array()) {
                    for(const auto& node:*arr) {
                        if(auto name=node.value<std::string>(); name && !name->empty()) {
                            priorityList.push_back(*name);
                        }
                    }
                }
            }
        } catch(...) {}

        std::error_code ec;
        if(fs::is_directory(modsRoot,ec)) {
            for(const auto& modName:priorityList) {
                const fs::path modDir=modsRoot/Wide(modName);
                if(!fs::is_directory(modDir,ec)) continue;
                bool enabled=true;
                std::vector<fs::path> roots;
                try {
                    const fs::path mcfg=modDir/L"config.toml";
                    if(fs::is_regular_file(mcfg,ec)) {
                        auto tbl=toml::parse_file(mcfg.string());
                        enabled=tbl["enabled"].value_or(true);
                        if(auto* inc=tbl["include"].as_array()) {
                            for(const auto& node:*inc) {
                                if(auto rel=node.value<std::string>(); rel && !rel->empty()) {
                                    roots.push_back(modDir/Wide(*rel));
                                }
                            }
                        }
                    }
                } catch(...) {}
                if(!enabled) continue;
                if(roots.empty()) roots.push_back(modDir);
                for(const auto& r:roots) {
                    modRoots.push_back(r);
                    for(const wchar_t* dbRel:{L"rom/2d/mod_spr_db.bin",L"rom/2d/spr_db.bin"}) {
                        if(auto bytes=ReadFileBounded(r/dbRel)) {
                            modSprDbs.push_back(std::move(*bytes));
                        }
                    }
                }
            }
        }

        // 2. 扫描游戏目录 CPK（diva_main.cpk、diva_dlc*.cpk 等）索引官方 spr_db 与选曲背景 farc。
        if(fs::is_directory(gameRoot,ec)) {
            std::vector<fs::path> cpks;
            for(const auto& entry:fs::directory_iterator(gameRoot,ec)) {
                if(!entry.is_regular_file(ec)) continue;
                if(LowerAscii(Utf8(entry.path().extension().wstring()))==".cpk") {
                    cpks.push_back(entry.path());
                }
            }
            // dlc 优先于 main，确保 DLC 覆盖基础资源。
            std::sort(cpks.begin(),cpks.end(),[](const fs::path& a,const fs::path& b){
                return LowerAscii(Utf8(a.filename().wstring()))>LowerAscii(Utf8(b.filename().wstring()));
            });
            for(const auto& cpkPath:cpks) {
                const std::string cpkUtf8=Utf8(cpkPath.wstring());
                void* handle=api.open(cpkUtf8.c_str());
                if(!handle) continue;
                const int n=api.count(handle);
                char nameBuf[512]{};
                for(int i=0;i<n;++i) {
                    const int len=api.getName(handle,i,nameBuf,static_cast<int>(sizeof(nameBuf)));
                    if(len<=0 || len>=static_cast<int>(sizeof(nameBuf))) continue;
                    const std::string rawName(nameBuf,static_cast<size_t>(len));
                    const std::string low=LowerAscii(NormalizeSlash(rawName));
                    if(low=="rom/2d/spr_db.bin" || low.ends_with("/rom/2d/spr_db.bin")) {
                        const unsigned char* raw=nullptr;
                        size_t sz=0;
                        if(api.readEntry(handle,rawName.c_str(),&raw,&sz)==0 && raw && sz>0 && sz<=kMaxFileBytes) {
                            officialSprDbs.emplace_back(reinterpret_cast<const char*>(raw),sz);
                            api.freeMem(const_cast<unsigned char*>(raw));
                        }
                    } else if(low.find("rom/2d/spr_sel_pv")!=std::string::npos && low.ends_with(".farc")) {
                        const size_t pos=low.find("rom/2d/");
                        const std::string logical=low.substr(pos);
                        officialFarcs.try_emplace(logical,CpkEntryRef{cpkPath,rawName});
                    }
                }
                api.close(handle);
            }
        }
    }

    bool FindSpriteInDb(const std::string& db,const std::string& spriteName,std::string& outFile,int& outIndex) {
        int idx=-1;
        const int len=api.spriteDbFind(reinterpret_cast<const unsigned char*>(db.data()),db.size(),spriteName.c_str(),nullptr,0,&idx);
        if(len<=0 || len>4096 || idx<0) return false;
        std::string file(static_cast<size_t>(len)+1,'\0');
        const int res=api.spriteDbFind(reinterpret_cast<const unsigned char*>(db.data()),db.size(),spriteName.c_str(),file.data(),static_cast<int>(file.size()),&idx);
        if(res!=len || idx<0) return false;
        file.resize(static_cast<size_t>(len));
        outFile=std::move(file);
        outIndex=idx;
        return true;
    }

    bool DecodeFromFarcBytes(const std::string& farcBytes,const std::string& binName,int spriteIndex,DecodedThumbnail& out) {
        unsigned char* binRaw=nullptr;
        size_t binSize=0;
        if(api.farcRead(reinterpret_cast<const unsigned char*>(farcBytes.data()),farcBytes.size(),binName.c_str(),&binRaw,&binSize)!=0 || !binRaw || binSize==0) {
            return false;
        }
        unsigned char* rgbaRaw=nullptr;
        size_t rgbaSize=0;
        int w=0,h=0;
        const int rc=api.spriteDecode(binRaw,binSize,spriteIndex,&rgbaRaw,&rgbaSize,&w,&h);
        api.freeMem(binRaw);
        if(rc!=0 || !rgbaRaw || w<=0 || h<=0 || rgbaSize<static_cast<size_t>(w)*static_cast<size_t>(h)*4) {
            if(rgbaRaw) api.freeMem(rgbaRaw);
            return false;
        }
        out.rgba.assign(rgbaRaw,rgbaRaw+static_cast<size_t>(w)*static_cast<size_t>(h)*4);
        api.freeMem(rgbaRaw);
        // 大图按 2 的倍数盒式缩小。
        while(w>kMaxPreviewWidth && w%2==0 && h%2==0) {
            const int nw=w/2,nh=h/2;
            std::vector<unsigned char> half(static_cast<size_t>(nw)*nh*4);
            for(int y=0;y<nh;++y) for(int x=0;x<nw;++x) for(int c=0;c<4;++c) {
                const auto at=[&](int xx,int yy){ return static_cast<int>(out.rgba[(static_cast<size_t>(yy)*w+xx)*4+c]); };
                half[(static_cast<size_t>(y)*nw+x)*4+c]=static_cast<unsigned char>((at(2*x,2*y)+at(2*x+1,2*y)+at(2*x,2*y+1)+at(2*x+1,2*y+1)+2)/4);
            }
            out.rgba.swap(half);
            w=nw; h=nh;
        }
        out.width=w;
        out.height=h;
        out.bounds=ComputeOpaqueBounds(out.rgba,w,h);
        out.ready=true;
        out.failed=false;
        return true;
    }

    bool DecodeSongBackground(int32_t pvId,DecodedThumbnail& out) {
        if(!bridgeAvailable || pvId<=0) return false;
        // 选曲背景优先；没有背景时退回封面（JK）。
        char nameBg[64]{},nameJk[64]{};
        std::snprintf(nameBg,sizeof(nameBg),"SPR_SEL_PV%03d_SONG_BG%03d",pvId,pvId);
        std::snprintf(nameJk,sizeof(nameJk),"SPR_SEL_PV%03d_SONG_JK%03d",pvId,pvId);
        const std::string candidates[2]{nameBg,nameJk};

        auto tryDecodeArchive=[&](const std::string& setFile,int idx) -> bool {
            const auto [farcRel,binName]=SpriteArchiveNames(setFile);
            // 先查 Mod 目录覆盖。
            for(const auto& root:modRoots) {
                if(auto bytes=ReadFileBounded(root/Wide(farcRel))) {
                    if(DecodeFromFarcBytes(*bytes,binName,idx,out)) return true;
                }
            }
            // 再查官方 CPK。
            const auto it=officialFarcs.find(LowerAscii(farcRel));
            if(it!=officialFarcs.end()) {
                const std::string cpkUtf8=Utf8(it->second.cpkPath.wstring());
                void* handle=api.open(cpkUtf8.c_str());
                if(handle) {
                    const unsigned char* raw=nullptr;
                    size_t sz=0;
                    bool ok=false;
                    if(api.readEntry(handle,it->second.entryName.c_str(),&raw,&sz)==0 && raw && sz>0 && sz<=kMaxFileBytes) {
                        std::string farcBytes(reinterpret_cast<const char*>(raw),sz);
                        api.freeMem(const_cast<unsigned char*>(raw));
                        ok=DecodeFromFarcBytes(farcBytes,binName,idx,out);
                    }
                    api.close(handle);
                    if(ok) return true;
                }
            }
            return false;
        };

        for(const auto& spriteName:candidates) {
            std::string file;
            int idx=-1;
            for(const auto& db:modSprDbs) {
                if(FindSpriteInDb(db,spriteName,file,idx)) {
                    if(tryDecodeArchive(file,idx)) return true;
                }
            }
            for(const auto& db:officialSprDbs) {
                if(FindSpriteInDb(db,spriteName,file,idx)) {
                    if(tryDecodeArchive(file,idx)) return true;
                }
            }
        }
        return false;
    }

    void WorkerLoop() {
        while(true) {
            int32_t pvId=-1;
            {
                std::unique_lock lock(mutex);
                cv.wait(lock,[&]{ return stop || !queue.empty(); });
                if(stop) break;
                pvId=queue.front();
                queue.pop_front();
            }
            BuildIndexLockedFree();
            DecodedThumbnail decoded{};
            if(!DecodeSongBackground(pvId,decoded)) {
                decoded.failed=true;
            }
            {
                std::lock_guard lock(mutex);
                auto it=cache.find(pvId);
                if(it!=cache.end()) {
                    decoded.lastUse=it->second.lastUse;
                    it->second=std::move(decoded);
                }
            }
        }
    }

    void EvictIfNeededLocked() {
        while(cache.size()>kMaxCachedThumbnails) {
            auto oldest=cache.begin();
            for(auto it=cache.begin();it!=cache.end();++it) {
                if(it->second.lastUse<oldest->second.lastUse) oldest=it;
            }
            cache.erase(oldest);
        }
    }
};

SongPreviewCache::SongPreviewCache():impl_(std::make_unique<Impl>()) {}
SongPreviewCache::~SongPreviewCache() { Shutdown(); }

void SongPreviewCache::Initialize(const fs::path& pluginRoot,const fs::path& gameRoot,std::function<void(const std::string&)> logCb) {
    auto& d=*impl_;
    std::lock_guard lock(d.mutex);
    d.pluginRoot=pluginRoot;
    d.gameRoot=gameRoot;
    d.log=std::move(logCb);
    if(!d.worker.joinable()) {
        d.stop=false;
        d.worker=std::thread([this]{ impl_->WorkerLoop(); });
    }
}

PreviewImage SongPreviewCache::Peek(ID3D11Device* device,int32_t pvId) {
    PreviewImage view{};
    if(pvId<=0) { view.unavailable=true; return view; }
    auto& d=*impl_;
    std::lock_guard lock(d.mutex);
    ++d.useCounter;
    auto it=d.cache.find(pvId);
    if(it==d.cache.end()) {
        DecodedThumbnail placeholder{};
        placeholder.lastUse=d.useCounter;
        d.cache.emplace(pvId,std::move(placeholder));
        d.EvictIfNeededLocked();
        // 最新请求优先解码（快速划过列表时先出当前项）。
        d.queue.push_front(pvId);
        d.cv.notify_one();
        view.loading=true;
        return view;
    }

    auto& entry=it->second;
    entry.lastUse=d.useCounter;
    if(entry.failed) {
        view.unavailable=true;
        return view;
    }
    if(!entry.ready) {
        view.loading=true;
        return view;
    }
    if(!entry.srv && device && !entry.rgba.empty() && entry.width>0 && entry.height>0) {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=static_cast<UINT>(entry.width);
        desc.Height=static_cast<UINT>(entry.height);
        desc.MipLevels=1;
        desc.ArraySize=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count=1;
        desc.Usage=D3D11_USAGE_IMMUTABLE;
        desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA init{};
        init.pSysMem=entry.rgba.data();
        init.SysMemPitch=static_cast<UINT>(entry.width*4);
        ComPtr<ID3D11Texture2D> tex;
        if(SUCCEEDED(device->CreateTexture2D(&desc,&init,&tex)) && tex) {
            device->CreateShaderResourceView(tex.Get(),nullptr,&entry.srv);
        }
        entry.rgba.clear();
        entry.rgba.shrink_to_fit();
        if(!entry.srv) {
            entry.failed=true;
            view.unavailable=true;
            return view;
        }
    }
    if(!entry.srv) {
        view.unavailable=true;
        return view;
    }
    view.srv=entry.srv.Get();
    view.width=entry.width;
    view.height=entry.height;
    view.contentX=entry.bounds.x;
    view.contentY=entry.bounds.y;
    view.contentW=entry.bounds.w;
    view.contentH=entry.bounds.h;
    return view;
}

void SongPreviewCache::ResetGpu() {
    auto& d=*impl_;
    std::lock_guard lock(d.mutex);
    d.cache.clear();
}

void SongPreviewCache::Shutdown() {
    if(!impl_) return;
    auto& d=*impl_;
    {
        std::lock_guard lock(d.mutex);
        d.stop=true;
        d.queue.clear();
    }
    d.cv.notify_all();
    if(d.worker.joinable()) d.worker.join();
    std::lock_guard lock(d.mutex);
    d.cache.clear();
}
}
