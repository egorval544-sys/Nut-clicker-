// Две мопсо-темы: «Палевый мопс» (светлая) и «Чёрный мопс» (тёмная).
#pragma once

#include "imgui.h"
#include "gfx/Glass.h"

namespace theme {

struct Palette {
    bool   dark = false;
    ImVec4 text, textDim, textFaint;
    ImVec4 accent, accentText, pink, good, warn, bad;
    ImVec4 glassTint;       // боковая панель, тулбар
    ImVec4 cardTint;        // карточки устройств
    ImVec4 strongTint;      // инспектор, модальные окна
    ImVec4 control, controlHover, controlBorder;
    ImVec4 dimTint;         // подложка модальных окон
    gfx::WallpaperTheme wallpaper;
};

void SetDark(bool dark);
const Palette& Get();

// Применить стиль ImGui (цвета + размеры) с учётом масштаба интерфейса.
void ApplyImGuiStyle(float scale);

ImU32 Col(const ImVec4& c, float alphaMul = 1.f);

} // namespace theme
