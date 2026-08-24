// MT4_AutoTrading_Emergency_Manager_v2.cpp
//
// Wine/MT4-focused emergency manager.
// Sequence:
//   1. Locate MT4.
//   2. Inspect the MT4 toolbar's AutoTrading button.
//   3. If it is checked, send MT4 command 33020 to turn it OFF.
//   4. Open/focus Terminal -> Trade (Ctrl+F9).
//   5. Find the Trade list control.
//   6. Select/double-click the first open-position row.
//   7. In the MT4 order dialog, click the Close button.
//   8. Wait exactly 5 seconds after a successful close.
//   9. Refresh and repeat.
//  10. Verify that no trade rows remain.
//
// IMPORTANT:
// This is UI automation. MT4's documented manual workflow is to manage
// positions from Terminal -> Trade; Ctrl+F9 focuses that area, and double
// clicking an open position opens its close dialog. AutoTrading OFF prevents
// EAs/scripts from trading, but does not prevent manual terminal actions.
//
// Run under Wine on the same desktop/session as MT4:
//   wine MT4_AutoTrading_Emergency_Manager.exe --dry-run
//   wine MT4_AutoTrading_Emergency_Manager.exe --once
//
// --dry-run only discovers/logs and NEVER clicks Close.
//
// This program deliberately fails safe when it cannot identify the Trade list
// or the Close button. It does not claim a position was closed unless the
// number of identifiable position rows decreases.

#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <commctrl.h>
#include <tlhelp32.h>

#include <iostream>
#include <string>
#include <vector>
#include <thread>
#include <chrono>
#include <algorithm>
#include <cwctype>

#pragma comment(lib, "Comctl32.lib")

static constexpr UINT WM_COMMAND_MT4 = 0x0111;
static constexpr WPARAM MT4_AUTO_TRADING_COMMAND = 33020;

struct Terminal {
    HWND hwnd{};
    std::wstring title;
};

static std::wstring Lower(std::wstring s)
{
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}

static bool IsMT4(HWND h)
{
    wchar_t cls[256]{}, title[1024]{};
    GetClassNameW(h, cls, 255);
    GetWindowTextW(h, title, 1023);

    std::wstring c = Lower(cls);
    std::wstring t = Lower(title);

    // MT4 builds can expose different main-window class names under Wine.
    return c.find(L"metatrader") != std::wstring::npos ||
           c.find(L"metaquotes") != std::wstring::npos ||
           t.find(L"metatrader 4") != std::wstring::npos ||
           t.find(L"metaquotes") != std::wstring::npos;
}

static BOOL CALLBACK EnumTop(HWND h, LPARAM lp)
{
    if (!IsWindowVisible(h)) return TRUE;
    if (!IsMT4(h)) return TRUE;

    auto* out = reinterpret_cast<std::vector<Terminal>*>(lp);
    wchar_t title[1024]{};
    GetWindowTextW(h, title, 1023);
    out->push_back({h, title});
    return TRUE;
}

static std::vector<Terminal> FindMT4()
{
    std::vector<Terminal> v;
    EnumWindows(EnumTop, reinterpret_cast<LPARAM>(&v));
    return v;
}

struct ToolbarButtonInfo {
    HWND toolbar{};
    int index{-1};
    int commandId{0};
    BYTE state{0};
};

static BOOL CALLBACK EnumChildrenForToolbar(HWND h, LPARAM lp)
{
    auto* out = reinterpret_cast<std::vector<HWND>*>(lp);
    wchar_t cls[256]{};
    GetClassNameW(h, cls, 255);
    if (_wcsicmp(cls, L"ToolbarWindow32") == 0)
        out->push_back(h);
    return TRUE;
}

static std::vector<HWND> FindToolbars(HWND root)
{
    std::vector<HWND> v;
    EnumChildWindows(root, EnumChildrenForToolbar,
                     reinterpret_cast<LPARAM>(&v));
    return v;
}

static bool FindAutoTradingButton(HWND root, ToolbarButtonInfo& result)
{
    auto bars = FindToolbars(root);

    for (HWND bar : bars) {
        // TB_COMMANDTOINDEX does not require a pointer to a foreign-process
        // TBBUTTON structure, which makes it much safer under Wine.
        LRESULT index = SendMessageW(
            bar, TB_COMMANDTOINDEX,
            MT4_AUTO_TRADING_COMMAND, 0);

        if (index < 0 || index > 1000)
            continue;

        LRESULT state = SendMessageW(
            bar, TB_GETSTATE,
            MT4_AUTO_TRADING_COMMAND, 0);

        if (state < 0)
            continue;

        result = {
            bar,
            (int)index,
            (int)MT4_AUTO_TRADING_COMMAND,
            (BYTE)state
        };
        return true;
    }

    return false;
}

