#include "settings.h"
#include <Windows.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>
#include <vector>

namespace diva::stageswap {
namespace {
bool KeepOriginalText(std::string_view stage);
constexpr const char* kPvSectionMarker="; ==== 单曲设置";

std::string Trim(std::string_view sv) {
    const auto begin=sv.find_first_not_of(" \t\r\n");
    if(begin==sv.npos) return {};
    const auto end=sv.find_last_not_of(" \t\r\n");
    return std::string(sv.substr(begin,end-begin+1));
}
std::string Lower(std::string_view sv) {
    std::string out(sv);
    for(char& c:out) c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}
std::string Upper(std::string_view sv) {
    std::string out(sv);
    for(char& c:out) c=static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return out;
}
bool ParseBool(std::string_view sv,bool fallback) {
    const auto low=Lower(Trim(sv));
    if(low=="1" || low=="true" || low=="yes" || low=="on") return true;
    if(low=="0" || low=="false" || low=="no" || low=="off") return false;
    return fallback;
}
std::string StripQuotes(std::string v) {
    if(v.size()>=2 && ((v.front()=='"' && v.back()=='"') || (v.front()=='\'' && v.back()=='\'')))
        return v.substr(1,v.size()-2);
    return v;
}
const char* Bool(bool v) { return v?"true":"false"; }

// 一行的键（小写）与值，注释行或无等号行返回空键。
struct LineKv { std::string key,value; };
LineKv SplitLine(std::string line) {
    if(line.size()>=3 && static_cast<unsigned char>(line[0])==0xEF && static_cast<unsigned char>(line[1])==0xBB
       && static_cast<unsigned char>(line[2])==0xBF) line.erase(0,3);
    const auto commentPos=line.find_first_of(";#");
    if(commentPos!=std::string::npos) line.erase(commentPos);
    const auto eq=line.find('=');
    if(eq==std::string::npos) return {};
    return {Lower(Trim(std::string_view(line).substr(0,eq))),StripQuotes(Trim(std::string_view(line).substr(eq+1)))};
}

bool ParsePvKey(const std::string& key,int32_t& id) {
    if(key.rfind("pv.",0)!=0 || key.size()<=3) return false;
    char* end=nullptr;
    const long v=std::strtol(key.c_str()+3,&end,10);
    if(!end || *end!='\0' || v<=0 || v>=1000000) return false;
    id=static_cast<int32_t>(v);
    return true;
}

PvOverride ParsePvValue(const std::string& value) {
    PvOverride out;
    std::string v=value;
    std::replace(v.begin(),v.end(),'|',',');
    const auto comma=v.find(',');
    out.stage=Upper(Trim(std::string_view(v).substr(0,comma)));
    if(KeepOriginalText(out.stage)) out.stage="none";
    if(comma!=std::string::npos) {
        const auto scope=Lower(Trim(std::string_view(v).substr(comma+1)));
        if(scope=="main") out.scope=SwapScope::Main;
        else if(scope=="all") out.scope=SwapScope::All;
    }
    return out;
}

std::string FormatPvValue(const PvOverride& o) {
    std::string out=o.stage.empty()?"none":o.stage;
    if(o.scope) out+=std::string(",")+ScopeName(*o.scope);
    return out;
}

std::string FormatFloat(float v) {
    char buf[32]{};
    std::snprintf(buf,sizeof(buf),"%g",static_cast<double>(v));
    return buf;
}

// 键 → 写回的值（不含单曲设置）。
std::vector<std::pair<std::string,std::string>> ScalarValues(const SwapSettings& s) {
    return {
        {"enabled",Bool(s.enabled)},
        {"target_stage",s.targetStage},
        {"scope",ScopeName(s.scope)},
        {"lighting",LightingName(s.lighting)},
        {"hide_scene_auth3d",Bool(s.hideSceneAuth3d)},
        {"hide_light_auth3d",Bool(s.hideLightAuth3d)},
        {"keep_original_items",Bool(s.keepOriginalItems)},
        {"verbose_log",Bool(s.verboseLog)},
        {"hotkey",s.hotkey},
        {"ui_theme",s.uiTheme},
        {"language",s.language},
        {"ui_color_output",s.uiColorOutput},
        {"font_size",FormatFloat(s.fontSize)},
        {"show_badge",Bool(s.showBadge)},
        {"auto_open_on_confirm",Bool(s.autoOpenOnConfirm)},
    };
}
}

namespace {
bool KeepOriginalText(std::string_view stage) {
    const auto low=Lower(Trim(stage));
    return low.empty() || low=="-" || low=="none" || low=="off";
}
}

bool IsKeepOriginal(std::string_view stage) { return KeepOriginalText(stage); }

ResolvedTarget ResolveTarget(const SwapSettings& settings,int32_t pvId) {
    ResolvedTarget out;
    out.scope=settings.scope;
    if(!settings.enabled) return out;
    if(const auto it=settings.perPv.find(pvId);it!=settings.perPv.end()) {
        out.fromSong=true;
        if(IsKeepOriginal(it->second.stage)) return out;
        out.stage=it->second.stage;
        if(it->second.scope) out.scope=*it->second.scope;
        return out;
    }
    if(!IsKeepOriginal(settings.targetStage)) out.stage=settings.targetStage;
    return out;
}

std::string ResolveTargetStage(const SwapSettings& settings,int32_t pvId) {
    return ResolveTarget(settings,pvId).stage;
}

ParsedHotkey ParseHotkey(std::string_view text) {
    ParsedHotkey out;
    std::string token;
    size_t start=0;
    const std::string raw=Trim(text);
    if(raw.empty()) return out;
    while(start<=raw.size()) {
        const size_t plus=raw.find('+',start);
        const std::string part=Trim(plus==std::string::npos?std::string_view(raw).substr(start):std::string_view(raw).substr(start,plus-start));
        const std::string low=Lower(part);
        if(low=="ctrl" || low=="control") out.ctrl=true;
        else if(low=="shift") out.shift=true;
        else if(low=="alt") out.alt=true;
        else if(!part.empty()) token=low;
        if(plus==std::string::npos) break;
        start=plus+1;
    }
    if(token.size()>=2 && token[0]=='f') {
        char* end=nullptr;
        const long fn=std::strtol(token.c_str()+1,&end,10);
        if(end && *end=='\0' && fn>=1 && fn<=12) { out.vk=static_cast<unsigned>(VK_F1+fn-1); out.valid=true; }
    } else if(token.size()==1) {
        const auto ch=static_cast<unsigned char>(std::toupper(static_cast<unsigned char>(token[0])));
        if((ch>='A' && ch<='Z') || (ch>='0' && ch<='9')) { out.vk=ch; out.valid=true; }
    }
    return out;
}

std::string FormatHotkey(const ParsedHotkey& hk) {
    if(!hk.valid) return {};
    std::string out;
    if(hk.ctrl) out+="Ctrl+";
    if(hk.shift) out+="Shift+";
    if(hk.alt) out+="Alt+";
    if(hk.vk>=VK_F1 && hk.vk<=VK_F12) out+="F"+std::to_string(hk.vk-VK_F1+1);
    else out+=static_cast<char>(hk.vk);
    return out;
}

const char* ScopeName(SwapScope scope) { return scope==SwapScope::Main ? "main" : "all"; }
const char* LightingName(LightingMode mode) { return mode==LightingMode::Original ? "original" : "target"; }

SwapSettings ParseSettings(std::string_view text) {
    SwapSettings s;
    std::istringstream in{std::string(text)};
    std::string line;
    while(std::getline(in,line)) {
        const auto [key,value]=SplitLine(line);
        if(key.empty()) continue;
        int32_t id=0;
        if(key=="enabled") s.enabled=ParseBool(value,s.enabled);
        else if(key=="target_stage") s.targetStage=Upper(value);
        else if(key=="scope") s.scope=Lower(value)=="main" ? SwapScope::Main : SwapScope::All;
        else if(key=="lighting") s.lighting=Lower(value)=="original" ? LightingMode::Original : LightingMode::Target;
        else if(key=="hide_scene_auth3d") s.hideSceneAuth3d=ParseBool(value,s.hideSceneAuth3d);
        else if(key=="hide_light_auth3d") s.hideLightAuth3d=ParseBool(value,s.hideLightAuth3d);
        else if(key=="keep_original_items") s.keepOriginalItems=ParseBool(value,s.keepOriginalItems);
        else if(key=="verbose_log") s.verboseLog=ParseBool(value,s.verboseLog);
        else if(key=="hotkey") { const auto hk=ParseHotkey(value); if(hk.valid) s.hotkey=FormatHotkey(hk); }
        else if(key=="ui_theme") { const auto low=Lower(value); if(low=="pearl" || low=="classic") s.uiTheme=low; }
        else if(key=="language") { if(!value.empty()) s.language=value; }
        else if(key=="ui_color_output") {
            const auto low=Lower(value);
            if(low=="auto" || low=="sdr" || low=="hdr10" || low=="scrgb") s.uiColorOutput=low;
        }
        else if(key=="font_size") {
            const float v=std::strtof(value.c_str(),nullptr);
            if(std::isfinite(v) && v>=12.0f && v<=40.0f) s.fontSize=v;
        }
        else if(key=="show_badge") s.showBadge=ParseBool(value,s.showBadge);
        else if(key=="auto_open_on_confirm") s.autoOpenOnConfirm=ParseBool(value,s.autoOpenOnConfirm);
        else if(ParsePvKey(key,id)) s.perPv[id]=ParsePvValue(value);
    }
    return s;
}

SwapSettings LoadSettings(const fs::path& path) {
    std::ifstream in(path,std::ios::binary);
    if(!in) return {};
    std::ostringstream buf;
    buf<<in.rdbuf();
    return ParseSettings(buf.str());
}

std::string UpdateSettingsText(std::string_view original,const SwapSettings& s) {
    const auto scalars=ScalarValues(s);
    std::set<std::string> written;
    std::vector<std::string> lines;
    {
        std::istringstream in{std::string(original)};
        std::string line;
        while(std::getline(in,line)) {
            if(!line.empty() && line.back()=='\r') line.pop_back();
            lines.push_back(line);
        }
    }
    std::vector<std::string> out;
    bool markerSeen=false;
    for(const auto& line:lines) {
        const auto kv=SplitLine(line);
        int32_t id=0;
        if(!kv.key.empty() && ParsePvKey(kv.key,id)) continue; // 单曲设置统一重写
        if(line.rfind(kPvSectionMarker,0)==0) { markerSeen=true; out.push_back(line); continue; }
        const auto it=std::find_if(scalars.begin(),scalars.end(),[&](const auto& p){ return p.first==kv.key; });
        if(!kv.key.empty() && it!=scalars.end() && !written.contains(kv.key)) {
            // 保留行尾注释。
            std::string comment;
            const auto eq=line.find('=');
            const auto c=line.find_first_of(";#",eq);
            if(c!=std::string::npos) comment="   "+line.substr(c);
            out.push_back(it->first+" = "+it->second+comment);
            written.insert(kv.key);
            continue;
        }
        out.push_back(line);
    }
    // 去掉末尾空行，便于追加。
    while(!out.empty() && Trim(out.back()).empty()) out.pop_back();
    for(const auto& [key,value]:scalars) {
        if(written.contains(key)) continue;
        out.push_back("");
        out.push_back(key+" = "+value);
    }
    std::vector<std::string> pvLines;
    for(const auto& [id,o]:s.perPv) pvLines.push_back("pv."+std::to_string(id)+" = "+FormatPvValue(o));
    if(!markerSeen) {
        out.push_back("");
        out.push_back(std::string(kPvSectionMarker)+"（面板保存时重写本标记之后的 pv.* 行）／Per-song settings (rewritten by the panel) ====");
        out.insert(out.end(),pvLines.begin(),pvLines.end());
    } else {
        const auto marker=std::find_if(out.begin(),out.end(),[](const std::string& l){ return l.rfind(kPvSectionMarker,0)==0; });
        out.insert(marker+1,pvLines.begin(),pvLines.end());
    }
    std::string text;
    for(const auto& l:out) { text+=l; text+="\r\n"; }
    return text;
}

bool SaveSettings(const fs::path& path,const SwapSettings& settings) {
    std::string original;
    {
        std::ifstream in(path,std::ios::binary);
        if(in) { std::ostringstream buf; buf<<in.rdbuf(); original=buf.str(); }
    }
    const auto text=UpdateSettingsText(original,settings);
    auto temp=path;
    temp+=L".tmp";
    {
        std::ofstream out(temp,std::ios::binary|std::ios::trunc);
        if(!out) return false;
        out.write(text.data(),static_cast<std::streamsize>(text.size()));
        out.flush();
        if(!out.good()) return false;
    }
    if(!MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) {
        std::error_code ec;
        fs::remove(temp,ec);
        return false;
    }
    return true;
}

std::string FormatSettings(const SwapSettings& s) {
    std::ostringstream out;
    out<<"enabled="<<Bool(s.enabled)
       <<" target_stage="<<(s.targetStage.empty()?"(空)":s.targetStage)
       <<" 单曲设置="<<s.perPv.size()
       <<" scope="<<ScopeName(s.scope)
       <<" lighting="<<LightingName(s.lighting)
       <<" hide_scene_auth3d="<<Bool(s.hideSceneAuth3d)
       <<" hide_light_auth3d="<<Bool(s.hideLightAuth3d)
       <<" hotkey="<<s.hotkey;
    return out.str();
}
}
