#include "stage_catalog.h"
#include <Windows.h>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <set>
#include <sstream>
#include <unordered_map>

namespace diva::stageswap {
namespace {
std::wstring WideOf(std::string_view text) {
    if(text.empty()) return {};
    const int n=MultiByteToWideChar(CP_UTF8,0,text.data(),static_cast<int>(text.size()),nullptr,0);
    std::wstring out(static_cast<size_t>(std::max(n,0)),L'\0');
    if(n>0) MultiByteToWideChar(CP_UTF8,0,text.data(),static_cast<int>(text.size()),out.data(),n);
    return out;
}
std::string Utf8Of(std::wstring_view text) {
    if(text.empty()) return {};
    const int n=WideCharToMultiByte(CP_UTF8,0,text.data(),static_cast<int>(text.size()),nullptr,0,nullptr,nullptr);
    std::string out(static_cast<size_t>(std::max(n,0)),'\0');
    if(n>0) WideCharToMultiByte(CP_UTF8,0,text.data(),static_cast<int>(text.size()),out.data(),n,nullptr,nullptr);
    return out;
}
std::string Trim(std::string_view sv) {
    const auto begin=sv.find_first_not_of(" \t\r\n");
    if(begin==sv.npos) return {};
    const auto end=sv.find_last_not_of(" \t\r\n");
    return std::string(sv.substr(begin,end-begin+1));
}
bool AllDigits(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(),s.end(),[](char c){ return c>='0' && c<='9'; });
}
// 从 pos 起读取十进制数字；返回读到的位数。
size_t ReadNumber(std::string_view s,size_t pos,int& value) {
    size_t n=0;
    value=0;
    while(pos+n<s.size() && s[pos+n]>='0' && s[pos+n]<='9' && n<7) { value=value*10+(s[pos+n]-'0'); ++n; }
    return n;
}
std::string RomanizeVariant(std::string text) {
    const std::pair<std::string,std::string> pairs[]={{"shi","si"},{"chi","ti"},{"tsu","tu"},{"fu","hu"},{"ji","zi"},{"ou","o"},{"oo","o"},{"uu","u"}};
    for(const auto& [a,b]:pairs) { size_t p=0; while((p=text.find(a,p))!=std::string::npos) { text.replace(p,a.size(),b); p+=b.size(); } }
    return text;
}
bool IsBackStage(const CatalogStage* st) {
    return st && (st->kind==StageKind::Back2d);
}
int KindGroup(StageKind k) {
    switch(k) {
    case StageKind::SongStage: case StageKind::SongStageD2: return 0;
    case StageKind::Other: return 1;
    case StageKind::Common: case StageKind::CommonD2: return 2;
    case StageKind::Test: return 3;
    default: return 4;
    }
}
}

const CatalogSong* StageCatalog::FindSong(int32_t pvId) const {
    const auto it=std::lower_bound(songs.begin(),songs.end(),pvId,[](const CatalogSong& s,int32_t id){ return s.pvId<id; });
    return it!=songs.end() && it->pvId==pvId ? &*it : nullptr;
}
const CatalogStage* StageCatalog::FindStage(int32_t index) const {
    if(index<0) return nullptr;
    if(static_cast<size_t>(index)<stages.size() && stages[index].index==index) return &stages[index];
    const auto it=std::find_if(stages.begin(),stages.end(),[&](const CatalogStage& s){ return s.index==index; });
    return it!=stages.end() ? &*it : nullptr;
}
const CatalogStage* StageCatalog::FindStageByName(std::string_view name) const {
    for(const auto& s:stages) if(_stricmp(s.name.c_str(),std::string(name).c_str())==0) return &s;
    return nullptr;
}

