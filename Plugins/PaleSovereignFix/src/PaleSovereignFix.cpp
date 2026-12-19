// PaleSovereignFix: re-sockets the Pale Sovereign's Demand jewel after each area
// change, so its affinities work on weapon set II again (a game bug: they are
// lost on every map change until the jewel is taken out and put back).
//
// The sequence, run when a new area has loaded (the game pauses while the
// passive tree is open):
//   1. open the passive tree (the configured key) unless it is already open
//   2. right-click the jewel's socket: the jewel leaves the socket (onto the
//      cursor; a left click does not take a jewel out)
//   3. left-click the same spot: the jewel goes back in
//   4. close the passive tree again and put the mouse back where it was
// Each step waits until the game shows it happened. The socket's position
// comes from the game's passive-jewel inventory (PassiveJewels1), which gives
// each socketed jewel's rect on screen while the tree is open.
//
// Whether the fix is needed: on weapon set II, the affinities show up as player
// stats (is_tracking_*_mod_affinity and the stats they grant). If those are
// there, nothing is done. On weapon set I the state of set II cannot be seen,
// so the jewel is always re-socketed. The stat keys move when a patch adds
// stats, so the keys that appear after a re-socket are remembered and used
// from then on.
#ifndef PLUGIN_EXPORTS
#define PLUGIN_EXPORTS
#endif
#include "../../../POEFixer/plugin_sdk/PluginSDK.h"
#include "lang_en.generated.h"
#include "../../../POEFixer/imgui/imgui.h"
#include "../../../POEFixer/imgui/IconsFontAwesome6.h"
#include "../../../POEFixer/plugin_sdk/PluginUi.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")

using namespace PluginSDK;

namespace {

double NowMs() { return static_cast<double>(GetTickCount64()); }

constexpr ULONG_PTR kMagic = 0x53465849;   // 'SFXI': marks our own injected input

// The affinity stats of the build the plugin was made for (Stats.dat row + 1).
// Replaced by what the plugin learns after its first successful re-socket.
// is_tracking_fire_mod_affinity .. is_tracking_curse_mod_affinity (build of 2026-12-18).
const int kDefaultAffinityStats[] = { 29314, 29315, 29316, 29317, 29318, 29319, 29320, 29321, 29322, 29323,
                                      29324, 29325, 29326, 29327, 29328, 29329, 29330, 29331, 29332 };

// A key binding: the virtual-key code in the low byte, the modifiers held with
// it above (so Ctrl+U is 0x155). Settings saved before modifiers were supported
// hold the bare key, which reads the same.
constexpr int kModCtrl = 0x100, kModShift = 0x200, kModAlt = 0x400, kModMask = 0x700;
int KeyVk(int combo) { return combo & 0xFF; }
std::string ComboName(int combo) {
    std::string s;
    if (combo & kModCtrl) s += "Ctrl+";
    if (combo & kModShift) s += "Shift+";
    if (combo & kModAlt) s += "Alt+";
    return s + PluginUi::KeyName(KeyVk(combo));
}
// The key and every modifier of the binding are held now (other modifiers may be too).
bool ComboHeld(int combo) {
    const int vk = KeyVk(combo);
    if (vk == 0 || (GetAsyncKeyState(vk) & 0x8000) == 0) return false;
    if ((combo & kModCtrl) && (GetAsyncKeyState(VK_CONTROL) & 0x8000) == 0) return false;
    if ((combo & kModShift) && (GetAsyncKeyState(VK_SHIFT) & 0x8000) == 0) return false;
    if ((combo & kModAlt) && (GetAsyncKeyState(VK_MENU) & 0x8000) == 0) return false;
    return true;
}
// PluginUi::HotkeyCapture with modifiers: click, then press a key, alone or
// with Ctrl, Shift and/or Alt held. A modifier alone is not a binding (it is
// waiting for its key). Mouse buttons only with allowMouse (the passive tree
// key is pressed as a keyboard key).
bool ComboCapture(const char* id, int* combo, const char* tip, bool allowClear, bool allowMouse) {
    using namespace PluginUi;
    namespace d = PluginUi::detail;
    if (!combo) return false;
    bool changed = false;
    ImGui::PushID(id);
    const ImGuiID self = ImGui::GetID("##capture");
    ImGuiID& capturing = d::CapturingId();
    const bool waiting = capturing == self;
    const std::string name = ComboName(*combo);
    char label[d::kLabelBytes];
    d::JoinLabel(label, sizeof(label),
                 { d::Sv(waiting ? I18n::KitText("plugin_kit_press_key", "Press a key... (Esc cancels)") : name.c_str()) },
                 "capture");
    const float w = (std::max)(ImGui::GetFontSize() * 7.0f, ButtonWidth(label));
    const bool clicked = waiting ? ImGui::Button(label, ImVec2(w, 0.0f)) : SubtleButton(label, ImVec2(w, 0.0f));
    const bool hovered = ImGui::IsItemHovered();
    Tip(tip);
    if (clicked && !waiting) {
        capturing = self;
    } else if (waiting) {
        int vk = -1;
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            capturing = 0;
        } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !hovered) {
            capturing = 0;
        } else {
            if (allowMouse) {
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) vk = 0x02;
                else if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) vk = 0x04;
                else if (ImGui::IsMouseClicked(3)) vk = 0x05;
                else if (ImGui::IsMouseClicked(4)) vk = 0x06;
            }
            int count = 0;
            const d::KeyRow* rows = d::KeyTable(count);
            for (int i = 0; i < count && vk < 0; ++i) {
                if (rows[i].vk == VK_CONTROL || rows[i].vk == VK_SHIFT || rows[i].vk == VK_MENU) continue;
                if (ImGui::IsKeyPressed(rows[i].key, false)) vk = rows[i].vk;
            }
        }
        if (vk >= 0) {
            const ImGuiIO& io = ImGui::GetIO();
            const int c = vk | (io.KeyCtrl ? kModCtrl : 0) | (io.KeyShift ? kModShift : 0) | (io.KeyAlt ? kModAlt : 0);
            capturing = 0;
            if (*combo != c) { *combo = c; changed = true; }
        }
    }
    if (allowClear) {
        ImGui::SameLine();
        ImGui::BeginDisabled(*combo == 0 && !waiting);
        char clearLabel[d::kLabelBytes];
        d::JoinLabel(clearLabel, sizeof(clearLabel), { d::Sv(I18n::KitText("plugin_kit_clear", "Clear")) }, "clear");
        if (SubtleButton(clearLabel)) {
            if (capturing == self) capturing = 0;
            if (*combo != 0) { *combo = 0; changed = true; }
        }
        ImGui::EndDisabled();
        Tip(I18n::KitText("plugin_kit_clear_tip", "Removes the binding."));
    }
    ImGui::PopID();
    return changed;
}
struct Settings {
    bool autoFix = true;
    bool inTownAndHideout = false;
    int treeKey = 'P';       // with modifiers (kModCtrl...)
    int fixKey = 0;          // runs the fix once when pressed in game; 0 = none
    std::set<int> learned;   // affinity stat keys seen after a re-socket

