#include "host.h"
#include "ui_theme.h"
#include "native_hooks.h"
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_dx11.h>
#include <imm.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND,UINT,WPARAM,LPARAM);

namespace diva::stageswap {
namespace {
struct ContextScope {
    ImGuiContext* previous;
    explicit ContextScope(void* ctx):previous(ImGui::GetCurrentContext()) {
        ImGui::SetCurrentContext(static_cast<ImGuiContext*>(ctx));
    }
    ~ContextScope() {
        ImGui::SetCurrentContext(previous);
    }
};

bool PhysicalKeyDown(int key) {
    return (GetAsyncKeyState(key)&0x8000)!=0;
}

bool HotkeyMatches(const ParsedHotkey& hk,WPARAM w) {
    if(!hk.valid || w!=static_cast<WPARAM>(hk.vk)) return false;
    const bool ctrl=(GetKeyState(VK_CONTROL)&0x8000)!=0;
    const bool shift=(GetKeyState(VK_SHIFT)&0x8000)!=0;
    const bool alt=(GetKeyState(VK_MENU)&0x8000)!=0;
    return ctrl==hk.ctrl && shift==hk.shift && alt==hk.alt;
}

bool MouseClientPos(HWND hwnd,UINT message,LPARAM l,float& x,float& y) {
    if(message==WM_MOUSEWHEEL || message==WM_MOUSEHWHEEL) {
        POINT pt{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
        if(!ScreenToClient(hwnd,&pt)) return false;
        x=static_cast<float>(pt.x);
        y=static_cast<float>(pt.y);
        return true;
    }
    if(message>=WM_MOUSEFIRST && message<=WM_MOUSELAST) {
        x=static_cast<float>(GET_X_LPARAM(l));
        y=static_cast<float>(GET_Y_LPARAM(l));
        return true;
    }
    return false;
}

bool IsMouseButtonDownMsg(UINT message) {
    return message==WM_LBUTTONDOWN || message==WM_LBUTTONDBLCLK
        || message==WM_RBUTTONDOWN || message==WM_RBUTTONDBLCLK
        || message==WM_MBUTTONDOWN || message==WM_MBUTTONDBLCLK
        || message==WM_XBUTTONDOWN || message==WM_XBUTTONDBLCLK;
}
}

Host& App() {
    static Host* h=new Host;
    return *h;
}

std::string Host::DescribeInputState() const {
    const bool fg=!window || GetForegroundWindow()==window;
    return "面板="+std::to_string(view.open)
        +"，旁观="+std::to_string(view.passive)
        +"，文本="+std::to_string(view.passiveTextInput)
        +"，隔离="+std::to_string(captures.load())
        +"，待释放键="+std::to_string(std::count(swallowed.begin(),swallowed.end(),true))
        +"，待释放鼠标="+std::to_string(std::count(swallowedMouse.begin(),swallowedMouse.end(),true))
        +"，IME="+std::to_string(composing)+"/"+std::to_string(imeGuard)
        +"，释放保护="+std::to_string(GetTickCount64()<releaseUntil)
        +"，前台="+std::to_string(fg);
}

void Host::ResetInputState(const char* reason) {
    const bool hadState=view.open || view.passiveTextInput || captures || releaseUntil || composing || imeGuard
        || std::any_of(swallowed.begin(),swallowed.end(),[](bool v){ return v; })
        || std::any_of(swallowedMouse.begin(),swallowedMouse.end(),[](bool v){ return v; });
    const std::string before=hadState?DescribeInputState():std::string();
    view.OnWindowDeactivated();
    composing=false;
    imeGuard=false;
    releaseUntil=0;
    swallowed.fill(false);
    swallowedMouse.fill(false);
    releasedKeys.fill(false);
    releasedMouse.fill(false);
    captures=false;
    SetInputCapture(false);
    if(window && GetCapture()==window) ReleaseCapture();
    if(context) {
        ContextScope scope(context);
        auto& io=ImGui::GetIO();
        io.ClearInputKeys();
        for(int b=0;b<5;++b) io.AddMouseButtonEvent(b,false);
        io.AddFocusEvent(false);
        ImGui::ClearActiveID();
        if(auto* g=ImGui::GetCurrentContext()) g->MovingWindow=nullptr;
    }
    if(hadState && diagnostic) diagnostic(std::string("输入状态清理：")+reason+"；清理前["+before+"]");
}

void Host::FinishComposition(HWND hwnd) {
    if(!hwnd) return;
    HIMC ime=ImmGetContext(hwnd);
    if(!ime) {
        composing=false;
        return;
    }
    const LONG bytes=ImmGetCompositionStringW(ime,GCS_COMPSTR,nullptr,0);
    if(bytes>0) ImmNotifyIME(ime,NI_COMPOSITIONSTR,CPS_COMPLETE,0);
    else composing=false;
    ImmReleaseContext(hwnd,ime);
    if(diagnostic) diagnostic("IME 组合结束处理：bytes="+std::to_string(bytes));
}

void Host::UpdateInputCapture(uint64_t now,bool (*keyDown)(int)) {
    const bool passiveIdle=view.open && view.passive && !view.passiveTextInput;
    size_t recovered=0;
    if((!view.open || passiveIdle) && now>=releaseUntil) {
        if(!keyDown) keyDown=PhysicalKeyDown;
        for(size_t i=0;i<swallowed.size();++i) {
            if(swallowed[i] && !keyDown(static_cast<int>(i))) {
                swallowed[i]=false;
                releasedKeys[i]=true;
                ++recovered;
            }
        }
        const int mouseKeys[]{VK_LBUTTON,VK_RBUTTON,VK_MBUTTON};
        for(size_t i=0;i<swallowedMouse.size();++i) {
            if(swallowedMouse[i] && !keyDown(mouseKeys[i])) {
                swallowedMouse[i]=false;
                releasedMouse[i]=true;
                ++recovered;
            }
        }
    }
    // 旁观模式只在输入框输入时隔离游戏输入。
    const bool capture=(view.open && !passiveIdle) || now<releaseUntil
        || std::any_of(swallowed.begin(),swallowed.end(),[](bool v){ return v; })
        || std::any_of(swallowedMouse.begin(),swallowedMouse.end(),[](bool v){ return v; });
    const bool changed=captures.exchange(capture,std::memory_order_relaxed)!=capture;
    SetInputCapture(capture);
    if(recovered>0 && diagnostic) {
        diagnostic("输入释放恢复：recovered="+std::to_string(recovered)+"；"+DescribeInputState());
    }
    if(changed && diagnostic) {
        diagnostic(std::string("输入隔离切换：")+(capture?"开启":"关闭")+"；"+DescribeInputState());
    }
}

UiWhiteDecision Host::SyncUiWhite(bool knownLuma) {
    if(view.uiWhiteNits>0 || !knownLuma) return ResolveUiWhite(view.uiWhiteNits,{});
    if(uiColorProfileGame!=view.game) { uiColorProfile={}; nextUiColorProfileRead=0; }
    if(uiColorProfilePending.valid() && uiColorProfilePending.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        try {
            auto profile=uiColorProfilePending.get();
            if(uiColorProfileGame==view.game) uiColorProfile=std::move(profile);
        } catch(...) { uiColorProfile={}; }
    }
    const auto now=GetTickCount64();
    if(!uiColorProfilePending.valid() && now>=nextUiColorProfileRead) {
        uiColorProfileGame=view.game;
        nextUiColorProfileRead=now+1000;
        const auto file=view.game/"ReShade.ini";
        const auto gameWindow=window;
        try {
            uiColorProfilePending=std::async(std::launch::async,[file,gameWindow]{ return ReadUiColorProfile(file,gameWindow); });
        } catch(...) {}
    }
    return ResolveUiWhite(0,uiColorProfile);
}

void Host::Init(const fs::path& home,const fs::path& game) {
    std::lock_guard lock(mutex);
    if(context) return;
    view.home=home;
    view.game=game;
    view.isWindowActive=[this](){
        if(preview) return true;
        if(!window) return false;
        return windowActive && GetForegroundWindow()==window && !IsIconic(window);
    };
    view.ReloadSettings();
    auto* old=ImGui::GetCurrentContext();
    context=ImGui::CreateContext();
    SetupStyle(view.fontSize);
    view.fontDirty=false;
    ImGui::SetCurrentContext(old);
}

bool Host::Attach(IDXGISwapChain* chain,ID3D11Device* newDevice,ID3D11DeviceContext* newContext) {
    std::lock_guard lock(mutex);
    if(!context || !chain) return false;
    ContextScope scope(context);
    DXGI_SWAP_CHAIN_DESC desc{};
    if(FAILED(chain->GetDesc(&desc))) return false;
    if(initialized) {
        if(device==newDevice && window==desc.OutputWindow) return true;
        ResetInputState("图形设备或窗口重绑");
        previewCache.ResetGpu();
        thumbnails.ResetGpu();
        uiColorRenderer.Reset();
        lastUiColorDiagnostic.clear();
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        initialized=false;
        if(previous && reinterpret_cast<WNDPROC>(GetWindowLongPtrW(window,GWLP_WNDPROC))==StageSwapWndProc) {
            SetWindowLongPtrW(window,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(previous));
            previous=nullptr;
        }
    }
    if(window!=desc.OutputWindow) previous=nullptr;
    window=desc.OutputWindow;
    device=newDevice;
    deviceContext=newContext;
    if(!ImGui_ImplWin32_Init(window)) return false;
    if(!ImGui_ImplDX11_Init(device,deviceContext)) { ImGui_ImplWin32_Shutdown(); return false; }
    previewCache.Initialize(view.home,view.game,[this](const std::string& msg){ if(diagnostic) diagnostic(msg); });
    thumbnails.Initialize(view.home,[this](const std::string& msg){ if(diagnostic) diagnostic(msg); });
    initialized=true;
    return true;
}

void Host::PumpInputMessages() {
    if(!view.open || !window) return;
    if(view.passive && !view.passiveTextInput) return; // 旁观模式下键盘消息归游戏自己的消息循环
    MSG message{};
    for(int count=0;count<64;++count) {
        if(!PeekMessageW(&message,window,WM_KEYFIRST,WM_IME_COMPOSITION,PM_REMOVE)
            && !PeekMessageW(&message,window,WM_IME_SETCONTEXT,WM_IME_KEYUP,PM_REMOVE)) return;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

LRESULT CALLBACK StageSwapWndProc(HWND hwnd,UINT message,WPARAM w,LPARAM l) {
    return App().Message(hwnd,message,w,l);
}

LRESULT Host::Message(HWND hwnd,UINT message,WPARAM w,LPARAM l) {
    bool useDefault=false;
    LRESULT result=0;
    {
        std::lock_guard lock(mutex);
        result=HandleMessage(hwnd,message,w,l,useDefault);
    }
    if(!useDefault) return result;
    return DefWindowProcW(hwnd,message,w,l);
}

LRESULT Host::HandleMessage(HWND hwnd,UINT message,WPARAM w,LPARAM l,bool& useDefault) {
    const bool key=(message==WM_KEYDOWN || message==WM_SYSKEYDOWN || message==WM_KEYUP || message==WM_SYSKEYUP);
    const bool down=(message==WM_KEYDOWN || message==WM_SYSKEYDOWN);
    if(!context || !initialized) {
        return previous?CallWindowProcW(previous,hwnd,message,w,l):DefWindowProcW(hwnd,message,w,l);
    }
    ContextScope scope(context);

    if(key && down) releasedKeys[w&255]=false;
    if(message==WM_LBUTTONDOWN) releasedMouse[0]=false;
    if(message==WM_RBUTTONDOWN) releasedMouse[1]=false;
    if(message==WM_MBUTTONDOWN) releasedMouse[2]=false;

    // 播中热切轮切（PV 中有效，面板开关与否均可）。
    if(key && down && !(l&(1LL<<30)) && (view.hotNext.valid || view.hotPrev.valid) && view.InPv()) {
        const bool next=view.hotNext.valid && HotkeyMatches(view.hotNext,w);
        const bool prev=!next && view.hotPrev.valid && HotkeyMatches(view.hotPrev,w);
        if(next || prev) {
            view.HotCycle(next?1:-1);
            swallowed[w&255]=true;
            return 0;
        }
    }
    if(key && down && !(l&(1LL<<30)) && HotkeyMatches(view.hotkey,w)) {
        if(view.open && view.passive) {
            // 自动弹出的旁观面板：热键转为完整接管（键盘进入面板），而不是关闭。
            if(diagnostic) {
                const auto& b=view.hdrBackgroundBounds;
                const auto& io=ImGui::GetIO();
                char buf[256]{};
                std::snprintf(buf,sizeof(buf),"旁观模式转完整接管（热键）；Display=%.0fx%.0f，面板=(%.0f,%.0f)-(%.0f,%.0f)，Mouse=(%.0f,%.0f)，passiveMouseOver=%d",
                    io.DisplaySize.x,io.DisplaySize.y,b.x,b.y,b.z,b.w,io.MousePos.x,io.MousePos.y,view.passiveMouseOver?1:0);
                diagnostic(buf);
            }
            view.Promote();
            ImGui::GetIO().ClearInputKeys();
            POINT pt{};
            if(GetCursorPos(&pt) && ScreenToClient(hwnd,&pt)) {
                ImGui::GetIO().AddMousePosEvent(static_cast<float>(pt.x),static_cast<float>(pt.y));
            }
            swallowed[w&255]=true;
            UpdateInputCapture(GetTickCount64());
            return 0;
        }
        view.open=!view.open;
        if(!view.open) view.OnUserClosed();
        if(view.open) {
            if(view.onFirstOpen) { auto fn=std::move(view.onFirstOpen); view.onFirstOpen=nullptr; fn(); }
            if(view.onOpen) view.onOpen();
        } else {
            releaseUntil=GetTickCount64()+120;
        }
        ImGui::GetIO().ClearInputKeys();
        // 面板开闭瞬间同步当前真实鼠标位置，防止再次打开时残留旧坐标误触发槽位悬浮窗。
        POINT pt{};
        if(GetCursorPos(&pt) && ScreenToClient(hwnd,&pt)) {
            ImGui::GetIO().AddMousePosEvent(static_cast<float>(pt.x),static_cast<float>(pt.y));
        } else {
            ImGui::GetIO().AddMousePosEvent(-FLT_MAX,-FLT_MAX);
        }
        swallowed[w&255]=true;
        UpdateInputCapture(GetTickCount64());
        return 0;
    }

    if(message==WM_IME_STARTCOMPOSITION) { composing=true; imeGuard=true; }
    if(message==WM_IME_ENDCOMPOSITION) { composing=false; imeGuard=true; }
    if(message==WM_SETFOCUS || (message==WM_ACTIVATEAPP && w) || (message==WM_ACTIVATE && LOWORD(w)!=WA_INACTIVE)) {
        windowActive=true;
    }
    if(message==WM_KILLFOCUS) { windowActive=false; lastDeactivateTick=GetTickCount64(); ResetInputState("窗口失焦"); }
    if(message==WM_ACTIVATEAPP && !w) { windowActive=false; lastDeactivateTick=GetTickCount64(); ResetInputState("应用失活"); }
    if(message==WM_ACTIVATE && LOWORD(w)==WA_INACTIVE) { windowActive=false; lastDeactivateTick=GetTickCount64(); ResetInputState("窗口失活"); }

    const bool imeActive=composing || imeGuard;
    const bool isImeCommitKey=(w==VK_TAB || w==VK_RETURN || w==VK_ESCAPE || w==VK_SPACE
        || w==VK_UP || w==VK_DOWN || w==VK_LEFT || w==VK_RIGHT);

    if(view.open && view.passive) {
        const bool ctrl=(GetKeyState(VK_CONTROL)&0x8000)!=0;
        const bool alt=(GetKeyState(VK_MENU)&0x8000)!=0;
        const bool shift=(GetKeyState(VK_SHIFT)&0x8000)!=0;
        const bool text=view.passiveTextInput;
        if(key && down && !(l&(1LL<<30)) && !imeActive && !text) {
            if(w==VK_TAB && !ctrl && !alt && !shift) {
                view.Promote();
                ImGui::GetIO().ClearInputKeys();
                swallowed[w&255]=true;
                UpdateInputCapture(GetTickCount64());
                return 0;
            }
            if(ctrl && !alt && w=='E') { view.RequestQuickApply(false); swallowed[w&255]=true; return 0; }
            if(ctrl && !alt && w=='P') { view.RequestQuickRestore(false); swallowed[w&255]=true; return 0; }
            if(ctrl && !alt && w=='D') { view.RequestToggleFavorite(); swallowed[w&255]=true; return 0; }
        }
        const bool mouse=(message>=WM_MOUSEFIRST && message<=WM_MOUSELAST) || message==WM_MOUSELEAVE;
        const bool ime=(message>=WM_IME_STARTCOMPOSITION && message<=WM_IME_COMPOSITION) || (message>=WM_IME_SETCONTEXT && message<=WM_IME_KEYUP);
        if(message==WM_SETFOCUS || message==WM_SETCURSOR) {
            ImGui_ImplWin32_WndProcHandler(hwnd,message,w,l);
        } else if(mouse) {
            if(message==WM_MOUSELEAVE) {
                ImGui_ImplWin32_WndProcHandler(hwnd,message,w,l);
            } else {
                // 鼠标位置始终交给 ImGui 以便悬停判断；按键/滚轮也先同步坐标，并用实时面板矩形兜底避免上一帧滞后。
                float mx=0.0f,my=0.0f;
                const bool hasPos=MouseClientPos(hwnd,message,l,mx,my);
                if(hasPos) ImGui::GetIO().AddMousePosEvent(mx,my);
                const bool hitPanel=hasPos && view.HitTestPanel(mx,my);
                const bool overPanel=view.passiveMouseOver || hitPanel;
                if(!passiveClickLogged && (message==WM_LBUTTONDOWN || message==WM_LBUTTONDBLCLK) && diagnostic) {
                    passiveClickLogged=true;
                    const auto& b=view.hdrBackgroundBounds;
                    const auto& io=ImGui::GetIO();
                    char buf[256]{};
                    std::snprintf(buf,sizeof(buf),"旁观模式首次左键：pos=(%.0f,%.0f)，hitPanel=%d，passiveMouseOver=%d，Display=%.0fx%.0f，面板=(%.0f,%.0f)-(%.0f,%.0f)",
                        mx,my,hitPanel?1:0,view.passiveMouseOver?1:0,io.DisplaySize.x,io.DisplaySize.y,b.x,b.y,b.z,b.w);
                    diagnostic(buf);
                }
                if(text && IsMouseButtonDownMsg(message) && !overPanel) {
                    if(composing) FinishComposition(hwnd);
                    composing=false;
                    imeGuard=false;
                    view.DemoteToPassive();
                    ImGui::ClearActiveID();
                    ImGui::SetWindowFocus(nullptr);
                    if(window && GetCapture()==window) ReleaseCapture();
                    UpdateInputCapture(GetTickCount64());
                } else if(!IsMouseButtonDownMsg(message) || overPanel || text) {
                    ImGui_ImplWin32_WndProcHandler(hwnd,message,w,l);
                }
                if(overPanel) {
                    if(message==WM_LBUTTONDOWN || message==WM_LBUTTONDBLCLK) swallowedMouse[0]=true;
                    if(message==WM_RBUTTONDOWN || message==WM_RBUTTONDBLCLK) swallowedMouse[1]=true;
                    if(message==WM_MBUTTONDOWN || message==WM_MBUTTONDBLCLK) swallowedMouse[2]=true;
                    if(message==WM_LBUTTONUP) swallowedMouse[0]=false;
                    if(message==WM_RBUTTONUP) swallowedMouse[1]=false;
                    if(message==WM_MBUTTONUP) swallowedMouse[2]=false;
                    return 0;
                }
                if(message==WM_LBUTTONUP && swallowedMouse[0]) { swallowedMouse[0]=false; return 0; }
                if(message==WM_RBUTTONUP && swallowedMouse[1]) { swallowedMouse[1]=false; return 0; }
                if(message==WM_MBUTTONUP && swallowedMouse[2]) { swallowedMouse[2]=false; return 0; }
            }
        } else if(text && (key || message==WM_CHAR || message==WM_SYSCHAR || ime)) {
            if(key && !down && w==VK_RETURN && composing) FinishComposition(hwnd);
            if(key && imeActive && isImeCommitKey) {
                if(!down && !composing) imeGuard=false;
                useDefault=true;
                return 0;
            }
            if(key && !down && !composing) imeGuard=false;
            if(key && down && !(l&(1LL<<30)) && !imeActive && w==VK_ESCAPE && !ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup)) {
                view.DemoteToPassive();
                ImGui::ClearActiveID();
                ImGui::SetWindowFocus(nullptr);
                ImGui::GetIO().ClearInputKeys();
                releaseUntil=GetTickCount64()+80;
                swallowed[w&255]=true;
                UpdateInputCapture(GetTickCount64());
                return 0;
            }
            if(key && !imeActive && view.IsStagesTab() && !ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup)
               && (w==VK_UP || w==VK_DOWN || w==VK_PRIOR || w==VK_NEXT)) {
                if(down) {
                    const int repeats=std::max(1,static_cast<int>(l&0xFFFF));
                    if(w==VK_UP) view.QueueListMove(-repeats);
                    else if(w==VK_DOWN) view.QueueListMove(repeats);
                    else if(w==VK_PRIOR) view.QueueListMove(-10*repeats);
                    else if(w==VK_NEXT) view.QueueListMove(10*repeats);
                    swallowed[w&255]=true;
                } else {
                    swallowed[w&255]=false;
                }
                return 0;
            }
            if(key && down && w!=VK_PROCESSKEY) swallowed[w&255]=true;
            if(key && !down) swallowed[w&255]=false;
            ImGui_ImplWin32_WndProcHandler(hwnd,message,w,l);
            if(ime) { useDefault=true; return 0; }
            return 0;
        } else if(key && !down && swallowed[w&255]) {
            swallowed[w&255]=false;
            if(!composing) imeGuard=false;
            return 0;
        }
        return previous?CallWindowProcW(previous,hwnd,message,w,l):DefWindowProcW(hwnd,message,w,l);
    }
    if(view.open) {
        if(message==WM_LBUTTONDOWN) swallowedMouse[0]=true;
        if(message==WM_RBUTTONDOWN) swallowedMouse[1]=true;
        if(message==WM_MBUTTONDOWN) swallowedMouse[2]=true;
        if(message==WM_LBUTTONUP) swallowedMouse[0]=releasedMouse[0]=false;
        if(message==WM_RBUTTONUP) swallowedMouse[1]=releasedMouse[1]=false;
        if(message==WM_MBUTTONUP) swallowedMouse[2]=releasedMouse[2]=false;
        if(key && !down) releasedKeys[w&255]=false;
        if(key && !down && w==VK_RETURN && composing) FinishComposition(hwnd);
        if(key && imeActive && isImeCommitKey) {
            if(!down && !composing) imeGuard=false;
            useDefault=true;
            return 0;
        }

        const bool ctrl=(GetKeyState(VK_CONTROL)&0x8000)!=0;
        const bool alt=(GetKeyState(VK_MENU)&0x8000)!=0;
        const bool shift=(GetKeyState(VK_SHIFT)&0x8000)!=0;
        if(key && down && !(l&(1LL<<30)) && !imeActive && !ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup)) {
            // 聚焦态：Tab 返回游戏（旁观态）；Ctrl+E 应用并自动返回游戏；Ctrl+P 还原并自动返回游戏。
            if(w==VK_TAB && !ctrl && !alt && !shift) {
                view.DemoteToPassive();
                releaseUntil=GetTickCount64()+80;
                swallowed[w&255]=true;
                ImGui::ClearActiveID();
                ImGui::GetIO().ClearInputKeys();
                UpdateInputCapture(GetTickCount64());
                return 0;
            }
            if(ctrl && !alt && w=='E') {
                view.RequestQuickApply(true);
                releaseUntil=GetTickCount64()+80;
                swallowed[w&255]=true;
                ImGui::GetIO().ClearInputKeys();
                UpdateInputCapture(GetTickCount64());
                return 0;
            }
            if(ctrl && !alt && w=='P') {
                view.RequestQuickRestore(true);
                releaseUntil=GetTickCount64()+80;
                swallowed[w&255]=true;
                ImGui::GetIO().ClearInputKeys();
                UpdateInputCapture(GetTickCount64());
                return 0;
            }
            if(ctrl && !alt && !shift && w=='D') {
                view.RequestToggleFavorite();
                swallowed[w&255]=true;
                return 0;
            }
            if(w==VK_ESCAPE) {
                if(view.IsAutoOpened()) {
                    view.DemoteToPassive();
                    releaseUntil=GetTickCount64()+80;
                } else {
                    view.open=false;
                    view.OnUserClosed();
                    releaseUntil=GetTickCount64()+120;
                }
                swallowed[w&255]=true;
                ImGui::ClearActiveID();
                ImGui::GetIO().ClearInputKeys();
                UpdateInputCapture(GetTickCount64());
                return 0;
            }
        }
        // 参照 DivaInGameSearch：在“选择舞台”页且未处于 IME 组词/弹窗时，
        // 直接在宿主层拦截 ↑/↓/PgUp/PgDn 转给舞台列表，不喂给 ImGui，确保光标始终留在搜索框内、不跳焦点框。
        if(key && !imeActive && view.IsStagesTab() && !ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup)
           && (w==VK_UP || w==VK_DOWN || w==VK_PRIOR || w==VK_NEXT)) {
            if(down) {
                const int repeats=std::max(1,static_cast<int>(l&0xFFFF));
                if(w==VK_UP) view.QueueListMove(-repeats);
                else if(w==VK_DOWN) view.QueueListMove(repeats);
                else if(w==VK_PRIOR) view.QueueListMove(-10*repeats);
                else if(w==VK_NEXT) view.QueueListMove(10*repeats);
                swallowed[w&255]=true;
            } else {
                swallowed[w&255]=false;
            }
            return 0;
        }
        if(key && down && w!=VK_PROCESSKEY) swallowed[w&255]=true;

