#include "Widgets.h"
#include "Theme.h"
#include "gfx/Glass.h"

#include "imgui_internal.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace ui {
namespace {

ImFont* g_regular = nullptr;
ImFont* g_bold = nullptr;
float   g_scale = 1.f;

struct AnimState {
    float x = 0.f, v = 0.f;
    bool  init = false;
};
std::unordered_map<ImGuiID, AnimState> g_anim;

float Dt() { return std::clamp(ImGui::GetIO().DeltaTime, 0.f, 0.1f); }

ImVec4 Lerp4(const ImVec4& a, const ImVec4& b, float t)
{
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
}

ImVec4 WithA(ImVec4 c, float a) { c.w = a; return c; }

ImVec4 ToneFill(Tone t)
{
    const auto& p = theme::Get();
    switch (t) {
    case Tone::Accent: return p.accent;
    case Tone::Good:   return p.good;
    case Tone::Danger: return p.bad;
    default:           return p.control;
    }
}

ImU32 ToneText(Tone t)
{
    const auto& p = theme::Get();
    switch (t) {
    case Tone::Accent: return theme::Col(p.accentText);
    case Tone::Good:   return IM_COL32(255, 255, 255, 255);
    case Tone::Danger: return theme::Col(p.bad);
    default:           return theme::Col(p.text);
    }
}

} // namespace

void SetFonts(ImFont* regular, ImFont* bold) { g_regular = regular; g_bold = bold; }
ImFont* Regular() { return g_regular ? g_regular : ImGui::GetFont(); }
ImFont* Bold() { return g_bold ? g_bold : ImGui::GetFont(); }
void SetScale(float s) { g_scale = s; }
float S() { return g_scale; }
float Time() { return float(ImGui::GetTime()); }

ImGuiID Id(const char* s) { return ImGui::GetID(s); }
ImGuiID Id(const char* s, int n)
{
    ImGui::PushID(n);
    const ImGuiID id = ImGui::GetID(s);
    ImGui::PopID();
    return id;
}

float Approach(ImGuiID id, float target, float speed)
{
    AnimState& st = g_anim[id];
    if (!st.init) { st.x = target; st.init = true; return st.x; }
    st.x += (target - st.x) * (1.f - std::exp(-speed * Dt()));
    if (std::fabs(target - st.x) < 1e-4f) st.x = target;
    return st.x;
}

float Spring(ImGuiID id, float target, float stiffness, float damping, float* velocity)
{
    AnimState& st = g_anim[id];
    if (!st.init) { st.x = target; st.v = 0.f; st.init = true; }
    float dt = Dt();
    while (dt > 0.f) {
        const float h = std::min(dt, 1.f / 240.f);
        const float acc = stiffness * (target - st.x) - damping * st.v;
        st.v += acc * h;
        st.x += st.v * h;
        dt -= h;
    }
    if (std::fabs(target - st.x) < 1e-4f && std::fabs(st.v) < 1e-3f) { st.x = target; st.v = 0.f; }
    if (velocity) *velocity = st.v;
    return st.x;
}

void AnimSet(ImGuiID id, float value)
{
    AnimState& st = g_anim[id];
    st.x = value;
    st.v = 0.f;
    st.init = true;
}

// ---- Текст --------------------------------------------------------------------

ImVec2 Measure(ImFont* f, float size, const char* s, const char* e, float wrap)
{
    return f->CalcTextSizeA(size, FLT_MAX, wrap, s, e);
}

void Text(ImDrawList* dl, ImFont* f, float size, ImVec2 pos, ImU32 col, const char* s, const char* e, float wrap)
{
    dl->AddText(f, size, pos, col, s, e, wrap);
}

void TextCentered(ImDrawList* dl, ImFont* f, float size, ImVec2 c, ImU32 col, const char* s)
{
    const ImVec2 ts = Measure(f, size, s);
    dl->AddText(f, size, ImVec2(std::floor(c.x - ts.x * 0.5f), std::floor(c.y - ts.y * 0.5f)), col, s);
}

