# PC 1.03 舞台加载 / 切场 / 光照链路静态逆向（Phase 1）

> 构建：`DivaMegaMix.exe` PC 1.03，`TimeDateStamp=1666920875`、`SizeOfImage=602353664`（2026-12-06 本机核对一致）。
> 方法：llvm/capstone 线性反汇编 + 字符串交叉引用，以 ReDIVA `pv_game.cpp` / `stage.cpp` / `light_param.cpp` 作语义对照。
> 所有地址为 RVA（加 `0x140000000` 为默认 VA）。代码化事实源：[src/native_layout.h](../src/native_layout.h)。
> 状态标记：**静态核对** = 反汇编与 ReDIVA 结构一一对应；**离线演练** = `HookSiteCheck` 在真实映像上通过；**实机** = 游戏内截图与日志核对（截至本文尚未进行）。

## 0. 映像特征（避坑）

- 节名被改写：真正的 `.text` 在名为 `.bss` 的第一节（RVA `0x1000`，`0xB23A00` 字节）；另有 385 MB 的 `.code` 节（RVA `0xCD1D000`）存放被 Arxan 保护/搬迁的函数体，函数体后紧跟混淆垃圾指令。
- 不少函数入口是 5 字节 `jmp` 桩，跳进 `.code` 节（如 `get_stage_info 0x246400 → 0xFC760B0`、Auth3D Handle 方法 `0x2E1xxx → 0x12Fxxxxx`）。**只调用不挂钩**这些桩；本项目挂钩的三处均在普通代码节。
- `get_stage_name 0x5C0D00` 调用 `0x5C2750` 后直接复用 `r8`：游戏内部存在 LTCG 自定义保留寄存器约定。本项目不挂钩此类函数。

## 1. 加载阶段：收集与提交舞台（pv_game::load state 6）

加载函数位于 `0x25Exxx` 一带（字符串引用：`STGAETBACK 0x25E0B6`、`_IMAGE 0x25E04D`、`CAMPV%03d 0x25E85E`、`ITMPV%03d 0x25E909`、`STGPV/HRC 0x25EDD8/0x25EE02`）。`r13` 指向保存 `pv_game*` 的指针。

```
25ed2e  add rcx, 0x2db10 ; call 0x262cf0        ; sort(data.stage_indices)
25ed3e  ...              ; call 0x262d10        ; erase_non_unique
25ed5e  若为空 push 0
25ed74  mov rcx,[rdx+0x2d2b8] ; call 0x5c2500   ; stage_param_data_coli_data_load(pv)
25ed84  add rcx, 0x2db10 ; call 0x5c0c90        ; task_stage_set_stage_indices(&data.stage_indices)   ← 拦截点
25ed90  xor ecx,ecx ; call 0x5c09d0             ; task_stage_current_set_stage_display(false)
25eda9  遍历 data.stage_indices：0x5c0d00 取名，"STGPV" 前缀则 resize(8)+"HRC" 申请对象集（存 +0x2dae0）
```

- `task_stage_set_stage_indices 0x5C0C90`：**唯一调用点 `0x25ED8B`**；内部 `0x5BFD60` 取 `TaskStage` 静态实例 `0xCC6D260`，再 `jmp 0x5C0180` 把向量插入 `TaskStage+0xF98`（`load_stage_indices`）并排序去重。
- 拦截时 `field_data` 已全部构建完成，`data.stage_indices` 尚未提交，HRC 循环在其后——原地改写这两处即可让目标舞台的模型、纹理、光照参数、常驻特效一起预加载，卸载路径也对称。
- **HRC = 原曲手持道具对象集（2026-12-06 实机问题与修正）**：HRC 循环（`0x25EDA9..0x25EE71`）对 `stage_indices` 中每个以 `"STGPV"` 开头的舞台名取前 8 字符并拼 `"HRC"`（字符串在 `0x25EDD8/0x25EE02` 的 RIP 目标），经 `0x469AC0` 查对象集 ID，存入 `pv_game+0x2DAE0`，排序去重后 `0x466E40(id,-1)` 加载；`0x26080A` 起等待其加载完成。手持道具（如 PV028 的葱，该曲实机舞台为 `STGPV711S01` → `STGPV711HRC`）就在这里。一期把列表改成目标舞台后，HRC 跟着变成目标歌的（`STGPV624HRC`）或通用舞台没有 HRC，原曲道具因此消失。
- **`stage_indices` 生命周期**：`0x25D8AA/0x25DD07/0x25DF3A/0x25E0D0` 收集 → `0x25ED2E/0x25ED3E` 排序去重 → `0x25ED84` 提交 TaskStage（`0x5C0180` 复制进 `TaskStage+0xF98`）→ HRC 循环 → 卸载 `0x2455A1` 清空。已加载舞台信息 `+0x2DB28` 在 `0x260924` 由 `task_stage_get_loaded_stage_infos 0x5C0CD0` 移动赋值，**不读 stage_indices**。因此修正方案：TaskStage 提交返回后，把 `stage_indices` 恢复为原曲列表再交给 HRC 循环（`keep_original_items`，默认开）。`HookSiteCheck` 核对 HRC 循环读取字节、`0x25EDC3→get_stage_name`、`0x260924→0x5C0CD0` 与 `+0x2DB28` 赋值字节。

