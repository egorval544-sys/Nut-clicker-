#include "Theme.h"

namespace theme {
namespace {

ImVec4 Hex(unsigned rgb, float a = 1.f)
{
    return ImVec4(float((rgb >> 16) & 0xFF) / 255.f, float((rgb >> 8) & 0xFF) / 255.f, float(rgb & 0xFF) / 255.f, a);
}

Palette MakeFawn()
{
    Palette p;
    p.dark       = false;
    p.text       = Hex(0x2B1D16);
    p.textDim    = Hex(0x6B5146);
    p.textFaint  = Hex(0x9C8478);
    p.accent     = Hex(0xE8783A);
    p.accentText = Hex(0xFFFFFF);
    p.pink       = Hex(0xEE5F92);
    p.good       = Hex(0x1FA87A);
    p.warn       = Hex(0xD9930F);
    p.bad        = Hex(0xE04449);
    p.glassTint  = ImVec4(1.00f, 0.975f, 0.95f, 0.34f);
    p.cardTint   = ImVec4(1.00f, 0.98f, 0.96f, 0.40f);
    p.strongTint = ImVec4(1.00f, 0.975f, 0.955f, 0.55f);
    p.control       = Hex(0xFFFFFF, 0.42f);
    p.controlHover  = Hex(0xFFFFFF, 0.62f);
    p.controlBorder = Hex(0xFFFFFF, 0.75f);
    p.dimTint    = ImVec4(0.32f, 0.20f, 0.14f, 0.30f);

    gfx::WallpaperTheme& w = p.wallpaper;
    w.base     = Hex(0xF5D3B3);
    w.blobs[0] = Hex(0xFFAE80);
    w.blobs[1] = Hex(0xF6A2C0);
    w.blobs[2] = Hex(0xB6A4F4);
    w.blobs[3] = Hex(0xFFE09A);
    w.motif    = Hex(0x8A5A3B, 0.17f);
    w.dark     = 0.f;
    return p;
}

Palette MakeBlack()
{
    Palette p;
    p.dark       = true;
    p.text       = Hex(0xFFF3EA);
    p.textDim    = Hex(0xD0BCB1);
    p.textFaint  = Hex(0x93807A);
    p.accent     = Hex(0xFF9150);
    p.accentText = Hex(0x1C120C);
    p.pink       = Hex(0xFF78A6);
    p.good       = Hex(0x45D6A4);
    p.warn       = Hex(0xF5B83D);
    p.bad        = Hex(0xFF6B6B);
    p.glassTint  = ImVec4(0.11f, 0.095f, 0.11f, 0.46f);
    p.cardTint   = ImVec4(0.13f, 0.11f, 0.13f, 0.44f);
    p.strongTint = ImVec4(0.10f, 0.085f, 0.10f, 0.62f);
    p.control       = Hex(0xFFFFFF, 0.08f);
    p.controlHover  = Hex(0xFFFFFF, 0.15f);
    p.controlBorder = Hex(0xFFFFFF, 0.22f);
    p.dimTint    = ImVec4(0.02f, 0.015f, 0.03f, 0.45f);

    gfx::WallpaperTheme& w = p.wallpaper;
    w.base     = Hex(0x17121D);
    w.blobs[0] = Hex(0x6A2F72);
    w.blobs[1] = Hex(0x9A4130);
    w.blobs[2] = Hex(0x1C5A66);
    w.blobs[3] = Hex(0x43307A);
    w.motif    = Hex(0xFFD9B8, 0.075f);
    w.dark     = 1.f;
    return p;
}

Palette g_palette = MakeFawn();

} // namespace

void SetDark(bool dark) { g_palette = dark ? MakeBlack() : MakeFawn(); }
const Palette& Get() { return g_palette; }

ImU32 Col(const ImVec4& c, float alphaMul)
{
    return ImGui::ColorConvertFloat4ToU32(ImVec4(c.x, c.y, c.z, c.w * alphaMul));
}

void ApplyImGuiStyle(float scale)
{
    const Palette& p = g_palette;
    ImGuiStyle& s = ImGui::GetStyle();
    s = ImGuiStyle();
    s.WindowPadding     = ImVec2(16, 16);
    s.FramePadding      = ImVec2(12, 8);
    s.ItemSpacing       = ImVec2(10, 10);
    s.ItemInnerSpacing  = ImVec2(8, 6);
    s.WindowRounding    = 26.f;
    s.ChildRounding     = 20.f;
    s.FrameRounding     = 14.f;
    s.PopupRounding     = 18.f;
    s.GrabRounding      = 12.f;
    s.ScrollbarRounding = 12.f;
    s.ScrollbarSize     = 10.f;
    s.WindowBorderSize  = 0.f;
    s.PopupBorderSize   = 0.f;
    s.FrameBorderSize   = 0.f;
    s.ChildBorderSize   = 0.f;
    s.ScaleAllSizes(scale);
    s.FontScaleDpi = scale;

    ImVec4* c = s.Colors;
    const ImVec4 clear(0, 0, 0, 0);
    c[ImGuiCol_Text]                 = p.text;
    c[ImGuiCol_TextDisabled]         = p.textFaint;
    c[ImGuiCol_WindowBg]             = clear;
    c[ImGuiCol_ChildBg]              = clear;
    c[ImGuiCol_PopupBg]              = p.dark ? ImVec4(0.12f, 0.10f, 0.12f, 0.96f) : ImVec4(1.f, 0.97f, 0.94f, 0.97f);
    c[ImGuiCol_Border]               = p.controlBorder;
    c[ImGuiCol_BorderShadow]         = clear;
    c[ImGuiCol_FrameBg]              = clear;
    c[ImGuiCol_FrameBgHovered]       = clear;
    c[ImGuiCol_FrameBgActive]        = clear;
    c[ImGuiCol_ScrollbarBg]          = clear;
    c[ImGuiCol_ScrollbarGrab]        = ImVec4(p.textFaint.x, p.textFaint.y, p.textFaint.z, 0.35f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(p.textFaint.x, p.textFaint.y, p.textFaint.z, 0.55f);
    c[ImGuiCol_ScrollbarGrabActive]  = ImVec4(p.accent.x, p.accent.y, p.accent.z, 0.7f);
    c[ImGuiCol_CheckMark]            = p.accent;
    c[ImGuiCol_SliderGrab]           = p.accent;
    c[ImGuiCol_SliderGrabActive]     = p.accent;
    c[ImGuiCol_Button]               = p.control;
    c[ImGuiCol_ButtonHovered]        = p.controlHover;
    c[ImGuiCol_ButtonActive]         = p.controlHover;
    c[ImGuiCol_Header]               = p.control;
    c[ImGuiCol_HeaderHovered]        = p.controlHover;
    c[ImGuiCol_HeaderActive]         = p.controlHover;
    c[ImGuiCol_Separator]            = ImVec4(p.textFaint.x, p.textFaint.y, p.textFaint.z, 0.25f);
    c[ImGuiCol_TextSelectedBg]       = ImVec4(p.accent.x, p.accent.y, p.accent.z, 0.35f);
    c[ImGuiCol_NavCursor]            = p.accent;
    c[ImGuiCol_ModalWindowDimBg]     = clear;
    c[ImGuiCol_InputTextCursor]      = p.accent;
}

} // namespace theme
