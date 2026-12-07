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

// 服装套装槽位（对应原生 A–C / 单曲 1 及 DivaExtraModuleSets 的 A–Z / 单曲 1–10）。
enum class SlotKind : uint8_t { None=0, Shared=1, Song=2 };

struct SlotRef {
    SlotKind kind=SlotKind::None;
    int index=0; // 0-based: Shared 0..25 (A..Z), Song 0..9 (1..10)

    bool IsValid() const {
        if(kind==SlotKind::Shared) return index>=0 && index<26;
        if(kind==SlotKind::Song) return index>=0 && index<10;
        return false;
    }
    bool operator==(const SlotRef&) const=default;
    bool operator<(const SlotRef& o) const {
        if(kind!=o.kind) return kind<o.kind;
        return index<o.index;
    }
};

struct PvSlotKey {
    int32_t pvId=0;
    SlotRef slot;

    bool operator==(const PvSlotKey&) const=default;
    bool operator<(const PvSlotKey& o) const {
        if(pvId!=o.pvId) return pvId<o.pvId;
        return slot<o.slot;
    }
};

// 按源舞台逐个映射：pv.<id>.stage.<源舞台> = 目标舞台（none 表示该源舞台保持原样）。
struct PvStageKey {
    int32_t pvId=0;
    std::string source; // 源舞台名（大写）

    bool operator==(const PvStageKey&) const=default;
    bool operator<(const PvStageKey& o) const {
        if(pvId!=o.pvId) return pvId<o.pvId;
        return source<o.source;
    }
};

// 单曲设置：pv.<id> = 舞台名[,all|main]；舞台名为 none/-/off 表示该曲保持原样。
// 槽位绑定：pv.<id>.song.<1..10> / pv.<id>.shared.<A..Z> / shared.<A..Z>。
// 未写范围时沿用全局 scope。
struct PvOverride {
    std::string stage;
    std::optional<SwapScope> scope;
    bool operator==(const PvOverride&) const=default;
};

struct SwapSettings {
    bool enabled=true;
    std::string targetStage;                    // 全局目标舞台名；空表示不替换
    std::map<int32_t,PvOverride> perPv;         // 单曲通用设置
    std::map<PvSlotKey,PvOverride> perPvSlot;   // 单曲 + 槽位专属绑定
    std::map<int,PvOverride> perSharedSlot;     // 全局全曲槽位绑定（index 0..25 -> A..Z）
    std::map<PvStageKey,std::string> perSource; // 单曲按源舞台逐个映射（优先于整首/主舞台设置）
    std::vector<std::string> favorites;         // 收藏舞台（大写舞台名，保持收藏顺序）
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
    float uiScale=0.0f;           // 0 = 自动（同 PVSeek/DSCTimeline 温和曲线）；>0 时按用户指定倍率（0.75..2.50）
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
    std::string stage;   // 空表示不替换
    SwapScope scope=SwapScope::All;
    bool fromSong=false; // 来自单曲设置（含单曲槽位）
    bool fromSlot=false; // 来自槽位专属绑定（单曲槽位或全局槽位）
    SlotRef matchedSlot; // 命中的槽位（fromSlot==true 时有效）
};

// 返回某首 PV 在指定服装槽位下应使用的目标舞台与范围。
// 优先级：单曲+当前槽位 > 单曲通用 > 全局全曲槽位 > 全局目标。
ResolvedTarget ResolveTarget(const SwapSettings& settings,int32_t pvId,SlotRef activeSlot={});
// 兼容旧接口：只返回目标舞台名。
std::string ResolveTargetStage(const SwapSettings& settings,int32_t pvId,SlotRef activeSlot={});
bool IsKeepOriginal(std::string_view stage);
size_t CountConfiguredOverrides(const SwapSettings& settings);
bool HasAnyMappings(const SwapSettings& settings);
// 文本中是否出现某个键（用于判断云存档是否已经包含收藏等新键）。
bool SettingsTextHasKey(std::string_view text,std::string_view key);
std::string FormatSlotKey(SlotRef slot);
// 本曲的逐个映射（源舞台名 → 目标舞台名，目标可为 none）；总开关关闭时为空。
std::vector<std::pair<std::string,std::string>> SourceMappingsFor(const SwapSettings& settings,int32_t pvId);
bool HasSourceMappings(const SwapSettings& settings,int32_t pvId);
// 收藏：大小写不敏感；Toggle 返回切换后的状态。
bool IsFavorite(const SwapSettings& settings,std::string_view stage);
bool ToggleFavorite(SwapSettings& settings,std::string_view stage);

struct ParsedHotkey {
    unsigned vk=0;
    bool ctrl=false,shift=false,alt=false;
    bool valid=false;
};
// 支持 F1–F12、单个字母/数字，可加 Ctrl+/Shift+/Alt+；无效时 valid=false。
ParsedHotkey ParseHotkey(std::string_view text);
std::string FormatHotkey(const ParsedHotkey& hotkey);

const char* ScopeName(SwapScope scope);
const char* LightingName(LightingMode mode);
SwapSettings ParseSettings(std::string_view text);
SwapSettings LoadSettings(const fs::path& path);
// 合并加载本地 settings.ini 与云存档映射文件（云存档存在时以其映射为准）。
SwapSettings LoadCombinedSettings(const fs::path& localPath,const fs::path& cloudPath);
// 仅格式化映射数据与收藏（供写入云存档 DivaStageSwap.dat）。
std::string FormatMappingsText(const SwapSettings& settings);
// 参数 original 为现有 settings.ini 全文；返回写回后的全文：已知键原地改值并保留注释与顺序，
// 未出现的键追加到末尾，单曲设置统一写在“单曲设置”标记之后（按 PV 编号排序）。
std::string UpdateSettingsText(std::string_view original,const SwapSettings& settings);
// 原子写回（临时文件 + 替换）；返回是否成功。
bool SaveSettings(const fs::path& path,const SwapSettings& settings);
// 仅将舞台映射（target_stage / pv.* / shared.*）原子写入云存档文件。
bool SaveCloudMappings(const fs::path& cloudPath,const SwapSettings& settings);
std::string FormatSettings(const SwapSettings& settings);

// 云存档文件名：游戏的 Steam Auto-Cloud 只同步存档目录下的 *.dat（.ini / .ldat 都不同步）。
inline constexpr wchar_t kCloudFileName[]=L"DivaStageSwap.dat";
inline constexpr wchar_t kLegacyCloudFileName[]=L"DivaStageSwap.ini"; // 旧版误用的文件名，从未进入云同步
enum class LegacyCloudMigration {
    None,       // 没有旧文件
    Migrated,   // 旧文件内容（缺少的收藏取本地 settings.ini）已写入新文件
    Superseded, // 新文件已存在（如从云端下载），旧文件不再使用
    Failed,     // 写入新文件失败，旧文件保留
};
// 迁移旧版 DivaStageSwap.ini：成功或被取代后把旧文件改名为 *.ini.migrated 留作备份。
LegacyCloudMigration MigrateLegacyCloudFile(const fs::path& localPath,const fs::path& legacyPath,const fs::path& cloudPath);
}
