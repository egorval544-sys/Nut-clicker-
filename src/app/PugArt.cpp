#include "PugArt.h"

#include <algorithm>
#include <cmath>

namespace pug {
namespace {

constexpr float kPi = 3.14159265358979f;

ImU32 WithAlpha(ImU32 c, float a)
{
    const int alpha = int(((c >> IM_COL32_A_SHIFT) & 0xFF) * std::clamp(a, 0.f, 1.f));
    return (c & ~IM_COL32_A_MASK) | (ImU32(alpha) << IM_COL32_A_SHIFT);
}

ImU32 Mix(ImU32 a, ImU32 b, float t)
{
    ImVec4 ca = ImGui::ColorConvertU32ToFloat4(a), cb = ImGui::ColorConvertU32ToFloat4(b);
    return ImGui::ColorConvertFloat4ToU32(ImVec4(ca.x + (cb.x - ca.x) * t, ca.y + (cb.y - ca.y) * t,
                                                 ca.z + (cb.z - ca.z) * t, ca.w + (cb.w - ca.w) * t));
}

// Залить текущий путь. ImGui ждёт обход по часовой стрелке (на экране): иначе вогнутая
// заливка закрашивает выемки (серп луны становился кругом), а сглаживание уходит внутрь.
// Зеркальные фигуры (левое/правое ухо) закручены в разные стороны — разворачиваем по площади.
void FillPath(ImDrawList* dl, ImU32 col, bool concave)
{
    ImVector<ImVec2>& p = dl->_Path;
    float area2 = 0.f;
    for (int i = 0, j = p.Size - 1; i < p.Size; j = i++) area2 += p[j].x * p[i].y - p[i].x * p[j].y;
    if (area2 < 0.f) std::reverse(p.begin(), p.end());
    if (concave) dl->PathFillConcave(col);
    else dl->PathFillConvex(col);
}

struct Colors {
    ImU32 fur, furLight, furShade, mask, muzzle, line, eye, tongue, blush, wrinkle, rim;
};

Colors MakeColors(bool black, float a)
{
    Colors c;
    if (!black) {
        c.fur      = IM_COL32(233, 195, 155, 255);
        c.furLight = IM_COL32(246, 220, 188, 255);
        c.furShade = IM_COL32(212, 163, 115, 255);
        c.mask     = IM_COL32(58, 42, 34, 255);
        c.muzzle   = IM_COL32(84, 62, 50, 255);
        c.line     = IM_COL32(33, 23, 18, 255);
        c.eye      = IM_COL32(30, 20, 16, 255);
        c.wrinkle  = IM_COL32(176, 124, 82, 255);
        c.rim      = IM_COL32(255, 255, 255, 0);
    } else {
        c.fur      = IM_COL32(52, 47, 50, 255);
        c.furLight = IM_COL32(74, 68, 72, 255);
        c.furShade = IM_COL32(36, 32, 35, 255);
        c.mask     = IM_COL32(22, 19, 21, 255);
        c.muzzle   = IM_COL32(30, 27, 29, 255);
        c.line     = IM_COL32(8, 7, 8, 255);
        c.eye      = IM_COL32(10, 9, 10, 255);
        c.wrinkle  = IM_COL32(92, 84, 89, 255);
        c.rim      = IM_COL32(255, 236, 222, 120);
    }
    c.tongue = IM_COL32(242, 128, 154, 255);
    c.blush  = IM_COL32(255, 120, 150, 90);
    for (ImU32* p : {&c.fur, &c.furLight, &c.furShade, &c.mask, &c.muzzle, &c.line, &c.eye, &c.tongue, &c.blush,
                     &c.wrinkle, &c.rim})
        *p = WithAlpha(*p, a);
    return c;
}

// Система координат «в головах»: ширина головы = 1, центр головы = (0,0), Y вниз.
struct Xf {
    ImVec2 c;
    float  k, cs, sn;
    ImVec2 P(float x, float y) const { return ImVec2(c.x + (x * cs - y * sn) * k, c.y + (x * sn + y * cs) * k); }
    float  L(float v) const { return v * k; }
    float  rot() const { return std::atan2(sn, cs); }
};

void Ellipse(ImDrawList* dl, const Xf& x, float cx, float cy, float rx, float ry, ImU32 col, float extraRot = 0.f)
{
    dl->AddEllipseFilled(x.P(cx, cy), ImVec2(x.L(rx), x.L(ry)), col, x.rot() + extraRot);
}

void Circle(ImDrawList* dl, const Xf& x, float cx, float cy, float r, ImU32 col)
{
    dl->AddCircleFilled(x.P(cx, cy), x.L(r), col);
}

void Quad(ImDrawList* dl, const Xf& x, float x0, float y0, float cx, float cy, float x1, float y1, ImU32 col, float th)
{
    dl->AddBezierQuadratic(x.P(x0, y0), x.P(cx, cy), x.P(x1, y1), col, std::max(1.0f, x.L(th)), 0, ImDrawFlags_AALineEnds);
}

void Arc(ImDrawList* dl, const Xf& x, float cx, float cy, float r, float a0, float a1, ImU32 col, float th)
{
    const int n = 18;
    ImVec2 pts[n + 1];
    for (int i = 0; i <= n; ++i) {
        const float a = a0 + (a1 - a0) * float(i) / float(n);
        pts[i] = x.P(cx + std::cos(a) * r, cy + std::sin(a) * r);
    }
    dl->AddPolyline(pts, n + 1, col, std::max(1.0f, x.L(th)), ImDrawFlags_AALineEnds);
}

void RoundRect(ImDrawList* dl, const Xf& x, float cx, float cy, float w, float h, float r, ImU32 col, float extraRot = 0.f)
{
    // Повёрнутый скруглённый прямоугольник — собираем путь вручную.
    const float hw = w * 0.5f, hh = h * 0.5f;
    r = std::min(r, std::min(hw, hh));
    const float cs = std::cos(extraRot), sn = std::sin(extraRot);
    auto L = [&](float px, float py) { return x.P(cx + px * cs - py * sn, cy + px * sn + py * cs); };
    const int seg = 6;
    struct Corner { float x, y, a0; } corners[4] = {
        {hw - r, -hh + r, -kPi * 0.5f}, {hw - r, hh - r, 0.f}, {-hw + r, hh - r, kPi * 0.5f}, {-hw + r, -hh + r, kPi}};
    for (const Corner& cr : corners)
        for (int i = 0; i <= seg; ++i) {
            const float a = cr.a0 + (kPi * 0.5f) * float(i) / float(seg);
            dl->PathLineTo(L(cr.x + std::cos(a) * r, cr.y + std::sin(a) * r));
        }
    FillPath(dl, col, false);
}

void SuperEllipse(ImDrawList* dl, const Xf& x, float cx, float cy, float a, float b, float n, float jowl, ImU32 col)
{
    const int segs = 64;
    for (int i = 0; i < segs; ++i) {
        const float t = float(i) / float(segs) * 2.f * kPi;
        const float ct = std::cos(t), st = std::sin(t);
        float px = a * (ct < 0 ? -1.f : 1.f) * std::pow(std::fabs(ct), 2.f / n);
        const float py = b * (st < 0 ? -1.f : 1.f) * std::pow(std::fabs(st), 2.f / n);
        if (py > 0) px *= 1.f + jowl * (py / b);
        dl->PathLineTo(x.P(cx + px, cy + py));
    }
    FillPath(dl, col, false);
}

void Ear(ImDrawList* dl, const Xf& x, float side, ImU32 col, ImU32 fold, float flap)
{
    const float s = side;
    dl->PathLineTo(x.P(s * -0.19f, -0.405f));
    dl->PathBezierCubicCurveTo(x.P(s * -0.36f, -0.52f - flap * 0.02f), x.P(s * -0.58f, -0.38f), x.P(s * -0.57f, -0.20f + flap * 0.03f));
    dl->PathBezierCubicCurveTo(x.P(s * -0.56f, -0.10f), x.P(s * -0.42f, -0.12f), x.P(s * -0.31f, -0.235f));
    dl->PathLineTo(x.P(s * -0.19f, -0.405f));
    FillPath(dl, col, true);
    Quad(dl, x, s * -0.30f, -0.37f, s * -0.47f, -0.36f, s * -0.50f, -0.22f, fold, 0.018f);
}

// Чтобы не путаться с зеркальностью, рисуем «музыкальную ноту».
void Note(ImDrawList* dl, ImVec2 p, float s, ImU32 col)
{
    dl->AddEllipseFilled(ImVec2(p.x, p.y + s * 0.38f), ImVec2(s * 0.20f, s * 0.15f), col, -0.4f);
    dl->AddLine(ImVec2(p.x + s * 0.17f, p.y + s * 0.36f), ImVec2(p.x + s * 0.17f, p.y - s * 0.30f), col, std::max(1.f, s * 0.08f));
    dl->AddBezierQuadratic(ImVec2(p.x + s * 0.17f, p.y - s * 0.30f), ImVec2(p.x + s * 0.40f, p.y - s * 0.18f),
                           ImVec2(p.x + s * 0.34f, p.y + s * 0.02f), col, std::max(1.f, s * 0.08f));
}

void PawsOnTop(ImDrawList* dl, const Xf& x, float y, float spread, const Colors& c)
{
    for (float side : {-1.f, 1.f}) {
        Ellipse(dl, x, side * spread, y, 0.125f, 0.085f, c.fur);
        Ellipse(dl, x, side * spread, y - 0.02f, 0.10f, 0.05f, c.furLight);
        for (int t = -1; t <= 1; ++t)
            Quad(dl, x, side * spread + t * 0.045f, y + 0.02f, side * spread + t * 0.047f, y + 0.05f, side * spread + t * 0.05f,
                 y + 0.07f, c.furShade, 0.014f);
    }
}

void DrawProp(ImDrawList* dl, const Xf& x, Prop prop, const Colors& c, ImU32 accent, float a, float time, bool front)
{
    const ImU32 dark  = WithAlpha(IM_COL32(52, 48, 62, 255), a);
    const ImU32 dark2 = WithAlpha(IM_COL32(78, 74, 92, 255), a);
    const ImU32 light = WithAlpha(IM_COL32(236, 233, 245, 255), a);
    const ImU32 acc   = WithAlpha(accent, a);
    const ImU32 acc2  = Mix(acc, WithAlpha(IM_COL32(255, 255, 255, 255), a), 0.35f);

    switch (prop) {
    case Prop::Headphones:
        if (!front) return;
        Arc(dl, x, 0.f, -0.04f, 0.565f, kPi + 0.32f, 2.f * kPi - 0.32f, dark, 0.075f);
        Arc(dl, x, 0.f, -0.04f, 0.565f, kPi + 0.55f, 2.f * kPi - 0.55f, dark2, 0.03f);
        for (float s : {-1.f, 1.f}) {
            RoundRect(dl, x, s * 0.545f, 0.02f, 0.17f, 0.31f, 0.075f, acc);
            RoundRect(dl, x, s * 0.50f, 0.02f, 0.07f, 0.24f, 0.035f, acc2);
        }
        break;
    case Prop::Keyboard: {
        if (!front) return;
        RoundRect(dl, x, 0.f, 0.66f, 1.10f, 0.30f, 0.07f, dark);
        for (int row = 0; row < 3; ++row)
            for (int col = 0; col < 9; ++col) {
                const float kx = -0.44f + col * 0.11f + (row == 1 ? 0.03f : 0.f);
                const float ky = 0.575f + row * 0.085f;
                if (row == 2 && col >= 2 && col <= 6) {
                    if (col == 2) RoundRect(dl, x, 0.f, ky, 0.50f, 0.062f, 0.02f, light);
                    continue;
                }
                RoundRect(dl, x, kx, ky, 0.085f, 0.062f, 0.02f, (row + col) % 7 == 3 ? acc : light);
            }
        const float tap = std::sin(time * 7.0f) * 0.012f;
        PawsOnTop(dl, x, 0.555f + tap, 0.24f, c);
        break;
    }
    case Prop::Mouse: {
        if (!front) return;
        dl->AddBezierCubic(x.P(0.48f, 0.38f), x.P(0.52f, 0.12f), x.P(0.78f, 0.20f), x.P(0.72f, -0.08f), dark,
                           std::max(1.f, x.L(0.025f)));
        Ellipse(dl, x, 0.46f, 0.58f, 0.15f, 0.21f, light, -0.25f);
        Ellipse(dl, x, 0.46f, 0.58f, 0.15f, 0.21f, WithAlpha(IM_COL32(0, 0, 0, 30), a), -0.25f);
        Ellipse(dl, x, 0.455f, 0.57f, 0.125f, 0.185f, light, -0.25f);
        Quad(dl, x, 0.40f, 0.43f, 0.425f, 0.50f, 0.44f, 0.56f, dark2, 0.018f);
        RoundRect(dl, x, 0.415f, 0.475f, 0.035f, 0.07f, 0.017f, acc, -0.25f);
        Ellipse(dl, x, 0.30f, 0.62f, 0.11f, 0.08f, c.fur, 0.3f);
        break;
    }
    case Prop::Gamepad: {
        if (!front) return;
        Circle(dl, x, -0.36f, 0.72f, 0.16f, dark);
        Circle(dl, x, 0.36f, 0.72f, 0.16f, dark);
        RoundRect(dl, x, 0.f, 0.64f, 0.86f, 0.28f, 0.13f, dark);
        RoundRect(dl, x, -0.30f, 0.64f, 0.16f, 0.05f, 0.015f, light);
        RoundRect(dl, x, -0.30f, 0.64f, 0.05f, 0.16f, 0.015f, light);
        const ImU32 btn[4] = {acc, WithAlpha(IM_COL32(120, 210, 170, 255), a), WithAlpha(IM_COL32(120, 170, 255, 255), a),
                              WithAlpha(IM_COL32(255, 210, 110, 255), a)};
        Circle(dl, x, 0.30f, 0.585f, 0.032f, btn[0]);
        Circle(dl, x, 0.36f, 0.64f, 0.032f, btn[1]);
        Circle(dl, x, 0.30f, 0.695f, 0.032f, btn[2]);
        Circle(dl, x, 0.24f, 0.64f, 0.032f, btn[3]);
        PawsOnTop(dl, x, 0.555f, 0.30f, c);
        break;
    }
    case Prop::Speaker: {
        if (!front) return;
        const float bob = std::sin(time * 3.0f);
        Note(dl, x.P(0.58f, -0.46f + bob * 0.02f), x.L(0.22f), acc);
        Note(dl, x.P(-0.66f, -0.30f - bob * 0.02f), x.L(0.17f), acc2);
        RoundRect(dl, x, 0.47f, 0.52f, 0.28f, 0.38f, 0.06f, dark);
        Circle(dl, x, 0.47f, 0.58f, 0.095f, dark2);
        Circle(dl, x, 0.47f, 0.58f, 0.045f, light);
        Circle(dl, x, 0.47f, 0.42f, 0.04f, dark2);
        break;
    }
    case Prop::Phone:
        if (!front) return;
        RoundRect(dl, x, 0.47f, 0.50f, 0.26f, 0.46f, 0.06f, dark, 0.2f);
        RoundRect(dl, x, 0.47f, 0.50f, 0.21f, 0.37f, 0.035f, acc2, 0.2f);
        Ellipse(dl, x, 0.36f, 0.62f, 0.11f, 0.08f, c.fur, 0.4f);
        break;
    case Prop::Computer:
        if (!front) return;
        RoundRect(dl, x, 0.f, 0.60f, 0.86f, 0.34f, 0.04f, dark);
        RoundRect(dl, x, 0.f, 0.60f, 0.76f, 0.26f, 0.02f, acc2);
        RoundRect(dl, x, 0.f, 0.80f, 1.04f, 0.07f, 0.03f, dark2);
        PawsOnTop(dl, x, 0.76f, 0.28f, c);
        break;
    case Prop::Watch:
        if (!front) return;
        RoundRect(dl, x, 0.46f, 0.55f, 0.12f, 0.46f, 0.05f, acc);
        Circle(dl, x, 0.46f, 0.55f, 0.13f, dark);
        Circle(dl, x, 0.46f, 0.55f, 0.105f, light);
        dl->AddLine(x.P(0.46f, 0.55f), x.P(0.46f, 0.48f), dark, std::max(1.f, x.L(0.02f)));
        dl->AddLine(x.P(0.46f, 0.55f), x.P(0.51f, 0.57f), dark, std::max(1.f, x.L(0.02f)));
        break;
    case Prop::Tablet:
        if (!front) return;
        RoundRect(dl, x, 0.40f, 0.55f, 0.44f, 0.32f, 0.04f, dark, -0.15f);
        RoundRect(dl, x, 0.40f, 0.55f, 0.38f, 0.26f, 0.02f, acc2, -0.15f);
        dl->AddLine(x.P(0.62f, 0.30f), x.P(0.42f, 0.62f), acc, std::max(1.f, x.L(0.04f)));
        break;
    case Prop::Tv:
        if (!front) return;
        dl->AddLine(x.P(0.42f, 0.30f), x.P(0.34f, 0.18f), dark, std::max(1.f, x.L(0.02f)));
        dl->AddLine(x.P(0.50f, 0.30f), x.P(0.60f, 0.17f), dark, std::max(1.f, x.L(0.02f)));
        RoundRect(dl, x, 0.46f, 0.50f, 0.42f, 0.32f, 0.05f, dark);
        RoundRect(dl, x, 0.45f, 0.50f, 0.32f, 0.24f, 0.03f, acc2);
        break;
    case Prop::Printer:
        if (!front) return;
        RoundRect(dl, x, 0.46f, 0.42f, 0.24f, 0.14f, 0.02f, light);
        RoundRect(dl, x, 0.46f, 0.55f, 0.40f, 0.20f, 0.05f, dark);
        RoundRect(dl, x, 0.46f, 0.66f, 0.26f, 0.10f, 0.02f, light);
        Circle(dl, x, 0.60f, 0.53f, 0.022f, acc);
        break;
    case Prop::Question: {
        if (!front) return;
        const float bob = std::sin(time * 2.5f) * 0.02f;
        Circle(dl, x, 0.50f, -0.46f + bob, 0.17f, WithAlpha(IM_COL32(255, 255, 255, 230), a));
        Circle(dl, x, 0.36f, -0.28f + bob, 0.045f, WithAlpha(IM_COL32(255, 255, 255, 230), a));
        Arc(dl, x, 0.50f, -0.50f + bob, 0.065f, kPi * 1.0f, kPi * 2.35f, acc, 0.035f);
        dl->AddLine(x.P(0.50f + 0.065f * std::cos(kPi * 2.35f), -0.50f + bob + 0.065f * std::sin(kPi * 2.35f)),
                    x.P(0.50f, -0.425f + bob), acc, std::max(1.f, x.L(0.035f)));
        Circle(dl, x, 0.50f, -0.37f + bob, 0.022f, acc);
        break;
    }
    case Prop::Bluetooth: {
        if (!front) return;
        Circle(dl, x, 0.48f, -0.44f, 0.17f, acc);
        const ImU32 w = WithAlpha(IM_COL32(255, 255, 255, 255), a);
        const float th = 0.026f;
        ImVec2 pts[6] = {x.P(0.43f, -0.49f), x.P(0.53f, -0.39f), x.P(0.48f, -0.34f), x.P(0.48f, -0.54f), x.P(0.53f, -0.49f),
                         x.P(0.43f, -0.39f)};
        dl->AddPolyline(pts, 6, w, std::max(1.f, x.L(th)), ImDrawFlags_AALineEnds);
        break;
    }
    default:
        break;
    }
}

} // namespace

float BlinkCurve(float time, unsigned seed)
{
    const float period = 3.2f + float(seed % 7) * 0.45f;
    const float t = std::fmod(time + float(seed % 13) * 0.37f, period);
    const float d = 0.16f;
    if (t > d) return 0.f;
    const float x = t / d;
    return std::sin(x * kPi);
}

Prop PropForKind(bt::DeviceKind k)
{
    switch (k) {
    case bt::DeviceKind::Keyboard:   return Prop::Keyboard;
    case bt::DeviceKind::Mouse:      return Prop::Mouse;
    case bt::DeviceKind::Gamepad:    return Prop::Gamepad;
    case bt::DeviceKind::Headphones: return Prop::Headphones;
    case bt::DeviceKind::Speaker:    return Prop::Speaker;
    case bt::DeviceKind::Phone:      return Prop::Phone;
    case bt::DeviceKind::Computer:   return Prop::Computer;
    case bt::DeviceKind::Watch:      return Prop::Watch;
    case bt::DeviceKind::Tablet:     return Prop::Tablet;
    case bt::DeviceKind::Tv:         return Prop::Tv;
    case bt::DeviceKind::Printer:    return Prop::Printer;
    default:                         return Prop::Question;
    }
}

Icon IconForKind(bt::DeviceKind k)
{
    switch (k) {
    case bt::DeviceKind::Keyboard:   return Icon::Keyboard;
    case bt::DeviceKind::Mouse:      return Icon::Mouse;
    case bt::DeviceKind::Gamepad:    return Icon::Gamepad;
    case bt::DeviceKind::Headphones: return Icon::Headphones;
    case bt::DeviceKind::Speaker:    return Icon::Speaker;
    case bt::DeviceKind::Phone:      return Icon::Phone;
    case bt::DeviceKind::Computer:   return Icon::Computer;
    case bt::DeviceKind::Watch:      return Icon::Watch;
    case bt::DeviceKind::Tablet:     return Icon::Tablet;
    case bt::DeviceKind::Tv:         return Icon::Tv;
    case bt::DeviceKind::Printer:    return Icon::Printer;
    default:                         return Icon::Unknown;
    }
}

void DrawPug(ImDrawList* dl, ImVec2 center, float size, const Look& look)
{
    const float a = look.alpha;
    if (a <= 0.01f) return;
    const Colors c = MakeColors(look.black, a);

    const bool bottomProp = look.prop == Prop::Keyboard || look.prop == Prop::Gamepad || look.prop == Prop::Computer;
    const bool sideProp = look.prop == Prop::Mouse || look.prop == Prop::Phone || look.prop == Prop::Watch ||
                          look.prop == Prop::Tablet || look.prop == Prop::Tv || look.prop == Prop::Printer ||
                          look.prop == Prop::Speaker;
    float k = size * 0.80f;
    ImVec2 hc = center;
    if (bottomProp) { k = size * 0.64f; hc.y -= size * 0.13f; }
    else if (sideProp) { k = size * 0.70f; hc.x -= size * 0.07f; hc.y -= size * 0.05f; }
    else if (look.prop == Prop::Headphones) { k = size * 0.74f; hc.y += size * 0.02f; }

    // Мягкое «дыхание» и наклон
    const float breathe = 1.f + 0.012f * std::sin(look.time * 2.1f);
    Xf x{hc, k * breathe, std::cos(look.tilt), std::sin(look.tilt)};

    if (look.shadow)
        dl->AddEllipseFilled(ImVec2(hc.x, hc.y + k * 0.47f), ImVec2(k * 0.40f, k * 0.07f), WithAlpha(IM_COL32(0, 0, 0, 40), a));

    DrawProp(dl, x, look.prop, c, look.accent, a, look.time, false);

    // Голова
    if (look.black) SuperEllipse(dl, x, 0.f, 0.f, 0.515f, 0.445f, 2.5f, 0.06f, c.rim);
    SuperEllipse(dl, x, 0.f, 0.f, 0.50f, 0.43f, 2.5f, 0.06f, c.fur);
    Ellipse(dl, x, 0.f, -0.18f, 0.32f, 0.17f, WithAlpha(c.furLight, 0.75f));
    Ellipse(dl, x, -0.30f, 0.20f, 0.14f, 0.12f, WithAlpha(c.furShade, 0.55f));
    Ellipse(dl, x, 0.30f, 0.20f, 0.14f, 0.12f, WithAlpha(c.furShade, 0.55f));

    // Ромбик на лбу и морщинки
    Ellipse(dl, x, 0.f, -0.315f, 0.055f, 0.038f, WithAlpha(c.mask, 0.45f));
    const bool sad = look.mood == Mood::Sad;
    Quad(dl, x, -0.105f, -0.205f, 0.f, sad ? -0.235f : -0.255f, 0.105f, -0.205f, c.wrinkle, 0.022f);
    Quad(dl, x, -0.07f, -0.15f, 0.f, -0.18f, 0.07f, -0.15f, c.wrinkle, 0.02f);
    Quad(dl, x, -0.13f, -0.255f, -0.17f, -0.20f, -0.155f, -0.145f, WithAlpha(c.wrinkle, 0.7f), 0.016f);
    Quad(dl, x, 0.13f, -0.255f, 0.17f, -0.20f, 0.155f, -0.145f, WithAlpha(c.wrinkle, 0.7f), 0.016f);

    // Маска вокруг глаз и морда
    Ellipse(dl, x, -0.20f, -0.05f, 0.14f, 0.13f, WithAlpha(c.mask, 0.88f));
    Ellipse(dl, x, 0.20f, -0.05f, 0.14f, 0.13f, WithAlpha(c.mask, 0.88f));
    Ellipse(dl, x, 0.f, 0.155f, 0.265f, 0.19f, c.muzzle);
    Quad(dl, x, -0.21f, 0.045f, 0.f, -0.035f, 0.21f, 0.045f, c.fur, 0.05f);
    Quad(dl, x, -0.17f, 0.05f, 0.f, -0.005f, 0.17f, 0.05f, c.furShade, 0.018f);

    // Глаза
    const float blink = std::clamp(look.blink, 0.f, 1.f);
    const float ex = 0.20f, ey = -0.055f;
    for (int side = -1; side <= 1; side += 2) {
        const float cx = ex * side;
        Mood m = look.mood;
        if (m == Mood::Wink && side == 1) m = Mood::Happy;
        if (m == Mood::Happy) {
            Arc(dl, x, cx, ey + 0.035f, 0.07f, kPi + 0.35f, 2.f * kPi - 0.35f, c.eye, 0.038f);
            continue;
        }
        if (m == Mood::Sleepy) {
            Arc(dl, x, cx, ey - 0.02f, 0.065f, 0.35f, kPi - 0.35f, c.eye, 0.032f);
            continue;
        }
        float r = 0.105f;
        if (m == Mood::Surprised) r = 0.118f;
        float open = 1.f - blink;
        if (m == Mood::Sniff) open *= 0.55f;
        if (open < 0.12f) {
            Arc(dl, x, cx, ey - 0.01f, 0.07f, 0.4f, kPi - 0.4f, c.eye, 0.03f);
            continue;
        }
        Ellipse(dl, x, cx, ey, r * 1.06f, r * 1.06f * open, WithAlpha(IM_COL32(250, 248, 245, 255), a));
        const float px = cx + look.lookX * 0.022f, py = ey + look.lookY * 0.018f;
        Ellipse(dl, x, px, py, r * 0.95f, r * 0.95f * open, c.eye);
        if (open > 0.4f) {
            Circle(dl, x, px + 0.036f, py - 0.036f * open, r * 0.32f, WithAlpha(IM_COL32(255, 255, 255, 235), a));
            Circle(dl, x, px - 0.03f, py + 0.03f * open, r * 0.13f, WithAlpha(IM_COL32(255, 255, 255, 200), a));
        }
        if (m == Mood::Sad) {
            // Грустные веки
            dl->PathLineTo(x.P(cx - side * 0.13f, ey - 0.13f));
            dl->PathLineTo(x.P(cx + side * 0.13f, ey - 0.13f));
            dl->PathLineTo(x.P(cx + side * 0.13f, ey - 0.02f));
            FillPath(dl, WithAlpha(c.mask, 1.0f), false);
        }
        if (m == Mood::Surprised)
            Arc(dl, x, cx, ey - 0.06f, 0.11f, kPi + 0.6f, 2.f * kPi - 0.6f, c.wrinkle, 0.022f);
    }

    // Нос
    const float sniff = look.mood == Mood::Sniff ? std::sin(look.time * 22.f) * 0.008f : 0.f;
    Ellipse(dl, x, 0.f, 0.078f + sniff, 0.082f, 0.052f, c.line);
    Ellipse(dl, x, -0.025f, 0.066f + sniff, 0.03f, 0.014f, WithAlpha(IM_COL32(255, 255, 255, 90), a));
    Ellipse(dl, x, -0.03f, 0.088f + sniff, 0.014f, 0.01f, WithAlpha(IM_COL32(0, 0, 0, 255), a));
    Ellipse(dl, x, 0.03f, 0.088f + sniff, 0.014f, 0.01f, WithAlpha(IM_COL32(0, 0, 0, 255), a));
    if (look.mood == Mood::Sniff) {
        const float ph = std::fmod(look.time * 1.8f, 1.f);
        for (int side = -1; side <= 1; side += 2) {
            const float o = 0.06f + ph * 0.05f;
            Arc(dl, x, side * (0.10f + o), 0.07f, 0.05f, side > 0 ? -0.9f : kPi - 0.9f + 0.0f,
                side > 0 ? 0.9f : kPi + 0.9f, WithAlpha(c.line, (1.f - ph) * 0.8f), 0.016f);
        }
    }

    // Рот и язык
    const bool tongue = look.mood == Mood::Happy || look.mood == Mood::Wink;
    if (tongue) {
        Ellipse(dl, x, 0.f, 0.235f, 0.055f, 0.072f, c.tongue);
        Ellipse(dl, x, 0.f, 0.205f, 0.055f, 0.03f, Mix(c.tongue, c.line, 0.25f));
        dl->AddLine(x.P(0.f, 0.205f), x.P(0.f, 0.262f), Mix(c.tongue, c.line, 0.35f), std::max(1.f, x.L(0.012f)));
    }
    if (look.mood == Mood::Surprised) {
        Ellipse(dl, x, 0.f, 0.21f, 0.04f, 0.045f, c.line);
    } else {
        dl->AddLine(x.P(0.f, 0.125f), x.P(0.f, 0.172f), c.line, std::max(1.f, x.L(0.02f)));
        const float down = sad ? 0.03f : 0.f;
        Quad(dl, x, 0.f, 0.172f, -0.035f, 0.215f - down, -0.095f, 0.19f + down, c.line, 0.022f);
        Quad(dl, x, 0.f, 0.172f, 0.035f, 0.215f - down, 0.095f, 0.19f + down, c.line, 0.022f);
    }
    if (look.mood == Mood::Happy || look.mood == Mood::Wink) {
        Ellipse(dl, x, -0.33f, 0.11f, 0.07f, 0.04f, c.blush);
        Ellipse(dl, x, 0.33f, 0.11f, 0.07f, 0.04f, c.blush);
    }

    // Уши-«пуговки» поверх головы
    const float flap = std::sin(look.time * 1.7f) * 0.5f + 0.5f;
    Ear(dl, x, 1.f, c.mask, WithAlpha(c.muzzle, 0.9f), flap);
    Ear(dl, x, -1.f, c.mask, WithAlpha(c.muzzle, 0.9f), 1.f - flap);

    if (look.mood == Mood::Sleepy) {
        ImFont* f = ImGui::GetFont();
        const float fs = x.L(0.16f);
        const float ph = std::fmod(look.time * 0.6f, 1.f);
        dl->AddText(f, fs, x.P(0.40f + ph * 0.1f, -0.62f - ph * 0.12f), WithAlpha(c.line, (1.f - ph) * a), "z");
        dl->AddText(f, fs * 1.4f, x.P(0.52f + ph * 0.1f, -0.80f - ph * 0.12f), WithAlpha(c.line, (1.f - ph) * 0.7f * a), "Z");
    }

    DrawProp(dl, x, look.prop, c, look.accent, a, look.time, true);
}

void DrawPaw(ImDrawList* dl, ImVec2 c, float s, ImU32 col, float angle)
{
    const float cs = std::cos(angle), sn = std::sin(angle);
    auto P = [&](float x, float y) { return ImVec2(c.x + (x * cs - y * sn) * s, c.y + (x * sn + y * cs) * s); };
    dl->AddEllipseFilled(P(0.f, 0.17f), ImVec2(s * 0.30f, s * 0.25f), col, angle);
    dl->AddEllipseFilled(P(-0.37f, -0.10f), ImVec2(s * 0.11f, s * 0.145f), col, angle - 0.35f);
    dl->AddEllipseFilled(P(-0.13f, -0.32f), ImVec2(s * 0.115f, s * 0.15f), col, angle - 0.1f);
    dl->AddEllipseFilled(P(0.13f, -0.32f), ImVec2(s * 0.115f, s * 0.15f), col, angle + 0.1f);
    dl->AddEllipseFilled(P(0.37f, -0.10f), ImVec2(s * 0.11f, s * 0.145f), col, angle + 0.35f);
}

void DrawBone(ImDrawList* dl, ImVec2 c, float len, float th, ImU32 col, float angle)
{
    const float cs = std::cos(angle), sn = std::sin(angle);
    auto P = [&](float x, float y) { return ImVec2(c.x + x * cs - y * sn, c.y + x * sn + y * cs); };
    const float hl = len * 0.5f - th * 0.55f;
    dl->AddLine(P(-hl, 0), P(hl, 0), col, th);
    for (float sx : {-1.f, 1.f})
        for (float sy : {-1.f, 1.f})
            dl->AddCircleFilled(P(sx * hl, sy * th * 0.48f), th * 0.6f, col);
}

void DrawBatteryBone(ImDrawList* dl, ImVec2 mn, ImVec2 mx, float level, ImU32 fill, ImU32 empty)
{
    const ImVec2 c((mn.x + mx.x) * 0.5f, (mn.y + mx.y) * 0.5f);
    const float len = mx.x - mn.x, th = (mx.y - mn.y) * 0.55f;
    DrawBone(dl, c, len, th, empty);
    level = std::clamp(level, 0.f, 1.f);
    if (level <= 0.f) return;
    dl->PushClipRect(mn - ImVec2(1, 2), ImVec2(mn.x + len * level, mx.y + 2), true);
    DrawBone(dl, c, len, th, fill);
    dl->PopClipRect();
}

void DrawSignalPaws(ImDrawList* dl, ImVec2 pos, float h, int level, ImU32 on, ImU32 off)
{
    for (int i = 0; i < 4; ++i) {
        const float s = h * (0.55f + 0.15f * float(i));
        const ImVec2 c(pos.x + h * 0.45f + float(i) * h * 0.95f, pos.y + h - s * 0.5f);
        DrawPaw(dl, c, s, i < level ? on : off, (i % 2 ? 0.25f : -0.25f));
    }
}

void DrawSpinner(ImDrawList* dl, ImVec2 c, float r, ImU32 col, float time, float th)
{
    if (th <= 0.f) th = std::max(1.5f, r * 0.22f);
    const float a0 = time * 5.5f;
    const float len = kPi * (0.9f + 0.5f * std::sin(time * 2.3f));
    const int n = 24;
    ImVec2 pts[n + 1];
    for (int i = 0; i <= n; ++i) {
        const float a = a0 + len * float(i) / float(n);
        pts[i] = ImVec2(c.x + std::cos(a) * r, c.y + std::sin(a) * r);
    }
    dl->AddPolyline(pts, n + 1, col, th, ImDrawFlags_AALineEnds);
    DrawPaw(dl, pts[n], th * 1.9f, col, a0 + len + kPi * 0.5f);
}

void DrawIcon(ImDrawList* dl, Icon icon, ImVec2 c, float s, ImU32 col)
{
    const float th = std::max(1.4f, s * 0.085f);
    const float h = s * 0.5f;
    auto R = [&](float x0, float y0, float x1, float y1) { return std::make_pair(ImVec2(c.x + x0 * h, c.y + y0 * h), ImVec2(c.x + x1 * h, c.y + y1 * h)); };
    auto P = [&](float x, float y) { return ImVec2(c.x + x * h, c.y + y * h); };
    switch (icon) {
    case Icon::Paw:
        DrawPaw(dl, P(0, 0.04f), s * 0.9f, col);
        break;
    case Icon::Bone:
        DrawBone(dl, c, s * 0.95f, s * 0.26f, col, -0.6f);
        break;
    case Icon::Keyboard: {
        auto r = R(-0.92f, -0.55f, 0.92f, 0.55f);
        dl->AddRect(r.first, r.second, col, s * 0.12f, th);
        for (int row = 0; row < 2; ++row)
            for (int k = 0; k < 4; ++k)
                dl->AddCircleFilled(P(-0.5f + k * 0.33f + row * 0.12f, -0.18f + row * 0.3f), th * 0.6f, col);
        dl->AddLineH(c.x - h * 0.35f, c.x + h * 0.35f, c.y + h * 0.3f, col, th);
        break;
    }
    case Icon::Mouse: {
        auto r = R(-0.52f, -0.85f, 0.52f, 0.85f);
        dl->AddRect(r.first, r.second, col, s * 0.26f, th);
        dl->AddLineV(c.x, c.y - h * 0.62f, c.y - h * 0.18f, col, th);
        break;
    }
    case Icon::Headphones: {
        const int n = 16;
        ImVec2 pts[n + 1];
        for (int i = 0; i <= n; ++i) {
            const float t = kPi + kPi * float(i) / float(n);
            pts[i] = P(std::cos(t) * 0.72f, 0.15f + std::sin(t) * 0.75f);
        }
        dl->AddPolyline(pts, n + 1, col, th, ImDrawFlags_AALineEnds);
        auto l = R(-0.92f, 0.05f, -0.45f, 0.80f), rr = R(0.45f, 0.05f, 0.92f, 0.80f);
        dl->AddRectFilled(l.first, l.second, col, s * 0.1f);
        dl->AddRectFilled(rr.first, rr.second, col, s * 0.1f);
        break;
    }
    case Icon::Gamepad: {
        auto r = R(-0.95f, -0.45f, 0.95f, 0.55f);
        dl->AddRect(r.first, r.second, col, s * 0.25f, th);
        dl->AddLineH(c.x - h * 0.65f, c.x - h * 0.2f, c.y + h * 0.04f, col, th);
        dl->AddLineV(c.x - h * 0.425f, c.y - h * 0.2f, c.y + h * 0.28f, col, th);
        dl->AddCircleFilled(P(0.38f, -0.06f), th * 0.75f, col);
        dl->AddCircleFilled(P(0.60f, 0.16f), th * 0.75f, col);
        break;
    }
    case Icon::Speaker: {
        auto r = R(-0.62f, -0.88f, 0.62f, 0.88f);
        dl->AddRect(r.first, r.second, col, s * 0.12f, th);
        dl->AddCircle(P(0, 0.25f), h * 0.32f, col, 0, th);
        dl->AddCircleFilled(P(0, -0.48f), th * 0.8f, col);
        break;
    }
    case Icon::Phone: {
        auto r = R(-0.5f, -0.9f, 0.5f, 0.9f);
        dl->AddRect(r.first, r.second, col, s * 0.14f, th);
        dl->AddLineH(c.x - h * 0.15f, c.x + h * 0.15f, c.y + h * 0.62f, col, th);
        break;
    }
    case Icon::Computer: {
        auto r = R(-0.9f, -0.75f, 0.9f, 0.4f);
        dl->AddRect(r.first, r.second, col, s * 0.08f, th);
        dl->AddLineV(c.x, c.y + h * 0.4f, c.y + h * 0.75f, col, th);
        dl->AddLineH(c.x - h * 0.45f, c.x + h * 0.45f, c.y + h * 0.8f, col, th);
        break;
    }
    case Icon::Watch: {
        dl->AddCircle(c, h * 0.55f, col, 0, th);
        auto t = R(-0.3f, -0.95f, 0.3f, -0.52f), b = R(-0.3f, 0.52f, 0.3f, 0.95f);
        dl->AddRectFilled(t.first, t.second, col, s * 0.05f);
        dl->AddRectFilled(b.first, b.second, col, s * 0.05f);
        dl->AddLineV(c.x, c.y - h * 0.3f, c.y, col, th);
        break;
    }
    case Icon::Tablet: {
        auto r = R(-0.75f, -0.9f, 0.75f, 0.9f);
        dl->AddRect(r.first, r.second, col, s * 0.12f, th);
        dl->AddLine(P(-0.3f, 0.4f), P(0.35f, -0.35f), col, th, ImDrawFlags_AALineEnds);
        break;
    }
    case Icon::Tv: {
        auto r = R(-0.9f, -0.45f, 0.9f, 0.75f);
        dl->AddRect(r.first, r.second, col, s * 0.1f, th);
        dl->AddLine(P(-0.35f, -0.9f), P(0, -0.48f), col, th, ImDrawFlags_AALineEnds);
        dl->AddLine(P(0.35f, -0.9f), P(0, -0.48f), col, th, ImDrawFlags_AALineEnds);
        break;
    }
    case Icon::Printer: {
        auto top = R(-0.5f, -0.9f, 0.5f, -0.3f), body = R(-0.9f, -0.3f, 0.9f, 0.45f), out = R(-0.5f, 0.2f, 0.5f, 0.9f);
        dl->AddRect(top.first, top.second, col, 0, th);
        dl->AddRect(body.first, body.second, col, s * 0.08f, th);
        dl->AddRectFilled(out.first, out.second, col, s * 0.04f);
        break;
    }
    case Icon::Unknown:
    case Icon::Info: {
        dl->AddCircle(c, h * 0.86f, col, 0, th);
        ImFont* f = ImGui::GetFont();
        const char* t = icon == Icon::Info ? "i" : "?";
        const float fs = s * 0.78f;
        const ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0.f, t);
        dl->AddText(f, fs, ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), col, t);
        break;
    }
    case Icon::Gear: {
        const int teeth = 8;
        for (int i = 0; i < teeth; ++i) {
            const float t = float(i) / float(teeth) * 2.f * kPi;
            dl->AddLine(P(std::cos(t) * 0.55f, std::sin(t) * 0.55f), P(std::cos(t) * 0.92f, std::sin(t) * 0.92f), col, th * 1.6f);
        }
        dl->AddCircle(c, h * 0.58f, col, 0, th * 1.2f);
        dl->AddCircle(c, h * 0.22f, col, 0, th);
        break;
    }
    case Icon::Search:
        dl->AddCircle(P(-0.15f, -0.15f), h * 0.55f, col, 0, th);
        dl->AddLine(P(0.25f, 0.25f), P(0.8f, 0.8f), col, th * 1.3f, ImDrawFlags_AALineEnds);
        break;
    case Icon::Bluetooth: {
        ImVec2 pts[6] = {P(-0.5f, -0.45f), P(0.45f, 0.4f), P(0.f, 0.85f), P(0.f, -0.85f), P(0.45f, -0.4f), P(-0.5f, 0.45f)};
        dl->AddPolyline(pts, 6, col, th, ImDrawFlags_AALineEnds);
        break;
    }
    case Icon::Radar: {
        dl->AddCircleFilled(P(0, 0.55f), th * 1.1f, col);
        for (int i = 1; i <= 3; ++i) {
            const int n = 12;
            ImVec2 pts[n + 1];
            for (int j = 0; j <= n; ++j) {
                const float t = -kPi * 0.5f - 0.75f + 1.5f * float(j) / float(n);
                const float r = 0.36f * float(i);
                pts[j] = P(std::cos(t) * r, 0.55f + std::sin(t) * r);
            }
            dl->AddPolyline(pts, n + 1, col, th, ImDrawFlags_AALineEnds);
        }
        break;
    }
    case Icon::Close:
        dl->AddLine(P(-0.55f, -0.55f), P(0.55f, 0.55f), col, th * 1.2f, ImDrawFlags_AALineEnds);
        dl->AddLine(P(0.55f, -0.55f), P(-0.55f, 0.55f), col, th * 1.2f, ImDrawFlags_AALineEnds);
        break;
    case Icon::Check: {
        ImVec2 pts[3] = {P(-0.62f, 0.02f), P(-0.18f, 0.48f), P(0.66f, -0.45f)};
        dl->AddPolyline(pts, 3, col, th * 1.3f, ImDrawFlags_AALineEnds);
        break;
    }
    case Icon::Trash: {
        auto r = R(-0.55f, -0.45f, 0.55f, 0.9f);
        dl->AddRect(r.first, r.second, col, s * 0.08f, th);
        dl->AddLineH(c.x - h * 0.8f, c.x + h * 0.8f, c.y - h * 0.6f, col, th);
        dl->AddLineH(c.x - h * 0.25f, c.x + h * 0.25f, c.y - h * 0.85f, col, th);
        dl->AddLineV(c.x - h * 0.18f, c.y - h * 0.2f, c.y + h * 0.62f, col, th);
        dl->AddLineV(c.x + h * 0.18f, c.y - h * 0.2f, c.y + h * 0.62f, col, th);
        break;
    }
    case Icon::Heart:
        dl->AddCircleFilled(P(-0.36f, -0.25f), h * 0.42f, col);
        dl->AddCircleFilled(P(0.36f, -0.25f), h * 0.42f, col);
        dl->AddTriangleFilled(P(-0.77f, -0.1f), P(0.77f, -0.1f), P(0, 0.85f), col);
        break;
    case Icon::Moon: {
        // Серп: круг R минус круг r, сдвинутый на d вправо; весь серп повёрнут на -30°.
        const float Rr = 0.8f, r = 0.70f, d = 0.38f;
        const float ix = (Rr * Rr - r * r + d * d) / (2.f * d), iy = std::sqrt(std::max(0.f, Rr * Rr - ix * ix));
        const float ao = std::atan2(iy, ix), ai = std::atan2(iy, ix - d);
        const float rot = -0.52f, cr = std::cos(rot), sr = std::sin(rot);
        auto R = [&](float x, float y) { return P(x * cr - y * sr, x * sr + y * cr); };
        const int n = 24;
        for (int i = 0; i <= n; ++i) {  // внешняя дуга через левый край
            const float t = ao + (2.f * kPi - 2.f * ao) * float(i) / float(n);
            dl->PathLineTo(R(std::cos(t) * Rr, std::sin(t) * Rr));
        }
        for (int i = 1; i < n; ++i) {  // и обратно по внутренней
            const float t = (2.f * kPi - ai) - (2.f * kPi - 2.f * ai) * float(i) / float(n);
            dl->PathLineTo(R(d + std::cos(t) * r, std::sin(t) * r));
        }
        FillPath(dl, col, true);
        break;
    }
    case Icon::Sun:
        dl->AddCircleFilled(c, h * 0.42f, col);
        for (int i = 0; i < 8; ++i) {
            const float t = float(i) / 8.f * 2.f * kPi;
            dl->AddLine(P(std::cos(t) * 0.62f, std::sin(t) * 0.62f), P(std::cos(t) * 0.9f, std::sin(t) * 0.9f), col, th,
                        ImDrawFlags_AALineEnds);
        }
        break;
    case Icon::Plug:
    case Icon::Unplug: {
        const float off = icon == Icon::Unplug ? 0.18f : 0.f;
        auto body = R(-0.45f, -0.25f - off, 0.45f, 0.35f - off);
        dl->AddRectFilled(body.first, body.second, col, s * 0.08f);
        dl->AddLineV(c.x - h * 0.22f, c.y - h * (0.75f + off), c.y - h * (0.25f + off), col, th * 1.2f);
        dl->AddLineV(c.x + h * 0.22f, c.y - h * (0.75f + off), c.y - h * (0.25f + off), col, th * 1.2f);
        dl->AddLineV(c.x, c.y + h * (0.35f - off), c.y + h * 0.9f, col, th * 1.2f);
        if (icon == Icon::Unplug) dl->AddLine(P(-0.8f, 0.7f), P(0.8f, -0.9f), col, th, ImDrawFlags_AALineEnds);
        break;
    }
    case Icon::Sparkle:
        for (int i = 0; i < 4; ++i) {
            const float t = float(i) * kPi * 0.5f;
            dl->AddTriangleFilled(P(std::cos(t) * 0.9f, std::sin(t) * 0.9f), P(std::cos(t + 0.7f) * 0.22f, std::sin(t + 0.7f) * 0.22f),
                                  P(std::cos(t - 0.7f) * 0.22f, std::sin(t - 0.7f) * 0.22f), col);
        }
        dl->AddCircleFilled(c, h * 0.24f, col);
        break;
    case Icon::Shield: {
        ImVec2 pts[6] = {P(0, -0.9f), P(0.75f, -0.6f), P(0.65f, 0.25f), P(0, 0.92f), P(-0.65f, 0.25f), P(-0.75f, -0.6f)};
        dl->AddPolyline(pts, 6, col, th, ImDrawFlags_Closed);
        ImVec2 ck[3] = {P(-0.32f, 0.0f), P(-0.06f, 0.28f), P(0.36f, -0.25f)};
        dl->AddPolyline(ck, 3, col, th, ImDrawFlags_AALineEnds);
        break;
    }
    }
}

} // namespace pug