    void Save(const std::filesystem::path& dir) const {
        std::error_code ec;
        std::filesystem::create_directories(dir / "config", ec);
        std::ofstream f(dir / "config" / "settings.txt");
        if (!f.is_open()) return;
        f << "AutoFix=" << (autoFix ? 1 : 0) << "\n"
          << "InTownAndHideout=" << (inTownAndHideout ? 1 : 0) << "\n"
          << "TreeKey=" << treeKey << "\n"
          << "FixKey=" << fixKey << "\n"
          << "AffinityStats=";
        bool first = true;
        for (int k : learned) { f << (first ? "" : ",") << k; first = false; }
        f << "\n";
    }
    void Load(const std::filesystem::path& dir) {
        std::ifstream f(dir / "config" / "settings.txt");
        std::string line;
        auto toInt = [](const std::string& v, int lo, int hi, int def) {
            try { return std::clamp(std::stoi(v), lo, hi); } catch (...) { return def; }
        };
        while (std::getline(f, line)) {
            const auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
            if (k == "AutoFix") autoFix = v == "1";
            else if (k == "InTownAndHideout") inTownAndHideout = v == "1";
            else if (k == "TreeKey") treeKey = toInt(v, 0, kModMask | 0xFE, 'P');
            else if (k == "FixKey") fixKey = toInt(v, 0, kModMask | 0xFE, 0);
            else if (k == "AffinityStats") {
                learned.clear();
                std::stringstream ss(v);
                std::string part;
                while (std::getline(ss, part, ',')) {
                    const int n = toInt(part, 0, 1000000, 0);
                    if (n > 0) learned.insert(n);
                }
            }
        }
    }
};

// Sends key and mouse input on its own thread (never on the render thread, so a
// slow input hook elsewhere cannot stall the game's overlay).
class Injector {
public:
    // Click: left button; RightClick: right button.
    // Drag: left button down at pt, the mouse moved by pt2 (a distance, sent as
    // relative movement like a real mouse), released. Pans the passive tree.
    // Wheel: pt2.x wheel notches of delta vk (+120 / -120) at pt.
    struct Step { enum Kind { Key, Click, RightClick, MoveTo, Drag, Wheel } kind; int vk = 0; POINT pt{}; POINT pt2{}; };
    Injector() { m_thread = std::thread([this] { Run(); }); }
    ~Injector() {
        { std::lock_guard<std::mutex> l(m_m); m_quit = true; }
        m_cv.notify_all();
        if (m_thread.joinable()) m_thread.join();
    }
    void Push(Step s) {
        { std::lock_guard<std::mutex> l(m_m); m_q.push_back(s); }
        m_cv.notify_one();
    }
    bool Idle() {
        std::lock_guard<std::mutex> l(m_m);
        return m_q.empty() && !m_busy;
    }
    struct DragInfo { POINT start{}, endWanted{}, endReal{}; int moves = 0; };
    DragInfo LastDrag() {
        std::lock_guard<std::mutex> l(m_m);
        return m_lastDrag;
    }
private:
    void Run() {
        timeBeginPeriod(1);   // Sleep(2) is 2 ms, not the default 15.6 ms tick
        for (;;) {
            Step s;
            {
                std::unique_lock<std::mutex> l(m_m);
                m_cv.wait(l, [this] { return m_quit || !m_q.empty(); });
                if (m_quit) { timeEndPeriod(1); return; }
                s = m_q.front();
                m_q.pop_front();
                m_busy = true;
            }
            if (s.kind == Step::Key) {
                // s.vk is a binding: the modifiers go down first and up last.
                // A modifier the player already holds is left alone.
                const int vk = KeyVk(s.vk);
                const int mods[3] = { (s.vk & kModCtrl) ? VK_CONTROL : 0, (s.vk & kModShift) ? VK_SHIFT : 0,
                                      (s.vk & kModAlt) ? VK_MENU : 0 };
                bool pressed[3] = {};
                for (int i = 0; i < 3; ++i) {
                    if (!mods[i] || (GetAsyncKeyState(mods[i]) & 0x8000)) continue;
                    SendKey(mods[i], false);
                    pressed[i] = true;
                    Sleep(10);
                }
                SendKey(vk, false);
                Sleep(30);
                SendKey(vk, true);
                for (int i = 2; i >= 0; --i) {
                    if (!pressed[i]) continue;
                    Sleep(10);
                    SendKey(mods[i], true);
                }
            } else if (s.kind == Step::MoveTo) {
                MoveMouse(s.pt);
            } else if (s.kind == Step::Wheel) {
                MoveMouse(s.pt);
                Sleep(5);
                for (int n = 0; n < s.pt2.x; ++n) {
                    INPUT w{};
                    w.type = INPUT_MOUSE;
                    w.mi.dwFlags = MOUSEEVENTF_WHEEL;
                    w.mi.mouseData = static_cast<DWORD>(s.vk);
                    w.mi.dwExtraInfo = kMagic;
                    SendInput(1, &w, sizeof(INPUT));
                    Sleep(2);
                }
            } else if (s.kind == Step::Drag) {
                MoveMouse(s.pt);
                Sleep(10);
                INPUT b{};
                b.type = INPUT_MOUSE;
                b.mi.dwExtraInfo = kMagic;
                b.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
                SendInput(1, &b, sizeof(INPUT));
                Sleep(10);
                // Relative moves (the game follows mouse motion; absolute jumps
                // moved the cursor but not the tree), steered by where the cursor
                // really is: Windows speeds fast movement up, and a cursor that
                // overshoots to the screen edge makes the tree scroll by itself.
                // Each move is at most 120 px, and the cursor never goes near an
                // edge of the monitor.
                const POINT end{ s.pt.x + s.pt2.x, s.pt.y + s.pt2.y };
                MONITORINFO mi{ sizeof(mi) };
                GetMonitorInfoW(MonitorFromPoint(s.pt, MONITOR_DEFAULTTONEAREST), &mi);
                const RECT& mr = mi.rcMonitor;
                const LONG mx = (mr.right - mr.left) / 25, my = (mr.bottom - mr.top) / 25;
                int moves = 0;
                for (int i = 0; i < 600; ++i) {
                    POINT cur{};
                    GetCursorPos(&cur);
                    LONG rx = end.x - cur.x, ry = end.y - cur.y;
                    if (std::abs(rx) <= 3 && std::abs(ry) <= 3) break;
                    const LONG big = (std::max)(std::abs(rx), std::abs(ry));
                    if (big > 120) { rx = rx * 120 / big; ry = ry * 120 / big; }
                    if (cur.x + rx < mr.left + mx || cur.x + rx > mr.right - mx || cur.y + ry < mr.top + my ||
                        cur.y + ry > mr.bottom - my)
                        break;   // the next move would get near an edge: stop the drag here
                    INPUT m{};
                    m.type = INPUT_MOUSE;
                    m.mi.dx = rx;
                    m.mi.dy = ry;
                    m.mi.dwFlags = MOUSEEVENTF_MOVE;
                    m.mi.dwExtraInfo = kMagic;
                    SendInput(1, &m, sizeof(INPUT));
                    Sleep(1);
                    ++moves;
                }
                {
                    std::lock_guard<std::mutex> l(m_m);
                    GetCursorPos(&m_lastDrag.endReal);
                    m_lastDrag.start = s.pt;
                    m_lastDrag.endWanted = end;
                    m_lastDrag.moves = moves;
                }
                Sleep(40);
                b.mi.dwFlags = MOUSEEVENTF_LEFTUP;
                SendInput(1, &b, sizeof(INPUT));
                Sleep(10);
            } else {
                // Move there as real mouse input and hover a moment, so the
                // game sees the cursor over the socket before the click.
                MoveMouse(s.pt);
                Sleep(10);
                MoveMouse({ s.pt.x + 1, s.pt.y });
                Sleep(8);
                MoveMouse(s.pt);
                Sleep(15);
                INPUT in[2] = {};
                in[0].type = in[1].type = INPUT_MOUSE;
                const bool right = s.kind == Step::RightClick;
                in[0].mi.dwFlags = right ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN;
                in[1].mi.dwFlags = right ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_LEFTUP;
                in[0].mi.dwExtraInfo = in[1].mi.dwExtraInfo = kMagic;
                SendInput(1, &in[0], sizeof(INPUT));
                Sleep(15);
                SendInput(1, &in[1], sizeof(INPUT));
            }
            Sleep(10);
            std::lock_guard<std::mutex> l(m_m);
            m_busy = false;
        }
    }
    static void SendKey(int vk, bool up) {
        INPUT in{};
        in.type = INPUT_KEYBOARD;
        in.ki.wVk = static_cast<WORD>(vk);
        in.ki.wScan = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
        in.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
        in.ki.dwExtraInfo = kMagic;
        SendInput(1, &in, sizeof(INPUT));
    }
    static void MoveMouse(POINT pt) {
        const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
        const int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN), vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        INPUT in{};
        in.type = INPUT_MOUSE;
        in.mi.dx = static_cast<LONG>(((pt.x - vx) * 65535.0) / (vw > 1 ? vw - 1 : 1));
        in.mi.dy = static_cast<LONG>(((pt.y - vy) * 65535.0) / (vh > 1 ? vh - 1 : 1));
        in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
        in.mi.dwExtraInfo = kMagic;
        SendInput(1, &in, sizeof(INPUT));
        SetCursorPos(pt.x, pt.y);
    }
    std::thread m_thread;
    std::mutex m_m;
    std::condition_variable m_cv;
    std::deque<Step> m_q;
    bool m_quit = false, m_busy = false;
    DragInfo m_lastDrag;
};

