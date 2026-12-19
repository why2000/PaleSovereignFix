// SovereignFix: re-sockets the Pale Sovereign's Demand jewel after each area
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
#include <condition_variable>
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

using namespace PluginSDK;

namespace {

double NowMs() { return static_cast<double>(GetTickCount64()); }

constexpr ULONG_PTR kMagic = 0x53465849;   // 'SFXI': marks our own injected input

// The affinity stats of the build the plugin was made for (Stats.dat row + 1).
// Replaced by what the plugin learns after its first successful re-socket.
// is_tracking_fire_mod_affinity .. is_tracking_curse_mod_affinity (build of 2026-12-18).
const int kDefaultAffinityStats[] = { 29314, 29315, 29316, 29317, 29318, 29319, 29320, 29321, 29322, 29323,
                                      29324, 29325, 29326, 29327, 29328, 29329, 29330, 29331, 29332 };

struct Settings {
    bool autoFix = true;
    bool inTownAndHideout = false;
    int treeKey = 'P';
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
            else if (k == "TreeKey") treeKey = toInt(v, 0, 0xFE, 'P');
            else if (k == "FixKey") fixKey = toInt(v, 0, 0xFE, 0);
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
    struct Step { enum Kind { Key, Click, RightClick, MoveTo } kind; int vk = 0; POINT pt{}; };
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
private:
    void Run() {
        for (;;) {
            Step s;
            {
                std::unique_lock<std::mutex> l(m_m);
                m_cv.wait(l, [this] { return m_quit || !m_q.empty(); });
                if (m_quit) return;
                s = m_q.front();
                m_q.pop_front();
                m_busy = true;
            }
            if (s.kind == Step::Key) {
                INPUT in[2] = {};
                for (int i = 0; i < 2; ++i) {
                    in[i].type = INPUT_KEYBOARD;
                    in[i].ki.wVk = static_cast<WORD>(s.vk);
                    in[i].ki.wScan = static_cast<WORD>(MapVirtualKeyW(s.vk, MAPVK_VK_TO_VSC));
                    in[i].ki.dwExtraInfo = kMagic;
                }
                in[1].ki.dwFlags = KEYEVENTF_KEYUP;
                SendInput(1, &in[0], sizeof(INPUT));
                Sleep(30);
                SendInput(1, &in[1], sizeof(INPUT));
            } else if (s.kind == Step::MoveTo) {
                MoveMouse(s.pt);
            } else {
                // Move there as real mouse input and hover a moment, so the
                // game sees the cursor over the socket before the click.
                MoveMouse(s.pt);
                Sleep(30);
                MoveMouse({ s.pt.x + 1, s.pt.y });
                Sleep(15);
                MoveMouse(s.pt);
                Sleep(50);
                INPUT in[2] = {};
                in[0].type = in[1].type = INPUT_MOUSE;
                const bool right = s.kind == Step::RightClick;
                in[0].mi.dwFlags = right ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN;
                in[1].mi.dwFlags = right ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_LEFTUP;
                in[0].mi.dwExtraInfo = in[1].mi.dwExtraInfo = kMagic;
                SendInput(1, &in[0], sizeof(INPUT));
                Sleep(30);
                SendInput(1, &in[1], sizeof(INPUT));
            }
            Sleep(30);
            std::lock_guard<std::mutex> l(m_m);
            m_busy = false;
        }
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
};

}  // namespace

class SovereignFixPlugin : public Plugin {
public:
    const char* GetName() const override { return "SovereignFix"; }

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
        changed |= HotkeyCapture("##treeKey", &m_settings.treeKey, I18n::Tr("settings_tree_key_tip"), false);
        col.Row(I18n::Tr("settings_fix_key"));
        changed |= HotkeyCapture("##fixKey", &m_settings.fixKey, I18n::Tr("settings_fix_key_tip"));
        EndCard();
        if (changed) m_settings.Save(DirectoryPath());
    }

private:
    enum class Phase { Idle, Opening, Picking, Placing, Closing, Verify };