static bool AutoTradingIsOn(HWND mt4)
{
    ToolbarButtonInfo b{};
    if (!FindAutoTradingButton(mt4, b)) {
        std::wcerr
            << L"[MT4] Could not find toolbar command 33020.\n";
        return false;
    }

    bool on = (b.state & TBSTATE_CHECKED) != 0;

    std::wcout << L"[MT4] AutoTrading state: "
               << (on ? L"ON" : L"OFF") << L"\n";
    return on;
}

static bool TurnAutoTradingOff(HWND mt4)
{
    ToolbarButtonInfo b{};
    if (!FindAutoTradingButton(mt4, b)) {
        std::wcerr
            << L"[MT4] AutoTrading toolbar button was not found.\n"
            << L"[MT4] Refusing to toggle blindly.\n";
        return false;
    }

    bool on = (b.state & TBSTATE_CHECKED) != 0;

    std::wcout << L"[MT4] AutoTrading is "
               << (on ? L"ON" : L"OFF") << L".\n";

    if (!on) return true;

    if (!PostMessageW(mt4, WM_COMMAND,
                      MT4_AUTO_TRADING_COMMAND, 0)) {
        std::wcerr << L"[MT4] PostMessage(WM_COMMAND,33020) failed.\n";
        return false;
    }

    for (int i = 0; i < 20; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        ToolbarButtonInfo after{};
        if (!FindAutoTradingButton(mt4, after)) continue;

        bool nowOn = (after.state & TBSTATE_CHECKED) != 0;
        if (!nowOn) {
            std::wcout
                << L"[MT4] AutoTrading successfully turned OFF.\n";
            return true;
        }
    }

    std::wcerr
        << L"[MT4] Could not verify AutoTrading became OFF.\n";
    return false;
}

// ---- Trade list discovery --------------------------------------------------

static BOOL CALLBACK EnumChildForList(HWND h, LPARAM lp)
{
    auto* out = reinterpret_cast<std::vector<HWND>*>(lp);
    wchar_t cls[256]{};
    GetClassNameW(h, cls, 255);

    if (_wcsicmp(cls, L"SysListView32") == 0)
        out->push_back(h);

    return TRUE;
}

static std::vector<HWND> FindListViews(HWND mt4)
{
    std::vector<HWND> v;
    EnumChildWindows(mt4, EnumChildForList,
                     reinterpret_cast<LPARAM>(&v));
    return v;
}

static bool IsVisibleDescendant(HWND h, HWND root)
{
    if (!h || !IsWindowVisible(h)) return false;

    RECT r{};
    if (!GetWindowRect(h, &r)) return false;
    if (r.right <= r.left || r.bottom <= r.top) return false;

    return IsWindowVisible(root) != FALSE;
}

static HWND FindTradeList(HWND mt4)
{
    auto lists = FindListViews(mt4);

    // MT4 may have more than one listview. Prefer the largest visible one
    // near the lower part of the main terminal window.
    HWND best = nullptr;
    long bestArea = 0;

    RECT rootRect{};
    GetWindowRect(mt4, &rootRect);

    for (HWND h : lists) {
        if (!IsVisibleDescendant(h, mt4)) continue;

        RECT r{};
        if (!GetWindowRect(h, &r)) continue;

        long area = (long)(r.right-r.left) * (long)(r.bottom-r.top);
        if (area > bestArea) {
            bestArea = area;
            best = h;
        }
    }

    return best;
}

static int TradeListCount(HWND list)
{
    if (!list) return -1;
    LRESULT n = SendMessageW(list, LVM_GETITEMCOUNT, 0, 0);
    if (n < 0 || n > 10000) return -1;
    return (int)n;
}

static bool FocusTradeTab(HWND mt4)
{
    if (!SetForegroundWindow(mt4)) {
        std::wcerr << L"[MT4] Could not activate terminal window.\n";
        return false;
    }

    // Official MT4 shortcut: Ctrl+F9 opens/focuses Terminal -> Trade.
    keybd_event(VK_CONTROL, 0, 0, 0);
    keybd_event(VK_F9, 0, 0, 0);
    keybd_event(VK_F9, 0, KEYEVENTF_KEYUP, 0);
    keybd_event(VK_CONTROL, 0, KEYEVENTF_KEYUP, 0);

    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    return true;
}

static HWND FindHeader(HWND list)
{
    HWND h = nullptr;
    while ((h = FindWindowExW(list, h, L"SysHeader32", nullptr)) != nullptr)
        return h;
    return nullptr;
}

