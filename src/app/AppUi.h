// Внутренние помощники главного экрана — общие для App*.cpp.
#pragma once

#include "App.h"
#include "PugArt.h"
#include "Theme.h"
#include "Widgets.h"
#include "gfx/Glass.h"

#include "imgui_internal.h"

#include <string>

namespace appui {

using ui::Px;

// «Слои» — окна без рамок и фона, которые раскладывает сам App.
constexpr ImGuiWindowFlags kLayerFlags =
    ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground |
    ImGuiWindowFlags_NoFocusOnAppearing;

// Состояние устройства словами и цветом.
ImVec4      StatusColor(const bt::Device& d);
std::string StatusText(const bt::Device& d);
ImU32       KindAccent(bt::DeviceKind k);       // цвет аксессуаров мопса для типа устройства
unsigned    Hash(const std::string& s);
std::string Fold(const std::string& s);         // нижний регистр (латиница + кириллица, ё→е) для поиска
const char* Plural(int n, const char* one, const char* few, const char* many);
float       EaseOut(float t);                   // 1-(1-t)^3
float       EaseOutBack(float t);               // с лёгким перелётом

// Ширина плашки статуса — та же формула, что в ui::StatusChip.
float ChipWidth(const char* text, float height);

// Стеклянная карточка, высота которой становится известна после содержимого:
// содержимое рисуется во второй канал ImDrawList, стекло — потом в первый.
struct GlassCard {
    ImDrawList* dl = nullptr;
    ImVec2 start{0, 0};
    float width = 0.f, pad = 0.f, radius = 0.f;
};
void BeginGlassCard(GlassCard& c, float width, float pad = 0.f);
void EndGlassCard(GlassCard& c, float gapAfter);

// Элементы карточек.
void CardTitle(const char* title, pug::Icon icon, float width);
bool RowToggle(const char* id, const char* label, const char* desc, bool* v, float width, bool disabled = false);
bool RowSegmented(const char* id, const char* label, const char* desc, int* cur, const char* const* labels, int count,
                  float width, float segWidth);
bool RowSlider(const char* id, const char* label, float* v, float vmin, float vmax, const char* fmt, float width);
void RowValue(const char* label, const std::string& value, float width, bool last = false);
void Paragraph(const char* text, float width, ImVec4 col, float size = 14.f, ImFont* font = nullptr);
void Gap(float h);

// Многострочный текст, выровненный по центру.
float CenteredText(ImDrawList* dl, ImFont* f, float size, ImVec2 topCenter, float wrap, ImU32 col, const char* text,
                   bool draw = true);

// Клавиша для кодов сопряжения.
void Keycap(ImDrawList* dl, ImVec2 mn, ImVec2 mx, const char* label, float pressed, float highlight);

} // namespace appui
