#pragma once
#include <d3d11.h>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace diva::stageswap {
namespace fs=std::filesystem;

struct PreviewImage {
    ID3D11ShaderResourceView* srv=nullptr;
    int width=0;
    int height=0;
    // 有效非透明内容区域（像素坐标），用于紧凑居中展示，不拉伸不裁轮廓。
    int contentX=0;
    int contentY=0;
    int contentW=0;
    int contentH=0;
    bool loading=false;
    bool unavailable=false;
};

class SongPreviewCache {
public:
    SongPreviewCache();
    ~SongPreviewCache();

    SongPreviewCache(const SongPreviewCache&)=delete;
    SongPreviewCache& operator=(const SongPreviewCache&)=delete;

    void Initialize(const fs::path& pluginRoot,const fs::path& gameRoot,std::function<void(const std::string&)> logCb);
    // 参数 pvId 为歌曲编号；返回该曲选曲背景（无背景时为封面）。首次请求排队后台解码，期间 loading=true。
    PreviewImage Peek(ID3D11Device* device,int32_t pvId);
    void ResetGpu();
    void Shutdown();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
