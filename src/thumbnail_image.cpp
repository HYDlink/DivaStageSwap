#include "thumbnail_image.h"
#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstring>
#include <string>

namespace diva::stageswap {
namespace {
float HalfToFloat(uint16_t h) {
    const uint32_t sign=(h>>15)&1u,exp=(h>>10)&0x1Fu,mant=h&0x3FFu;
    float v;
    if(exp==0) v=std::ldexp(static_cast<float>(mant),-24);
    else if(exp==31) v=mant?0.0f:65504.0f;
    else v=std::ldexp(static_cast<float>(mant|0x400u),static_cast<int>(exp)-25);
    return sign?-v:v;
}
uint8_t EncodeSrgb(float linear) {
    linear=std::clamp(linear,0.0f,1.0f);
    const float s=linear<=0.0031308f?linear*12.92f:1.055f*std::pow(linear,1.0f/2.4f)-0.055f;
    return static_cast<uint8_t>(std::lround(std::clamp(s,0.0f,1.0f)*255.0f));
}
float PqToNits(float v) {
    constexpr float m1=0.1593017578125f,m2=78.84375f,c1=0.8359375f,c2=18.8515625f,c3=18.6875f;
    const float p=std::pow(std::clamp(v,0.0f,1.0f),1.0f/m2);
    return 10000.0f*std::pow(std::max(p-c1,0.0f)/(c2-c3*p),1.0f/m1);
}
void Bt2020To709(float& r,float& g,float& b) {
    const float R= 1.6605f*r-0.5876f*g-0.0728f*b;
    const float G=-0.1246f*r+1.1329f*g-0.0083f*b;
    const float B=-0.0182f*r-0.1006f*g+1.1187f*b;
    r=R; g=G; b=B;
}
}

CaptureRect ThumbnailCropRect(int width,int height) {
    CaptureRect r;
    if(width<=0 || height<=0) return r;
    r.x=static_cast<int>(width*0.10f);
    r.w=static_cast<int>(width*0.80f);
    r.y=static_cast<int>(height*0.03f);
    r.h=static_cast<int>(height*0.80f);
    // 非 16:9 画面：在区域内按 16:9 居中收窄。
    const float aspect=static_cast<float>(kThumbWidth)/static_cast<float>(kThumbHeight);
    if(static_cast<float>(r.w)/static_cast<float>(r.h)>aspect) {
        const int w=static_cast<int>(r.h*aspect);
        r.x+=(r.w-w)/2; r.w=w;
    } else {
        const int h=static_cast<int>(r.w/aspect);
        r.h=h;
    }
    r.w=std::max(r.w,1); r.h=std::max(r.h,1);
    return r;
}

CaptureRect ThumbnailFullRect(int width,int height) {
    CaptureRect r;
    if(width<=0 || height<=0) return r;
    r.x=0; r.y=0; r.w=width; r.h=height;
    const float aspect=static_cast<float>(kThumbWidth)/static_cast<float>(kThumbHeight);
    if(static_cast<float>(r.w)/static_cast<float>(r.h)>aspect) {
        const int w=static_cast<int>(r.h*aspect);
        r.x=(r.w-w)/2; r.w=w;
    } else {
        const int h=static_cast<int>(r.w/aspect);
        r.y=(r.h-h)/2; r.h=h;
    }
    r.w=std::max(r.w,1); r.h=std::max(r.h,1);
    return r;
}

std::vector<uint8_t> ConvertToRgba8(const uint8_t* data,int rowPitch,int width,int height,CapturePixelFormat format) {
    std::vector<uint8_t> out;
    if(!data || width<=0 || height<=0) return out;
    out.resize(static_cast<size_t>(width)*height*4);
    for(int y=0;y<height;++y) {
        const uint8_t* row=data+static_cast<size_t>(y)*rowPitch;
        uint8_t* dst=out.data()+static_cast<size_t>(y)*width*4;
        for(int x=0;x<width;++x,dst+=4) {
            switch(format) {
            case CapturePixelFormat::Rgba8:
                dst[0]=row[x*4+0]; dst[1]=row[x*4+1]; dst[2]=row[x*4+2]; break;
            case CapturePixelFormat::Bgra8:
                dst[0]=row[x*4+2]; dst[1]=row[x*4+1]; dst[2]=row[x*4+0]; break;
            case CapturePixelFormat::Rgb10A2:
            case CapturePixelFormat::Rgb10A2Pq: {
                uint32_t p;
                std::memcpy(&p,row+x*4,4);
                float r=static_cast<float>(p&0x3FFu)/1023.0f;
                float g=static_cast<float>((p>>10)&0x3FFu)/1023.0f;
                float b=static_cast<float>((p>>20)&0x3FFu)/1023.0f;
                if(format==CapturePixelFormat::Rgb10A2) {
                    dst[0]=static_cast<uint8_t>(std::lround(r*255.0f));
                    dst[1]=static_cast<uint8_t>(std::lround(g*255.0f));
                    dst[2]=static_cast<uint8_t>(std::lround(b*255.0f));
                } else {
                    r=PqToNits(r)/203.0f; g=PqToNits(g)/203.0f; b=PqToNits(b)/203.0f;
                    Bt2020To709(r,g,b);
                    dst[0]=EncodeSrgb(r); dst[1]=EncodeSrgb(g); dst[2]=EncodeSrgb(b);
                }
                break;
            }
            case CapturePixelFormat::Rgba16F: {
                uint16_t h[3];
                std::memcpy(h,row+x*8,6);
                constexpr float k=80.0f/203.0f;
                dst[0]=EncodeSrgb(HalfToFloat(h[0])*k);
                dst[1]=EncodeSrgb(HalfToFloat(h[1])*k);
                dst[2]=EncodeSrgb(HalfToFloat(h[2])*k);
                break;
            }
            }
            dst[3]=255;
        }
    }
    return out;
}

std::vector<uint8_t> ResizeBox(const std::vector<uint8_t>& rgba,int width,int height,CaptureRect rect,int outW,int outH) {
    std::vector<uint8_t> out;
    if(width<=0 || height<=0 || outW<=0 || outH<=0 || rgba.size()<static_cast<size_t>(width)*height*4) return out;
    rect.x=std::clamp(rect.x,0,width-1);
    rect.y=std::clamp(rect.y,0,height-1);
    rect.w=std::clamp(rect.w,1,width-rect.x);
    rect.h=std::clamp(rect.h,1,height-rect.y);
    out.resize(static_cast<size_t>(outW)*outH*4);
    for(int oy=0;oy<outH;++oy) {
        const int y0=rect.y+oy*rect.h/outH;
        const int y1=std::max(y0+1,rect.y+(oy+1)*rect.h/outH);
        for(int ox=0;ox<outW;++ox) {
            const int x0=rect.x+ox*rect.w/outW;
            const int x1=std::max(x0+1,rect.x+(ox+1)*rect.w/outW);
            uint32_t sum[4]{};
            uint32_t n=0;
            for(int y=y0;y<y1;++y) {
                const uint8_t* p=rgba.data()+(static_cast<size_t>(y)*width+x0)*4;
                for(int x=x0;x<x1;++x,p+=4) { sum[0]+=p[0]; sum[1]+=p[1]; sum[2]+=p[2]; sum[3]+=p[3]; ++n; }
            }
            uint8_t* d=out.data()+(static_cast<size_t>(oy)*outW+ox)*4;
            for(int c=0;c<4;++c) d[c]=static_cast<uint8_t>((sum[c]+n/2)/n);
        }
    }
    return out;
}

std::string ThumbnailFileName(std::string_view stageName) {
    std::string out;
    for(const char c:stageName) {
        const unsigned char u=static_cast<unsigned char>(c);
        if(u<0x20 || c=='/' || c=='\\' || c==':' || c=='*' || c=='?' || c=='"' || c=='<' || c=='>' || c=='|' || c=='.') return {};
        out+=static_cast<char>(std::toupper(u));
    }
    if(out.empty()) return {};
    return out+".webp";
}

}
