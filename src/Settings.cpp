#include "Settings.h"
#include "Log.h"
#include <windows.h>
#include <string>
#include <algorithm>
#include <vector>
#include <commctrl.h>
#include <shellapi.h>
#include <cwctype>

AppSettings g_settings;

static const wchar_t* kRegKeyPath = L"Software\\StudioBrightnessPlusPlus";
static const wchar_t* kStartupKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* kTaskWakeName = L"StudioBrightnessPlusPlus.AutoWake";
static const wchar_t* kTaskSleepName = L"StudioBrightnessPlusPlus.AutoSleep";

// Helpers
static void SetRegDWORD(HKEY hKey, const wchar_t* name, DWORD value) {
    RegSetValueExW(hKey, name, 0, REG_DWORD, (BYTE*)&value, sizeof(DWORD));
}

static DWORD GetRegDWORD(HKEY hKey, const wchar_t* name, DWORD defValue) {
    DWORD val, size = sizeof(DWORD);
    if (RegQueryValueExW(hKey, name, nullptr, nullptr, (BYTE*)&val, &size) == ERROR_SUCCESS) {
        return val;
    }
    return defValue;
}

static void SetRegString(HKEY hKey, const wchar_t* name, const std::wstring& value) {
    RegSetValueExW(hKey, name, 0, REG_SZ, (const BYTE*)value.c_str(),
        (DWORD)((value.size() + 1) * sizeof(wchar_t)));
}

static std::wstring GetRegString(HKEY hKey, const wchar_t* name, const std::wstring& defValue) {
    DWORD type = 0;
    DWORD size = 0;
    if (RegQueryValueExW(hKey, name, nullptr, &type, nullptr, &size) != ERROR_SUCCESS || type != REG_SZ || size < sizeof(wchar_t))
        return defValue;

    std::vector<wchar_t> buffer(size / sizeof(wchar_t));
    if (RegQueryValueExW(hKey, name, nullptr, nullptr, (BYTE*)buffer.data(), &size) != ERROR_SUCCESS)
        return defValue;

    buffer.back() = L'\0';
    return std::wstring(buffer.data());
}

static bool ParseHHMM(const std::wstring& text, int& hour, int& minute) {
    if (text.size() != 5 || text[2] != L':')
        return false;
    if (!iswdigit(text[0]) || !iswdigit(text[1]) || !iswdigit(text[3]) || !iswdigit(text[4]))
        return false;
    hour = (text[0] - L'0') * 10 + (text[1] - L'0');
    minute = (text[3] - L'0') * 10 + (text[4] - L'0');
    return hour >= 0 && hour <= 23 && minute >= 0 && minute <= 59;
}

static std::wstring EscapeForPSSingleQuoted(const std::wstring& text) {
    std::wstring out;
    out.reserve(text.size() + 8);
    for (wchar_t ch : text) {
        if (ch == L'\'')
            out += L"''";
        else
            out += ch;
    }
    return out;
}

static bool RunCommandHidden(const std::wstring& commandLine, DWORD timeoutMs, std::wstring* err) {
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi{};

    std::vector<wchar_t> cmd(commandLine.begin(), commandLine.end());
    cmd.push_back(L'\0');

    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        if (err) {
            wchar_t buf[128];
            swprintf_s(buf, L"CreateProcessW failed: %lu", GetLastError());
            *err = buf;
        }
        return false;
    }

    DWORD waitRc = WaitForSingleObject(pi.hProcess, timeoutMs);
    if (waitRc != WAIT_OBJECT_0) {
        TerminateProcess(pi.hProcess, 1);
        if (err) *err = L"Command timeout";
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return false;
    }

    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    if (exitCode != 0) {
        if (err) {
            wchar_t buf[64];
            swprintf_s(buf, L"Command exited with code %lu", exitCode);
            *err = buf;
        }
        return false;
    }
    return true;
}

static bool RunPowerShell(const std::wstring& script, std::wstring* err) {
    std::wstring cmd = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -Command \"";
    cmd += script;
    cmd += L"\"";
    return RunCommandHidden(cmd, 30000, err);
}

