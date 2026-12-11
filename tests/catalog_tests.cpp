// 舞台目录、检索与设置写回的单元测试（自动回归，不代表实机通过）。
#include "settings.h"
#include "stage_catalog.h"
#include "thumbnail_image.h"
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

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
        CHECK(s.songSlots.size()==4);
        CHECK(s.songSlots[45].slots.size()==1 && s.songSlots[45].slots[0].stage=="STGNS001" && s.songSlots[45].slots[0].scope==SwapScope::Main);
        CHECK(s.songSlots[1].slots.size()==1 && !s.songSlots[1].slots[0].scope.has_value());
        CHECK(s.songSlots[3].slots.size()==1 && s.songSlots[3].slots[0].scope==SwapScope::All);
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
        s.songSlots.erase(10);
        {
            SongSlotConfig c45; c45.active={StageSlotKind::Song,0};
            c45.slots.push_back(StageSlotData{{},"STGNS001",SwapScope::Main,{}});
            s.songSlots[45]=c45;
            SongSlotConfig c7; c7.active={StageSlotKind::Orig,0};
            s.songSlots[7]=c7;
        }
        s.lighting=LightingMode::Original;
        s.hotkey="Ctrl+F7";
        const auto text=UpdateSettingsText(original,s);
        CHECK(text.find("; 头部注释")!=std::string::npos);
        CHECK(text.find("; pv.45 = STGPV238S01")!=std::string::npos); // 注释掉的示例保留
        CHECK(text.find("pv.10")==std::string::npos);
        CHECK(text.find("lighting = original")!=std::string::npos);
        CHECK(text.find("scope = all   ; 行尾注释")!=std::string::npos);
        CHECK(text.find("pv.45.slot.1.stage = STGNS001,main")!=std::string::npos);
        CHECK(text.find("pv.7.active = orig")!=std::string::npos);
        CHECK(text.find("hotkey = Ctrl+F7")!=std::string::npos);
        CHECK(text.find("\npv.7.active = orig")<text.find("\npv.45.active = slot.1"));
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

    // ---- 二期 M1：标题曲目与舞台别名 ----
    {
        const auto* ns=cat.FindStage(3);
        CHECK(ns && ns->titlePv==45);
        const auto* own=cat.FindStage(4);
        CHECK(own && own->titlePv==45);
        const auto* orphan=cat.FindStage(6);
        CHECK(orphan && orphan->titlePv==-1);
        const auto aliases=ParseStageAliases("# 注释\nstgns001 = \"机场|空港\"\nSTGPV045S01=\"雪夜站台\" # 尾注\nbad line\n= \"x\"\n");
        CHECK(aliases.size()==2);
        CHECK(aliases.at("STGNS001")=="机场|空港");
        CHECK(aliases.at("STGPV045S01")=="雪夜站台");
        CHECK(PrimaryAlias("机场|空港")=="机场" && PrimaryAlias("单个")=="单个");
        StageCatalog c2=cat;
        FinalizeCatalog(c2,ref,aliases);
        const auto* a=c2.FindStage(3);
        CHECK(a && a->alias=="机场");
        const auto byAlias=SearchStages(c2,"空港",StageFilter::All);
        CHECK(!byAlias.empty() && byAlias[0].stage==3);
        const auto byAlias2=SearchStages(c2,"雪夜",StageFilter::All);
        CHECK(!byAlias2.empty() && byAlias2[0].stage==4);
        CHECK(SearchStages(cat,"空港",StageFilter::All).empty());
    }
    // ---- 二期 M2：收藏 ----
    {
        const auto all=SearchStages(cat,"",StageFilter::All,{5,2});
        CHECK(all.size()==7 && all[0].stage==5 && all[1].stage==2 && all[0].favorite && all[1].favorite && !all[2].favorite);
        // 过滤后不在范围内的收藏不出现
        const auto common=SearchStages(cat,"",StageFilter::Common,{2,5});
        CHECK(!common.empty() && common[0].stage==5 && common[0].favorite);
        for(const auto& h:common) CHECK(h.stage!=2);
        // 有查询时同分收藏靠前
        const auto koi=SearchStages(cat,"恋は",StageFilter::All,{1});
        bool fav1=false;
        for(const auto& h:koi) if(h.stage==1) fav1=h.favorite;
        CHECK(fav1);
    }
    {
        auto s=ParseSettings("favorites = stgns001, STGPV045S01 ,STGNS001\nhot_switch = false\nhot_switch_pool = 12\n"
                             "thumbnail_capture = always\nthumbnail_studio = true\n"
                             "pv.28.stage.STGPV028 = STGNS001\npv.28.stage.stgpv711s01 = none\npv.29.stage.X = \n");
        CHECK((s.favorites==std::vector<std::string>{"STGNS001","STGPV045S01"}));
        CHECK(!s.hotSwitch && s.hotSwitchPool==8 && s.thumbnailCapture=="always" && s.thumbnailStudio);
        CHECK(s.songSlots.at(28).slots.at(0).perSource.size()==2);
        CHECK(s.songSlots.at(28).slots.at(0).perSource.at("STGPV711S01")=="none");
        CHECK(HasSourceMappings(s,28) && !HasSourceMappings(s,29));
        CHECK(SourceMappingsFor(s,28).size()==2);
        CHECK(IsFavorite(s,"stgns001"));
        CHECK(!ToggleFavorite(s,"STGNS001") && !IsFavorite(s,"STGNS001"));
        CHECK(ToggleFavorite(s,"stgd2ns050") && s.favorites.back()=="STGD2NS050");
        const auto text=UpdateSettingsText("enabled = true\n",s);
        CHECK(text.find("favorites = STGPV045S01,STGD2NS050")!=std::string::npos);
        CHECK(text.find("pv.28.slot.1.source.STGPV028 = STGNS001")!=std::string::npos);
        const auto back=ParseSettings(text);
        CHECK(back==s);
        CHECK(UpdateSettingsText(text,back)==text);
        // 云存档映射文本包含逐个映射
        const auto cloud=ParseSettings(FormatMappingsText(s));
        CHECK(cloud.songSlots==s.songSlots);
        CHECK(cloud.favorites==s.favorites);   // 收藏随云存档
        CHECK(SettingsTextHasKey(FormatMappingsText(s),"favorites"));
        CHECK(!SettingsTextHasKey("; favorites = A\npv.1 = STGNS001\n","favorites"));
        CHECK(HasAnyMappings(ParseSettings("favorites = STGNS001\n")));
        CHECK(CountConfiguredOverrides(s)>=1);
    }

    // ---- 云存档：旧 DivaStageSwap.ini → DivaStageSwap.dat 迁移 ----
    {
        namespace fs=std::filesystem;
        std::error_code ec;
        const fs::path dir=fs::temp_directory_path(ec)/L"DivaStageSwapCloudTest";
        fs::remove_all(dir,ec);
        fs::create_directories(dir,ec);
        const auto write=[](const fs::path& p,const char* text) { std::ofstream(p,std::ios::binary)<<text; };
        const fs::path local=dir/L"settings.ini",legacy=dir/kLegacyCloudFileName,cloud=dir/kCloudFileName;
        fs::path backup=legacy; backup+=L".migrated";
        write(local,"enabled = true\nfavorites = STGNS001,STGNS002\npv.1 = STGNS009\n");
        CHECK(MigrateLegacyCloudFile(local,legacy,cloud)==LegacyCloudMigration::None);
        write(legacy,"pv.1 = STGPV045S01\npv.28.stage.STGPV028 = STGNS001\n"); // 旧云文件：无收藏
        CHECK(MigrateLegacyCloudFile(local,legacy,cloud)==LegacyCloudMigration::Migrated);
        CHECK(fs::exists(cloud) && !fs::exists(legacy) && fs::exists(backup));
        const auto merged=LoadCombinedSettings(local,cloud);
        CHECK(ResolveTargetStage(merged,1)=="STGPV045S01");        // 映射以旧云文件为准
        CHECK(SourceMappingsFor(merged,28).size()==1);
        CHECK((merged.favorites==std::vector<std::string>{"STGNS001","STGNS002"})); // 收藏取本地
        // 新文件已存在（如从云端下载）：旧文件只改名，不覆盖新文件。
        write(legacy,"pv.1 = STGNS003\n");
        CHECK(MigrateLegacyCloudFile(local,legacy,cloud)==LegacyCloudMigration::Superseded);
        CHECK(!fs::exists(legacy) && ResolveTargetStage(LoadCombinedSettings(local,cloud),1)=="STGPV045S01");
        fs::remove_all(dir,ec);
    }

    // ---- 二期 M4：缩略图像素处理 ----
    {
        const auto r=ThumbnailCropRect(1920,1080);
        CHECK(r.w>0 && r.h>0 && r.x>=0 && r.y>=0 && r.x+r.w<=1920 && r.y+r.h<=1080);
        CHECK(std::abs(r.w*9-r.h*16)<=16);           // 16:9
        CHECK(r.y+r.h<=static_cast<int>(1080*0.83f)+1); // 避开底部歌词
        const auto w=ThumbnailCropRect(2560,1080);    // 超宽屏
        CHECK(w.x+w.w<=2560 && w.y+w.h<=1080 && std::abs(w.w*9-w.h*16)<=16);
        CHECK(ThumbnailCropRect(0,0).w==0);
        // BGRA → RGBA
        const uint8_t bgra[8]{10,20,30,0, 40,50,60,7};
        const auto rgba=ConvertToRgba8(bgra,8,2,1,CapturePixelFormat::Bgra8);
        CHECK(rgba.size()==8 && rgba[0]==30 && rgba[1]==20 && rgba[2]==10 && rgba[3]==255 && rgba[4]==60);
        // R10G10B10A2：满白
        const uint32_t white=0x3FFu|(0x3FFu<<10)|(0x3FFu<<20)|(3u<<30);
        const auto w10=ConvertToRgba8(reinterpret_cast<const uint8_t*>(&white),4,1,1,CapturePixelFormat::Rgb10A2);
        CHECK(w10.size()==4 && w10[0]==255 && w10[1]==255 && w10[2]==255);
        // PQ 黑 → 黑
        const uint32_t black=0;
        const auto pq=ConvertToRgba8(reinterpret_cast<const uint8_t*>(&black),4,1,1,CapturePixelFormat::Rgb10A2Pq);
        CHECK(pq.size()==4 && pq[0]==0 && pq[3]==255);
        // 盒式缩放：4x2 → 2x1 平均
        std::vector<uint8_t> src(4*2*4,0);
        for(int i=0;i<8;++i) { src[i*4]=static_cast<uint8_t>(i<4&&i%4<2?200:0); src[i*4+3]=255; }
        const auto out=ResizeBox(src,4,2,CaptureRect{0,0,4,2},2,1);
        CHECK(out.size()==8 && out[0]==100 && out[4]==0);
        CHECK(ThumbnailFileName("stgpv239s01")=="STGPV239S01.webp");
        CHECK(ThumbnailFileName("../x").empty() && ThumbnailFileName("A\\B").empty() && ThumbnailFileName("").empty());
    }

    if(g_failed) { std::printf("目录与设置测试：%d 项失败\n",g_failed); return 1; }
    std::printf("目录与设置测试：全部通过\n");
    return 0;
}