// Blocks the player's own mouse (moves, buttons, wheel) while a fix runs, so
// moving the mouse cannot drag the passive tree somewhere else or move a
// click. Only physical input is swallowed; the plugin's own (marked kMagic)
// passes. The block has a deadline checked inside the hook itself: if the
// plugin stops renewing it (it hangs, crashes or is disabled), the mouse
// works again by then, no cleanup needed. The keyboard is never blocked, so
// Esc always cancels.
//
// The hook runs on its own thread that does nothing else (a low-level hook
// must never wait: Windows waits for it on every mouse event of the system).
class MouseGuard {
public:
    static constexpr double kMaxBlockMs = 4000.0;   // the longest a fix can block the mouse (a fix takes about 1 s)

    MouseGuard() {
        s_self = this;
        m_thread = std::thread([this] { Run(); });
    }
    ~MouseGuard() {
        m_until = 0.0;
        const DWORD tid = m_tid.load();
        if (tid) PostThreadMessageW(tid, WM_QUIT, 0, 0);
        if (m_thread.joinable()) m_thread.join();
        s_self = nullptr;
    }
    // Block until now + ms (at most kMaxBlockMs). 0 lets the mouse go now.
    void BlockFor(double ms) { m_until = ms > 0.0 ? NowMs() + (std::min)(ms, kMaxBlockMs) : 0.0; }
    void Release() { m_until = 0.0; }
    int TakeSwallowed() { return m_swallowed.exchange(0); }

private:
    static LRESULT CALLBACK Proc(int code, WPARAM wp, LPARAM lp) {
        MouseGuard* self = s_self;
        if (code == HC_ACTION && self && NowMs() < self->m_until.load()) {
            const auto* m = reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
            if (m->dwExtraInfo != kMagic) {   // the player's mouse: ignored for now
                ++self->m_swallowed;
                return 1;
            }
        }
        return CallNextHookEx(nullptr, code, wp, lp);
    }
    void Run() {
        MSG msg;
        PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
        HMODULE mod = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&Proc), &mod);
        HHOOK hook = SetWindowsHookExW(WH_MOUSE_LL, Proc, mod, 0);
        m_tid = GetCurrentThreadId();
        while (hook && GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (hook) UnhookWindowsHookEx(hook);
        m_tid = 0;
    }
    static inline MouseGuard* s_self = nullptr;
    std::thread m_thread;
    std::atomic<DWORD> m_tid{ 0 };
    std::atomic<double> m_until{ 0.0 };
    std::atomic<int> m_swallowed{ 0 };
};

}  // namespace

class PaleSovereignFixPlugin : public Plugin {
public:
    const char* GetName() const override { return "PaleSovereignFix"; }

    void OnEnable(bool) override {
        BindImGui();
        if (!HostCompatible()) return;
        m_settings.Load(DirectoryPath());
    }
    void OnDisable() override {
        if (HostCompatible()) m_settings.Save(DirectoryPath());
    }
    void SaveSettings() override {
        if (HostCompatible()) m_settings.Save(DirectoryPath());
    }

    void DrawUI() override {
        if (!HostCompatible()) return;
        BindImGui();
        Tick();
    }

    void DrawSettings() override {
        BindImGui();
        if (!HostCompatible()) return;
        using namespace PluginUi;
        bool changed = false;
        BeginCard("##main");
        Heading(ICON_FA_GEM, I18n::Tr("card_main"), I18n::Tr("card_main_help"));
        const auto pal = Colors();
        if (m_phase != Phase::Idle) StatusPill(I18n::Tr("status_running"), ImGui::GetColorU32(pal.Warning));
        else if (!m_settings.autoFix) StatusPill(I18n::Tr("status_off"), ImGui::GetColorU32(pal.TextDisabled));
        else StatusPill(I18n::Tr("status_ready"), ImGui::GetColorU32(pal.Success));
        if (!m_lastKey.empty()) Hint(I18n::Tr(m_lastKey.c_str()));
        changed |= Check(I18n::Tr("settings_auto"), "autoFix", &m_settings.autoFix, I18n::Tr("settings_auto_tip"));
        changed |= Check(I18n::Tr("settings_town"), "inTown", &m_settings.inTownAndHideout, I18n::Tr("settings_town_tip"));
        const LabelColumn col({ I18n::Tr("settings_tree_key"), I18n::Tr("settings_fix_key") });
        col.Row(I18n::Tr("settings_tree_key"));
        changed |= ComboCapture("##treeKey", &m_settings.treeKey, I18n::Tr("settings_tree_key_tip"), false, false);
        col.Row(I18n::Tr("settings_fix_key"));
        changed |= ComboCapture("##fixKey", &m_settings.fixKey, I18n::Tr("settings_fix_key_tip"), true, true);
        EndCard();
        if (changed) m_settings.Save(DirectoryPath());
    }

private:
    enum class Phase { Idle, Opening, Zooming, Panning, Picking, Placing, Closing, Verify };