## 2. 切场：pv_game::change_field `0x247D00`

签名 `void(pv_game* this, size_t field, ssize_t dsc_time, ssize_t curr_time)`。调用点：`0x251022`（DSC `CHANGE_FIELD`，见 DivaPVResearch `NATIVE_DSC_PC103.md`）、`0x262110`（开场，`r8=r9=-1`）。两处返回后都不依赖易失寄存器。

```
247d5e  field_data: [this+0x2dc08 .. +0x2dc10)，每项 0x1B8（imul 0x4a7904a7904a7905 / sar 7）
247dcb  curr = begin + [this+0x2dc00]*0x1b8 ; next = begin + field*0x1b8
247deb  mov r8d,[next+0x0] ; call 0x246400      ; get_stage_info(this,&info,next.stage_index)
247e00  call 0x5c0740 (set_stage) ; 0x5c0720 (check) ; 0x5c0770(info, [next+0x15c]) set_stage_display / 0x5c09d0(false)
247e2f  mov ecx,ebx ; call 0x43b360             ; light_param_data_storage_data_set_pv_cut(field)   ← 光照解耦点
247e3a  0x4d8c70([next+0x160])  set_npr_param ; 0x4a08b0([next+0x164]) cam_blur ; [next+0x168] sdw_off → 0x4d8a20/0x4d8a10
248887  0x27a810([next+0x158])  set_spr_set_back_id
2488a3  set_difference/intersection(curr+0x20, next+0x20)  → auth_3d end/start/cont
248920  end:   0x2e1750(h,0) set_visible ; 0x2e14e0(h) set_enabled(false)
2489a0  start: 0x2e11d0 get_uid ... 0x2e14e0(h,1) 0x2e1300 frame_req 0x2e1340 frame_max 0x2e1460 pause 0x2e1750 visible
248b42  light: [next+0x4c] 与 [curr+0x4c] 比较，0x2e1190 is_valid
248c9f  stop_eff_list [curr+0x188]  → 0x416e70 ; play_eff_list [next+0x170] → 0x416c90
248d13  [this+0x2dc00] = field ; [this+0x2d31f] = 1 (changed_field)
```

`get_stage_info`（`0xFC760B0`）：遍历 `this+0x2DB28` 的 `task_stage_info` 向量（4 字节/项），`check()` 且 `get_stage_index()==stage_index` 则返回该项，否则返回空信息——因此只要 field 的 `stage_index` 与预加载列表一致，切场就自然落到目标舞台。

## 3. 光照

- `set_pv_cut 0x43B360`：`mov edx,ecx; jmp 0x43AFA0`（7 字节，后接 int3），唯一调用点 `0x247E2F`。按 ReDIVA，仅当本曲存在 `light_pvXXX_cNNN` 等按镜头文件时才覆盖。
- ReDIVA `stage_set()` 在切换到不同舞台时调用 `light_param_data_storage_data_set_stage(index)` 套用舞台默认光照；同一舞台重复设置直接返回。→ 跳过替换场的 `set_pv_cut` 后，目标舞台光照保持有效。
- 动态灯光 Auth3D：`field+0x4C`（pv_field 的 `light=STGPVxxxSnn_EFF_LT_nnn`）。

