#include "app.h"
#include "curve.h"
#include "system.h"
#include "worker.h"
#include "window.h"
#include "overlay.h"

void SetStatus(Status s) {
    if (g_status.exchange(s) != s) PostMessage(g_wnd, WM_STATUS, 0, 0);
}

// ---------------- Control loop ----------------
// Equal steps in sqrt(level) look roughly even to the eye; equal % steps don't.
float Seen(int level) { return std::sqrt(level / 100.0f); }
int Level(float p) { return (int)std::lround(p * p * 100); }

void Worker() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
        Backlight light;
        int original = light.Init() ? light.Get() : -1;
        if (original < 0) SetStatus(NO_WMI);
        Capture cap;
        float cur = 0, anchor = -1;
        int target = original, written = original, settled = -1, power = -1;
        ULONGLONG lastSample = 0, lastWrite = 0, lastPoll = 0, lastStep = 0;
        bool wrote = false, quick = false, recalc = false;
        ULONGLONG nudgeAt = 0;  // 0 = nothing waiting to be learned
        float nudgeX = 0;
        int nudgeLevel = 0;
        auto adopt = [&](int level) {  // take a level we didn't set as the current one
            written = target = level; cur = Seen(level); settled = -1;
        };

        while (!g_quit && original >= 0) {
            if (g_paused) { SetStatus(PAUSED); cap.Reset(); Sleep(100); continue; }
            if (!cap.dup) {
                Status st = cap.Init();
                SetStatus(st);
                if (st != ACTIVE) { cap.Reset(); Sleep(1000); continue; }
                int now = light.Get();
                if (now >= 0) adopt(now);
                anchor = -1;
            }
            ULONGLONG t = GetTickCount64();
            bool moving = written != target;
            if (g_tuned.exchange(false)) quick = recalc = true;
            if (t - lastSample >= 200) {
                float mean, peak;
                int res = cap.Sample(moving ? 0 : 500, mean, peak);
                lastSample = t = GetTickCount64();
                if (res < 0) { cap.Reset(); Sleep(500); continue; }
                if (res == 1 && peak > 0.03f &&
                    (anchor < 0 || std::fabs(mean - anchor) * 100 >= g_dead)) {
                    anchor = mean; recalc = true;
                }
            }
            // Manual nudge: the level changed although we didn't write it.
            if (!moving && t - lastWrite > 1000 && t - lastPoll >= 500) {
                lastPoll = t;
                SYSTEM_POWER_STATUS ps{};
                GetSystemPowerStatus(&ps);
                int now = light.Get();
                if (ps.ACLineStatus != power) {  // Windows changes level on plug/unplug
                    power = ps.ACLineStatus; settled = -1;
                }
                if (now >= 0 && settled >= 0 && now != settled) {
                    if (anchor >= 0) { nudgeAt = t; nudgeX = anchor; nudgeLevel = now; }
                    adopt(now);  // hold their level until the screen changes
                    recalc = false;
                }
                if (now >= 0) settled = now;
            }
            // Learn once the slider has been left alone, or the screen changes.
            if (nudgeAt && (recalc || t - nudgeAt >= 1500)) {
                float lo = Seen(g_min), hi = Seen(g_max);
                if (g_learn && hi > lo) {
                    Shape was = Snapshot();
                    Bend(nudgeX, (Seen(nudgeLevel) - lo) / (hi - lo), 0.12f);
                    Remember(was); SaveCurve();
                }
                nudgeAt = 0;
            }
            if (recalc && anchor >= 0) {
                float lo = Seen(g_min), hi = Seen(g_max);
                int next = Level(lo + (hi - lo) * CurveAt(anchor));
                if (written == target) { cur = Seen(written); lastStep = GetTickCount64(); }
                target = next;
                g_luma = (int)std::lround(anchor * 100);
                recalc = false;
            }
            if (written != target) {
                ULONGLONG now = GetTickCount64();
                float dt = std::min<ULONGLONG>(now - lastStep, 50) / 1000.0f, goal = Seen(target);
                lastStep = now;
                if (goal < cur) cur = std::max(goal, cur - g_up * 0.015f * dt);
                else            cur = std::min(goal, cur + (quick ? 1.0f : g_up / 100.0f) * dt);
                int next = cur == goal ? target : Level(cur);
                if (next != written && light.Set(next)) {
                    written = next; wrote = true; lastWrite = now; settled = -1;
                    g_level = written;
                    PostMessage(g_wnd, WM_OSD, 0, 0);
                }
                Sleep(15);
            } else {
                quick = false;
                g_level = settled >= 0 ? settled : written;
                Sleep(200);
            }
        }
        if (wrote) light.Set(original);
    }
    CoUninitialize();
}