std::map<int32_t,SongReference> ParseSongReference(std::string_view text) {
    std::map<int32_t,SongReference> out;
    std::istringstream in{std::string(text)};
    std::string line;
    while(std::getline(in,line)) {
        if(!line.empty() && line.back()=='\r') line.pop_back();
        const auto eq=line.find('=');
        if(eq==std::string::npos) continue;
        const auto idText=Trim(std::string_view(line).substr(0,eq));
        if(!AllDigits(idText) || idText.size()>7) continue;
        const int32_t id=std::atoi(idText.c_str());
        if(id<=0) continue;
        SongReference ref;
        size_t p=line.find('"',eq);
        size_t afterValue=eq+1;
        if(p!=std::string::npos) {
            std::string value;
            size_t i=p+1;
            for(;i<line.size();++i) {
                if(line[i]=='\\' && i+1<line.size()) { value+=line[++i]; continue; }
                if(line[i]=='"') break;
                value+=line[i];
            }
            ref.aliases=value;
            afterValue=i+1;
        }
        const auto hash=line.find('#',afterValue);
        if(hash!=std::string::npos) {
            std::vector<std::string> cols;
            std::string rest=line.substr(hash+1);
            size_t start=0;
            while(true) {
                const auto bar=rest.find(" | ",start);
                cols.push_back(Trim(std::string_view(rest).substr(start,bar==std::string::npos?std::string::npos:bar-start)));
                if(bar==std::string::npos) break;
                start=bar+3;
            }
            // 原名中可能含有 " | "，从右往左取：来源、译名、英文名，其余为原名。
            if(cols.size()>=4) {
                ref.source=cols.back(); cols.pop_back();
                ref.translation=cols.back(); cols.pop_back();
                ref.english=cols.back(); cols.pop_back();
                std::string orig;
                for(size_t i=0;i<cols.size();++i) { if(i) orig+=" | "; orig+=cols[i]; }
                ref.original=orig;
            } else if(!cols.empty()) {
                ref.original=cols.front();
            }
        }
        out[id]=std::move(ref);
    }
    return out;
}

std::map<std::string,std::string> ParseStageAliases(std::string_view text) {
    std::map<std::string,std::string> out;
    std::istringstream in{std::string(text)};
    std::string line;
    while(std::getline(in,line)) {
        if(!line.empty() && line.back()=='\r') line.pop_back();
        if(line.size()>=3 && static_cast<unsigned char>(line[0])==0xEF && static_cast<unsigned char>(line[1])==0xBB
           && static_cast<unsigned char>(line[2])==0xBF) line.erase(0,3);
        const auto trimmed=Trim(line);
        if(trimmed.empty() || trimmed[0]=='#' || trimmed[0]=='[') continue;
        const auto eq=line.find('=');
        if(eq==std::string::npos) continue;
        std::string key=Trim(std::string_view(line).substr(0,eq));
        if(key.size()>=2 && key.front()=='"' && key.back()=='"') key=key.substr(1,key.size()-2);
        for(char& c:key) c=static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if(key.empty() || key.find_first_of(" \t")!=std::string::npos) continue;
        std::string value;
        const auto q=line.find('"',eq);
        if(q!=std::string::npos) {
            for(size_t i=q+1;i<line.size();++i) {
                if(line[i]=='\\' && i+1<line.size()) { value+=line[++i]; continue; }
                if(line[i]=='"') break;
                value+=line[i];
            }
        } else {
            auto rest=std::string_view(line).substr(eq+1);
            if(const auto h=rest.find('#');h!=std::string_view::npos) rest=rest.substr(0,h);
            value=Trim(rest);
        }
        value=Trim(value);
        if(!value.empty()) out[key]=value;
    }
    return out;
}

std::string PrimaryAlias(std::string_view aliases) {
    const auto bar=aliases.find('|');
    return Trim(aliases.substr(0,bar));
}

