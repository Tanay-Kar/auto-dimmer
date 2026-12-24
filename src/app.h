#pragma once
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <objidl.h>
#include <gdiplus.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <comdef.h>
#include <wbemidl.h>
#include <algorithm>
#include <array>
#include <mutex>
#include <atomic>
#include <cmath>
#include <string>
#include <thread>
#include <vector>
using Microsoft::WRL::ComPtr;

constexpr UINT WM_TRAY = WM_APP, WM_STATUS = WM_APP + 1, WM_OSD = WM_APP + 2;
enum Status { ACTIVE, PAUSED, HDR, NO_CAPTURE, NO_WMI };
extern std::atomic<bool> g_quit, g_paused;
extern std::atomic<int> g_status;
extern HWND g_wnd;
extern std::atomic<int> g_min, g_max, g_dead, g_up;
extern std::atomic<int> g_luma, g_level;
extern std::atomic<bool> g_tuned;  // a slider moved: ramp quickly
extern std::wstring g_ini;
extern int g_right, g_top;  // dot centre in screen pixels
extern HBITMAP g_shot;  // area around the dot, kept in memory only
extern POINT g_shotDot;
extern int g_dot;  // dot diameter
extern bool g_dotOn;
