#pragma once
#include "app.h"
#include "curve.h"

extern std::thread g_worker;
extern UINT g_taskbarMsg;
void Tray(DWORD op);
void Stop();
extern int g_drag;
extern bool g_more, g_graph;
extern float g_grabX, g_before[N];
inline constexpr float GX = 52, GY = 90, GW = 340, GH = 180;  // plot area
extern float g_scale;
int S(int v);
void Text(HDC dc, int x, int y, int r, const wchar_t* t, int size, COLORREF c, UINT align);
inline const wchar_t* RUN = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
bool AutoStart();
void ToggleAutoStart();
namespace G = Gdiplus;
DWORD Reg(const wchar_t* key, const wchar_t* name, DWORD def);
G::Color Mix(G::Color a, G::Color b, float t);
struct Theme { bool dark; G::Color bg, track, text, dim, accent; };
Theme GetTheme();
void Pill(G::Graphics& g, float x, float y, float w, float h, G::Color c);
void Label(G::Graphics& g, const wchar_t* t, float x, float y, float size, G::Color c, int align);
void Switch(G::Graphics& g, const Theme& th, float y, bool on);
inline const int SPEEDS[] = {8, 20, 50};
void Paint(HWND h);
void Drag(HWND h, int px, int py);
void Press(HWND h, int px, int py);
void Show(HWND h);
