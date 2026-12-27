#include "app.h"
#include "curve.h"
#include "system.h"
#include "worker.h"
#include "window.h"
#include "overlay.h"

// ---------------- Tray UI ----------------
std::thread g_worker;
UINT g_taskbarMsg;

void Tray(DWORD op) {
    static const wchar_t* names[] = {L"Active", L"Paused", L"Off: HDR is on",
        L"Waiting for laptop panel", L"Brightness control unavailable"};
    NOTIFYICONDATAW n{sizeof(n)};
    n.hWnd = g_wnd; n.uID = 1;
    n.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    n.uCallbackMessage = WM_TRAY;
    n.hIcon = static_cast<HICON>(
        LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(2), IMAGE_ICON,
                   GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                   LR_SHARED));
    swprintf_s(n.szTip, L"Auto dimmer: %s", names[g_status]);
    Shell_NotifyIconW(op, &n);
}

void Stop() {
    g_quit = true;
    if (g_worker.joinable()) g_worker.join();
}

// ---------------- Settings window ----------------
int g_drag = -1;  // 0 = min handle, 1 = max handle
bool g_more = false, g_graph = false;  // dot page, curve page
float g_grabX = 0, g_before[N];        // curve drag: grabbed point and starting shape
float g_scale = 1;
int S(int v) { return (int)(v * g_scale); }

