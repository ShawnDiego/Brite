#pragma once
#include <windows.h>

class SettingsWindow {
public:
    static void Show();
    static void Hide();

    static HWND   hWnd;
    static HWND   hTab;
    static HWND   hTabPages[8];

private:
    static void Create();
    static INT_PTR CALLBACK SettingsWndProc(HWND, UINT, WPARAM, LPARAM);

    static const wchar_t* kClassName;
    static const int kDlgWidth  = 560;
    static const int kDlgHeight = 430;
};