    void BindImGui() const {
        if (ctx() && ctx()->ImGuiContext) ImGui::SetCurrentContext(static_cast<ImGuiContext*>(ctx()->ImGuiContext));
    }

    // The jewel: an item in PassiveJewels1 with a Conqueror's Demand mod
    // (language independent), or named Pale Sovereign's Demand.
    // known: a fresh scan was read; stamp: that scan (a new value = a newer scan).
    // havePos/client: the socket centre in client pixels, also outside the
    // view (the game reports it while the tree is open). onScreen: far enough
    // inside the window to click; center is then in screen pixels.
    struct Jewel {
        bool known = false, found = false, havePos = false, onScreen = false;
        float size = 0.0f;   // the socket's width on screen: smaller when zoomed out
        uintptr_t address = 0;
        POINT center{}, client{};
        uint64_t stamp = 0;
    };
    // The host refreshes an inventory when asked (Scan), asynchronously; a
    // snapshot says which scan it comes from. Old data made a click look like it
    // did nothing, so every reading asks for the next scan.
    Jewel FindJewel() {
        Jewel j;
        if (m_jewelInv < 0) {
            for (const auto& i : ctx()->Inventory.GetAll()) {
                const char* n = ctx()->Inventory.GetName(i.InventoryId);
                if (n && std::string(n) == "PassiveJewels1") { m_jewelInv = i.InventoryId; break; }
            }
            if (m_jewelInv < 0) return j;
        }
        ctx()->Inventory.Scan(m_jewelInv);
        const auto snap = ctx()->Inventory.ReadSnapshot(m_jewelInv);
        if (!snap.Supported || !snap.Ready) return j;
        j.known = true;
        j.stamp = snap.ScanStamp;
        const auto& inv = snap.Value;
        for (const auto& it : inv.Items) {
            if (!IsSovereign(it)) continue;
            j.found = true;
            j.address = it.Address;
            const HWND gw = ctx()->Game.GetGameWindow();
            RECT cr{};
            if (it.ScreenValid && gw && GetClientRect(gw, &cr) && cr.right > 0 && cr.bottom > 0) {
                POINT c{ static_cast<LONG>(it.ScreenX + it.ScreenW / 2), static_cast<LONG>(it.ScreenY + it.ScreenH / 2) };
                j.havePos = true;
                j.client = c;
                j.size = it.ScreenW;
                // Not under the window edges, the tree's top bar or its bottom buttons.
                if (c.x > cr.right * 0.04 && c.x < cr.right * 0.96 && c.y > cr.bottom * 0.10 && c.y < cr.bottom * 0.88) {
                    ClientToScreen(gw, &c);
                    j.onScreen = true;
                    j.center = c;
                }
            }
            break;
        }
        return j;
    }
    // The item held on the cursor is in the Cursor1 inventory. 1: the jewel is
    // on the cursor, 0: it is not, -1: no fresh reading (yet).
    int JewelOnCursor() {
        if (m_cursorInv < 0) {
            for (const auto& i : ctx()->Inventory.GetAll()) {
                const char* n = ctx()->Inventory.GetName(i.InventoryId);
                if (n && std::string(n) == "Cursor1") { m_cursorInv = i.InventoryId; break; }
            }
            if (m_cursorInv < 0) return -1;
        }
        ctx()->Inventory.Scan(m_cursorInv);
        const auto snap = ctx()->Inventory.ReadSnapshot(m_cursorInv);
        if (!snap.Supported || !snap.Ready) return -1;
        for (const auto& it : snap.Value.Items)
            if (IsSovereign(it)) return 1;
        return 0;
    }
    bool IsSovereign(const InventoryItem& it) {
        if (it.Path.find("JewelDiamond") == std::string::npos) return false;
        if (it.UniqueName.find("Pale Sovereign") != std::string::npos) return true;
        const auto mods = ctx()->Inventory.ReadItemMods(it.Address);
        for (const auto* list : { &mods.ExplicitMods, &mods.ImplicitMods })
            for (const auto& m : *list)
                if (m.StatKey.find("conquerors_demand") != std::string::npos ||
                    m.Name.find("conquerors_demand") != std::string::npos)
                    return true;
        return false;
    }

    std::set<int> PlayerStats(const Snapshot& snap) {
        std::set<int> out;
        if (!snap.Player.Components.Stats) return out;
        for (const auto& e : ctx()->Components.EnumerateStats(snap.Player.Components.Stats)) out.insert(e.Key);
        return out;
    }
    // The learned set holds everything the affinities grant, and some of it
    // (resistances, damage, freeze duration) can also come from gear, buffs or
    // map modifiers. So the affinities count as working only when most of the
    // learned stats are there, not just any one of them.
    bool AffinitiesActive(const std::set<int>& stats) const {
        if (!m_settings.learned.empty()) {
            size_t have = 0;
            for (int k : m_settings.learned) if (stats.count(k)) ++have;
            return have * 10 >= m_settings.learned.size() * 6;
        }
        for (int k : kDefaultAffinityStats) if (stats.count(k)) return true;
        return false;
    }
    int WeaponSet(const Snapshot& snap) {
        return snap.Player.Components.Stats ? ctx()->Components.ReadStats(snap.Player.Components.Stats).CurrentWeaponIndex : -1;
    }

    bool SafeToAct() {
        return ctx()->Game.IsInGame() && ctx()->Game.IsForeground() && !ctx()->Game.IsMenuVisible() &&
               !ctx()->Game.IsHostAutomationActive() && !PluginUi::IsCapturingHotkey();
    }

    void Finish(const char* key) {
        m_slowRetry = false;
        m_guard.Release();
        DbgText("fix ended, your mouse blocked " + std::to_string(m_guard.TakeSwallowed()) + " times");
        m_lastKey = key;
        if (m_restoreMouse) m_inj.Push({ Injector::Step::MoveTo, 0, m_mouse });
        m_restoreMouse = false;
        m_phase = Phase::Idle;
    }


