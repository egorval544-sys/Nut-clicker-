// Процедурные мопсы и мопсо-иконки, нарисованные через ImDrawList.
#pragma once

#include "imgui.h"
#include "bt/Bluetooth.h"

namespace pug {

enum class Mood { Neutral, Happy, Sad, Sleepy, Surprised, Sniff, Wink };

enum class Prop {
    None, Headphones, Keyboard, Mouse, Gamepad, Speaker, Phone, Computer, Watch, Tablet, Tv, Printer, Question, Bluetooth
};

struct Look {
    Mood  mood   = Mood::Neutral;
    Prop  prop   = Prop::None;
    bool  black  = false;   // чёрный мопс
    float time   = 0.f;     // для анимаций (секунды)
    float blink  = 0.f;     // 0..1 — насколько закрыты глаза
    float tilt   = 0.f;     // наклон головы, радианы
    float lookX  = 0.f;     // направление взгляда -1..1
    float lookY  = 0.f;
    float alpha  = 1.f;
    ImU32 accent = IM_COL32(240, 108, 155, 255);  // цвет аксессуаров
    bool  shadow = true;
};

// Мопс вписывается в квадрат size×size с центром center.
void DrawPug(ImDrawList* dl, ImVec2 center, float size, const Look& look);

void DrawPaw(ImDrawList* dl, ImVec2 center, float size, ImU32 col, float angle = 0.f);
void DrawBone(ImDrawList* dl, ImVec2 center, float length, float thickness, ImU32 col, float angle = 0.f);
// Батарейка-косточка: заполнена на level (0..1).
void DrawBatteryBone(ImDrawList* dl, ImVec2 min, ImVec2 max, float level, ImU32 fill, ImU32 empty);
// Сила сигнала — четыре лапки.
void DrawSignalPaws(ImDrawList* dl, ImVec2 pos, float height, int level, ImU32 on, ImU32 off);
// Индикатор ожидания: крутящаяся дуга с лапкой.
void DrawSpinner(ImDrawList* dl, ImVec2 center, float radius, ImU32 col, float time, float thickness = 0.f);

enum class Icon {
    Paw, Keyboard, Mouse, Headphones, Gamepad, Speaker, Phone, Computer, Watch, Tablet, Tv, Printer, Unknown,
    Bone, Gear, Info, Search, Bluetooth, Radar, Close, Check, Trash, Heart, Moon, Sun, Plug, Unplug, Sparkle, Shield
};
void DrawIcon(ImDrawList* dl, Icon icon, ImVec2 center, float size, ImU32 col);

Prop  PropForKind(bt::DeviceKind k);
Icon  IconForKind(bt::DeviceKind k);
float BlinkCurve(float time, unsigned seed);   // периодическое моргание 0..1

} // namespace pug
