// 舞台替换决策与设置解析的单元测试（自动回归，不代表实机通过）。
#include "settings.h"
#include "stage_policy.h"
#include <cstdio>
#include <map>

using namespace diva::stageswap;

static int g_failed=0;
#define CHECK(cond) do { if(!(cond)) { std::printf("失败 %s:%d  %s\n",__FILE__,__LINE__,#cond); ++g_failed; } } while(0)

static const std::map<int32_t,std::string> kNames{
    {0,"STGTST"},{10,"STGPV045"},{11,"STGPV045S01"},{20,"STGD2NS050"},{30,"STGAETBACK"},{40,"STGNS001"},{50,"STGPV238S01"},
    {711,"STGPV711S01"},{624,"STGPV624S01"}};
static std::string Name(int32_t i) { auto it=kNames.find(i); return it==kNames.end()?std::string():it->second; }

int main() {
    // 名字分类
    CHECK(IsSceneAuth3dName("STGPV045S01_EFF_001"));
    CHECK(IsSceneAuth3dName("STGD2PV045S01_EFF_001"));
    CHECK(IsSceneAuth3dName("STGPV711S01_EFF_103",true));
    CHECK(IsSceneAuth3dName("STGPV711S01_EFF_005",true));
    CHECK(IsSceneAuth3dName("STGPV711S01_HRC_201",false));
    CHECK(!IsSceneAuth3dName("STGPV711S01_HRC_201",true));
    CHECK(!IsSceneAuth3dName("STGPV705S01_HRC_001",true));
    CHECK(IsSceneAuth3dName("STGPV711S01_EFF_105",false));
    CHECK(!IsSceneAuth3dName("STGPV711S01_EFF_105",true));
    CHECK(StageHasEmbeddedPropObjset("STGPV711S01"));
    CHECK(!StageHasEmbeddedPropObjset("STGPV624S01"));
    CHECK(!IsSceneAuth3dName("CAMPV045_BASE"));
    CHECK(!IsSceneAuth3dName("ITMPV045_MIK_001"));
    CHECK(!IsSceneAuth3dName("EFFCHRPV244_KAI_001"));
    CHECK(IsAet2dBackStage("STGAETBACK"));

    // 全部替换：-1 与 2D 背景保留
    {
        RemapRequest r;
        r.fieldStages={-1,20,20,30,11,20};
        r.loadIndices={11,20,30};
        r.target=40;
        auto p=PlanRemap(r,Name);
        CHECK(p.changed);
        CHECK((p.fieldStages==std::vector<int32_t>{-1,40,40,30,40,40}));
        CHECK((p.fieldReplaced==std::vector<uint8_t>{0,1,1,0,1,1}));
        CHECK((p.replacedStages==std::vector<int32_t>{11,20}));
        CHECK((p.loadIndices==std::vector<int32_t>{30,40}));
    }
    // F2nd PV028（STGPV711S01）：保留原曲道具时保留原舞台对象集预加载（供 EFF_105 双葱），但不保留普通原舞台
    {
        RemapRequest r;
        r.fieldStages={-1,711,711};
        r.loadIndices={711};
        r.target=624;
        r.keepReplacedLoaded=false;
        r.keepOriginalItems=true;
        auto p=PlanRemap(r,Name);
        CHECK(p.changed);
        CHECK((p.fieldStages==std::vector<int32_t>{-1,624,624}));
        CHECK((p.loadIndices==std::vector<int32_t>{624,711}));
        CHECK((p.propObjsetStages==std::vector<int32_t>{711}));

        r.keepOriginalItems=false;
        auto p2=PlanRemap(r,Name);
        CHECK((p2.loadIndices==std::vector<int32_t>{624}));
        CHECK(p2.propObjsetStages.empty());
    }
    // 目标舞台常驻 Auth3D 挑选（模拟 PV239 机场：EFF_001/LT_001 常驻，一次性特效过滤，HRC 过滤）
    {
        std::vector<StageFieldAuthSample> samples{
            {{"STGPV239S01_EFF_001","STGPV239S01_HRC_001","STGPV239S01_EFF_009"},"STGPV239S01_EFF_LT_001"},
            {{"STGPV239S01_EFF_001","STGPV239S01_HRC_001"},"STGPV239S01_EFF_LT_001"},
            {{"STGPV239S01_EFF_001"},"STGPV239S01_EFF_LT_001"},
            {{"STGPV239S01_EFF_001"},"STGPV239S01_EFF_LT_001"},
            {{"STGPV239S01_EFF_001"},""},
        };
        const auto plan=SelectTargetStageAuth3d("STGPV239S01",samples,true);
        CHECK((plan.sceneNames==std::vector<std::string>{"STGPV239S01_EFF_001"}));
        CHECK(plan.lightName=="STGPV239S01_EFF_LT_001");
        const auto noLight=SelectTargetStageAuth3d("STGPV239S01",samples,false);
        CHECK((noLight.sceneNames==std::vector<std::string>{"STGPV239S01_EFF_001"}));
        CHECK(noLight.lightName.empty());
    }
    // 多阶段 EFF 兜底 + 变体舞台后缀（模拟 PV037《初恋终结之时》STGD2PV037S01 与 STGD2PV037S01_SNOW）
    {
        std::vector<StageFieldAuthSample> multiPhase{
            {{"STGD2PV037S01_EFF_002"},""},
            {{"STGD2PV037S01_EFF_002"},""},
            {{"STGD2PV037S01_EFF_004"},""},
            {{"STGD2PV037S01_EFF_006"},""},
            {{"STGD2PV037S01_EFF_011"},""},
        };
        const auto p1=SelectTargetStageAuth3d("STGD2PV037S01",multiPhase,true);
        CHECK((p1.sceneNames==std::vector<std::string>{"STGD2PV037S01_EFF_002"}));
        const auto p2=SelectTargetStageAuth3d("STGD2PV037S01_SNOW",multiPhase,true);
        CHECK((p2.sceneNames==std::vector<std::string>{"STGD2PV037S01_EFF_002"}));
    }
    // 保留原舞台预加载
    {
        RemapRequest r;
        r.fieldStages={-1,20,20};
        r.loadIndices={11,20};
        r.target=40;
        r.keepReplacedLoaded=true;
        auto p=PlanRemap(r,Name);
        CHECK((p.loadIndices==std::vector<int32_t>{11,20,40}));
    }
    // 仅主舞台
    {
        RemapRequest r;
        r.fieldStages={-1,20,20,11,20};
        r.loadIndices={11,20};
        r.target=40;
        r.scope=SwapScope::Main;
        auto p=PlanRemap(r,Name);
        CHECK((p.fieldStages==std::vector<int32_t>{-1,40,40,11,40}));
        CHECK((p.loadIndices==std::vector<int32_t>{11,40}));
        CHECK(FindMainStage(r.fieldStages,Name)==20);
    }
    // 目标与原舞台相同：标记为替换场（用于光照），但预加载不变
    {
        RemapRequest r;
        r.fieldStages={-1,20};
        r.loadIndices={20};
        r.target=20;
        auto p=PlanRemap(r,Name);
        CHECK(!p.changed);
        CHECK((p.fieldReplaced==std::vector<uint8_t>{0,1}));
    }
    // 无目标
    {
        RemapRequest r;
        r.fieldStages={20};
        r.loadIndices={20};
        auto p=PlanRemap(r,Name);
        CHECK(!p.changed);
        CHECK((p.fieldReplaced==std::vector<uint8_t>{0}));
    }
    // 设置解析
    {
        auto s=ParseSettings("\xEF\xBB\xBF; 注释\nenabled = true\ntarget_stage = stgns001 ; 行尾注释\nscope=main\nlighting = original\n"
                             "hide_scene_auth3d=false\npv.45 = STGPV238S01\npv.46 = none\n");
        CHECK(s.enabled);
        CHECK(s.targetStage=="STGNS001");
        CHECK(s.scope==SwapScope::Main);
        CHECK(s.lighting==LightingMode::Original);
        CHECK(!s.hideSceneAuth3d);
        CHECK(s.hideLightAuth3d);
        CHECK(ResolveTargetStage(s,45)=="STGPV238S01");
        CHECK(ResolveTargetStage(s,46).empty());
        CHECK(ResolveTargetStage(s,1)=="STGNS001");
        s.enabled=false;
        CHECK(ResolveTargetStage(s,45).empty());
    }
    // 槽位绑定优先级与云存档映射往返
    {
        auto s=ParseSettings(
            "enabled = true\n"
            "target_stage = STGNS001\n"
            "shared.D = STGPV239S01,main\n"
            "pv.28 = STGPV624S01,all\n"
            "pv.28.song.2 = STGD2PV037S01_SNOW,main\n"
            "pv.28.shared.D = none\n");
        CHECK(CountConfiguredOverrides(s)==4);
        // 1. 单曲+当前槽位专属优先于单曲通用
        auto r1=ResolveTarget(s,28,SlotRef{SlotKind::Song,1});
        CHECK(r1.stage=="STGD2PV037S01_SNOW" && r1.scope==SwapScope::Main && r1.fromSong && r1.fromSlot);
        // 2. 单曲+槽位设为 none 明确恢复原舞台
        auto r2=ResolveTarget(s,28,SlotRef{SlotKind::Shared,3});
        CHECK(r2.stage.empty() && r2.fromSong && r2.fromSlot);
        // 3. 单曲其他槽位回落单曲通用
        auto r3=ResolveTarget(s,28,SlotRef{SlotKind::Song,0});
        CHECK(r3.stage=="STGPV624S01" && r3.fromSong && !r3.fromSlot);
        // 4. 无单曲设置的歌曲命中全局全曲槽位 D
        auto r4=ResolveTarget(s,99,SlotRef{SlotKind::Shared,3});
        CHECK(r4.stage=="STGPV239S01" && r4.scope==SwapScope::Main && !r4.fromSong && r4.fromSlot);
        // 5. 其他槽位回落全局目标
        auto r5=ResolveTarget(s,99,SlotRef{SlotKind::Shared,0});
        CHECK(r5.stage=="STGNS001" && !r5.fromSong && !r5.fromSlot);
        // 6. 云存档映射文本往返无损
        const std::string cloudText=FormatMappingsText(s);
        const auto s2=ParseSettings(cloudText);
        CHECK(s2.targetStage==s.targetStage);
        CHECK(s2.perPv==s.perPv);
        CHECK(s2.perPvSlot==s.perPvSlot);
        CHECK(s2.perSharedSlot==s.perSharedSlot);
    }
    // ---- 二期 M3：逐个映射 ----
    {
        RemapRequest r;
        r.fieldStages={-1,11,11,20,30,11};
        r.loadIndices={11,20,30};
        r.perSource={{11,40},{20,-1}};
        const auto p=PlanRemap(r,Name);
        CHECK(p.changed);
        CHECK((p.fieldStages==std::vector<int32_t>{-1,40,40,20,30,40}));
        CHECK((p.fieldReplaced==std::vector<uint8_t>{0,1,1,0,0,1}));
        CHECK((p.targets==std::vector<int32_t>{40}));
        CHECK((p.loadIndices==std::vector<int32_t>{20,30,40}));
        CHECK((p.replacedStages==std::vector<int32_t>{11}));
    }
    {
        // 逐个映射优先于整首目标；未映射的源舞台走整首目标；映射到自身 = 保持原样
        RemapRequest r;
        r.fieldStages={11,20,50};
        r.loadIndices={11,20,50};
        r.target=40;
        r.perSource={{11,11},{20,50}};
        const auto p=PlanRemap(r,Name);
        CHECK((p.fieldStages==std::vector<int32_t>{11,50,40}));
        CHECK((p.fieldReplaced==std::vector<uint8_t>{0,1,1}));
        CHECK((p.targets==std::vector<int32_t>{40,50}));
        CHECK((p.loadIndices==std::vector<int32_t>{11,40,50}));
    }
    {
        // 逐个映射 + 主舞台范围：主舞台判定只影响整首目标
        RemapRequest r;
        r.fieldStages={11,11,20};
        r.loadIndices={11,20};
        r.target=40;
        r.scope=SwapScope::Main;
        r.perSource={{20,50}};
        const auto p=PlanRemap(r,Name);
        CHECK((p.fieldStages==std::vector<int32_t>{40,40,50}));
    }
    CHECK((DistinctSourceStages({-1,20,30,11,20,11},Name)==std::vector<int32_t>{20,11}));

    // ---- 二期 M3：热切预加载池 ----
    {
        RemapRequest r;
        r.fieldStages={11,11};
        r.loadIndices={11};
        r.extraPreload={50,11,30,40,50};
        const auto p=PlanRemap(r,Name);
        CHECK(p.changed);
        CHECK((p.fieldStages==r.fieldStages));
        CHECK((p.poolStages==std::vector<int32_t>{50,40}));   // 已加载与 2D 背景跳过、去重
        CHECK((p.loadIndices==std::vector<int32_t>{11,40,50}));
    }
    {
        // 槽位上限
        RemapRequest r;
        r.fieldStages={11};
        r.loadIndices={11};
        r.target=40;
        r.extraPreload={50,20};
        r.maxLoaded=2;
        const auto p=PlanRemap(r,Name);
        CHECK((p.loadIndices==std::vector<int32_t>{40,50}));
        CHECK((p.poolStages==std::vector<int32_t>{50}));
    }
    {
        // 无替换也无池：不改动
        RemapRequest r;
        r.fieldStages={11};
        r.loadIndices={11};
        CHECK(!PlanRemap(r,Name).changed);
    }
    {
        const std::vector<int32_t> orig{-1,11,20,30};
        const std::vector<int32_t> planned{-1,40,20,30};
        const std::vector<uint8_t> rep{0,1,0,0};
        const auto back=PlanHotSwitch(orig,planned,rep,-1,Name);
        CHECK(back.fieldStages==planned && back.fieldReplaced==rep);
        const auto hot=PlanHotSwitch(orig,planned,rep,20,Name);
        CHECK((hot.fieldStages==std::vector<int32_t>{-1,20,20,30}));
        CHECK((hot.fieldReplaced==std::vector<uint8_t>{0,1,0,0}));
        const auto toOrig=PlanHotSwitch(orig,planned,rep,11,Name);
        CHECK((toOrig.fieldStages==std::vector<int32_t>{-1,11,11,30}));
        CHECK((toOrig.fieldReplaced==std::vector<uint8_t>{0,0,1,0}));
    }
    CHECK((SelectHotPool({5,-1,5,7,9,11},3)==std::vector<int32_t>{5,7,9}));
    CHECK(SelectHotPool({5,7},0).empty());

    if(g_failed) { std::printf("共 %d 项失败\n",g_failed); return 1; }
    std::printf("全部通过\n");
    return 0;
}