    void BindImGui() const {
        if (ctx() && ctx()->ImGuiContext) ImGui::SetCurrentContext(static_cast<ImGuiContext*>(ctx()->ImGuiContext));
    }

    // The jewel: an item in PassiveJewels1 with a Conqueror's Demand mod
    // (language independent), or named Pale Sovereign's Demand.
    // known: a fresh scan was read; stamp: that scan (a new value = a newer scan).
    struct Jewel { bool known = false; bool found = false; uintptr_t address = 0; bool onScreen = false; POINT center{}; uint64_t stamp = 0; };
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
            if (it.ScreenValid && gw && GetClientRect(gw, &cr)) {
                POINT c{ static_cast<LONG>(it.ScreenX + it.ScreenW / 2), static_cast<LONG>(it.ScreenY + it.ScreenH / 2) };
                if (c.x > 0 && c.y > 0 && c.x < cr.right && c.y < cr.bottom) {
                    ClientToScreen(gw, &c);
                    j.onScreen = true;
                    j.center = c;
                }
            }
            break;
        }
        return j;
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
            if (m_phase != Phase::Idle) Finish("result_area_changed");
        }

        // Esc cancels a running fix.
        const bool esc = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        if (m_phase != Phase::Idle && esc && !m_escWasDown) {
            if (m_phase == Phase::Placing) {
                m_lastKey = "result_cancelled_cursor";
                m_phase = Phase::Idle;
            } else {
                Finish("result_cancelled");
            }
        }
        m_escWasDown = esc;

        // The fix key: a press in game runs the fix once (works also where the
        // automatic fix leaves the area alone, and skips the "already works" check).
        {
            const int fk = m_settings.fixKey;
            const bool down = fk > 0 && fk != m_settings.treeKey && ctx()->Game.IsForeground() &&
                              !PluginUi::IsCapturingHotkey() && (GetAsyncKeyState(fk) & 0x8000) != 0;
            if (down && !m_fixWasDown && m_phase == Phase::Idle) m_manualAt = now;
            m_fixWasDown = down;
        }
        if (m_phase == Phase::Idle) {
            const bool manual = m_manualAt > 0.0 && now >= m_manualAt;
            const bool autoDue = m_settings.autoFix && !m_handledArea && now - m_areaAt > 1000.0;
            if (!manual && !autoDue) return;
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
            m_manualAt = 0.0;
            if (!j.found) { m_lastKey = "result_no_jewel"; return; }
            const auto stats = PlayerStats(snap);
            if (!manual && WeaponSet(snap) == 1 && AffinitiesActive(stats)) { m_lastKey = "result_not_needed"; return; }
            m_before = stats;
            GetCursorPos(&m_mouse);
            m_restoreMouse = true;
            m_treeWasOpen = snap.IsSkillTreeVisible;
            if (!m_treeWasOpen) m_inj.Push({ Injector::Step::Key, m_settings.treeKey, {} });
            m_phase = Phase::Opening;
            m_stepAt = now;
            m_readyAt = 0.0;
            m_retried = false;
            return;
        }

        if (!m_inj.Idle()) return;
        const auto snap = ctx()->Game.GetSnapshot(EntityType::Player);
        const double t = now - m_stepAt;
        switch (m_phase) {
        case Phase::Opening: {
            const Jewel j = FindJewel();
            if (!(snap.IsSkillTreeVisible && j.known && j.found && j.onScreen)) m_readyAt = 0.0;
            else if (m_readyAt == 0.0) m_readyAt = now;
            if (m_readyAt != 0.0 && now - m_readyAt > 120.0) {
                m_socket = j.center;
                m_jewelAddr = j.address;
                m_clickStamp = j.stamp;
                m_inj.Push({ Injector::Step::RightClick, 0, m_socket });
                m_phase = Phase::Picking;
                m_stepAt = now;
                Dbg("right-click (take out)", j);
            } else if (t > 2000.0) {
                if (snap.IsSkillTreeVisible && j.found && !j.onScreen) CloseAndFinish("result_off_screen");
                else CloseAndFinish("result_tree_failed");
            }
            break;
        }
        case Phase::Picking: {
            const Jewel j = FindJewel();
            const bool fresh = j.known && j.stamp != m_clickStamp && t > 60.0;
            if (fresh && !j.found) {
                Dbg("jewel out", j);
                m_clickStamp = j.stamp;
                m_inj.Push({ Injector::Step::Click, 0, m_socket });
                m_phase = Phase::Placing;
                m_stepAt = now;
                Dbg("left-click (put back)", j);
            } else if (fresh && t > 800.0 && !m_retried && j.found && j.onScreen) {
                Dbg("still socketed, retry", j);
                m_retried = true;   // one more try, at the socket's current position
                m_socket = j.center;
                m_clickStamp = j.stamp;
                m_inj.Push({ Injector::Step::RightClick, 0, m_socket });
                m_stepAt = now;
            } else if (t > 2000.0) {
                Dbg("pick failed", j);
                CloseAndFinish("result_pick_failed");
            }
            break;
        }
        case Phase::Placing: {
            const Jewel j = FindJewel();
            const bool fresh = j.known && j.stamp != m_clickStamp && t > 60.0;
            if (fresh && j.found) {
                Dbg("jewel back", j);
                CloseAndFinish(nullptr);
            } else if (t > 2000.0) {
                Dbg("place failed", j);
                // Leave the tree open: the jewel is probably on the cursor.
                m_lastKey = "result_place_failed";
                m_restoreMouse = false;
                m_phase = Phase::Idle;
            }
            break;
        }
        case Phase::Closing:
            if (!snap.IsSkillTreeVisible || m_treeWasOpen || t > 1500.0) {
                if (m_closeKey) { Finish(m_closeKey); break; }
                m_phase = Phase::Verify;
                m_stepAt = now;
                if (m_restoreMouse) m_inj.Push({ Injector::Step::MoveTo, 0, m_mouse });
                m_restoreMouse = false;
            }
            break;
        case Phase::Verify: {
            if (t < 400.0) break;
            const auto stats = PlayerStats(snap);
            // Learn the affinity stats: what appeared after the re-socket.
            std::set<int> added;
            for (int k : stats) if (!m_before.count(k)) added.insert(k);
            if (WeaponSet(snap) == 1 && !added.empty() && !AffinitiesActiveIn(m_before)) {
                m_settings.learned = added;
                m_settings.Save(DirectoryPath());
            }
            m_lastKey = "result_done";
            m_phase = Phase::Idle;
            break;
        }
        default:
            m_phase = Phase::Idle;
        }
    }

    bool AffinitiesActiveIn(const std::set<int>& stats) const { return AffinitiesActive(stats); }

    void Dbg(const char* what, const Jewel& j) {
        (void)what;
        (void)j;
    }

    void CloseAndFinish(const char* key) {
        m_closeKey = key;
        if (!m_treeWasOpen) m_inj.Push({ Injector::Step::Key, m_settings.treeKey, {} });
        m_phase = Phase::Closing;
        m_stepAt = NowMs();
    }

    Settings m_settings;
    Injector m_inj;
    Phase m_phase = Phase::Idle;
    uint64_t m_area = 0;
    double m_areaAt = 0.0, m_stepAt = 0.0, m_manualAt = 0.0, m_readyAt = 0.0;
    bool m_retried = false;
    bool m_handledArea = true;
    bool m_treeWasOpen = false, m_restoreMouse = false, m_escWasDown = false, m_fixWasDown = false;
    POINT m_mouse{}, m_socket{};
    uintptr_t m_jewelAddr = 0;
    uint64_t m_clickStamp = 0;
    int m_jewelInv = -1;
    std::set<int> m_before;
    const char* m_closeKey = nullptr;
    std::string m_lastKey;
};

extern "C" PLUGIN_API Plugin* CreatePlugin() { return new SovereignFixPlugin(); }
extern "C" PLUGIN_API void DestroyPlugin(Plugin* p) { delete p; }

POEFIXER_PLUGIN_INFO(
    "SovereignFix",
    "Sovereign Fix",
    "1.0.0",
    "why",
    "Re-sockets the Pale Sovereign's Demand jewel after each map change, so its affinities work on weapon set II.")