    void Tick() {
        const double now = NowMs();
        const uint64_t area = ctx()->Game.GetAreaChangeCounter();
        if (area != m_area) {
            m_area = area;
            m_areaAt = now;
            m_handledArea = false;
            m_jewelInv = -1;
            m_cursorInv = -1;
            m_waitScreen = false;
            m_autoTries = 0;
            m_slowRetry = false;
            m_fixRetried = false;
            if (m_manualAt > 0.0 && m_phase == Phase::Idle) m_manualAt = 0.0;
            if (m_phase != Phase::Idle) Finish("result_area_changed");
        }

        // Esc cancels a running fix.
        const bool esc = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        if (m_phase != Phase::Idle && esc && !m_escWasDown) {
            if (m_phase == Phase::Picking || m_phase == Phase::Placing) {   // the jewel may be on the cursor
                m_guard.Release();
                m_lastKey = "result_cancelled_cursor";
                m_phase = Phase::Idle;
            } else {
                Finish("result_cancelled");
            }
        }
        m_escWasDown = esc;

        if (ctx()->Game.IsInGame() && ctx()->Game.GetSnapshot(EntityType::Player).IsSkillTreeVisible) m_treeOpenSeenAt = now;
        // The fix key: a press in game runs the fix once (works also where the
        // automatic fix leaves the area alone, and skips the "already works" check).
        {
            const int fk = m_settings.fixKey;
            const bool down = fk > 0 && fk != m_settings.treeKey && ctx()->Game.IsForeground() &&
                              !PluginUi::IsCapturingHotkey() && ComboHeld(fk);
            if (down && !m_fixWasDown && m_phase == Phase::Idle) m_manualAt = now;
            m_fixWasDown = down;
        }
        if (m_phase == Phase::Idle) {
            m_guard.Release();   // never blocked while no fix runs
            const bool manual = m_manualAt > 0.0 && now >= m_manualAt && (!m_slowRetry || now - m_treeOpenSeenAt > 300.0);
            bool autoDue = m_settings.autoFix && !m_handledArea && now - m_areaAt > 1000.0;
            if (autoDue && m_waitScreen) {
                // The tree did not open (a screen like the battle preparation covers
                // the game): wait until the game's visible panels change, then for
                // them to stay the same for 1 s.
                const std::string sig = UiSignature();
                if (sig != m_uiSeen) { m_uiSeen = sig; m_uiSeenAt = now; }
                if (sig == m_uiFailed || now - m_uiSeenAt < 1000.0) autoDue = false;
                else { m_waitScreen = false; DbgText("the screen changed: automatic fix again"); }
            }
            if (!manual && !autoDue) return;
            // A held Ctrl, Shift or Alt (the fix key's own, say) would change the
            // plugin's clicks and key press: start once they are let go.
            if ((GetAsyncKeyState(VK_CONTROL) | GetAsyncKeyState(VK_SHIFT) | GetAsyncKeyState(VK_MENU)) & 0x8000) return;
            if (!SafeToAct()) {
                if (manual) { m_manualAt = 0.0; m_lastKey = "result_not_safe"; }
                return;   // automatic: try again next frame
            }
            const auto snap = ctx()->Game.GetSnapshot(EntityType::Player);
            if (!snap.Player.Components.Stats) return;
            if (autoDue && !manual && (snap.IsTown || snap.IsHideout) && !m_settings.inTownAndHideout) {
                m_handledArea = true;
                m_lastKey = "result_skipped_town";
                return;
            }
            const Jewel j = FindJewel();
            if (!j.known) return;   // the scan asked for is not in yet: try again next frame
            if (autoDue && !manual) m_handledArea = true;
            m_fixAuto = autoDue && !manual;
            m_manualAt = 0.0;
            if (!j.found) { DbgText("start check: no jewel found"); m_lastKey = "result_no_jewel"; return; }
            const auto stats = PlayerStats(snap);
            if (!manual && WeaponSet(snap) == 1 && AffinitiesActive(stats)) { DbgText("start check: affinities already work"); m_lastKey = "result_not_needed"; return; }
            m_before = stats;
            GetCursorPos(&m_mouse);
            m_restoreMouse = true;
            m_treeWasOpen = snap.IsSkillTreeVisible && !m_slowRetry;   // a retry follows our own close: never trust a stale "open"
            DbgText(m_treeWasOpen ? "start: tree already open" : "start: tree closed, opening it");
            m_openStamp = FindJewel().stamp;
            if (!m_treeWasOpen) m_inj.Push({ Injector::Step::Key, m_settings.treeKey, {} });
            m_phase = Phase::Opening;
            m_stepAt = now;
            m_fixStartMs = now;
            m_readyAt = 0.0;
            m_retried = false;
            m_sockEl = 0;
            if (!m_slowRetry) m_fixRetried = false;
            m_guard.BlockFor(MouseGuard::kMaxBlockMs);
            return;
        }

        // The player's mouse is blocked from the start of a fix until the jewel
        // is back in its socket (or the fix ends some other way). The hook ends
        // the block by itself MouseGuard::kMaxBlockMs after the start, whatever
        // the plugin does.
        if (now - m_fixStartMs > MouseGuard::kMaxBlockMs) {   // safety net: a fix never takes this long
            Finish("result_tree_failed");
            m_guard.Release();
            return;
        }
        if (!m_inj.Idle()) return;
        const auto snap = ctx()->Game.GetSnapshot(EntityType::Player);
        const double t = now - m_stepAt;
        switch (m_phase) {
        case Phase::Opening: {
            const Jewel j = FindJewel();
            const bool afterKey = j.known && j.stamp != m_openStamp;
            if (!(snap.IsSkillTreeVisible && afterKey && j.found && j.onScreen)) m_readyAt = 0.0;
            else if (m_readyAt == 0.0) m_readyAt = now;
            if (m_readyAt != 0.0 && now - m_readyAt > 60.0) {
                m_jewelAddr = j.address;
                StartClicks(j);
            } else if (snap.IsSkillTreeVisible && afterKey && j.found && j.havePos && !j.onScreen && t > 200.0) {
                m_drags = 0;
                m_stuckDrags = 0;
                m_zoomBursts = 0;
                m_zoomFlipped = false;
                m_zoomSize = j.size;
                m_wheel = -120;   // wheel down zooms out; flipped if it zooms in
                m_jewelAddr = j.address;   // the item in the socket while the tree is open
                m_sockEl = FindSocketElement(j);
                ZoomBurst(j);
            } else if (!snap.IsSkillTreeVisible && t > 1200.0) {
                // The tree never opened: nothing to close (another key press could
                // open it late).
                DbgText("the tree did not open");
                if (m_fixAuto && ++m_autoTries < 3) {
                    Finish("result_tree_wait");
                    m_handledArea = false;
                    m_waitScreen = true;
                    m_uiFailed = m_uiSeen = UiSignature();
                    m_uiSeenAt = now;
                } else {
                    Finish("result_tree_failed");
                }
            } else if (t > 2000.0) {
                CloseAndFinish("result_tree_failed");
            }
            break;
        }
        case Phase::Zooming: {
            const Jewel j = Live();
            if (!(j.known && j.stamp != m_panStamp)) {
                if (t > 2000.0) { m_drags = 0; StartPanOrFail(j); }
                break;
            }
            if (!j.found || !j.havePos) { CloseAndFinish("result_off_screen"); break; }
            // The zoom animates: decide once two scans in a row agree on the size.
            const bool settled = m_haveSettle && std::abs(j.size - m_settleSize) < 0.5f;
            m_settleSize = j.size;
            m_haveSettle = true;
            m_panStamp = j.stamp;
            if (!settled && t < 1500.0) break;
            DbgText("after zoom: socket at " + std::to_string(j.client.x) + "," + std::to_string(j.client.y) + " size " +
                    std::to_string(static_cast<int>(j.size)) + " (was " + std::to_string(static_cast<int>(m_zoomSize)) + ")");
            if (j.onScreen) { StartClicks(j); break; }
            if (j.size > m_zoomSize + 0.5f && !m_zoomFlipped) {   // that zoomed in: the other way
                ++m_zoomBursts;
                m_zoomFlipped = true;
                m_wheel = -m_wheel;
                m_zoomSize = j.size;
                ZoomBurst(j);
                break;
            }
            // 25 notches reach the widest zoom: drag the rest of the way at once.
            StartPan(j);
            break;
        }
        case Phase::Panning: {
            const Jewel j = Live();
            // No waiting for the tree to settle: the socket moved exactly as far as
            // the cursor did (the log shows the drag lands within a pixel or two),
            // so its new place is known as soon as the drag is done.
            (void)j;
            Jewel moved = m_dragJewel;
            {
                const auto d = m_inj.LastDrag();
                moved.client = { m_panFrom.x + (d.endReal.x - d.start.x), m_panFrom.y + (d.endReal.y - d.start.y) };
                SetOnScreen(moved);
                DbgText("after drag: socket at " + std::to_string(moved.client.x) + "," + std::to_string(moved.client.y) + " (" +
                        std::to_string(static_cast<int>(t)) + " ms). Cursor " + std::to_string(d.start.x) + "," +
                        std::to_string(d.start.y) + " -> " + std::to_string(d.endReal.x) + "," + std::to_string(d.endReal.y) +
                        " (wanted " + std::to_string(d.endWanted.x) + "," + std::to_string(d.endWanted.y) + ", " +
                        std::to_string(d.moves) + " moves). Your mouse blocked " + std::to_string(m_guard.TakeSwallowed()) + " times");
            }
            if (moved.onScreen) { StartClicks(moved); break; }   // right-click now
            if (m_drags >= 8) { CloseAndFinish("result_off_screen"); break; }
            StartPan(moved);
            break;
        }
        // Right-click, then the left-click m_gapMs later without waiting for the
        // jewel to show up on the cursor. Then: the jewel back in its socket =
        // done (close the tree, see Placing for when that is trusted); on the
        // cursor = left-click again. Whether the right-click took it out at all
        // is checked by the affinities after the tree closes (Verify), which
        // retries the fix once if needed.
        case Phase::Picking: {
            {   // the jewel may already be out: note it (Placing needs to know)
                const Jewel j = FindJewel();
                if (j.known && j.stamp != m_clickStamp && (!j.found || JewelOnCursor() == 1)) m_seenOut = true;
            }
            if (t < m_gapMs) break;
            m_clickStamp = FindJewel().stamp;
            m_inj.Push({ Injector::Step::Click, 0, m_socket });
            m_phase = Phase::Placing;
            m_stepAt = now;
            m_leftAt = now;
            m_leftClicks = 1;
            DbgText(std::string("left-click (put back)") + (m_seenOut ? ", jewel already seen out" : ""));
            break;
        }
        // The game takes the jewel out when it handles the right-click, which
        // often comes after the first left-click, sometimes a few hundred ms
        // after the right-click. Until then the jewel still reads as socketed,
        // and closing the tree then leaves it on the cursor. So "in the socket"
        // counts as back only once the jewel was seen out of it since the
        // right-click, or when the right-click is long past (out and back in
        // between two readings, or it never took: Verify sees that).
        case Phase::Placing: {
            const Jewel j = FindJewel();
            const int cursor = JewelOnCursor();
            const bool fresh = j.known && j.stamp != m_clickStamp && t > 40.0;
            const bool out = fresh && (!j.found || cursor == 1);
            if (out && !m_seenOut) { m_seenOut = true; DbgText("jewel seen out of the socket"); }
            if (fresh && j.found && cursor != 1 && (m_seenOut || now - m_rightAt > kLatePickMs)) {
                Dbg(m_seenOut ? "jewel back" : "jewel in socket, never seen out", j);
                m_guard.Release();   // re-socketed: your mouse is yours again
                CloseAndFinish(nullptr);
            } else if (out && now - m_leftAt > 150.0 && m_leftClicks < 4) {
                // On the cursor: left-click again.
                m_clickStamp = j.stamp;
                ++m_leftClicks;
                m_leftAt = now;
                Dbg(cursor == 1 ? "on the cursor (cursor inventory), left-click again" : "on the cursor, left-click again", j);
                m_inj.Push({ Injector::Step::Click, 0, m_socket });
            } else if (t > 2000.0) {
                Dbg("place failed", j);
                // Leave the tree open: the jewel is probably on the cursor.
                m_guard.Release();
                m_lastKey = "result_place_failed";
                m_restoreMouse = false;
                m_phase = Phase::Idle;
            }
            break;
        }
        case Phase::Closing:
            if (!snap.IsSkillTreeVisible || m_treeWasOpen || t > 1000.0) {
                DbgText(m_treeWasOpen ? std::string("tree left open (it was open before the fix)")
                        : !snap.IsSkillTreeVisible ? "tree closed after " + std::to_string(m_closePresses + 1) + " key press(es)"
                                                   : std::string("tree did NOT close"));
                if (m_closeKey) { Finish(m_closeKey); break; }
                m_phase = Phase::Verify;
                m_stepAt = now;
                m_socketChecked = false;
                if (m_restoreMouse) m_inj.Push({ Injector::Step::MoveTo, 0, m_mouse });
                m_restoreMouse = false;
            }
            break;
        case Phase::Verify: {
            if (t < 300.0) break;
            if (!m_socketChecked) {   // the jewel must be in its socket, not on the cursor
                const Jewel j = FindJewel();
                const int cursor = JewelOnCursor();
                if ((!j.known || cursor < 0) && t < 1000.0) break;
                m_socketChecked = true;
                if ((j.known && !j.found) || cursor == 1) {
                    Dbg(cursor == 1 ? "after close: jewel on the cursor" : "after close: jewel NOT in its socket", j);
                    m_guard.Release();
                    m_slowRetry = false;
                    m_lastKey = "result_place_failed";
                    m_phase = Phase::Idle;
                    break;
                }
            }
            const auto stats = PlayerStats(snap);
            // The stats follow the re-socket with a delay: wait for them up to 0.8 s.
            if (WeaponSet(snap) == 1 && !AffinitiesActive(stats) && t < 800.0) break;
            // Learn the affinity stats: what appeared after the re-socket.
            std::set<int> added;
            for (int k : stats) if (!m_before.count(k)) added.insert(k);
            if (WeaponSet(snap) == 1 && !added.empty() && !AffinitiesActiveIn(m_before)) {
                m_settings.learned = added;
                m_settings.Save(DirectoryPath());
            }
            if (WeaponSet(snap) == 1 && !AffinitiesActive(stats) && !m_fixRetried && SafeToAct()) {
                // The quick clicks did not take: once more, with more time between them.
                m_fixRetried = true;
                DbgText("affinities still missing after the fix: once more, slower");
                m_manualAt = now;
                m_slowRetry = true;
                m_phase = Phase::Idle;
                break;
            }
            m_guard.Release();
            m_slowRetry = false;
            // On weapon set II the result can be seen: say so when even the retry
            // did not bring the affinities back.
            m_lastKey = WeaponSet(snap) == 1 && !AffinitiesActive(stats) ? "result_still_missing" : "result_done";
            m_phase = Phase::Idle;
            break;
        }
        default:
            m_phase = Phase::Idle;
        }
    }