std::string Ellipsize(ImFont* f, float size, const std::string& s, float maxW)
{
    if (Measure(f, size, s.c_str()).x <= maxW) return s;
    const char* ell = "…";
    const float ellW = Measure(f, size, ell).x;
    const char* begin = s.c_str();
    const char* end = begin + s.size();
    const char* p = begin;
    const char* lastFit = begin;
    while (p < end) {
        unsigned int cp;
        const int n = ImTextCharFromUtf8(&cp, p, end);
        if (n <= 0) break;
        p += n;
        if (Measure(f, size, begin, p).x + ellW > maxW) break;
        lastFit = p;
    }
    return std::string(begin, lastFit) + ell;
}

// ---- Подложки -------------------------------------------------------------------

void ControlCapsule(ImDrawList* dl, ImVec2 mn, ImVec2 mx, float r, float hover, float press, Tone tone, float alpha)
{
    const auto& p = theme::Get();
    ImVec4 fill, border;
    switch (tone) {
    case Tone::Accent:
    case Tone::Good: {
        const ImVec4 base = ToneFill(tone);
        fill = Lerp4(base, ImVec4(1, 1, 1, 1), 0.10f * hover - 0.06f * press);
        fill.w = 1.f;
        border = ImVec4(1, 1, 1, p.dark ? 0.25f : 0.45f);
        break;
    }
    case Tone::Danger:
        fill = WithA(p.bad, 0.13f + 0.12f * hover + 0.08f * press);
        border = WithA(p.bad, 0.35f);
        break;
    case Tone::Ghost:
        fill = WithA(p.control, p.control.w * (hover + press * 0.5f));
        border = WithA(p.controlBorder, p.controlBorder.w * hover * 0.7f);
        break;
    default:
        fill = Lerp4(p.control, p.controlHover, std::clamp(hover + press * 0.5f, 0.f, 1.f));
        border = p.controlBorder;
        break;
    }
    fill.w *= alpha;
    border.w *= alpha;
    if (fill.w <= 0.001f && border.w <= 0.001f) return;
    if (tone == Tone::Accent || tone == Tone::Good)
        dl->AddRectFilled(ImVec2(mn.x, mn.y + Px(2)), ImVec2(mx.x, mx.y + Px(3)), IM_COL32(0, 0, 0, int(38 * alpha)), r);
    dl->AddRectFilled(mn, mx, theme::Col(fill), r);
    const float hh = (mx.y - mn.y) * 0.5f;
    if (hh > 4.f)
        dl->AddRectFilled(ImVec2(mn.x + 1, mn.y + 1), ImVec2(mx.x - 1, mn.y + hh), IM_COL32(255, 255, 255, int((p.dark ? 10 : 34) * alpha)),
                          std::max(0.f, r - 1), ImDrawFlags_RoundTop);
    dl->AddRect(mn, mx, theme::Col(border), r, 1.f);
}

// ---- Кнопки -------------------------------------------------------------------