void AppSettings::Load() {
    HKEY hKey;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegKeyPath, 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        autoAdjustEnabled.store(GetRegDWORD(hKey, L"AutoBrightnessEnabled", 1) != 0);
        showOSD = (GetRegDWORD(hKey, L"ShowOSD", 1) != 0); // Default to True
        runAtStartup = (GetRegDWORD(hKey, L"RunAtStartup", 0) != 0);
        enableCustomHotkeys = (GetRegDWORD(hKey, L"CustomHotkeysEnabled", 0) != 0);
        
        hkUp.mods = GetRegDWORD(hKey, L"HotkeyUpMods", 0);
        hkUp.vk   = GetRegDWORD(hKey, L"HotkeyUpVK", 0);
        
        hkDown.mods = GetRegDWORD(hKey, L"HotkeyDownMods", 0);
        hkDown.vk   = GetRegDWORD(hKey, L"HotkeyDownVK", 0);
        
        DWORD steps = kDefaultBrightnessSteps;
        DWORD stepsType = 0;
        DWORD stepsSize = sizeof(DWORD);
        DWORD stepsRaw = 0;
        if (RegQueryValueExW(hKey, L"BrightnessSteps", nullptr, &stepsType, (BYTE*)&stepsRaw, &stepsSize) == ERROR_SUCCESS &&
            stepsType == REG_DWORD && stepsSize == sizeof(DWORD)) {
            // Migrate legacy default 10 -> new default 16.
            steps = (stepsRaw == 10) ? kDefaultBrightnessSteps : stepsRaw;
        }
        brightnessSteps = std::clamp(steps, kMinBrightnessSteps, kMaxBrightnessSteps);

        linkedMode = (GetRegDWORD(hKey, L"LinkedMode", 1) != 0);
        activeDisplayIndex = GetRegDWORD(hKey, L"ActiveDisplayIndex", 0);

        powerAutomationEnabled = (GetRegDWORD(hKey, L"PowerAutomationEnabled", powerAutomationEnabled ? 1 : 0) != 0);
        autoWakeEnabled = (GetRegDWORD(hKey, L"AutoWakeEnabled", autoWakeEnabled ? 1 : 0) != 0);
        autoSleepEnabled = (GetRegDWORD(hKey, L"AutoSleepEnabled", autoSleepEnabled ? 1 : 0) != 0);
        sleepCountdownEnabled = (GetRegDWORD(hKey, L"SleepCountdownEnabled", sleepCountdownEnabled ? 1 : 0) != 0);
        sleepCountdownSec = std::max<ULONG>(5, GetRegDWORD(hKey, L"SleepCountdownSec", sleepCountdownSec));

        autoWakeTime = GetRegString(hKey, L"AutoWakeTime", autoWakeTime);
        autoSleepTime = GetRegString(hKey, L"AutoSleepTime", autoSleepTime);

        int h = 0, m = 0;
        if (!ParseHHMM(autoWakeTime, h, m)) autoWakeTime = L"07:00";
        if (!ParseHHMM(autoSleepTime, h, m)) autoSleepTime = L"23:30";

        RegCloseKey(hKey);
    }
}

void AppSettings::Save() {
    HKEY hKey;
    DWORD disp;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegKeyPath, 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, &disp) == ERROR_SUCCESS) {
        SetRegDWORD(hKey, L"AutoBrightnessEnabled", autoAdjustEnabled.load() ? 1 : 0);
        SetRegDWORD(hKey, L"ShowOSD", showOSD ? 1 : 0);
        SetRegDWORD(hKey, L"CustomHotkeysEnabled", enableCustomHotkeys ? 1 : 0);
        SetRegDWORD(hKey, L"RunAtStartup", runAtStartup ? 1 : 0);
        
        SetRegDWORD(hKey, L"HotkeyUpMods", hkUp.mods);
        SetRegDWORD(hKey, L"HotkeyUpVK", hkUp.vk);
        
        SetRegDWORD(hKey, L"HotkeyDownMods", hkDown.mods);
        SetRegDWORD(hKey, L"HotkeyDownVK", hkDown.vk);
        
        SetRegDWORD(hKey, L"BrightnessSteps", brightnessSteps);

        SetRegDWORD(hKey, L"LinkedMode", linkedMode ? 1 : 0);
        SetRegDWORD(hKey, L"ActiveDisplayIndex", activeDisplayIndex);

        SetRegDWORD(hKey, L"PowerAutomationEnabled", powerAutomationEnabled ? 1 : 0);
        SetRegDWORD(hKey, L"AutoWakeEnabled", autoWakeEnabled ? 1 : 0);
        SetRegDWORD(hKey, L"AutoSleepEnabled", autoSleepEnabled ? 1 : 0);
        SetRegDWORD(hKey, L"SleepCountdownEnabled", sleepCountdownEnabled ? 1 : 0);
        SetRegDWORD(hKey, L"SleepCountdownSec", sleepCountdownSec);
        SetRegString(hKey, L"AutoWakeTime", autoWakeTime);
        SetRegString(hKey, L"AutoSleepTime", autoSleepTime);

        RegCloseKey(hKey);
    }
}

