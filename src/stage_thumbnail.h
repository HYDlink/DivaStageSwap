#pragma once
#include "stage_preview.h"
#include "thumbnail_image.h"
#include <d3d11.h>
#include <dxgi.h>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

// 舞台专属缩略图（二期 M4）：
// - 预置包 <Mod>/thumbnails/<舞台名>.jpg：开发者用摄影棚模式批量生成后随 Mod 分发（只读）；
// - 本地补抓 <Mod>/thumbnail_cache/<舞台名>.jpg：玩家游玩时在合适帧后台自动截取（含 Mod 曲包舞台）。
// 两者都没有时，面板回退到“借用歌曲选曲背景”。
namespace diva::stageswap {
namespace fs=std::filesystem;

enum class ThumbnailSource { None=0, Pack=1, Cache=2 };

class StageThumbnails {
public:
    StageThumbnails();
    ~StageThumbnails();
    StageThumbnails(const StageThumbnails&)=delete;
    StageThumbnails& operator=(const StageThumbnails&)=delete;

    // 参数 modHome 为本 Mod 目录；扫描两个目录建立索引并启动后台线程（WIC 解码 / JPEG 编码）。
    void Initialize(const fs::path& modHome,std::function<void(const std::string&)> log);
    ThumbnailSource SourceOf(std::string_view stage) const;
    bool Has(std::string_view stage) const { return SourceOf(stage)!=ThumbnailSource::None; }
    // 是否为纯黑/纯色空场缩略图（480×270 WebP 体积 < 600 字节）。
    bool IsBlank(std::string_view stage) const;
    size_t PackCount() const;
    size_t CacheCount() const;
    // 返回缩略图纹理：首次请求排队后台解码（loading=true），没有文件时 unavailable=true。
    PreviewImage Peek(ID3D11Device* device,std::string_view stage);

    // 游戏线程每帧调用（在本 Mod 绘制界面之前）：stage 非空时对当前后缓冲发起一次异步采集
    // （GPU 复制到暂存纹理，之后几帧内无阻塞读回，后台缩放编码写入 thumbnail_cache）。
    // fullFrame=true（摄影棚固定空舞台镜头）全幅 16:9 缩放；false（普通 PV 补抓）裁中上部避开歌词。
    void TickCapture(IDXGISwapChain* chain,ID3D11Device* device,ID3D11DeviceContext* context,
                     const std::string& stage,bool hdr10,bool scrgb,bool fullFrame=false);
    // 正在采集或编码中（此时不会接受新请求）。
    bool Busy() const;
    // 本次运行中已尝试采集过（成功或失败）的舞台，避免同一舞台反复截取。
    bool Attempted(std::string_view stage) const;
    void ResetGpu();
    void Shutdown();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
