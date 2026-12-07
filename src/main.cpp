// Мопстуз — точка входа: окно GLFW, OpenGL 3.3, Dear ImGui и жидкое стекло.
#include "app/App.h"
#include "app/Theme.h"
#include "app/Widgets.h"
#include "gfx/Glass.h"
#include "gfx/PngWriter.h"
#include "pugtooth_version.h"

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

extern const unsigned char g_font_semibold[];
extern const size_t g_font_semibold_size;
extern const unsigned char g_font_extrabold[];
extern const size_t g_font_extrabold_size;

namespace {

struct Cli {
    bool        demo = false;
    int         dark = -1;
    std::string screenshot;
    std::string scenario;
    std::string iconOut;
    float       delay = 3.f;
    int         width = 1280;
    int         height = 820;
    float       scale = 0.f;
};

void PrintHelp()
{
    std::printf(
        "Мопстуз %s — подключение Bluetooth-клавиатур, мышей, наушников и прочих друзей.\n\n"
        "Параметры:\n"
        "  --demo               демо-режим с воображаемыми устройствами\n"
        "  --dark | --light     тема «Чёрный мопс» или «Палевый мопс»\n"
        "  --size ШxВ           размер окна (по умолчанию 1280x820)\n"
        "  --scale N            масштаб интерфейса (по умолчанию — как у монитора)\n"
        "  --screenshot FILE    сохранить снимок окна в PNG и выйти\n"
        "  --delay SEC          через сколько секунд снимать (по умолчанию 3)\n"
        "  --scenario NAME      сценарий для снимка: main, inspector, pair, confirm, pin,\n"
        "                       authorize, settings, about, input, forget, toast, off\n"
        "  --icon-out DIR       сохранить иконку приложения в PNG разных размеров и выйти\n"
        "  --version            показать версию\n",
        PUGTOOTH_VERSION);
}

// -1 — продолжать, иначе код выхода.
int ParseCli(int argc, char** argv, Cli& c)
{
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> const char* {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "Параметру %s нужно значение\n", a.c_str());
                return nullptr;
            }
            return argv[++i];
        };
        const char* v = nullptr;
        if (a == "--demo") c.demo = true;
        else if (a == "--dark") c.dark = 1;
        else if (a == "--light") c.dark = 0;
        else if (a == "--screenshot") { if (!(v = next())) return 2; c.screenshot = v; }
        else if (a == "--scenario") { if (!(v = next())) return 2; c.scenario = v; }
        else if (a == "--icon-out") { if (!(v = next())) return 2; c.iconOut = v; }
        else if (a == "--delay") { if (!(v = next())) return 2; c.delay = float(std::atof(v)); }
        else if (a == "--scale") { if (!(v = next())) return 2; c.scale = std::clamp(float(std::atof(v)), 0.5f, 4.f); }
        else if (a == "--size") {
            if (!(v = next())) return 2;
            int w = 0, h = 0;
            if (std::sscanf(v, "%dx%d", &w, &h) != 2 || w < 320 || h < 240) {
                std::fprintf(stderr, "Неверный размер: %s (нужно, например, 1280x820)\n", v);
                return 2;
            }
            c.width = w;
            c.height = h;
        }
        else if (a == "--help" || a == "-h") { PrintHelp(); return 0; }
        else if (a == "--version") { std::printf("Мопстуз %s\n", PUGTOOTH_VERSION); return 0; }
        else {
            std::fprintf(stderr, "Неизвестный параметр: %s\n\n", a.c_str());
            PrintHelp();
            return 2;
        }
    }
    return -1;
}

void GlfwError(int code, const char* desc)
{
    std::fprintf(stderr, "[glfw] ошибка %d: %s\n", code, desc);
}

float MonitorScale(GLFWwindow* w)
{
#if defined(__APPLE__)
    (void)w;
    return 1.f;  // на macOS «ретина» уже учтена во framebuffer
#else
    float sx = 1.f, sy = 1.f;
    glfwGetWindowContentScale(w, &sx, &sy);
    return std::clamp(std::max(sx, sy), 0.5f, 4.f);
#endif
}