bool AppSettings::IsStartupEnabled() {
    HKEY hKey;
    bool enabled = false;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kStartupKey, 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        wchar_t value[MAX_PATH];
        DWORD   size = sizeof(value);
        enabled = (RegQueryValueExW(hKey, L"StudioBrightnessPlusPlus", nullptr, nullptr, (BYTE*)value, &size) == ERROR_SUCCESS);
        RegCloseKey(hKey);
    }
    return enabled;
}

void AppSettings::SetStartup(bool enable) {
    HKEY hKey;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kStartupKey, 0, KEY_WRITE, &hKey) == ERROR_SUCCESS) {
        if (enable) {
            wchar_t exePath[MAX_PATH];
            GetModuleFileNameW(nullptr, exePath, MAX_PATH);
            RegSetValueExW(hKey, L"StudioBrightnessPlusPlus", 0, REG_SZ, (BYTE*)exePath, (DWORD)((wcslen(exePath) + 1) * sizeof(wchar_t)));
        } else {
            RegDeleteValueW(hKey, L"StudioBrightnessPlusPlus");
        }
        RegCloseKey(hKey);
    }
}

bool AppSettings::SyncPowerAutomationTasks(std::wstring* err) const {
    int hour = 0, minute = 0;
    if (!ParseHHMM(autoWakeTime, hour, minute)) {
        if (err) *err = L"Invalid wake time format. Expected HH:mm.";
        return false;
    }
    if (!ParseHHMM(autoSleepTime, hour, minute)) {
        if (err) *err = L"Invalid sleep time format. Expected HH:mm.";
        return false;
    }

    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring exeEscaped = EscapeForPSSingleQuoted(exePath);
    std::wstring wakeEscaped = EscapeForPSSingleQuoted(autoWakeTime);
    std::wstring sleepEscaped = EscapeForPSSingleQuoted(autoSleepTime);

    std::wstring script;
    script += L"$ErrorActionPreference='Stop';";
    script += L"$wakeName='" + std::wstring(kTaskWakeName) + L"';";
    script += L"$sleepName='" + std::wstring(kTaskSleepName) + L"';";
    script += L"Unregister-ScheduledTask -TaskName $wakeName -Confirm:$false -ErrorAction SilentlyContinue | Out-Null;";
    script += L"Unregister-ScheduledTask -TaskName $sleepName -Confirm:$false -ErrorAction SilentlyContinue | Out-Null;";

    if (powerAutomationEnabled && autoWakeEnabled) {
        script += L"$wakeAction=New-ScheduledTaskAction -Execute 'cmd.exe' -Argument '/c exit';";
        script += L"$wakeTrigger=New-ScheduledTaskTrigger -Daily -At '" + wakeEscaped + L"';";
        script += L"$wakeSettings=New-ScheduledTaskSettingsSet -WakeToRun -StartWhenAvailable;";
        script += L"Register-ScheduledTask -TaskName $wakeName -Action $wakeAction -Trigger $wakeTrigger -Settings $wakeSettings -Force | Out-Null;";
    }

    if (powerAutomationEnabled && autoSleepEnabled) {
        script += L"$sleepAction=New-ScheduledTaskAction -Execute '" + exeEscaped + L"' -Argument '--run-auto-sleep';";
        script += L"$sleepTrigger=New-ScheduledTaskTrigger -Daily -At '" + sleepEscaped + L"';";
        script += L"$sleepSettings=New-ScheduledTaskSettingsSet -StartWhenAvailable;";
        script += L"Register-ScheduledTask -TaskName $sleepName -Action $sleepAction -Trigger $sleepTrigger -Settings $sleepSettings -Force | Out-Null;";
    }

    std::wstring cmdErr;
    if (!RunPowerShell(script, &cmdErr)) {
        if (err) *err = cmdErr;
        Log::Warn(L"Power automation sync failed: %s", cmdErr.c_str());
        return false;
    }

    Log::Info(L"Power automation synced (enabled=%d wake=%d sleep=%d wakeAt=%s sleepAt=%s)",
        powerAutomationEnabled ? 1 : 0, autoWakeEnabled ? 1 : 0, autoSleepEnabled ? 1 : 0,
        autoWakeTime.c_str(), autoSleepTime.c_str());
    return true;
}