bool Button(const char* id, const char* label, ImVec2 size, const ButtonOpts& o)
{
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    if (win->SkipItems) return false;
    const ImGuiID gid = win->GetID(id);
    const ImVec2 pos = win->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + size.x, pos.y + size.y));
    ImGui::ItemSize(size);
    if (!ImGui::ItemAdd(bb, gid)) return false;

    bool hovered = false, held = false, pressed = false;
    if (!o.disabled && !o.busy)
        pressed = ImGui::ButtonBehavior(bb, gid, &hovered, &held);
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    const float hov = Approach(gid + 1, hovered ? 1.f : 0.f, 14.f);
    const float prs = Approach(gid + 2, held ? 1.f : 0.f, 24.f);
    const float scale = 1.f + 0.02f * hov - 0.05f * prs;
    const ImVec2 c = bb.GetCenter();
    const ImVec2 hs(size.x * 0.5f * scale, size.y * 0.5f * scale);
    const ImVec2 mn(c.x - hs.x, c.y - hs.y), mx(c.x + hs.x, c.y + hs.y);
    const float alpha = o.disabled ? 0.45f : 1.f;
    ImDrawList* dl = win->DrawList;

    gfx::Glass& glass = gfx::GetGlass();
    if (o.glass && glass.Ready() && glass.enabled && o.tone != Tone::Ghost) {
        gfx::GlassParams gp;
        ImVec4 t = ToneFill(o.tone);
        if (o.tone == Tone::Neutral) t = theme::Get().dark ? ImVec4(0.3f, 0.28f, 0.3f, 0.5f) : ImVec4(1, 1, 1, 0.45f);
        else t.w = o.tone == Tone::Danger ? 0.55f : 0.80f;
        gp.tint = t;
        gp.radius = hs.y;
        gp.frost = 0.7f;
        gp.bevel = hs.y * 0.9f;
        gp.shadow = 0.22f * alpha;
        gp.shadowRadius = 12.f * S();
        gp.shadowOffset = 5.f * S();
        gp.brighten = 0.07f * hov - 0.05f * prs;
        gp.alpha = alpha;
        gp.saturation = 1.3f;
        glass.Panel(dl, mn, mx, gp);
    } else {
        ControlCapsule(dl, mn, mx, hs.y, hov, prs, o.tone, alpha);
    }

    ImU32 tc = ToneText(o.tone);
    if (o.glass && o.tone == Tone::Danger) tc = IM_COL32(255, 255, 255, 255);
    if (o.disabled) tc = (tc & ~IM_COL32_A_MASK) | (ImU32(120) << IM_COL32_A_SHIFT);
    ImFont* f = Bold();
    const float fs = Px(o.fontSize) * scale;
    const ImVec2 ts = Measure(f, fs, label);
    const float iconSz = fs * 1.15f;
    const bool showIcon = o.hasIcon || o.busy || o.spinner;
    const float gap = showIcon && label[0] ? Px(8) : 0.f;
    const float total = ts.x + (showIcon ? iconSz + gap : 0.f);
    float x = c.x - total * 0.5f;
    if (showIcon) {
        const ImVec2 ic(x + iconSz * 0.5f, c.y);
        if (o.busy || o.spinner) pug::DrawSpinner(dl, ic, iconSz * 0.42f, tc, Time());
        else pug::DrawIcon(dl, o.icon, ic, iconSz, tc);
        x += iconSz + gap;
    }
    dl->AddText(f, fs, ImVec2(std::floor(x), std::floor(c.y - ts.y * 0.5f)), tc, label);
    return pressed;
}

bool IconButton(const char* id, pug::Icon icon, float size, Tone tone, const char* tooltip)
{
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    if (win->SkipItems) return false;
    const ImGuiID gid = win->GetID(id);
    const ImVec2 pos = win->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + size, pos.y + size));
    ImGui::ItemSize(bb.GetSize());
    if (!ImGui::ItemAdd(bb, gid)) return false;
    bool hovered = false, held = false;
    const bool pressed = ImGui::ButtonBehavior(bb, gid, &hovered, &held);
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const float hov = Approach(gid + 1, hovered ? 1.f : 0.f, 14.f);
    const float prs = Approach(gid + 2, held ? 1.f : 0.f, 24.f);
    const float sc = 1.f + 0.04f * hov - 0.08f * prs;
    const ImVec2 c = bb.GetCenter();
    const float r = size * 0.5f * sc;
    ControlCapsule(win->DrawList, ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), r, hov, prs, tone);
    pug::DrawIcon(win->DrawList, icon, c, size * 0.48f * sc, ToneText(tone == Tone::Ghost ? Tone::Neutral : tone));
    if (tooltip) Tooltip(tooltip);
    return pressed;
}

// ---- Переключатель ------------------------------------------------------------

