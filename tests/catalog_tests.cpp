// 舞台目录、检索与设置写回的单元测试（自动回归，不代表实机通过）。
#include "settings.h"
#include "stage_catalog.h"
#include <cstdio>
#include <string>

using namespace diva::stageswap;

static int g_failed=0;
#define CHECK(cond) do { if(!(cond)) { std::printf("失败 %s:%d  %s\n",__FILE__,__LINE__,#cond); ++g_failed; } } while(0)

static CatalogStage Stage(int32_t i,const char* n) { CatalogStage s; s.index=i; s.name=n; return s; }

int main() {
    // ---- 舞台名解析 ----
    {
        auto s=Stage(0,"STGPV045S01"); ClassifyStageName(s);
        CHECK(s.kind==StageKind::SongStage && s.ownerPv==45 && s.sceneNumber==1 && s.variant.empty());
        s=Stage(0,"STGD2PV218S02_SNOW"); ClassifyStageName(s);
        CHECK(s.kind==StageKind::SongStageD2 && s.ownerPv==218 && s.sceneNumber==2 && s.variant=="SNOW");
        s=Stage(0,"STGNS001"); ClassifyStageName(s);
        CHECK(s.kind==StageKind::Common && s.sceneNumber==1 && s.ownerPv==-1);
        s=Stage(0,"STGD2NS050"); ClassifyStageName(s);
        CHECK(s.kind==StageKind::CommonD2 && s.sceneNumber==50);
        s=Stage(0,"STGAETBACK"); ClassifyStageName(s);
        CHECK(s.kind==StageKind::Back2d);
        s=Stage(0,"STGTST003"); ClassifyStageName(s);
        CHECK(s.kind==StageKind::Test);
        s=Stage(0,"STGPV7001S01"); ClassifyStageName(s);
        CHECK(s.kind==StageKind::SongStage && s.ownerPv==7001);
        s=Stage(0,"MYMODSTAGE"); ClassifyStageName(s);
        CHECK(s.kind==StageKind::Other && s.ownerPv==-1);
        s=Stage(0,"STGPV045X01"); ClassifyStageName(s);
        CHECK(s.kind==StageKind::Other);
    }

    // ---- 检索规范化 ----
    CHECK(NormalizeSearch("ＡＢＣ Def")=="abcdef");
    CHECK(NormalizeSearch("ワールド")==NormalizeSearch("わーるど"));
    CHECK(RomanizeKana("こいはせんそう")=="koihasensou");
    CHECK(RomanizeKana("ちゃっと")=="chatto");

    // ---- 参照表解析 ----
    {
        const auto ref=ParseSongReference(
            "# 注释\n[song]\n1 = \"爱言叶|LW\" # 恋は戦争 | Love is War | 恋爱战争 / 戀愛戰爭 | 原版\n"
            "45 = \"\" # Dear | Dear |  | 官方 DLC\n"
            "bad = \"x\"\n");
        CHECK(ref.size()==2);
        CHECK(ref.at(1).original=="恋は戦争" && ref.at(1).english=="Love is War" && ref.at(1).source=="原版");
        CHECK(ref.at(1).aliases=="爱言叶|LW");
        CHECK(ref.at(1).translation=="恋爱战争 / 戀愛戰爭");
        CHECK(ref.at(45).translation.empty());
    }

    // ---- 目录派生与检索 ----
    StageCatalog cat;
    cat.stages={Stage(0,"STGAETBACK"),Stage(1,"STGPV001S01"),Stage(2,"STGPV001S02"),Stage(3,"STGNS001"),
                Stage(4,"STGPV045S01"),Stage(5,"STGD2NS050"),Stage(6,"STGPV999S01"),Stage(7,"MYMODSTAGE")};
    {
        CatalogSong s1; s1.pvId=1; s1.name="恋は戦争"; s1.reading="こいはせんそう";
        s1.fieldStages={-1,1,2,2,2,0,2};
        CatalogSong s45; s45.pvId=45; s45.name="Dear";
        s45.fieldStages={-1,4,4,3,4};
        CatalogSong s7; s7.pvId=7001; s7.name="Mod Song";
        s7.fieldStages={-1,7,3};
        CatalogSong s2d; s2d.pvId=300; s2d.name="2D PV";
        s2d.fieldStages={-1,0,0};
        cat.songs={s45,s1,s7,s2d};
    }
    std::map<int32_t,SongReference> ref;
    ref[1].english="Love is War"; ref[1].translation="恋爱战争"; ref[1].source="原版";
    FinalizeCatalog(cat,ref);
    {
        const auto* s1=cat.FindSong(1);
        CHECK(s1 && s1->mainStage==2 && s1->openingStage==1 && s1->distinctStages==2 && s1->stageFields==5);
        CHECK(s1->english=="Love is War");
        const auto* s45=cat.FindSong(45);
        CHECK(s45 && s45->mainStage==4 && s45->distinctStages==2);
        const auto* s2d=cat.FindSong(300);
        CHECK(s2d && s2d->mainStage==-1 && s2d->stageFields==0);
        const auto* ns=cat.FindStage(3);
        CHECK(ns && (ns->usedBy==std::vector<int32_t>{45,7001}) && ns->previewPv==45);
        const auto* own=cat.FindStage(4);
        CHECK(own && own->ownerPv==45 && own->previewPv==45);
        const auto* orphan=cat.FindStage(6);
        CHECK(orphan && orphan->ownerPv==999 && orphan->previewPv==-1 && orphan->usedBy.empty());
        const auto* mod=cat.FindStage(7);
        CHECK(mod && mod->previewPv==7001);
        CHECK(cat.FindStageByName("stgns001")==ns);
    }
    {
        // 空查询：全部舞台（不含 2D 背景）
        const auto all=SearchStages(cat,"",StageFilter::All);
        CHECK(all.size()==7);
        bool hasBack=false;
        for(const auto& h:all) if(h.stage==0) hasBack=true;
        CHECK(!hasBack);
        // 歌名命中：返回该曲所有 3D 舞台，主舞台在前
        const auto koi=SearchStages(cat,"恋は",StageFilter::All);
        CHECK(koi.size()>=2 && koi[0].stage==2 && koi[1].stage==1 && koi[0].viaPv==1);
        // 罗马音 / 英文 / 译名
        CHECK(!SearchStages(cat,"koiha",StageFilter::All).empty());
        CHECK(!SearchStages(cat,"love is war",StageFilter::All).empty());
        CHECK(!SearchStages(cat,"恋爱战争",StageFilter::All).empty());
        // PV 编号
        const auto n45=SearchStages(cat,"45",StageFilter::All);
        CHECK(!n45.empty() && n45[0].stage==4);
        const auto pv45=SearchStages(cat,"pv045",StageFilter::All);
        CHECK(!pv45.empty() && pv45[0].stage==4);
        // 舞台名
        const auto byName=SearchStages(cat,"stgns001",StageFilter::All);
        CHECK(!byName.empty() && byName[0].stage==3);
        // 过滤
        for(const auto& h:SearchStages(cat,"",StageFilter::Common)) CHECK(h.stage==3 || h.stage==5);
        for(const auto& h:SearchStages(cat,"",StageFilter::SongStages)) CHECK(h.stage!=3 && h.stage!=5);
        CHECK(SearchStages(cat,"zzzz-not-found",StageFilter::All).empty());
    }

    // ---- 设置：单曲范围与写回 ----
    {
        auto s=ParseSettings("enabled = true\nscope = all\npv.45 = stgns001,main\npv.1 = STGD2NS050\npv.2 = none\npv.3 = STGNS001|all\n");
        CHECK(s.perPv.size()==4);
        CHECK(s.perPv[45].stage=="STGNS001" && s.perPv[45].scope==SwapScope::Main);
        CHECK(!s.perPv[1].scope.has_value());
        CHECK(s.perPv[3].scope==SwapScope::All);
        auto t=ResolveTarget(s,45);
        CHECK(t.stage=="STGNS001" && t.scope==SwapScope::Main && t.fromSong);
        t=ResolveTarget(s,1);
        CHECK(t.stage=="STGD2NS050" && t.scope==SwapScope::All);
        t=ResolveTarget(s,2);
        CHECK(t.stage.empty() && t.fromSong);
        t=ResolveTarget(s,99);
        CHECK(t.stage.empty() && !t.fromSong);
        s.enabled=false;
        CHECK(ResolveTarget(s,45).stage.empty());
    }
    {
        const std::string original=
            "\xEF\xBB\xBF; 头部注释\r\nenabled = true\r\n\r\n; 全局\r\ntarget_stage =\r\n; pv.45 = STGPV238S01\r\npv.10 = STGNS001\r\n"
            "scope = all ; 行尾注释\r\nlighting = target\r\n";
        SwapSettings s=ParseSettings(original);
        s.perPv.erase(10);
        s.perPv[45]=PvOverride{"STGNS001",SwapScope::Main};
        s.perPv[7]=PvOverride{"none",std::nullopt};
        s.lighting=LightingMode::Original;
        s.hotkey="Ctrl+F7";
        const auto text=UpdateSettingsText(original,s);
        CHECK(text.find("; 头部注释")!=std::string::npos);
        CHECK(text.find("; pv.45 = STGPV238S01")!=std::string::npos); // 注释掉的示例保留
        CHECK(text.find("pv.10")==std::string::npos);
        CHECK(text.find("lighting = original")!=std::string::npos);
        CHECK(text.find("scope = all   ; 行尾注释")!=std::string::npos);
        CHECK(text.find("pv.45 = STGNS001,main")!=std::string::npos);
        CHECK(text.find("pv.7 = none")!=std::string::npos);
        CHECK(text.find("hotkey = Ctrl+F7")!=std::string::npos);
        CHECK(text.find("\npv.7 = none")<text.find("\npv.45 = STGNS001"));
        // 往返一致
        const auto back=ParseSettings(text);
        CHECK(back==s);
        // 再写一次不应重复追加
        const auto again=UpdateSettingsText(text,back);
        CHECK(again==text);
    }
    {
        const auto hk=ParseHotkey("ctrl+shift+f7");
        CHECK(hk.valid && hk.ctrl && hk.shift && !hk.alt && FormatHotkey(hk)=="Ctrl+Shift+F7");
        CHECK(!ParseHotkey("F13").valid);
        CHECK(ParseHotkey("k").valid && FormatHotkey(ParseHotkey("k"))=="K");
    }

    if(g_failed) { std::printf("目录与设置测试：%d 项失败\n",g_failed); return 1; }
    std::printf("目录与设置测试：全部通过\n");
    return 0;
}
