#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// 跨曲舞台切换 · Auth3D（A3DA）纯逻辑适配模块（零 Windows / 游戏内存依赖，便于单元测试）。
// 设计文档与 PC 1.03 偏移事实源见 docs/AUTH3D_STAGE_ADAPTATION.md。
namespace diva::stageswap {

// 目标舞台源曲各场次的 Auth3D 使用记录（由运行时只读扫描 pv_db 后传入）。
struct StageFieldAuthSample {
    std::vector<std::string> auth3dNames;
    std::string lightName;
};

struct TargetStageAuthPlan {
    std::vector<std::string> sceneNames; // 常驻场景 Auth3D（覆盖率 >= 60%，排除 _HRC_ 与 _LT_）
    std::string lightName;               // 常驻灯光 Auth3D（覆盖率 >= 50% 的最高频项；允许为空）
};

// 从目标舞台在源歌曲各场次中的 Auth3D 使用记录中，筛选常驻场景与灯光 Auth3D。
// 允许携带同曲子舞台共享的总控场景 Auth3D（如 STGPV612S03 使用 STGPV612S01_EFF_SI_001），
// 配合 PlanCarriedSceneVisibility 按目标舞台名过滤异舞台对象并修补切场隐身缺口。
TargetStageAuthPlan SelectTargetStageAuth3d(std::string_view targetStageName,
                                            const std::vector<StageFieldAuthSample>& samples,
                                            bool includeLight);

// 携带的目标舞台 Auth3D 显隐修正决策：
// 1. 多舞台总控场景（如 STGPV612S01_EFF_SI_001 / STGPV613S01_EFF_SI_000）：
//    - 异舞台对象（uidName 属于其他子舞台）强制隐藏，防止穿帮；
//    - 目标舞台自身主力对象（在目标舞台活跃时段内可见率 >= 50%，且熄灭期多半对应异舞台活跃）强制常驻可见，消除天空/海面/背景周期性变黑。
// 2. 单舞台场景天空缺口兜底：若全部天空对象（_SKY/_DOME）同时隐身 >= 10% 时长，则保留覆盖率最高的一层常驻可见，不影响互补双天空（如 SKY_A+SKY_B）。
struct VisKey {
    float frame=0.0f;
    float value=0.0f;
};

struct SceneObjectVisInfo {
    std::string name;
    std::string uidName;
    std::string parentName;
    int32_t fcurveType=0; // 0=STATIC_0, 1=STATIC_DATA, 2=LINEAR, 3=HERMITE, 4=NO_INTERP
    float staticValue=0.0f;
    float maxFrame=0.0f;
    std::vector<VisKey> keys;
};

enum class VisOverride : uint8_t { Keep=0, ForceVisible=1, ForceHidden=2 };

// 从对象或 Auth3D 名称提取规范化大写舞台前缀（STGPVnnnSmm / STGD2PVnnnSmm / STGNSnnn / STGD2NSnnn），不匹配返回空。
std::string ExtractStagePrefix(std::string_view name);

// 对已加载的携带 Auth3D 场景对象列表计算显隐覆写计划（返回值长度与 objects 相同）。
std::vector<VisOverride> PlanCarriedSceneVisibility(std::string_view targetStageName,
                                                    const std::vector<SceneObjectVisInfo>& objects);

// A3：天空/云层/海面瞬移与猛转平滑（扣差值展开 / 稳态锁定）。
// 仅匹配词边界 SKY / DOME / CLOUD / CLOUDE / SEA（排除 _SKYBLUE 烟花、_SEARCHLIGHT 探照灯等误命中）。
struct FcurveKeyData {
    float frame=0.0f;
    float value=0.0f;
    float lSlope=0.0f;
    float rSlope=0.0f;
};

struct SceneFcurveInfo {
    int32_t type=0;        // 0=STATIC_0, 1=STATIC_DATA, 2=LINEAR, 3=HERMITE, 4=NO_INTERP
    float staticValue=0.0f;
    float maxFrame=0.0f;
    int32_t epTypePre=0;   // 0=Const, 1=Linear, 2=Cycle, 3=CycleOffset
    int32_t epTypePost=0;
    float frameDelta=0.0f;
    float valueDelta=0.0f;
    std::vector<FcurveKeyData> keys;
};

struct SceneObjectMotionInfo {
    std::string name;
    std::string uidName;
    SceneFcurveInfo rot[3];   // rot.x / y / z（弧度）
    SceneFcurveInfo trans[3]; // trans.x / y / z（米）
};

enum class TrackPatchKind : uint8_t {
    None=0,
    SetStatic=1,   // 切换为 STATIC_DATA(staticValue)，不触碰游戏 vector
    ReplaceKeys=2  // 等长原地覆写 KeyData（含切线压平，CycleOffset 时同步更新 valueDelta）
};

struct TrackPatch {
    TrackPatchKind kind=TrackPatchKind::None;
    float staticValue=0.0f;
    bool updateValueDelta=false;
    float newValueDelta=0.0f;
    std::vector<FcurveKeyData> keys;
};

struct ObjectMotionPatch {
    TrackPatch rot[3];
    TrackPatch trans[3];
    bool Any() const {
        for(int a=0;a<3;++a) {
            if(rot[a].kind!=TrackPatchKind::None || trans[a].kind!=TrackPatchKind::None) return true;
        }
        return false;
    }
};

// 词边界判断是否为天空/云/海面环境对象名（SKY/DOME/CLOUD/CLOUDE/SEA，后接结尾、下划线或数字）。
bool IsSkyEnvObjectName(std::string_view name);

// 对携带 Auth3D 中的天空/云/海面目标舞台对象生成运动去跳变修补计划（返回值长度与 objects 相同）。
// - rot：按 mod 2π 识别真瞬转（避开 359°→1° 过零绕圈），原地扣差值展开并压平跳变段切线；
// - trans：识别切镜瞬移，纯阶跃时回落至最长停留稳态值，带缓动时扣差值展开；自动避开成对远移（±400m+）昼夜天空互换。
std::vector<ObjectMotionPatch> PlanCarriedSceneMotionSmoothing(
    std::string_view targetStageName,
    const std::vector<SceneObjectMotionInfo>& objects,
    const std::vector<VisOverride>& visOverrides);

}