bool Toggle(const char* id, bool* v, bool disabled)
{
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    if (win->SkipItems) return false;
    const ImGuiID gid = win->GetID(id);
    const ImVec2 size(Px(54), Px(32));
    const ImVec2 pos = win->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + size.x, pos.y + size.y));
    ImGui::ItemSize(size);
    if (!ImGui::ItemAdd(bb, gid)) return false;
    bool hovered = false, held = false, changed = false;
    if (!disabled && ImGui::ButtonBehavior(bb, gid, &hovered, &held)) {
        *v = !*v;
        changed = true;
        ImGui::MarkItemEdited(gid);
    }
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    const auto& p = theme::Get();
    const float on = Approach(gid + 3, *v ? 1.f : 0.f, 10.f);
    const float knob = Spring(gid + 4, *v ? 1.f : 0.f, 340.f, 19.f);
    const float prs = Approach(gid + 5, held ? 1.f : 0.f, 18.f);
    const float alpha = disabled ? 0.45f : 1.f;
    ImDrawList* dl = win->DrawList;

    const ImVec4 offCol = p.dark ? ImVec4(1, 1, 1, 0.14f) : ImVec4(0.45f, 0.35f, 0.30f, 0.22f);
    ImVec4 track = Lerp4(offCol, WithA(p.good, 1.f), on);
    track.w *= alpha;
    const float r = size.y * 0.5f;
    dl->AddRectFilled(bb.Min, bb.Max, theme::Col(track), r);
    dl->AddRect(bb.Min, bb.Max, IM_COL32(255, 255, 255, int(50 * alpha)), r, 1.f);

    const float pad = Px(3);
    const float kr = r - pad;
    const float stretch = prs * Px(9);
    const float travel = size.x - 2.f * pad - 2.f * kr - stretch;
    const float kx0 = bb.Min.x + pad + travel * knob;
    const ImVec2 kmn(kx0, bb.Min.y + pad), kmx(kx0 + 2.f * kr + stretch, bb.Max.y - pad);

    gfx::Glass& glass = gfx::GetGlass();
    if (prs > 0.05f && glass.Ready() && glass.enabled) {
        // При нажатии бегунок становится стеклянной линзой — как в iOS 26.
        const float grow = Px(4) * prs;
        glass.CaptureBackdrop(dl, false);
        gfx::GlassParams gp;
        gp.captured = true;
        gp.radius = kr + grow;
        gp.frost = 0.f;
        gp.zoom = 1.f + 0.22f * prs;
        gp.bevel = kr * 0.9f;
        gp.refraction = 1.4f;
        gp.tint = ImVec4(1, 1, 1, 0.10f);
        gp.shadow = 0.25f * alpha;
        gp.shadowRadius = Px(8);
        gp.shadowOffset = Px(3);
        gp.unclipped = true;
        glass.Panel(dl, ImVec2(kmn.x - grow, kmn.y - grow), ImVec2(kmx.x + grow, kmx.y + grow), gp);
    } else {
        dl->AddRectFilled(ImVec2(kmn.x, kmn.y + Px(1.5f)), ImVec2(kmx.x, kmx.y + Px(2)), IM_COL32(0, 0, 0, int(40 * alpha)), kr);
        dl->AddRectFilled(kmn, kmx, IM_COL32(255, 255, 255, int(255 * alpha)), kr);
    }
    return changed;
}

// ---- Сегменты ------------------------------------------------------------------

bool Segmented(const char* id, int* current, const char* const* labels, int count, float width)
{
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    if (win->SkipItems || count <= 0) return false;
    ImGui::PushID(id);
    const ImGuiID gid = win->GetID("##seg");
    const float h = Px(38);
    const ImVec2 pos = win->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + width, pos.y + h));
    ImGui::ItemSize(bb.GetSize());
    bool changed = false;
    const float segW = (width - Px(6)) / float(count);
    ImDrawList* dl = win->DrawList;
    const auto& p = theme::Get();

    ControlCapsule(dl, bb.Min, bb.Max, h * 0.5f, 0.f, 0.f, Tone::Neutral);

    float vel = 0.f;
    const float x = Spring(gid, float(*current), 300.f, 24.f, &vel);
    const float stretch = std::min(std::fabs(vel) * 0.06f, 0.6f) * segW;
    const float px0 = bb.Min.x + Px(3) + x * segW - stretch * 0.5f;
    const ImVec2 pmn(px0, bb.Min.y + Px(3)), pmx(px0 + segW + stretch, bb.Max.y - Px(3));
    const float pr = (pmx.y - pmn.y) * 0.5f;
    dl->AddRectFilled(ImVec2(pmn.x, pmn.y + Px(1.5f)), ImVec2(pmx.x, pmx.y + Px(2.5f)), IM_COL32(0, 0, 0, 30), pr);
    dl->AddRectFilled(pmn, pmx, p.dark ? IM_COL32(255, 255, 255, 46) : IM_COL32(255, 255, 255, 235), pr);

    for (int i = 0; i < count; ++i) {
        const ImRect sb(ImVec2(bb.Min.x + Px(3) + segW * float(i), bb.Min.y), ImVec2(bb.Min.x + Px(3) + segW * float(i + 1), bb.Max.y));
        const ImGuiID sid = win->GetID(i);
        ImGui::ItemAdd(sb, sid);
        bool hovered = false, held = false;
        if (ImGui::ButtonBehavior(sb, sid, &hovered, &held) && *current != i) {
            *current = i;
            changed = true;
        }
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const bool sel = (*current == i);
        const float fs = Px(14.5f);
        const ImU32 col = sel ? theme::Col(p.text) : theme::Col(p.textDim);
        const std::string txt = Ellipsize(sel ? Bold() : Regular(), fs, labels[i], segW - Px(12));
        TextCentered(dl, sel ? Bold() : Regular(), fs, sb.GetCenter(), col, txt.c_str());
    }
    ImGui::PopID();
    return changed;
}

