#include "OSDWindow.h"
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <cwchar>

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

HWND OSDWindow::hWnd = nullptr;
int OSDWindow::m_currentLevel = 0;
int OSDWindow::m_maxLevel = 1;
int OSDWindow::m_posX = 0;
int OSDWindow::m_posY = 0;
double OSDWindow::m_alpha = 0.0;
double OSDWindow::m_scale = 0.93;
bool OSDWindow::m_visible = false;
DWORD OSDWindow::m_stageStartTime = 0;
OSDWindow::AnimStage OSDWindow::m_stage = OSDWindow::AnimStage::FadeIn;

const wchar_t* OSDWindow::kClassName = L"StudioBrightnessOSD_v4";

static double EaseOutCubic(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return 1.0 - std::pow(1.0 - t, 3.0);
}

static double EaseInCubic(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return t * t * t;
}

static void BuildRoundedRectPath(GraphicsPath& path, const RectF& r, REAL radius) {
    REAL d = radius * 2.0f;
    path.Reset();
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.GetRight() - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.GetBottom() - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

static void DrawSunIcon(Graphics& g, int cx, int cy, REAL uiScale, BYTE alpha) {
    REAL coreRadius = 19.0f * uiScale;
    REAL rayInner   = 29.0f * uiScale;
    REAL rayOuter   = 42.0f * uiScale;
    REAL rayWidth   = std::max(2.0f, 2.6f * uiScale);

    Pen rayPen(Color(alpha, 255, 255, 255), rayWidth);
    rayPen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);

    for (int i = 0; i < 8; ++i) {
        REAL a = static_cast<REAL>(i) * static_cast<REAL>(3.14159265358979323846 / 4.0);
        REAL x1 = static_cast<REAL>(cx) + std::cos(a) * rayInner;
        REAL y1 = static_cast<REAL>(cy) + std::sin(a) * rayInner;
        REAL x2 = static_cast<REAL>(cx) + std::cos(a) * rayOuter;
        REAL y2 = static_cast<REAL>(cy) + std::sin(a) * rayOuter;
        g.DrawLine(&rayPen, x1, y1, x2, y2);
    }

    SolidBrush coreBrush(Color(alpha, 255, 255, 255));
    g.FillEllipse(&coreBrush, static_cast<REAL>(cx) - coreRadius, static_cast<REAL>(cy) - coreRadius,
                  coreRadius * 2.0f, coreRadius * 2.0f);

    // Subtle inner cutout to soften the icon.
    SolidBrush cutout(Color(static_cast<BYTE>(alpha * 0.22f), 22, 22, 22));
    REAL cutR = coreRadius * 0.42f;
    g.FillEllipse(&cutout, static_cast<REAL>(cx) - cutR, static_cast<REAL>(cy) - cutR, cutR * 2.0f, cutR * 2.0f);
}

static void DrawBrightnessBars(Graphics& g, int pct, int width, REAL uiScale, BYTE alpha) {
    constexpr int kSegments = 16;
    int lit = static_cast<int>(std::lround((pct / 100.0) * kSegments));
    lit = std::clamp(lit, 0, kSegments);

    REAL trackWidth = 126.0f * uiScale;
    REAL trackY = 124.0f * uiScale;
    REAL trackH = 12.0f * uiScale;
    REAL gap = 2.0f * uiScale;
    REAL segmentW = (trackWidth - (kSegments - 1) * gap) / kSegments;
    REAL x = (width - trackWidth) / 2.0f;
    REAL radius = std::min(segmentW, trackH) / 2.0f;

    for (int i = 0; i < kSegments; ++i) {
        BYTE segAlpha = static_cast<BYTE>(i < lit
                                              ? alpha
                                              : std::max(36, static_cast<int>(alpha * 0.32)));
        Color segColor(segAlpha, 255, 255, 255);
        SolidBrush segBrush(segColor);
        RectF segRect(x, trackY, segmentW, trackH);
        GraphicsPath segPath(FillModeAlternate);
        BuildRoundedRectPath(segPath, segRect, radius);
        g.FillPath(&segBrush, &segPath);
        x += segmentW + gap;
    }
}