void Text(HDC dc, int x, int y, int r, const wchar_t* t, int size, COLORREF c, UINT align) {
    HFONT f = CreateFontW(-S(size), 0, 0, 0, size > 20 ? FW_SEMIBOLD : FW_NORMAL, 0, 0, 0,
        DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    HGDIOBJ old = SelectObject(dc, f);
    RECT rc{S(x), S(y), S(r), S(y + size * 2)};
    SetTextColor(dc, c);
    DrawTextW(dc, t, -1, &rc, align | DT_SINGLELINE);
    SelectObject(dc, old); DeleteObject(f);
}
bool AutoStart() {
    return !RegGetValueW(HKEY_CURRENT_USER, RUN, L"AutoDimmer", RRF_RT_REG_SZ,
                         nullptr, nullptr, nullptr);
}
void ToggleAutoStart() {
    if (AutoStart()) { RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN, L"AutoDimmer"); return; }
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(exe) + L"\" --tray";
    RegSetKeyValueW(HKEY_CURRENT_USER, RUN, L"AutoDimmer", REG_SZ, cmd.c_str(),
                    (DWORD)((cmd.size() + 1) * sizeof(wchar_t)));
}
DWORD Reg(const wchar_t* key, const wchar_t* name, DWORD def) {
    DWORD v = 0, n = sizeof(v);
    return RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_DWORD, nullptr, &v, &n) ? def : v;
}
G::Color Mix(G::Color a, G::Color b, float t) {
    auto m = [t](int x, int y) { return (BYTE)(x + (y - x) * t); };
    return G::Color(m(a.GetR(), b.GetR()), m(a.GetG(), b.GetG()), m(a.GetB(), b.GetB()));
}
Theme GetTheme() {  // tonal palette from the Windows mode and accent colour
    bool dark = !Reg(L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", 0);
    DWORD c = Reg(L"Software\\Microsoft\\Windows\\DWM", L"AccentColor", 0xFFD47800);
    G::Color a(c & 255, c >> 8 & 255, c >> 16 & 255), white(255,255,255), black(0,0,0);
    G::Color base = dark ? G::Color(18,18,22) : G::Color(251,251,253);
    G::Color text = dark ? G::Color(242,242,245) : G::Color(26,26,32);
    G::Color accent = dark ? Mix(a, white, 0.45f) : Mix(a, black, 0.15f);
    wchar_t hex[16];  // accent=RRGGBB in the ini overrides the Windows colour
    GetPrivateProfileStringW(L"dimmer", L"accent", L"", hex, 16, g_ini.c_str());
    const wchar_t* p = hex[0] == L'#' ? hex + 1 : hex;
    wchar_t* end;
    unsigned long rgb = wcstoul(p, &end, 16);
    if (end - p == 6) a = accent = G::Color(rgb >> 16 & 255, rgb >> 8 & 255, rgb & 255);
    return {dark, Mix(base, a, 0.05f), Mix(base, a, 0.18f), text, Mix(text, base, 0.35f), accent};
}
void Pill(G::Graphics& g, float x, float y, float w, float h, G::Color c) {
    G::SolidBrush b(c);
    g.FillEllipse(&b, x, y, h, h); g.FillEllipse(&b, x + w - h, y, h, h);
    g.FillRectangle(&b, x + h / 2, y, w - h, h);
}
// align: 0 left, 1 centre, 2 right. (x, y) is the anchor, y the vertical middle.
void Label(G::Graphics& g, const wchar_t* t, float x, float y, float size, G::Color c, int align) {
    G::FontFamily fam(L"Segoe UI");
    G::Font f(&fam, size, G::FontStyleRegular, G::UnitPixel);
    G::SolidBrush b(c);
    G::StringFormat sf;
    sf.SetAlignment((G::StringAlignment)align);
    sf.SetLineAlignment(G::StringAlignmentCenter);
    g.DrawString(t, -1, &f, G::PointF(x, y), &sf, &b);
}
void Switch(G::Graphics& g, const Theme& th, float y, bool on) {
    Pill(g, 348, y, 44, 24, on ? th.accent : th.track);
    Pill(g, on ? 371.0f : 351.0f, y + 3, 18, 18, on ? th.bg : th.dim);
}

void Paint(HWND h) {
    PAINTSTRUCT ps; HDC screen = BeginPaint(h, &ps);
    RECT rc; GetClientRect(h, &rc);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, rc.right, rc.bottom);
    HGDIOBJ old = SelectObject(dc, bmp);
    Theme th = GetTheme();
    BOOL dark = th.dark;
    DwmSetWindowAttribute(h, 20, &dark, sizeof(dark));
    {
        G::Graphics g(dc);
        g.SetSmoothingMode(G::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(G::TextRenderingHintAntiAlias);
        g.ScaleTransform(g_scale, g_scale);
        g.Clear(th.bg);
        wchar_t t[64];
        auto rule = [&](float y, const wchar_t* name, float mid = 31) {
            G::Pen line(th.track, 1);
            g.DrawLine(&line, 28.0f, y, 392.0f, y);
            Label(g, name, 28, y + mid, 15, th.text, 0);
        };
        auto stepper = [&](float y, const wchar_t* value) {
            Label(g, L"\x2212", 290, y, 20, th.dim, 1);
            Label(g, value, 331, y, 15, th.text, 1);
            Label(g, L"+", 372, y, 20, th.dim, 1);
        };
        auto grey = [&] {  // for controls whose switch is off
            th.accent = th.text = Mix(th.dim, th.bg, 0.45f);
            th.dim = Mix(th.dim, th.bg, 0.45f);
            th.track = Mix(th.bg, G::Color(128,128,128), 0.15f);
        };
        if (g_graph) {
            Label(g, L"\x2039  Back", 28, 36, 15, th.dim, 0);
            G::Pen grid(th.track, 1);
            for (int i = 0; i <= 5; i++) {
                float x = GX + GW * i / 5;
                g.DrawLine(&grid, x, GY, x, GY + GH);
            }
            G::PointF pts[N + 2];
            for (int i = 0; i < N; i++)
                pts[i] = G::PointF(GX + GW * i / (N - 1), GY + GH * (1 - g_curve[i]));
            pts[N] = G::PointF(GX + GW, GY + GH);
            pts[N + 1] = G::PointF(GX, GY + GH);
            G::Color a = th.accent;
            G::LinearGradientBrush fill(G::PointF(0, GY - 1), G::PointF(0, GY + GH + 1),
                G::Color(150, a.GetR(), a.GetG(), a.GetB()), G::Color(0, a.GetR(), a.GetG(), a.GetB()));
            g.FillPolygon(&fill, pts, N + 2);
            G::Pen line(a, 3);
            line.SetLineJoin(G::LineJoinRound);
            g.DrawLines(&line, pts, N);
            G::SolidBrush white(G::Color(255, 255, 255));
            for (int i = 0; i < N; i += 5)  // handles every 10%
                g.FillEllipse(&white, pts[i].X - 4, pts[i].Y - 4, 8.0f, 8.0f);
            if (g_luma >= 0) {  // where the screen is right now
                float x = g_luma / 100.0f, px = GX + GW * x, py = GY + GH * (1 - CurveAt(x));
                G::Pen ring(th.text, 2);
                g.DrawEllipse(&ring, px - 8, py - 8, 16.0f, 16.0f);
            }
            swprintf_s(t, L"%d", g_max.load());
            Label(g, t, GX - 8, GY, 12, th.dim, 2);
            swprintf_s(t, L"%d", g_min.load());
            Label(g, t, GX - 8, GY + GH, 12, th.dim, 2);
            if (g_luma >= 0 && g_level >= 0) {
                swprintf_s(t, L"%d \x2192 %d", g_luma.load(), g_level.load());
                Label(g, t, 210, 292, 14, th.dim, 1);
            }
            rule(312, L"Shape");
            const wchar_t* shapes[] = {L"Gentle", L"Normal", L"Strong"};
            for (int i = 0; i < 3; i++) {
                bool on = IsPreset(i);
                if (on) Pill(g, 200.0f + i * 64, 325, 64, 36, th.track);
                Label(g, shapes[i], 232.0f + i * 64, 343, 14, on ? th.text : th.dim, 1);
            }
            rule(374, L"Learn from nudges");
            Switch(g, th, 393, g_learn);
            G::Pen sep(th.track, 1);
            g.DrawLine(&sep, 28.0f, 436.0f, 392.0f, 436.0f);
            Label(g, L"Undo", 28, 467, 15, CanUndo() ? th.text : th.dim, 0);
            rule(498, L"Reset curve");
        } else if (!g_more) {
            Label(g, L"Auto dimmer", 28, 36, 17, th.text, 0);
            Switch(g, th, 24, !g_paused);
            if (!g_paused && g_status != ACTIVE)
                Label(g, g_status == HDR ? L"Off while HDR is on" : L"Waiting for laptop panel",
                      28, 60, 13, th.dim, 0);
            if (g_paused) grey();
            auto angle = [](int v) { return 135 + (v - 10) * 3.0f; };  // 10..100 over 270 deg
            G::Pen track(th.track, 16), range(th.accent, 16), ring(th.accent, 3);
            track.SetStartCap(G::LineCapRound); track.SetEndCap(G::LineCapRound);
            g.DrawArc(&track, 90, 85, 240, 240, 135, 270);
            g.DrawArc(&range, 90.0f, 85.0f, 240.0f, 240.0f, angle(g_min), angle(g_max) - angle(g_min));
            G::SolidBrush white(g_paused ? th.accent : G::Color(255,255,255));
            for (int v : {g_min.load(), g_max.load()}) {
                float a = angle(v) * 3.14159265f / 180;
                float x = 210 + 120 * std::cos(a), y = 205 + 120 * std::sin(a);
                g.FillEllipse(&white, x - 13, y - 13, 26.0f, 26.0f);
                g.DrawEllipse(&ring, x - 13, y - 13, 26.0f, 26.0f);
            }
            swprintf_s(t, L"%d%%", std::max(0, g_level.load()));
            Label(g, t, 210, 193, 54, th.text, 1);
            swprintf_s(t, L"screen is %d%% bright", std::max(0, g_luma.load()));
            Label(g, t, 210, 238, 13, th.dim, 1);
            swprintf_s(t, L"%d \x2014 %d", g_min.load(), g_max.load());
            Label(g, t, 210, 314, 16, th.accent, 1);
            rule(350, L"Fade speed");
            int best = 0;
            for (int i = 1; i < 3; i++)
                if (std::abs(g_up - SPEEDS[i]) < std::abs(g_up - SPEEDS[best])) best = i;
            const wchar_t* names[] = {L"Slow", L"Normal", L"Fast"};
            for (int i = 0; i < 3; i++) {
                if (i == best) Pill(g, 200.0f + i * 64, 363, 64, 36, th.track);
                Label(g, names[i], 232.0f + i * 64, 381, 14, i == best ? th.text : th.dim, 1);
            }
            rule(412, L"Ignore changes under");
            swprintf_s(t, L"%d%%", g_dead.load());
            stepper(443, t);
            rule(474, L"Start with Windows");
            Switch(g, th, 493, AutoStart());
            rule(536, L"Dot settings");
            Label(g, L"\x203A", 392, 567, 20, th.dim, 2);
            rule(598, L"Brightness curve");
            Label(g, L"\x203A", 392, 629, 20, th.dim, 2);
        } else {
            Label(g, L"\x2039  Back", 28, 36, 15, th.dim, 0);
            if (g_shot) {
                G::Bitmap img(g_shot, nullptr);
                g.SetInterpolationMode(G::InterpolationModeNearestNeighbor);
                g.DrawImage(&img, 28, 72, 364, 120);  // 182x60 px, zoomed
                if (g_dotOn) {
                    float d = g_dot * 2.0f, px = 28 + g_shotDot.x * 2.0f, py = 72 + g_shotDot.y * 2.0f;
                    G::SolidBrush dot(G::Color(255,255,255));
                    G::Pen rim(G::Color(120,0,0,0), 2);
                    g.FillEllipse(&dot, px - d / 2, py - d / 2, d, d);
                    g.DrawEllipse(&rim, px - d / 2, py - d / 2, d, d);
                }
            }
            rule(210, L"Show dot", 26);
            Switch(g, th, 224, g_dotOn);
            if (!g_dotOn) grey();
            const wchar_t* names[] = {L"Size", L"From right", L"From top"};
            int values[] = {g_dot, g_right, g_top};
            for (int i = 0; i < 3; i++) {
                rule(262.0f + i * 52, names[i], 26);
                swprintf_s(t, L"%d", values[i]);
                stepper(288.0f + i * 52, t);
            }
            rule(418, L"Drag to move", 26);
            Label(g, L"\x203A", 392, 444, 20, th.dim, 2);
            rule(470, L"Reset position", 26);
        }
    }
    BitBlt(screen, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old); DeleteObject(bmp); DeleteDC(dc);
    EndPaint(h, &ps);
}
void Drag(HWND h, int px, int py) {
    if (g_drag < 0) return;
    if (g_drag == 2) {  // always bend from the starting shape, so dragging back undoes
        for (int i = 0; i < N; i++) g_curve[i] = g_before[i];
        MoveKnot((int)std::lround(g_grabX * 10), 1 - (py / g_scale - GY) / GH);
        g_tuned = true;
        InvalidateRect(h, nullptr, FALSE);
        return;
    }
    float a = std::atan2(py / g_scale - 205, px / g_scale - 210) * 180 / 3.14159265f;
    float rel = std::fmod(a - 135 + 720, 360.0f);
    if (rel > 270) rel = rel < 315 ? 270.0f : 0.0f;  // gap at the bottom
    int v = 10 + (int)std::lround(rel / 3);
    v = g_drag == 0 ? std::min(v, g_max.load()) : std::max(v, g_min.load());
    std::atomic<int>& target = g_drag == 0 ? g_min : g_max;
    if (v != target) { target = v; g_tuned = true; InvalidateRect(h, nullptr, FALSE); }
}
void Press(HWND h, int px, int py) {
    int x = (int)(px / g_scale), y = (int)(py / g_scale);
    int step = x >= 270 && x < 311 ? -1 : x > 351 ? 1 : 0;  // stepper buttons
    if (g_graph) {
        if (y < 70) { if (x < 130) g_graph = false; }
        else if (y >= GY - 10 && y <= GY + GH + 10) {
            float fx = std::clamp((px / g_scale - GX) / GW, 0.0f, 1.0f);
            g_grabX = std::round(fx * 10) / 10;  // nearest dot
            for (int i = 0; i < N; i++) g_before[i] = g_curve[i];
            g_drag = 2; SetCapture(h); Drag(h, px, py);
        } else if (y >= 312 && y < 374 && x >= 200) {
            Shape was = Snapshot();
            ApplyPreset(std::min(2, (x - 200) / 64));
            Remember(was); SaveCurve(); g_tuned = true;
        } else if (y >= 374 && y < 436) { g_learn = !g_learn; SaveInt(L"learn", g_learn); }
        else if (y >= 436 && y < 498) { Undo(); g_tuned = true; }
        else if (y >= 498 && y < 560) {
            Shape was = Snapshot();
            ResetCurve(); Remember(was); SaveCurve(); g_tuned = true;
        }
    } else if (!g_more) {
        float d = std::hypot(x - 210.0f, y - 205.0f);
        if (x >= 336 && y < 60) g_paused = !g_paused;
        else if (y < 345 && d > 92 && d < 150) {
            float a = std::atan2(y - 205.0f, x - 210.0f) * 180 / 3.14159265f;
            float v = 10 + std::fmod(a - 135 + 720, 360.0f) / 3;
            g_drag = std::fabs(v - g_min) <= std::fabs(v - g_max) && v <= g_max ? 0 : 1;
            SetCapture(h); Drag(h, px, py);
        } else if (y >= 350 && y < 412 && x >= 200) {
            g_up = SPEEDS[std::min(2, (x - 200) / 64)]; SaveInt(L"speed", g_up);
        } else if (y >= 412 && y < 474) {
            g_dead = std::clamp(g_dead + step, 1, 30); SaveInt(L"deadzone", g_dead);
        } else if (y >= 474 && y < 536) ToggleAutoStart();
        else if (y >= 536 && y < 598) g_more = true;
        else if (y >= 598 && y < 660) g_graph = true;
    } else if (y < 70) {
        if (x < 130) g_more = false;
    } else if (y >= 210 && y < 522) {
        switch ((y - 210) / 52) {
        case 0: g_dotOn = !g_dotOn; SaveInt(L"dot", g_dotOn); break;
        case 1: g_dot = std::clamp(g_dot + step, 4, 24); SaveInt(L"dotsize", g_dot); break;
        case 2:  // + moves away from the right edge
            g_right = std::clamp(g_right + step, 0, GetSystemMetrics(SM_CXSCREEN));
            SaveInt(L"dotright", g_right); break;
        case 3:
            g_top = std::clamp(g_top + step, 0, GetSystemMetrics(SM_CYSCREEN));
            SaveInt(L"dottop", g_top); break;
        case 4: StartMove(); break;
        case 5: g_right = 20; g_top = 22; SaveInt(L"dotright", 20); SaveInt(L"dottop", 22); break;
        }
    }
    if (g_more) { Snap(); ShowOsd(); }
    InvalidateRect(h, nullptr, FALSE);
}
void Show(HWND h) {
    ShowWindow(h, SW_SHOW); SetForegroundWindow(h);
    SetTimer(h, 1, 250, nullptr);  // live readout only while visible
}
