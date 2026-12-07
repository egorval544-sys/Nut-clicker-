// Мопстуз — настройки, «о программе», тосты и модальные окна.
#include "App.h"
#include "AppUi.h"
#include "pugtooth_version.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace appui;

// ============================================================================
// Настройки
// ============================================================================
void App::DrawSettingsPage(float width)
{
    const auto& pal = theme::Get();
    const float cardW = std::min(width, Px(780));
    const float gap = Px(18);

    // --- Внешний вид ---
    {
        GlassCard c;
        BeginGlassCard(c, cardW);
        const float iw = cardW - c.pad * 2.f;
        CardTitle("Внешний вид", pug::Icon::Sparkle, iw);

        static const char* const kThemes[] = {"Палевый мопс", "Чёрный мопс"};
        int th = m_settings.darkTheme ? 1 : 0;
        if (RowSegmented("##theme", "Тема", "Светлая палевая или тёмная, как ночной мопс.", &th, kThemes, 2, iw, Px(300))) {
            m_settings.darkTheme = th == 1;
            ApplyLook();
        }
        static const char* const kZoom[] = {"90%", "100%", "115%", "130%", "150%"};
        static const float kZoomV[] = {0.9f, 1.0f, 1.15f, 1.3f, 1.5f};
        int zi = 1;
        for (int i = 0; i < 5; ++i)
            if (std::fabs(m_settings.uiZoom - kZoomV[i]) < 0.02f) zi = i;
        if (RowSegmented("##zoom", "Масштаб", "Размер всего интерфейса.", &zi, kZoom, 5, iw, Px(330))) m_settings.uiZoom = kZoomV[zi];

        bool look = false;
        look |= RowToggle("##live", "Живые обои", "Пятна на фоне медленно плывут, а косточки дрейфуют за стеклом.", &m_settings.liveWallpaper, iw);
        look |= RowToggle("##simple", "Простое стекло", "Без шейдеров: для слабой видеокарты или удалённого рабочего стола.",
                          &m_settings.simpleGlass, iw);
        const bool shaders = !m_settings.simpleGlass && gfx::GetGlass().Ready();
        if (shaders) {
            look |= RowSlider("##blur", "Размытие", &m_settings.blur, 0.f, 2.f, "%.2f", iw);
            look |= RowSlider("##refr", "Преломление", &m_settings.refraction, 0.f, 2.f, "%.2f", iw);
            look |= RowSlider("##spec", "Блики", &m_settings.specular, 0.f, 2.f, "%.2f", iw);
            look |= RowSlider("##tint", "Подкраска", &m_settings.tint, 0.f, 2.f, "%.2f", iw);
            Gap(Px(4));
            ImGui::PushID("resetLook");
            ui::ButtonOpts bo;
            bo.hasIcon = true;
            bo.icon = pug::Icon::Sparkle;
            bo.fontSize = 14.f;
            if (ui::Button("##reset", "Вернуть как было", ImVec2(Px(200), Px(36)), bo)) {
                m_settings.blur = m_settings.refraction = m_settings.specular = m_settings.tint = 1.f;
                look = true;
            }
            ImGui::PopID();
        } else if (!gfx::GetGlass().Ready()) {
            Paragraph("Видеокарта не потянула шейдеры стекла, поэтому включены простые панели.", iw, pal.warn, 13.f);
        }
        if (look) ApplyLook();
        EndGlassCard(c, gap);
    }

    // --- Поиск и подключение ---
    {
        GlassCard c;
        BeginGlassCard(c, cardW);
        const float iw = cardW - c.pad * 2.f;
        CardTitle("Поиск и подключение", pug::Icon::Radar, iw);
        RowToggle("##scanStart", "Нюхать эфир при запуске", "Сразу искать устройства, как только откроется окно.", &m_settings.scanOnStart, iw);
        static const char* const kTimeouts[] = {"30 с", "1 мин", "2 мин", "Без конца"};
        static const int kTimeoutV[] = {30, 60, 120, 0};
        int ti = 1;
        for (int i = 0; i < 4; ++i)
            if (m_settings.scanTimeout == kTimeoutV[i]) ti = i;
        if (RowSegmented("##timeout", "Сколько нюхать", "Поиск расходует батарейку, поэтому мопс устаёт.", &ti, kTimeouts, 4, iw, Px(340)))
            m_settings.scanTimeout = kTimeoutV[ti];
        if (RowToggle("##trustNew", "Доверять новым друзьям", "Сопряжённые устройства смогут подключаться сами.", &m_settings.autoTrust, iw) && m_backend)
            m_backend->SetAutoTrust(m_settings.autoTrust);
        if (RowToggle("##autoConn", "Подключать сразу", "После знакомства мопс сам подключит устройство.", &m_settings.autoConnect, iw) && m_backend)
            m_backend->SetAutoConnect(m_settings.autoConnect);
        RowToggle("##unnamed", "Показывать безымянных", "Устройства без имени — обычно чужие датчики и маячки.", &m_settings.showUnnamed, iw);
        EndGlassCard(c, gap);
    }

    // --- Bluetooth ---
    {
        GlassCard c;
        BeginGlassCard(c, cardW);
        const float iw = cardW - c.pad * 2.f;
        CardTitle("Bluetooth", pug::Icon::Bluetooth, iw);
        const bool demo = m_backend && m_backend->IsDemo();
        RowValue("Бэкенд", m_backend ? std::string(m_backend->Name()) : std::string("—"), iw);
        RowValue("Адаптер", m_adapter.present ? (m_adapter.name.empty() ? std::string("без имени") : m_adapter.name) : std::string("не найден"), iw);
        RowValue("Адрес адаптера", m_adapter.address.empty() ? std::string("—") : m_adapter.address, iw, true);
        Gap(Px(12));
        if (m_backend) {
            const std::string st = m_backend->StatusLine();
            if (!st.empty()) {
                Paragraph(st.c_str(), iw, pal.textDim, 13.f);
                Gap(Px(12));
            }
        }
        if (!m_backendNote.empty()) {
            Paragraph(m_backendNote.c_str(), iw, pal.warn, 13.f);
            Gap(Px(12));
        }
        const bool native = bt::HasNativeBackend();
        bool demoV = demo;
        if (RowToggle("##demo", "Демо-режим",
                      native ? "Воображаемые устройства — чтобы потрогать приложение без Bluetooth."
                             : "В этой сборке нет настоящего Bluetooth, поэтому работает только демо.",
                      &demoV, iw, !native)) {
            m_settings.demoMode = demoV;
            SwitchBackend(demoV);
        }
        EndGlassCard(c, gap);
    }

    // --- Файл настроек ---
    {
        GlassCard c;
        BeginGlassCard(c, cardW);
        const float iw = cardW - c.pad * 2.f;
        CardTitle("Где живут настройки", pug::Icon::Bone, iw);
        const std::filesystem::path dir = Settings::ConfigDir();
        std::string path = dir.empty() ? std::string("Не удалось найти папку настроек") : Settings::PathText(dir / "settings.ini");
        if (!m_persist) path = "Сценарий скриншота — настройки не сохраняются";
        Paragraph(path.c_str(), iw, pal.textDim, 13.5f);
        EndGlassCard(c, Px(4));
    }
}

