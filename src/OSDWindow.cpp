#include "OSDWindow.h"
#include <gdiplus.h>
#include <algorithm>
#include <cmath>

// Undefine Windows macros that conflict with std::min/std::max
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif
#ifdef LineCap
#undef LineCap
#endif

using namespace Gdiplus;

HWND   OSDWindow::hWnd = nullptr;
int     OSDWindow::m_currentLevel = 0;
int     OSDWindow::m_maxLevel = 100;
int     OSDWindow::m_posX = 0;
int     OSDWindow::m_posY = 0;
double  OSDWindow::m_alpha = 0.0;
double  OSDWindow::m_scale = 0.8;
bool    OSDWindow::m_visible = false;
DWORD   OSDWindow::m_animStartTime = 0;
bool    OSDWindow::m_animPhase = true;  // true = fade in, false = fade out
UINT_PTR OSDWindow::m_animTimerId = 0;

const wchar_t* OSDWindow::kClassName = L"StudioBrightnessOSD_v2";

// Easing: cubic ease-out
static double EaseOutCubic(double t) {
    return 1.0 - std::pow(1.0 - t, 3.0);
}

// Easing: cubic ease-in
static double EaseInCubic(double t) {
    return t * t * t;
}

void OSDWindow::Create() {
    WNDCLASSEXW wc = { sizeof(WNDCLASSEXW) };
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = GetModuleHandle(nullptr);
    wc.lpszClassName = kClassName;
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);

    hWnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
        kClassName, L"",
        WS_POPUP,
        0, 0, kWidth, kHeight,
        nullptr, nullptr, wc.hInstance, nullptr
    );
}

void OSDWindow::Show(int current, int max) {
    if (!hWnd) Create();
    if (!hWnd) {
        OutputDebugStringW(L"OSDWindow: Create failed!\n");
        return;
    }

    OutputDebugStringW(L"OSDWindow::Show called\n");

    // Kill any existing animation timer
    if (m_animTimerId) {
        KillTimer(nullptr, m_animTimerId);
        m_animTimerId = 0;
    }

    m_currentLevel = current;
    m_maxLevel = max;

    // Position on monitor containing cursor
    POINT cursorPt;
    GetCursorPos(&cursorPt);
    HMONITOR hMon = MonitorFromPoint(cursorPt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(mi) };
    if (GetMonitorInfo(hMon, &mi)) {
        m_posX = mi.rcMonitor.left + (mi.rcMonitor.right - mi.rcMonitor.left - kWidth) / 2;
        m_posY = mi.rcMonitor.top + (mi.rcMonitor.bottom - mi.rcMonitor.top - kHeight) / 2;
    }

    // Start fade-in animation
    m_animPhase = true;
    m_animStartTime = GetTickCount();
    m_animTimerId = SetTimer(nullptr, kAnimId_Anim, kAnimInterval, nullptr);

    ShowWindow(hWnd, SW_SHOW);
    SetWindowPos(hWnd, HWND_TOPMOST, m_posX, m_posY, kWidth, kHeight, SWP_NOACTIVATE | SWP_NOZORDER);
    m_visible = true;
    Draw();  // Draw first frame immediately
}

void OSDWindow::Hide() {
    if (!hWnd) return;

    if (m_animTimerId) {
        KillTimer(nullptr, m_animTimerId);
        m_animTimerId = 0;
    }
    ShowWindow(hWnd, SW_HIDE);
    m_visible = false;
}

void OSDWindow::AdvanceAnimation() {
    DWORD elapsed = GetTickCount() - m_animStartTime;

    if (m_animPhase) {
        // Fading in
        double t = std::min(1.0, (double)elapsed / kFadeInDuration);
        m_alpha = EaseOutCubic(t);
        m_scale = 0.8 + 0.2 * EaseOutCubic(t);

        if (elapsed >= kFadeInDuration) {
            KillTimer(nullptr, m_animTimerId);
            m_animTimerId = 0;
            m_alpha = 1.0;
            m_scale = 1.0;
            Draw();

            // Start hold timer, then fade out
            m_animPhase = false;
            m_animStartTime = GetTickCount();
            m_animTimerId = SetTimer(nullptr, kAnimId_Anim, kAnimInterval, nullptr);
        }
    } else {
        // Fading out
        double t = std::min(1.0, (double)elapsed / kFadeOutDuration);
        m_alpha = 1.0 - EaseInCubic(t);
        m_scale = 1.0 - 0.2 * EaseInCubic(t);

        if (elapsed >= kFadeOutDuration) {
            KillTimer(nullptr, m_animTimerId);
            m_animTimerId = 0;
            Hide();
            return;
        }
    }

    Draw();
}