void ClassifyStageName(CatalogStage& st) {
    std::string up=st.name;
    for(char& c:up) c=static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    st.kind=StageKind::Other;
    st.ownerPv=-1;
    st.sceneNumber=0;
    st.variant.clear();
    std::string_view s=up;
    if(const auto us=s.find('_');us!=std::string_view::npos) { st.variant=std::string(s.substr(us+1)); s=s.substr(0,us); }
    if(s=="STGAETBACK" || s=="STGRESULTBACK") { st.kind=StageKind::Back2d; return; }
    if(s.rfind("STGTST",0)==0) { st.kind=StageKind::Test; return; }
    auto parseSong=[&](size_t prefix,StageKind kind) {
        int pv=0,scene=0;
        const size_t n=ReadNumber(s,prefix,pv);
        if(!n) return false;
        size_t pos=prefix+n;
        if(pos<s.size()) {
            if(s[pos]!='S') return false;
            const size_t m=ReadNumber(s,pos+1,scene);
            if(!m || pos+1+m!=s.size()) return false;
        }
        st.kind=kind; st.ownerPv=pv; st.sceneNumber=scene;
        return true;
    };
    auto parseCommon=[&](size_t prefix,StageKind kind) {
        int num=0;
        const size_t n=ReadNumber(s,prefix,num);
        if(!n || prefix+n!=s.size()) return false;
        st.kind=kind; st.sceneNumber=num;
        return true;
    };
    if(s.rfind("STGPV",0)==0 && parseSong(5,StageKind::SongStage)) return;
    if(s.rfind("STGD2PV",0)==0 && parseSong(7,StageKind::SongStageD2)) return;
    if(s.rfind("STGNS",0)==0 && parseCommon(5,StageKind::Common)) return;
    if(s.rfind("STGD2NS",0)==0 && parseCommon(7,StageKind::CommonD2)) return;
}

std::string NormalizeSearch(std::string_view text) {
    auto w=WideOf(text);
    if(w.empty()) return {};
    int n=NormalizeString(NormalizationKC,w.data(),static_cast<int>(w.size()),nullptr,0);
    if(n>0) {
        std::wstring tmp(static_cast<size_t>(n),L'\0');
        const int count=NormalizeString(NormalizationKC,w.data(),static_cast<int>(w.size()),tmp.data(),n);
        if(count>0) { tmp.resize(static_cast<size_t>(count)); w=tmp; }
    }
    n=LCMapStringEx(LOCALE_NAME_INVARIANT,LCMAP_LOWERCASE,w.data(),static_cast<int>(w.size()),nullptr,0,nullptr,nullptr,0);
    if(n>0) {
        std::wstring lower(static_cast<size_t>(n),L'\0');
        if(LCMapStringEx(LOCALE_NAME_INVARIANT,LCMAP_LOWERCASE,w.data(),static_cast<int>(w.size()),lower.data(),n,nullptr,nullptr,0)>0) w=lower;
    }
    std::wstring out;
    for(auto ch:w) {
        if(ch>=L'ァ' && ch<=L'ヶ') ch-=0x60;
        if(ch>=L'A' && ch<=L'Z') ch+=32;
        if(ch==L'ō' || ch==L'ô') { out+=L"ou"; continue; }
        if(ch==L'ū' || ch==L'û') { out+=L"uu"; continue; }
        if(ch<=0x20 || ch==L'・' || ch==L'_' || ch==L'-' || ch==L'\'' || ch==L'　') continue;
        out+=ch;
    }
    return Utf8Of(out);
}

