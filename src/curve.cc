#include "app.h"
#include "curve.h"
#include "system.h"
#include "worker.h"
#include "window.h"
#include "overlay.h"

// ---------------- Brightness curve ----------------
// One node per 2% of screen brightness. A node is 0..1 between the min and max
// handles (in sqrt space), and never increases as the screen gets brighter.
std::atomic<float> g_curve[N];
float CurveAt(float x) {
    float f = std::clamp(x, 0.0f, 1.0f) * (N - 1);
    int i = std::min((int)f, N - 2);
    float a = g_curve[i], b = g_curve[i + 1];
    return a + (b - a) * (f - i);
}
// Every node sits at least STEP below the one before it, so there are no flat shelves
// (40% of the default slope). up: keep the raised side, else keep the lowered side.
void Tidy(bool up) {
    for (int i = 0; i < N; i++)
        g_curve[i] = std::clamp(g_curve[i].load(), STEP * (N - 1 - i), 1.0f - STEP * i);
    if (up) for (int i = N - 2; i >= 0; i--) g_curve[i] = std::max(g_curve[i].load(), g_curve[i + 1] + STEP);
    else    for (int i = 1; i < N; i++)      g_curve[i] = std::min(g_curve[i].load(), g_curve[i - 1] - STEP);
}

void ResetCurve() {
    for (int i = 0; i < N; i++) g_curve[i] = 1.0f - i / float(N - 1);
}
// Make the curve pass through (x0, want); neighbours follow with a Gaussian falloff.
void Bend(float x0, float want, float sigma) {
    float w[N], d = std::clamp(want, 0.0f, 1.0f) - CurveAt(x0);
    for (int i = 0; i < N; i++) {
        float u = (i / float(N - 1) - x0) / sigma;
        w[i] = std::exp(-0.5f * u * u);
    }
    float f = std::clamp(x0, 0.0f, 1.0f) * (N - 1);
    int k = std::min((int)f, N - 2);
    float wx = w[k] + (w[k + 1] - w[k]) * (f - k);
    for (int i = 0; i < N; i++) g_curve[i] = g_curve[i] + d * w[i] / wx;
    Tidy(d > 0);
}

// Move one of the 11 dots, then redraw a smooth monotone spline through all of them.
void MoveKnot(int k, float y) {
    float p[11], d[11];
    for (int i = 0; i < 11; i++) p[i] = g_curve[i * 5];
    const float gap = 5 * STEP;  // room kept for every dot on either side
    float from = p[k];
    p[k] = std::clamp(y, (10 - k) * gap, 1.0f - k * gap);
    float delta = p[k] - from;
    float end = delta > 0 ? 1.0f : 0.0f;  // the edge we are pulling towards
    for (int i = 0; i < 11; i++) {
        if (i == k) continue;
        bool ahead = delta > 0 ? i < k : i > k;
        if (ahead) {  // squash the shape between the dot and the edge, don't flatten it
            if (std::fabs(end - from) > 1e-4f)
                p[i] = end + (p[i] - end) * (end - p[k]) / (end - from);
        } else {      // trails behind, fading with distance
            p[i] += delta * std::exp(-0.9f * std::abs(i - k));
        }
    }
    d[0] = p[1] - p[0];
    d[10] = p[10] - p[9];
    for (int i = 1; i < 10; i++) {
        float a = p[i] - p[i - 1], b = p[i + 1] - p[i];
        d[i] = a * b > 0 ? 2 * a * b / (a + b) : 0.0f;
    }
    for (int i = 0; i < N; i++) {
        int s = std::min(i / 5, 9);
        float t = (i - s * 5) / 5.0f, t2 = t * t, t3 = t2 * t;
        g_curve[i] = (2 * t3 - 3 * t2 + 1) * p[s] + (t3 - 2 * t2 + t) * d[s]
                   + (-2 * t3 + 3 * t2) * p[s + 1] + (t3 - t2) * d[s + 1];
    }
}

void SaveCurve() {
    std::wstring out;
    for (int i = 0; i < N; i++) out += std::to_wstring((int)std::lround(g_curve[i] * 1000)) + L" ";
    WritePrivateProfileStringW(L"dimmer", L"curve", out.c_str(), g_ini.c_str());
}
void LoadCurve() {
    ResetCurve();
    wchar_t buf[512];
    GetPrivateProfileStringW(L"dimmer", L"curve", L"", buf, 512, g_ini.c_str());
    wchar_t* p = buf;
    for (int i = 0; i < N; i++) {
        wchar_t* end;
        long v = wcstol(p, &end, 10);
        if (end == p) break;
        g_curve[i] = v / 1000.0f;
        p = end;
    }
    Tidy(false);
}

// Presets: 0 gentle, 1 normal, 2 strong (dims earlier).
float Preset(int p, float x) {
    float y = 1 - x;
    return p == 0 ? 0.2f + 0.6f * y : p == 2 ? 0.4f * y + 0.6f * y * y : y;
}
void ApplyPreset(int p) {
    for (int i = 0; i < N; i++) g_curve[i] = Preset(p, i / float(N - 1));
}
bool IsPreset(int p) {
    for (int i = 0; i < N; i++)
        if (std::fabs(g_curve[i] - Preset(p, i / float(N - 1))) > 0.002f) return false;
    return true;
}

// Undo history, in memory only. The worker pushes too, hence the lock.
std::vector<Shape> g_undo;
std::mutex g_undoLock;
std::atomic<bool> g_learn{true};
Shape Snapshot() {
    Shape s;
    for (int i = 0; i < N; i++) s[i] = g_curve[i];
    return s;
}
void Remember(const Shape& s) {
    if (s == Snapshot()) return;  // nothing changed
    std::lock_guard<std::mutex> lock(g_undoLock);
    g_undo.push_back(s);
    if (g_undo.size() > 20) g_undo.erase(g_undo.begin());
}
bool CanUndo() {
    std::lock_guard<std::mutex> lock(g_undoLock);
    return !g_undo.empty();
}
void Undo() {
    std::lock_guard<std::mutex> lock(g_undoLock);
    if (g_undo.empty()) return;
    for (int i = 0; i < N; i++) g_curve[i] = g_undo.back()[i];
    g_undo.pop_back();
    SaveCurve();
}