// Нарисовать иконку-мопса в RGBA (после первого кадра: нужен готовый атлас).
std::vector<unsigned char> RenderIcon(int size)
{
    std::vector<unsigned char> px(size_t(size) * size_t(size) * 4u);
    ImDrawList dl(ImGui::GetDrawListSharedData());
    dl._ResetForNewFrame();
    dl._SetPixelDensity(1.0f);  // без этого в ImGui 1.93 пропадают линии и вогнутые заливки
    dl.PushClipRect(ImVec2(0, 0), ImVec2(float(size), float(size)));
    dl.PushTexture(ImGui::GetIO().Fonts->TexRef);
    App::DrawAppIcon(&dl, ImVec2(float(size) * 0.5f, float(size) * 0.5f), float(size) * 0.92f);
    ImDrawData dd;
    dd.Valid = true;
    dd.CmdLists.push_back(&dl);
    dd.TotalVtxCount = dl.VtxBuffer.Size;
    dd.TotalIdxCount = dl.IdxBuffer.Size;
    dd.DisplayPos = ImVec2(0, 0);
    dd.DisplaySize = ImVec2(float(size), float(size));
    dd.FramebufferScale = ImVec2(1, 1);
    dd.Textures = nullptr;
    if (!gfx::GetGlass().RenderToPixels(&dd, size, size, px.data())) px.clear();
    return px;
}

void SetWindowIcon(GLFWwindow* window)
{
#if defined(__APPLE__)
    (void)window;
#else
#if GLFW_VERSION_MAJOR * 100 + GLFW_VERSION_MINOR >= 304
    if (glfwGetPlatform() == GLFW_PLATFORM_WAYLAND) return;  // Wayland не умеет иконки окон
#endif
    const int sizes[] = {16, 24, 32, 48, 64, 128};
    std::vector<std::vector<unsigned char>> pixels;
    std::vector<GLFWimage> images;
    for (int s : sizes) {
        pixels.push_back(RenderIcon(s));
        if (pixels.back().empty()) return;
    }
    for (size_t i = 0; i < pixels.size(); ++i) images.push_back(GLFWimage{sizes[i], sizes[i], pixels[i].data()});
    glfwSetWindowIcon(window, int(images.size()), images.data());
#endif
}

bool ExportIcons(const std::string& dir)
{
    bool ok = true;
    for (int s : {16, 24, 32, 48, 64, 128, 256}) {
        const std::vector<unsigned char> px = RenderIcon(s);
        const std::string path = dir + "/pugtooth-" + std::to_string(s) + ".png";
        if (px.empty() || !gfx::WritePng(path, s, s, px.data())) {
            std::fprintf(stderr, "Не удалось сохранить %s\n", path.c_str());
            ok = false;
        } else {
            std::printf("%s\n", path.c_str());
        }
    }
    return ok;
}

bool SaveScreenshot(const std::string& path, int w, int h)
{
    std::vector<unsigned char> px(size_t(w) * size_t(h) * 4u);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glReadBuffer(GL_BACK);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    const size_t row = size_t(w) * 4u;
    std::vector<unsigned char> tmp(row);
    for (int y = 0; y < h / 2; ++y) {
        unsigned char* a = px.data() + size_t(y) * row;
        unsigned char* b = px.data() + size_t(h - 1 - y) * row;
        std::memcpy(tmp.data(), a, row);
        std::memcpy(a, b, row);
        std::memcpy(b, tmp.data(), row);
    }
    for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
    return gfx::WritePng(path, w, h, px.data());
}

} // namespace

