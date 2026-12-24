#include "app.h"
#include "curve.h"
#include "system.h"
#include "worker.h"
#include "window.h"
#include "overlay.h"

HWND g_osd;
float g_pop = 0, g_shine = 0;
ULONGLONG g_kick = 0, g_frame = 0;
bool g_moving = false;

POINT DotHome() { return {GetSystemMetrics(SM_CXSCREEN) - g_right, g_top}; }
void Snap() {
    const int W = 182, H = 60;
    POINT p = DotHome();
    int x = std::clamp((int)p.x - W / 2, 0, GetSystemMetrics(SM_CXSCREEN) - W);
    int y = std::clamp((int)p.y - H / 2, 0, GetSystemMetrics(SM_CYSCREEN) - H);
    g_shotDot = {p.x - x, p.y - y};
    HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
    if (g_shot) DeleteObject(g_shot);
    g_shot = CreateCompatibleBitmap(screen, W, H);
    HGDIOBJ old = SelectObject(dc, g_shot);
    BitBlt(dc, 0, 0, W, H, screen, x, y, SRCCOPY);
    SelectObject(dc, old); DeleteDC(dc); ReleaseDC(nullptr, screen);
}
// The real dot stays on screen while its settings page is open.
bool Pinned() { return g_more && g_dotOn && IsWindowVisible(g_wnd) && !IsIconic(g_wnd); }
// k: pop progress (may overshoot 1). shine: 0..1, follows the backlight.
void DrawDot(float k, float fade, float shine) {
    const int n = S(64);
    BITMAPINFO bi{{sizeof(BITMAPINFOHEADER), n, -n, 1, 32, BI_RGB}};
    void* bits = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp) { DeleteDC(dc); return; }
    HGDIOBJ old = SelectObject(dc, bmp);
    float R = g_dot / 2.0f * std::max(0.0f, 0.5f + 0.5f * k);
    float white = 110 + 145 * shine;
    DWORD* p = (DWORD*)bits;
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            float d = std::hypot(x - n / 2 + 0.5f, y - n / 2 + 0.5f);
            float core = std::clamp(R + 0.5f - d, 0.0f, 1.0f);
            // thin dark rim keeps a white dot visible on white pages
            float rim = std::clamp(R + 1.0f - d, 0.0f, 1.0f) * (1 - core) * 0.45f;
            float q = std::clamp(1 - (d - R) / 4, 0.0f, 1.0f);
            float glow = q * q * 0.35f * shine * (1 - core - rim);
            float al = (core + rim + glow) * fade;
            DWORD A = (DWORD)(al * 255), C = (DWORD)((core * white + glow * 255) * fade);
            *p++ = A << 24 | C << 16 | C << 8 | C;  // premultiplied
        }
    POINT home = DotHome(), src{0, 0};
    int side = home.x > GetSystemMetrics(SM_CXSCREEN) / 2 ? 1 : -1;  // slide from near edge
    POINT pos{home.x - n / 2 + (int)(side * (1 - k) * S(36)), home.y - n / 2};
    SIZE size{n, n};
    BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(g_osd, nullptr, &pos, &size, dc, &src, 0, &bf, ULW_ALPHA);
    SelectObject(dc, old); DeleteObject(bmp); DeleteDC(dc);
}
float EaseInOutBack(float x) {
    const float c = 1.70158f * 1.3f;
    if (x < 0.5f) return 2 * x * x * ((c + 1) * 2 * x - c);
    float u = 2 * x - 2;
    return (u * u * ((c + 1) * u + c) + 2) / 2;
}
LRESULT CALLBACK OsdProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg != WM_TIMER) return DefWindowProcW(h, msg, w, l);
    ULONGLONG now = GetTickCount64();
    float dt = std::min<ULONGLONG>(now - g_frame, 50) / 1000.0f;
    g_frame = now;
    // Other topmost windows (docks, top bars) can climb above us, so reclaim the top.
    static ULONGLONG raised = 0;
    if (now - raised >= 200) {
        raised = now;
        SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    bool alive = Pinned() || now - g_kick < 800;
    g_pop = std::clamp(g_pop + (alive ? dt : -dt) / 0.38f, 0.0f, 1.0f);
    float range = std::max(1, g_max - g_min);
    float want = std::clamp((g_level - g_min) / range, 0.0f, 1.0f);
    if (Pinned()) want = 1;
    g_shine += (want - g_shine) * std::min(1.0f, dt * 10);
    if (!alive && g_pop <= 0) { KillTimer(h, 1); ShowWindow(h, SW_HIDE); return 0; }
    DrawDot(EaseInOutBack(g_pop), std::min(1.0f, g_pop * 2), g_shine);
    return 0;
}
void ShowOsd() {
    if (g_moving || !g_dotOn) return;
    g_kick = GetTickCount64();
    if (!IsWindowVisible(g_osd)) {
        g_pop = 0; g_frame = g_kick;
        g_shine = std::clamp((g_level - g_min) / (float)std::max(1, g_max - g_min), 0.0f, 1.0f);
        DrawDot(0, 0, 0);
        ShowWindow(g_osd, SW_SHOWNOACTIVATE);
        SetTimer(g_osd, 1, 15, nullptr);
    }
}
// Dimmed layer for placing the dot. Dragging is relative, so it never jumps.
LRESULT CALLBACK MoveProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    static int startR, startT, oldR, oldT;
    static POINT grab;
    auto place = [&](int right, int top) {
        g_right = std::clamp(right, 0, GetSystemMetrics(SM_CXSCREEN));
        g_top = std::clamp(top, 0, GetSystemMetrics(SM_CYSCREEN));
        DrawDot(1, 1, 1);
    };
    auto lock = [&] {
        SaveInt(L"dotright", g_right); SaveInt(L"dottop", g_top); DestroyWindow(h);
    };
    switch (msg) {
    case WM_CREATE: oldR = g_right; oldT = g_top; return 0;
    case WM_WINDOWPOSCHANGED:  // clicking raises this layer; put the dot back above it
        SetWindowPos(g_osd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        break;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        SetBkMode(dc, TRANSPARENT);
        int mid = (int)(GetSystemMetrics(SM_CXSCREEN) / g_scale / 2);
        int y = (int)(GetSystemMetrics(SM_CYSCREEN) / g_scale / 2);
        Text(dc, mid - 350, y, mid + 350,
             L"Drag anywhere to move the dot. Arrows: 1 px. Release or Enter locks, Esc cancels.",
             16, RGB(255,255,255), DT_CENTER);
        EndPaint(h, &ps);
        return 0; }
    case WM_LBUTTONDOWN:
        SetCapture(h);
        grab = {GET_X_LPARAM(l), GET_Y_LPARAM(l)}; startR = g_right; startT = g_top;
        return 0;
    case WM_MOUSEMOVE:
        if (GetCapture() == h)
            place(startR - (GET_X_LPARAM(l) - grab.x), startT + (GET_Y_LPARAM(l) - grab.y));
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == h) { ReleaseCapture(); lock(); }
        return 0;
    case WM_KEYDOWN:
        if (w == VK_LEFT) place(g_right + 1, g_top);
        if (w == VK_RIGHT) place(g_right - 1, g_top);
        if (w == VK_UP) place(g_right, g_top - 1);
        if (w == VK_DOWN) place(g_right, g_top + 1);
        if (w == VK_RETURN) lock();
        else if (w == VK_ESCAPE) { g_right = oldR; g_top = oldT; DestroyWindow(h); }
        return 0;
    case WM_DESTROY:
        g_moving = false; ShowWindow(g_osd, SW_HIDE); Snap(); ShowOsd();
        InvalidateRect(g_wnd, nullptr, FALSE);
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}
void StartMove() {
    if (g_moving) return;
    WNDCLASSW wc{};
    wc.lpfnWndProc = MoveProc; wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"AutoDimmerMove";
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.hCursor = LoadCursor(nullptr, IDC_SIZEALL);
    RegisterClassW(&wc);
    g_moving = true;
    HWND o = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED,
        wc.lpszClassName, L"", WS_POPUP, 0, 0, GetSystemMetrics(SM_CXSCREEN),
        GetSystemMetrics(SM_CYSCREEN), g_wnd, nullptr, wc.hInstance, nullptr);
    SetLayeredWindowAttributes(o, 0, 150, LWA_ALPHA);
    SetWindowDisplayAffinity(o, 0x11);  // don't let the overlay affect dimming
    ShowWindow(o, SW_SHOW); SetForegroundWindow(o);
    KillTimer(g_osd, 1);
    DrawDot(1, 1, 1);
    SetWindowPos(g_osd, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}
