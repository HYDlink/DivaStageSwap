#include "auth3d_adapter.h"
#include <algorithm>
#include <cmath>
#include <map>

namespace diva::stageswap {
namespace {

bool StartsWith(std::string_view text,std::string_view prefix) {
    return text.size()>=prefix.size() && text.substr(0,prefix.size())==prefix;
}

char UpperAscii(char c) {
    return (c>='a' && c<='z') ? static_cast<char>(c-'a'+'A') : c;
}

bool IsAsciiDigit(char c) {
    return c>='0' && c<='9';
}

bool EqualsIgnoreCase(std::string_view a,std::string_view b) {
    if(a.size()!=b.size()) return false;
    for(size_t i=0;i<a.size();++i) if(UpperAscii(a[i])!=UpperAscii(b[i])) return false;
    return true;
}

bool ContainsIgnoreCase(std::string_view text,std::string_view sub) {
    if(sub.empty() || text.size()<sub.size()) return false;
    for(size_t i=0;i+sub.size()<=text.size();++i) {
        if(EqualsIgnoreCase(text.substr(i,sub.size()),sub)) return true;
    }
    return false;
}

std::string ToUpperAscii(std::string_view text) {
    std::string out(text);
    for(char& c:out) c=UpperAscii(c);
    return out;
}

// 提取同曲 PV 子舞台前缀（如 STGPV612S03 -> STGPV612S，STGD2PV061S02 -> STGD2PV061S），非 PV 子舞台返回空。
std::string ExtractPvSubStageStem(std::string_view stageName) {
    const std::string u=ToUpperAscii(stageName);
    size_t pos=0;
    if(StartsWith(u,"STGD2PV")) pos=7;
    else if(StartsWith(u,"STGPV")) pos=5;
    else return {};
    const size_t digitsStart=pos;
    while(pos<u.size() && IsAsciiDigit(u[pos])) ++pos;
    if(pos==digitsStart || pos>=u.size() || u[pos]!='S') return {};
    return u.substr(0,pos+1); // 含尾部 'S'，如 "STGPV612S"
}

// 按词边界检查大写名称中是否出现指定独立词元（左侧为开头或 '_'，右侧为结尾、'_' 或数字）。
// 避免 _SKY 误中 _SKYBLUE、_SEA 误中 _SEARCHLIGHT。
bool HasDelimitedToken(std::string_view upper,std::string_view token) {
    if(token.empty() || upper.size()<token.size()) return false;
    size_t pos=0;
    while((pos=upper.find(token,pos))!=std::string_view::npos) {
        const bool leftOk=(pos==0 || upper[pos-1]=='_');
        const size_t after=pos+token.size();
        const bool rightOk=(after==upper.size() || upper[after]=='_' || IsAsciiDigit(upper[after]));
        if(leftOk && rightOk) return true;
        ++pos;
    }
    return false;
}

bool IsSkyDomeUid(std::string_view uidUpper) {
    return HasDelimitedToken(uidUpper,"SKY") || HasDelimitedToken(uidUpper,"DOME");
}

constexpr float kPi=3.14159265358979323846f;
constexpr float kTwoPi=6.28318530717958647692f;

// 归一化弧度差到 [-pi, +pi]，用于区分真实猛转与 359°→1° 欧拉角过零绕圈。
float WrapPi(float rad) {
    float r=std::fmod(rad+kPi,kTwoPi);
    if(r<0.0f) r+=kTwoPi;
    return r-kPi;
}

// 统计各稳态平台值在整条时间轴上的总停留帧数，返回停留最长的稳态值（用于纯阶跃切镜位置归位）。
float PickLongestPlateauValue(const SceneFcurveInfo& fc,float sceneDuration) {
    struct Bucket {
        float value=0.0f;
        float weight=0.0f;
    };
    std::vector<Bucket> buckets;
    auto addWeight=[&](float val,float dur) {
        if(dur<=0.0f) return;
        for(auto& b:buckets) {
            if(std::fabs(b.value-val)<=0.05f) { b.weight+=dur; return; }
        }
        buckets.push_back({val,dur});
    };
    const auto& ks=fc.keys;
    if(ks.empty()) return fc.staticValue;
    const float duration=std::max({sceneDuration,fc.maxFrame,ks.back().frame});
    // 首帧之前的静态保持时长
    if(fc.epTypePre==0 && ks.front().frame>0.0f) {
        addWeight(ks.front().value,ks.front().frame);
    }
    for(size_t i=1;i<ks.size();++i) {
        const float dt=ks[i].frame-ks[i-1].frame;
        if(dt<=0.0f) continue;
        if(fc.type==4) {
            addWeight(ks[i-1].value,dt);
        } else if(std::fabs(ks[i].value-ks[i-1].value)<=0.05f) {
            addWeight(0.5f*(ks[i-1].value+ks[i].value),dt);
        }
    }
    // 末帧之后的静态保持时长
    if(fc.epTypePost==0 && duration>ks.back().frame) {
        addWeight(ks.back().value,duration-ks.back().frame);
    }
    if(buckets.empty()) return ks.front().value;
    size_t best=0;
    for(size_t i=1;i<buckets.size();++i) {
        if(buckets[i].weight>buckets[best].weight) best=i;
    }
    return buckets[best].value;
}

// 判断某条位移轨道是否像“土法远移切换”（在原点附近与 >=400m 远处之间做二值切换，如昼夜双天空）。
bool IsBinaryFarThrowTrack(const SceneFcurveInfo& fc) {
    if(fc.type<2 || fc.type>4 || fc.keys.size()<2) return false;
    float minV=fc.keys.front().value,maxV=minV;
    float maxAbs=std::fabs(minV);
    for(const auto& k:fc.keys) {
        if(k.value<minV) minV=k.value;
        if(k.value>maxV) maxV=k.value;
        maxAbs=std::max(maxAbs,std::fabs(k.value));
    }
    if(maxAbs<400.0f || (maxV-minV)<400.0f) return false;
    // 统计离散值簇个数：土法远移切换通常只在 2 个位置（如 0 与 ±500 / ±1000）之间切。
    std::vector<float> clusters;
    for(const auto& k:fc.keys) {
        bool matched=false;
        for(float c:clusters) {
            if(std::fabs(k.value-c)<=15.0f) { matched=true; break; }
        }
        if(!matched) {
            clusters.push_back(k.value);
            if(clusters.size()>2) return false;
        }
    }
    return clusters.size()==2;
}

TrackPatch SmoothSingleTrack(const SceneFcurveInfo& fc,bool isRotation,float sceneDuration) {
    TrackPatch patch;
    if(fc.type<2 || fc.type>4 || fc.keys.size()<2) return patch;
    const auto& ks=fc.keys;
    const size_t n=ks.size();
    std::vector<uint8_t> isJump(n,0);
    size_t jumpCount=0;
    bool hasSmoothMotion=false;

    const float jumpThreshold=isRotation ? 0.15f : 5.0f;
    const float flatEps=isRotation ? 1e-3f : 0.05f;

    for(size_t i=1;i<n;++i) {
        const float dt=ks[i].frame-ks[i-1].frame;
        const float rawDv=ks[i].value-ks[i-1].value;
        const float effectiveDv=isRotation ? std::fabs(WrapPi(rawDv)) : std::fabs(rawDv);
        const bool stepTime=(dt<=2.5f || fc.type==4);
        if(stepTime && effectiveDv>=jumpThreshold) {
            isJump[i]=1;
            ++jumpCount;
        } else if(std::fabs(rawDv)>flatEps) {
            hasSmoothMotion=true;
        }
    }
    if(jumpCount==0) return patch;

    // 情况 1：纯切镜阶跃（所有非跳变段都是静止平台，如 STGPV612S01_EFF_SKY01 的 trans.x/z 与 STGPV613S01）
    // 直接锁定到整曲停留最长的稳态值（例如原点 0），避免受开场临时偏置帧影响。
    if(!hasSmoothMotion) {
        patch.kind=TrackPatchKind::SetStatic;
        patch.staticValue=PickLongestPlateauValue(fc,sceneDuration);
        return patch;
    }

    // 情况 2：存在连续缓慢动画 + 若干切镜阶跃（如 STGPV612S01_EFF_SKY01 的 rot.y）
    // 原地扣掉每一处跳变增量展开后续关键帧，并压平跳变段两端 Hermite 切线，同时保留平滑段与末帧线性外推斜率。
    patch.kind=TrackPatchKind::ReplaceKeys;
    patch.keys=ks;
    float accumOffset=0.0f;
    for(size_t i=1;i<n;++i) {
        if(isJump[i]) {
            accumOffset+=(ks[i].value-ks[i-1].value);
            patch.keys[i-1].rSlope=0.0f;
            patch.keys[i].lSlope=0.0f;
        }
        patch.keys[i].value=ks[i].value-accumOffset;
    }
    // 若末段本身是跳变且轨道为 Linear 外推，避免末帧残留巨大跳变斜率导致超帧狂转。
    if(isJump[n-1] && fc.epTypePost==1 && std::fabs(patch.keys[n-1].rSlope)>(isRotation?0.05f:1.0f)) {
        patch.keys[n-1].rSlope=0.0f;
    }
    if(fc.epTypePre==3 || fc.epTypePost==3) {
        patch.updateValueDelta=true;
        patch.newValueDelta=patch.keys.back().value-patch.keys.front().value;
    }
    return patch;
}

bool IsVisibilityToggled(const SceneObjectVisInfo& obj) {
    if(obj.fcurveType<2 || obj.fcurveType>4 || obj.keys.empty()) return false;
    bool hasOn=false,hasOff=false;
    for(const auto& k:obj.keys) {
        if(k.value>=0.5f) hasOn=true;
        else hasOff=true;
        if(hasOn && hasOff) return true;
    }
    return false;
}

float EvalVisibility(const SceneObjectVisInfo& obj,float frame) {
    if(obj.fcurveType==0) return 0.0f;
    if(obj.fcurveType==1) return obj.staticValue;
    if(obj.fcurveType<2 || obj.fcurveType>4 || obj.keys.empty()) return 0.0f;
    if(frame<=obj.keys.front().frame) return obj.keys.front().value;
    if(frame>=obj.keys.back().frame) return obj.keys.back().value;
    size_t lo=0,hi=obj.keys.size()-1;
    while(lo+1<hi) {
        const size_t mid=lo+(hi-lo)/2;
        if(obj.keys[mid].frame<=frame) lo=mid;
        else hi=mid;
    }
    if(obj.fcurveType==4) return obj.keys[lo].value; // NO_INTERPOLATION (Hold)
    const float f0=obj.keys[lo].frame,f1=obj.keys[hi].frame;
    if(f1<=f0) return obj.keys[lo].value;
    const float t=(frame-f0)/(f1-f0);
    return obj.keys[lo].value+(obj.keys[hi].value-obj.keys[lo].value)*t;
}

} // namespace

std::string ExtractStagePrefix(std::string_view name) {
    const std::string u=ToUpperAscii(name);
    size_t pos=0;
    if(StartsWith(u,"STGD2PV")) {
        pos=7;
        const size_t d0=pos;
        while(pos<u.size() && IsAsciiDigit(u[pos])) ++pos;
        if(pos==d0) return {};
        if(pos<u.size() && u[pos]=='S') {
            ++pos;
            const size_t s0=pos;
            while(pos<u.size() && IsAsciiDigit(u[pos])) ++pos;
            if(pos==s0) return {};
        }
    } else if(StartsWith(u,"STGPV")) {
        pos=5;
        const size_t d0=pos;
        while(pos<u.size() && IsAsciiDigit(u[pos])) ++pos;
        if(pos==d0) return {};
        if(pos<u.size() && u[pos]=='S') {
            ++pos;
            const size_t s0=pos;
            while(pos<u.size() && IsAsciiDigit(u[pos])) ++pos;
            if(pos==s0) return {};
        }
    } else if(StartsWith(u,"STGD2NS")) {
        pos=7;
        const size_t d0=pos;
        while(pos<u.size() && IsAsciiDigit(u[pos])) ++pos;
        if(pos==d0) return {};
    } else if(StartsWith(u,"STGNS")) {
        pos=5;
        const size_t d0=pos;
        while(pos<u.size() && IsAsciiDigit(u[pos])) ++pos;
        if(pos==d0) return {};
    } else {
        return {};
    }
    if(pos<u.size() && u[pos]!='_') return {};
    return u.substr(0,pos);
}

TargetStageAuthPlan SelectTargetStageAuth3d(std::string_view targetStageName,
                                            const std::vector<StageFieldAuthSample>& samples,
                                            bool includeLight) {
    TargetStageAuthPlan out;
    if(targetStageName.empty() || samples.empty()) return out;
    const size_t total=samples.size();
    std::string prefix(targetStageName);
    prefix.push_back('_');
    // 变体舞台（如 STGD2PV037S01_SNOW、STGNS005_CLONE1）常复用基础舞台名的 Auth3D（STGD2PV037S01_EFF_002）。
    std::string basePrefix;
    if(const size_t us=targetStageName.find('_');us!=std::string_view::npos && us>0) {
        basePrefix.assign(targetStageName.substr(0,us));
        basePrefix.push_back('_');
    }
    // 同曲多子舞台常共用一个主场景 Auth3D（如 STGPV612S03 使用 STGPV612S01_EFF_SI_001、STGPV613S02 使用 STGPV613S01_EFF_SI_000）。
    const std::string pvStem=ExtractPvSubStageStem(targetStageName);

    auto matchesExactStage=[&](std::string_view n) {
        if(n.size()>prefix.size() && EqualsIgnoreCase(n.substr(0,prefix.size()),prefix)) return true;
        if(!basePrefix.empty() && n.size()>basePrefix.size() && EqualsIgnoreCase(n.substr(0,basePrefix.size()),basePrefix)) return true;
        return false;
    };
    auto matchesScene=[&](std::string_view n) {
        if(matchesExactStage(n)) return true;
        if(!pvStem.empty() && n.size()>pvStem.size()+1 && EqualsIgnoreCase(n.substr(0,pvStem.size()),pvStem)
           && IsAsciiDigit(n[pvStem.size()])) return true;
        return false;
    };

    std::map<std::string,size_t> sceneCounts;
    std::map<std::string,size_t> lightCounts;
    size_t fieldsWithScene=0;
    size_t fieldsWithLight=0;
    for(const auto& sample:samples) {
        std::vector<std::string> seenInField;
        for(const auto& n:sample.auth3dNames) {
            if(!matchesScene(n)) continue;
            // 不携带目标歌曲的 HRC 互动角色/道具，也不把灯光混入场景列表。
            if(ContainsIgnoreCase(n,"_HRC_") || ContainsIgnoreCase(n,"_LT_")) continue;
            if(std::find(seenInField.begin(),seenInField.end(),n)!=seenInField.end()) continue;
            seenInField.push_back(n);
            ++sceneCounts[n];
        }
        if(!seenInField.empty()) ++fieldsWithScene;
        if(includeLight && matchesExactStage(sample.lightName)) {
            ++lightCounts[sample.lightName];
            ++fieldsWithLight;
        }
    }

    // 常驻场景 Auth3D：在目标舞台出现的所有场次中覆盖率 >= 60%（避免带入一次性转场/黑屏），最多 8 项；
    // 若舞台本身 >= 60% 场次都依赖场景 EFF，但分散在多个阶段（如 PV037 STGD2PV037S01），兜底取最高频的 1 项。
    std::vector<std::pair<std::string,size_t>> ranked(sceneCounts.begin(),sceneCounts.end());
    std::sort(ranked.begin(),ranked.end(),[](const auto& a,const auto& b) {
        if(a.second!=b.second) return a.second>b.second;
        return a.first<b.first;
    });
    for(const auto& [name,count]:ranked) {
        if(count*5<total*3) continue;
        out.sceneNames.push_back(name);
        if(out.sceneNames.size()>=8) break;
    }
    if(out.sceneNames.empty() && !ranked.empty() && fieldsWithScene*5>=total*3) {
        out.sceneNames.push_back(ranked.front().first);
    }

    if(includeLight && !lightCounts.empty()) {
        std::string best;
        size_t bestCount=0;
        for(const auto& [name,count]:lightCounts) {
            if(count>bestCount || (count==bestCount && name<best)) { best=name; bestCount=count; }
        }
        if(bestCount*2>=total || fieldsWithLight*2>=total) out.lightName=best;
    }
    return out;
}

std::vector<VisOverride> PlanCarriedSceneVisibility(std::string_view targetStageName,
                                                    const std::vector<SceneObjectVisInfo>& objects) {
    std::vector<VisOverride> out(objects.size(),VisOverride::Keep);
    if(targetStageName.empty() || objects.empty()) return out;

    // 规范化目标舞台基础名（去掉 _SNOW/_RAIN/_CLONE 等变体后缀）
    std::string targetBase=ExtractStagePrefix(targetStageName);
    if(targetBase.empty()) {
        const size_t us=targetStageName.find('_');
        targetBase=ToUpperAscii(us==std::string_view::npos?targetStageName:targetStageName.substr(0,us));
    }

    std::vector<std::string> owners(objects.size());
    bool hasTarget=false,hasForeign=false;
    float duration=0.0f;
    for(size_t i=0;i<objects.size();++i) {
        owners[i]=ExtractStagePrefix(objects[i].uidName);
        if(!owners[i].empty()) {
            if(owners[i]==targetBase) hasTarget=true;
            else hasForeign=true;
        }
        if(objects[i].maxFrame>duration) duration=objects[i].maxFrame;
        for(const auto& k:objects[i].keys) if(k.frame>duration) duration=k.frame;
    }

    constexpr size_t kSamples=101;
    auto sampleFrame=[&](size_t s) -> float {
        return duration>0.0f ? (duration*static_cast<float>(s)/static_cast<float>(kSamples-1)) : 0.0f;
    };

    if(hasTarget && hasForeign) {
        // 多舞台总控场景（如 STGPV612S01_EFF_SI_001 / STGPV613S01_EFF_SI_000）：
        // 1) 隐藏全部异舞台对象；
        // 2) 计算目标舞台与异舞台的活跃帧掩码；
        // 3) 对目标舞台自身的主力切换对象（在目标舞台活跃时段内可见率 >= 50%，且熄灭时多半处于异舞台时段），改为常驻可见。
        uint8_t targetOn[kSamples]{};
        uint8_t foreignOn[kSamples]{};
        size_t targetActiveSamples=0;
        for(size_t s=0;s<kSamples;++s) {
            const float f=sampleFrame(s);
            for(size_t i=0;i<objects.size();++i) {
                if(owners[i].empty()) continue;
                if(EvalVisibility(objects[i],f)>=0.5f) {
                    if(owners[i]==targetBase) targetOn[s]=1;
                    else foreignOn[s]=1;
                }
            }
            if(targetOn[s]) ++targetActiveSamples;
        }
        for(size_t i=0;i<objects.size();++i) {
            if(owners[i].empty()) continue;
            if(owners[i]!=targetBase) {
                out[i]=VisOverride::ForceHidden;
                continue;
            }
            if(!IsVisibilityToggled(objects[i]) || targetActiveSamples==0) continue;
            size_t onDuringTarget=0;
            size_t offSamples=0;
            size_t offDuringForeign=0;
            for(size_t s=0;s<kSamples;++s) {
                const bool vis=EvalVisibility(objects[i],sampleFrame(s))>=0.5f;
                if(targetOn[s] && vis) ++onDuringTarget;
                if(!vis) {
                    ++offSamples;
                    if(foreignOn[s]) ++offDuringForeign;
                }
            }
            // 目标舞台活跃时覆盖率 >= 50%，且熄灭帧中至少一半对应异舞台活跃（即原曲切走导致的隐身）
            if(onDuringTarget*2>=targetActiveSamples && offSamples>0 && offDuringForeign*2>=offSamples) {
                out[i]=VisOverride::ForceVisible;
            }
        }
    } else {
        // 单舞台场景兜底：检查天空对象（_SKY/_DOME）是否存在“全部天空同时隐身 >= 10% 时长”的黑天缺口。
        // 互补切换的双天空（如 SKY_A + SKY_B）缺口为 0%，不会被误改。
        std::vector<size_t> skyObjs;
        bool anySkyToggled=false;
        for(size_t i=0;i<objects.size();++i) {
            if(!owners[i].empty() && owners[i]!=targetBase) continue;
            const std::string uidU=ToUpperAscii(objects[i].uidName);
            if(!IsSkyDomeUid(uidU)) continue;
            skyObjs.push_back(i);
            if(IsVisibilityToggled(objects[i])) anySkyToggled=true;
        }
        if(anySkyToggled && !skyObjs.empty()) {
            size_t gapSamples=0;
            for(size_t s=0;s<kSamples;++s) {
                const float f=sampleFrame(s);
                bool anyOn=false;
                for(const size_t idx:skyObjs) {
                    if(EvalVisibility(objects[idx],f)>=0.5f) { anyOn=true; break; }
                }
                if(!anyOn) ++gapSamples;
            }
            if(gapSamples*10>=kSamples) {
                // 只把可见时长最长的那一颗天空球设为常驻可见，避免双天空重叠。
                size_t bestIdx=skyObjs.front();
                size_t bestOn=0;
                for(const size_t idx:skyObjs) {
                    if(!IsVisibilityToggled(objects[idx])) continue;
                    size_t on=0;
                    for(size_t s=0;s<kSamples;++s) if(EvalVisibility(objects[idx],sampleFrame(s))>=0.5f) ++on;
                    if(on>bestOn) { bestOn=on; bestIdx=idx; }
                }
                if(bestOn>0) out[bestIdx]=VisOverride::ForceVisible;
            }
        }
    }

    // 若被强制可见的对象挂在某个会隐身的父节点（如 NULL 节点）下，沿 parentName 链把祖先一并置可见。
    for(size_t i=0;i<objects.size();++i) {
        if(out[i]!=VisOverride::ForceVisible) continue;
        std::string curParent=objects[i].parentName;
        for(int depth=0;depth<16 && !curParent.empty();++depth) {
            size_t found=objects.size();
            for(size_t j=0;j<objects.size();++j) {
                if(j!=i && !objects[j].name.empty() && objects[j].name==curParent) { found=j; break; }
            }
            if(found>=objects.size()) break;
            if(out[found]==VisOverride::Keep && (objects[found].fcurveType==0 || IsVisibilityToggled(objects[found]))) {
                out[found]=VisOverride::ForceVisible;
            }
            curParent=objects[found].parentName;
        }
    }
    return out;
}

bool IsSkyEnvObjectName(std::string_view name) {
    if(name.empty()) return false;
    const std::string u=ToUpperAscii(name);
    return HasDelimitedToken(u,"SKY")
        || HasDelimitedToken(u,"DOME")
        || HasDelimitedToken(u,"CLOUD")
        || HasDelimitedToken(u,"CLOUDE")
        || HasDelimitedToken(u,"SEA");
}

std::vector<ObjectMotionPatch> PlanCarriedSceneMotionSmoothing(
    std::string_view targetStageName,
    const std::vector<SceneObjectMotionInfo>& objects,
    const std::vector<VisOverride>& visOverrides) {
    std::vector<ObjectMotionPatch> out(objects.size());
    if(targetStageName.empty() || objects.empty()) return out;

    std::string targetBase=ExtractStagePrefix(targetStageName);
    if(targetBase.empty()) {
        const size_t us=targetStageName.find('_');
        targetBase=ToUpperAscii(us==std::string_view::npos?targetStageName:targetStageName.substr(0,us));
    }

    float sceneDuration=0.0f;
    std::vector<uint8_t> eligible(objects.size(),0);
    std::vector<uint8_t> isSkyDome(objects.size(),0);
    size_t farThrowSkyCount[3]{0,0,0};

    for(size_t i=0;i<objects.size();++i) {
        for(int a=0;a<3;++a) {
            sceneDuration=std::max(sceneDuration,objects[i].rot[a].maxFrame);
            sceneDuration=std::max(sceneDuration,objects[i].trans[a].maxFrame);
            if(!objects[i].rot[a].keys.empty()) sceneDuration=std::max(sceneDuration,objects[i].rot[a].keys.back().frame);
            if(!objects[i].trans[a].keys.empty()) sceneDuration=std::max(sceneDuration,objects[i].trans[a].keys.back().frame);
        }
        if(i<visOverrides.size() && visOverrides[i]==VisOverride::ForceHidden) continue;
        const std::string owner=ExtractStagePrefix(objects[i].uidName);
        if(!owner.empty() && owner!=targetBase) continue;
        if(!IsSkyEnvObjectName(objects[i].uidName) && !IsSkyEnvObjectName(objects[i].name)) continue;

        eligible[i]=1;
        const std::string uidU=ToUpperAscii(objects[i].uidName);
        const std::string nameU=ToUpperAscii(objects[i].name);
        if(IsSkyDomeUid(uidU) || IsSkyDomeUid(nameU)) {
            isSkyDome[i]=1;
            for(int a=0;a<3;++a) {
                if(IsBinaryFarThrowTrack(objects[i].trans[a])) ++farThrowSkyCount[a];
            }
        }
    }

    for(size_t i=0;i<objects.size();++i) {
        if(!eligible[i]) continue;
        for(int a=0;a<3;++a) {
            out[i].rot[a]=SmoothSingleTrack(objects[i].rot[a],true,sceneDuration);
            // 成对远移切换（>=2 个目标舞台天空球在同一轴做 0↔±500m 昼夜互换，如 STGPV238S01_SKY_DAY3/NIGHT3）保持原样，避免重影。
            if(isSkyDome[i] && farThrowSkyCount[a]>=2 && IsBinaryFarThrowTrack(objects[i].trans[a])) {
                continue;
            }
            out[i].trans[a]=SmoothSingleTrack(objects[i].trans[a],false,sceneDuration);
        }
    }
    return out;
}

}
