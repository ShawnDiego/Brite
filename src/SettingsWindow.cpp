#include "SettingsWindow.h"
#include "Settings.h"
#include "Log.h"
#include "../include/resource.h"
#include "../include/hid.h"
#include <commctrl.h>
#include <windowsx.h>
#include <vector>
#include <mutex>
#include <algorithm>

// Undefine Windows macros that conflict with std functions/types
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

#pragma comment(lib, "comctl32.lib")

extern AppSettings g_settings;
extern bool registerHotkeys(HWND h);
extern const wchar_t kAppVersion[];
extern std::vector<DisplayDevice> g_displays;
extern std::mutex g_displayMutex;

HWND  SettingsWindow::hWnd = nullptr;
HWND  SettingsWindow::hTab = nullptr;
HWND  SettingsWindow::hTabPages[3] = { nullptr };

const wchar_t* SettingsWindow::kClassName = L"StudioBrightnessSettings";

enum { TAB_GENERAL = 0, TAB_SHORTCUTS = 1, TAB_ABOUT = 2 };
static const wchar_t* g_tabTitles[] = { L"General", L"Shortcuts", L"About" };
static HWND g_hSlider = nullptr;  // Shared between ShortcutsTabProc and CreateShortcutsTab

// Hotkey helpers
static void SetDlgHotkey(HWND dlg, int ctrlId, const HotkeySpec& hk) {
    BYTE f = 0;
    if (hk.mods & MOD_CONTROL) f |= HOTKEYF_CONTROL;
    if (hk.mods & MOD_SHIFT)   f |= HOTKEYF_SHIFT;
    if (hk.mods & MOD_ALT)     f |= HOTKEYF_ALT;
    if (hk.mods & MOD_WIN)     f |= HOTKEYF_EXT;
    WORD w = MAKEWORD((BYTE)hk.vk, f);
    SendDlgItemMessageW(dlg, ctrlId, HKM_SETHOTKEY, w, 0);
}

static void GetDlgHotkey(HWND dlg, int ctrlId, HotkeySpec& out) {
    WORD w    = (WORD)SendDlgItemMessageW(dlg, ctrlId, HKM_GETHOTKEY, 0, 0);
    UINT vk   = LOBYTE(w);
    BYTE f    = HIBYTE(w);
    UINT mods = 0;
    if (f & HOTKEYF_CONTROL) mods |= MOD_CONTROL;
    if (f & HOTKEYF_SHIFT)   mods |= MOD_SHIFT;
    if (f & HOTKEYF_ALT)     mods |= MOD_ALT;
    if (f & HOTKEYF_EXT)     mods |= MOD_WIN;
    out = {mods, vk};
}

// Forward declarations
static void CreateGeneralTab(HWND parent);
static void CreateShortcutsTab(HWND parent);
static void CreateAboutTab(HWND parent);

