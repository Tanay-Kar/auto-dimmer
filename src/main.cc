#include "app.h"
#include "curve.h"
#include "system.h"
#include "worker.h"
#include "window.h"
#include "overlay.h"

std::atomic<bool> g_quit{false}, g_paused{false};
std::atomic<int> g_status{ACTIVE};
HWND g_wnd;
std::atomic<int> g_min{25}, g_max{80}, g_dead{6}, g_up{20};
std::atomic<int> g_luma{-1}, g_level{-1};
std::atomic<bool> g_tuned{false};  // a slider moved: ramp quickly
std::wstring g_ini;
int g_right = 20, g_top = 22;  // dot centre in screen pixels
HBITMAP g_shot = nullptr;      // area around the dot, kept in memory only
POINT g_shotDot{};
int g_dot = 10;                // dot diameter
bool g_dotOn = true;

LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == g_taskbarMsg) { Tray(NIM_ADD); return 0; }
    switch (msg) {
    case WM_HOTKEY: g_paused = !g_paused; InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_STATUS: Tray(NIM_MODIFY); InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_PAINT: Paint(h); return 0;
    case WM_OSD: ShowOsd(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_TIMER: if (g_more) ShowOsd(); InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_CLOSE: KillTimer(h, 1); ShowWindow(h, SW_HIDE); return 0;
    case WM_LBUTTONDOWN: Press(h, GET_X_LPARAM(l), GET_Y_LPARAM(l)); return 0;
    case WM_MOUSEMOVE: Drag(h, GET_X_LPARAM(l), GET_Y_LPARAM(l)); return 0;
    case WM_LBUTTONUP: ReleaseCapture(); return 0;
    case WM_CAPTURECHANGED:
        if (g_drag == 2) {
            Shape was;
            std::copy(g_before, g_before + N, was.begin());
            Remember(was); SaveCurve();
        }
        else if (g_drag >= 0) { SaveInt(L"min", g_min); SaveInt(L"max", g_max); }
        g_drag = -1;
        return 0;
    case WM_SETTINGCHANGE:
    case WM_DWMCOLORIZATIONCOLORCHANGED: InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_TRAY:
        if (l == WM_LBUTTONUP) Show(h);
        if (l == WM_RBUTTONUP) {
            HMENU m = CreatePopupMenu();
            AppendMenuW(m, MF_STRING, 1, g_paused ? L"Resume\tCtrl+Alt+D" : L"Pause\tCtrl+Alt+D");
            AppendMenuW(m, MF_STRING, 3, L"Reset curve");
            AppendMenuW(m, MF_STRING, 2, L"Quit");
            POINT p; GetCursorPos(&p);
            SetForegroundWindow(h);
            int c = TrackPopupMenu(m, TPM_RETURNCMD, p.x, p.y, 0, h, nullptr);
            DestroyMenu(m);
            if (c == 1) g_paused = !g_paused;
            if (c == 3) { Shape was = Snapshot(); ResetCurve(); Remember(was); SaveCurve(); g_tuned = true; }
            if (c == 2) DestroyWindow(h);
        }
        return 0;
    case WM_ENDSESSION: if (w) Stop(); return 0;
    case WM_DESTROY: Stop(); Tray(NIM_DELETE); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR args, int) {
    // A second copy would save the dimmed level as "original".
    CreateMutexW(nullptr, TRUE, L"Local\\AutoDimmerSingle");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        PostMessageW(FindWindowW(L"AutoDimmer", nullptr), WM_TRAY, 0, WM_LBUTTONUP);
        return 0;
    }

    wchar_t ini[MAX_PATH];
    GetModuleFileNameW(nullptr, ini, MAX_PATH);
    g_ini = ini;
    g_ini = g_ini.substr(0, g_ini.find_last_of(L'\\') + 1) + L"autodimmer.ini";
    auto read = [&](const wchar_t* key, int def) {
        return (int)GetPrivateProfileIntW(L"dimmer", key, def, g_ini.c_str());
    };
    g_min = std::clamp(read(L"min", 25), 10, 100);
    g_max = std::clamp(read(L"max", 80), g_min.load(), 100);
    g_dead = std::clamp(read(L"deadzone", 6), 1, 30);
    g_up = std::clamp(read(L"speed", 20), 5, 80);

    LoadCurve();
    g_learn = read(L"learn", 1) != 0;
    g_dot = std::clamp(read(L"dotsize", 10), 4, 24);
    g_dotOn = read(L"dot", 1) != 0;
    g_right = std::clamp(read(L"dotright", 20), 0, 10000);
    g_top = std::clamp(read(L"dottop", 22), 0, 10000);

    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    CoInitializeSecurity(nullptr, -1, nullptr, nullptr, RPC_C_AUTHN_LEVEL_DEFAULT,
                         RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE, nullptr);
    WNDCLASSW wc{};
    wc.lpfnWndProc = Proc; wc.hInstance = inst; wc.lpszClassName = L"AutoDimmer";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    SetProcessDPIAware();
    HDC dc = GetDC(nullptr);
    g_scale = GetDeviceCaps(dc, LOGPIXELSX) / 96.0f;
    ReleaseDC(nullptr, dc);
    wc.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
    RegisterClassW(&wc);
    g_taskbarMsg = RegisterWindowMessageW(L"TaskbarCreated");
    g_wnd = CreateWindowW(wc.lpszClassName, L"Auto dimmer",
                          WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                          CW_USEDEFAULT, CW_USEDEFAULT, 0, 0, nullptr, nullptr, inst, nullptr);
    SendMessageW(g_wnd, WM_SETICON, ICON_SMALL, (LPARAM)LoadImageW(GetModuleHandleW(nullptr),
    MAKEINTRESOURCEW(2), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
    GetSystemMetrics(SM_CYSMICON), LR_SHARED));
    if (!RegisterHotKey(g_wnd, 1, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'D'))
        MessageBoxW(nullptr, L"Ctrl+Alt+D is taken. Use the tray menu to pause.",
                    L"Auto dimmer", MB_OK);
    RECT rc{0, 0, S(420), S(682)};
    AdjustWindowRect(&rc, (DWORD)GetWindowLongPtrW(g_wnd, GWL_STYLE), FALSE);
    SetWindowPos(g_wnd, nullptr, 0, 0, rc.right - rc.left, rc.bottom - rc.top,
                 SWP_NOMOVE | SWP_NOZORDER);
    G::GdiplusStartupInput gdiInput;
    ULONG_PTR gdiToken;
    G::GdiplusStartup(&gdiToken, &gdiInput, nullptr);
    wc.lpfnWndProc = OsdProc; wc.lpszClassName = L"AutoDimmerOsd";
    RegisterClassW(&wc);
    g_osd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE |
        WS_EX_LAYERED | WS_EX_TRANSPARENT, wc.lpszClassName, L"", WS_POPUP,
        0, 0, S(32), S(32), nullptr, nullptr, inst, nullptr);
    SetWindowDisplayAffinity(g_osd, 0x11);  // keep the dot out of screen capture
    if (!wcsstr(args, L"--tray")) Show(g_wnd);
    Tray(NIM_ADD);
    g_worker = std::thread(Worker);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
    CoUninitialize();
    return 0;
}