## 4. 舞台数据库与 Auth3D 查询 / 生命周期（含 2026-12-06 实机核对）

| RVA | 语义 | 备注 / 校验调用点 |
| --- | --- | --- |
| `0x5C0D00` | `const char* get_stage_name(int32_t)` | 读 `*(0xCBFF628)` 向量（0x18/项）；-1 或越界返回空 |
| `0x5C2750` | `int32_t get_stage_count()` | 桩 → `0x1A6C2300`：`(end-begin)/0x18`，无参数 |
| `0x5C09B0` | `void task_stage_close()` | `pv_game::unload`（`0x240F41`）调用；普通代码节，已挂钩用于对称销毁目标舞台 Auth3D |
| `0x2E19B0` | `const char* auth_3d get_name_uid(int32_t uid)` | 加载函数用它取 ITMPV 名后调 `check_auth_replace_by_module 0x24A0F0` |
| `0x2E19C0` | `const char* get_category_name_uid(int32_t uid)` | `0x25DB7B`（state 6）校验；返回分类名如 `"EFFSTGPV239"` |
| `0x2E19D0` | `int32_t get_uid(const char* name)` | `0x25D9DE`（state 6）校验；不存在返回 `-1` |
| `0x2E1C00` | `void category_load_req(const char* cat, const char* dir)` | `0x25F285`（state 8）校验；内部引用计数，主包传 `""` 或 `nullptr` 等价 |
| `0x2E1C20` | `bool category_load_is_done(const char* cat)` | `0x26071D` 校验；**注意：找不到分类时也会返回 true** |
| `0x2E1C30` | `void category_free(const char* cat)` | `0x2410C1`（unload）校验；引用计数归零后卸载 |
| `0x2E1140` | `Handle* Handle::create(Handle* out, int32_t uid)` | `0x25F2F7`（state 8）校验；**只分配槽位，`load_state=0`，不触发加载！** |
| `0x2E1210` | `void Handle::load_req(Handle*)` | `0x260A28`（state 10）校验；**必须调用它才把 `load_state` 置为 `1` 并解析 `.a3da`！** |
| `0x2E1160` | `void Handle::destroy(Handle*)` | `0x240FF4`（unload）校验 |
| `0x2E1190/11D0` | `Handle::is_valid / get_uid` | 均为桩 |
| `0x2E1300/1340` | `Handle::set_frame_req(h, float) / set_frame_max(h, float)` | `0x248A25 / 0x248A30`（change_field）校验 |
| `0x2E1460/14E0/1520/1750` | `Handle::set_pause / set_enabled / set_looped / set_visible` | `0x25F32D / 0x25F315 / 0x25F321 / 0x248A46` 校验 |
| `0x14AC188` | `Auth3dManager` 场景槽位数组（步长 `0xC90`，256 槽） | 按 `handle & 0x7FFF` 索引；`+0x00 M_uid`、`+0x04 my_handle`、`+0xB50/+0xB58 object_holder`（元素 `0xC40`，`+0x2C8 fcurve_visibility`、`+0x334 visibility`、`+0xAF8/+0xB18/+0xB38 name/uid_name/parent_name`）、`+0xC70 load_state`（2=就绪）；完整偏移与校验点见 [AUTH3D_STAGE_ADAPTATION.md](AUTH3D_STAGE_ADAPTATION.md) |
| `0x4BC9C0` | `int32_t(int32_t)` 恒等 | 证明 `pv+0x00` 即 PV 编号 |

### Auth3D 跨曲注入关键坑点（2026-12-06 实机踩坑记录）

