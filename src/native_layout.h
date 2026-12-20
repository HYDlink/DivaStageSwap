#pragma once
#include <cstdint>

// DivaStageSwap 已核查 PC 构建（DivaMegaMix.exe 1.03）的原生地址与内存布局。
// 来源标记：[ReDIVA] 结构语义对照 korenkonder/ReDIVA；[自拟] 按 PC 1.03 反汇编实测命名。
// 证据与反汇编摘录见 docs/RE_PC103_STAGE.md；换构建必须重新核查，构建不符时禁止安装任何原生 Hook。
namespace diva::stageswap::native {

namespace build {
constexpr uint32_t kTimestamp=1666920875;
constexpr uint32_t kImageSize=602353664;
}

namespace rva {
// ---- pv_game 加载与切场 ----
// [ReDIVA] void pv_game::change_field(pv_game*, size_t field, ssize_t dsc_time, ssize_t curr_time)
// 调用点：0x251022（DSC CHANGE_FIELD）、0x262110（开场首场）。
constexpr uintptr_t kPvGameChangeField=0x247D00;
// [ReDIVA] task_stage_info* pv_game::get_stage_info(pv_game*, task_stage_info* out, int32_t stage_index)
// 0x246400 为 jmp 跳转桩，实际函数体在 0xFC760B0。
constexpr uintptr_t kPvGameGetStageInfo=0x246400;
// [ReDIVA] void task_stage_set_stage_indices(const std::vector<int32_t>*)；唯一调用点 0x25ED8B（pv_game 加载 state 6）。
constexpr uintptr_t kTaskStageSetStageIndices=0x5C0C90;
constexpr uintptr_t kTaskStageSetStageIndicesLoaderReturn=0x25ED90;
// [ReDIVA] void task_stage_close()；由 pv_game::unload（0x240F41）调用，用于对称清理目标舞台 Auth3D。
constexpr uintptr_t kTaskStageClose=0x5C09B0;
// ---- 播中热切（二期 M3，2026-12-07 静态核对 change_field 0x247DEB..0x247E28 的同款调用序列） ----
// [ReDIVA] void task_stage_info::set_stage(const task_stage_info*)：40 53 48 83 EC 20 48 8B D9 E8，内部取 TaskStage 后 jmp 0x5BFFE0。
//          ReDIVA stage_set：切到不同舞台时套用该舞台默认光照（light_param set_stage）与反射/折射参数。
constexpr uintptr_t kTaskStageInfoSetStage=0x5C0740;
// [ReDIVA] bool task_stage_info::check(const task_stage_info*)：48 83 EC 28 8B 09 E8。
constexpr uintptr_t kTaskStageInfoCheck=0x5C0720;
// [ReDIVA] void task_stage_info::set_stage_display(const task_stage_info*, bool)：40 53 48 83 EC 20 8B 09 0F B6 DA E8；
//          change_field 传 field+0x15C（stage_flag）。
constexpr uintptr_t kTaskStageInfoSetStageDisplay=0x5C0770;
// [ReDIVA] void task_stage_current_set_stage_display(bool)：jmp 跳转桩（E9），change_field 在 check 失败时以 false 调用。
constexpr uintptr_t kTaskStageCurrentSetStageDisplay=0x5C09D0;
// [自拟] 游戏类型 int32（getter 0x27DD90: lea rax,[rip+0xB30B99]; ret）。DivaPVSeek 实机核对：PV 鉴赏 = 3。
constexpr uintptr_t kGameType=0xDAE930;
constexpr int32_t kGameTypePvWatch=3;
// ---- 摄影棚批量渲染（二期 M4，2026-12-07 静态核对） ----
// [ReDIVA] TaskStage* 取实例（TLS 初始化守卫后 lea rax,[rip+…] = 0xCC6D260）。
constexpr uintptr_t kTaskStageGet=0x5BFD60;
// [ReDIVA] int64 pv_game_pv_data::ctrl(pv_data*, float delta, int64 curr_time, bool)：40 53 55 41 54 41 57 48 81 EC 98 00 00 00。
//          原生暂停门在 0x24EBEC..0x24EC01：pv_data+0x2BF78 的 pv_game 若 +0x2DBEA 非 0，直接返回 pv_data+0x2BF40（PV 时间不推进）。
constexpr uintptr_t kPvDataCtrl=0x24EB50;
constexpr uintptr_t kPvDataPauseGateReturn=0x24EC01; // 48 8B 83 40 BF 02 00（mov rax,[rbx+0x2BF40]）
// pv_game::ctrl 等处调用 pv_data::ctrl 的 E8 调用点（摄影棚运行期间临时改指定格桩）。
inline constexpr uintptr_t kPvDataCtrlCallSites[]={0x242055,0x2428BB,0x2623FA};
// [自拟] 原生暂停时的音乐暂停（pv_game::ctrl 0x242530..0x24254F 的循环）：
//        stream=get(i)（i=0/1，0x455540）；若 is_playing(stream)（0x2C9960）则 set_pause(stream, true)（0x455230：写 +0xD0 后 jmp 0x4551B0）。
constexpr uintptr_t kSoundStreamGet=0x455540;
constexpr uintptr_t kSoundStreamIsPlaying=0x2C9960;
constexpr uintptr_t kSoundStreamSetPause=0x455230;
// [ReDIVA / MMFreeCamera] 相机同步与矩阵计算（摄影棚固定正面全景镜头，2026-12-07 静态核对）：
// - kUpdateCamera (0x2FA9F0)：将全局 CameraData (0xCC2B590) 同步到渲染相机 cam_data (0x1575300) 并算矩阵。
// - kCalcCameraMatrix (0x2FC3A0)：根据 CameraData 的 pos/intr/rot_z/pers/use_up/up 重算 cmat/imat/vpmat。
// - kRobCharaSetDispFlag (0x4E3890)：void(rob_chara*, bool)，对应 DSC MIKU_DISP 与 pv_data::reset (0x15035D497)。
constexpr uintptr_t kUpdateCamera=0x2FA9F0;
constexpr uintptr_t kCalcCameraMatrix=0x2FC3A0;
constexpr uintptr_t kCameraData=0xCC2B590;
constexpr uintptr_t kRobCharaSetDispFlag=0x4E3890;
// [ReDIVA] auth_3d::Light::ctrl(Light* this)：+0x08 为 int32 light_id（合法 0..7）；
// 游戏原生未做越界检查，遇 id<0 或 >=8 直接调 light_data::get_ambient (0x432AE0) 触发 0xC0000005。
constexpr uintptr_t kAuth3dLightCtrl=0x2D2B10;

// [ReDIVA] void light_param_data_storage_data_set_pv_cut(int32_t cut_id)；唯一调用点 0x247E2F（change_field）。
constexpr uintptr_t kLightParamSetPvCut=0x43B360;
// [ReDIVA] void light_param_data::set_glow(const light_param_glow*)
constexpr uintptr_t kLightParamSetGlow=0x435BC0;

// ---- 后处理 / 渲染默认复位与 DSC 灯光拦截 ----
constexpr uintptr_t kGetRender=0x49F8E0;                 // [ReDIVA] rndr::Render* ()
constexpr uintptr_t kRenderSetExposure=0x4A0490;         // [ReDIVA] void(Render*, float)
constexpr uintptr_t kRenderSetGamma=0x4A04D0;            // [ReDIVA] void(Render*, float)
constexpr uintptr_t kRenderSetSaturatePower=0x4A04F0;    // [ReDIVA] void(Render*, int32_t)
constexpr uintptr_t kRenderSetFlareCoef=0x4A0900;        // [ReDIVA] void(Render*, const float* vec3)
constexpr uintptr_t kRenderSetSigma=0x4A0930;            // [ReDIVA] void(Render*, const float* vec3)
constexpr uintptr_t kRenderSetIntensity=0x4A0960;        // [ReDIVA] void(Render*, const float* vec3)
constexpr uintptr_t kRenderSetToneTrans=0x4A06E0;        // [ReDIVA] void(Render*, const float* start, const float* end, int32_t)
constexpr uintptr_t kRenderSetToneTransDscReturn=0x252518; // dsc_ctrl TONE_TRANS 调用点返回地址
constexpr uintptr_t kPvGameSetBloom=0x24B770;            // [ReDIVA] bool pv_game::set_pv_param_post_process_bloom_data(bool, int32_t, float)
constexpr uintptr_t kPvGameSetColorCorrection=0x24B790;  // [ReDIVA] bool pv_game::set_pv_param_post_process_color_correction_data(bool, int32_t, float)
constexpr uintptr_t kGetLightSet=0x4326E0;               // [ReDIVA] light_set* (int32_t index)
constexpr uintptr_t kDscLightPosReturn=0x253C91;         // dsc_ctrl LIGHT_POS 调用点返回地址
constexpr uintptr_t kDscCharaLightReturn=0x2541CF;       // dsc_ctrl CHARA_LIGHT 调用点返回地址
constexpr uintptr_t kDscStageLightReturn=0x25438B;       // dsc_ctrl STAGE_LIGHT 调用点返回地址

// ---- 舞台数据库 ----
constexpr uintptr_t kStageDbGetName=0x5C0D00;   // [ReDIVA] const char*(int32_t stage_index)，越界返回空
constexpr uintptr_t kStageDbGetCount=0x5C2750;  // [自拟] int32_t()，jmp 跳转桩
constexpr uintptr_t kTaskStage=0xCC6D260;       // [ReDIVA] stage_detail::TaskStage 静态实例（+0xF98 load_stage_indices）

// ---- Auth3D ----
constexpr uintptr_t kAuth3dGetNameByUid=0x2E19B0;       // [ReDIVA] const char* auth_3d_detail::get_name_uid(int32_t uid)
constexpr uintptr_t kAuth3dGetCategoryByUid=0x2E19C0;   // [ReDIVA] const char* auth_3d_detail::get_category_name_uid(int32_t uid)
constexpr uintptr_t kAuth3dGetUidByName=0x2E19D0;       // [ReDIVA] int32_t auth_3d_detail::get_uid(const char* name)
constexpr uintptr_t kAuth3dCategoryLoadReq=0x2E1C00;    // [ReDIVA] void auth_3d_detail::category_load_req(const char* cat, const char* dir)
constexpr uintptr_t kAuth3dCategoryLoadIsDone=0x2E1C20; // [ReDIVA] bool auth_3d_detail::category_load_is_done(const char* cat)
constexpr uintptr_t kAuth3dCategoryFree=0x2E1C30;       // [ReDIVA] void auth_3d_detail::category_free(const char* cat)
constexpr uintptr_t kAuth3dHandleCreate=0x2E1140;       // [ReDIVA] Handle* Handle::create(Handle* out, int32_t uid)
constexpr uintptr_t kAuth3dHandleDestroy=0x2E1160;      // [ReDIVA] void Handle::destroy(Handle*)
constexpr uintptr_t kAuth3dHandleIsValid=0x2E1190;      // [ReDIVA] bool Handle::check(const Handle*)
constexpr uintptr_t kAuth3dHandleGetUid=0x2E11D0;       // [ReDIVA] int32_t Handle::get_uid(const Handle*)
constexpr uintptr_t kAuth3dHandleLoadReq=0x2E1210;      // [ReDIVA] void Handle::load_req(Handle*)（0x260A28 核对）
constexpr uintptr_t kAuth3dHandleSetFrameReq=0x2E1300;  // [ReDIVA] void Handle::set_frame_req(Handle*, float)
constexpr uintptr_t kAuth3dHandleSetFrameMax=0x2E1340;  // [ReDIVA] void Handle::set_frame_max(Handle*, float)
constexpr uintptr_t kAuth3dHandleSetPause=0x2E1460;     // [ReDIVA] void Handle::set_pause(Handle*, bool)
constexpr uintptr_t kAuth3dHandleSetEnabled=0x2E14E0;   // [ReDIVA] void Handle::set_enabled(Handle*, bool)
constexpr uintptr_t kAuth3dHandleSetLooped=0x2E1520;    // [ReDIVA] void Handle::set_looped(Handle*, bool)
constexpr uintptr_t kAuth3dHandleSetVisible=0x2E1750;   // [ReDIVA] void Handle::set_visible(Handle*, bool)
// [ReDIVA] Auth3dManager 场景槽位数组（256 项、步长 0xC90；0x2E16E8 核对）。
constexpr uintptr_t kAuth3dScenes=0x14AC188;

// ---- 面板：PV 数据库、选曲状态、输入、语言（与 DivaInGameSearch / DivaExtraModuleSets 共用已核查地址） ----
constexpr uintptr_t kPvDb=0x1753780;            // [NC] 静态 pv_db 对象（+0x98/+0xA0 为 pv_db_pv* 向量）
constexpr uintptr_t kGetPvDb=0x4BBA20;          // [自拟] lea rax,[rip+x]; ret
constexpr uintptr_t kGetPvDbLeaEnd=0x4BBA27;    // [自拟] 上面 lea 的结尾，用于解 RIP 相对地址
constexpr uintptr_t kModeInfo=0xCC61078;        // [ReDIVA] ModeInfo 实例
constexpr uintptr_t kPvSelectorSwitch=0xCC5EF18;// [QS] 指向 PVSelectorSwitch 的指针（FT UI 下 ps4.dll 会覆写为假缓冲区，严禁读取）
// ---- PS4 Future Tone UI（ps4.dll / PVselPS4，详见 shared/docs/FT_UI_COMPATIBILITY_REFERENCE.md） ----
constexpr uintptr_t kFutureToneMode=0x14AB9E3;  // [NC][ps4.dll] bool，ps4.dll 在 init() 置 1，须 PostInit/运行期动态读取
constexpr uintptr_t kPvSelPs4Ctrl=0x2033C0;     // [NC][PE核对] bool __fastcall PVselPS4Ctrl(void* sel)
constexpr uintptr_t kPvSelPs4Dest=0x204DA0;     // [NC][PE核对] bool __fastcall PVselPS4Dest(void* sel)
constexpr uintptr_t kPvSelPs4IsPlaylist=0x22A7F0;// [NC][PE核对] bool __fastcall IsPlaylistMode()
constexpr uintptr_t kPvSelPs4IsSurvival=0x23B6A0;// [NC][PE核对] bool __fastcall IsSurvivalMode()
constexpr uintptr_t kCustomizeTask=0xCC6F100;   // [NC][自拟] 静态 customize_selector_switch 任务本体（MM/FT 共用）
constexpr uintptr_t kGetInputState=0x2AC970;    // [NC] void*(int player)
constexpr uintptr_t kGetLanguageDirectory=0x2C8D30;     // [自拟] const char*()
constexpr uintptr_t kGetLanguageDirectoryCall=0x239835; // [自拟] call 0x2C8D30 校验指令（E8 F6 F4 08 00）
// ---- 存档目录与原生服装槽位（与 DivaExtraModuleSets 共用已核查地址） ----
constexpr uintptr_t kGetSaveData=0x1D6510;              // [NC] uintptr_t()
constexpr uintptr_t kSaveDirString=0xDA2000;            // [自拟] MSVC std::string，当前 Steam 存档目录
}

namespace save_offsets {
constexpr uintptr_t kScope=0x169410;                    // [自拟] int32_t 当前服装范围（0..2 共通 A/B/C，3 单曲 1）
}

// pv_db（[自拟]，由 pv_db 解析器 0x4B1xxx 与难度查询 0x4BCA30 反汇编核对）。
namespace pv_db {
constexpr uintptr_t kEntriesBegin=0x98;
constexpr uintptr_t kEntriesEnd=0xA0;
constexpr uintptr_t kEntryId=0x00;              // int32_t
constexpr uintptr_t kEntrySongName=0x08;        // std::string（当前区域语言歌名）
constexpr uintptr_t kEntrySongNameReading=0x28; // std::string（假名读音）
constexpr uintptr_t kEntryDifficulties=0xB0;    // std::vector<pv_db_pv_difficulty>[5]，每个向量 0x18 字节
constexpr uintptr_t kEntryMdataDir=0x150;       // std::string mdata.dir（0x25F268 核对）
constexpr uintptr_t kDifficultyVectorStride=0x18;
constexpr uintptr_t kDifficultySize=0x530;
constexpr uintptr_t kDifficultyEdition=0x04;    // int32_t
constexpr uintptr_t kDifficultyFieldsBegin=0x1D8; // std::vector<pv_db_pv_field>
constexpr uintptr_t kDifficultyFieldsEnd=0x1E0;
constexpr uintptr_t kFieldSize=0x230;
constexpr uintptr_t kFieldIndex=0x00;           // int32_t field 编号
constexpr uintptr_t kFieldStageIndex=0x04;      // int32_t
constexpr uintptr_t kFieldExStageIndex=0x08;    // int32_t
constexpr uintptr_t kFieldAuth3dListBegin=0x10; // std::vector<std::string>（0x25D8DA 核对，元素 0x20 字节）
constexpr uintptr_t kFieldAuth3dListEnd=0x18;
constexpr uintptr_t kFieldLight=0x58;           // std::string（0x25DD78 核对）
}

namespace mode_info {
constexpr uintptr_t kCurrent=0x00;
constexpr uintptr_t kProc=0x0C;
constexpr uintptr_t kShift=0x10;
constexpr uintptr_t kSubCurrent=0x1C;
constexpr uintptr_t kSubNext=0x20;
constexpr uintptr_t kSubProc=0x28;
constexpr uintptr_t kSubShift=0x2C;
constexpr int32_t kModeGame=2;
constexpr int32_t kSubPvSel=5;
constexpr int32_t kSubPlaylistSel=6;
}

namespace pv_selector {
constexpr uintptr_t kState=0x6C;
constexpr int32_t kStateIdle=6;
// 选曲控制帧 0x6EDC40 按 +0x6C 跳表（0..10）：状态 6 输入结果 2（确认）→ 7（非播放列表）；
// 状态 7 用难度/版本打开 +0x78 处的模式选择窗口（0x6F7D70）后 → 8；取消回 6。
// 实机已核对（2026-12-06）：确认 6→7→8，取消 8→6，开始游戏 8→6→10→-1。
constexpr int32_t kStateConfirmSetup=7;
constexpr int32_t kStateConfirmWindow=8;
constexpr uintptr_t kPvId=0x262A4;
}

// PS4 Future Tone UI 选曲任务 PVselPS4 实例内偏移（相对 PVselPS4* this）。
// 来源：[NC] NewClassics pv_sel_ps4.cpp、[ps4.dll] 反汇编、[MMSP] Switch 同源对照。
namespace pv_sel_ps4 {
constexpr uintptr_t kConfirmState=0x68;     // [ps4.dll][实机已核对] int32_t，确认过程 6->7->8，== 8 时稳定显示确认后模式选择弹窗
constexpr int32_t kConfirmSetup=7;
constexpr int32_t kConfirmWindow=8;
constexpr uintptr_t kState=0x6C;            // [NC] int32_t，== 6 为浏览选曲稳定态
constexpr int32_t kStateIdle=6;
constexpr uintptr_t kConfirmOption=0x78;    // [ps4.dll] int32_t，模式弹窗选项 0/1/2
constexpr uintptr_t kAltPvId=0x36A30;       // [ps4.dll] int32_t，辅助可见 PV ID
constexpr uintptr_t kRandomPv=0x37328;      // [NC] PvDataPS4 (0x50)，pv_id == -2 时可经 data2->pv_db_entry 解出 PV ID
constexpr uintptr_t kAllSortIndex=0x373CC;  // [NC] int32_t
constexpr uintptr_t kCurSortIndex=0x373D0;  // [NC] int32_t*
constexpr uintptr_t kPvId=0x373DC;          // [NC] int32_t，-2 表示随机曲
constexpr uintptr_t kSortMode=0x373E0;      // [NC] int32_t，排序模式 0..3
constexpr uintptr_t kSortIndices=0x373E4;   // [MMSP][待实机验证] int32_t[4]
constexpr uintptr_t kSortChangeDir=0x373F4; // [MMSP][待实机验证] int32_t
constexpr uintptr_t kDifficulty=0x373F8;    // [NC] int32_t
constexpr uintptr_t kEdition=0x373FC;       // [NC] int32_t
}

namespace customize_task {
constexpr uintptr_t kController=0x78;       // [自拟] 当前自定义控制器指针，非 0 表示正处于自定义界面
}

// TaskStage 实例内偏移（[ReDIVA] stage_detail::TaskStage；由 0x5C0020 / 0x5BFEF0 / 0x1A558760 反汇编核对）。
// state==6 且 load_stage_indices 为空即加载完成（0x1A558760 即 task_stage_check_not_loaded 的取反判断）。
// 已加载状态下再提交新的 load_stage_indices：原生 ctrl 先卸载全部舞台（7→8→9→0），再按新列表加载（3→4→5→6），
// 加载完成时自动切到第一项。
namespace task_stage {
constexpr uintptr_t kState=0x68;          // int32
constexpr uintptr_t kStages=0x70;         // stage[37]，步长 0x68
constexpr uintptr_t kStageStride=0x68;
constexpr size_t kStageCount=37;
constexpr uintptr_t kStageIndex=0x00;     // int32：舞台数据库下标，-1 为空槽
constexpr uintptr_t kStageCounter=0x04;   // uint16：task_stage_info 的 load_counter
constexpr uintptr_t kLoadBegin=0xF98;     // std::vector<int32_t> load_stage_indices
constexpr uintptr_t kLoadEnd=0xFA0;
}

// pv_game 实例内偏移（[自拟]，由 change_field / 加载 state 6 反汇编核对）。
namespace pv_game {
constexpr uintptr_t kPvEntry=0x2D2B8;          // pv_db_pv*，+0x00 为 int32 pv_id
constexpr uintptr_t kPvData=0xC8;              // pv_game_pv_data（DivaPVSeek 核对）
constexpr uintptr_t kStageIndices=0x2DB10;     // std::vector<int32_t> data.stage_indices
constexpr uintptr_t kLoadedStageInfos=0x2DB28; // std::vector<task_stage_info>（4 字节/项）
constexpr uintptr_t kCurrentField=0x2DC00;     // size_t data.current_field
// 以下两项与 DivaPVSeek native_layout.h 共用（该项目已静态 + 实机核对）。
constexpr uintptr_t kPaused=0x2DBEA;           // uint8：非 0 时 PV 暂停（pv_data::ctrl 不推进）
constexpr uintptr_t kTitleImageState=0x2D3B0;  // int32：0 等待 / 1 等待到时 / 2 标题图显示中 / 3 已结束或无标题图
constexpr uintptr_t kFieldDataBegin=0x2DC08;   // std::vector<pv_game_field>
constexpr uintptr_t kFieldDataEnd=0x2DC10;
}

namespace pv_data {
constexpr uintptr_t kCurrTime=0x2BF40;         // int64 curr_time（纳秒）；暂停门直接返回该值
constexpr uintptr_t kPvGame=0x2BF78;           // pv_game*
constexpr uintptr_t kPlayData=0x2BFD8;         // pv_play_data[6]，步长 0xA0（与 DivaPVSeek 及 pv_data::reset 核对）
constexpr uintptr_t kPlayDataStride=0xA0;
constexpr size_t kPlayDataCount=6;
constexpr uintptr_t kPlayDataRobChara=0x18;    // rob_chara*
constexpr uintptr_t kPlayDataDisp=0x30;        // uint8：角色是否显示
}

// 全局 CameraData (base + 0xCC2B590) 偏移（由 0x2FC3A0 / 0x2FB960..0x2FB9F0 / 0x2FC890 反汇编核对）。
namespace camera_data {
constexpr uintptr_t kPos=0x00;                 // float[3]
constexpr uintptr_t kIntr=0x0C;                // float[3]
constexpr uintptr_t kRotZ=0x18;                // float
constexpr uintptr_t kPers=0x1C;                // float（垂直 FOV，度数）
constexpr uintptr_t kClipNear=0x30;            // float
constexpr uintptr_t kUseUp=0x48;               // uint8
constexpr uintptr_t kUp=0x4C;                  // float[3]
constexpr uintptr_t kDiscontinuity2=0x22A;     // uint8
}

// pv_game_field（每项 0x1B8 字节）。
namespace field {
constexpr uintptr_t kSize=0x1B8;
constexpr uintptr_t kStageIndex=0x000;    // int32_t
constexpr uintptr_t kAuth3dIdsBegin=0x020; // std::vector<auth_3d_detail::Handle>（int32_t/项）
constexpr uintptr_t kAuth3dIdsEnd=0x028;
constexpr uintptr_t kLightAuth3d=0x04C;   // auth_3d_detail::Handle
constexpr uintptr_t kAetNamesBegin=0x058; // std::vector<std::string>[4]，步长 0x18
constexpr uintptr_t kAetIdsBegin=0x0B8;   // std::vector<std::string>[4]，步长 0x18
constexpr uintptr_t kSprSetBackId=0x158;  // int32_t
constexpr uintptr_t kStageFlag=0x15C;     // bool
constexpr uintptr_t kNprType=0x160;       // int32_t
constexpr uintptr_t kCamBlur=0x164;       // int32_t
constexpr uintptr_t kShadowOff=0x168;     // bool
constexpr uintptr_t kPlayEffListBegin=0x170; // std::vector<uint64_t>
constexpr uintptr_t kStopEffListBegin=0x188; // std::vector<uint64_t>
}

// Auth3D Scene / Object / Fcurve 运行期布局（由 0x2E16E8 / 0x2DCC3A / 0x2E0192 / 0x2CF485 / 0x2CD590 / 0x2D97BF 核对）。
// 用于对携带的目标舞台 Auth3D 做跨子舞台显隐过滤与天空/背景黑屏缺口修补（不分配或释放游戏堆内存）。
namespace auth3d_scene {
constexpr size_t kSlotCount=0x100;
constexpr uintptr_t kStride=0xC90;
constexpr uintptr_t kUid=0x000;               // int32_t M_uid
constexpr uintptr_t kMyHandle=0x004;          // int32_t my_handle
constexpr uintptr_t kObjectHolderBegin=0xB50; // std::vector<Object> object_holder（元素 0xC40）
constexpr uintptr_t kObjectHolderEnd=0xB58;
constexpr uintptr_t kLoadState=0xC70;         // int32_t load_state（0 未加载 / 1 加载中 / 2 就绪）
constexpr int32_t kLoadStateDone=2;
}

namespace auth3d_object {
constexpr uintptr_t kSize=0xC40;            // sizeof(Object)（0x2DCC51 / 0x2E03EF 核对）
constexpr uintptr_t kRotFcurveBase=0x118;   // ModelTransform::fcurve_rotation.x/y/z（+0x118/+0x160/+0x1A8，0x2CF3DD 核对）
constexpr uintptr_t kTransFcurveBase=0x1F0; // ModelTransform::fcurve_translation.x/y/z（+0x1F0/+0x238/+0x280，0x2CF431 核对）
constexpr uintptr_t kFcurveStride=0x48;     // sizeof(Fcurve)
constexpr uintptr_t kVisFcurve=0x2C8;       // ModelTransform::fcurve_visibility（0x2CF485 核对）
constexpr uintptr_t kVisibility=0x334;      // bool ModelTransform::visibility（0x2CF4B0 / 0x2DEF72 核对）
constexpr uintptr_t kName=0xAF8;            // std::string Object::name（0x2DDF68 核对）
constexpr uintptr_t kUidName=0xB18;         // std::string Object::uid_name（0x2D97BF -> 0x466A00 核对）
constexpr uintptr_t kParentName=0xB38;      // std::string Object::parent_name（0x2DDF50 核对）
}

namespace auth3d_fcurve {
constexpr uintptr_t kType=0x00;        // int32_t m_type（0=STATIC_0, 1=STATIC_DATA, 2=LINEAR, 3=HERMITE, 4=NO_INTERP）
constexpr uintptr_t kStaticValue=0x04; // float m_static_value（0x2CD79F 核对）
constexpr uintptr_t kMaxFrame=0x08;    // float m_max_frame
constexpr uintptr_t kEpTypePre=0x0C;   // int32_t m_ep_type_pre（0=Const, 1=Linear, 2=Cycle, 3=CycleOffset，0x2CD603 核对）
constexpr uintptr_t kEpTypePost=0x10;  // int32_t m_ep_type_post（0x2CD6EC 核对）
constexpr uintptr_t kFrameDelta=0x14;  // float m_frame_delta（0x2CD629 核对）
constexpr uintptr_t kValueDelta=0x18;  // float m_value_delta（CycleOffset 周期值增量，0x2CD74D 核对）
constexpr uintptr_t kKeyCount=0x38;    // size_t m_key_data_size（0x2CD5CD 核对）
constexpr uintptr_t kKeyPtr=0x40;      // const KeyData* m_key_data_ptr（0x2CD5E2 核对；每项 16 字节 {frame,value,l,r}）
constexpr uintptr_t kKeyStride=0x10;
constexpr int32_t kTypeStatic0=0;
constexpr int32_t kTypeStaticData=1;
constexpr int32_t kTypeLinear=2;
constexpr int32_t kTypeHermite=3;
constexpr int32_t kTypeNoInterp=4;
constexpr int32_t kEpConst=0;
constexpr int32_t kEpLinear=1;
constexpr int32_t kEpCycle=2;
constexpr int32_t kEpCycleOffset=3;
}

}