    bool AffinitiesActiveIn(const std::set<int>& stats) const { return AffinitiesActive(stats); }

    // One drag of the passive tree towards bringing the socket to the middle of
    // the window. The drag starts on empty space: a left click on a passive
    // allocates it, a drag from empty space only moves the view.
    void StartPan(const Jewel& j) {
        const HWND gw = ctx()->Game.GetGameWindow();
        RECT cr{};
        if (!gw || !GetClientRect(gw, &cr)) { CloseAndFinish("result_off_screen"); return; }
        const LONG W = cr.right, H = cr.bottom;
        LONG dx = W / 2 - j.client.x, dy = H / 2 - j.client.y;
        dx = std::clamp(dx, -W * 3 / 4, W * 3 / 4);
        dy = std::clamp(dy, -H * 3 / 5, H * 3 / 5);
        POINT start{};
        bool ok = false;
        for (int k = 0; k < 3 && !ok; ++k) {   // no spot for the full distance: half, then a quarter
            ok = FindEmptySpot(W, H, dx, dy, &start);
            if (!ok) { dx /= 2; dy /= 2; }
        }
        if (!ok) { CloseAndFinish("result_pan_failed"); return; }
        POINT a = start;
        DbgText("drag " + std::to_string(m_drags + 1) + " from " + std::to_string(a.x) + "," + std::to_string(a.y) + " by " +
                std::to_string(dx) + "," + std::to_string(dy) + " (socket at " + std::to_string(j.client.x) + "," +
                std::to_string(j.client.y) + ")");
        ClientToScreen(gw, &a);
        m_inj.Push({ Injector::Step::Drag, 0, a, POINT{ dx, dy } });
        ++m_drags;
        m_haveSettle = false;
        m_dragJewel = j;
        m_panFrom = j.client;
        m_panStamp = j.stamp;
        m_phase = Phase::Panning;
        m_stepAt = NowMs();
    }