        ImGui_ImplWin32_WndProcHandler(hwnd,message,w,l);
        if((message>=WM_IME_STARTCOMPOSITION && message<=WM_IME_COMPOSITION) || (message>=WM_IME_SETCONTEXT && message<=WM_IME_KEYUP)) {
            useDefault=true;
            return 0;
        }
        if(key || message==WM_CHAR || message==WM_SYSCHAR || message==WM_INPUT || (message>=WM_MOUSEFIRST && message<=WM_MOUSELAST)) {
            if(key && !down) { swallowed[w&255]=false; if(!composing) imeGuard=false; }
            useDefault=(message==WM_INPUT);
            return 0;
        }
    } else if(message==WM_LBUTTONUP && (swallowedMouse[0] || releasedMouse[0])) { swallowedMouse[0]=releasedMouse[0]=false; return 0; }
    else if(message==WM_RBUTTONUP && (swallowedMouse[1] || releasedMouse[1])) { swallowedMouse[1]=releasedMouse[1]=false; return 0; }
    else if(message==WM_MBUTTONUP && (swallowedMouse[2] || releasedMouse[2])) { swallowedMouse[2]=releasedMouse[2]=false; return 0; }
    else if(key && !down && (swallowed[w&255] || releasedKeys[w&255])) { swallowed[w&255]=releasedKeys[w&255]=false; if(!composing) imeGuard=false; return 0; }
    else if(message==WM_CHAR && GetTickCount64()<releaseUntil) return 0;

