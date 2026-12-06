#pragma once
#include "settings.h"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace diva::stageswap {

using LogFn=std::function<void(const std::string&)>;

struct RuntimeStatus {
    bool buildSupported=false;
    bool hooksInstalled=false;
    bool inputHookInstalled=false;
    uintptr_t base=0;            // 构建核对通过后的映像基址，否则为 0
    std::string diagnostic;
};

// 最近一次进入 PV 时的替换结果（供面板显示）。
struct LastSwap {
    bool valid=false;
    int32_t pvId=0;
    std::string target;
    int replacedFields=0;
    int totalFields=0;
    SwapScope scope=SwapScope::All;
    std::string note;            // 未替换时的原因（开发者中文，面板不直接显示）
    uint64_t sequence=0;
};

struct ActiveSlotInfo {
    SlotRef slot;
    bool fromDems=false;
    bool valid=false;
};

// Init()：只读设置与记录路径，不触碰游戏内存。
void InitRuntime(const fs::path& modHome,LogFn log);
// PostInit()：核对构建与 Hook 点字节后安装 Detours（保留其他 Mod 已有的跳板链）。
void InstallHooks();
// OnFrame()：游戏主线程每帧轻量检查目标舞台 Auth3D 异步加载是否就绪。
void TickRuntime();
RuntimeStatus GetRuntimeStatus();
LastSwap GetLastSwap();
// 读取当前活跃服装槽位：优先通过 DivaExtraModuleSets.dll，未安装/关闭时回退游戏原生存档槽位。
ActiveSlotInfo ReadActiveSlot();
// 解析 Steam 云存档路径（%APPDATA%\SEGA\Project DIVA MEGA39's\Steam\<SteamID64>\DivaStageSwap.ini），尚未就绪返回空。
fs::path ResolveCloudSavePath();
// 加载合并后的最新设置（必要时自动迁移旧 settings.ini 映射到云存档）。
SwapSettings LoadCurrentSettings();
// 保存设置：本地偏好写 settings.ini，舞台映射优先写云存档（云存档不可用时全部写本地）。
bool SaveCurrentSettings(const SwapSettings& settings);
// 面板打开时为 true：输入 Hook 把玩家 0 的输入替换为空输入，避免游戏菜单同时响应。
void SetInputCapture(bool capture);

}