    // A point with nothing clickable of the tree within 30 px, such that the
    // drag start and end both stay well inside the window. The tree is the
    // full-screen element whose child holds the many passive groups; the
    // passives themselves sit a few levels below, so every element down to 5
    // levels under it is checked, and every small one (a passive, a socket, a
    // button) is kept clear of. Elements as big as the window are layers.
    bool FindEmptySpot(LONG W, LONG H, LONG dx, LONG dy, POINT* out) {
        const auto all = TreeElements(W, H);
        if (all.empty()) return false;
        const auto rects = ctx()->Ui.ComputeScreenRects(all);
        std::vector<RECT> blocks;
        for (const auto& r : rects) {
            if (!r.ok || r.w <= 0 || r.h <= 0) continue;
            if (r.w > W * 0.5f || r.h > H * 0.5f) continue;   // layers and backgrounds
            if (r.x + r.w < 0 || r.y + r.h < 0 || r.x > W || r.y > H) continue;
            blocks.push_back({ static_cast<LONG>(r.x) - 30, static_cast<LONG>(r.y) - 30, static_cast<LONG>(r.x + r.w) + 30,
                               static_cast<LONG>(r.y + r.h) + 30 });
        }
        // Start and end stay clear of the tree's top bar and bottom buttons.
        const LONG x0 = W / 12, x1 = W - W / 12, y0 = H / 5, y1 = H - H * 3 / 20;
        bool found = false;
        LONG best = 0;
        for (LONG y = y0; y <= y1; y += 16) {
            for (LONG x = x0; x <= x1; x += 16) {
                const LONG ex = x + dx, ey = y + dy;
                if (ex < x0 || ex > x1 || ey < y0 || ey > y1) continue;
                bool free = true;
                for (const auto& b : blocks)
                    if (x >= b.left && x < b.right && y >= b.top && y < b.bottom) { free = false; break; }
                if (!free) continue;
                const LONG d = std::abs(x - W / 2) + std::abs(y - H / 2);
                if (!found || d < best) { found = true; best = d; *out = { x, y }; }
            }
        }
        DbgText(std::to_string(all.size()) + " tree elements, " + std::to_string(blocks.size()) + " small ones in view, empty spot " +
                (found ? "found at " + std::to_string(out->x) + "," + std::to_string(out->y) : std::string("NOT found")));
        return found;
    }

    // Zoom the tree out by a burst of wheel notches at the middle of the window,
    // so the socket is as close as it gets before dragging.
    void ZoomBurst(const Jewel& j) {
        const HWND gw = ctx()->Game.GetGameWindow();
        RECT cr{};
        if (!gw || !GetClientRect(gw, &cr)) { CloseAndFinish("result_off_screen"); return; }
        POINT c{ cr.right / 2, cr.bottom / 2 };
        ClientToScreen(gw, &c);
        DbgText("zoom burst " + std::to_string(m_zoomBursts + 1) + " (" + std::to_string(m_wheel) + " x12), socket at " +
                std::to_string(j.client.x) + "," + std::to_string(j.client.y) + " size " + std::to_string(static_cast<int>(j.size)));
        m_inj.Push({ Injector::Step::Wheel, m_wheel, c, POINT{ 12, 0 } });
        m_haveSettle = false;
        m_panStamp = j.stamp;
        m_phase = Phase::Zooming;
        m_stepAt = NowMs();
    }
    // The tree's own element for the socket: its rect can be read at once,
    // every frame, while the jewel inventory is refreshed in the background
    // (one refresh cycle per reading). Found once per fix as the small tree
    // element centred on the socket's reported position, with the same size.
    // Which of the game's top-level panels are visible: changes when another
    // screen (battle preparation, loading) gives way to the game.
    std::string UiSignature() {
        std::string s;
        if (const uintptr_t root = ctx()->Ui.GetGameUiRoot()) {
            const auto kids = ctx()->Ui.GetChildren(root);
            for (size_t i = 0; i < kids.size(); ++i)
                if (ctx()->Ui.IsVisible(kids[i])) s += std::to_string(i) + ",";
        }
        return s;
    }
    std::vector<uintptr_t> TreeElements(LONG W, LONG H) {
        std::vector<uintptr_t> all;
        const uintptr_t root = ctx()->Ui.GetGameUiRoot();
        if (!root) return all;
        for (uintptr_t top : ctx()->Ui.GetChildren(root)) {
            if (!ctx()->Ui.IsVisible(top)) continue;
            float x, y, w, h;
            if (!ctx()->Ui.ComputeScreenRect(top, x, y, w, h) || w < W * 0.95f || h < H * 0.95f) continue;
            const auto kids = ctx()->Ui.GetChildren(top);
            uintptr_t canvas = 0;
            for (uintptr_t k : kids)
                if (ctx()->Ui.IsVisible(k) && ctx()->Ui.Read(k).ChildCount > 500) { canvas = k; break; }
            if (!canvas) continue;
            for (uintptr_t k : kids) if (k != canvas && ctx()->Ui.IsVisible(k)) all.push_back(k);
            std::vector<uintptr_t> level{ canvas };
            for (int depth = 0; depth < 5 && !level.empty() && all.size() < 60000; ++depth) {
                std::vector<uintptr_t> next;
                for (uintptr_t e : level)
                    for (uintptr_t c : ctx()->Ui.GetChildren(e)) next.push_back(c);
                all.insert(all.end(), next.begin(), next.end());
                level.swap(next);
            }
            break;
        }
        return all;
    }
    uintptr_t FindSocketElement(const Jewel& j) {
        const HWND gw = ctx()->Game.GetGameWindow();
        RECT cr{};
        if (!gw || !GetClientRect(gw, &cr) || j.size <= 0.0f) return 0;
        const auto all = TreeElements(cr.right, cr.bottom);
        const auto rects = ctx()->Ui.ComputeScreenRects(all);
        uintptr_t best = 0;
        float bestD = 1e9f;
        for (size_t i = 0; i < rects.size(); ++i) {
            const auto& r = rects[i];
            if (!r.ok || r.w <= 0 || std::abs(r.w - j.size) > j.size * 0.35f || std::abs(r.h - j.size) > j.size * 0.35f) continue;
            const float d = std::abs(r.x + r.w / 2 - j.client.x) + std::abs(r.y + r.h / 2 - j.client.y);
            if (d < bestD) { bestD = d; best = all[i]; }
        }
        DbgText(best && bestD <= 4.0f ? "socket element found (" + std::to_string(static_cast<int>(bestD)) + " px off)"
                                      : std::string("socket element NOT found, using inventory readings"));
        return bestD <= 4.0f ? best : 0;
    }
    // The socket now: from its tree element (every frame), else from the inventory.
    Jewel Live() {
        if (!m_sockEl) return FindJewel();
        Jewel j;
        float x, y, w, h;
        const HWND gw = ctx()->Game.GetGameWindow();
        RECT cr{};
        if (!gw || !GetClientRect(gw, &cr) || !ctx()->Ui.ComputeScreenRect(m_sockEl, x, y, w, h) || w <= 0.0f) {
            m_sockEl = 0;   // the element went away: back to inventory readings
            return FindJewel();
        }
        j.known = j.found = j.havePos = true;
        j.stamp = ++m_liveStamp;
        j.size = w;
        j.client = { static_cast<LONG>(x + w / 2), static_cast<LONG>(y + h / 2) };
        POINT c = j.client;
        if (c.x > cr.right * 0.04 && c.x < cr.right * 0.96 && c.y > cr.bottom * 0.10 && c.y < cr.bottom * 0.88) {
            ClientToScreen(gw, &c);
            j.onScreen = true;
            j.center = c;
        }
        return j;
    }