    return previous?CallWindowProcW(previous,hwnd,message,w,l):DefWindowProcW(hwnd,message,w,l);
}

void Host::Frame(IDXGISwapChain* chain) {
    std::lock_guard lock(mutex);
    if(!initialized) return;

    if(!preview && !previous) {
        auto current=reinterpret_cast<WNDPROC>(GetWindowLongPtrW(window,GWLP_WNDPROC));
        if(current==StageSwapWndProc) { ResetInputState("窗口输入链状态异常"); return; }
        SetLastError(0);
        auto old=SetWindowLongPtrW(window,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(StageSwapWndProc));
        if(!old) { ResetInputState("窗口输入隔离安装失败"); return; }
        previous=reinterpret_cast<WNDPROC>(old);
    }

    ContextScope scope(context);
    const uint64_t nowTick=GetTickCount64();
    if(!windowActive && window && nowTick>=lastDeactivateTick+250
       && GetForegroundWindow()==window && !IsIconic(window)) {
        windowActive=true;
    }
    if(!composing && imeGuard) {
        const bool anyImeKeyDown=PhysicalKeyDown(VK_RETURN) || PhysicalKeyDown(VK_ESCAPE)
            || PhysicalKeyDown(VK_SPACE) || PhysicalKeyDown(VK_TAB);
        if(!view.open || (view.passive && !view.passiveTextInput) || !anyImeKeyDown) imeGuard=false;
    }
    const bool wasOpen=view.open;
    UpdateInputCapture(nowTick);

    const bool drawHud=view.WantsFrame();
    if(!view.open && !drawHud && !preview) return;

    ID3D11Texture2D* buffer=nullptr;
    if(FAILED(chain->GetBuffer(0,IID_PPV_ARGS(&buffer)))) return;
    D3D11_TEXTURE2D_DESC bufferDesc{};
    buffer->GetDesc(&bufferDesc);
    buffer->Release();

    // 参照 DivaPVSeek / DivaDSCTimeline：ui_scale > 0 时直接使用用户指定倍率（不强行叠加自动缩放）；
    // ui_scale == 0（auto）时走温和非线性曲线（1080p=1.00，2K≈1.25，4K≈1.70）。
    ImGui_ImplWin32_NewFrame();
    auto& io=ImGui::GetIO();
    if(preview && bufferDesc.Width>0 && bufferDesc.Height>0) {
        io.DisplaySize={static_cast<float>(bufferDesc.Width),static_cast<float>(bufferDesc.Height)};
    }
    if(io.DisplaySize.x<=0 || io.DisplaySize.y<=0 || !bufferDesc.Width || !bufferDesc.Height) return;
    float targetScale=1.0f;
    if(std::isfinite(view.settings.uiScale) && view.settings.uiScale>0.0f) {
        targetScale=std::clamp(view.settings.uiScale,0.75f,2.50f);
    } else {
        const float raw=std::min(io.DisplaySize.x/1920.0f,io.DisplaySize.y/1080.0f);
        const float curved=raw>=1.0f?std::pow(raw,0.78f):std::max(0.85f,std::pow(raw,0.65f));
        targetScale=std::clamp(std::round(curved*20.0f)/20.0f,0.85f,2.50f);
    }
    if(std::fabs(targetScale-view.builtScale)>0.02f) view.fontDirty=true;

    if(view.fontDirty) {
        ImGui_ImplDX11_InvalidateDeviceObjects();
        ImGui::GetIO().Fonts->Clear();
        view.uiScaleEffective=targetScale;
        view.builtScale=targetScale;
        SetupStyle(std::clamp(view.fontSize*targetScale,12.0f,72.0f),targetScale);
        view.fontDirty=false;
        view.styleDirty=false;
    }
    if(view.styleDirty) {
        ApplyUiTheme(ImGui::GetStyle());
        if(view.uiScaleEffective!=1.0f) ImGui::GetStyle().ScaleAllSizes(view.uiScaleEffective);
        view.styleDirty=false;
    }

    ImGui_ImplDX11_NewFrame();
    io.DisplayFramebufferScale={bufferDesc.Width/io.DisplaySize.x,bufferDesc.Height/io.DisplaySize.y};
    if(view.open && view.passive && window && GetForegroundWindow()==window) {
        POINT pt{};
        if(GetCursorPos(&pt) && ScreenToClient(window,&pt)) {
            io.AddMousePosEvent(static_cast<float>(pt.x),static_cast<float>(pt.y));
        }
    }
    ImGui::NewFrame();
    view.Draw();
    ImGui::Render();

    const bool nowPassiveOpen=view.open && view.passive;
    if(nowPassiveOpen && !wasPassiveOpen) passiveClickLogged=false;
    wasPassiveOpen=nowPassiveOpen;
    if(view.open && diagnostic) {
        RECT cr{};
        if(window) GetClientRect(window,&cr);
        const auto& b=view.hdrBackgroundBounds;
        const int pw=static_cast<int>(std::lround(b.z-b.x));
        const int ph=static_cast<int>(std::lround(b.w-b.y));
        char key[160]{};
        std::snprintf(key,sizeof(key),"%.0fx%.0f|%ux%u|%ldx%ld|%.2fx%.2f|%dx%d",
            io.DisplaySize.x,io.DisplaySize.y,bufferDesc.Width,bufferDesc.Height,
            cr.right-cr.left,cr.bottom-cr.top,io.DisplayFramebufferScale.x,io.DisplayFramebufferScale.y,
            pw,ph);
        if(lastDisplayDiagnostic!=key) {
            lastDisplayDiagnostic=key;
            char buf[256]{};
            std::snprintf(buf,sizeof(buf),"界面几何：Display=%.0fx%.0f，BackBuffer=%ux%u，Client=%ldx%ld，Scale=%.2fx%.2f，面板=(%.0f,%.0f)-(%.0f,%.0f)",
                io.DisplaySize.x,io.DisplaySize.y,bufferDesc.Width,bufferDesc.Height,
                cr.right-cr.left,cr.bottom-cr.top,io.DisplayFramebufferScale.x,io.DisplayFramebufferScale.y,
                b.x,b.y,b.z,b.w);
            diagnostic(buf);
        }
    }

    if(wasOpen && !view.open) {
        view.passiveTextInput=false;
        view.passiveMouseOver=false;
        releaseUntil=GetTickCount64()+120;
        ImGui::GetIO().ClearInputKeys();
        ImGui::ClearActiveID();
        UpdateInputCapture(GetTickCount64());
    }

    buffer=nullptr;
    ID3D11RenderTargetView* target=nullptr;
    if(SUCCEEDED(chain->GetBuffer(0,IID_PPV_ARGS(&buffer)))) {
        device->CreateRenderTargetView(buffer,nullptr,&target);
    }
    if(target) {
        const bool knownLuma=HasKnownDivaLuma();
        const auto output=ResolveUiColorOutput(view.uiOutputMode,bufferDesc.Format,knownLuma);
        const auto white=output==UiColorOutput::Legacy?UiWhiteDecision{}:SyncUiWhite(knownLuma);
        HRESULT colorResult=S_OK;
        if(output==UiColorOutput::Legacy) {
            uiColorRenderer.Reset();
            ID3D11RenderTargetView* previousTargets[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
            ID3D11DepthStencilView* depth=nullptr;
            deviceContext->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT,previousTargets,&depth);
            deviceContext->OMSetRenderTargets(1,&target,nullptr);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
            deviceContext->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT,previousTargets,depth);
            for(auto* rt:previousTargets) if(rt) rt->Release();
            if(depth) depth->Release();
        } else {
            const ImVec4* bounds=(view.hdrBackgroundBounds.z>view.hdrBackgroundBounds.x)?&view.hdrBackgroundBounds:nullptr;
            colorResult=uiColorRenderer.Render(device,deviceContext,buffer,target,ImGui::GetDrawData(),output,white.nits,bounds);
        }
        const auto colorDiag=std::string("界面色彩：")+UiColorOutputName(output)+"；配置="+view.uiOutputMode
            +"；格式="+std::to_string(bufferDesc.Format)+"；Luma="+(knownLuma?"是":"否")+"；结果="+std::to_string(colorResult);
        if(colorDiag!=lastUiColorDiagnostic) {
            lastUiColorDiagnostic=colorDiag;
            if(diagnostic) diagnostic(colorDiag);
        }
        target->Release();
    }
    if(buffer) buffer->Release();
}

void Host::Shutdown() {
    std::lock_guard lock(mutex);
    if(!context) return;
    ResetInputState("宿主关闭");
    previewCache.Shutdown();
    thumbnails.Shutdown();
    uiColorRenderer.Reset();
    lastUiColorDiagnostic.clear();
    if(uiColorProfilePending.valid()) uiColorProfilePending.wait();
    ContextScope scope(context);
    if(initialized) {
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        initialized=false;
    }
    if(previous && reinterpret_cast<WNDPROC>(GetWindowLongPtrW(window,GWLP_WNDPROC))==StageSwapWndProc) {
        SetWindowLongPtrW(window,GWLP_WNDPROC,reinterpret_cast<LONG_PTR>(previous));
    }
}
}
