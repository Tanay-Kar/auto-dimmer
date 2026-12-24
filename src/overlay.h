#pragma once
#include "app.h"

extern HWND g_osd;
extern float g_pop, g_shine;
extern ULONGLONG g_kick, g_frame;
extern bool g_moving;
POINT DotHome();
void Snap();
bool Pinned();
void DrawDot(float k, float fade, float shine);
float EaseInOutBack(float x);
LRESULT CALLBACK OsdProc(HWND h, UINT msg, WPARAM w, LPARAM l);
void ShowOsd();
LRESULT CALLBACK MoveProc(HWND h, UINT msg, WPARAM w, LPARAM l);
void StartMove();