void OSDWindow::Create() {
    WNDCLASSEXW wc = { sizeof(WNDCLASSEXW) };
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = GetModuleHandle(nullptr);
    wc.lpszClassName = kClassName;
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;

    if (!RegisterClassExW(&wc)) {
        DWORD err = GetLastError();
        if (err != ERROR_CLASS_ALREADY_EXISTS)
            return;
    }

    hWnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kClassName, L"",
        WS_POPUP,
        0, 0, kWidth, kHeight,
        nullptr, nullptr, wc.hInstance, nullptr
    );
}

void OSDWindow::RepositionToScreenCenter() {
    POINT pt{};
    GetCursorPos(&pt);

    MONITORINFO mi{sizeof(mi)};
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    if (GetMonitorInfoW(mon, &mi)) {
        int w = mi.rcWork.right - mi.rcWork.left;
        int h = mi.rcWork.bottom - mi.rcWork.top;
        m_posX = mi.rcWork.left + (w - kWidth) / 2;
        m_posY = mi.rcWork.top + (h - kHeight) / 2;
    } else {
        m_posX = (GetSystemMetrics(SM_CXSCREEN) - kWidth) / 2;
        m_posY = (GetSystemMetrics(SM_CYSCREEN) - kHeight) / 2;
    }
}

void OSDWindow::StartAnimationTimer() {
    if (!hWnd) return;
    SetTimer(hWnd, kAnimId, kAnimInterval, nullptr);
}

void OSDWindow::StopAnimationTimer() {
    if (!hWnd) return;
    KillTimer(hWnd, kAnimId);
}

int OSDWindow::ClampPercent() {
    if (m_maxLevel <= 0) return 0;
    double pct = (static_cast<double>(m_currentLevel) / static_cast<double>(m_maxLevel)) * 100.0;
    return std::clamp(static_cast<int>(std::lround(pct)), 0, 100);
}

