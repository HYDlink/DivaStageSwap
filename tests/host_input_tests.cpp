#include "host.h"
#include <imgui.h>
#include <imgui_internal.h>
#include <cstdio>
#include <string>
#include <vector>

using namespace diva::stageswap;

namespace {
int gFailed = 0;
void Check(bool cond, const char* expr, int line) {
    if(!cond) {
        std::fprintf(stderr, "[FAIL] line %d: %s\n", line, expr);
        ++gFailed;
    }
}
#define CHECK(x) Check((x), #x, __LINE__)

bool AllKeysUp(int) { return false; }

struct CtxGuard {
    ImGuiContext* prev;
    explicit CtxGuard(void* c) : prev(ImGui::GetCurrentContext()) {
        ImGui::SetCurrentContext(static_cast<ImGuiContext*>(c));
    }
    ~CtxGuard() { ImGui::SetCurrentContext(prev); }
};
}

int main() {
    Host host;
    std::vector<std::string> logs;
    host.diagnostic = [&](const std::string& m) { logs.push_back(m); };
    host.Init(fs::temp_directory_path(), fs::temp_directory_path());
    host.initialized = true;
    host.window = nullptr;

    // 1. Title-bar-only window dragging enabled
    {
        CtxGuard cg(host.context);
        CHECK(ImGui::GetIO().ConfigWindowsMoveFromTitleBarOnly);
    }

    // 2. Deactivation full reset + pre-reset snapshot
    {
        host.view.open = true;
        host.view.passive = true;
        host.view.passiveTextInput = true;
        host.composing = true;
        host.imeGuard = true;
        host.swallowed['A'] = true;
        host.swallowedMouse[0] = true;
        host.releaseUntil = GetTickCount64() + 5000;
        ImGuiWindow* dummyWin = nullptr;
        {
            CtxGuard cg(host.context);
            auto* g = ImGui::GetCurrentContext();
            dummyWin = IM_NEW(ImGuiWindow)(g, "dummy");
            g->ActiveId = 0x1234;
            g->MovingWindow = dummyWin;
        }
        host.UpdateInputCapture(GetTickCount64(), AllKeysUp);
        CHECK(host.captures.load());

        logs.clear();
        bool useDefault = false;
        host.HandleMessage(nullptr, WM_ACTIVATEAPP, 0, 0, useDefault);
        CHECK(!host.windowActive);
        CHECK(!host.view.open);
        CHECK(!host.view.passiveTextInput);
        CHECK(!host.composing);
        CHECK(!host.imeGuard);
        CHECK(!host.captures.load());
        CHECK(host.releaseUntil == 0);
        {
            CtxGuard cg(host.context);
            auto* g = ImGui::GetCurrentContext();
            CHECK(g->ActiveId == 0);
            CHECK(g->MovingWindow == nullptr);
        }
        bool foundPreSnapshot = false;
        for(const auto& s : logs) {
            if(s.find("输入状态清理：应用失活；清理前[") != std::string::npos
               && s.find("面板=1") != std::string::npos
               && s.find("文本=1") != std::string::npos
               && s.find("隔离=1") != std::string::npos
               && s.find("IME=1/1") != std::string::npos) {
                foundPreSnapshot = true;
            }
        }
        CHECK(foundPreSnapshot);
        { CtxGuard cg(host.context); IM_DELETE(dummyWin); }
    }

    // 3. Inactive window must not auto-reopen in confirming state; foreground resumes cleanly
    {
        bool active = false;
        host.view.settings.autoOpenOnConfirm = true;
        host.view.settings.showBadge = false;
        host.view.isWindowActive = [&]() { return active; };
        host.view.readSongSelect = []() {
            SongSelectState s{};
            s.inSongSelect = true;
            s.confirming = true;
            s.pvId = 100;
            s.selectorState = 8;
            return s;
        };
        host.view.open = false;
        {
            CtxGuard cg(host.context);
            auto& io = ImGui::GetIO();
            io.DisplaySize = ImVec2(1920.0f, 1080.0f);
            io.DeltaTime = 1.0f / 60.0f;
            if(!io.Fonts->IsBuilt()) io.Fonts->Build();
            ImGui::NewFrame();
            host.view.Draw();
            ImGui::EndFrame();
        }
        CHECK(!host.view.open);
        CHECK(!host.view.WantsFrame());
        active = true;
        CHECK(host.view.WantsFrame());
        {
            CtxGuard cg(host.context);
            ImGui::NewFrame();
            host.view.Draw();
            ImGui::EndFrame();
        }
        CHECK(host.view.open);
        CHECK(host.view.passive);
    }

    // 4. Passive text input + IME composition forwarding & imeGuard lifecycle
    {
        host.windowActive = true;
        host.view.open = true;
        host.view.passive = true;
        host.view.passiveTextInput = true;
        host.composing = false;
        host.imeGuard = false;
        bool useDefault = false;

        host.HandleMessage(nullptr, WM_IME_STARTCOMPOSITION, 0, 0, useDefault);
        CHECK(host.composing && host.imeGuard);

        // Tab/Esc/Space while composing -> forwarded with useDefault=true, no promote/exit
        useDefault = false;
        host.HandleMessage(nullptr, WM_KEYDOWN, VK_TAB, 0, useDefault);
        CHECK(useDefault);
        CHECK(host.view.passive);

        useDefault = false;
        host.HandleMessage(nullptr, WM_KEYDOWN, VK_ESCAPE, 0, useDefault);
        CHECK(useDefault);
        CHECK(host.view.passiveTextInput);

        // End composition keeps imeGuard until trailing keyup clears it
        useDefault = false;
        host.HandleMessage(nullptr, WM_IME_ENDCOMPOSITION, 0, 0, useDefault);
        CHECK(!host.composing && host.imeGuard);

        useDefault = false;
        host.HandleMessage(nullptr, WM_KEYDOWN, VK_RETURN, 0, useDefault);
        CHECK(useDefault);
        CHECK(host.imeGuard);

        useDefault = false;
        host.HandleMessage(nullptr, WM_KEYUP, VK_RETURN, 0, useDefault);
        CHECK(useDefault);
        CHECK(!host.imeGuard);
    }

    // 5. Passive text input (non-IME) + Esc exits immediately and releases capture
    {
        host.view.open = true;
        host.view.passive = true;
        host.view.passiveTextInput = true;
        host.composing = false;
        host.imeGuard = false;
        {
            CtxGuard cg(host.context);
            ImGui::GetCurrentContext()->ActiveId = 0x9999;
        }
        bool useDefault = false;
        host.HandleMessage(nullptr, WM_KEYDOWN, VK_ESCAPE, 0, useDefault);
        CHECK(!useDefault);
        CHECK(!host.view.passiveTextInput);
        {
            CtxGuard cg(host.context);
            CHECK(ImGui::GetCurrentContext()->ActiveId == 0);
        }
        host.UpdateInputCapture(host.releaseUntil + 10, AllKeysUp);
        CHECK(!host.captures.load());
    }

    // 6. Passive text input + click outside panel immediately exits text input and releases capture
    {
        host.view.open = true;
        host.view.passive = true;
        host.view.passiveTextInput = true;
        host.view.passiveMouseOver = false;
        host.view.hdrBackgroundBounds = ImVec4(1000.0f, 100.0f, 1800.0f, 900.0f);
        host.releaseUntil = 0;
        host.swallowed.fill(false);
        host.swallowedMouse.fill(false);
        host.UpdateInputCapture(GetTickCount64(), AllKeysUp);
        CHECK(host.captures.load());
        {
            CtxGuard cg(host.context);
            ImGui::GetCurrentContext()->ActiveId = 0x7777;
        }
        bool useDefault = false;
        host.HandleMessage(nullptr, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(200, 200), useDefault);
        CHECK(!host.view.passiveTextInput);
        CHECK(!host.captures.load());
        {
            CtxGuard cg(host.context);
            CHECK(ImGui::GetCurrentContext()->ActiveId == 0);
        }
    }

    if(host.context) {
        ImGui::DestroyContext(static_cast<ImGuiContext*>(host.context));
        host.context = nullptr;
    }

    if(gFailed == 0) {
        std::printf("HostInputTests: all checks passed.\n");
        return 0;
    }
    std::fprintf(stderr, "HostInputTests: %d check(s) failed.\n", gFailed);
    return 1;
}