// ========== General Tab ==========
static INT_PTR CALLBACK GeneralTabProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    UNREFERENCED_PARAMETER(lp);
    static bool initialized = false;

    if (msg == WM_INITDIALOG) {
        initialized = false;
        CreateGeneralTab(dlg);
        initialized = true;
        return TRUE;
    }

    if (!initialized) return FALSE;

    switch (msg) {
    case WM_COMMAND: {
        WORD id = LOWORD(wp);
        if (id == IDC_LINKED_MODE && HIWORD(wp) == BN_CLICKED) {
            // Linked mode toggled - no special handling needed
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

static void CreateGeneralTab(HWND parent) {
    int y = 10;

    CreateWindowExW(0, L"Button", L"Enable automatic brightness",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        20, y, 300, 20,
        parent, (HMENU)IDC_AUTO_BRIGHTNESS, GetModuleHandle(nullptr), nullptr);
    y += 28;

    CreateWindowExW(0, L"Button", L"Run at Windows startup",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        20, y, 300, 20,
        parent, (HMENU)IDC_RUN_AT_STARTUP, GetModuleHandle(nullptr), nullptr);
    y += 28;

    CreateWindowExW(0, L"Button", L"Show On-Screen Display",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        20, y, 300, 20,
        parent, (HMENU)IDC_SHOW_OSD, GetModuleHandle(nullptr), nullptr);
    y += 28;

    CreateWindowExW(0, L"Button", L"Linked displays mode",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        20, y, 300, 20,
        parent, (HMENU)IDC_LINKED_MODE, GetModuleHandle(nullptr), nullptr);
    y += 32;

    CreateWindowExW(0, L"Static", L"Active display:",
        WS_CHILD | WS_VISIBLE | SS_LEFT,
        20, y + 4, 90, 20,
        parent, (HMENU)0, GetModuleHandle(nullptr), nullptr);

    HWND combo = CreateWindowExW(0, L"ComboBox", L"",
        WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | CBS_HASSTRINGS,
        110, y, 260, 200,
        parent, (HMENU)IDC_ACTIVE_DISPLAY, GetModuleHandle(nullptr), nullptr);

    // Fill display list
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    {
        std::lock_guard<std::mutex> lock(g_displayMutex);
        if (g_displays.empty()) {
            SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)L"No displays detected");
            EnableWindow(combo, FALSE);
        } else {
            for (size_t i = 0; i < g_displays.size(); ++i) {
                int idx = (int)SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)g_displays[i].name.c_str());
                SendMessageW(combo, CB_SETITEMDATA, idx, (LPARAM)i);
            }
            ULONG sel = std::min((ULONG)(g_displays.size() - 1), g_settings.activeDisplayIndex);
            SendMessageW(combo, CB_SETCURSEL, sel, 0);
        }

        if (g_displays.size() <= 1) {
            EnableWindow(GetDlgItem(parent, IDC_LINKED_MODE), FALSE);
        }
    }

    // Set initial checkbox states
    CheckDlgButton(parent, IDC_AUTO_BRIGHTNESS, g_settings.autoAdjustEnabled.load() ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(parent, IDC_RUN_AT_STARTUP, g_settings.runAtStartup ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(parent, IDC_SHOW_OSD, g_settings.showOSD ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(parent, IDC_LINKED_MODE, g_settings.linkedMode ? BST_CHECKED : BST_UNCHECKED);
}

// ========== Shortcuts Tab ==========
static INT_PTR CALLBACK ShortcutsTabProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    UNREFERENCED_PARAMETER(lp);
    static bool initialized = false;

    if (msg == WM_INITDIALOG) {
        initialized = false;
        g_hSlider = nullptr;
        CreateShortcutsTab(dlg);
        initialized = true;
        return TRUE;
    }

    if (!initialized) return FALSE;

    switch (msg) {
    case WM_HSCROLL:
    case WM_VSCROLL: {
        if ((HWND)lp == g_hSlider) {
            int pos = (int)SendMessageW(g_hSlider, TBM_GETPOS, 0, 0);
            wchar_t label[32];
            swprintf_s(label, L"%d", pos);
            SetDlgItemTextW(dlg, IDC_BRIGHTNESS_STEPS_SPIN, label);
        }
        return TRUE;
    }

    case WM_COMMAND: {
        WORD id = LOWORD(wp);
        WORD code = HIWORD(wp);
        if (id == IDC_ENABLE_HOTKEYS && code == BN_CLICKED) {
            BOOL en = IsDlgButtonChecked(dlg, IDC_ENABLE_HOTKEYS) == BST_CHECKED;
            EnableWindow(GetDlgItem(dlg, IDC_HOTKEY_UP), en);
            EnableWindow(GetDlgItem(dlg, IDC_HOTKEY_DOWN), en);
            EnableWindow(GetDlgItem(dlg, IDC_RESET_SHORTCUTS), en);
            return TRUE;
        }
        if (id == IDC_RESET_SHORTCUTS && code == BN_CLICKED) {
            CheckDlgButton(dlg, IDC_ENABLE_HOTKEYS, BST_UNCHECKED);
            EnableWindow(GetDlgItem(dlg, IDC_HOTKEY_UP), FALSE);
            EnableWindow(GetDlgItem(dlg, IDC_HOTKEY_DOWN), FALSE);
            EnableWindow(GetDlgItem(dlg, IDC_RESET_SHORTCUTS), FALSE);
            SendDlgItemMessageW(dlg, IDC_HOTKEY_UP, HKM_SETHOTKEY, 0, 0);
            SendDlgItemMessageW(dlg, IDC_HOTKEY_DOWN, HKM_SETHOTKEY, 0, 0);
            if (g_hSlider) SendMessageW(g_hSlider, TBM_SETPOS, TRUE, 10);
            SetDlgItemTextW(dlg, IDC_BRIGHTNESS_STEPS_SPIN, L"10");
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

static void CreateShortcutsTab(HWND parent) {
    int y = 10;

    CreateWindowExW(0, L"Button", L"Enable custom shortcuts",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        20, y, 300, 20,
        parent, (HMENU)IDC_ENABLE_HOTKEYS, GetModuleHandle(nullptr), nullptr);
    y += 30;

    CreateWindowExW(0, L"Static", L"Increase brightness:",
        WS_CHILD | WS_VISIBLE | SS_LEFT,
        20, y + 4, 110, 20,
        parent, (HMENU)0, GetModuleHandle(nullptr), nullptr);

    CreateWindowExW(0, L"msctls_hotkey32", L"",
        WS_CHILD | WS_VISIBLE | WS_BORDER,
        140, y, 200, 20,
        parent, (HMENU)IDC_HOTKEY_UP, GetModuleHandle(nullptr), nullptr);
    y += 30;

    CreateWindowExW(0, L"Static", L"Decrease brightness:",
        WS_CHILD | WS_VISIBLE | SS_LEFT,
        20, y + 4, 110, 20,
        parent, (HMENU)0, GetModuleHandle(nullptr), nullptr);

    CreateWindowExW(0, L"msctls_hotkey32", L"",
        WS_CHILD | WS_VISIBLE | WS_BORDER,
        140, y, 200, 20,
        parent, (HMENU)IDC_HOTKEY_DOWN, GetModuleHandle(nullptr), nullptr);
    y += 36;

    CreateWindowExW(0, L"Button", L"Reset shortcuts",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        20, y, 100, 24,
        parent, (HMENU)IDC_RESET_SHORTCUTS, GetModuleHandle(nullptr), nullptr);
    y += 34;

    CreateWindowExW(0, L"Static", L"Brightness steps:",
        WS_CHILD | WS_VISIBLE | SS_LEFT,
        20, y + 4, 100, 20,
        parent, (HMENU)0, GetModuleHandle(nullptr), nullptr);

    CreateWindowExW(0, L"msctls_trackwnd", L"",
        WS_CHILD | WS_VISIBLE | TBS_AUTOTICKS | TBS_HORZ | TBS_BOTTOM,
        120, y, 200, 30,
        parent, (HMENU)IDC_BRIGHTNESS_STEPS, GetModuleHandle(nullptr), nullptr);

    CreateWindowExW(0, L"Edit", L"10",
        WS_CHILD | WS_VISIBLE | ES_NUMBER | ES_AUTOHSCROLL | WS_BORDER,
        330, y + 2, 40, 20,
        parent, (HMENU)IDC_BRIGHTNESS_STEPS_SPIN, GetModuleHandle(nullptr), nullptr);

    // Initialize controls
    CheckDlgButton(parent, IDC_ENABLE_HOTKEYS, g_settings.enableCustomHotkeys ? BST_CHECKED : BST_UNCHECKED);
    EnableWindow(GetDlgItem(parent, IDC_HOTKEY_UP), g_settings.enableCustomHotkeys);
    EnableWindow(GetDlgItem(parent, IDC_HOTKEY_DOWN), g_settings.enableCustomHotkeys);
    EnableWindow(GetDlgItem(parent, IDC_RESET_SHORTCUTS), g_settings.enableCustomHotkeys);

    SetDlgHotkey(parent, IDC_HOTKEY_UP, g_settings.hkUp);
    SetDlgHotkey(parent, IDC_HOTKEY_DOWN, g_settings.hkDown);

    g_hSlider = GetDlgItem(parent, IDC_BRIGHTNESS_STEPS);
    SendMessageW(g_hSlider, TBM_SETRANGE, TRUE, MAKELPARAM(10, 50));
    SendMessageW(g_hSlider, TBM_SETPOS, TRUE, g_settings.brightnessSteps);
    SendMessageW(g_hSlider, TBM_SETTICFREQ, 10, 0);

    wchar_t label[32];
    swprintf_s(label, L"%lu", g_settings.brightnessSteps);
    SetDlgItemTextW(parent, IDC_BRIGHTNESS_STEPS_SPIN, label);
}

// ========== About Tab ==========
static INT_PTR CALLBACK AboutTabProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
    UNREFERENCED_PARAMETER(lp);
    static bool initialized = false;

    if (msg == WM_INITDIALOG) {
        initialized = false;
        CreateAboutTab(dlg);
        initialized = true;
        return TRUE;
    }

    if (!initialized) return FALSE;

    switch (msg) {
    case WM_COMMAND: {
        WORD id = LOWORD(wp);
        if (id == IDC_ABOUT_LINK && HIWORD(wp) == BN_CLICKED) {
            ShellExecuteW(dlg, L"open",
                L"https://github.com/LitteRabbit-37/Studio-Brightness-PlusPlus/releases",
                nullptr, nullptr, SW_SHOWNORMAL);
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

static void CreateAboutTab(HWND parent) {
    int y = 30;

    // App icon placeholder (sun icon drawn via GDI would be better but keep simple)
    HWND iconStatic = CreateWindowExW(0, L"Static", L"",
        WS_CHILD | WS_VISIBLE | SS_ICON | SS_CENTERIMAGE,
        165, y, 64, 64,
        parent, (HMENU)0, GetModuleHandle(nullptr), nullptr);
    HICON hIcon = LoadIcon(GetModuleHandle(nullptr), MAKEINTRESOURCE(201));
    if (hIcon) SendMessageW(iconStatic, STM_SETICON, (WPARAM)hIcon, 0);
    y += 75;

    wchar_t title[64];
    swprintf_s(title, L"Studio Brightness ++");
    CreateWindowExW(0, L"Static", title,
        WS_CHILD | WS_VISIBLE | SS_CENTER,
        100, y, 200, 24,
        parent, (HMENU)0, GetModuleHandle(nullptr), nullptr);
    y += 28;

    wchar_t version[64];
    swprintf_s(version, L"Version %s", kAppVersion);
    CreateWindowExW(0, L"Static", version,
        WS_CHILD | WS_VISIBLE | SS_CENTER,
        100, y, 200, 20,
        parent, (HMENU)0, GetModuleHandle(nullptr), nullptr);
    y += 35;

    CreateWindowExW(0, L"Static",
        L"Control Apple Studio Display and\nPro Display XDR brightness from Windows.",
        WS_CHILD | WS_VISIBLE | SS_CENTER,
        60, y, 280, 40,
        parent, (HMENU)0, GetModuleHandle(nullptr), nullptr);
    y += 55;

    CreateWindowExW(0, L"Button", L"Check for Updates",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        155, y, 100, 28,
        parent, (HMENU)IDC_ABOUT_LINK, GetModuleHandle(nullptr), nullptr);
}

// ========== Settings Window ==========

void SettingsWindow::Show() {
    if (hWnd && IsWindowVisible(hWnd)) {
        SetForegroundWindow(hWnd);
        return;
    }

    if (!hWnd) Create();
    if (!hWnd) return;

    // Initialize to first tab
    TabCtrl_SetCurSel(hTab, 0);

    // Destroy old tab pages
    for (int i = 0; i < 3; ++i) {
        if (hTabPages[i]) {
            DestroyWindow(hTabPages[i]);
            hTabPages[i] = nullptr;
        }
    }

    // Get tab area for positioning child windows
    RECT rcTab;
    TabCtrl_GetItemRect(hTab, 0, &rcTab);
    TabCtrl_AdjustRect(hTab, FALSE, &rcTab);
    MapWindowPoints(hTab, hWnd, (POINT*)&rcTab, 2);

    int tabW = rcTab.right - rcTab.left;
    int tabH = rcTab.bottom - rcTab.top;

    // Create tab page windows
    for (int i = 0; i < 3; ++i) {
        hTabPages[i] = CreateWindowExW(
            WS_EX_CONTROLPARENT,
            L"Static", L"",
            WS_CHILD | WS_CLIPSIBLINGS,
            rcTab.left, rcTab.top, tabW, tabH,
            hWnd, (HMENU)(IDC_TAB_MAIN + 1 + i), GetModuleHandle(nullptr), nullptr);

        // Set window long for tab index
        SetWindowLongPtrW(hTabPages[i], GWLP_USERDATA, i);

        // Create tab content based on index
        switch (i) {
        case TAB_GENERAL:
            CreateGeneralTab(hTabPages[i]);
            break;
        case TAB_SHORTCUTS:
            CreateShortcutsTab(hTabPages[i]);
            break;
        case TAB_ABOUT:
            CreateAboutTab(hTabPages[i]);
            break;
        }
    }

    // Show first tab
    ShowWindow(hTabPages[0], SW_SHOW);

    // Center on screen
    RECT rc;
    GetWindowRect(hWnd, &rc);
    int sw = GetSystemMetrics(SM_CXSCREEN);
    int sh = GetSystemMetrics(SM_CYSCREEN);
    int x = (sw - (rc.right - rc.left)) / 2;
    int y = (sh - (rc.bottom - rc.top)) / 2;
    SetWindowPos(hWnd, HWND_TOP, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);

    ShowWindow(hWnd, SW_SHOW);
    SetForegroundWindow(hWnd);
}

void SettingsWindow::Hide() {
    if (hWnd) ShowWindow(hWnd, SW_HIDE);
}

void SettingsWindow::Create() {
    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc   = SettingsWndProc;
    wc.hInstance     = GetModuleHandle(nullptr);
    wc.lpszClassName = kClassName;
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    RegisterClassExW(&wc);

    HWND hParent = GetForegroundWindow();

    hWnd = CreateWindowExW(
        WS_EX_DLGMODALFRAME,
        kClassName, L"Studio Brightness ++ Settings",
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        100, 100, 420, 340,
        hParent, nullptr, GetModuleHandle(nullptr), nullptr
    );

    if (!hWnd) return;

    // Tab control
    hTab = CreateWindowExW(0, L"SysTabControl32", L"",
        WS_TABSTOP | WS_CHILD | WS_VISIBLE | TCS_FIXEDWIDTH | TCS_SINGLELINE,
        6, 6, 408, 28,
        hWnd, (HMENU)IDC_TAB_MAIN, GetModuleHandle(nullptr), nullptr);

    TCITEMW tie;
    tie.mask = TCIF_TEXT;
    for (int i = 0; i < 3; ++i) {
        tie.pszText = (wchar_t*)g_tabTitles[i];
        SendMessageW(hTab, TCM_INSERTITEMW, i, (LPARAM)&tie);
    }

    // Bottom buttons
    CreateWindowExW(0, L"Button", L"Cancel",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        314, 294, 50, 14,
        hWnd, (HMENU)IDCANCEL_SETTINGS, GetModuleHandle(nullptr), nullptr);

    CreateWindowExW(0, L"Button", L"Save",
        WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
        368, 294, 50, 14,
        hWnd, (HMENU)IDOK_SETTINGS, GetModuleHandle(nullptr), nullptr);
}

static void SaveSettingsFromTabs() {
    // General tab
    if (SettingsWindow::hTabPages[TAB_GENERAL]) {
        HWND dlg = SettingsWindow::hTabPages[TAB_GENERAL];
        g_settings.autoAdjustEnabled.store(
            IsDlgButtonChecked(dlg, IDC_AUTO_BRIGHTNESS) == BST_CHECKED);
        g_settings.runAtStartup =
            IsDlgButtonChecked(dlg, IDC_RUN_AT_STARTUP) == BST_CHECKED;
        g_settings.showOSD =
            IsDlgButtonChecked(dlg, IDC_SHOW_OSD) == BST_CHECKED;
        g_settings.linkedMode =
            IsDlgButtonChecked(dlg, IDC_LINKED_MODE) == BST_CHECKED;

        HWND combo = GetDlgItem(dlg, IDC_ACTIVE_DISPLAY);
        if (combo && IsWindowEnabled(combo)) {
            int sel = (int)SendMessageW(combo, CB_GETCURSEL, 0, 0);
            if (sel != CB_ERR) {
                g_settings.activeDisplayIndex = (ULONG)sel;
            }
        }
    }

    // Shortcuts tab
    if (SettingsWindow::hTabPages[TAB_SHORTCUTS]) {
        HWND dlg = SettingsWindow::hTabPages[TAB_SHORTCUTS];
        g_settings.enableCustomHotkeys =
            IsDlgButtonChecked(dlg, IDC_ENABLE_HOTKEYS) == BST_CHECKED;
        if (g_settings.enableCustomHotkeys) {
            GetDlgHotkey(dlg, IDC_HOTKEY_UP, g_settings.hkUp);
            GetDlgHotkey(dlg, IDC_HOTKEY_DOWN, g_settings.hkDown);
        } else {
            g_settings.hkUp = {0, 0};
            g_settings.hkDown = {0, 0};
        }

        HWND slider = GetDlgItem(dlg, IDC_BRIGHTNESS_STEPS);
        if (slider) {
            int steps = (int)SendMessageW(slider, TBM_GETPOS, 0, 0);
            g_settings.brightnessSteps = std::clamp((ULONG)steps, 10UL, 50UL);
        }
    }

    g_settings.Save();
    g_settings.SetStartup(g_settings.runAtStartup);

    extern HWND g_hMain;
    registerHotkeys(g_hMain);
}

INT_PTR CALLBACK SettingsWindow::SettingsWndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_NOTIFY: {
        NMHDR* pnm = (NMHDR*)l;
        if (pnm->idFrom == IDC_TAB_MAIN && pnm->code == TCN_SELCHANGE) {
            int sel = TabCtrl_GetCurSel(SettingsWindow::hTab);
            for (int i = 0; i < 3; ++i) {
                if (SettingsWindow::hTabPages[i]) {
                    ShowWindow(SettingsWindow::hTabPages[i],
                        (i == sel) ? SW_SHOW : SW_HIDE);
                }
            }
            return 0;
        }
        break;
    }

    case WM_COMMAND: {
        WORD id = LOWORD(w);
        if (id == IDOK_SETTINGS) {
            SaveSettingsFromTabs();
            SettingsWindow::Hide();
            return 0;
        }
        if (id == IDCANCEL_SETTINGS) {
            SettingsWindow::Hide();
            return 0;
        }
        break;
    }

    case WM_CLOSE:
        SettingsWindow::Hide();
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}
