// Мопсо-виджеты в стиле Liquid Glass поверх Dear ImGui.
#pragma once

#include "imgui.h"
#include "PugArt.h"

#include <string>

namespace ui {

// ---- Контекст -----------------------------------------------------------------
void    SetFonts(ImFont* regular, ImFont* bold);
ImFont* Regular();
ImFont* Bold();
void    SetScale(float s);
float   S();
inline float Px(float v) { return v * S(); }
float   Time();

// ---- Анимации ----------------------------------------------------------------
// Плавное приближение к цели (экспоненциально), speed — «1/секунда».
float Approach(ImGuiID id, float target, float speed = 12.f);
// Пружина с лёгким перелётом. velocity (необязательно) — текущая скорость.
float Spring(ImGuiID id, float target, float stiffness = 260.f, float damping = 22.f, float* velocity = nullptr);
void  AnimSet(ImGuiID id, float value);
ImGuiID Id(const char* s);           // хэш строки относительно текущего ID-стека
ImGuiID Id(const char* s, int n);

// ---- Текст ---------------------------------------------------------------------
ImVec2 Measure(ImFont* f, float size, const char* s, const char* e = nullptr, float wrap = 0.f);
void   Text(ImDrawList* dl, ImFont* f, float size, ImVec2 pos, ImU32 col, const char* s, const char* e = nullptr,
            float wrap = 0.f);
void   TextCentered(ImDrawList* dl, ImFont* f, float size, ImVec2 center, ImU32 col, const char* s);
std::string Ellipsize(ImFont* f, float size, const std::string& s, float maxWidth);

// ---- Контролы ------------------------------------------------------------------
enum class Tone { Neutral, Accent, Good, Danger, Ghost };

struct ButtonOpts {
    Tone      tone     = Tone::Neutral;
    bool      hasIcon  = false;
    pug::Icon icon     = pug::Icon::Paw;
    bool      glass    = false;   // настоящее стекло (шейдер)
    bool      busy     = false;   // крутилка вместо иконки, кнопка неактивна
    bool      spinner  = false;   // крутилка вместо иконки, но кнопку можно нажать
    bool      disabled = false;
    float     fontSize = 15.f;    // в пунктах
};

bool Button(const char* id, const char* label, ImVec2 size, const ButtonOpts& o = {});
bool IconButton(const char* id, pug::Icon icon, float size, Tone tone = Tone::Ghost, const char* tooltip = nullptr);
bool Toggle(const char* id, bool* v, bool disabled = false);
bool Segmented(const char* id, int* current, const char* const* labels, int count, float width);
bool Slider(const char* id, float* v, float vmin, float vmax, float width, const char* fmt);
bool SearchField(const char* id, char* buf, size_t bufSize, float width, const char* hint, bool focusNow);

void StatusChip(ImDrawList* dl, ImVec2 pos, float height, const char* text, ImVec4 col, bool pulse, bool spinner,
                float* outWidth = nullptr);
void Tooltip(const char* text);

// Подложка «внутреннего» стеклянного контрола (рисуется ImDrawList, без шейдера).
void ControlCapsule(ImDrawList* dl, ImVec2 mn, ImVec2 mx, float rounding, float hover, float press, Tone tone,
                    float alpha = 1.f);

} // namespace ui
