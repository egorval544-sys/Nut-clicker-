#include "Glass.h"
#include "Shaders.h"

#include <glad/gl.h>
#include "imgui_impl_opengl3.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace gfx {
namespace {

Glass g_glass;

struct PanelData {
    ImVec2 mn, mx;
    GlassParams p;
};

struct DimData {
    float amount;
    ImVec4 tint;
};

unsigned CompileShader(GLenum type, const char* src, const char* name)
{
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        std::fprintf(stderr, "[glass] shader '%s' compile error:\n%s\n", name, log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

unsigned LinkProgram(const char* vs, const char* fs, const char* name)
{
    GLuint v = CompileShader(GL_VERTEX_SHADER, vs, name);
    GLuint f = CompileShader(GL_FRAGMENT_SHADER, fs, name);
    if (!v || !f) {
        if (v) glDeleteShader(v);
        if (f) glDeleteShader(f);
        return 0;
    }
    GLuint p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    glDetachShader(p, v);
    glDetachShader(p, f);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        std::fprintf(stderr, "[glass] program '%s' link error:\n%s\n", name, log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

} // namespace

Glass& GetGlass() { return g_glass; }

bool Glass::Init()
{
    using namespace shaders;
    m_progWall  = LinkProgram(kFullscreenVS, kWallpaperFS, "wallpaper");
    m_progDown  = LinkProgram(kFullscreenVS, kBlurDownFS, "blur-down");
    m_progUp    = LinkProgram(kFullscreenVS, kBlurUpFS, "blur-up");
    m_progGlass = LinkProgram(kGlassVS, kGlassFS, "glass");
    m_progDim   = LinkProgram(kFullscreenVS, kDimFS, "dim");
    if (!m_progWall || !m_progDown || !m_progUp || !m_progGlass || !m_progDim) {
        std::fprintf(stderr, "[glass] shaders unavailable, falling back to flat panels\n");
        Shutdown();
        return false;
    }
    glGenVertexArrays(1, &m_vao);

    auto U = [](unsigned prog, const char* n) { return glGetUniformLocation(prog, n); };
    m_uWall = {U(m_progWall, "uRes"), U(m_progWall, "uTime"), U(m_progWall, "uScale"), U(m_progWall, "uBase"),
               U(m_progWall, "uBlob"), U(m_progWall, "uMotif"), U(m_progWall, "uDark")};
    m_uDown = {U(m_progDown, "uTex"), U(m_progDown, "uHalfPixel"), U(m_progDown, "uOffset")};
    m_uUp   = {U(m_progUp, "uTex"), U(m_progUp, "uHalfPixel"), U(m_progUp, "uOffset")};
    const unsigned g = m_progGlass;
    m_uGlass = {U(g, "uSharp"), U(g, "uBlur"), U(g, "uRes"), U(g, "uQuad"), U(g, "uRect"), U(g, "uRadius"),
                U(g, "uRect2"), U(g, "uRadius2"), U(g, "uMerge"), U(g, "uBevel"), U(g, "uRefract"), U(g, "uZoom"),
                U(g, "uFrost"), U(g, "uTint"), U(g, "uSat"), U(g, "uSpec"), U(g, "uChroma"), U(g, "uShadow"),
                U(g, "uAlpha"), U(g, "uBright"), U(g, "uDark")};
    m_uDim = {U(m_progDim, "uBlur"), U(m_progDim, "uRes"), U(m_progDim, "uTint"), U(m_progDim, "uAmount")};
    m_ready = true;
    return true;
}

void Glass::Shutdown()
{
    for (unsigned* p : {&m_progWall, &m_progDown, &m_progUp, &m_progGlass, &m_progDim})
        if (*p) { glDeleteProgram(*p); *p = 0; }
    if (m_vao) { glDeleteVertexArrays(1, &m_vao); m_vao = 0; }
    DestroyTex(m_scene);
    DestroyTex(m_capture);
    for (BlurChain* c : {&m_sceneBlur, &m_captureBlur})
        for (int i = 0; i < 6; ++i) { DestroyTex(c->down[i]); DestroyTex(c->up[i]); }
    m_fbW = m_fbH = 0;
    m_ready = false;
}

void Glass::CreateTex(Tex& t, int w, int h, bool hdr)
{
    DestroyTex(t);
    t.w = std::max(1, w);
    t.h = std::max(1, h);
    glGenTextures(1, &t.tex);
    glBindTexture(GL_TEXTURE_2D, t.tex);
    glTexImage2D(GL_TEXTURE_2D, 0, hdr ? GL_RGBA16F : GL_RGBA8, t.w, t.h, 0, GL_RGBA,
                 hdr ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1, &t.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.tex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        std::fprintf(stderr, "[glass] framebuffer %dx%d incomplete\n", t.w, t.h);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Glass::DestroyTex(Tex& t)
{
    if (t.fbo) glDeleteFramebuffers(1, &t.fbo);
    if (t.tex) glDeleteTextures(1, &t.tex);
    t = Tex{};
}

void Glass::EnsureTargets(int w, int h)
{
    if (w == m_fbW && h == m_fbH && m_scene.tex) return;
    m_fbW = w;
    m_fbH = h;
    CreateTex(m_scene, w, h, false);
    CreateTex(m_capture, w, h, false);
    for (BlurChain* c : {&m_sceneBlur, &m_captureBlur}) {
        for (int i = 0; i < 6; ++i) {
            const int lw = std::max(1, w >> (i + 1)), lh = std::max(1, h >> (i + 1));
            CreateTex(c->down[i], lw, lh, true);
            CreateTex(c->up[i], lw, lh, true);
        }
    }
    m_captureValid = m_captureBlurValid = false;
}

unsigned Glass::RunBlur(BlurChain& c, unsigned src, int w, int h)
{
    // Радиус размытия — в «пунктах», поэтому на HiDPI добавляем уровень.
    const float dpiBoost = std::log2(std::max(1.0f, m_uiScale * m_fbScale.x));
    int levels = int(std::lround(2.0f + blurStrength * 1.25f + dpiBoost));
    levels = std::clamp(levels, 1, 5);
    const float offset = 0.8f + 0.7f * std::min(blurStrength, 2.0f);

    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glBindVertexArray(m_vao);
    glActiveTexture(GL_TEXTURE0);
    glBindSampler(0, 0);

    unsigned cur = src;
    int cw = w, ch = h;
    glUseProgram(m_progDown);
    glUniform1i(m_uDown.tex, 0);
    glUniform1f(m_uDown.offset, offset);
    for (int i = 0; i < levels; ++i) {
        Tex& t = c.down[i];
        glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
        glViewport(0, 0, t.w, t.h);
        glBindTexture(GL_TEXTURE_2D, cur);
        glUniform2f(m_uDown.halfPixel, 0.5f / float(cw), 0.5f / float(ch));
        glDrawArrays(GL_TRIANGLES, 0, 3);
        cur = t.tex;
        cw = t.w;
        ch = t.h;
    }
    glUseProgram(m_progUp);
    glUniform1i(m_uUp.tex, 0);
    glUniform1f(m_uUp.offset, offset);
    for (int i = levels - 2; i >= 0; --i) {
        Tex& t = c.up[i];
        glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
        glViewport(0, 0, t.w, t.h);
        glBindTexture(GL_TEXTURE_2D, cur);
        glUniform2f(m_uUp.halfPixel, 0.5f / float(cw), 0.5f / float(ch));
        glDrawArrays(GL_TRIANGLES, 0, 3);
        cur = t.tex;
        cw = t.w;
        ch = t.h;
    }
    return cur;
}

void Glass::RenderScene(int fbW, int fbH, float time, float uiScale, ImDrawData* decorations)
{
    if (!m_ready || fbW <= 0 || fbH <= 0) return;
    EnsureTargets(fbW, fbH);
    m_uiScale = uiScale;
    m_captureValid = m_captureBlurValid = false;
    if (decorations) m_fbScale = decorations->FramebufferScale;

    glBindFramebuffer(GL_FRAMEBUFFER, m_scene.fbo);
    glViewport(0, 0, fbW, fbH);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);

    glUseProgram(m_progWall);
    glUniform2f(m_uWall.res, float(fbW), float(fbH));
    glUniform1f(m_uWall.time, time);
    glUniform1f(m_uWall.scale, uiScale * m_fbScale.x);
    glUniform3f(m_uWall.base, m_theme.base.x, m_theme.base.y, m_theme.base.z);
    float blobs[12];
    for (int i = 0; i < 4; ++i) {
        blobs[i * 3 + 0] = m_theme.blobs[i].x;
        blobs[i * 3 + 1] = m_theme.blobs[i].y;
        blobs[i * 3 + 2] = m_theme.blobs[i].z;
    }
    glUniform3fv(m_uWall.blob, 4, blobs);
    glUniform4f(m_uWall.motif, m_theme.motif.x, m_theme.motif.y, m_theme.motif.z, m_theme.motif.w);
    glUniform1f(m_uWall.dark, m_theme.dark);
    glBindVertexArray(m_vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    // Декоративные фигуры (большой мопс за стеклом и т.п.) рисуются тем же
    // рендерером ImGui, но в буфер обоев — чтобы стекло их преломляло.
    if (decorations && decorations->CmdLists.Size > 0)
        ImGui_ImplOpenGL3_RenderDrawData(decorations);

    m_sceneBlurTex = RunBlur(m_sceneBlur, m_scene.tex, fbW, fbH);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, fbW, fbH);
}

void Glass::Present()
{
    if (!m_ready || !m_scene.fbo) return;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, m_scene.fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    glDisable(GL_SCISSOR_TEST);
    glBlitFramebuffer(0, 0, m_fbW, m_fbH, 0, 0, m_fbW, m_fbH, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Glass::SetDrawData(const ImDrawData* dd)
{
    m_dispPos = dd->DisplayPos;
    m_dispSize = dd->DisplaySize;
    m_fbScale = dd->FramebufferScale;
}

ImVec2 Glass::ToFb(ImVec2 p) const
{
    return ImVec2((p.x - m_dispPos.x) * m_fbScale.x, float(m_fbH) - (p.y - m_dispPos.y) * m_fbScale.y);
}

void Glass::ApplyScissor(const ImDrawCmd* cmd, bool full)
{
    if (full) {
        glDisable(GL_SCISSOR_TEST);
        return;
    }
    glEnable(GL_SCISSOR_TEST);
    float x0 = (cmd->ClipRect.x - m_dispPos.x) * m_fbScale.x;
    float y0 = (cmd->ClipRect.y - m_dispPos.y) * m_fbScale.y;
    float x1 = (cmd->ClipRect.z - m_dispPos.x) * m_fbScale.x;
    float y1 = (cmd->ClipRect.w - m_dispPos.y) * m_fbScale.y;
    x0 = std::clamp(x0, 0.f, float(m_fbW));
    x1 = std::clamp(x1, 0.f, float(m_fbW));
    y0 = std::clamp(y0, 0.f, float(m_fbH));
    y1 = std::clamp(y1, 0.f, float(m_fbH));
    glScissor(int(x0), int(float(m_fbH) - y1), int(std::max(0.f, x1 - x0)), int(std::max(0.f, y1 - y0)));
}

void Glass::Panel(ImDrawList* dl, ImVec2 mn, ImVec2 mx, const GlassParams& p)
{
    if (mx.x - mn.x < 1.f || mx.y - mn.y < 1.f || p.alpha <= 0.002f) return;
    if (!m_ready || !enabled) {
        // Запасной вариант без шейдеров: полупрозрачная панель с кантом.
        const float a = std::clamp(p.alpha, 0.f, 1.f);
        if (p.shadow > 0.f)
            dl->AddRectFilled(ImVec2(mn.x, mn.y + p.shadowOffset * 0.5f), ImVec2(mx.x, mx.y + p.shadowOffset * 0.5f),
                              IM_COL32(0, 0, 0, int(60 * p.shadow * a)), p.radius);
        const float fillA = std::clamp(0.62f + 0.3f * p.tint.w, 0.f, 0.96f) * a;
        dl->AddRectFilled(mn, mx, ImGui::ColorConvertFloat4ToU32(ImVec4(p.tint.x, p.tint.y, p.tint.z, fillA)), p.radius);
        dl->AddRect(mn, mx, IM_COL32(255, 255, 255, int(110 * a * p.specular)), p.radius, 1.0f);
        return;
    }
    PanelData data{mn, mx, p};
    if (p.unclipped) dl->PushClipRectFullScreen();
    dl->AddCallback(&Glass::PanelCallback, &data, sizeof(data));
    dl->AddCallback(ImGui::GetPlatformIO().DrawCallback_ResetRenderState, nullptr);
    if (p.unclipped) dl->PopClipRect();
}

void Glass::CaptureBackdrop(ImDrawList* dl, bool blurred)
{
    if (!m_ready || !enabled) return;
    dl->AddCallback(&Glass::CaptureCallback, reinterpret_cast<void*>(intptr_t(blurred ? 1 : 0)));
    dl->AddCallback(ImGui::GetPlatformIO().DrawCallback_ResetRenderState, nullptr);
}

void Glass::BackdropDim(ImDrawList* dl, float amount, ImVec4 tint)
{
    if (amount <= 0.002f) return;
    if (!m_ready || !enabled) {
        dl->AddRectFilled(ImVec2(-10000, -10000), ImVec2(10000, 10000),
                          ImGui::ColorConvertFloat4ToU32(ImVec4(tint.x, tint.y, tint.z, 0.55f * amount)));
        return;
    }
    DimData d{amount, tint};
    dl->AddCallback(&Glass::DimCallback, &d, sizeof(d));
    dl->AddCallback(ImGui::GetPlatformIO().DrawCallback_ResetRenderState, nullptr);
}

void Glass::PanelCallback(const ImDrawList*, const ImDrawCmd* cmd)
{
    Glass& g = g_glass;
    const PanelData* d = static_cast<const PanelData*>(cmd->UserCallbackData);
    if (!d) return;
    const GlassParams& p = d->p;
    const float s = g.m_fbScale.x;

    const ImVec2 a = g.ToFb(d->mn), b = g.ToFb(d->mx);
    const float x0 = a.x, x1 = b.x, yTop = a.y, yBot = b.y;
    const ImVec2 c((x0 + x1) * 0.5f, (yTop + yBot) * 0.5f);
    const ImVec2 h((x1 - x0) * 0.5f, (yTop - yBot) * 0.5f);
    const float shadowR = p.shadowRadius * s, shadowOff = p.shadowOffset * s;
    const float margin = (p.shadow > 0.f ? shadowR + shadowOff : 0.f) + 2.f;

    float qx0 = x0 - margin, qx1 = x1 + margin, qy0 = yBot - margin, qy1 = yTop + margin;
    ImVec2 c2(0, 0), h2(0, 0);
    if (p.hasSecond) {
        const ImVec2 a2 = g.ToFb(p.min2), b2 = g.ToFb(p.max2);
        c2 = ImVec2((a2.x + b2.x) * 0.5f, (a2.y + b2.y) * 0.5f);
        h2 = ImVec2((b2.x - a2.x) * 0.5f, (a2.y - b2.y) * 0.5f);
        qx0 = std::min(qx0, a2.x - margin);
        qx1 = std::max(qx1, b2.x + margin);
        qy0 = std::min(qy0, b2.y - margin);
        qy1 = std::max(qy1, a2.y + margin);
    }

    const auto& u = g.m_uGlass;
    glUseProgram(g.m_progGlass);
    glUniform2f(u.res, float(g.m_fbW), float(g.m_fbH));
    glUniform4f(u.quad, qx0, qy0, qx1, qy1);
    glUniform4f(u.rect, c.x, c.y, h.x, h.y);
    glUniform1f(u.radius, p.radius * s);
    if (p.hasSecond) {
        glUniform4f(u.rect2, c2.x, c2.y, std::max(h2.x, 0.f), std::max(h2.y, 0.f));
        glUniform1f(u.radius2, p.radius2 * s);
        glUniform1f(u.merge, std::max(0.f, p.merge * s));
    } else {
        glUniform1f(u.merge, -1.f);
    }
    glUniform1f(u.bevel, p.bevel * s);
    glUniform1f(u.refract, p.refraction * g.refraction * p.bevel * 0.6f * s);
    glUniform1f(u.zoom, std::max(0.2f, p.zoom));
    glUniform1f(u.frost, std::clamp(p.frost * std::min(1.f, g.blurStrength * 1.6f), 0.f, 1.f));
    glUniform4f(u.tint, p.tint.x, p.tint.y, p.tint.z, std::clamp(p.tint.w * g.tintScale, 0.f, 1.f));
    glUniform1f(u.sat, p.saturation);
    glUniform1f(u.spec, p.specular * g.specular);
    glUniform1f(u.chroma, p.chroma);
    glUniform4f(u.shadow, p.shadow, shadowR, shadowOff, 0.f);
    glUniform1f(u.alpha, std::clamp(p.alpha, 0.f, 1.f));
    glUniform1f(u.bright, p.brighten);
    glUniform1f(u.dark, g.m_theme.dark);

    unsigned sharp = g.m_scene.tex, blur = g.m_sceneBlurTex;
    if (p.captured && g.m_captureValid) {
        sharp = g.m_capture.tex;
        blur = g.m_captureBlurValid ? g.m_captureBlurTex : g.m_capture.tex;
    }
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, blur);
    glBindSampler(1, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, sharp);
    glBindSampler(0, 0);
    glUniform1i(u.sharp, 0);
    glUniform1i(u.blur, 1);

    glBindVertexArray(g.m_vao);
    g.ApplyScissor(cmd, false);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void Glass::CaptureCallback(const ImDrawList*, const ImDrawCmd* cmd)
{
    Glass& g = g_glass;
    const bool blurred = cmd->UserCallbackData != nullptr;
    GLint drawFbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(drawFbo));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g.m_capture.fbo);
    glBlitFramebuffer(0, 0, g.m_fbW, g.m_fbH, 0, 0, g.m_fbW, g.m_fbH, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    g.m_captureValid = true;
    g.m_captureBlurValid = false;
    if (blurred) {
        g.m_captureBlurTex = g.RunBlur(g.m_captureBlur, g.m_capture.tex, g.m_fbW, g.m_fbH);
        g.m_captureBlurValid = true;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, GLuint(drawFbo));
    glViewport(0, 0, g.m_fbW, g.m_fbH);
    glEnable(GL_BLEND);
    glEnable(GL_SCISSOR_TEST);
    glActiveTexture(GL_TEXTURE0);
}

void Glass::DimCallback(const ImDrawList*, const ImDrawCmd* cmd)
{
    Glass& g = g_glass;
    const DimData* d = static_cast<const DimData*>(cmd->UserCallbackData);
    if (!d) return;
    const unsigned tex = g.m_captureBlurValid ? g.m_captureBlurTex : g.m_sceneBlurTex;
    glUseProgram(g.m_progDim);
    glUniform1i(g.m_uDim.blur, 0);
    glUniform2f(g.m_uDim.res, float(g.m_fbW), float(g.m_fbH));
    glUniform4f(g.m_uDim.tint, d->tint.x, d->tint.y, d->tint.z, d->tint.w);
    glUniform1f(g.m_uDim.amount, std::clamp(d->amount, 0.f, 1.f));
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBindSampler(0, 0);
    glBindVertexArray(g.m_vao);
    glDisable(GL_SCISSOR_TEST);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

bool Glass::RenderToPixels(ImDrawData* dd, int w, int h, unsigned char* out)
{
    if (!m_ready || !dd) return false;
    Tex t;
    CreateTex(t, w, h, false);
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glViewport(0, 0, w, h);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(dd);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, out);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    DestroyTex(t);
    // OpenGL отдаёт строки снизу вверх и с premultiplied alpha — исправляем.
    for (int y = 0; y < h / 2; ++y)
        for (int x = 0; x < w * 4; ++x)
            std::swap(out[y * w * 4 + x], out[(h - 1 - y) * w * 4 + x]);
    for (int i = 0; i < w * h; ++i) {
        unsigned char* px = out + i * 4;
        if (px[3] > 0 && px[3] < 255)
            for (int k = 0; k < 3; ++k) px[k] = (unsigned char)std::min(255, px[k] * 255 / px[3]);
    }
    return true;
}

} // namespace gfx
