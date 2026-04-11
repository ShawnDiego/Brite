#pragma once
#include <windows.h>

class OSDWindow {
public:
    static void Show(int currentLevel, int maxLevel);
    static void Hide();

private:
    enum class AnimStage {
        FadeIn,
        Hold,
        FadeOut
    };

    static void Create();
    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    static void Draw();
    static void AdvanceAnimation();
    static void RepositionToScreenCenter();
    static void StartAnimationTimer();
    static void StopAnimationTimer();
    static int ClampPercent();

    static HWND hWnd;
    static int m_currentLevel;
    static int m_maxLevel;
    static int m_posX;
    static int m_posY;

    // Animation state
    static double m_alpha;
    static double m_scale;
    static bool m_visible;
    static DWORD m_stageStartTime;
    static AnimStage m_stage;

    static const wchar_t* kClassName;
    static const int kWidth  = 232;
    static const int kHeight = 232;
    static const UINT kAnimId = 1;
    static const UINT kAnimInterval = 16;   // ~60fps
    static const UINT kFadeInDuration = 120;
    static const UINT kHoldDuration = 850;
    static const UINT kFadeOutDuration = 160;
};