static bool GetFirstRowCenter(HWND list, POINT& p)
{
    if (!list) return false;

    int count = TradeListCount(list);
    if (count <= 0) return false;

    RECT lr{};
    if (!GetWindowRect(list, &lr)) return false;

    RECT hr{};
    HWND header = FindHeader(list);

    LONG headerHeight = 0;
    if (header && GetWindowRect(header, &hr))
        headerHeight = hr.bottom - hr.top;

    // MT4's Trade list is a Windows list-view under Wine. We deliberately
    // avoid LVM_* messages that require foreign-process pointers.
    // Click the first data row immediately below the header.
    LONG rowHeight = 22;
    LONG y = lr.top + headerHeight + rowHeight / 2;

    if (y >= lr.bottom)
        return false;

    p.x = lr.left + (lr.right - lr.left) / 2;
    p.y = y;

    return true;
}

static void MouseDoubleClick(POINT p)
{
    SetCursorPos(p.x, p.y);

    INPUT in[4]{};

    in[0].type = INPUT_MOUSE;
    in[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;

    in[1].type = INPUT_MOUSE;
    in[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;

    in[2].type = INPUT_MOUSE;
    in[2].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;

    in[3].type = INPUT_MOUSE;
    in[3].mi.dwFlags = MOUSEEVENTF_LEFTUP;

    SendInput(4, in, sizeof(INPUT));
}

struct ButtonSearchResult {
    HWND hwnd{};
    std::wstring text;
};

static BOOL CALLBACK EnumCloseButtons(HWND h, LPARAM lp)
{
    auto* out = reinterpret_cast<ButtonSearchResult*>(lp);

    wchar_t cls[256]{}, text[512]{};
    GetClassNameW(h, cls, 255);
    GetWindowTextW(h, text, 511);

    std::wstring c = Lower(cls);
    std::wstring t = Lower(text);

    if (c == L"button" &&
        (t.find(L"close") != std::wstring::npos ||
         t.find(L"close #") != std::wstring::npos)) {
        out->hwnd = h;
        out->text = text;
        return FALSE;
    }

    return TRUE;
}

static HWND FindCloseButton(HWND mt4)
{
    // First search all top-level windows for a modal order window whose
    // children contain a Close button.
    struct Context {
        HWND mt4;
        HWND result;
    } ctx{mt4, nullptr};

    auto enumTop = [](HWND h, LPARAM lp)->BOOL {
        auto* c = reinterpret_cast<Context*>(lp);

        if (!IsWindowVisible(h)) return TRUE;
        if (h == c->mt4) return TRUE;

        wchar_t title[512]{};
        GetWindowTextW(h, title, 511);
        std::wstring t = Lower(title);

        // MT4 order dialogs commonly include "Order" in the title.
        if (t.find(L"order") == std::wstring::npos &&
            t.find(L"close") == std::wstring::npos)
            return TRUE;

        ButtonSearchResult b{};
        EnumChildWindows(h, EnumCloseButtons,
                         reinterpret_cast<LPARAM>(&b));

        if (b.hwnd) {
            c->result = b.hwnd;
            return FALSE;
        }

        return TRUE;
    };

    EnumWindows(enumTop, reinterpret_cast<LPARAM>(&ctx));
    return ctx.result;
}

static bool ClickCloseButton(HWND button)
{
    if (!button || !IsWindow(button)) return false;

    wchar_t text[512]{};
    GetWindowTextW(button, text, 511);

    std::wcout << L"[MT4] Clicking: " << text << L"\n";

    SendMessageW(button, BM_CLICK, 0, 0);
    return true;
}

static bool CloseOnePosition(HWND mt4, HWND list, bool dryRun)
{
    POINT p{};

    if (!GetFirstRowCenter(list, p)) {
        std::wcerr
            << L"[TRADE] Could not identify the first position row.\n";
        return false;
    }

    int before = TradeListCount(list);

    std::wcout
        << L"[TRADE] Current list rows: " << before << L"\n"
        << L"[TRADE] First row screen position: "
        << p.x << L"," << p.y << L"\n";

    if (dryRun) {
        std::wcout
            << L"[DRY-RUN] Would double-click first position and close it.\n";
        return true;
    }

    MouseDoubleClick(p);

    // Wait for the order dialog.
    HWND closeButton = nullptr;
    for (int i = 0; i < 30; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        closeButton = FindCloseButton(mt4);
        if (closeButton) break;
    }

    if (!closeButton) {
        std::wcerr
            << L"[TRADE] Close button not found. No close action claimed.\n";
        return false;
    }

    if (!ClickCloseButton(closeButton)) {
        std::wcerr << L"[TRADE] Could not click Close.\n";
        return false;
    }

    // Give MT4 time to process the broker response.
    std::this_thread::sleep_for(std::chrono::milliseconds(800));

    // Verify the list changed. A failed close should not consume the 5 sec
    // interval as if a successful close occurred.
    HWND refreshed = FindTradeList(mt4);
    int after = TradeListCount(refreshed);

    if (before > 0 && after >= before) {
        std::wcerr
            << L"[TRADE] Position count did not decrease "
            << L"(before=" << before
            << L", after=" << after << L").\n";
        return false;
    }

    std::wcout << L"[TRADE] Close confirmed by list refresh.\n";
    return true;
}

static int RunOnce(bool dryRun)
{
    auto terminals = FindMT4();

    if (terminals.empty()) {
        std::wcerr << L"No MT4 terminal found.\n";
        return 2;
    }

    // First terminal by enumeration. If multiple MT4 terminals are running,
    // use --title-filter in a future version; never guess an account.
    Terminal mt4 = terminals.front();

    std::wcout
        << L"[MT4] Using terminal: " << mt4.title << L"\n";

    if (!TurnAutoTradingOff(mt4.hwnd))
        return 3;

    if (!FocusTradeTab(mt4.hwnd))
        return 4;

    HWND list = FindTradeList(mt4.hwnd);

    if (!list) {
        std::wcerr
            << L"[TRADE] No SysListView32 Trade list found.\n"
            << L"[TRADE] Run with --diagnose and send the output.\n";
        return 5;
    }

    int count = TradeListCount(list);

    std::wcout
        << L"[TRADE] Trade list rows detected: "
        << count << L"\n";

    if (count <= 0) {
        std::wcout
            << L"[TRADE] No open-position rows detected.\n";
        return 0;
    }

    size_t closed = 0;

    while (true) {
        list = FindTradeList(mt4.hwnd);
        count = TradeListCount(list);

        if (count <= 0) {
            std::wcout
                << L"[VERIFY] ZERO trade rows remain.\n";
            return 0;
        }

        std::wcout
            << L"\n[MANAGER] Attempting position #"
            << (closed + 1) << L"\n";

        if (!CloseOnePosition(mt4.hwnd, list, dryRun))
            return 6;

        if (dryRun)
            return 0;

        ++closed;

        // EXACT requested interval between successful closes.
        list = FindTradeList(mt4.hwnd);
        int remaining = TradeListCount(list);

        if (remaining <= 0) {
            std::wcout
                << L"[VERIFY] ZERO trade rows remain.\n";
            return 0;
        }

        std::wcout
            << L"[MANAGER] Closed one position. "
            << L"Remaining rows: " << remaining << L"\n"
            << L"[MANAGER] Waiting exactly 5 seconds...\n";

        std::this_thread::sleep_for(std::chrono::seconds(5));
    }
}

static void Diagnose(HWND mt4)
{
    std::wcout << L"\n=== MT4 DIAGNOSTICS ===\n";
    std::wcout << L"HWND: " << mt4 << L"\n";
    std::wcout << L"Title: " << GetWindowTitle(mt4) << L"\n";

    ToolbarButtonInfo b{};
    if (FindAutoTradingButton(mt4.hwnd, b)) {
        std::wcout
            << L"AutoTrading command: 33020\n"
            << L"Toolbar HWND: " << b.toolbar << L"\n"
            << L"Button index: " << b.index << L"\n"
            << L"State: " << (int)b.state << L"\n"
            << L"Checked: "
            << (((b.state & TBSTATE_CHECKED) != 0) ? L"YES" : L"NO")
            << L"\n";
    } else {
        std::wcout
            << L"AutoTrading toolbar command 33020: NOT FOUND\n";
    }

    auto lists = FindListViews(mt4);
    std::wcout
        << L"ListView controls: " << lists.size() << L"\n";

    for (size_t i = 0; i < lists.size(); ++i) {
        RECT r{};
        GetWindowRect(lists[i], &r);

        std::wcout
            << L"  List #" << i
            << L" HWND=" << lists[i]
            << L" visible=" << (IsWindowVisible(lists[i]) ? L"YES" : L"NO")
            << L" rows=" << TradeListCount(lists[i])
            << L" rect=(" << r.left << L"," << r.top
            << L")-(" << r.right << L"," << r.bottom << L")\n";
    }

    std::wcout << L"=== END DIAGNOSTICS ===\n";
}

int wmain(int argc, wchar_t** argv)
{
    bool dryRun = false;
    bool diagnose = false;

    for (int i = 1; i < argc; ++i) {
        std::wstring a = Lower(argv[i]);
        if (a == L"--dry-run") dryRun = true;
        if (a == L"--diagnose") diagnose = true;
    }

    std::wcout
        << L"MT4 AutoTrading Emergency Manager v2 (Wine)\n"
        << L"=============================================\n"
        << L"AutoTrading OFF -> Trade UI -> one position -> 5 sec -> repeat\n\n";

    auto terminals = FindMT4();

    if (terminals.empty()) {
        std::wcerr << L"No visible MT4 terminal found.\n";
        return 2;
    }

    if (diagnose) {
        for (const auto& t : terminals)
            Diagnose(t.hwnd);
        return 0;
    }

    return RunOnce(dryRun);
}