// ---- Слайдер -------------------------------------------------------------------

bool Slider(const char* id, float* v, float vmin, float vmax, float width, const char* fmt)
{
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    if (win->SkipItems) return false;
    const ImGuiID gid = win->GetID(id);
    const float h = Px(30);
    const ImVec2 pos = win->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + width, pos.y + h));
    ImGui::ItemSize(bb.GetSize());
    if (!ImGui::ItemAdd(bb, gid)) return false;
    bool hovered = false, held = false;
    ImGui::ButtonBehavior(bb, gid, &hovered, &held, ImGuiButtonFlags_PressedOnClick);
    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

    ImFont* f = Bold();
    const float fs = Px(13.5f);
    char valueBuf[32];
    ImFormatString(valueBuf, sizeof(valueBuf), fmt, *v);
    const float valueW = Px(52);
    const float kr = Px(11);
    const float x0 = bb.Min.x + kr, x1 = bb.Max.x - valueW - kr;
    bool changed = false;
    if (held && x1 > x0) {
        const float t = std::clamp((ImGui::GetIO().MousePos.x - x0) / (x1 - x0), 0.f, 1.f);
        const float nv = vmin + t * (vmax - vmin);
        if (nv != *v) { *v = nv; changed = true; ImGui::MarkItemEdited(gid); }
    }
    const auto& p = theme::Get();
    ImDrawList* dl = win->DrawList;
    const float t = std::clamp((*v - vmin) / (vmax - vmin), 0.f, 1.f);
    const float cy = bb.GetCenter().y;
    const float th = Px(6);
    dl->AddRectFilled(ImVec2(x0 - kr * 0.5f, cy - th * 0.5f), ImVec2(x1 + kr * 0.5f, cy + th * 0.5f),
                      p.dark ? IM_COL32(255, 255, 255, 36) : IM_COL32(110, 80, 60, 50), th * 0.5f);
    const float kx = x0 + (x1 - x0) * t;
    dl->AddRectFilled(ImVec2(x0 - kr * 0.5f, cy - th * 0.5f), ImVec2(kx, cy + th * 0.5f), theme::Col(p.accent), th * 0.5f);

    const float prs = Approach(gid + 7, held ? 1.f : 0.f, 18.f);
    const float hov = Approach(gid + 8, hovered ? 1.f : 0.f, 14.f);
    const float r = kr * (1.f + 0.08f * hov + 0.25f * prs);
    gfx::Glass& glass = gfx::GetGlass();
    if (prs > 0.05f && glass.Ready() && glass.enabled) {
        glass.CaptureBackdrop(dl, false);
        gfx::GlassParams gp;
        gp.captured = true;
        gp.radius = r * 1.15f;
        gp.frost = 0.f;
        gp.zoom = 1.f + 0.3f * prs;
        gp.bevel = r;
        gp.refraction = 1.4f;
        gp.tint = ImVec4(1, 1, 1, 0.08f);
        gp.shadow = 0.25f;
        gp.shadowRadius = Px(8);
        gp.shadowOffset = Px(3);
        gp.unclipped = true;
        const float rr = r * 1.15f;
        glass.Panel(dl, ImVec2(kx - rr * 1.3f, cy - rr), ImVec2(kx + rr * 1.3f, cy + rr), gp);
    } else {
        dl->AddCircleFilled(ImVec2(kx, cy + Px(1.5f)), r, IM_COL32(0, 0, 0, 40));
        dl->AddCircleFilled(ImVec2(kx, cy), r, IM_COL32(255, 255, 255, 255));
    }
    const ImVec2 vs = Measure(f, fs, valueBuf);
    dl->AddText(f, fs, ImVec2(bb.Max.x - vs.x, cy - vs.y * 0.5f), theme::Col(p.textDim), valueBuf);
    return changed;
}

