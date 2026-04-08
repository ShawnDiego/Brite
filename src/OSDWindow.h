#pragma once
#include <windows.h>

class OSDWindow {
public:
    static void Show(int currentLevel, int maxLevel);
    static void Hide();

private:
    static void Create();
    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    static void Draw();
    static void AdvanceAnimation();

    static HWND   hWnd;
    static int     m_currentLevel;
    static int     m_maxLevel;
    static int     m_posX;
    static int     m_posY;

    // Animation state
    static double  m_alpha;
    static double  m_scale;
    static bool    m_visible;

    // Animation timing
    static DWORD   m_animStartTime;
    static bool    m_animPhase;   // true = fading in, false = fading out
    static UINT_PTR m_animTimerId;

    static const wchar_t* kClassName;
    static const int kWidth  = 200;
    static const int kHeight = 200;
    static const UINT kAnimId_Anim = 1;
    static const UINT kAnimInterval = 16;   // ~60fps
    static const UINT kFadeInDuration = 200;
    static const UINT kHoldDuration = 2000;
    static const UINT kFadeOutDuration = 150;
};