void OSDWindow::Draw() {
    if (!hWnd) return;

    Bitmap bitmap(kWidth, kHeight, PixelFormat32bppARGB);
    Graphics g(&bitmap);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.Clear(Color(0, 0, 0, 0));

    // Scaled dimensions centered
    int scaledW = (int)(kWidth * m_scale);
    int scaledH = (int)(kHeight * m_scale);
    int ox = (kWidth - scaledW) / 2;
    int oy = (kHeight - scaledH) / 2;

    // Background
    Rect bg(ox, oy, scaledW, scaledH);
    int cr = (int)(16 * m_scale);
    GraphicsPath bgPath;
    bgPath.AddArc(bg.X, bg.Y, cr*2, cr*2, 180, 90);
    bgPath.AddArc(bg.X + bg.Width - cr*2, bg.Y, cr*2, cr*2, 270, 90);
    bgPath.AddArc(bg.X + bg.Width - cr*2, bg.Y + bg.Height - cr*2, cr*2, cr*2, 0, 90);
    bgPath.AddArc(bg.X, bg.Y + bg.Height - cr*2, cr*2, cr*2, 90, 90);
    bgPath.CloseFigure();

    Color bgCol((BYTE)(255 * m_alpha), 26, 26, 26);
    SolidBrush bgBrush(bgCol);
    g.FillPath(&bgBrush, &bgPath);

    // Sun icon
    int cx = kWidth / 2;
    int cy = (int)(55 * m_scale);
    int sunR = (int)(22 * m_scale);
    int rayOff = (int)(28 * m_scale);
    int rayLen = (int)(10 * m_scale);
    int rayW = (int)(3 * m_scale);

    Color sunCol((BYTE)(255 * m_alpha), 255, 255, 255);
    Color rayCol((BYTE)(200 * m_alpha), 255, 200, 100);

    Pen rayPen(rayCol, (REAL)rayW);
    rayPen.SetLineCap(Gdiplus::LineCapRound, Gdiplus::LineCapRound, Gdiplus::DashCapRound);
    for (int i = 0; i < 8; ++i) {
        double a = i * 3.14159265358979 / 4.0;
        int x1 = cx + (int)(std::cos(a) * rayOff);
        int y1 = cy + (int)(std::sin(a) * rayOff);
        int x2 = cx + (int)(std::cos(a) * (rayOff + rayLen));
        int y2 = cy + (int)(std::sin(a) * (rayOff + rayLen));
        g.DrawLine(&rayPen, x1, y1, x2, y2);
    }

    SolidBrush sunBrush(sunCol);
    g.FillEllipse(&sunBrush, cx - sunR, cy - sunR, sunR * 2, sunR * 2);

    // Percentage text
    int pct = (int)((float)m_currentLevel / (float)m_maxLevel * 100.0f + 0.5f);
    pct = std::clamp(pct, 0, 100);

    wchar_t text[8];
    swprintf_s(text, L"%d%%", pct);

    FontFamily ff(L"Segoe UI");
    int fs = (int)(36 * m_scale);
    Font f(&ff, (REAL)fs, FontStyleBold, UnitPixel);

    Color txtCol((BYTE)(255 * m_alpha), 255, 255, 255);
    SolidBrush txtBrush(txtCol);
    StringFormat sf;
    sf.SetAlignment(StringAlignmentCenter);
    sf.SetLineAlignment(StringAlignmentCenter);
    RectF txtRect(0, (REAL)(kHeight / 2 - 10), (REAL)kWidth, (REAL)(fs + 10));
    g.DrawString(text, -1, &f, txtRect, &sf, &txtBrush);

    // Progress bar
    int pad = (int)(30 * m_scale);
    int maxW = kWidth - pad * 2;
    int barH = (int)(6 * m_scale);
    int barY = (int)(145 * m_scale);

    Color trkCol((BYTE)(80 * m_alpha), 255, 255, 255);
    SolidBrush trkBrush(trkCol);
    g.FillRectangle(&trkBrush, pad, barY, maxW, barH);

    int fillW = (int)(maxW * pct / 100.0f);
    if (fillW > 0) {
        Color fillCol((BYTE)(255 * m_alpha), 255, 255, 255);
        SolidBrush fillBrush(fillCol);
        g.FillRectangle(&fillBrush, pad, barY, fillW, barH);
    }

    // Update layered window
    HDC sdc = GetDC(NULL);
    HDC mdc = CreateCompatibleDC(sdc);
    HBITMAP hbmp;
    bitmap.GetHBITMAP(Color(0, 0, 0, 0), &hbmp);
    HBITMAP old = (HBITMAP)SelectObject(mdc, hbmp);

    SIZE size = { kWidth, kHeight };
    POINT src = { 0, 0 };
    POINT dst = { m_posX, m_posY };

    BLENDFUNCTION blend = { 0 };
    blend.BlendOp = AC_SRC_OVER;
    blend.SourceConstantAlpha = 255;
    blend.AlphaFormat = AC_SRC_ALPHA;

    UpdateLayeredWindow(hWnd, sdc, &dst, &size, mdc, &src, 0, &blend, ULW_ALPHA);

    SelectObject(mdc, old);
    DeleteObject(hbmp);
    DeleteDC(mdc);
    ReleaseDC(NULL, sdc);
}

LRESULT CALLBACK OSDWindow::WndProc(HWND h, UINT m, WPARAM w, LPARAM) {
    if (m == WM_TIMER && w == kAnimId_Anim) {
        AdvanceAnimation();
        return 0;
    }
    return DefWindowProc(h, m, w, 0);
}
