#pragma once
#include "stage_policy.h"
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace diva::stageswap {
namespace fs=std::filesystem;

// 单曲设置：pv.<id> = 舞台名[,all|main]；舞台名为 none/-/off 表示该曲保持原样。
// 未写范围时沿用全局 scope。
struct PvOverride {
    std::string stage;
    std::optional<SwapScope> scope;
    bool operator==(const PvOverride&) const=default;
};

struct SwapSettings {
    bool enabled=true;
    std::string targetStage;                    // 全局目标舞台名；空表示不替换
    std::map<int32_t,PvOverride> perPv;         // 单曲设置
    SwapScope scope=SwapScope::All;
    LightingMode lighting=LightingMode::Target;
    bool hideSceneAuth3d=true;
    bool hideLightAuth3d=true;
    bool keepOriginalItems=true;   // 保留原曲按舞台名加载的手持道具对象集（STGPVnnnHRC）
    bool verboseLog=false;

    // 面板
    std::string hotkey="F7";
    std::string uiTheme="pearl";
    std::string language="auto";
    std::string uiColorOutput="auto";
    float fontSize=19.0f;
    bool showBadge=true;
    bool autoOpenOnConfirm=true;  // 选曲按确认弹出模式选择窗口时自动以旁观模式打开面板

    bool operator==(const SwapSettings&) const=default;
};

struct ResolvedTarget {
    std::string stage;   // 空表示不替换
    SwapScope scope=SwapScope::All;
    bool fromSong=false; // 来自单曲设置（否则为全局 target_stage）
};

// 返回某首 PV 应使用的目标舞台与范围。
ResolvedTarget ResolveTarget(const SwapSettings& settings,int32_t pvId);
// 兼容旧接口：只返回目标舞台名。
std::string ResolveTargetStage(const SwapSettings& settings,int32_t pvId);
bool IsKeepOriginal(std::string_view stage);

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
// 参数 original 为现有 settings.ini 全文；返回写回后的全文：已知键原地改值并保留注释与顺序，
// 未出现的键追加到末尾，单曲设置统一写在“单曲设置”标记之后（按 PV 编号排序）。
std::string UpdateSettingsText(std::string_view original,const SwapSettings& settings);
// 原子写回（临时文件 + 替换）；返回是否成功。
bool SaveSettings(const fs::path& path,const SwapSettings& settings);
std::string FormatSettings(const SwapSettings& settings);
}
