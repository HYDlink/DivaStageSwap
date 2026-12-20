#include "auth3d_runtime_patch.h"
#include "auth3d_adapter.h"
#include "native_layout.h"
#include <Windows.h>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <vector>

namespace diva::stageswap {
namespace {

namespace nl=native;

template<class T> T At(uintptr_t address) { return *reinterpret_cast<T*>(address); }

bool CheckBytes(uintptr_t address,const std::vector<uint8_t>& expected,const char* name,const Auth3dLogFn& log) {
    const auto* p=reinterpret_cast<const uint8_t*>(address);
    if(std::memcmp(p,expected.data(),expected.size())==0) return true;
    if(log) {
        std::ostringstream hex;
        for(size_t i=0;i<expected.size();++i) { char b[4]; std::snprintf(b,sizeof(b),"%02X ",p[i]); hex<<b; }
        log(std::string(name)+" 字节不符，实际："+hex.str());
    }
    return false;
}

bool ReadGameStringSafe(uintptr_t addr,char* outBuf,size_t outCap) {
    __try {
        if(!addr || !outBuf || outCap<2) return false;
        const size_t len=At<size_t>(addr+0x10);
        const size_t cap=At<size_t>(addr+0x18);
        if(len==0) { outBuf[0]='\0'; return true; }
        if(len>outCap-1 || cap<15 || cap>1048576 || len>cap) return false;
        const char* src=(cap>=16) ? At<const char*>(addr) : reinterpret_cast<const char*>(addr);
        if(!src) return false;
        std::memcpy(outBuf,src,len);
        outBuf[len]='\0';
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        if(outBuf && outCap) outBuf[0]='\0';
        return false;
    }
}

struct Auth3dSceneHeader {
    uintptr_t scene=0;
    uintptr_t objBegin=0;
    size_t objCount=0;
};

struct Auth3dObjectRaw {
    char name[256]{};
    char uidName[256]{};
    char parentName[256]{};
    int32_t fcurveType=0;
    float staticValue=0.0f;
    float maxFrame=0.0f;
    size_t keyCount=0;
    uintptr_t keyPtr=0;
};

bool ReadAuth3dSceneHeaderSafe(uintptr_t base,int32_t handle,Auth3dSceneHeader* out) {
    __try {
        if(!base || !out || handle<0) return false;
        const size_t slot=static_cast<size_t>(handle)&0x7FFF;
        if(slot>=nl::auth3d_scene::kSlotCount) return false;
        const uintptr_t sc=base+nl::rva::kAuth3dScenes+slot*nl::auth3d_scene::kStride;
        if(At<int32_t>(sc+nl::auth3d_scene::kMyHandle)!=handle) return false;
        if(At<int32_t>(sc+nl::auth3d_scene::kLoadState)!=nl::auth3d_scene::kLoadStateDone) return false;
        const uintptr_t begin=At<uintptr_t>(sc+nl::auth3d_scene::kObjectHolderBegin);
        const uintptr_t end=At<uintptr_t>(sc+nl::auth3d_scene::kObjectHolderEnd);
        if(!begin || end<=begin) {
            out->scene=sc;
            out->objBegin=0;
            out->objCount=0;
            return true;
        }
        if((end-begin)%nl::auth3d_object::kSize!=0) return false;
        const size_t count=(end-begin)/nl::auth3d_object::kSize;
        if(count>4096) return false;
        out->scene=sc;
        out->objBegin=begin;
        out->objCount=count;
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadAuth3dObjectRawSafe(uintptr_t obj,Auth3dObjectRaw* out) {
    __try {
        if(!obj || !out) return false;
        ReadGameStringSafe(obj+nl::auth3d_object::kName,out->name,sizeof(out->name));
        ReadGameStringSafe(obj+nl::auth3d_object::kUidName,out->uidName,sizeof(out->uidName));
        ReadGameStringSafe(obj+nl::auth3d_object::kParentName,out->parentName,sizeof(out->parentName));
        const uintptr_t fc=obj+nl::auth3d_object::kVisFcurve;
        out->fcurveType=At<int32_t>(fc+nl::auth3d_fcurve::kType);
        out->staticValue=At<float>(fc+nl::auth3d_fcurve::kStaticValue);
        out->maxFrame=At<float>(fc+nl::auth3d_fcurve::kMaxFrame);
        out->keyCount=0;
        out->keyPtr=0;
        if(out->fcurveType>=nl::auth3d_fcurve::kTypeLinear && out->fcurveType<=nl::auth3d_fcurve::kTypeNoInterp) {
            const size_t kc=At<size_t>(fc+nl::auth3d_fcurve::kKeyCount);
            const uintptr_t kp=At<uintptr_t>(fc+nl::auth3d_fcurve::kKeyPtr);
            if(kp && kc>0 && kc<=4096) {
                out->keyCount=kc;
                out->keyPtr=kp;
            }
        }
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadAuth3dFcurveKeysSafe(uintptr_t keyPtr,size_t keyCount,VisKey* outKeys) {
    __try {
        if(!keyPtr || !outKeys || keyCount==0 || keyCount>4096) return false;
        for(size_t k=0;k<keyCount;++k) {
            const uintptr_t kp=keyPtr+k*nl::auth3d_fcurve::kKeyStride;
            outKeys[k].frame=At<float>(kp);
            outKeys[k].value=At<float>(kp+4);
        }
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadAuth3dSceneObjects(uintptr_t base,int32_t handle,Auth3dSceneHeader& hdr,std::vector<SceneObjectVisInfo>& outInfos) {
    outInfos.clear();
    if(!ReadAuth3dSceneHeaderSafe(base,handle,&hdr)) return false;
    if(hdr.objCount==0) return true;
    outInfos.reserve(hdr.objCount);
    for(size_t i=0;i<hdr.objCount;++i) {
        Auth3dObjectRaw raw;
        if(!ReadAuth3dObjectRawSafe(hdr.objBegin+i*nl::auth3d_object::kSize,&raw)) {
            outInfos.clear();
            return false;
        }
        SceneObjectVisInfo info;
        info.name=raw.name;
        info.uidName=raw.uidName;
        info.parentName=raw.parentName;
        info.fcurveType=raw.fcurveType;
        info.staticValue=raw.staticValue;
        info.maxFrame=raw.maxFrame;
        if(raw.keyPtr && raw.keyCount>0) {
            info.keys.resize(raw.keyCount);
            if(!ReadAuth3dFcurveKeysSafe(raw.keyPtr,raw.keyCount,info.keys.data())) info.keys.clear();
        }
        outInfos.push_back(std::move(info));
    }
    return true;
}

struct Auth3dFcurveRaw {
    int32_t type=0;
    float staticValue=0.0f;
    float maxFrame=0.0f;
    int32_t epTypePre=0;
    int32_t epTypePost=0;
    float frameDelta=0.0f;
    float valueDelta=0.0f;
    size_t keyCount=0;
    uintptr_t keyPtr=0;
};

bool ReadAuth3dFcurveRawSafe(uintptr_t fc,Auth3dFcurveRaw* out) {
    __try {
        if(!fc || !out) return false;
        out->type=At<int32_t>(fc+nl::auth3d_fcurve::kType);
        out->staticValue=At<float>(fc+nl::auth3d_fcurve::kStaticValue);
        out->maxFrame=At<float>(fc+nl::auth3d_fcurve::kMaxFrame);
        out->epTypePre=At<int32_t>(fc+nl::auth3d_fcurve::kEpTypePre);
        out->epTypePost=At<int32_t>(fc+nl::auth3d_fcurve::kEpTypePost);
        out->frameDelta=At<float>(fc+nl::auth3d_fcurve::kFrameDelta);
        out->valueDelta=At<float>(fc+nl::auth3d_fcurve::kValueDelta);
        out->keyCount=0;
        out->keyPtr=0;
        if(out->type>=nl::auth3d_fcurve::kTypeLinear && out->type<=nl::auth3d_fcurve::kTypeNoInterp) {
            const size_t kc=At<size_t>(fc+nl::auth3d_fcurve::kKeyCount);
            const uintptr_t kp=At<uintptr_t>(fc+nl::auth3d_fcurve::kKeyPtr);
            if(kp && kc>0 && kc<=4096) {
                out->keyCount=kc;
                out->keyPtr=kp;
            }
        }
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadAuth3dFullKeysSafe(uintptr_t keyPtr,size_t keyCount,FcurveKeyData* outKeys) {
    __try {
        if(!keyPtr || !outKeys || keyCount==0 || keyCount>4096) return false;
        for(size_t k=0;k<keyCount;++k) {
            const uintptr_t kp=keyPtr+k*nl::auth3d_fcurve::kKeyStride;
            outKeys[k].frame=At<float>(kp);
            outKeys[k].value=At<float>(kp+4);
            outKeys[k].lSlope=At<float>(kp+8);
            outKeys[k].rSlope=At<float>(kp+12);
        }
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadAuth3dFcurveInfo(uintptr_t fc,SceneFcurveInfo& out) {
    Auth3dFcurveRaw raw;
    if(!ReadAuth3dFcurveRawSafe(fc,&raw)) return false;
    out.type=raw.type;
    out.staticValue=raw.staticValue;
    out.maxFrame=raw.maxFrame;
    out.epTypePre=raw.epTypePre;
    out.epTypePost=raw.epTypePost;
    out.frameDelta=raw.frameDelta;
    out.valueDelta=raw.valueDelta;
    out.keys.clear();
    if(raw.keyPtr && raw.keyCount>0) {
        out.keys.resize(raw.keyCount);
        if(!ReadAuth3dFullKeysSafe(raw.keyPtr,raw.keyCount,out.keys.data())) out.keys.clear();
    }
    return true;
}

bool ApplyAuth3dTrackPatchSafe(uintptr_t scene,int32_t handle,uintptr_t objBegin,uintptr_t fc,
                               TrackPatchKind kind,float staticValue,bool updateValueDelta,float newValueDelta,
                               const FcurveKeyData* keys,size_t keyCount) {
    __try {
        if(!scene || !objBegin || !fc) return false;
        if(At<int32_t>(scene+nl::auth3d_scene::kMyHandle)!=handle) return false;
        if(At<uintptr_t>(scene+nl::auth3d_scene::kObjectHolderBegin)!=objBegin) return false;
        if(kind==TrackPatchKind::SetStatic) {
            // 不改动 m_key_data_list 指针与容量，避免跨 CRT 释放游戏堆内存。
            *reinterpret_cast<int32_t*>(fc+nl::auth3d_fcurve::kType)=nl::auth3d_fcurve::kTypeStaticData;
            *reinterpret_cast<float*>(fc+nl::auth3d_fcurve::kStaticValue)=staticValue;
            return true;
        }
        if(kind==TrackPatchKind::ReplaceKeys) {
            if(!keys || keyCount==0) return false;
            const size_t curCount=At<size_t>(fc+nl::auth3d_fcurve::kKeyCount);
            const uintptr_t curPtr=At<uintptr_t>(fc+nl::auth3d_fcurve::kKeyPtr);
            if(!curPtr || curCount!=keyCount) return false;
            // 原地覆写等长 KeyData 浮点值与斜率，不增删帧、不改指针。
            for(size_t k=0;k<keyCount;++k) {
                const uintptr_t kp=curPtr+k*nl::auth3d_fcurve::kKeyStride;
                *reinterpret_cast<float*>(kp+4)=keys[k].value;
                *reinterpret_cast<float*>(kp+8)=keys[k].lSlope;
                *reinterpret_cast<float*>(kp+12)=keys[k].rSlope;
            }
            if(updateValueDelta) {
                *reinterpret_cast<float*>(fc+nl::auth3d_fcurve::kValueDelta)=newValueDelta;
            }
            return true;
        }
        return false;
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ApplyAuth3dVisibilityOverridesSafe(uintptr_t scene,int32_t handle,uintptr_t objBegin,size_t objCount,
                                        const VisOverride* overrides) {
    __try {
        if(!scene || !objBegin || !overrides || objCount==0) return false;
        if(At<int32_t>(scene+nl::auth3d_scene::kMyHandle)!=handle) return false;
        if(At<uintptr_t>(scene+nl::auth3d_scene::kObjectHolderBegin)!=objBegin) return false;
        for(size_t i=0;i<objCount;++i) {
            if(overrides[i]==VisOverride::Keep) continue;
            const uintptr_t obj=objBegin+i*nl::auth3d_object::kSize;
            const uintptr_t fc=obj+nl::auth3d_object::kVisFcurve;
            if(overrides[i]==VisOverride::ForceVisible) {
                // 不改动 m_key_data_list 指针与容量，避免跨 CRT 释放游戏堆内存；只切换 Fcurve 类型与静态值。
                *reinterpret_cast<int32_t*>(fc+nl::auth3d_fcurve::kType)=nl::auth3d_fcurve::kTypeStaticData;
                *reinterpret_cast<float*>(fc+nl::auth3d_fcurve::kStaticValue)=1.0f;
                *reinterpret_cast<uint8_t*>(obj+nl::auth3d_object::kVisibility)=1;
            } else if(overrides[i]==VisOverride::ForceHidden) {
                *reinterpret_cast<int32_t*>(fc+nl::auth3d_fcurve::kType)=nl::auth3d_fcurve::kTypeStatic0;
                *reinterpret_cast<float*>(fc+nl::auth3d_fcurve::kStaticValue)=0.0f;
                *reinterpret_cast<uint8_t*>(obj+nl::auth3d_object::kVisibility)=0;
            }
        }
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

} // namespace

bool VerifyAuth3dPatchSites(uintptr_t base,const Auth3dLogFn& log) {
    if(!base) return false;
    return CheckBytes(base+0x2E16E8,{0x48,0x69,0xC8,0x90,0x0C,0x00,0x00,0x48,0x8D,0x05,0x92,0xAA,0x1C,0x01},"Auth3d 场景数组步长 0xC90",log)
        && CheckBytes(base+0x2E0192,{0x41,0x83,0xBE,0x70,0x0C,0x00,0x00,0x02},"Auth3d Scene+0xC70 load_state",log)
        && CheckBytes(base+0x2DCC3A,{0x4C,0x8B,0x89,0x58,0x0B,0x00,0x00},"Auth3d Scene+0xB58 object_holder",log)
        && CheckBytes(base+0x2DCC51,{0x48,0x05,0x40,0x0C,0x00,0x00},"Auth3d Object 步长 0xC40",log)
        && CheckBytes(base+0x2CF3DD,{0x48,0x8D,0x8F,0x18,0x01,0x00,0x00},"Auth3d Object+0x118 fcurve_rotation",log)
        && CheckBytes(base+0x2CF431,{0x48,0x8D,0x8F,0xF0,0x01,0x00,0x00},"Auth3d Object+0x1F0 fcurve_translation",log)
        && CheckBytes(base+0x2CF485,{0x48,0x8D,0x8F,0xC8,0x02,0x00,0x00},"Auth3d Object+0x2C8 fcurve_visibility",log)
        && CheckBytes(base+0x2CF4B0,{0x88,0x87,0x34,0x03,0x00,0x00},"Auth3d Object+0x334 visibility",log)
        && CheckBytes(base+0x2CD79F,{0xF3,0x0F,0x10,0x43,0x04},"Auth3d Fcurve+0x04 static_value",log)
        && CheckBytes(base+0x2CD6EC,{0x8B,0x4B,0x10},"Auth3d Fcurve+0x10 ep_type_post",log)
        && CheckBytes(base+0x2CD74D,{0xF3,0x0F,0x59,0x73,0x18},"Auth3d Fcurve+0x18 value_delta",log)
        && CheckBytes(base+0x2CD5CD,{0x48,0x8B,0x73,0x38},"Auth3d Fcurve+0x38 key_count",log)
        && CheckBytes(base+0x2CD5E2,{0x48,0x8B,0x7B,0x40},"Auth3d Fcurve+0x40 key_ptr",log)
        && CheckBytes(base+0x2D97BF,{0x49,0x8D,0xBE,0x18,0x0B,0x00,0x00},"Auth3d Object+0xB18 uid_name",log);
}

bool TryPatchLoadedAuth3dScene(uintptr_t base,int32_t handle,std::string_view targetStageName,
                               std::string_view sceneName,const Auth3dLogFn& log) {
    Auth3dSceneHeader hdr;
    std::vector<SceneObjectVisInfo> infos;
    if(!ReadAuth3dSceneObjects(base,handle,hdr,infos)) return false;
    if(hdr.objCount==0) return true;

    // A2：多舞台显隐过滤 + 单舞台天空黑洞兜底
    const auto overrides=PlanCarriedSceneVisibility(targetStageName,infos);
    size_t forcedVis=0,forcedHid=0;
    std::string visNames;
    for(size_t j=0;j<overrides.size();++j) {
        if(overrides[j]==VisOverride::ForceVisible) {
            ++forcedVis;
            if(forcedVis<=4) {
                if(!visNames.empty()) visNames+=",";
                visNames+=infos[j].uidName.empty()?infos[j].name:infos[j].uidName;
            }
        } else if(overrides[j]==VisOverride::ForceHidden) {
            ++forcedHid;
        }
    }
    if((forcedVis>0 || forcedHid>0)
       && ApplyAuth3dVisibilityOverridesSafe(hdr.scene,handle,hdr.objBegin,hdr.objCount,overrides.data()) && log) {
        log("目标舞台 "+std::string(targetStageName)+" 携带 Auth3D("+std::string(sceneName)
            +") 显隐修补：常驻可见="+std::to_string(forcedVis)+(visNames.empty()?"":"("+visNames+")")
            +" 隐藏异舞台="+std::to_string(forcedHid)+" / 共 "+std::to_string(hdr.objCount)+" 对象");
    }

    // A3：天空/云层/海面瞬移与猛转平滑（只读取候选天空/云/海面对象的 rot/trans 轨道，零额外负担）
    std::vector<SceneObjectMotionInfo> motionInfos(hdr.objCount);
    bool anySkyCandidate=false;
    for(size_t i=0;i<hdr.objCount;++i) {
        motionInfos[i].name=infos[i].name;
        motionInfos[i].uidName=infos[i].uidName;
        if(overrides[i]==VisOverride::ForceHidden) continue;
        if(!IsSkyEnvObjectName(infos[i].uidName) && !IsSkyEnvObjectName(infos[i].name)) continue;
        anySkyCandidate=true;
        const uintptr_t obj=hdr.objBegin+i*nl::auth3d_object::kSize;
        for(int a=0;a<3;++a) {
            ReadAuth3dFcurveInfo(obj+nl::auth3d_object::kRotFcurveBase+static_cast<uintptr_t>(a)*nl::auth3d_object::kFcurveStride,
                                 motionInfos[i].rot[a]);
            ReadAuth3dFcurveInfo(obj+nl::auth3d_object::kTransFcurveBase+static_cast<uintptr_t>(a)*nl::auth3d_object::kFcurveStride,
                                 motionInfos[i].trans[a]);
        }
    }
    if(anySkyCandidate) {
        const auto motionPatches=PlanCarriedSceneMotionSmoothing(targetStageName,motionInfos,overrides);
        size_t smoothedObjs=0,staticTracks=0,unwrappedTracks=0;
        std::string smoothNames;
        for(size_t i=0;i<motionPatches.size();++i) {
            if(!motionPatches[i].Any()) continue;
            const uintptr_t obj=hdr.objBegin+i*nl::auth3d_object::kSize;
            bool objApplied=false;
            for(int a=0;a<3;++a) {
                const auto& rp=motionPatches[i].rot[a];
                if(rp.kind!=TrackPatchKind::None) {
                    const uintptr_t fc=obj+nl::auth3d_object::kRotFcurveBase+static_cast<uintptr_t>(a)*nl::auth3d_object::kFcurveStride;
                    if(ApplyAuth3dTrackPatchSafe(hdr.scene,handle,hdr.objBegin,fc,rp.kind,rp.staticValue,
                                                 rp.updateValueDelta,rp.newValueDelta,rp.keys.data(),rp.keys.size())) {
                        objApplied=true;
                        if(rp.kind==TrackPatchKind::SetStatic) ++staticTracks;
                        else ++unwrappedTracks;
                    }
                }
                const auto& tp=motionPatches[i].trans[a];
                if(tp.kind!=TrackPatchKind::None) {
                    const uintptr_t fc=obj+nl::auth3d_object::kTransFcurveBase+static_cast<uintptr_t>(a)*nl::auth3d_object::kFcurveStride;
                    if(ApplyAuth3dTrackPatchSafe(hdr.scene,handle,hdr.objBegin,fc,tp.kind,tp.staticValue,
                                                 tp.updateValueDelta,tp.newValueDelta,tp.keys.data(),tp.keys.size())) {
                        objApplied=true;
                        if(tp.kind==TrackPatchKind::SetStatic) ++staticTracks;
                        else ++unwrappedTracks;
                    }
                }
            }
            if(objApplied) {
                ++smoothedObjs;
                if(smoothedObjs<=4) {
                    if(!smoothNames.empty()) smoothNames+=",";
                    smoothNames+=infos[i].uidName.empty()?infos[i].name:infos[i].uidName;
                }
            }
        }
        if(smoothedObjs>0 && log) {
            log("目标舞台 "+std::string(targetStageName)+" 携带 Auth3D("+std::string(sceneName)
                +") 天空防瞬移修补：对象="+std::to_string(smoothedObjs)+"("+smoothNames
                +") 稳态锁轴="+std::to_string(staticTracks)+" 去跳变展开="+std::to_string(unwrappedTracks));
        }
    }
    return true;
}

}