int main(int argc, char** argv)
{
    Cli cli;
    if (const int code = ParseCli(argc, argv, cli); code >= 0) return code;

    glfwSetErrorCallback(GlfwError);
    if (!glfwInit()) {
        std::fprintf(stderr, "Не удалось запустить GLFW — нет графической среды?\n");
        return 1;
    }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#if defined(__APPLE__)
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
    glfwWindowHint(GLFW_COCOA_RETINA_FRAMEBUFFER, GLFW_TRUE);
#endif
    glfwWindowHint(GLFW_SCALE_TO_MONITOR, cli.screenshot.empty() ? GLFW_TRUE : GLFW_FALSE);
    glfwWindowHint(GLFW_SAMPLES, 0);
    glfwWindowHint(GLFW_DEPTH_BITS, 0);
    glfwWindowHint(GLFW_STENCIL_BITS, 0);

    GLFWwindow* window = glfwCreateWindow(cli.width, cli.height, "Мопстуз — Bluetooth для мопсов", nullptr, nullptr);
    if (!window) {
        std::fprintf(stderr, "Не удалось создать окно: нужна видеокарта с OpenGL 3.3\n");
        glfwTerminate();
        return 1;
    }
    glfwSetWindowSizeLimits(window, 640, 480, GLFW_DONT_CARE, GLFW_DONT_CARE);
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    if (!gladLoadGL(glfwGetProcAddress)) {
        std::fprintf(stderr, "Не удалось загрузить OpenGL 3.3\n");
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;

    ImFontConfig fc;
    fc.FontDataOwnedByAtlas = false;
    std::snprintf(fc.Name, sizeof(fc.Name), "Nunito SemiBold");
    ImFont* regular = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(g_font_semibold), int(g_font_semibold_size), 16.f, &fc);
    std::snprintf(fc.Name, sizeof(fc.Name), "Nunito ExtraBold");
    ImFont* bold = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(g_font_extrabold), int(g_font_extrabold_size), 16.f, &fc);
    io.FontDefault = regular;
    ui::SetFonts(regular, bold);

    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 330 core");

    gfx::Glass& glass = gfx::GetGlass();
    if (!glass.Init()) std::fprintf(stderr, "Шейдеры стекла недоступны — будут простые панели\n");

    App::Options opt;
    opt.forceDemo = cli.demo;
    opt.scenario = cli.scenario;
    opt.darkOverride = cli.dark;
    if ((!cli.screenshot.empty() || !cli.iconOut.empty()) && opt.scenario.empty()) opt.scenario = "main";
    auto app = std::make_unique<App>(window, opt);

    float appliedScale = -1.f;
    const double start = glfwGetTime();
    int frame = 0;
    int exitCode = 0;
    while (!glfwWindowShouldClose(window)) {
        const bool interactive = cli.screenshot.empty() && cli.iconOut.empty();
        if (interactive && glfwGetWindowAttrib(window, GLFW_ICONIFIED)) {
            glfwWaitEventsTimeout(0.25);
            continue;
        }
        if (interactive && !glfwGetWindowAttrib(window, GLFW_FOCUSED)) glfwWaitEventsTimeout(1.0 / 30.0);
        else glfwPollEvents();

        int fbW = 0, fbH = 0;
        glfwGetFramebufferSize(window, &fbW, &fbH);
        if (fbW <= 0 || fbH <= 0) {
            glfwWaitEventsTimeout(0.1);
            continue;
        }

        const float scale = (cli.scale > 0.f ? cli.scale : MonitorScale(window)) * app->UiZoom();
        const bool dirty = app->StyleDirty();
        if (dirty || std::fabs(scale - appliedScale) > 1e-3f) {
            appliedScale = scale;
            ui::SetScale(scale);
            theme::ApplyImGuiStyle(scale);
            glass.SetTheme(theme::Get().wallpaper);
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        app->Frame();
        ImGui::Render();

        // Делим кадр: фоновый список (декорации за стеклом) уходит в буфер обоев,
        // остальное рисуется поверх, а стеклянные панели — колбэками посреди списков.
        ImDrawData* dd = ImGui::GetDrawData();
        ImDrawList* bgList = ImGui::GetBackgroundDrawList();
        ImDrawData deco, uiData;
        for (ImDrawData* d : {&deco, &uiData}) {
            d->Valid = true;
            d->FrameCount = dd->FrameCount;
            d->DisplayPos = dd->DisplayPos;
            d->DisplaySize = dd->DisplaySize;
            d->FramebufferScale = dd->FramebufferScale;
            d->OwnerViewport = dd->OwnerViewport;
            d->Textures = dd->Textures;
        }
        for (ImDrawList* l : dd->CmdLists) {
            ImDrawData& t = (l == bgList) ? deco : uiData;
            t.CmdLists.push_back(l);
            t.TotalVtxCount += l->VtxBuffer.Size;
            t.TotalIdxCount += l->IdxBuffer.Size;
        }

        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, fbW, fbH);
        const ImVec4 base = theme::Get().wallpaper.base;
        glClearColor(base.x, base.y, base.z, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        if (glass.Ready()) {
            glass.RenderScene(fbW, fbH, app->WallpaperTime(), scale, &deco);
            glass.Present();
            glass.SetDrawData(&uiData);
            ImGui_ImplOpenGL3_RenderDrawData(&uiData);
        } else {
            ImGui_ImplOpenGL3_RenderDrawData(dd);
        }

        if (!cli.iconOut.empty() && frame >= 2) {
            exitCode = ExportIcons(cli.iconOut) ? 0 : 1;
            break;
        }
        if (!cli.screenshot.empty() && frame >= 3 && glfwGetTime() - start >= double(cli.delay)) {
            if (SaveScreenshot(cli.screenshot, fbW, fbH)) {
                std::printf("Снимок сохранён: %s (%dx%d)\n", cli.screenshot.c_str(), fbW, fbH);
            } else {
                std::fprintf(stderr, "Не удалось сохранить снимок %s\n", cli.screenshot.c_str());
                exitCode = 1;
            }
            break;
        }
        glfwSwapBuffers(window);
        if (frame == 2 && interactive) SetWindowIcon(window);
        ++frame;
    }

    app.reset();
    glass.Shutdown();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return exitCode;
}