void OSDWindow::Show(int current, int max) {
    if (!hWnd) Create();
    if (!hWnd) return;

    m_currentLevel = std::max(0, current);
    m_maxLevel = std::max(1, max);
    // Keep first frame slightly visible in case timer ticks are delayed.
    m_alpha = 0.12;
    m_scale = 0.93;
    m_visible = true;
    m_stage = AnimStage::FadeIn;
    m_stageStartTime = GetTickCount();

    RepositionToScreenCenter();
    StopAnimationTimer();
    StartAnimationTimer();

    ShowWindow(hWnd, SW_SHOWNOACTIVATE);
    SetWindowPos(hWnd, HWND_TOPMOST, m_posX, m_posY, kWidth, kHeight,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    Draw();
}

void OSDWindow::Hide() {
    if (!hWnd) return;
    StopAnimationTimer();
    if (m_visible)
        ShowWindow(hWnd, SW_HIDE);
    m_visible = false;
}

void OSDWindow::AdvanceAnimation() {
    if (!hWnd || !m_visible) return;
    DWORD now = GetTickCount();
    DWORD elapsed = now - m_stageStartTime;

    switch (m_stage) {
    case AnimStage::FadeIn: {
        double t = static_cast<double>(elapsed) / static_cast<double>(kFadeInDuration);
        double e = EaseOutCubic(t);
        m_alpha = e;
        m_scale = 0.93 + 0.07 * e;

        if (elapsed >= kFadeInDuration) {
            m_stage = AnimStage::Hold;
            m_stageStartTime = now;
            m_alpha = 1.0;
            m_scale = 1.0;
        }
        break;
    }
    case AnimStage::Hold:
        m_alpha = 1.0;
        m_scale = 1.0;
        if (elapsed >= kHoldDuration) {
            m_stage = AnimStage::FadeOut;
            m_stageStartTime = now;
        }
        break;
    case AnimStage::FadeOut: {
        double t = static_cast<double>(elapsed) / static_cast<double>(kFadeOutDuration);
        double e = EaseInCubic(t);
        m_alpha = 1.0 - e;
        m_scale = 1.0 - 0.03 * e;

        if (elapsed >= kFadeOutDuration) {
            Hide();
            return;
        }
        break;
    }
    }

    Draw();
}

void OSDWindow::Draw() {
    if (!hWnd || !m_visible) return;

    HDC sdc = GetDC(nullptr);
    if (!sdc) return;

    HDC mdc = CreateCompatibleDC(sdc);
    if (!mdc) {
        ReleaseDC(nullptr, sdc);
        return;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = kWidth;
    bmi.bmiHeader.biHeight      = -kHeight; // top-down
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP hbmp = CreateDIBSection(mdc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!hbmp || !bits) {
        if (hbmp) DeleteObject(hbmp);
        DeleteDC(mdc);
        ReleaseDC(nullptr, sdc);
        return;
    }

    HBITMAP old = static_cast<HBITMAP>(SelectObject(mdc, hbmp));

    {
        Bitmap bitmap(kWidth, kHeight, kWidth * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(bits));
        Graphics g(&bitmap);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        g.Clear(Color(0, 0, 0, 0));

        g.TranslateTransform(static_cast<REAL>(kWidth) / 2.0f, static_cast<REAL>(kHeight) / 2.0f);
        g.ScaleTransform(static_cast<REAL>(m_scale), static_cast<REAL>(m_scale));
        g.TranslateTransform(-static_cast<REAL>(kWidth) / 2.0f, -static_cast<REAL>(kHeight) / 2.0f);

        REAL uiScale = static_cast<REAL>(kWidth) / 188.0f;

        REAL margin = 14.0f * uiScale;
        RectF bgRect(margin, margin, static_cast<REAL>(kWidth) - margin * 2.0f, static_cast<REAL>(kHeight) - margin * 2.0f);
        GraphicsPath bgPath(FillModeAlternate);
        BuildRoundedRectPath(bgPath, bgRect, 28.0f * uiScale);
        Color bgCol(static_cast<BYTE>(std::clamp(static_cast<int>(m_alpha * 190.0), 0, 255)), 22, 22, 22);
        SolidBrush bgBrush(bgCol);
        g.FillPath(&bgBrush, &bgPath);
        Pen borderPen(Color(static_cast<BYTE>(std::clamp(static_cast<int>(m_alpha * 50.0), 0, 255)),
                            255, 255, 255),
                      1.0f);
        g.DrawPath(&borderPen, &bgPath);

        BYTE fgAlpha = static_cast<BYTE>(std::clamp(static_cast<int>(m_alpha * 255.0), 0, 255));
        int pct = ClampPercent();
        DrawSunIcon(g, kWidth / 2, static_cast<int>(80.0f * uiScale), uiScale, fgAlpha);
        DrawBrightnessBars(g, pct, kWidth, uiScale, fgAlpha);

        // Percentage label
        wchar_t pctText[8];
        swprintf_s(pctText, L"%d%%", pct);
        FontFamily ff(L"Segoe UI");
        Font font(&ff, 18.0f * uiScale, FontStyleBold, UnitPixel);
        SolidBrush txtBrush(Color(fgAlpha, 255, 255, 255));
        StringFormat sf;
        sf.SetAlignment(StringAlignmentCenter);
        sf.SetLineAlignment(StringAlignmentCenter);
        RectF pctRect(0.0f, 148.0f * uiScale, static_cast<REAL>(kWidth), 26.0f * uiScale);
        g.DrawString(pctText, -1, &font, pctRect, &sf, &txtBrush);
    }

    SIZE size = { kWidth, kHeight };
    POINT src = { 0, 0 };
    POINT dst = { m_posX, m_posY };

    BLENDFUNCTION blend = { 0 };
    blend.BlendOp = AC_SRC_OVER;
    blend.SourceConstantAlpha = 255;
    blend.AlphaFormat = AC_SRC_ALPHA;

    if (!UpdateLayeredWindow(hWnd, sdc, &dst, &size, mdc, &src, 0, &blend, ULW_ALPHA)) {
        OutputDebugStringW(L"OSDWindow: UpdateLayeredWindow failed\n");
    }

    SelectObject(mdc, old);
    DeleteObject(hbmp);
    DeleteDC(mdc);
    ReleaseDC(nullptr, sdc);
}

LRESULT CALLBACK OSDWindow::WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_TIMER && w == kAnimId) {
        AdvanceAnimation();
        return 0;
    }
    if (m == WM_NCHITTEST)
        return HTTRANSPARENT;
    return DefWindowProc(h, m, w, l);
}
