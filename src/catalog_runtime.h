#pragma once
#include "stage_catalog.h"
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

// 运行时舞台目录：在游戏帧回调里分批读取 pv_db 与舞台数据库（含 DLC 与 Mod 曲包），发布不可变快照。
namespace diva::stageswap {

struct SongSelectState {
    bool inSongSelect=false;  // 选曲稳定态（PVSelectorSwitch 状态 6）
    bool confirming=false;    // 已按确认、模式选择窗口打开（状态 7/8）
    int32_t pvId=-1;          // 当前高亮 / 确认中的 PV（都不是时为 -1）
    int32_t selectorState=-1; // PVSelectorSwitch +0x6C 原值（不在选曲为 -1）
};

class CatalogRuntime {
public:
    // 参数 base 为已通过构建核对的映像基址（0 表示不支持，目录保持未就绪）；gameRoot 用于读取可选参照表，
    // modHome 为本 Mod 目录（读取可选舞台别名表 stage_aliases.toml）。
    void Initialize(uintptr_t base,const std::filesystem::path& gameRoot,const std::filesystem::path& modHome={});
    // 请求读取（面板首次打开时调用）；已就绪时再次调用会在后台核对数量是否变化。
    void Request();
    // 游戏帧内调用；每次最多处理少量歌曲，不阻塞。
    void Tick();
    std::shared_ptr<const StageCatalog> Snapshot() const;
    SongSelectState ReadSongSelect() const;
    // 游戏语言目录代码（cn/jp/en…，读不到为空）。
    std::string GameLanguage() const;
private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
    Impl& I() const;
};

CatalogRuntime& Catalog();

}