    // Fills onScreen/center from client (the same rule as the inventory reading).
    void SetOnScreen(Jewel& j) {
        j.onScreen = false;
        const HWND gw = ctx()->Game.GetGameWindow();
        RECT cr{};
        if (!gw || !GetClientRect(gw, &cr)) return;
        POINT c = j.client;
        if (c.x > cr.right * 0.04 && c.x < cr.right * 0.96 && c.y > cr.bottom * 0.10 && c.y < cr.bottom * 0.88) {
            ClientToScreen(gw, &c);
            j.onScreen = true;
            j.center = c;
        }
    }

    // The right-click that takes the jewel out; the left-click follows m_gapMs later.
    void StartClicks(const Jewel& j) {
        m_socket = j.center;
        m_clickStamp = j.stamp;
        m_inj.Push({ Injector::Step::RightClick, 0, m_socket });
        m_phase = Phase::Picking;
        m_stepAt = NowMs();
        m_gapMs = m_slowRetry ? 250.0 : 90.0;
        m_pickTries = 0;
        m_rightAt = NowMs();
        m_seenOut = false;
        Dbg("right-click (take out)", j);
    }

    void StartPanOrFail(const Jewel& j) {
        if (j.known && j.found && j.havePos) StartPan(j);
        else CloseAndFinish("result_off_screen");
    }

    void DbgText(const std::string& s) {
        (void)s;
    }

    void Dbg(const char* what, const Jewel& j) {
        (void)what;
        (void)j;
    }

    void CloseAndFinish(const char* key) {
        m_closeKey = key;
        m_closePresses = 0;
        DbgText(m_treeWasOpen ? "close: tree was open before the fix, leaving it open" : "close: tree key sent");
        if (!m_treeWasOpen) m_inj.Push({ Injector::Step::Key, m_settings.treeKey, {} });
        m_phase = Phase::Closing;
        m_stepAt = NowMs();
    }

    Settings m_settings;
    Injector m_inj;
    MouseGuard m_guard;
    double m_fixStartMs = 0.0;
    Phase m_phase = Phase::Idle;
    uint64_t m_area = 0;
    double m_areaAt = 0.0, m_stepAt = 0.0, m_manualAt = 0.0, m_readyAt = 0.0;
    bool m_retried = false;
    bool m_handledArea = true;
    bool m_treeWasOpen = false, m_restoreMouse = false, m_escWasDown = false, m_fixWasDown = false;
    POINT m_mouse{}, m_socket{};
    uintptr_t m_jewelAddr = 0;
    uint64_t m_clickStamp = 0, m_panStamp = 0;
    double m_gapMs = 120.0;     // right-click to left-click; grows when the jewel did not come out in time
    int m_pickTries = 0;
    static constexpr double kLatePickMs = 450.0;   // after this long a right-click that took the jewel out has shown it
    double m_rightAt = 0.0, m_leftAt = 0.0;          // the right-click, the last left-click
    int m_leftClicks = 0;
    bool m_seenOut = false;                          // the jewel was seen out of its socket since the right-click
    bool m_socketChecked = false;                    // Verify: the jewel was found back in its socket
    int m_cursorInv = -1;
    bool m_fixAuto = false;                          // the running fix is the automatic one
    bool m_waitScreen = false;                       // the automatic fix waits for the screen to change
    int m_autoTries = 0;                             // automatic fixes in this area whose tree did not open
    std::string m_uiFailed, m_uiSeen;                // visible panels when the tree failed, now
    double m_uiSeenAt = 0.0;                         // since when m_uiSeen holds
    int m_closePresses = 0;
    int m_drags = 0, m_stuckDrags = 0;
    POINT m_panFrom{}, m_settle{};
    Jewel m_dragJewel;            // the socket as it was when the drag started
    bool m_fixRetried = false, m_slowRetry = false;
    double m_treeOpenSeenAt = 0.0;   // last frame the game reported the passive tree open
    uint64_t m_openStamp = 0;        // jewel reading at the tree key press (Opening needs a newer one)
    uintptr_t m_sockEl = 0;       // the socket's tree element during this fix (0 = use inventory readings)
    uint64_t m_liveStamp = 0;
    bool m_haveSettle = false, m_zoomFlipped = false;
    int m_zoomBursts = 0, m_wheel = -120;
    float m_zoomSize = 0.0f, m_settleSize = 0.0f;
    int m_jewelInv = -1;
    std::set<int> m_before;
    const char* m_closeKey = nullptr;
    std::string m_lastKey;
};

extern "C" PLUGIN_API Plugin* CreatePlugin() { return new PaleSovereignFixPlugin(); }
extern "C" PLUGIN_API void DestroyPlugin(Plugin* p) { delete p; }

POEFIXER_PLUGIN_INFO(
    "PaleSovereignFix",
    "Pale Sovereign Fix",
    "1.1.3",
    "why",
    "Re-sockets the Pale Sovereign's Demand jewel after each map change, so its affinities work on weapon set II.")