struct SleepDialogCtx {
    int timeoutSec;
    int lastRemain;
    std::wstring content;
};

static HRESULT CALLBACK SleepDialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM, LONG_PTR lpRefData) {
    SleepDialogCtx* ctx = (SleepDialogCtx*)lpRefData;
    if (!ctx) return S_OK;

    if (msg == TDN_TIMER) {
        int elapsedMs = (int)wParam;
        int remain = ctx->timeoutSec - (elapsedMs / 1000);
        if (remain <= 0) {
            SendMessageW(hwnd, TDM_CLICK_BUTTON, IDYES, 0);
            return S_OK;
        }
        if (remain != ctx->lastRemain) {
            ctx->lastRemain = remain;
            wchar_t buf[128];
            swprintf_s(buf, L"系统将在 %d 秒后自动进入睡眠。", remain);
            ctx->content = buf;
            SendMessageW(hwnd, TDM_SET_ELEMENT_TEXT, TDE_CONTENT, (LPARAM)ctx->content.c_str());
        }
    }
    return S_OK;
}

static bool ShowSleepCountdownDialog(int countdownSec) {
    if (countdownSec <= 0) return true;

    SleepDialogCtx ctx{};
    ctx.timeoutSec = countdownSec;
    ctx.lastRemain = -1;

    wchar_t initial[128];
    swprintf_s(initial, L"系统将在 %d 秒后自动进入睡眠。", countdownSec);
    ctx.content = initial;

    TASKDIALOG_BUTTON btns[] = {
        { IDYES, L"立即睡眠" },
        { IDCANCEL, L"取消" }
    };

    TASKDIALOGCONFIG cfg{};
    cfg.cbSize = sizeof(cfg);
    cfg.hInstance = GetModuleHandle(nullptr);
    cfg.pszWindowTitle = L"Studio Brightness ++";
    cfg.pszMainInstruction = L"计划睡眠提醒";
    cfg.pszContent = ctx.content.c_str();
    cfg.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_CALLBACK_TIMER | TDF_POSITION_RELATIVE_TO_WINDOW;
    cfg.cButtons = ARRAYSIZE(btns);
    cfg.pButtons = btns;
    cfg.nDefaultButton = IDCANCEL;
    cfg.pfCallback = SleepDialogProc;
    cfg.lpCallbackData = (LONG_PTR)&ctx;

    int pressed = IDCANCEL;
    HRESULT hr = TaskDialogIndirect(&cfg, &pressed, nullptr, nullptr);
    if (FAILED(hr)) {
        int rc = MessageBoxW(nullptr, L"系统将根据计划进入睡眠。是否立即执行？", L"Studio Brightness ++", MB_ICONQUESTION | MB_OKCANCEL | MB_TOPMOST);
        return rc == IDOK;
    }
    return pressed == IDYES;
}

static bool EnterSleepNow() {
    using SetSuspendStateFn = BOOLEAN(WINAPI*)(BOOLEAN, BOOLEAN, BOOLEAN);

    HMODULE hPowrProf = LoadLibraryW(L"PowrProf.dll");
    if (hPowrProf) {
        auto fn = (SetSuspendStateFn)GetProcAddress(hPowrProf, "SetSuspendState");
        if (fn && fn(FALSE, TRUE, FALSE)) {
            FreeLibrary(hPowrProf);
            return true;
        }
        FreeLibrary(hPowrProf);
    }

    HINSTANCE rc = ShellExecuteW(nullptr, L"open", L"rundll32.exe", L"powrprof.dll,SetSuspendState 0,1,0", nullptr, SW_HIDE);
    return (UINT_PTR)rc > 32;
}

int RunScheduledSleepFlow() {
    if (!g_settings.powerAutomationEnabled || !g_settings.autoSleepEnabled) {
        Log::Info(L"Scheduled sleep skipped because power automation or sleep is disabled.");
        return 0;
    }

    ULONG countdown = g_settings.sleepCountdownEnabled ? std::max<ULONG>(5, g_settings.sleepCountdownSec) : 0;
    if (!ShowSleepCountdownDialog((int)countdown)) {
        Log::Info(L"Scheduled sleep was canceled by user.");
        return 0;
    }

    if (EnterSleepNow()) {
        Log::Info(L"Scheduled sleep command executed.");
        return 0;
    }

    Log::Error(L"Scheduled sleep command failed.");
    MessageBoxW(nullptr, L"自动睡眠执行失败。请检查系统电源策略或权限设置。", L"Studio Brightness ++", MB_ICONERROR | MB_TOPMOST);
    return 1;
}
