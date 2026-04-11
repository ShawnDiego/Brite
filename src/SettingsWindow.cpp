#include "SettingsWindow.h"
#include "Settings.h"
#include "Log.h"
#include "../include/resource.h"
#include "../include/hid.h"
#include <commctrl.h>
#include <windowsx.h>
#include <shellapi.h>
#include <vector>
#include <mutex>
#include <algorithm>
#include <string>

#pragma comment(lib, "comctl32.lib")

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

extern AppSettings g_settings;
extern bool registerHotkeys(HWND h);
extern const wchar_t kAppVersion[];
extern std::vector<DisplayDevice> g_displays;
extern std::mutex g_displayMutex;
extern HWND g_hMain;

HWND SettingsWindow::hWnd = nullptr;
HWND SettingsWindow::hTab = nullptr;
HWND SettingsWindow::hTabPages[8] = { nullptr };

const wchar_t* SettingsWindow::kClassName = L"StudioBrightnessSettings";

namespace {

enum TabIndex {
    TAB_GENERAL = 0,
    TAB_SHORTCUTS = 1,
    TAB_POWER = 2,
    TAB_ABOUT = 3
};

struct SettingsPageDef {
    const wchar_t* title;
    void (*create)(HWND page);
    bool (*save)(HWND page, std::wstring& err);
};

static const wchar_t* kPageClassName = L"StudioBrightnessSettingsPage";
static HFONT g_hUiFont = nullptr;
static HWND g_hSlider = nullptr;

static HFONT EnsureUIFont() {
    if (!g_hUiFont) {
        g_hUiFont = CreateFontW(-16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    }
    return g_hUiFont;
}

static void ApplyFont(HWND h) {
    HFONT font = EnsureUIFont();
    if (h && font)
        SendMessageW(h, WM_SETFONT, (WPARAM)font, TRUE);
}

static HWND CreateCtrl(DWORD exStyle, const wchar_t* cls, const wchar_t* text, DWORD style,
    int x, int y, int w, int h, HWND parent, int id = 0) {
    HWND hwnd = CreateWindowExW(exStyle, cls, text, style, x, y, w, h, parent, (HMENU)(INT_PTR)id, GetModuleHandle(nullptr), nullptr);
    ApplyFont(hwnd);
    return hwnd;
}

static void ApplyModernWindowEffects(HWND hWnd) {
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm) return;

    using DwmSetWindowAttributeFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    auto fn = (DwmSetWindowAttributeFn)GetProcAddress(dwm, "DwmSetWindowAttribute");
    if (!fn) {
        FreeLibrary(dwm);
        return;
    }

    const DWORD DWMWA_WINDOW_CORNER_PREFERENCE = 33;
    const DWORD DWMWCP_ROUND = 2;
    fn(hWnd, DWMWA_WINDOW_CORNER_PREFERENCE, &DWMWCP_ROUND, sizeof(DWMWCP_ROUND));

    const DWORD DWMWA_SYSTEMBACKDROP_TYPE = 38;
    const DWORD DWMSBT_MAINWINDOW = 2;
    fn(hWnd, DWMWA_SYSTEMBACKDROP_TYPE, &DWMSBT_MAINWINDOW, sizeof(DWMSBT_MAINWINDOW));

    FreeLibrary(dwm);
}

static void SetTimePickerFromHHMM(HWND ctrl, const std::wstring& hhmm) {
    SYSTEMTIME st{};
    st.wHour = 7;
    st.wMinute = 0;
    if (hhmm.size() == 5 && hhmm[2] == L':') {
        st.wHour = (WORD)((hhmm[0] - L'0') * 10 + (hhmm[1] - L'0'));
        st.wMinute = (WORD)((hhmm[3] - L'0') * 10 + (hhmm[4] - L'0'));
    }
    DateTime_SetSystemtime(ctrl, GDT_VALID, &st);
}

static std::wstring GetHHMMFromTimePicker(HWND ctrl) {
    SYSTEMTIME st{};
    if (DateTime_GetSystemtime(ctrl, &st) != GDT_VALID)
        return L"00:00";

    wchar_t buf[16];
    swprintf_s(buf, L"%02u:%02u", st.wHour, st.wMinute);
    return buf;
}

static void UpdateShortcutsControls(HWND page) {
    if (!page) return;
    BOOL enabled = IsDlgButtonChecked(page, IDC_ENABLE_HOTKEYS) == BST_CHECKED;
    EnableWindow(GetDlgItem(page, IDC_HOTKEY_UP), enabled);
    EnableWindow(GetDlgItem(page, IDC_HOTKEY_DOWN), enabled);
    EnableWindow(GetDlgItem(page, IDC_RESET_SHORTCUTS), enabled);
}

static void UpdatePowerControls(HWND page) {
    if (!page) return;

    BOOL master = IsDlgButtonChecked(page, IDC_POWER_AUTOMATION_ENABLE) == BST_CHECKED;
    BOOL wakeEnabled = master && (IsDlgButtonChecked(page, IDC_POWER_WAKE_ENABLE) == BST_CHECKED);
    BOOL sleepEnabled = master && (IsDlgButtonChecked(page, IDC_POWER_SLEEP_ENABLE) == BST_CHECKED);
    BOOL countdownEnabled = sleepEnabled && (IsDlgButtonChecked(page, IDC_POWER_SLEEP_COUNTDOWN) == BST_CHECKED);

    EnableWindow(GetDlgItem(page, IDC_POWER_WAKE_ENABLE), master);
    EnableWindow(GetDlgItem(page, IDC_POWER_WAKE_TIME), wakeEnabled);

    EnableWindow(GetDlgItem(page, IDC_POWER_SLEEP_ENABLE), master);
    EnableWindow(GetDlgItem(page, IDC_POWER_SLEEP_TIME), sleepEnabled);
    EnableWindow(GetDlgItem(page, IDC_POWER_SLEEP_COUNTDOWN), sleepEnabled);
    EnableWindow(GetDlgItem(page, IDC_POWER_COUNTDOWN_EDIT), countdownEnabled);
    EnableWindow(GetDlgItem(page, IDC_POWER_COUNTDOWN_LABEL), countdownEnabled);
}

static void CreateGeneralTab(HWND page) {
    int y = 18;
    CreateCtrl(0, L"Button", L"启用自动亮度调节", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        20, y, 360, 24, page, IDC_AUTO_BRIGHTNESS);
    y += 32;

    CreateCtrl(0, L"Button", L"开机时自动运行本程序", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        20, y, 360, 24, page, IDC_RUN_AT_STARTUP);
    y += 32;

    CreateCtrl(0, L"Button", L"显示亮度屏幕提示 (OSD)", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        20, y, 360, 24, page, IDC_SHOW_OSD);
    y += 32;

    CreateCtrl(0, L"Button", L"多显示器联动模式", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        20, y, 360, 24, page, IDC_LINKED_MODE);
    y += 36;

    CreateCtrl(0, L"Static", L"当前控制显示器：", WS_CHILD | WS_VISIBLE,
        20, y + 4, 120, 20, page);

    HWND combo = CreateCtrl(0, L"ComboBox", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | CBS_HASSTRINGS,
        145, y, 320, 220, page, IDC_ACTIVE_DISPLAY);

    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    {
        std::lock_guard<std::mutex> lock(g_displayMutex);
        if (g_displays.empty()) {
            SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)L"未检测到显示器");
            EnableWindow(combo, FALSE);
        } else {
            for (size_t i = 0; i < g_displays.size(); ++i) {
                int idx = (int)SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)g_displays[i].name.c_str());
                SendMessageW(combo, CB_SETITEMDATA, idx, (LPARAM)i);
            }
            ULONG sel = std::min((ULONG)(g_displays.size() - 1), g_settings.activeDisplayIndex);
            SendMessageW(combo, CB_SETCURSEL, sel, 0);
        }

        if (g_displays.size() <= 1)
            EnableWindow(GetDlgItem(page, IDC_LINKED_MODE), FALSE);
    }

    CheckDlgButton(page, IDC_AUTO_BRIGHTNESS, g_settings.autoAdjustEnabled.load() ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(page, IDC_RUN_AT_STARTUP, g_settings.runAtStartup ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(page, IDC_SHOW_OSD, g_settings.showOSD ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(page, IDC_LINKED_MODE, g_settings.linkedMode ? BST_CHECKED : BST_UNCHECKED);
}

static void SetDlgHotkey(HWND dlg, int ctrlId, const HotkeySpec& hk) {
    BYTE flags = 0;
    if (hk.mods & MOD_CONTROL) flags |= HOTKEYF_CONTROL;
    if (hk.mods & MOD_SHIFT)   flags |= HOTKEYF_SHIFT;
    if (hk.mods & MOD_ALT)     flags |= HOTKEYF_ALT;
    if (hk.mods & MOD_WIN)     flags |= HOTKEYF_EXT;
    WORD w = MAKEWORD((BYTE)hk.vk, flags);
    SendDlgItemMessageW(dlg, ctrlId, HKM_SETHOTKEY, w, 0);
}

static void GetDlgHotkey(HWND dlg, int ctrlId, HotkeySpec& out) {
    WORD w = (WORD)SendDlgItemMessageW(dlg, ctrlId, HKM_GETHOTKEY, 0, 0);
    UINT vk = LOBYTE(w);
    BYTE flags = HIBYTE(w);
    UINT mods = 0;
    if (flags & HOTKEYF_CONTROL) mods |= MOD_CONTROL;
    if (flags & HOTKEYF_SHIFT) mods |= MOD_SHIFT;
    if (flags & HOTKEYF_ALT) mods |= MOD_ALT;
    if (flags & HOTKEYF_EXT) mods |= MOD_WIN;
    out = { mods, vk };
}

static void CreateShortcutsTab(HWND page) {
    int y = 18;
    CreateCtrl(0, L"Button", L"启用自定义快捷键", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        20, y, 260, 24, page, IDC_ENABLE_HOTKEYS);
    y += 32;

    CreateCtrl(0, L"Static", L"内置全局快捷键：F1 降低亮度，F2 提高亮度", WS_CHILD | WS_VISIBLE,
        20, y, 440, 20, page);
    y += 22;

    CreateCtrl(0, L"Static", L"提高亮度：", WS_CHILD | WS_VISIBLE,
        20, y + 4, 110, 20, page);
    CreateCtrl(0, HOTKEY_CLASSW, L"", WS_CHILD | WS_VISIBLE | WS_BORDER,
        145, y, 200, 24, page, IDC_HOTKEY_UP);
    y += 34;

    CreateCtrl(0, L"Static", L"降低亮度：", WS_CHILD | WS_VISIBLE,
        20, y + 4, 110, 20, page);
    CreateCtrl(0, HOTKEY_CLASSW, L"", WS_CHILD | WS_VISIBLE | WS_BORDER,
        145, y, 200, 24, page, IDC_HOTKEY_DOWN);
    y += 38;

    CreateCtrl(0, L"Button", L"重置快捷键", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        20, y, 120, 28, page, IDC_RESET_SHORTCUTS);
    y += 42;

    CreateCtrl(0, L"Static", L"亮度步进：", WS_CHILD | WS_VISIBLE,
        20, y + 4, 100, 20, page);

    g_hSlider = CreateCtrl(0, TRACKBAR_CLASSW, L"",
        WS_CHILD | WS_VISIBLE | TBS_HORZ | TBS_AUTOTICKS,
        120, y, 250, 30, page, IDC_BRIGHTNESS_STEPS);

    wchar_t defaultStepsText[16];
    swprintf_s(defaultStepsText, L"%lu", kDefaultBrightnessSteps);
    CreateCtrl(0, L"Edit", defaultStepsText,
        WS_CHILD | WS_VISIBLE | WS_BORDER | ES_NUMBER | ES_AUTOHSCROLL,
        380, y + 3, 60, 24, page, IDC_BRIGHTNESS_STEPS_SPIN);

    SendMessageW(g_hSlider, TBM_SETRANGE, TRUE, MAKELPARAM(kMinBrightnessSteps, kMaxBrightnessSteps));
    SendMessageW(g_hSlider, TBM_SETTICFREQ, 10, 0);
    SendMessageW(g_hSlider, TBM_SETPOS, TRUE, g_settings.brightnessSteps);

    wchar_t label[16];
    swprintf_s(label, L"%lu", g_settings.brightnessSteps);
    SetDlgItemTextW(page, IDC_BRIGHTNESS_STEPS_SPIN, label);

    CheckDlgButton(page, IDC_ENABLE_HOTKEYS, g_settings.enableCustomHotkeys ? BST_CHECKED : BST_UNCHECKED);
    SetDlgHotkey(page, IDC_HOTKEY_UP, g_settings.hkUp);
    SetDlgHotkey(page, IDC_HOTKEY_DOWN, g_settings.hkDown);
    UpdateShortcutsControls(page);
}

static void CreatePowerTab(HWND page) {
    int y = 18;
    CreateCtrl(0, L"Button", L"启用电源自动化（定时唤醒 / 定时睡眠）",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        20, y, 440, 24, page, IDC_POWER_AUTOMATION_ENABLE);
    y += 38;

    CreateCtrl(0, L"Button", L"启用定时唤醒：",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        20, y, 150, 24, page, IDC_POWER_WAKE_ENABLE);
    HWND wakeTime = CreateCtrl(0, DATETIMEPICK_CLASSW, L"",
        WS_CHILD | WS_VISIBLE | DTS_TIMEFORMAT | DTS_UPDOWN,
        175, y - 1, 140, 24, page, IDC_POWER_WAKE_TIME);
    y += 36;

    CreateCtrl(0, L"Button", L"启用定时睡眠：",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        20, y, 150, 24, page, IDC_POWER_SLEEP_ENABLE);
    HWND sleepTime = CreateCtrl(0, DATETIMEPICK_CLASSW, L"",
        WS_CHILD | WS_VISIBLE | DTS_TIMEFORMAT | DTS_UPDOWN,
        175, y - 1, 140, 24, page, IDC_POWER_SLEEP_TIME);
    y += 36;

    CreateCtrl(0, L"Button", L"睡眠前倒计时提醒（可取消）",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        20, y, 240, 24, page, IDC_POWER_SLEEP_COUNTDOWN);
    CreateCtrl(0, L"Edit", L"60",
        WS_CHILD | WS_VISIBLE | WS_BORDER | ES_NUMBER | ES_AUTOHSCROLL,
        270, y, 52, 24, page, IDC_POWER_COUNTDOWN_EDIT);
    CreateCtrl(0, L"Static", L"秒",
        WS_CHILD | WS_VISIBLE,
        328, y + 4, 24, 20, page, IDC_POWER_COUNTDOWN_LABEL);
    y += 40;

    CreateCtrl(0, L"Static",
        L"说明：启用后会自动创建 Windows 计划任务。唤醒任务使用 WakeToRun；睡眠任务会触发本程序并执行倒计时流程。",
        WS_CHILD | WS_VISIBLE,
        20, y, 500, 42, page);

    CheckDlgButton(page, IDC_POWER_AUTOMATION_ENABLE, g_settings.powerAutomationEnabled ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(page, IDC_POWER_WAKE_ENABLE, g_settings.autoWakeEnabled ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(page, IDC_POWER_SLEEP_ENABLE, g_settings.autoSleepEnabled ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(page, IDC_POWER_SLEEP_COUNTDOWN, g_settings.sleepCountdownEnabled ? BST_CHECKED : BST_UNCHECKED);

    wchar_t secBuf[16];
    swprintf_s(secBuf, L"%lu", g_settings.sleepCountdownSec);
    SetDlgItemTextW(page, IDC_POWER_COUNTDOWN_EDIT, secBuf);

    SetTimePickerFromHHMM(wakeTime, g_settings.autoWakeTime);
    SetTimePickerFromHHMM(sleepTime, g_settings.autoSleepTime);
    UpdatePowerControls(page);
}

static void CreateAboutTab(HWND page) {
    int y = 34;
    HWND icon = CreateCtrl(0, L"Static", L"", WS_CHILD | WS_VISIBLE | SS_ICON | SS_CENTERIMAGE,
        236, y, 64, 64, page);
    HICON hIcon = LoadIcon(GetModuleHandle(nullptr), MAKEINTRESOURCE(IDI_MYICON));
    if (hIcon) SendMessageW(icon, STM_SETICON, (WPARAM)hIcon, 0);
    y += 78;

    CreateCtrl(0, L"Static", L"Studio Brightness ++", WS_CHILD | WS_VISIBLE | SS_CENTER,
        150, y, 240, 24, page);
    y += 28;

    wchar_t version[64];
    swprintf_s(version, L"Version %s", kAppVersion);
    CreateCtrl(0, L"Static", version, WS_CHILD | WS_VISIBLE | SS_CENTER,
        150, y, 240, 20, page);
    y += 34;

    CreateCtrl(0, L"Static",
        L"Control Apple Studio Display and Pro Display XDR brightness from Windows.",
        WS_CHILD | WS_VISIBLE | SS_CENTER,
        80, y, 380, 40, page);
    y += 58;

    CreateCtrl(0, L"Button", L"检查更新", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        220, y, 100, 30, page, IDC_ABOUT_LINK);
}

static bool SaveGeneralTab(HWND page, std::wstring&) {
    g_settings.autoAdjustEnabled.store(IsDlgButtonChecked(page, IDC_AUTO_BRIGHTNESS) == BST_CHECKED);
    g_settings.runAtStartup = (IsDlgButtonChecked(page, IDC_RUN_AT_STARTUP) == BST_CHECKED);
    g_settings.showOSD = (IsDlgButtonChecked(page, IDC_SHOW_OSD) == BST_CHECKED);
    g_settings.linkedMode = (IsDlgButtonChecked(page, IDC_LINKED_MODE) == BST_CHECKED);

    HWND combo = GetDlgItem(page, IDC_ACTIVE_DISPLAY);
    if (combo && IsWindowEnabled(combo)) {
        int sel = (int)SendMessageW(combo, CB_GETCURSEL, 0, 0);
        if (sel != CB_ERR)
            g_settings.activeDisplayIndex = (ULONG)sel;
    }
    return true;
}

static bool SaveShortcutsTab(HWND page, std::wstring&) {
    g_settings.enableCustomHotkeys = (IsDlgButtonChecked(page, IDC_ENABLE_HOTKEYS) == BST_CHECKED);
    if (g_settings.enableCustomHotkeys) {
        GetDlgHotkey(page, IDC_HOTKEY_UP, g_settings.hkUp);
        GetDlgHotkey(page, IDC_HOTKEY_DOWN, g_settings.hkDown);
    } else {
        g_settings.hkUp = { 0, 0 };
        g_settings.hkDown = { 0, 0 };
    }

    HWND slider = GetDlgItem(page, IDC_BRIGHTNESS_STEPS);
    if (slider) {
        int steps = (int)SendMessageW(slider, TBM_GETPOS, 0, 0);
        g_settings.brightnessSteps = std::clamp((ULONG)steps, kMinBrightnessSteps, kMaxBrightnessSteps);
    }
    return true;
}

static bool SavePowerTab(HWND page, std::wstring& err) {
    g_settings.powerAutomationEnabled = (IsDlgButtonChecked(page, IDC_POWER_AUTOMATION_ENABLE) == BST_CHECKED);
    g_settings.autoWakeEnabled = (IsDlgButtonChecked(page, IDC_POWER_WAKE_ENABLE) == BST_CHECKED);
    g_settings.autoSleepEnabled = (IsDlgButtonChecked(page, IDC_POWER_SLEEP_ENABLE) == BST_CHECKED);
    g_settings.sleepCountdownEnabled = (IsDlgButtonChecked(page, IDC_POWER_SLEEP_COUNTDOWN) == BST_CHECKED);

    g_settings.autoWakeTime = GetHHMMFromTimePicker(GetDlgItem(page, IDC_POWER_WAKE_TIME));
    g_settings.autoSleepTime = GetHHMMFromTimePicker(GetDlgItem(page, IDC_POWER_SLEEP_TIME));

    wchar_t secBuf[32]{};
    GetDlgItemTextW(page, IDC_POWER_COUNTDOWN_EDIT, secBuf, ARRAYSIZE(secBuf));
    int sec = _wtoi(secBuf);
    if (sec <= 0) sec = 60;
    g_settings.sleepCountdownSec = (ULONG)std::clamp(sec, 5, 3600);

    if (g_settings.powerAutomationEnabled && !g_settings.autoWakeEnabled && !g_settings.autoSleepEnabled) {
        err = L"已启用电源自动化，但未勾选任何任务。请至少选择“定时唤醒”或“定时睡眠”。";
        return false;
    }

    return true;
}

static bool SaveAboutTab(HWND, std::wstring&) {
    return true;
}

static const SettingsPageDef kPages[] = {
    { L"常规", CreateGeneralTab, SaveGeneralTab },
    { L"快捷键", CreateShortcutsTab, SaveShortcutsTab },
    { L"电源自动化", CreatePowerTab, SavePowerTab },
    { L"关于", CreateAboutTab, SaveAboutTab }
};

static constexpr int kPageCount = (int)(sizeof(kPages) / sizeof(kPages[0]));

static void ShowActiveTabPage() {
    int sel = TabCtrl_GetCurSel(SettingsWindow::hTab);
    if (sel < 0 || sel >= kPageCount) sel = 0;

    for (int i = 0; i < kPageCount; ++i) {
        if (SettingsWindow::hTabPages[i]) {
            ShowWindow(SettingsWindow::hTabPages[i], (i == sel) ? SW_SHOW : SW_HIDE);
        }
    }
}

static bool SaveSettingsFromTabs(HWND owner) {
    for (int i = 0; i < kPageCount; ++i) {
        if (!SettingsWindow::hTabPages[i]) continue;

        std::wstring err;
        if (!kPages[i].save(SettingsWindow::hTabPages[i], err)) {
            TabCtrl_SetCurSel(SettingsWindow::hTab, i);
            ShowActiveTabPage();
            MessageBoxW(owner, err.c_str(), L"设置验证失败", MB_ICONWARNING | MB_TOPMOST);
            return false;
        }
    }

    g_settings.Save();
    g_settings.SetStartup(g_settings.runAtStartup);

    std::wstring syncErr;
    if (!g_settings.SyncPowerAutomationTasks(&syncErr)) {
        std::wstring msg = L"已保存设置，但同步“电源自动化”任务失败：\n";
        msg += syncErr;
        MessageBoxW(owner, msg.c_str(), L"任务同步失败", MB_ICONWARNING | MB_TOPMOST);
    }

    registerHotkeys(g_hMain);
    return true;
}

static LRESULT CALLBACK SettingsPageProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_COMMAND:
    case WM_HSCROLL:
    case WM_VSCROLL:
        SendMessageW(GetParent(hWnd), msg, wParam, lParam);
        return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

} // namespace

void SettingsWindow::Show() {
    if (hWnd && IsWindowVisible(hWnd)) {
        SetForegroundWindow(hWnd);
        return;
    }

    if (!hWnd) Create();
    if (!hWnd) return;

    for (int i = 0; i < kPageCount; ++i) {
        if (hTabPages[i]) {
            DestroyWindow(hTabPages[i]);
            hTabPages[i] = nullptr;
        }
    }

    TabCtrl_SetCurSel(hTab, 0);

    RECT rcTab{};
    TabCtrl_AdjustRect(hTab, FALSE, &rcTab);
    MapWindowPoints(hTab, hWnd, (POINT*)&rcTab, 2);

    int tabW = rcTab.right - rcTab.left;
    int tabH = rcTab.bottom - rcTab.top;

    for (int i = 0; i < kPageCount; ++i) {
        hTabPages[i] = CreateWindowExW(WS_EX_CONTROLPARENT, kPageClassName, L"",
            WS_CHILD | WS_CLIPSIBLINGS,
            rcTab.left, rcTab.top, tabW, tabH,
            hWnd, (HMENU)(INT_PTR)(IDC_TAB_MAIN + 1 + i), GetModuleHandle(nullptr), nullptr);
        if (!hTabPages[i]) continue;

        kPages[i].create(hTabPages[i]);
    }

    ShowActiveTabPage();

    RECT rc{};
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
    if (hWnd)
        ShowWindow(hWnd, SW_HIDE);
}

void SettingsWindow::Create() {
    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = SettingsWndProc;
    wc.hInstance = GetModuleHandle(nullptr);
    wc.lpszClassName = kClassName;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassExW(&wc);

    WNDCLASSEXW pageWc = { sizeof(pageWc) };
    pageWc.lpfnWndProc = SettingsPageProc;
    pageWc.hInstance = GetModuleHandle(nullptr);
    pageWc.lpszClassName = kPageClassName;
    pageWc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    pageWc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassExW(&pageWc);

    hWnd = CreateWindowExW(
        WS_EX_DLGMODALFRAME,
        kClassName, L"Studio Brightness ++ 设置",
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        CW_USEDEFAULT, CW_USEDEFAULT, kDlgWidth, kDlgHeight,
        GetForegroundWindow(), nullptr, GetModuleHandle(nullptr), nullptr);

    if (!hWnd) return;
    ApplyFont(hWnd);
    ApplyModernWindowEffects(hWnd);

    hTab = CreateCtrl(0, WC_TABCONTROLW, L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | TCS_SINGLELINE,
        12, 12, kDlgWidth - 24, kDlgHeight - 92,
        hWnd, IDC_TAB_MAIN);

    TCITEMW item{};
    item.mask = TCIF_TEXT;
    for (int i = 0; i < kPageCount; ++i) {
        item.pszText = (LPWSTR)kPages[i].title;
        TabCtrl_InsertItem(hTab, i, &item);
    }

    CreateCtrl(0, L"Button", L"取消", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        kDlgWidth - 220, kDlgHeight - 44, 92, 30, hWnd, IDCANCEL_SETTINGS);

    CreateCtrl(0, L"Button", L"保存", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
        kDlgWidth - 116, kDlgHeight - 44, 92, 30, hWnd, IDOK_SETTINGS);
}

INT_PTR CALLBACK SettingsWindow::SettingsWndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_NOTIFY: {
        NMHDR* pnm = (NMHDR*)l;
        if (pnm && pnm->idFrom == IDC_TAB_MAIN && pnm->code == TCN_SELCHANGE) {
            ShowActiveTabPage();
            return 0;
        }
        break;
    }

    case WM_HSCROLL:
    case WM_VSCROLL: {
        HWND shortcutsPage = hTabPages[TAB_SHORTCUTS];
        if (!shortcutsPage) break;
        if ((HWND)l == GetDlgItem(shortcutsPage, IDC_BRIGHTNESS_STEPS)) {
            int pos = (int)SendMessageW((HWND)l, TBM_GETPOS, 0, 0);
            wchar_t label[16];
            swprintf_s(label, L"%d", pos);
            SetDlgItemTextW(shortcutsPage, IDC_BRIGHTNESS_STEPS_SPIN, label);
            return 0;
        }
        break;
    }

    case WM_COMMAND: {
        WORD id = LOWORD(w);
        WORD code = HIWORD(w);

        if (id == IDC_ABOUT_LINK && code == BN_CLICKED) {
            ShellExecuteW(h, L"open",
                L"https://github.com/LitteRabbit-37/Studio-Brightness-PlusPlus/releases",
                nullptr, nullptr, SW_SHOWNORMAL);
            return 0;
        }

        if (id == IDC_ENABLE_HOTKEYS && code == BN_CLICKED) {
            UpdateShortcutsControls(hTabPages[TAB_SHORTCUTS]);
            return 0;
        }

        if (id == IDC_RESET_SHORTCUTS && code == BN_CLICKED) {
            HWND page = hTabPages[TAB_SHORTCUTS];
            if (!page) return 0;
            CheckDlgButton(page, IDC_ENABLE_HOTKEYS, BST_UNCHECKED);
            SendDlgItemMessageW(page, IDC_HOTKEY_UP, HKM_SETHOTKEY, 0, 0);
            SendDlgItemMessageW(page, IDC_HOTKEY_DOWN, HKM_SETHOTKEY, 0, 0);
            if (HWND slider = GetDlgItem(page, IDC_BRIGHTNESS_STEPS))
                SendMessageW(slider, TBM_SETPOS, TRUE, kDefaultBrightnessSteps);
            wchar_t resetText[16];
            swprintf_s(resetText, L"%lu", kDefaultBrightnessSteps);
            SetDlgItemTextW(page, IDC_BRIGHTNESS_STEPS_SPIN, resetText);
            UpdateShortcutsControls(page);
            return 0;
        }

        if ((id == IDC_POWER_AUTOMATION_ENABLE || id == IDC_POWER_WAKE_ENABLE ||
            id == IDC_POWER_SLEEP_ENABLE || id == IDC_POWER_SLEEP_COUNTDOWN) &&
            code == BN_CLICKED) {
            UpdatePowerControls(hTabPages[TAB_POWER]);
            return 0;
        }

        if (id == IDOK_SETTINGS) {
            if (SaveSettingsFromTabs(h))
                Hide();
            return 0;
        }
        if (id == IDCANCEL_SETTINGS) {
            Hide();
            return 0;
        }
        break;
    }

    case WM_CLOSE:
        Hide();
        return 0;

    case WM_DESTROY:
        if (g_hUiFont) {
            DeleteObject(g_hUiFont);
            g_hUiFont = nullptr;
        }
        hWnd = nullptr;
        hTab = nullptr;
        for (int i = 0; i < 8; ++i) hTabPages[i] = nullptr;
        return 0;
    }

    return DefWindowProcW(h, m, w, l);
}
