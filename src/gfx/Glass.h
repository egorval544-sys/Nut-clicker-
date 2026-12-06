// Liquid Glass для Dear ImGui: стеклянные панели рисуются шейдером прямо
// посреди списка команд ImGui (через ImDrawList::AddCallback).
#pragma once

#include "imgui.h"

namespace gfx {

struct WallpaperTheme {
    ImVec4 base;
    ImVec4 blobs[4];
    ImVec4 motif;      // rgb + непрозрачность лапок
    float  dark = 0.f; // 0 — светлая тема, 1 — тёмная
};

struct GlassParams {
    ImVec4 tint{1.f, 1.f, 1.f, 0.15f}; // rgb + сила подкраски
    float  radius       = 24.f;  // радиус скругления, пункты
    float  frost        = 1.f;   // 0 — прозрачное стекло, 1 — матовое
    float  refraction   = 1.f;   // множитель преломления
    float  bevel        = 18.f;  // ширина «линзы» у кромки, пункты
    float  specular     = 1.f;
    float  shadow       = 0.25f; // непрозрачность тени
    float  shadowRadius = 22.f;
    float  shadowOffset = 8.f;
    float  alpha        = 1.f;
    float  brighten     = 0.f;
    float  saturation   = 1.2f;
    float  zoom         = 1.f;
    float  chroma       = 1.f;
    bool   captured     = false; // брать фон из снимка кадра, а не из обоев
    bool   unclipped    = false; // не обрезать тень по текущему clip rect
    // Вторая фигура для «жидкого» слияния (метаболы).
    bool   hasSecond = false;
    ImVec2 min2{0, 0}, max2{0, 0};
    float  radius2 = 0.f;
    float  merge   = 0.f;
};

class Glass {
public:
    bool Init();
    void Shutdown();
    bool Ready() const { return m_ready; }

    // Глобальные настройки внешнего вида.
    float blurStrength = 1.0f;  // 0..2
    float refraction   = 1.0f;  // 0..2
    float specular     = 1.0f;  // 0..2
    float tintScale    = 1.0f;  // 0..2
    bool  enabled      = true;  // false — простые полупрозрачные панели без шейдеров

    void SetTheme(const WallpaperTheme& t) { m_theme = t; }

    // 1) Нарисовать обои (+ необязательный список декоративных фигур ImGui) в
    //    off-screen буфер и размыть их. Вызывать каждый кадр до отрисовки UI.
    void RenderScene(int fbW, int fbH, float time, float uiScale, ImDrawData* decorations);
    // 2) Вывести обои в основной буфер.
    void Present();
    // 3) Перед ImGui_ImplOpenGL3_RenderDrawData — запомнить систему координат.
    void SetDrawData(const ImDrawData* dd);

    // API для ImDrawList
    void Panel(ImDrawList* dl, ImVec2 min, ImVec2 max, const GlassParams& p);
    void CaptureBackdrop(ImDrawList* dl, bool blurred);
    void BackdropDim(ImDrawList* dl, float amount, ImVec4 tint);

    // Отрисовать произвольный ImDrawList в RGBA-картинку (для иконки окна).
    bool RenderToPixels(ImDrawData* dd, int w, int h, unsigned char* outRgba);

private:
    struct Tex {
        unsigned tex = 0, fbo = 0;
        int w = 0, h = 0;
    };
    struct BlurChain {
        Tex down[6];
        Tex up[6];
        int levels = 0;
    };

    static void PanelCallback(const ImDrawList* dl, const ImDrawCmd* cmd);
    static void CaptureCallback(const ImDrawList* dl, const ImDrawCmd* cmd);
    static void DimCallback(const ImDrawList* dl, const ImDrawCmd* cmd);

    void EnsureTargets(int w, int h);
    void CreateTex(Tex& t, int w, int h, bool hdr);
    void DestroyTex(Tex& t);
    unsigned RunBlur(BlurChain& chain, unsigned srcTex, int srcW, int srcH);
    void ApplyScissor(const ImDrawCmd* cmd, bool full);
    ImVec2 ToFb(ImVec2 p) const;

    bool m_ready = false;
    WallpaperTheme m_theme{};

    unsigned m_vao = 0;
    unsigned m_progWall = 0, m_progDown = 0, m_progUp = 0, m_progGlass = 0, m_progDim = 0;

    Tex m_scene, m_capture;
    BlurChain m_sceneBlur, m_captureBlur;
    unsigned m_sceneBlurTex = 0, m_captureBlurTex = 0;
    bool m_captureValid = false, m_captureBlurValid = false;
    int  m_fbW = 0, m_fbH = 0;
    float m_uiScale = 1.f;

    ImVec2 m_dispPos{0, 0}, m_dispSize{0, 0}, m_fbScale{1, 1};

    // uniform locations
    struct { int res, time, scale, base, blob, motif, dark; } m_uWall{};
    struct { int tex, halfPixel, offset; } m_uDown{}, m_uUp{};
    struct {
        int sharp, blur, res, quad, rect, radius, rect2, radius2, merge, bevel, refract, zoom, frost,
            tint, sat, spec, chroma, shadow, alpha, bright, dark;
    } m_uGlass{};
    struct { int blur, res, tint, amount; } m_uDim{};
};

Glass& GetGlass();

} // namespace gfx
