#pragma once
#include <windows.h>
#include <atomic>
#include <string>

// Brightness step constraints (also used by Options dialog)
constexpr ULONG kDefaultBrightnessSteps = 16;
constexpr ULONG kMinBrightnessSteps     = 10;
constexpr ULONG kMaxBrightnessSteps     = 50;

// Custom hotkeys structure
struct HotkeySpec {
    UINT mods;
    UINT vk;
};

struct AppSettings {
    // Core Brightness Logic
    std::atomic<bool> autoAdjustEnabled{true};
    ULONG             brightnessSteps{kDefaultBrightnessSteps};

    // User Interface
    bool showOSD{true};
    bool runAtStartup{false};

    // Power automation
    bool         powerAutomationEnabled{false};
    bool         autoWakeEnabled{true};
    bool         autoSleepEnabled{true};
    std::wstring autoWakeTime{L"07:00"};
    std::wstring autoSleepTime{L"23:30"};
    bool         sleepCountdownEnabled{true};
    ULONG        sleepCountdownSec{60};

    // Multi-display
    bool  linkedMode{true};
    ULONG activeDisplayIndex{0};

    // Input / Hotkeys
    bool       enableCustomHotkeys{false};
    HotkeySpec hkUp{0, 0};
    HotkeySpec hkDown{0, 0};

    // Methods
    void Load();
    void Save();
    bool IsStartupEnabled();
    void SetStartup(bool enable);
    bool SyncPowerAutomationTasks(std::wstring* err = nullptr) const;
};

// Invoked by scheduled task action: exe --run-auto-sleep
int RunScheduledSleepFlow();

// Global accessor
extern AppSettings g_settings;