// ============================================================================
// О программе
// ============================================================================
void App::DrawAboutPage(float width)
{
    const auto& pal = theme::Get();
    const float cardW = std::min(width, Px(780));
    GlassCard c;
    BeginGlassCard(c, cardW, Px(28));
    const float iw = cardW - c.pad * 2.f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();

    const float ps = Px(150);
    pug::Look look;
    look.mood = pug::Mood::Happy;
    look.prop = pug::Prop::Headphones;
    look.time = m_time;
    look.blink = pug::BlinkCurve(m_time, 5u);
    look.black = pal.dark;
    look.accent = KindAccent(bt::DeviceKind::Headphones);
    const ImVec2 pc(o.x + ps * 0.5f, o.y + ps * 0.5f);
    const ImVec2 mp = ImGui::GetIO().MousePos;
    if (ImGui::IsMousePosValid(&mp)) {
        look.lookX = std::clamp((mp.x - pc.x) / Px(300), -1.f, 1.f);
        look.lookY = std::clamp((mp.y - pc.y) / Px(300), -1.f, 1.f);
    }
    pug::DrawPug(dl, pc, ps, look);

    const float tx = o.x + ps + Px(24);
    const float tw = iw - ps - Px(24);
    ui::Text(dl, ui::Bold(), Px(30), ImVec2(tx, o.y + Px(14)), theme::Col(pal.text), "Мопстуз");
    char ver[64];
    std::snprintf(ver, sizeof(ver), "версия %s", PUGTOOTH_VERSION);
    ui::Text(dl, ui::Bold(), Px(14), ImVec2(tx + ui::Measure(ui::Bold(), Px(30), "Мопстуз").x + Px(12), o.y + Px(28)),
             theme::Col(pal.accent), ver);
    ui::Text(dl, ui::Regular(), Px(15), ImVec2(tx, o.y + Px(56)), theme::Col(pal.textDim),
             "Подключает клавиатуры, мышки, наушники, колонки и геймпады по Bluetooth. Стекло — жидкое, мопсы — настоящие.",
             nullptr, tw);
    ImGui::Dummy(ImVec2(iw, ps + Px(16)));

    auto section = [&](const char* title) {
        Gap(Px(8));
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ui::Text(dl, ui::Bold(), Px(16), p, theme::Col(pal.text), title);
        ImGui::Dummy(ImVec2(iw, Px(26)));
    };
    auto bullet = [&](const char* text) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        pug::DrawPaw(dl, ImVec2(p.x + Px(8), p.y + Px(9)), Px(12), theme::Col(pal.accent), -0.3f);
        const float bw = iw - Px(26);
        const float h = ui::Measure(ui::Regular(), Px(14), text, nullptr, bw).y;
        ui::Text(dl, ui::Regular(), Px(14), ImVec2(p.x + Px(24), p.y), theme::Col(pal.text, 0.9f), text, nullptr, bw);
        ImGui::Dummy(ImVec2(iw, h + Px(7)));
    };

    section("Что умеет");
    bullet("Нюхает эфир и находит устройства рядом: клавиатуры, мыши, наушники, колонки, геймпады, телефоны.");
    bullet("Знакомит (сопрягает) с любым способом проверки: код на клавиатуре, PIN, сравнение цифр, просто «разрешить».");
    bullet("Подключает, отключает и забывает устройства, показывает заряд батареи и силу сигнала.");
    bullet("Работает с BlueZ в Linux и с Bluetooth Windows 10/11, а без адаптера — в демо-режиме.");

    section("Горячие клавиши");
    bullet("Ctrl+F — поиск,  F5 — нюхать эфир,  Ctrl+T — сменить мопса (тему).");
    bullet("Enter — подключить или отключить выбранное,  Delete — забыть,  Esc — закрыть инспектор.");
    bullet("Ctrl+1…7 — разделы бокового меню.");

    section("Из чего сделан");
    char libs[256];
    int glfwMaj = 0, glfwMin = 0, glfwRev = 0;
    glfwGetVersion(&glfwMaj, &glfwMin, &glfwRev);
    std::snprintf(libs, sizeof(libs), "Dear ImGui %s, GLFW %d.%d.%d, OpenGL 3.3 и свои шейдеры жидкого стекла. Шрифт Nunito (SIL OFL).",
                  ImGui::GetVersion(), glfwMaj, glfwMin, glfwRev);
    bullet(libs);

    static const char* const kFacts[] = {
        "Мопсы родом из Китая: две тысячи лет назад они жили при императорском дворе.",
        "Складки на лбу мопса когда-то сравнивали с иероглифом «принц».",
        "Группа мопсов называется «ворчание» (a grumble of pugs).",
        "Мопсы храпят громче многих людей — и гордятся этим.",
        "Голландский принц Вильгельм Оранский, по легенде, спасся благодаря лаю своего мопса.",
    };
    section("Факт о мопсах");
    const int fi = int(m_time / 8.f) % int(sizeof(kFacts) / sizeof(kFacts[0]));
    bullet(kFacts[fi]);
    EndGlassCard(c, Px(4));
}