1. **禁止向游戏 `std::vector` 做堆分配**：本 Mod 使用静态 CRT（`/MT`），不能直接对 `pv_game` 的 `auth_3d_categories` / `loaded_auth_3d_uids` 做 `push_back`；应改为用游戏原生 `category_load_req` / `Handle::create` / `Handle::load_req` / `destroy` / `category_free` 自行托管句柄。
2. **创建必须在目标舞台对象集就绪之后**：不能在 `state 6` 刚发完 `category_load_req` 后就在 `OnFrame` 抢跑调 `Handle::create`（分类 `.farc` 仅几百 KB 会先于几十 MB 的舞台对象集完成），必须等到首次 `change_field`（`state 7` 已等待 `TaskStage` 加载完毕）再建句柄。
3. **必须调 `Handle::load_req`（`0x2E1210`）**：`Handle::create` 只初始化槽位（`load_state = 0`），不调 `load_req` 会永远卡在 `S_BEFORE_LOADING`，`M_load_exec()` 直接返回，表现为句柄合法但画面全黑。
4. **`task_stage_set_stage_indices` 可传局部 `RawVecI32`**：`0x5C0C90 → 0x5C0180` 仅只读复制 `[first, last)` 到 `TaskStage+0xF98`，传入局部 `RawVecI32` 既不受原向量 `capacity` 限制，又天然保留原曲 `pv_game.stage_indices` 供紧随其后的 `STGPVnnnHRC` 循环使用。

## 5. pv_game / pv_game_field 偏移

| 结构 | 偏移 | 含义 |
| --- | --- | --- |
| pv_game | `+0x2D2B8` | `pv_db_pv*` |
| | `+0x2DB10` | `std::vector<int32_t> stage_indices` |
| | `+0x2DB28` | `std::vector<task_stage_info>` 已加载舞台 |
| | `+0x2DAE0` | STGPV HRC 对象集 ID |
| | `+0x2DC00` | `current_field` |
| | `+0x2DC08/+0x2DC10` | `field_data` begin/end |
| pv_game_field (0x1B8) | `+0x000` | `stage_index` |
| | `+0x020/+0x028` | `auth_3d_ids`（Handle=int32） |
| | `+0x058 + i*0x18` / `+0x0B8 + i*0x18` | `aet_names[4]` / `aet_ids[4]` |
| | `+0x04C` | `light_auth_3d_id` |
| | `+0x158 / 15C / 160 / 164 / 168` | `spr_set_back_id / stage_flag / npr_type / cam_blur / sdw_off` |
| | `+0x170 / +0x188` | `play_eff_list / stop_eff_list`（uint64 哈希） |

## 6. 数据侧事实（pv_field.txt，main 188 首 + DLC）

- MM+ 的场景定义在独立的 `rom/pv_field.txt`（及 DLC `mdata_pv_field.txt`），键：`stage`、`auth_3d_list`、`auth_3d_frame_list`、`light`、`light_frame`、`aet_*`、`play/stop_eff_list`、`effect_rs_list`、`npr_type`、`cam_blur`。**没有** `spr_set_back`、`stage_flag`、`sdw_off`、`ex_stage`（与街机 ReDIVA 不同）。
- `auth_3d_list` 前缀分布：`STGPV` 26096、`STGD` 1717、`EFFCHRPV` 895、`ITMPV` 445、`STGNS` 89 → 屏蔽规则 `STG*`，保留 `EFFCHRPV*`（角色特效）与 `ITMPV*`（道具）；`CAMPV` 按类别单独加载，不在 field 列表中。
- `light` 全部为 `STGPVxxxSnn_EFF_LT_nnn`。

## 7. 二期（播中热切）已掌握的入口

