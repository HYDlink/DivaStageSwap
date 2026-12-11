#pragma once
#include "stage_policy.h"
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace diva::stageswap {
namespace fs=std::filesystem;

// 独立舞台槽位（彻底剥离服装槽位 Module Set，由 DivaStageSwap 独立管理并写入云存档 DivaStageSwap.dat）。
enum class StageSlotKind : uint8_t { Orig=0, Song=1, Global=2 };
inline constexpr int kMaxSongStageSlots=5;
inline constexpr int kMaxGlobalStageSlots=5;

struct StageSlotRef {
    StageSlotKind kind=StageSlotKind::Orig;
    int index=0; // 0-based: Song 0..4 (槽位 1..5), Global 0..4 (全局 G1..G5)

    bool IsValid() const {
        if(kind==StageSlotKind::Orig) return true;
        if(kind==StageSlotKind::Song) return index>=0 && index<kMaxSongStageSlots;
        if(kind==StageSlotKind::Global) return index>=0 && index<kMaxGlobalStageSlots;
        return false;
    }
    bool operator==(const StageSlotRef&) const=default;
    bool operator<(const StageSlotRef& o) const {
        if(kind!=o.kind) return kind<o.kind;
        return index<o.index;
    }
};

struct StageSlotData {
    std::string name;                            // 可选短名称（如“雪夜”“演唱会”）
    std::string stage;                           // 整首/主舞台目标舞台名；空或 none 表示未设
    std::optional<SwapScope> scope;              // All / Main；未设时沿用全局 scope
    std::map<std::string,std::string> perSource; // 按源舞台逐条映射（源舞台大写 -> 目标舞台名或 none）

    bool IsEmpty() const { return stage.empty() && perSource.empty(); }
    bool operator==(const StageSlotData&) const=default;
};

struct SongSlotConfig {
    StageSlotRef active{StageSlotKind::Orig,0}; // 本曲当前激活槽位（Orig / Song i / Global g）
    std::vector<StageSlotData> slots;           // 本曲独立槽位列表（最多 kMaxSongStageSlots）

    bool operator==(const SongSlotConfig&) const=default;
};

struct SwapSettings {
    bool enabled=true;
    std::string targetStage;                         // 兜底全局目标舞台名；空表示不替换
    int activeGlobalSlot=-1;                         // 当前全局覆盖槽位（0..4 对应 G1..G5，强覆盖所有曲目；-1 表示关闭全局覆盖）
    std::vector<StageSlotData> globalSlots;          // 独立全局舞台槽位（G1..G5，跨曲共享）
    std::map<int32_t,SongSlotConfig> songSlots;      // 每首歌的独立舞台槽位与当前激活槽位
    std::vector<std::string> favorites;              // 收藏舞台（大写舞台名，保持收藏顺序）
    SwapScope scope=SwapScope::All;
    LightingMode lighting=LightingMode::Target;
    bool hideSceneAuth3d=true;
    bool hideLightAuth3d=true;
    bool hideOriginalEffects=true; // 隐藏原曲 2D AET 光效层与粒子特效（play_eff_list）
    bool keepOriginalItems=true;   // 保留原曲按舞台名加载的手持道具对象集（STGPVnnnHRC）
    bool verboseLog=false;

    // 面板
    std::string hotkey="F7";
    std::string uiTheme="pearl";
    std::string language="auto";
    std::string uiColorOutput="auto";
    float fontSize=19.0f;
    float uiScale=0.0f;           // 0 = 自动；>0 时按用户指定倍率（0.75..2.50）
    bool showBadge=true;
    bool autoOpenOnConfirm=true;  // 选曲按确认弹出模式选择窗口时自动以旁观模式打开面板

    // 播中热切（二期 M3）：进入 PV 时额外预加载收藏前 N 个舞台，播放中可直接切换。
    bool hotSwitch=true;
    int hotSwitchPool=4;          // 0..8；0 表示不额外预加载
    std::string hotNextHotkey="Ctrl+F7";
    std::string hotPrevHotkey="Ctrl+Shift+F7";

    // 舞台缩略图（二期 M4）：仅通过摄影棚批量生成干净的空舞台 WebP；保留 thumbnailCapture 键兼容旧配置。
    std::string thumbnailCapture="off";
    bool thumbnailStudio=false;
    int thumbnailStudioBatch=8;      // 摄影棚每批加载的舞台数（1–16）

    bool operator==(const SwapSettings&) const=default;
};

struct ResolvedTarget {
    std::string stage;           // 空表示不替换
    SwapScope scope=SwapScope::All;
    bool fromSong=false;         // 来自本曲独立槽位
    bool fromSlot=false;         // 来自独立槽位（本曲槽位或全局槽位）
    StageSlotRef matchedSlot{};  // 命中的独立槽位
    std::string slotName;        // 命中槽位的自定义名称（可为空）
};

// 返回某首 PV 在其当前激活的独立舞台槽位下应使用的目标舞台与范围。
ResolvedTarget ResolveTarget(const SwapSettings& settings,int32_t pvId);
std::string ResolveTargetStage(const SwapSettings& settings,int32_t pvId);
bool IsKeepOriginal(std::string_view stage);
size_t CountConfiguredOverrides(const SwapSettings& settings);
bool HasAnyMappings(const SwapSettings& settings);
bool SettingsTextHasKey(std::string_view text,std::string_view key);
std::string FormatStageSlotRef(StageSlotRef slot);
// 本曲当前激活槽位的逐个映射（源舞台名 → 目标舞台名，目标可为 none）；总开关关闭或当前非本曲槽位时为空。
std::vector<std::pair<std::string,std::string>> SourceMappingsFor(const SwapSettings& settings,int32_t pvId);
bool HasSourceMappings(const SwapSettings& settings,int32_t pvId);
// 读取某曲当前激活的独立槽位（若该曲无配置返回 Orig）。
StageSlotRef ActiveStageSlotFor(const SwapSettings& settings,int32_t pvId);
// 构建 < / > 步进的完整槽位顺序：原舞台 → 本曲槽位 1..N → 全部全局槽位 G1..G5。
std::vector<StageSlotRef> BuildSlotStepOrder(const SwapSettings& settings,int32_t pvId);
// 在 BuildSlotStepOrder 序列中按 delta 循环步进（delta==0 保持原位）。
StageSlotRef StepStageSlot(const SwapSettings& settings,int32_t pvId,StageSlotRef current,int delta);
// 收藏：大小写不敏感；Toggle 返回切换后的状态。
bool IsFavorite(const SwapSettings& settings,std::string_view stage);
bool ToggleFavorite(SwapSettings& settings,std::string_view stage);

struct ParsedHotkey {
    unsigned vk=0;
    bool ctrl=false,shift=false,alt=false;
    bool valid=false;
};
ParsedHotkey ParseHotkey(std::string_view text);
std::string FormatHotkey(const ParsedHotkey& hotkey);

const char* ScopeName(SwapScope scope);
const char* LightingName(LightingMode mode);
SwapSettings ParseSettings(std::string_view text);
SwapSettings LoadSettings(const fs::path& path);
SwapSettings LoadCombinedSettings(const fs::path& localPath,const fs::path& cloudPath);
std::string FormatMappingsText(const SwapSettings& settings);
std::string UpdateSettingsText(std::string_view original,const SwapSettings& settings);
bool SaveSettings(const fs::path& path,const SwapSettings& settings);
bool SaveCloudMappings(const fs::path& cloudPath,const SwapSettings& settings);
std::string FormatSettings(const SwapSettings& settings);

inline constexpr wchar_t kCloudFileName[]=L"DivaStageSwap.dat";
inline constexpr wchar_t kLegacyCloudFileName[]=L"DivaStageSwap.ini";
enum class LegacyCloudMigration { None, Migrated, Superseded, Failed };
LegacyCloudMigration MigrateLegacyCloudFile(const fs::path& localPath,const fs::path& legacyPath,const fs::path& cloudPath);
}