std::string RomanizeKana(std::string_view text) {
    static const std::unordered_map<wchar_t,std::string> table={
        {L'あ',"a"},{L'い',"i"},{L'う',"u"},{L'え',"e"},{L'お',"o"},
        {L'か',"ka"},{L'き',"ki"},{L'く',"ku"},{L'け',"ke"},{L'こ',"ko"},
        {L'さ',"sa"},{L'し',"shi"},{L'す',"su"},{L'せ',"se"},{L'そ',"so"},
        {L'た',"ta"},{L'ち',"chi"},{L'つ',"tsu"},{L'て',"te"},{L'と',"to"},
        {L'な',"na"},{L'に',"ni"},{L'ぬ',"nu"},{L'ね',"ne"},{L'の',"no"},
        {L'は',"ha"},{L'ひ',"hi"},{L'ふ',"fu"},{L'へ',"he"},{L'ほ',"ho"},
        {L'ま',"ma"},{L'み',"mi"},{L'む',"mu"},{L'め',"me"},{L'も',"mo"},
        {L'や',"ya"},{L'ゆ',"yu"},{L'よ',"yo"},{L'ら',"ra"},{L'り',"ri"},{L'る',"ru"},{L'れ',"re"},{L'ろ',"ro"},
        {L'わ',"wa"},{L'を',"wo"},{L'ん',"n"},{L'が',"ga"},{L'ぎ',"gi"},{L'ぐ',"gu"},{L'げ',"ge"},{L'ご',"go"},
        {L'ざ',"za"},{L'じ',"ji"},{L'ず',"zu"},{L'ぜ',"ze"},{L'ぞ',"zo"},{L'だ',"da"},{L'ぢ',"ji"},{L'づ',"zu"},{L'で',"de"},{L'ど',"do"},
        {L'ば',"ba"},{L'び',"bi"},{L'ぶ',"bu"},{L'べ',"be"},{L'ぼ',"bo"},{L'ぱ',"pa"},{L'ぴ',"pi"},{L'ぷ',"pu"},{L'ぺ',"pe"},{L'ぽ',"po"},
        {L'ぁ',"a"},{L'ぃ',"i"},{L'ぅ',"u"},{L'ぇ',"e"},{L'ぉ',"o"},{L'ゃ',"ya"},{L'ゅ',"yu"},{L'ょ',"yo"},{L'ゔ',"vu"}};
    static const std::map<std::wstring,std::string> foreign={
        {L"しぇ","she"},{L"じぇ","je"},{L"ちぇ","che"},{L"てぃ","ti"},{L"でぃ","di"},{L"とぅ","tu"},{L"どぅ","du"},
        {L"ふぁ","fa"},{L"ふぃ","fi"},{L"ふぇ","fe"},{L"ふぉ","fo"},{L"うぃ","wi"},{L"うぇ","we"},{L"うぉ","wo"},
        {L"ゔぁ","va"},{L"ゔぃ","vi"},{L"ゔぇ","ve"},{L"ゔぉ","vo"}};
    const auto w=WideOf(NormalizeSearch(text));
    std::string out;
    bool doubleNext=false;
    for(size_t i=0;i<w.size();++i) {
        if(w[i]==L'っ') { doubleNext=true; continue; }
        if(w[i]==L'ー') { if(!out.empty()) out+=out.back(); continue; }
        if(i+1<w.size()) {
            if(const auto pair=foreign.find(w.substr(i,2));pair!=foreign.end()) {
                if(doubleNext) out+=pair->second.front();
                out+=pair->second; doubleNext=false; ++i; continue;
            }
        }
        const auto it=table.find(w[i]);
        if(it==table.end()) { out+=Utf8Of(std::wstring(1,w[i])); doubleNext=false; continue; }
        auto syllable=it->second;
        if(i+1<w.size() && (w[i+1]==L'ゃ' || w[i+1]==L'ゅ' || w[i+1]==L'ょ') && syllable.back()=='i') {
            syllable.pop_back();
            if(syllable=="sh" || syllable=="ch" || syllable=="j") syllable+=table.at(w[++i]).substr(1);
            else syllable+=table.at(w[++i]);
        }
        if(doubleNext && !syllable.empty()) out+=syllable.front();
        doubleNext=false;
        out+=syllable;
    }
    return out;
}