// ---- Поиск ----------------------------------------------------------------------

bool SearchField(const char* id, char* buf, size_t bufSize, float width, const char* hint, bool focusNow)
{
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    if (win->SkipItems) return false;
    ImGui::PushID(id);
    const float h = Px(40);
    const ImVec2 pos = win->DC.CursorPos;
    const ImGuiID inputId = win->GetID("##input");
    const bool active = ImGui::GetActiveID() == inputId;
    const float act = Approach(inputId + 11, active ? 1.f : 0.f, 12.f);
    const auto& p = theme::Get();
    ImDrawList* dl = win->DrawList;
    const ImVec2 mn = pos, mx(pos.x + width, pos.y + h);
    ControlCapsule(dl, mn, mx, h * 0.5f, act * 0.6f, 0.f, Tone::Neutral);
    if (act > 0.01f)
        dl->AddRect(ImVec2(mn.x - 1, mn.y - 1), ImVec2(mx.x + 1, mx.y + 1), theme::Col(p.accent, act * 0.8f), h * 0.5f + 1, Px(2));
    pug::DrawIcon(dl, pug::Icon::Search, ImVec2(mn.x + Px(20), mn.y + h * 0.5f), Px(16), theme::Col(p.textDim));

    const float fs = ImGui::GetFontSize();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Px(4), std::max(0.f, (h - fs) * 0.5f)));
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, p.textFaint);
    ImGui::SetCursorScreenPos(ImVec2(mn.x + Px(34), mn.y));
    ImGui::SetNextItemWidth(width - Px(34) - Px(36));
    if (focusNow) ImGui::SetKeyboardFocusHere();
    bool changed = ImGui::InputTextWithHint("##input", hint, buf, bufSize);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    if (buf[0]) {
        ImGui::SetCursorScreenPos(ImVec2(mx.x - Px(34), mn.y + (h - Px(26)) * 0.5f));
        if (IconButton("##clear", pug::Icon::Close, Px(26), Tone::Ghost)) {
            buf[0] = 0;
            changed = true;
        }
    }
    ImGui::SetCursorScreenPos(pos);
    ImGui::Dummy(ImVec2(width, h));
    ImGui::PopID();
    return changed;
}

// ---- Мелочи -------------------------------------------------------------------

void StatusChip(ImDrawList* dl, ImVec2 pos, float height, const char* text, ImVec4 col, bool pulse, bool spinner, float* outW)
{
    const auto& p = theme::Get();
    ImFont* f = Bold();
    const float fs = height * 0.52f;
    const ImVec2 ts = Measure(f, fs, text);
    const float dotR = height * 0.17f;
    const float padL = height * 0.38f;
    const float w = padL + dotR * 2.f + height * 0.28f + ts.x + height * 0.42f;
    const ImVec2 mn = pos, mx(pos.x + w, pos.y + height);
    ImVec4 bg = col;
    bg.w = p.dark ? 0.20f : 0.15f;
    dl->AddRectFilled(mn, mx, theme::Col(bg), height * 0.5f);
    const ImVec2 dc(mn.x + padL + dotR, mn.y + height * 0.5f);
    if (spinner) {
        pug::DrawSpinner(dl, dc, dotR * 1.25f, theme::Col(col), Time(), std::max(1.2f, dotR * 0.55f));
    } else {
        if (pulse) {
            const float ph = std::fmod(Time() * 1.2f, 1.f);
            dl->AddCircleFilled(dc, dotR * (1.f + ph * 1.6f), theme::Col(col, (1.f - ph) * 0.45f));
        }
        dl->AddCircleFilled(dc, dotR, theme::Col(col));
    }
    ImVec4 tc = col;
    if (!p.dark) tc = ImVec4(col.x * 0.72f, col.y * 0.72f, col.z * 0.72f, 1.f);
    dl->AddText(f, fs, ImVec2(dc.x + dotR + height * 0.28f, mn.y + (height - ts.y) * 0.5f), theme::Col(tc), text);
    if (outW) *outW = w;
}

void Tooltip(const char* text)
{
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Px(12), Px(8)));
        ImGui::SetTooltip("%s", text);
        ImGui::PopStyleVar();
    }
}

} // namespace ui