// ============================================================================
// Тосты — стеклянные капсулы внизу
// ============================================================================
void App::DrawToasts(ImVec2 origin, ImVec2 size)
{
    const auto& pal = theme::Get();
    gfx::Glass& glass = gfx::GetGlass();
    const float now = m_time;
    for (Toast& t : m_toasts)
        if (!t.dismissed && double(now) - t.born > t.life) { t.dismissed = true; t.dismissAt = now; }
    m_toasts.erase(std::remove_if(m_toasts.begin(), m_toasts.end(),
                                  [&](const Toast& t) { return t.dismissed && now - t.dismissAt > 0.35f; }),
                   m_toasts.end());

    const float w = std::min(Px(470), size.x - Px(32));
    const float gap = Px(10);
    const float textX = Px(58), padR = Px(20);
    const float fs = Px(14.5f);
    std::vector<float> heights(m_toasts.size());
    float total = 0.f;
    for (size_t i = 0; i < m_toasts.size(); ++i) {
        const float th = ui::Measure(ui::Bold(), fs, m_toasts[i].text.c_str(), nullptr, w - textX - padR).y;
        heights[i] = std::max(Px(56), th + Px(30));
        total += heights[i] + gap;
    }

    ImVec2 winPos(origin.x - Px(2000), origin.y), winSize(Px(10), Px(10));
    if (!m_toasts.empty()) {
        winSize = ImVec2(w + Px(60), total + Px(50));
        winPos = ImVec2(origin.x + (size.x - winSize.x) * 0.5f, origin.y + size.y - winSize.y - Px(4));
    }
    ImGui::SetNextWindowPos(winPos);
    ImGui::SetNextWindowSize(winSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::Begin("##toasts", nullptr,
                 kLayerFlags | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                     (m_toasts.empty() ? ImGuiWindowFlags_NoInputs : 0));
    if (!m_toasts.empty()) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        glass.CaptureBackdrop(dl, true);
        float y = winPos.y + winSize.y - Px(22);
        for (int i = int(m_toasts.size()) - 1; i >= 0; --i) {
            Toast& t = m_toasts[size_t(i)];
            const float h = heights[size_t(i)];
            y -= h;
            const float age = float(double(now) - t.born);
            const float in = EaseOutBack(age / 0.45f);
            const float out = t.dismissed ? std::clamp(1.f - (now - t.dismissAt) / 0.3f, 0.f, 1.f) : 1.f;
            const float a = std::clamp(age / 0.2f, 0.f, 1.f) * out;
            const ImGuiID yid = ImHashStr("toast", 0, ImGuiID(t.id));
            if (!t.placed) { ui::AnimSet(yid, y); t.placed = true; }
            const float ty = ui::Approach(yid, y, 14.f) + (1.f - in) * Px(26) + (1.f - out) * Px(16);
            const float sx = (1.f - in) * Px(30);
            const ImVec2 mn(winPos.x + (winSize.x - w) * 0.5f + sx, ty), mx(mn.x + w - 2.f * sx, ty + h);

            gfx::GlassParams gp;
            gp.captured = true;
            gp.tint = pal.strongTint;
            gp.radius = std::min(h * 0.5f, Px(28));
            gp.bevel = Px(16);
            gp.shadow = 0.22f * a;
            gp.shadowRadius = Px(18);
            gp.shadowOffset = Px(7);
            gp.alpha = a;
            gp.unclipped = true;
            glass.Panel(dl, mn, mx, gp);

            ImVec4 kc = pal.accent;
            pug::Icon icon = pug::Icon::Info;
            switch (t.kind) {
            case bt::EventKind::Success: kc = pal.good; icon = pug::Icon::Check; break;
            case bt::EventKind::Warning: kc = pal.warn; icon = pug::Icon::Info; break;
            case bt::EventKind::Error:   kc = pal.bad; icon = pug::Icon::Close; break;
            default: break;
            }
            if (t.deviceKind != bt::DeviceKind::Unknown && t.kind != bt::EventKind::Error) icon = pug::IconForKind(t.deviceKind);
            const ImVec2 ic(mn.x + Px(30), mn.y + h * 0.5f);
            dl->AddCircleFilled(ic, Px(17), theme::Col(kc, 0.95f * a));
            pug::DrawIcon(dl, icon, ic, Px(18), IM_COL32(255, 255, 255, int(255 * a)));
            ui::Text(dl, ui::Bold(), fs, ImVec2(mn.x + textX, mn.y + (h - ui::Measure(ui::Bold(), fs, t.text.c_str(), nullptr, w - textX - padR).y) * 0.5f),
                     theme::Col(pal.text, a), t.text.c_str(), nullptr, w - textX - padR);

            ImGui::PushID(int(t.id));
            ImGui::SetCursorScreenPos(mn);
            if (ImGui::InvisibleButton("##toast", ImVec2(std::max(1.f, mx.x - mn.x), h)) && !t.dismissed) {
                t.dismissed = true;
                t.dismissAt = now;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                t.born = std::max(t.born, double(now) - t.life + 1.5);  // пока наведено — не исчезает
            }
            ImGui::PopID();
            y -= gap;
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

// ============================================================================
// Окно сопряжения
// ============================================================================
namespace {

constexpr ImGuiWindowFlags kModalFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
                                         ImGuiWindowFlags_AlwaysAutoResize;

void ModalGlass(ImDrawList* dl, ImGuiWindow* win, float anim)
{
    const auto& pal = theme::Get();
    gfx::Glass& glass = gfx::GetGlass();
    glass.CaptureBackdrop(dl, true);
    glass.BackdropDim(dl, anim, pal.dimTint);
    gfx::GlassParams gp;
    gp.captured = true;
    gp.tint = pal.strongTint;
    gp.radius = Px(34);
    gp.bevel = Px(26);
    gp.shadow = 0.32f;
    gp.shadowRadius = Px(36);
    gp.shadowOffset = Px(14);
    gp.alpha = std::clamp(anim * 1.4f, 0.f, 1.f);
    gp.unclipped = true;
    glass.Panel(dl, win->Pos, win->Pos + win->Size, gp);
}

} // namespace

void App::DrawPromptModal()
{
    const float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.f, 0.1f);
    m_promptAnim = std::clamp(m_promptAnim + (m_promptOpen ? dt * 4.5f : -dt * 6.f), 0.f, 1.f);
    const bool isOpen = ImGui::IsPopupOpen("##prompt");
    if (!m_promptOpen && m_promptAnim <= 0.f && !isOpen) return;
    if (m_promptOpen && !isOpen) ImGui::OpenPopup("##prompt");

    const auto& pal = theme::Get();
    const bt::PairingPrompt& v = m_promptView;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float e = m_promptOpen ? EaseOutBack(m_promptAnim) : EaseOut(m_promptAnim);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f + (1.f - e) * Px(46)),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Px(32), Px(26)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, std::clamp(m_promptAnim * 1.5f, 0.f, 1.f));
    if (ImGui::BeginPopupModal("##prompt", nullptr, kModalFlags)) {
        ImGuiWindow* win = ImGui::GetCurrentWindow();
        ImDrawList* dl = win->DrawList;
        dl->ChannelsSplit(2);
        dl->ChannelsSetCurrent(1);

        const float W = Px(440);
        const float cx = ImGui::GetCursorScreenPos().x + W * 0.5f;
        const bool live = m_promptOpen;
        auto respond = [&](bool accept, const std::string& input) {
            if (!live) return;
            if (m_backend) m_backend->RespondPrompt(v.id, accept, input);
            m_answeredPromptId = v.id;
            m_promptOpen = false;
        };

        // Мопс с аксессуаром устройства
        ImVec2 o = ImGui::GetCursorScreenPos();
        pug::Look look;
        look.prop = pug::PropForKind(v.deviceKind);
        look.accent = KindAccent(v.deviceKind);
        look.mood = (v.kind == bt::PromptKind::Authorize) ? pug::Mood::Happy : pug::Mood::Surprised;
        if (v.kind == bt::PromptKind::DisplayPasskey && v.entered >= 6) look.mood = pug::Mood::Happy;
        look.time = m_time;
        look.blink = pug::BlinkCurve(m_time, 21u);
        look.black = pal.dark;
        look.tilt = std::sin(m_time * 1.7f) * 0.06f;
        pug::DrawPug(dl, ImVec2(cx, o.y + Px(50)), Px(100), look);
        ImGui::Dummy(ImVec2(W, Px(108)));

        const std::string dev = bt::Quoted(v.deviceName);
        std::string title, body;
        switch (v.kind) {
        case bt::PromptKind::DisplayPasskey:
            title = "Набери код на клавиатуре";
            body = dev + " хочет убедиться, что это ты. Набери эти цифры на ней и нажми Enter.";
            break;
        case bt::PromptKind::ConfirmPasskey:
            title = "Цифры совпадают?";
            body = "Проверь, что " + dev + " показывает тот же код. Если да — смело дружим.";
            break;
        case bt::PromptKind::EnterPin:
            title = "Введи PIN-код";
            body = "Его просит " + dev + ". Обычно это 0000 или 1234 — загляни в инструкцию.";
            break;
        case bt::PromptKind::EnterPasskey:
            title = "Введи код с устройства";
            body = dev + " показывает шесть цифр — перепиши их сюда.";
            break;
        case bt::PromptKind::DisplayPin:
            title = "Введи PIN на устройстве";
            body = "Набери этот PIN на " + dev + ".";
            break;
        default:
            title = "Подружиться?";
            body = dev + " хочет подключиться к этому компьютеру.";
            break;
        }
        o = ImGui::GetCursorScreenPos();
        float h = CenteredText(dl, ui::Bold(), Px(23), ImVec2(cx, o.y), W, theme::Col(pal.text), title.c_str());
        h += Px(6);
        h += CenteredText(dl, ui::Regular(), Px(14.5f), ImVec2(cx, o.y + h), W - Px(20), theme::Col(pal.textDim), body.c_str());
        ImGui::Dummy(ImVec2(W, h + Px(22)));

        // Код — клавишами
        auto keycaps = [&](const std::string& digits, int pressedCount) {
            const int n = int(digits.size());
            const float kw = Px(50), kh = Px(58), kg = Px(8), mid = n == 6 ? Px(14) : 0.f;
            const float total = float(n) * kw + float(n - 1) * kg + mid;
            const ImVec2 p = ImGui::GetCursorScreenPos();
            float x = cx - total * 0.5f;
            for (int i = 0; i < n; ++i) {
                const float pr = ui::Approach(ImHashStr("key", 0, ImGuiID(i + 1)), i < pressedCount ? 1.f : 0.f, 18.f);
                const char s[2] = {digits[size_t(i)], 0};
                Keycap(dl, ImVec2(x, p.y), ImVec2(x + kw, p.y + kh), s, pr, pr);
                x += kw + kg + (i == 2 && n == 6 ? mid : 0.f);
            }
            ImGui::Dummy(ImVec2(W, kh + Px(10)));
        };

        char code[16];
        std::snprintf(code, sizeof(code), "%06u", unsigned(v.passkey % 1000000u));
        if (v.kind == bt::PromptKind::DisplayPasskey) {
            keycaps(code, std::max(0, v.entered));
            const float pr = ui::Approach(ImHashStr("key", 0, 99u), v.entered >= 6 ? 1.f : 0.f, 18.f);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            Keycap(dl, ImVec2(cx - Px(70), p.y + Px(4)), ImVec2(cx + Px(70), p.y + Px(50)), "Enter", pr, pr);
            ImGui::Dummy(ImVec2(W, Px(64)));
            const char* hint = v.entered < 0 ? "Мопс ждёт, пока ты наберёшь код…"
                             : v.entered >= 6 ? "Осталось нажать Enter!" : "Мопс видит каждую нажатую цифру";
            const float hh = CenteredText(dl, ui::Regular(), Px(13), ImVec2(cx, ImGui::GetCursorScreenPos().y), W, theme::Col(pal.textFaint), hint);
            ImGui::Dummy(ImVec2(W, hh + Px(18)));
        } else if (v.kind == bt::PromptKind::ConfirmPasskey) {
            keycaps(code, 0);
            Gap(Px(10));
        } else if (v.kind == bt::PromptKind::DisplayPin) {
            keycaps(v.pin.empty() ? std::string("0000") : v.pin.substr(0, 8), 0);
            Gap(Px(10));
        } else if (v.kind == bt::PromptKind::EnterPin || v.kind == bt::PromptKind::EnterPasskey) {
            const float fw = Px(260), fh = Px(54);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const ImVec2 fmn(cx - fw * 0.5f, p.y), fmx(cx + fw * 0.5f, p.y + fh);
            ui::ControlCapsule(dl, fmn, fmx, Px(18), 0.6f, 0.f, ui::Tone::Neutral);
            dl->AddRect(fmn - ImVec2(1, 1), fmx + ImVec2(1, 1), theme::Col(pal.accent, 0.8f), Px(19), Px(2));
            const float ifs = Px(28);
            ImGui::PushFont(ui::Bold(), ifs);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Px(14), (fh - ifs) * 0.5f));
            ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
            ImGui::SetCursorScreenPos(ImVec2(fmn.x + Px(6), fmn.y));
            ImGui::SetNextItemWidth(fw - Px(12));
            if (m_focusPin && live) { ImGui::SetKeyboardFocusHere(); m_focusPin = false; }
            const int maxLen = v.kind == bt::PromptKind::EnterPasskey ? 7 : 17;
            const bool enter = ImGui::InputTextWithHint("##pin", v.kind == bt::PromptKind::EnterPin ? "0000" : "000000", m_pinBuf,
                                                        size_t(std::min<int>(maxLen, int(sizeof(m_pinBuf)))),
                                                        ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
            ImGui::PopFont();
            ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + fh + Px(12)));
            if (v.kind == bt::PromptKind::EnterPin) {
                const float qw = Px(84), qh = Px(30);
                ImGui::SetCursorScreenPos(ImVec2(cx - qw - Px(5), p.y + fh + Px(12)));
                ui::ButtonOpts q;
                q.fontSize = 13.5f;
                q.tone = ui::Tone::Ghost;
                if (ui::Button("##q0", "0000", ImVec2(qw, qh), q)) std::snprintf(m_pinBuf, sizeof(m_pinBuf), "0000");
                ImGui::SetCursorScreenPos(ImVec2(cx + Px(5), p.y + fh + Px(12)));
                if (ui::Button("##q1", "1234", ImVec2(qw, qh), q)) std::snprintf(m_pinBuf, sizeof(m_pinBuf), "1234");
                ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + fh + Px(12) + qh + Px(14)));
            }
            ImGui::Dummy(ImVec2(W, Px(10)));
            if (enter && m_pinBuf[0]) respond(true, m_pinBuf);
        }

        // Кнопки
        const float bh = Px(46), bg = Px(12);
        const ImVec2 bp = ImGui::GetCursorScreenPos();
        const float bw2 = (W - bg) * 0.5f;
        ui::ButtonOpts no, yes;
        no.fontSize = yes.fontSize = 15.5f;
        no.glass = yes.glass = true;
        yes.tone = ui::Tone::Accent;
        yes.hasIcon = true;
        yes.icon = pug::Icon::Heart;
        no.disabled = yes.disabled = !live;
        const bool needsInput = v.kind == bt::PromptKind::EnterPin || v.kind == bt::PromptKind::EnterPasskey;
        if (v.kind == bt::PromptKind::DisplayPasskey || v.kind == bt::PromptKind::DisplayPin) {
            ImGui::SetCursorScreenPos(ImVec2(cx - Px(110), bp.y));
            if (ui::Button("##cancel", "Отменить знакомство", ImVec2(Px(220), bh), no)) respond(false, {});
        } else {
            const char* noLabel = v.kind == bt::PromptKind::ConfirmPasskey ? "Не совпадают" : "Отклонить";
            const char* yesLabel = v.kind == bt::PromptKind::ConfirmPasskey ? "Совпадают" : needsInput ? "Подружить" : "Разрешить";
            if (needsInput && !m_pinBuf[0]) yes.disabled = true;
            ImGui::SetCursorScreenPos(bp);
            if (ui::Button("##no", noLabel, ImVec2(bw2, bh), no)) respond(false, {});
            ImGui::SetCursorScreenPos(ImVec2(bp.x + bw2 + bg, bp.y));
            if (ui::Button("##yes", yesLabel, ImVec2(bw2, bh), yes)) respond(true, needsInput ? std::string(m_pinBuf) : std::string());
        }
        ImGui::SetCursorScreenPos(ImVec2(bp.x, bp.y + bh));
        ImGui::Dummy(ImVec2(W, Px(4)));
        if (live && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) respond(false, {});
        if (live && !needsInput && v.kind == bt::PromptKind::ConfirmPasskey && ImGui::IsKeyPressed(ImGuiKey_Enter, false))
            respond(true, {});

        dl->ChannelsSetCurrent(0);
        ModalGlass(dl, win, m_promptAnim);
        dl->ChannelsMerge();
        if (!m_promptOpen && m_promptAnim <= 0.f) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(3);
}

