#pragma once
#include "app.h"

inline constexpr int N = 51;
extern std::atomic<float> g_curve[N];
float CurveAt(float x);
inline constexpr float STEP = 0.4f / (N - 1);
void Tidy(bool up);
void ResetCurve();
void Bend(float x0, float want, float sigma);
void MoveKnot(int k, float y);
void SaveCurve();
void LoadCurve();
float Preset(int p, float x);
void ApplyPreset(int p);
bool IsPreset(int p);
using Shape = std::array<float, N>;
extern std::vector<Shape> g_undo;
extern std::mutex g_undoLock;
extern std::atomic<bool> g_learn;
Shape Snapshot();
void Remember(const Shape& s);
bool CanUndo();
void Undo();