- `TaskStage` 静态实例 `0xCC6D260`，`+0xF98` 为 `load_stage_indices`；加载期把候选舞台追加进 `data.stage_indices` 即可进入 37 槽预加载池。
- 热切：对 `pv_game+0x2DB28` 中目标项调用 `task_stage_info::set_stage 0x5C0740` + `set_stage_display 0x5C0770`，须在游戏线程（建议挂在 `change_field` 或 pv_game ctrl 帧内）执行。
- 2026-12-07 补充（二期实现采用）：
  - `change_field` 舞台段（`0x247DEB..`）的完整顺序：`get_stage_info(rcx=pv_game, rdx=uint32_t* out, r8d=stage) 0x246400`（E9 桩）→ `task_stage_info::set_stage(const info*) 0x5C0740`（`40 53 48 83 EC 20 48 8B D9 E8`）→ `check(const info*) 0x5C0720`（`48 83 EC 28 8B 09 E8`）→ `set_stage_display(const info*, bool = field+0x15C) 0x5C0770`（`40 53 48 83 EC 20 8B 09 0F B6 DA E8`）；field 无舞台时 `task_stage_current_set_stage_display(false) 0x5C09D0`（E9 桩）。
  - **state 6 收到新 `load_stage_indices` 会卸载全部舞台**：播中不能追加加载，热切池只能在加载期并入 `stage_indices`。
  - **TaskStage 布局**（`0x5C0020` / `0x5BFEF0` / `0x1A558760` / `0x5C0296`）：实例取自 `0x5BFD60`（`0xCC6D260`）；`+0x68` state（加载完成写 6）；`+0x70` 起 37 个 stage 槽，步长 `0x68`，槽 `+0` 舞台下标（-1 空）、`+4` uint16 load_counter；`task_stage_info = load_index | load_counter<<16`；`+0xF98/+0xFA0` load_stage_indices。`0x1A558760` 即“未加载完”判断：待加载列表非空或 state≠6。
  - `get_stage_info 0xFC760B0`：遍历 `pv_game+0x2DB28`，对每项 `check 0x5C0720` 后用 `0x5C08C0` 取舞台下标比较；找不到返回 `0x5C0710` 默认值。
  - **原生暂停**：`pv_game::ctrl` 每帧把 `+0x2DBE9`（暂停请求）复制到 `+0x2DBEA`（`0x241F6A`）；`pv_data::ctrl 0x24EB50` 在 `0x24EBEC..0x24EC01` 检查 `pv_data+0x2BF78`（pv_game）的 `+0x2DBEA`，非 0 直接返回 `pv_data+0x2BF40`。暂停入口 `0x2424B3` 同时保存 / 设置全局帧速 `0x2B7370/0x2B7360`，并循环两路音乐流 `0x455540(i)` → `0x2C9960` → `0x455230(stream,true)`（写 `+0xD0` 后 `jmp 0x4551B0`）。
  - 游戏类型 `*(int32*)(base+0xDAE930)`（读取函数 `0x27DD90`；3 = PV 鉴赏，PVSeek 已实机核对）；`pv_game+0x2DBEA` 暂停标志；`pv_game+0x2D3B0` 标题图状态（3 = 已结束）。

## 8. 面板用到的只读入口（2026-12-06）

| RVA / 偏移 | 语义 | 证据 |
| --- | --- | --- |
| `0x1753780`（`+0x98/+0xA0`） | 静态 pv_db，`pv_db_pv*` 向量 | 获取器 `0x4BBA20: lea rax,[rip+x]; ret`，结尾 `0x4BBA27` 解出 `0x1753780`（与 DivaInGameSearch 一致） |
| entry `+0x00 / +0x08 / +0x28` | PV 编号 / 歌名 `std::string` / 读音 `std::string` | 解析器 `0x4B1784` 写 `[r14]` 后 `lea rbx,[r14+8]`、`0x4B1834 lea rbx,[r14+0x28]`，其后 `+0x4C` 为 strtol 整数 |
| entry `+0xB0 + d*0x18` | 难度 `d` 的 `pv_db_pv_difficulty` 向量，元素 `0x530`，`+4` 为版本 | `0x4BCA30`：`movsxd rax,edx; lea rdx,[rax+rax*2]; mov rax,[rcx+rdx*8+0xB0]` … `add rax,0x530` |
| entry `+0x150` | `std::string mdata.dir`（用于 `category_load_req` 目录参数） | `0x25F268`：`add edx, 0x150` |
| difficulty `+0x1D8/+0x1E0` | `pv_db_pv_field` 向量，元素 `0x230`；`+0` field 编号、`+4` stage_index、`+8` ex_stage_index、`+0x10/+0x18` `auth_3d_list`（`std::string` 步长 `0x20`）、`+0x58` `light`（`std::string`） | `0x25D8DA` / `0x25DD78` 核对并加入 `HookSiteCheck` |
| `0xCC61078` | ModeInfo（`+0` 模式、`+0x1C` 子模式；选曲 = 2 / 5 或 6） | 与 DivaExtraModuleSets / DivaInGameSearch 共用 |
| `0xCC5EF18` → `+0x6C` / `+0x262A4` | PVSelectorSwitch 状态 / 当前高亮 PV | 同上 |
| PVSelectorSwitch 状态机 | 控制帧 `0x6EDC40` 按 `+0x6C` 跳表（0..10，表 `0x6EE6EC`），`0x67E660(this,state)` 切换。状态 6：`0x6EFCF0` 输入结果 2（确认）→ 7（播放列表标志 `+0x2592B` 为真时 → 9），结果 3 → 10。状态 7：`0x6F7C80(+0x78)` 后以难度 `+0x262C8`、版本 `+0x262CC` 及可用标志 `+0x2592C..E` 调 `0x6F7D70` 打开模式选择窗口，→ 8 | 静态反汇编；**实机已核对**（2026-12-06 日志）：确认 6→7→8，取消 8→6，开始游戏 8→6→10→-1 |
| `0x2AC970` | `GetInputState(int player)`；面板打开时玩家 0 返回玩家 1 的空输入 | 第 25 字节起特征 `49 8B 48 08 49 2B 08 48 F7 E9`（前段允许被其他 Mod 改写） |
| `0x2C8D30`（校验调用点 `0x239835`） | 语言目录 `const char*()`，用于 `language=auto` 跟随游戏语言 | 与 DivaExtraModuleSets 一致 |