// ============================================================================
// «Забыть устройство?»
// ============================================================================
void App::DrawForgetModal()
{
    if (m_openForget) {
        ImGui::OpenPopup("##forget");
        m_openForget = false;
        ui::AnimSet(ImGui::GetID("##forgetAnim"), 0.f);
    }
    if (!ImGui::IsPopupOpen("##forget")) return;
    const auto& pal = theme::Get();
    const float anim = ui::Approach(ImGui::GetID("##forgetAnim"), 1.f, 9.f);
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f + (1.f - EaseOut(anim)) * Px(40)),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Px(32), Px(26)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, std::clamp(anim * 1.5f, 0.f, 1.f));
    if (ImGui::BeginPopupModal("##forget", nullptr, kModalFlags)) {
        ImGuiWindow* win = ImGui::GetCurrentWindow();
        ImDrawList* dl = win->DrawList;
        dl->ChannelsSplit(2);
        dl->ChannelsSetCurrent(1);
        const float W = Px(400);
        const float cx = ImGui::GetCursorScreenPos().x + W * 0.5f;
        ImVec2 o = ImGui::GetCursorScreenPos();
        pug::Look look;
        look.mood = pug::Mood::Sad;
        look.prop = pug::PropForKind(m_forgetKind);
        look.accent = KindAccent(m_forgetKind);
        look.time = m_time;
        look.blink = pug::BlinkCurve(m_time, 31u);
        look.black = pal.dark;
        pug::DrawPug(dl, ImVec2(cx, o.y + Px(46)), Px(92), look);
        ImGui::Dummy(ImVec2(W, Px(100)));
        o = ImGui::GetCursorScreenPos();
        const std::string title = "Забыть " + bt::Quoted(m_forgetName) + "?";
        float h = CenteredText(dl, ui::Bold(), Px(21), ImVec2(cx, o.y), W, theme::Col(pal.text), title.c_str());
        h += Px(6);
        h += CenteredText(dl, ui::Regular(), Px(14.5f), ImVec2(cx, o.y + h), W, theme::Col(pal.textDim),
                          "Чтобы снова подключить устройство, придётся знакомиться заново. Мопс будет скучать.");
        ImGui::Dummy(ImVec2(W, h + Px(24)));

        const float bh = Px(46), bg = Px(12), bw = (W - bg) * 0.5f;
        const ImVec2 bp = ImGui::GetCursorScreenPos();
        ui::ButtonOpts keep, forget;
        keep.glass = forget.glass = true;
        keep.fontSize = forget.fontSize = 15.5f;
        forget.tone = ui::Tone::Danger;
        forget.hasIcon = true;
        forget.icon = pug::Icon::Trash;
        bool close = false;
        ImGui::SetCursorScreenPos(bp);
        if (ui::Button("##keep", "Оставить", ImVec2(bw, bh), keep)) close = true;
        ImGui::SetCursorScreenPos(ImVec2(bp.x + bw + bg, bp.y));
        if (ui::Button("##doForget", "Забыть", ImVec2(bw, bh), forget)) {
            if (m_backend) m_backend->Remove(m_forgetId);
            if (m_selected == m_forgetId) m_selected.clear();
            close = true;
        }
        ImGui::SetCursorScreenPos(ImVec2(bp.x, bp.y + bh));
        ImGui::Dummy(ImVec2(W, Px(4)));
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) close = true;

        dl->ChannelsSetCurrent(0);
        ModalGlass(dl, win, anim);
        dl->ChannelsMerge();
        if (close) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(3);
}
