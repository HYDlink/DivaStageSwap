#pragma once
#include "settings.h"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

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


// 播中热切（二期 M3）：只能切到进入 PV 时已提交 TaskStage 预加载的舞台
// （TaskStage 已加载后再收到新舞台列表会整体卸载，见 docs/RE_PC103_STAGE.md 第 7 节）。
struct HotSwitchStage {
    int32_t stage=-1;
    bool ready=false;     // 携带的目标舞台常驻 Auth3D 已就绪（无需携带时为 true）
    bool original=false;  // 原曲用到的舞台
    bool planned=false;   // 播前计划中显示的舞台
    bool pool=false;      // 因收藏 / 摄影棚额外预加载
};
struct HotSwitchState {
    bool inPv=false;      // 正在 PV 中（加载期之后、卸载之前）
    bool started=false;   // 已进入首个场景，可以执行热切
    bool available=false; // 有 ≥2 个可切换的已预加载舞台
    int32_t pvId=0;
    int32_t hotStage=-1;  // 当前热切目标（-1 表示按播前计划）
    int32_t displayedStage=-1;
    bool pending=false;   // 有尚未执行的热切请求
    std::vector<HotSwitchStage> stages;
};
HotSwitchState GetHotSwitchState();
// 请求热切到 stage（-1 恢复播前计划）；由 TickRuntime 在游戏线程执行。返回是否已排队。
bool RequestHotSwitch(int32_t stage);

// 缩略图采集用的 PV 帧信息（二期 M4）。
struct PvFrameInfo {
    bool inPv=false;
    bool started=false;
    int32_t pvId=0;
    int32_t displayedStage=-1;   // 当前场显示的舞台
    std::string displayedName;
    uint64_t shownTick=0;        // 当前舞台开始显示的 GetTickCount64
    bool stageReady=true;        // 当前舞台携带的 Auth3D 已就绪
    int32_t gameType=-1;
    bool paused=false;
    int32_t titleState=-1;
};
PvFrameInfo GetPvFrameInfo();
// ---- 摄影棚批量渲染（二期 M4）----
// 开启 thumbnail_studio 后进入任意 PV：首场开始约 3 秒后定格 PV（原生暂停门，不弹菜单）并暂停音乐，
// 逐批（thumbnail_studio_batch 个）重新加载 TaskStage → 逐个显示 → 稳定后截图，直到全部缺图舞台完成；完成后保持定格，从暂停菜单退出。
enum class StudioCapture { Pending, Done, Failed };
struct StudioState {
    bool supported=false;   // 所需函数字节核对通过
    bool running=false;     // 正在批量渲染（PV 已定格）
    bool finished=false;    // 本次 PV 已跑完（或被关闭），仍保持定格
    bool waitingStart=false;// 已开启，等待首场开始
    size_t total=0,done=0,failed=0;
    size_t batchIndex=0,batchCount=0;
    std::string current;    // 正在显示 / 截图的舞台名
    bool readyForCapture=false; // 当前舞台已稳定，可截图
    bool loading=false;     // 正在加载本批
    uint64_t startTick=0;
};
StudioState GetStudioState();
// provider：返回全部尚无缩略图的舞台名（按顺序）；status：查询某舞台截图结果。
void SetStudioCallbacks(std::function<std::vector<std::string>()> provider,std::function<StudioCapture(const std::string&)> status);

// Init()：只读设置与记录路径，不触碰游戏内存。
void InitRuntime(const fs::path& modHome,LogFn log);
// PostInit()：核对构建与 Hook 点字节后安装 Detours（保留其他 Mod 已有的跳板链）。
void InstallHooks();
// OnFrame()：游戏主线程每帧轻量检查目标舞台 Auth3D 异步加载是否就绪。
void TickRuntime();
RuntimeStatus GetRuntimeStatus();
LastSwap GetLastSwap();
// 解析 Steam 云存档路径（%APPDATA%\SEGA\Project DIVA MEGA39's\Steam\<SteamID64>\DivaStageSwap.dat；游戏只云同步 *.dat），尚未就绪返回空。
fs::path ResolveCloudSavePath();
// 加载合并后的最新设置（必要时自动迁移旧 settings.ini 映射到云存档）。
SwapSettings LoadCurrentSettings();
// 保存设置：本地偏好写 settings.ini，舞台映射优先写云存档（云存档不可用时全部写本地）。
bool SaveCurrentSettings(const SwapSettings& settings);
// 面板打开时为 true：输入 Hook 把玩家 0 的输入替换为空输入，避免游戏菜单同时响应。
void SetInputCapture(bool capture);
// ---- PS4 Future Tone UI（ps4.dll / PVselPS4）运行期检测与实例访问 ----
// 动态读取 base + 0x14AB9E3（不在 Init 缓存，兼容任意 Mod 加载顺序）。
bool IsFutureToneMode();
// 返回最近 250ms 内仍在运行控制帧且未销毁的 PVselPS4 实例指针，否则返回 0。
uintptr_t ActivePvSelPs4();
bool IsPs4PlaylistMode();
bool IsPs4SurvivalMode();

}
