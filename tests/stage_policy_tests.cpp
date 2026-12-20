// 舞台替换决策与设置解析的单元测试（自动回归，不代表实机通过）。
#include "auth3d_adapter.h"
#include "settings.h"
#include "stage_policy.h"
#include <cmath>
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
    // 同曲跨子舞台共享总控 Auth3D（如 STGPV612S03 共用 STGPV612S01_EFF_SI_001）
    {
        std::vector<StageFieldAuthSample> pv612s03{
            {{"STGPV612S01_EFF_SI_001","STGPV612S01_HRC_001"},"STGPV612S03_EFF_LT_055"},
            {{"STGPV612S01_EFF_SI_001"},"STGPV612S03_EFF_LT_055"},
            {{"STGPV612S01_EFF_SI_001"},"STGPV612S03_EFF_LT_055"},
            {{"STGPV612S01_EFF_SI_002"},"STGPV612S03_EFF_LT_055"},
        };
        const auto p=SelectTargetStageAuth3d("STGPV612S03",pv612s03,true);
        CHECK((p.sceneNames==std::vector<std::string>{"STGPV612S01_EFF_SI_001"}));
        CHECK(p.lightName=="STGPV612S03_EFF_LT_055");
    }
    // 舞台前缀提取与携带 Auth3D 显隐修补决策
    {
        CHECK(ExtractStagePrefix("STGPV612S01_EFF_SKY01")=="STGPV612S01");
        CHECK(ExtractStagePrefix("STGD2PV061S02_EFF_002")=="STGD2PV061S02");
        CHECK(ExtractStagePrefix("STGNS001_EFF_001")=="STGNS001");
        CHECK(ExtractStagePrefix("STGD2NS065_EFF_001")=="STGD2NS065");
        CHECK(ExtractStagePrefix("STGPV10028S01_EFF_SKY")=="STGPV10028S01");
        CHECK(ExtractStagePrefix("NULL").empty());

        // 模拟 STGPV612S01_EFF_SI_001 多舞台总控场景（S01 天空/海面/短暂花朵 + S03 天空/海面）
        std::vector<SceneObjectVisInfo> si612;
        auto mkObj=[](const char* uid,std::vector<VisKey> ks,float maxF=11470.0f) {
            SceneObjectVisInfo o;
            o.uidName=uid;
            o.fcurveType=4;
            o.maxFrame=maxF;
            o.keys=std::move(ks);
            return o;
        };
        si612.push_back(mkObj("STGPV612S01_EFF_SKY01",{{0,1},{3762,0},{4022,1},{4246,0},{4682,1},{5122,0},{5356,1},{5716,0},{7194,1},{9472,0},{10386,1},{10586,0}}));
        si612.push_back(mkObj("STGPV612S01_EFF_SEA",{{0,0},{2172,1},{3762,0},{4022,1},{4246,0},{4682,1},{5122,0},{5356,1},{5716,0},{7194,1},{9472,0},{10386,1},{10586,0}}));
        si612.push_back(mkObj("STGPV612S01_EFF_FLOWER",{{0,0},{5356,1},{5716,0}}));
        si612.push_back(mkObj("STGPV612S03_EFF_SKY01",{{0,0},{3762,1},{4022,0},{4246,1},{4682,0},{5122,1},{5356,0},{6732,1},{7194,0},{9472,1},{10386,0},{10586,1}}));
        si612.push_back(mkObj("STGPV612S03_EFF_SEA",{{0,0},{3762,1},{4022,0},{4246,1},{4682,0},{5122,1},{5356,0},{6732,1},{7194,0},{9472,1},{10386,0},{10586,1}}));
        si612.push_back(mkObj("STGPV612S04_EFF_RIVER",{{5715,0},{5716,1},{6500,0}}));
        si612.push_back(mkObj("STGPV612S02_EFF_BURANKO",{{2827,0},{2828,1},{3222,0},{6500,1},{6732,0}}));

        // 目标 STGPV612S01：S01 天空与海面常驻可见，短暂花朵保留动画，S02/S03/S04 隐藏
        const auto ovS01=PlanCarriedSceneVisibility("STGPV612S01",si612);
        CHECK(ovS01[0]==VisOverride::ForceVisible);
        CHECK(ovS01[1]==VisOverride::ForceVisible);
        CHECK(ovS01[2]==VisOverride::Keep);
        CHECK(ovS01[3]==VisOverride::ForceHidden);
        CHECK(ovS01[4]==VisOverride::ForceHidden);
        CHECK(ovS01[5]==VisOverride::ForceHidden);
        CHECK(ovS01[6]==VisOverride::ForceHidden);

        // 目标 STGPV612S03：S03 天空与海面常驻可见（第 0 帧即亮），S01/S02/S04 隐藏
        const auto ovS03=PlanCarriedSceneVisibility("STGPV612S03",si612);
        CHECK(ovS03[0]==VisOverride::ForceHidden);
        CHECK(ovS03[1]==VisOverride::ForceHidden);
        CHECK(ovS03[2]==VisOverride::ForceHidden);
        CHECK(ovS03[3]==VisOverride::ForceVisible);
        CHECK(ovS03[4]==VisOverride::ForceVisible);
        CHECK(ovS03[5]==VisOverride::ForceHidden);
        CHECK(ovS03[6]==VisOverride::ForceHidden);

        // 单舞台互补双天空（如 STGPV642S01 SKY_A + SKY_B，无黑天缺口）：不得强改
        std::vector<SceneObjectVisInfo> dualSky;
        dualSky.push_back(mkObj("STGPV642S01_EFF_SKY_A",{{0,1},{1200,0},{4030,1},{4350,0}},5151.0f));
        dualSky.push_back(mkObj("STGPV642S01_EFF_SKY_B",{{0,0},{1200,1},{4030,0},{4350,1}},5151.0f));
        const auto ovDual=PlanCarriedSceneVisibility("STGPV642S01",dualSky);
        CHECK(ovDual[0]==VisOverride::Keep && ovDual[1]==VisOverride::Keep);

        // 单舞台天空黑洞兜底 + 父 NULL 节点穿透置可见
        std::vector<SceneObjectVisInfo> singleGap;
        SceneObjectVisInfo parentNull=mkObj("NULL",{{0,1},{500,0}},1000.0f);
        parentNull.name="OBJ_NULL__SKY_ROOT";
        SceneObjectVisInfo skyChild=mkObj("STGPV999S01_EFF_SKY01",{{0,1},{500,0}},1000.0f);
        skyChild.parentName="OBJ_NULL__SKY_ROOT";
        singleGap.push_back(parentNull);
        singleGap.push_back(skyChild);
        const auto ovGap=PlanCarriedSceneVisibility("STGPV999S01",singleGap);
        CHECK(ovGap[0]==VisOverride::ForceVisible && ovGap[1]==VisOverride::ForceVisible);
    }
    // A3：天空/云层/海面瞬移与猛转平滑（词边界防误伤、mod 2π 过零保护、扣差值展开、CycleOffset 同步、昼夜远移对保护）
    {
        CHECK(IsSkyEnvObjectName("STGPV612S01_EFF_SKY01"));
        CHECK(IsSkyEnvObjectName("STGPV612S01_EFF_SEA"));
        CHECK(IsSkyEnvObjectName("STGPV613S01_EFF_CLOUDE"));
        CHECK(IsSkyEnvObjectName("STGPV242S01_EFF_DOME_REFLECT_000"));
        CHECK(IsSkyEnvObjectName("STGPV740S05_EFF_CUT42_CUT49_CLOUD_A"));
        CHECK(!IsSkyEnvObjectName("STGPV253S06_EFF_FIRE_SKYBLUE"));
        CHECK(!IsSkyEnvObjectName("STGPV253S05_SEARCHLIGHTA3"));
        CHECK(!IsSkyEnvObjectName("STGPV612S01_EFF_SEAT"));

        auto nearEq=[](float a,float b,float eps=1e-3f) { return std::fabs(a-b)<=eps; };

        // 1. STGPV612S01_EFF_SKY01 真实形态：trans.z 开场 -550 随后长期停在 0；rot.y 慢飘 + 单帧猛转(-291.9°) + Linear 外推
        SceneObjectMotionInfo sky612;
        sky612.uidName="STGPV612S01_EFF_SKY01";
        sky612.trans[2].type=3;
        sky612.trans[2].maxFrame=11470.0f;
        sky612.trans[2].keys={
            {299.0f,-550.0f,0.0f,166.667f},
            {300.0f,0.0f,166.667f,0.0f},
            {4891.0f,0.0f,0.0f,-166.667f},
            {4892.0f,-200.0f,-166.667f,0.0f},
            {5121.0f,-200.0f,0.0f,166.667f},
            {5122.0f,0.0f,166.667f,0.0f},
        };
        sky612.rot[1].type=3;
        sky612.rot[1].epTypePost=1; // Linear
        sky612.rot[1].maxFrame=11470.0f;
        sky612.rot[1].keys={
            {0.0f,-0.0279f,0.0f,-0.00006f},
            {3409.0f,-0.2174f,-0.00006f,0.50121f},
            {3410.0f,0.2838f,0.50121f,-0.00006f},
            {10385.0f,-0.1040f,-0.00006f,-5.09499f},
            {10386.0f,-5.1990f,-5.09499f,-0.00006f},
            {11468.0f,-5.2592f,-0.00006f,-0.00006f},
        };
        // 2. 欧拉角纯过零绕圈（359°→1°）不应被误判为瞬转
        SceneObjectMotionInfo wrapSky;
        wrapSky.uidName="STGPV612S01_EFF_CLOUD02";
        wrapSky.rot[1].type=3;
        wrapSky.rot[1].maxFrame=2000.0f;
        wrapSky.rot[1].keys={
            {0.0f,6.2657f,0.0f,0.0f},
            {100.0f,6.2657f,0.0f,0.0f},
            {101.0f,0.0175f,0.0f,0.0f},
            {500.0f,0.1000f,0.0f,0.0f},
        };
        // 3. CycleOffset 云层带单帧跳变：须同步更新 valueDelta
        SceneObjectMotionInfo cycleCloud;
        cycleCloud.uidName="STGPV612S01_EFF_CLOUD_CYC";
        cycleCloud.rot[2].type=3;
        cycleCloud.rot[2].epTypePre=3;
        cycleCloud.rot[2].epTypePost=3;
        cycleCloud.rot[2].maxFrame=1000.0f;
        cycleCloud.rot[2].keys={
            {0.0f,0.0f,0.0f,0.001f},
            {100.0f,0.1f,0.001f,2.0f},
            {101.0f,2.1f,2.0f,0.001f},
            {201.0f,2.2f,0.001f,0.001f},
        };
        // 4. 误名烟花与被 A2 隐藏的异舞台天空：不得修补
        SceneObjectMotionInfo firework;
        firework.uidName="STGPV612S01_EFF_FIRE_SKYBLUE";
        firework.trans[0].type=3;
        firework.trans[0].keys={{0.0f,0.0f,0,0},{1.0f,50.0f,0,0}};
        SceneObjectMotionInfo foreignSky;
        foreignSky.uidName="STGPV612S03_EFF_SKY01";
        foreignSky.trans[0].type=3;
        foreignSky.trans[0].keys={{0.0f,0.0f,0,0},{1.0f,500.0f,0,0}};

        const std::vector<SceneObjectMotionInfo> objs{sky612,wrapSky,cycleCloud,firework,foreignSky};
        const std::vector<VisOverride> vis{VisOverride::ForceVisible,VisOverride::Keep,VisOverride::Keep,VisOverride::Keep,VisOverride::ForceHidden};
        const auto mp=PlanCarriedSceneMotionSmoothing("STGPV612S01",objs,vis);

        CHECK(mp[0].trans[2].kind==TrackPatchKind::SetStatic);
        CHECK(nearEq(mp[0].trans[2].staticValue,0.0f));
        CHECK(mp[0].rot[1].kind==TrackPatchKind::ReplaceKeys);
        CHECK(mp[0].rot[1].keys.size()==6);
        CHECK(nearEq(mp[0].rot[1].keys[1].value,-0.2174f));
        CHECK(nearEq(mp[0].rot[1].keys[2].value,-0.2174f));
        CHECK(nearEq(mp[0].rot[1].keys[1].rSlope,0.0f));
        CHECK(nearEq(mp[0].rot[1].keys[2].lSlope,0.0f));
        CHECK(nearEq(mp[0].rot[1].keys[3].value,-0.6052f));
        CHECK(nearEq(mp[0].rot[1].keys[4].value,-0.6052f));
        CHECK(nearEq(mp[0].rot[1].keys[5].value,-0.6654f));
        CHECK(nearEq(mp[0].rot[1].keys[5].rSlope,-0.00006f));

        CHECK(!mp[1].Any());
        CHECK(mp[2].rot[2].kind==TrackPatchKind::ReplaceKeys);
        CHECK(mp[2].rot[2].updateValueDelta);
        CHECK(nearEq(mp[2].rot[2].newValueDelta,0.2f));
        CHECK(!mp[3].Any());
        CHECK(!mp[4].Any());

        // 5. 成对昼夜远移天空（STGPV238S01_SKY_DAY3/NIGHT3 在 0↔500m 互补切换）：trans.y 必须跳过保护
        SceneObjectMotionInfo daySky,nightSky;
        daySky.uidName="STGPV238S01_SKY_DAY3";
        daySky.trans[1].type=2;
        daySky.trans[1].maxFrame=10000.0f;
        daySky.trans[1].keys={{0.0f,0.0f,0,0},{8350.0f,0.0f,0,0},{8350.0f,500.0f,0,0}};
        nightSky.uidName="STGPV238S01_SKY_NIGHT3";
        nightSky.trans[1].type=2;
        nightSky.trans[1].maxFrame=10000.0f;
        nightSky.trans[1].keys={{0.0f,500.0f,0,0},{8566.0f,500.0f,0,0},{8566.0f,0.0f,0,0}};
        const auto mpPair=PlanCarriedSceneMotionSmoothing("STGPV238S01",{daySky,nightSky},{VisOverride::Keep,VisOverride::Keep});
        CHECK(!mpPair[0].Any() && !mpPair[1].Any());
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
    // 独立舞台槽位（每曲 1..5 / [原] / 全局 G1..G5）与云存档往返
    {
        auto s=ParseSettings(
            "enabled = true\n"
            "target_stage = STGNS001\n"
            "global.slot.1.name = Night\n"
            "global.slot.1.stage = STGPV239S01,main\n"
            "pv.28.active = slot.2\n"
            "pv.28.slot.1.stage = STGPV624S01,all\n"
            "pv.28.slot.2.name = Snow\n"
            "pv.28.slot.2.stage = STGD2PV037S01_SNOW,main\n"
            "pv.28.slot.2.source.STGPV028 = STGNS002\n"
            "pv.99.active = global.1\n"
            "pv.100.active = orig\n");
        CHECK(CountConfiguredOverrides(s)==2);
        // 1. PV28 激活槽位 2（带自定义名 + 逐条映射）
        auto r1=ResolveTarget(s,28);
        CHECK(r1.stage=="STGD2PV037S01_SNOW" && r1.scope==SwapScope::Main && r1.fromSong && r1.fromSlot);
        CHECK(r1.matchedSlot==(StageSlotRef{StageSlotKind::Song,1}) && r1.slotName=="Snow");
        CHECK(SourceMappingsFor(s,28).size()==1 && SourceMappingsFor(s,28)[0].second=="STGNS002");
        // 2. PV99 激活全局槽位 G1
        auto r2=ResolveTarget(s,99);
        CHECK(r2.stage=="STGPV239S01" && r2.scope==SwapScope::Main && !r2.fromSong && r2.fromSlot);
        CHECK(r2.matchedSlot==(StageSlotRef{StageSlotKind::Global,0}) && r2.slotName=="Night");
        // 3. PV100 显式停在 [原]：不替换，也不回落全局目标
        auto r3=ResolveTarget(s,100);
        CHECK(r3.stage.empty() && r3.fromSong && r3.matchedSlot.kind==StageSlotKind::Orig);
        // 4. 无配置的歌曲回落兜底 target_stage
        auto r4=ResolveTarget(s,101);
        CHECK(r4.stage=="STGNS001" && !r4.fromSong && !r4.fromSlot);
        // 5. 云存档映射文本往返无损
        const std::string cloudText=FormatMappingsText(s);
        const auto s2=ParseSettings(cloudText);
        CHECK(s2.targetStage==s.targetStage);
        CHECK(s2.globalSlots==s.globalSlots);
        CHECK(s2.songSlots==s.songSlots);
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

    // ---- < / > 槽位步进队列：原舞台 -> 本曲槽位 -> 全部全局槽位（首尾循环） ----
    {
        SwapSettings empty;
        const auto order=BuildSlotStepOrder(empty,415);
        CHECK(order.size()==static_cast<size_t>(1+kMaxGlobalStageSlots));
        CHECK((order.front()==StageSlotRef{StageSlotKind::Orig,0}));
        CHECK((order[1]==StageSlotRef{StageSlotKind::Global,0}));
        CHECK((order.back()==StageSlotRef{StageSlotKind::Global,kMaxGlobalStageSlots-1}));
        CHECK((StepStageSlot(empty,415,{StageSlotKind::Orig,0},1)==StageSlotRef{StageSlotKind::Global,0}));
        CHECK((StepStageSlot(empty,415,{StageSlotKind::Orig,0},-1)==StageSlotRef{StageSlotKind::Global,kMaxGlobalStageSlots-1}));
        CHECK((StepStageSlot(empty,415,{StageSlotKind::Global,kMaxGlobalStageSlots-1},1)==StageSlotRef{StageSlotKind::Orig,0}));
        CHECK((StepStageSlot(empty,415,{StageSlotKind::Global,2},0)==StageSlotRef{StageSlotKind::Global,2}));
    }
    {
        SwapSettings s;
        s.songSlots[415].slots.resize(2);
        s.globalSlots.resize(1); // 即使仅配置/扩容了 1 个全局槽位，步进仍覆盖全部 G1..G5
        s.globalSlots[0].stage="STGPV001";
        const auto order=BuildSlotStepOrder(s,415);
        CHECK(order.size()==static_cast<size_t>(1+2+kMaxGlobalStageSlots));
        CHECK((order[0]==StageSlotRef{StageSlotKind::Orig,0}));
        CHECK((order[1]==StageSlotRef{StageSlotKind::Song,0}));
        CHECK((order[2]==StageSlotRef{StageSlotKind::Song,1}));
        CHECK((order[3]==StageSlotRef{StageSlotKind::Global,0}));
        CHECK((order[4]==StageSlotRef{StageSlotKind::Global,1}));
        CHECK((order.back()==StageSlotRef{StageSlotKind::Global,kMaxGlobalStageSlots-1}));
        // 从最后一个本曲槽位按 > 应直接进入全局 G1，再按 > 进入 G2
        CHECK((StepStageSlot(s,415,{StageSlotKind::Song,1},1)==StageSlotRef{StageSlotKind::Global,0}));
        CHECK((StepStageSlot(s,415,{StageSlotKind::Global,0},1)==StageSlotRef{StageSlotKind::Global,1}));
        // 从全局 G1 按 < 应回到最后一个本曲槽位
        CHECK((StepStageSlot(s,415,{StageSlotKind::Global,0},-1)==StageSlotRef{StageSlotKind::Song,1}));
    }
    // ---- 方案 B：全局槽位开启时强覆盖所有曲目，关闭后自动恢复各曲独立槽位 ----
    {
        SwapSettings s;
        s.activeGlobalSlot=0;
        s.globalSlots.resize(1);
        s.globalSlots[0].stage="STGPV080";
        s.songSlots[100].slots.resize(1);
        s.songSlots[100].slots[0].stage="STGPV020";
        s.songSlots[100].slots[0].perSource["STGPV100"]="STGPV030";
        s.songSlots[100].active={StageSlotKind::Song,0};
        // 未设单曲槽位的曲目（PV366）与已设单曲槽位的曲目（PV100）均走全局 G1，且不泄漏单曲逐舞台映射
        CHECK((ActiveStageSlotFor(s,366)==StageSlotRef{StageSlotKind::Global,0}));
        CHECK(ResolveTarget(s,366).stage=="STGPV080");
        CHECK((ActiveStageSlotFor(s,100)==StageSlotRef{StageSlotKind::Global,0}));
        CHECK(ResolveTarget(s,100).stage=="STGPV080");
        CHECK(SourceMappingsFor(s,100).empty());
        // 往返序列化后 global.active 保持不变
        const SwapSettings parsed=ParseSettings(FormatMappingsText(s));
        CHECK(parsed.activeGlobalSlot==0);
        CHECK((ActiveStageSlotFor(parsed,366)==StageSlotRef{StageSlotKind::Global,0}));
        CHECK(ResolveTarget(parsed,100).stage=="STGPV080");
        // 关闭全局覆盖后：PV100 恢复自身槽位 1 与逐舞台映射，PV366 回到原舞台
        s.activeGlobalSlot=-1;
        CHECK((ActiveStageSlotFor(s,100)==StageSlotRef{StageSlotKind::Song,0}));
        CHECK(ResolveTarget(s,100).stage=="STGPV020");
        CHECK(SourceMappingsFor(s,100).size()==1);
        CHECK((ActiveStageSlotFor(s,366)==StageSlotRef{StageSlotKind::Orig,0}));
        CHECK(ResolveTarget(s,366).stage.empty());
    }

    if(g_failed) { std::printf("共 %d 项失败\n",g_failed); return 1; }
    std::printf("全部通过\n");
    return 0;
}
