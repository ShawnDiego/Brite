#pragma once
#include <windows.h>

class SettingsWindow {
public:
    static void Show();
    static void Hide();

    static HWND   hWnd;
    static HWND   hTab;
    static HWND   hTabPages[3];  // General, Shortcuts, About

private:
    static void Create();
    static void PopulateTab(HWND tab);
    static void SaveAllSettings();
    static INT_PTR CALLBACK TabDlgProc(HWND, UINT, WPARAM, LPARAM);
    static INT_PTR CALLBACK SettingsProc(HWND, UINT, WPARAM, LPARAM);
    static INT_PTR CALLBACK SettingsWndProc(HWND, UINT, WPARAM, LPARAM);

    static const wchar_t* kClassName;
    static const int kDlgWidth  = 420;
    static const int kDlgHeight = 340;
};