舞台名可解析出所属歌曲：`STGPVnnnSmm` / `STGD2PVnnnSmm`（nnn=PV、mm=场景号，可带 `_SNOW/_RAIN/_CLONE` 后缀），`STGNSnnn` / `STGD2NSnnn` 为通用舞台，`STGAETBACK` 为 2D 背景（不列入候选）。选曲背景精灵为 `SPR_SEL_PV%03d_SONG_BG%03d`（无背景时退回 `SONG_JK`），所在精灵集 `spr_sel_pvNNN`（`rom/2d/spr_sel_pvNNN.farc`）。

`HookSiteCheck` 已加入上述输入函数特征、pv_db 获取器、语言目录调用点与难度查询字节/步长的离线核对。

## 9. 复现

- `tools/re/pe_info.py`、`slice_image.py`、`dump_rva.py`：在 Windows 上只读读取游戏映像（节表、切片、按 RVA 取字节）。
- `tools/re/offline_xref.py`：离线线性反汇编建立 call/rip 引用索引，按 RVA 反汇编（需 `capstone`）。
- `build/release/HookSiteCheck.exe <DivaMegaMix.exe>`：核对构建、Hook 点字节、4 处调用关系并演练 Detours 挂接/卸载。

## 10. 相机接管、角色显隐、Auth3D 越界防护与崩溃定位（2026-12-08 实机核对，跨项目可复用）

