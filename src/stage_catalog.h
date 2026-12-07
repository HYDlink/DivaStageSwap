#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// 舞台目录：歌曲 → 各 field 舞台，舞台 → 所属歌曲与使用歌曲。纯数据与纯逻辑，不触碰游戏内存。
namespace diva::stageswap {

struct CatalogSong {
    int32_t pvId=0;
    std::string name;      // 游戏当前区域语言歌名
    std::string reading;   // 假名读音（可能为空）
    std::string english;   // 来自可选参照表
    std::string aliases;   // 来自可选参照表与个人别名，| 分隔
    std::string source;    // 来源（原版 / 官方 DLC / 曲包名），来自可选参照表
    std::vector<int32_t> fieldStages; // 按 field 编号排列（缺号补 -1）
    // 派生
    int32_t mainStage=-1;     // 出现最多的 3D 舞台
    int32_t openingStage=-1;  // 第一个 3D 舞台场
    int distinctStages=0;     // 不同 3D 舞台数
    int stageFields=0;        // 有 3D 舞台的 field 数
    std::string key;          // 检索键
};

enum class StageKind { SongStage, SongStageD2, Common, CommonD2, Back2d, Test, Other };

struct CatalogStage {
    int32_t index=-1;
    std::string name;
    StageKind kind=StageKind::Other;
    int32_t ownerPv=-1;     // 名称中编码的 PV（STGPV045S01 → 45），否则为 -1
    int sceneNumber=0;      // 名称中的 Sxx 编号，0 表示无
    std::string variant;    // _SNOW/_RAIN/_CLONE 等后缀（不含下划线）
    std::vector<int32_t> usedBy;  // 使用该舞台的 PV（按编号排序）
    int32_t previewPv=-1;   // 预览图采用哪首歌的选曲背景：ownerPv，否则第一个使用者
    // 主标题用哪首歌：ownerPv 在 pv_db 中存在时为 ownerPv；否则（跨编号 / F2nd 舞台，如 PV28 实机用 STGPV711S01）
    // 取第一首实际使用该舞台的歌；通用舞台取代表曲目（第一首使用者）；都没有为 -1。
    int32_t titlePv=-1;
    std::string alias;      // 可选舞台别名（stage_aliases.toml），非空时作主标题
    std::string key;        // 检索键（内部名）
    std::string aliasKey;   // 检索键（别名，权重高于内部名）
};

struct StageCatalog {
    bool ready=false;
    std::string reason;     // 未就绪原因（开发者中文）
    std::vector<CatalogSong> songs;   // 按 PV 编号排序
    std::vector<CatalogStage> stages; // 按舞台下标排序（下标即 stage_index）
    uint64_t generation=0;

    const CatalogSong* FindSong(int32_t pvId) const;
    const CatalogStage* FindStage(int32_t index) const;
    const CatalogStage* FindStageByName(std::string_view name) const;
};

// 外部参照（DivaInGameSearch 的 song_aliases_reference.toml / song_aliases.toml，只读）。
struct SongReference {
    std::string original,english,translation,source,aliases;
};
// 参数 text 为参照表全文；解析 “PVID = "别名" # 原名 | 英文名 | Mod译名 | 来源” 行。
std::map<int32_t,SongReference> ParseSongReference(std::string_view text);

// 舞台别名表（mods/DivaStageSwap/stage_aliases.toml，可选、只读）：每行 “STGPV239S01 = "机场"”，# 开头为注释。
// 键转大写；值可用 | 分隔多个别名，第一个作主标题，其余只参与检索。
std::map<std::string,std::string> ParseStageAliases(std::string_view text);

// 名称解析：STGPV045S01 / STGD2PV218S02_SNOW / STGNS001 / STGD2NS050 / STGAETBACK。
void ClassifyStageName(CatalogStage& stage);
// 计算派生字段（主舞台、开场舞台、使用者、预览来源、检索键）。stages 必须已填 index/name。
void FinalizeCatalog(StageCatalog& catalog,const std::map<int32_t,SongReference>& reference={},
                     const std::map<std::string,std::string>& stageAliases={});
// 别名的第一项（主标题用）。
std::string PrimaryAlias(std::string_view aliases);

// ---- 检索（与 DivaInGameSearch 一致的规范化：NFKC、小写、片假名→平假名、去分隔符、假名转罗马音） ----
std::string NormalizeSearch(std::string_view text);
std::string RomanizeKana(std::string_view text);

struct StageHit {
    int32_t stage=-1;
    int score=0;
    int32_t viaPv=-1;   // 因哪首歌匹配（歌曲名命中时为该歌曲）
    bool favorite=false; // 收藏舞台
};
enum class StageFilter { All, SongStages, Common };
// 在舞台目录中检索：空查询返回全部；歌曲名/读音/别名/PV 编号命中时返回该歌曲用到的所有舞台。
// favorites 为收藏舞台下标（收藏顺序）：空查询时按收藏顺序置顶；有查询时同分的收藏舞台排在前面。
std::vector<StageHit> SearchStages(const StageCatalog& catalog,std::string_view query,StageFilter filter,
                                   const std::vector<int32_t>& favorites={});

}