void FinalizeCatalog(StageCatalog& cat,const std::map<int32_t,SongReference>& reference,
                     const std::map<std::string,std::string>& stageAliases) {
    std::sort(cat.songs.begin(),cat.songs.end(),[](const CatalogSong& a,const CatalogSong& b){ return a.pvId<b.pvId; });
    std::sort(cat.stages.begin(),cat.stages.end(),[](const CatalogStage& a,const CatalogStage& b){ return a.index<b.index; });
    for(auto& st:cat.stages) {
        ClassifyStageName(st);
        st.usedBy.clear();
        st.key="\n"+NormalizeSearch(st.name)+"\n";
        st.alias.clear();
        st.aliasKey.clear();
        std::string up=st.name;
        for(char& c:up) c=static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if(const auto it=stageAliases.find(up);it!=stageAliases.end()) {
            st.alias=PrimaryAlias(it->second);
            std::string all=it->second;
            std::replace(all.begin(),all.end(),'|','\n');
            std::istringstream lines(all);
            std::string line;
            st.aliasKey="\n";
            while(std::getline(lines,line)) { const auto k=NormalizeSearch(line); if(!k.empty()) st.aliasKey+=k+"\n"; }
            if(st.aliasKey=="\n") st.aliasKey.clear();
        }
    }
    std::unordered_map<int32_t,CatalogStage*> byIndex;
    for(auto& st:cat.stages) byIndex[st.index]=&st;
    auto stageOf=[&](int32_t i)->CatalogStage* { const auto it=byIndex.find(i); return it==byIndex.end()?nullptr:it->second; };

    for(auto& song:cat.songs) {
        if(const auto it=reference.find(song.pvId);it!=reference.end()) {
            const auto& ref=it->second;
            if(song.english.empty()) song.english=ref.english;
            if(song.source.empty()) song.source=ref.source;
            std::string aliases=ref.aliases;
            if(!ref.translation.empty()) { if(!aliases.empty()) aliases+="|"; aliases+=ref.translation; }
            if(!ref.original.empty() && ref.original!=song.name) { if(!aliases.empty()) aliases+="|"; aliases+=ref.original; }
            if(!aliases.empty()) { if(!song.aliases.empty()) song.aliases+="|"; song.aliases+=aliases; }
            if(song.name.empty()) song.name=ref.original;
        }
        std::map<int32_t,int> counts;
        std::map<int32_t,size_t> firstSeen;
        song.openingStage=-1;
        song.stageFields=0;
        for(size_t i=0;i<song.fieldStages.size();++i) {
            const int32_t idx=song.fieldStages[i];
            if(idx<0) continue;
            const auto* st=stageOf(idx);
            if(IsBackStage(st)) continue;
            ++song.stageFields;
            if(song.openingStage<0) song.openingStage=idx;
            if(!counts.contains(idx)) firstSeen[idx]=i;
            ++counts[idx];
        }
        song.mainStage=-1;
        int best=0;
        for(const auto& [idx,count]:counts) {
            if(count>best || (count==best && firstSeen[idx]<firstSeen[song.mainStage])) { best=count; song.mainStage=idx; }
        }
        song.distinctStages=static_cast<int>(counts.size());
        for(const auto& [idx,count]:counts) {
            (void)count;
            if(auto* st=stageOf(idx)) st->usedBy.push_back(song.pvId);
        }
        // 检索键：歌名、读音、罗马音及其变体、英文名、别名、来源。
        std::string key="\n"+NormalizeSearch(song.name)+"\n";
        if(!song.reading.empty()) {
            const auto r=RomanizeKana(song.reading);
            key+=NormalizeSearch(song.reading)+"\n"+r+"\n"+RomanizeVariant(r)+"\n";
        }
        if(!song.english.empty()) key+=NormalizeSearch(song.english)+"\n";
        std::string aliases=song.aliases;
        std::replace(aliases.begin(),aliases.end(),'|','\n');
        std::replace(aliases.begin(),aliases.end(),'/','\n');
        std::istringstream lines(aliases);
        std::string line;
        while(std::getline(lines,line)) { const auto k=NormalizeSearch(line); if(!k.empty()) key+=k+"\n"; }
        if(!song.source.empty()) key+=NormalizeSearch(song.source)+"\n";
        song.key=std::move(key);
    }
    for(auto& st:cat.stages) {
        std::sort(st.usedBy.begin(),st.usedBy.end());
        st.usedBy.erase(std::unique(st.usedBy.begin(),st.usedBy.end()),st.usedBy.end());
        st.previewPv=-1;
        if(st.ownerPv>0 && cat.FindSong(st.ownerPv)) st.previewPv=st.ownerPv;
        else if(!st.usedBy.empty()) st.previewPv=st.usedBy.front();
        // 主标题：本主存在时用本主；否则用第一首实际使用者（F2nd / 跨编号舞台、通用舞台的代表曲目）。
        st.titlePv=st.previewPv;
    }
}

