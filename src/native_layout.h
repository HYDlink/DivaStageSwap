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
// [ReDIVA] void light_param_data_storage_data_set_pv_cut(int32_t cut_id)；唯一调用点 0x247E2F（change_field）。
constexpr uintptr_t kLightParamSetPvCut=0x43B360;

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

// ---- 面板：PV 数据库、选曲状态、输入、语言（与 DivaInGameSearch / DivaExtraModuleSets 共用已核查地址） ----
constexpr uintptr_t kPvDb=0x1753780;            // [NC] 静态 pv_db 对象（+0x98/+0xA0 为 pv_db_pv* 向量）
constexpr uintptr_t kGetPvDb=0x4BBA20;          // [自拟] lea rax,[rip+x]; ret
constexpr uintptr_t kGetPvDbLeaEnd=0x4BBA27;    // [自拟] 上面 lea 的结尾，用于解 RIP 相对地址
constexpr uintptr_t kModeInfo=0xCC61078;        // [ReDIVA] ModeInfo 实例
constexpr uintptr_t kPvSelectorSwitch=0xCC5EF18;// [QS] 指向 PVSelectorSwitch 的指针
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

// pv_game 实例内偏移（[自拟]，由 change_field / 加载 state 6 反汇编核对）。
namespace pv_game {
constexpr uintptr_t kPvEntry=0x2D2B8;          // pv_db_pv*，+0x00 为 int32 pv_id
constexpr uintptr_t kStageIndices=0x2DB10;     // std::vector<int32_t> data.stage_indices
constexpr uintptr_t kLoadedStageInfos=0x2DB28; // std::vector<task_stage_info>（4 字节/项）
constexpr uintptr_t kCurrentField=0x2DC00;     // size_t data.current_field
constexpr uintptr_t kFieldDataBegin=0x2DC08;   // std::vector<pv_game_field>
constexpr uintptr_t kFieldDataEnd=0x2DC10;
}

// pv_game_field（每项 0x1B8 字节）。
namespace field {
constexpr uintptr_t kSize=0x1B8;
constexpr uintptr_t kStageIndex=0x000;    // int32_t
constexpr uintptr_t kAuth3dIdsBegin=0x020; // std::vector<auth_3d_detail::Handle>（int32_t/项）
constexpr uintptr_t kAuth3dIdsEnd=0x028;
constexpr uintptr_t kLightAuth3d=0x04C;   // auth_3d_detail::Handle
constexpr uintptr_t kSprSetBackId=0x158;  // int32_t
constexpr uintptr_t kStageFlag=0x15C;     // bool
constexpr uintptr_t kNprType=0x160;       // int32_t
constexpr uintptr_t kCamBlur=0x164;       // int32_t
constexpr uintptr_t kShadowOff=0x168;     // bool
}

}