| RVA / 偏移 | 语义 | 实机验证与复用要点 |
| --- | --- | --- |
| `0x2FA9F0` | `UpdateCamera(uintptr_t, float, float)` | 对应 MMFreeCamera `sigUpdateCamera`；把全局 `CameraData (0xCC2B590)` 同步到渲染相机 `cam_data (0x1575300)` 并算视图/投影矩阵。**复用要点**：无需 Hook 5 个 6 字节 setter（`0x4CCD10/20/30/50/70`），只需单挂 `0x2FA9F0`；在入口改写 `CameraData` 并调用 `0x2FC3A0` 后再调用原函数，即可让视锥裁剪与渲染矩阵两套相机 100% 同步，无边缘物件被错误剔除。 |
| `0x2FC3A0` | `CameraData::calc_camera_matrix()` | 根据 `CameraData` 重算 `cmat/imat/vpmat/fv`。 |
| `0xCC2B590` | 全局 `CameraData` 单例 | `+0x00 pos`、`+0x0C intr`、`+0x18 rot_z`、`+0x1C pers`（垂直 FOV 度数）、`+0x30 clip_near`、`+0x48 use_up`、`+0x4C up`、`+0x22A discontinuity2`。正对舞台全景推荐机位：`pos=(0, 2.3, 6.5)`、`intr=(0, 1.4, 0)`、`pers=40°`、`up=(0, 1, 0)`。 |
| `0x4E3890` | `rob_chara::set_disp_flag(rob_chara*, bool)` | 对应 DSC `MIKU_DISP` 与 `pv_data::reset (0x15035D497)`；修改 `rob+0x440/+0x443` 并联动 AgeAgeAgain 部件。遍历 `pv_data+0x2BFD8`（6 项、步长 `0xA0`，`+0x18 rob_chara*`、`+0x30 disp`）置 0 并调用即可彻底隐藏角色及其阴影，无需把角色藏到地下。 |
| `0x2D2B10` | `Auth3d::Light::ctrl(Light* this)` | `+0x08` 为 `int32 light_id`（合法 `0..7`）。**经典 MSVC LTCG 易失寄存器坑**：`0x2D2B14` 把 `this` 存入 `%r9` 后调用叶子函数 `get_light_set (0x4326E0)`，返回后直接读 `0x8(%r9)`！若直接用 C++ Detours 挂 `0x4326E0`，C++ 函数体会破坏 `%r9`，导致任何含 `light` 轨道的 `.a3da`（如 `STGPV239S01`、`STGPV638S01`）在 `0x432AE0` (`light_data::get_ambient`) 读垃圾偏移 `0x2B83307630` 必崩。**正解**：给 `0x4326E0` 套手写机器码包装桩保存/恢复 `rdx/r8/r9/r10/r11`，并在 `0x2D2B10` 入口加 `id` 越界双保险。 |

### 跨项目可复用工程避坑铁律
1. **废弃占位舞台不能盲目加载**：`stage_data.bin` 中存在无任何歌曲使用且缺少 `.farc` 资产的空壳条目（实测 `STGNS027`、`STGNS028` 缺失 `.farc`），`TaskStage` 强行加载会直接终止进程（不走 SEH）。批量渲染或候选过滤必须跳过 `usedBy.empty()`。
2. **游戏内确定性崩溃抓栈**：游戏/运行库会覆盖 `SetUnhandledExceptionFilter`；须在 `Init` 注册最高优先级无锁 `AddVectoredExceptionHandler(1, ...)`，仅捕获致命硬件异常（`0xC0000005` 等），用 `CreateFileW/WriteFile` 直接同步落盘 `异常码 + 读写地址 + RtlCaptureStackBackTrace 8 层 模块+RVA`，避免在异常上下文里用 `std::mutex` 或 C++ 流死锁。
3. **4K / 高分屏 ImGui 缩放**：游戏全屏 4K 时 `DisplaySize` 为 `3840x2160`（`FramebufferScale=1.0`），不能写死 1080p 字号；须按 `clamp(DisplaySize.y / 1080.0f, 0.75f, 3.0f) * ui_scale` 动态重建字体图集并在 `ApplyUiTheme` 后单次 `ScaleAllSizes(effectiveScale)`。
4. **缩略图编码**：静态链接官方 `libwebp`（仅编核心 `webp` 目标，关闭 tools/mux/extras，DLL 仅增约 346 KB），直接从缩放后的 RGBA8 像素 `WebPEncodeRGBA` 编码 480×270 WebP（质量 85，单张 6–35 KB），比 JPEG 更小更清晰。

## 11. Auth3D 运行期 Scene / Object / Fcurve 布局（2026-12-20 核对）

详细偏移表、指令字节证据、`Fcurve::get (0x2CD590)` / `ModelTransform::get (0x2CF380)` 实测外推/插值语义与跨 CRT 原地修改铁律已沉淀至跨项目共用参考 [../../shared/docs/AUTH3D_A3DA_REFERENCE.md](../../shared/docs/AUTH3D_A3DA_REFERENCE.md) 与本项目适配总文档 [AUTH3D_STAGE_ADAPTATION.md](AUTH3D_STAGE_ADAPTATION.md)；全部 14 处特征字节均已纳入 `VerifyAuth3dPatchSites` 与 `HookSiteCheck`（含 `Object +0x118/+0x1F0/+0x2C8/+0x334/+0xB18` 与 `Fcurve +0x04/+0x10/+0x18/+0x38/+0x40`）。