std::vector<StageHit> SearchStages(const StageCatalog& cat,std::string_view query,StageFilter filter,
                                   const std::vector<int32_t>& favorites) {
    const auto needle=NormalizeSearch(query);
    std::vector<std::string> words;
    {
        std::istringstream tokens{std::string(query)};
        std::string w;
        while(tokens>>w) { const auto k=NormalizeSearch(w); if(!k.empty()) words.push_back(k); }
    }
    auto pass=[&](const CatalogStage& st) {
        if(st.kind==StageKind::Back2d) return false;
        switch(filter) {
        case StageFilter::SongStages: return st.kind==StageKind::SongStage || st.kind==StageKind::SongStageD2 || st.kind==StageKind::Other;
        case StageFilter::Common: return st.kind==StageKind::Common || st.kind==StageKind::CommonD2;
        default: return st.kind!=StageKind::Test || !needle.empty();
        }
    };
    std::unordered_map<int32_t,StageHit> hits;
    auto add=[&](int32_t stage,int score,int32_t via) {
        auto& h=hits[stage];
        if(score>h.score) { h.stage=stage; h.score=score; h.viaPv=via; }
    };
    int number=-1;
    {
        std::string digits=needle;
        if(digits.rfind("pv",0)==0) digits=digits.substr(2);
        if(AllDigits(digits) && digits.size()<=7) number=std::atoi(digits.c_str());
    }
    for(const auto& st:cat.stages) {
        if(!pass(st)) continue;
        if(needle.empty()) { add(st.index,1,-1); continue; }
        if(number>=0 && st.ownerPv==number) add(st.index,1000,number);
        if(!st.aliasKey.empty()) {
            // 舞台别名权重高于内部名与歌名。
            if(st.aliasKey.find("\n"+needle+"\n")!=std::string::npos) add(st.index,960,-1);
            else if(st.aliasKey.find("\n"+needle)!=std::string::npos) add(st.index,890,-1);
            else if(st.aliasKey.find(needle)!=std::string::npos) add(st.index,720,-1);
        }
        const auto& key=st.key;
        if(key=="\n"+needle+"\n") add(st.index,950,-1);
        else if(key.find("\n"+needle)!=std::string::npos) add(st.index,850,-1);
        else if(key.find(needle)!=std::string::npos) add(st.index,600,-1);
    }
    if(!needle.empty()) {
        for(const auto& song:cat.songs) {
            int score=0;
            if(number>=0 && song.pvId==number) score=1000;
            else if(song.key.find("\n"+needle+"\n")!=std::string::npos) score=880;
            else if(song.key.find("\n"+needle)!=std::string::npos) score=700;
            else if(song.key.find(needle)!=std::string::npos) score=500;
            else if(!words.empty() && std::all_of(words.begin(),words.end(),[&](const std::string& t){ return song.key.find(t)!=std::string::npos; })) score=300;
            if(!score) continue;
            std::set<int32_t> stages(song.fieldStages.begin(),song.fieldStages.end());
            for(const int32_t idx:stages) {
                const auto* st=cat.FindStage(idx);
                if(!st || !pass(*st)) continue;
                // 本曲主舞台排在本曲其他舞台之前。
                add(idx,score+(idx==song.mainStage?2:0),song.pvId);
            }
        }
    }
    // 收藏：空查询时按收藏顺序置顶（rank 越小越前）；有查询时只在同分时优先。
    std::unordered_map<int32_t,int> favRank;
    for(size_t i=0;i<favorites.size();++i) favRank.emplace(favorites[i],static_cast<int>(i));
    std::vector<StageHit> out;
    out.reserve(hits.size());
    for(auto& [idx,h]:hits) {
        h.favorite=favRank.contains(h.stage);
        out.push_back(h);
    }
    const bool emptyQuery=needle.empty();
    std::sort(out.begin(),out.end(),[&](const StageHit& a,const StageHit& b){
        if(emptyQuery && a.favorite!=b.favorite) return a.favorite;
        if(emptyQuery && a.favorite && b.favorite) return favRank.at(a.stage)<favRank.at(b.stage);
        if(a.score!=b.score) return a.score>b.score;
        if(a.favorite!=b.favorite) return a.favorite;
        const auto* x=cat.FindStage(a.stage);
        const auto* y=cat.FindStage(b.stage);
        const int gx=KindGroup(x->kind),gy=KindGroup(y->kind);
        if(gx!=gy) return gx<gy;
        const int32_t px=x->ownerPv>0?x->ownerPv:x->previewPv,py=y->ownerPv>0?y->ownerPv:y->previewPv;
        if(gx==0 && px!=py) return px<py;
        if(x->sceneNumber!=y->sceneNumber && gx!=1) return x->sceneNumber<y->sceneNumber;
        return x->index<y->index;
    });
    return out;
}

}
