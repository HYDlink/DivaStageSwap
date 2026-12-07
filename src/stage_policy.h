#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

// 舞台替换决策：纯逻辑，不触碰游戏内存，便于单元测试。
namespace diva::stageswap {

enum class SwapScope { All=0, Main=1 };
enum class LightingMode { Target=0, Original=1 };

using StageNameFn=std::function<std::string(int32_t)>;

// TaskStage 舞台槽位上限（ReDIVA TASK_STAGE_STAGE_COUNT）；预加载列表不得超过。
constexpr size_t kTaskStageSlots=37;

struct RemapRequest {
    std::vector<int32_t> fieldStages;  // 每个 field 的 stage_index（-1 表示无舞台）
    std::vector<int32_t> loadIndices;  // pv_game 收集到的 stage_indices（已排序去重）
    int32_t target=-1;
    SwapScope scope=SwapScope::All;
    bool keepReplacedLoaded=false;     // 被替换的原舞台是否仍预加载（不屏蔽场景 Auth3D 时需要其对象集）
    bool keepOriginalItems=true;       // 保留原曲道具（HRC 与已知舞台内嵌道具需要保留对应对象集）
    // 按源舞台逐个映射：源舞台 → 目标舞台（目标 <0 表示该源舞台保持原样）；优先于 target/scope。
    std::map<int32_t,int32_t> perSource;
    // 播中热切候选池（按优先级）：只追加预加载，不改 field；总数受 maxLoaded 限制。
    std::vector<int32_t> extraPreload;
    size_t maxLoaded=kTaskStageSlots;
};

struct RemapPlan {
    bool changed=false;
    std::vector<int32_t> fieldStages;   // 改写后的每 field stage_index
    std::vector<uint8_t> fieldReplaced; // 每 field 是否被替换
    std::vector<int32_t> loadIndices;   // 改写后的预加载列表（已排序去重）
    std::vector<int32_t> replacedStages; // 被替换掉的原舞台（排序去重）
    std::vector<int32_t> propObjsetStages; // 为保留原曲舞台内嵌道具而额外保留预加载的原舞台
    std::vector<int32_t> targets;       // 实际用到的替换目标舞台（排序去重）
    std::vector<int32_t> poolStages;    // 因热切候选而追加预加载的舞台（按请求顺序）
};

// 2D 背景舞台（spr_set_back 用的 STGAETBACK）不参与替换。
bool IsAet2dBackStage(std::string_view stageName);
// 原曲道具类 Auth3D（虽以 STG 开头，但在 keepOriginalItems 开启时应保留）：
// 1. STG*_HRC_*（驱动 STGPVnnnHRC 道具/互动角色对象集，如麦克风、吉他、手杖、小初音）；
// 2. 已知打包在原舞台对象集中的手持道具 Auth3D（如 F2nd PV028 双葱 STGPV711S01_EFF_105）。
bool IsOriginalPropAuth3dName(std::string_view auth3dName);
// 该原舞台对象集中是否包含已知角色手持道具（需在 TaskStage 中保留对象集，但绝不切换显示原舞台）。
bool StageHasEmbeddedPropObjset(std::string_view stageName);
// 绑定旧舞台的场景 Auth3D：STG 前缀（STGPV/STGD2PV/STGNS/STGD2NS 等）。
// CAMPV（镜头）、ITMPV（道具）、EFFCHRPV（角色特效）不属于场景 Auth3D，绝不屏蔽。
// keepOriginalItems 为真时，同时保留 IsOriginalPropAuth3dName 命中的原曲道具 Auth3D。
bool IsSceneAuth3dName(std::string_view auth3dName,bool keepOriginalItems=false);
// 出现次数最多的 3D 舞台（排除 -1 与 STGAETBACK）；无则返回 -1。
int32_t FindMainStage(const std::vector<int32_t>& fieldStages,const StageNameFn& name);

RemapPlan PlanRemap(const RemapRequest& request,const StageNameFn& name);

// 本曲按首次出现顺序排列的 3D 源舞台（排除 -1 与 STGAETBACK），供“逐个映射”列出“主舞台 / 舞台 2 …”。
std::vector<int32_t> DistinctSourceStages(const std::vector<int32_t>& fieldStages,const StageNameFn& name);

// 播中热切：hotStage>=0 时把原曲每个 3D 舞台场（非空、非 2D 背景）都显示为 hotStage，
// 与原曲舞台相同的场不算替换；hotStage<0 时恢复播前计划。
struct HotSwitchFields {
    std::vector<int32_t> fieldStages;
    std::vector<uint8_t> fieldReplaced;
};
HotSwitchFields PlanHotSwitch(const std::vector<int32_t>& originalStages,const std::vector<int32_t>& plannedStages,
                              const std::vector<uint8_t>& plannedReplaced,int32_t hotStage,const StageNameFn& name);

// 从候选（收藏顺序）中取前 maxCount 个有效、未重复的舞台作为热切预加载池。
std::vector<int32_t> SelectHotPool(const std::vector<int32_t>& candidates,size_t maxCount);

// 目标舞台的常驻场景/灯光 Auth3D 挑选（用于修复仅靠静态 stage_data 时地板/天空/灯光缺失的舞台，如 STGPV239S01）。
struct StageFieldAuthSample {
    std::vector<std::string> auth3dNames;
    std::string lightName;
};

struct TargetStageAuthPlan {
    std::vector<std::string> sceneNames; // 常驻场景 Auth3D（出现率 >= 60%，排除 _HRC_ 与 _LT_）
    std::string lightName;               // 常驻灯光 Auth3D（出现率 >= 50% 的最高频项；允许为空）
};

// 从目标舞台在源歌曲各场次中的 Auth3D 使用记录中，筛选常驻场景与灯光 Auth3D。
TargetStageAuthPlan SelectTargetStageAuth3d(std::string_view targetStageName,
                                            const std::vector<StageFieldAuthSample>& samples,
                                            bool includeLight);

}
