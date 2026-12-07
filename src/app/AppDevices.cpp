// Мопстуз — список устройств: карточки, пустые состояния и инспектор.
#include "App.h"
#include "AppUi.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace appui;

// ============================================================================
// Прокручиваемая область
// ============================================================================
void App::DrawContent(ImVec2 pos, ImVec2 size, float topInset)
{
    ImGui::SetNextWindowPos(pos);
    ImGui::SetNextWindowSize(size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Px(12), 0));
    ImGui::Begin("##content", nullptr, kLayerFlags | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));

    // Плавная прокрутка колёсиком.
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    const ImGuiIO& io = ImGui::GetIO();
    const float dt = std::clamp(io.DeltaTime, 0.f, 0.1f);
    const float maxScroll = ImGui::GetScrollMaxY();
    if (m_pageAnim <= 0.f) ImGui::SetScrollY(0.f);
    if (io.MouseWheel != 0.f && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
        m_scrollTarget -= io.MouseWheel * Px(110);
        m_scrollActivity = m_time;
    }
    m_scrollTarget = std::clamp(m_scrollTarget, 0.f, maxScroll);
    const float cur = ImGui::GetScrollY();
    if (std::fabs(cur - m_scrollTarget) > 0.5f) ImGui::SetScrollY(cur + (m_scrollTarget - cur) * (1.f - std::exp(-16.f * dt)));
    else if (cur != m_scrollTarget) ImGui::SetScrollY(m_scrollTarget);

    // Смена страницы — лёгкий «подъём» содержимого.
    const float e = EaseOut(m_pageAnim);
    Gap(topInset + (1.f - e) * Px(28));
    const float width = ImGui::GetContentRegionAvail().x;
    switch (m_page) {
    case Page::Settings: DrawSettingsPage(width); break;
    case Page::About:    DrawAboutPage(width); break;
    default:             DrawDevicesPage(width); break;
    }
    Gap(Px(30));

    // Тонкий индикатор прокрутки в стиле macOS.
    if (maxScroll > 1.f) {
        const float since = m_time - m_scrollActivity;
        const ImVec2 mp = io.MousePos;
        const bool nearEdge = ImGui::IsWindowHovered() && mp.x > win->Pos.x + win->Size.x - Px(24);
        const float vis = ui::Approach(ImGui::GetID("##scrollVis"), (since < 1.0f || nearEdge) ? 1.f : 0.f, since < 1.0f ? 14.f : 4.f);
        if (vis > 0.01f) {
            const auto& pal = theme::Get();
            const float trackTop = win->Pos.y + topInset, trackBot = win->Pos.y + win->Size.y - Px(16);
            const float trackH = std::max(Px(40), trackBot - trackTop);
            const float total = maxScroll + win->Size.y;
            const float thumbH = std::max(Px(36), trackH * win->Size.y / total);
            const float t = ImGui::GetScrollY() / maxScroll;
            const float ty = trackTop + (trackH - thumbH) * std::clamp(t, 0.f, 1.f);
            const float x = win->Pos.x + win->Size.x - Px(6);
            win->DrawList->AddRectFilled(ImVec2(x - Px(3), ty), ImVec2(x + Px(3), ty + thumbH),
                                         theme::Col(pal.text, 0.28f * vis), Px(3));
        }
    }
    ImGui::PopStyleVar();
    ImGui::End();
}

// ============================================================================
// Страница устройств
// ============================================================================
void App::DrawDevicesPage(float width)
{
    if (!m_adapter.present || !m_adapter.powered) DrawAdapterState(width);

    std::vector<const bt::Device*> mine, nearby;
    for (const auto& d : m_devices) {
        if (!Matches(d)) continue;
        if (d.paired) mine.push_back(&d);
        else if (m_adapter.powered) nearby.push_back(&d);
    }
    const bool searching = m_search[0] != 0;

    int connected = 0;
    for (const bt::Device* d : mine) connected += d->connected ? 1 : 0;
    char right[64];
    std::snprintf(right, sizeof(right), "подключено: %d из %d", connected, int(mine.size()));
    DrawSectionHeader("Мои устройства", int(mine.size()), width, mine.empty() ? nullptr : right, false);
    if (mine.empty()) {
        if (searching)
            DrawEmptyCard(width, Px(150), "Никого не нашлось", "Мопс обнюхал всех друзей, но такого имени не помнит.", 1, 0);
        else
            DrawEmptyCard(width, Px(150), "Пока без друзей",
                          "Включи на клавиатуре, мышке или наушниках режим сопряжения и нажми «Нюхать эфир».", 0,
                          m_adapter.powered ? 1 : 0);
    } else {
        DrawDeviceGrid(mine, width);
    }
    Gap(Px(28));

    if (!m_adapter.present || !m_adapter.powered) return;

    char rbuf[64] = "";
    if (m_adapter.discovering) {
        const int left = m_settings.scanTimeout - int(bt::NowSeconds() - m_scanStart);
        if (m_settings.scanTimeout > 0) std::snprintf(rbuf, sizeof(rbuf), "нюхаю ещё %d с", std::max(0, left));
        else std::snprintf(rbuf, sizeof(rbuf), "нюхаю без остановки");
    }
    DrawSectionHeader("Рядом", int(nearby.size()), width, rbuf[0] ? rbuf : nullptr, m_adapter.discovering);
    if (nearby.empty()) {
        if (searching)
            DrawEmptyCard(width, Px(150), "Таких рядом нет", "Попробуй другое имя — или очисти поиск.", 1, 0);
        else if (m_adapter.discovering)
            DrawEmptyCard(width, Px(150), "Принюхиваюсь…",
                          "Устройства появятся здесь, как только мопс их учует. Не забудь включить на них режим сопряжения.", 2, 0);
        else
            DrawEmptyCard(width, Px(150), "Тишина в эфире",
                          "Рядом никого не слышно. Переведи устройство в режим сопряжения и понюхай ещё раз.", 3, 1);
    } else {
        DrawDeviceGrid(nearby, width);
    }
    Gap(Px(28));
    if (m_page == Page::All || m_page == Page::Input) DrawTipsCard(width);
}

void App::DrawSectionHeader(const char* title, int count, float width, const char* right, bool spinner)
{
    const auto& pal = theme::Get();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float h = Px(32), fs = Px(20);
    ui::Text(dl, ui::Bold(), fs, ImVec2(pos.x + Px(6), pos.y + (h - fs) * 0.5f), theme::Col(pal.text), title);
    float x = pos.x + Px(6) + ui::Measure(ui::Bold(), fs, title).x + Px(10);
    if (count > 0) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%d", count);
        const float bfs = Px(13);
        const float bw = std::max(Px(26), ui::Measure(ui::Bold(), bfs, buf).x + Px(14)), bh = Px(22);
        const ImVec2 bmn(x, pos.y + (h - bh) * 0.5f);
        dl->AddRectFilled(bmn, bmn + ImVec2(bw, bh), theme::Col(pal.text, pal.dark ? 0.14f : 0.09f), bh * 0.5f);
        ui::TextCentered(dl, ui::Bold(), bfs, bmn + ImVec2(bw * 0.5f, bh * 0.5f), theme::Col(pal.textDim), buf);
        x += bw + Px(10);
    }
    if (spinner) pug::DrawSpinner(dl, ImVec2(x + Px(9), pos.y + h * 0.5f), Px(8), theme::Col(pal.accent), m_time);
    if (right) {
        const float rfs = Px(13.5f);
        const float rw = ui::Measure(ui::Regular(), rfs, right).x;
        ui::Text(dl, ui::Regular(), rfs, ImVec2(pos.x + width - rw - Px(6), pos.y + (h - rfs) * 0.5f), theme::Col(pal.textDim), right);
    }
    ImGui::Dummy(ImVec2(width, h + Px(10)));
}

void App::DrawEmptyCard(float width, float minHeight, const char* title, const char* text, int mood, int button)
{
    const auto& pal = theme::Get();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 pos = ImGui::GetCursorScreenPos();

    const char* btnLabel = nullptr;
    ui::ButtonOpts bo;
    bo.tone = ui::Tone::Accent;
    bo.hasIcon = true;
    switch (button) {
    case 1: btnLabel = "Нюхать эфир"; bo.icon = pug::Icon::Radar; break;
    case 2: btnLabel = "Разбудить мопса"; bo.icon = pug::Icon::Sun; break;
    case 3: btnLabel = "Включить демо"; bo.icon = pug::Icon::Sparkle; break;
    default: break;
    }
    const float pugSize = Px(96);
    const float textX = Px(28) + pugSize + Px(22);
    const float btnW = btnLabel ? ui::Measure(ui::Bold(), Px(15), btnLabel).x + Px(70) : 0.f;
    const bool below = btnLabel && width - textX - btnW - Px(48) < Px(240);
    const float textW = width - textX - Px(28) - (btnLabel && !below ? btnW + Px(24) : 0.f);
    const float tfs = Px(18), bfs = Px(14);
    const float bodyH = ui::Measure(ui::Regular(), bfs, text, nullptr, textW).y;
    const float blockH = tfs + Px(6) + bodyH + (below ? Px(14) + Px(40) : 0.f);
    const float height = std::max(minHeight, blockH + Px(52));

    gfx::GlassParams gp;
    gp.tint = pal.cardTint;
    gp.radius = Px(28);
    gp.bevel = Px(18);
    gp.shadow = 0.13f;
    gp.shadowRadius = Px(18);
    gp.shadowOffset = Px(6);
    gp.saturation = 1.25f;
    gfx::GetGlass().Panel(dl, pos, pos + ImVec2(width, height), gp);

    pug::Look look;
    look.time = m_time;
    look.blink = pug::BlinkCurve(m_time, 11u);
    look.black = pal.dark;
    look.accent = theme::Col(pal.accent);
    switch (mood) {
    case 1: look.mood = pug::Mood::Sad; look.prop = pug::Prop::Question; break;
    case 2: look.mood = pug::Mood::Sniff; look.lookX = std::sin(m_time * 1.3f) * 0.8f; break;
    case 3: look.mood = pug::Mood::Sleepy; break;
    case 4: look.mood = pug::Mood::Sad; look.prop = pug::Prop::Bluetooth; break;
    default: look.mood = pug::Mood::Neutral; look.prop = pug::Prop::Keyboard; look.accent = KindAccent(bt::DeviceKind::Keyboard); break;
    }
    pug::DrawPug(dl, ImVec2(pos.x + Px(28) + pugSize * 0.5f, pos.y + height * 0.5f), pugSize, look);

    const float ty = pos.y + (height - blockH) * 0.5f;
    ui::Text(dl, ui::Bold(), tfs, ImVec2(pos.x + textX, ty), theme::Col(pal.text), title);
    ui::Text(dl, ui::Regular(), bfs, ImVec2(pos.x + textX, ty + tfs + Px(6)), theme::Col(pal.textDim), text, nullptr, textW);

    if (btnLabel) {
        const ImVec2 bp = below ? ImVec2(pos.x + textX, ty + tfs + Px(6) + bodyH + Px(14))
                                : ImVec2(pos.x + width - Px(28) - btnW, pos.y + (height - Px(40)) * 0.5f);
        ImGui::SetCursorScreenPos(bp);
        ImGui::PushID(title);
        if (ui::Button("##emptyBtn", btnLabel, ImVec2(btnW, Px(40)), bo)) {
            if (button == 1) StartScan();
            else if (button == 2 && m_backend) m_backend->SetPowered(true);
            else if (button == 3) { m_settings.demoMode = true; SwitchBackend(true); }
        }
        ImGui::PopID();
    }
    ImGui::SetCursorScreenPos(pos);
    ImGui::Dummy(ImVec2(width, height));
}

void App::DrawAdapterState(float width)
{
    if (!m_adapter.present) {
        std::string text = "Мопс обыскал весь компьютер и не нашёл Bluetooth. Проверь, что адаптер вставлен, "
                           "а режим «в самолёте» выключен.";
        if (m_backend) {
            const std::string st = m_backend->StatusLine();
            if (!st.empty()) text += "\n" + st;
        }
        const bool demo = m_backend && m_backend->IsDemo();
        DrawEmptyCard(width, Px(160), "Bluetooth-адаптер не найден", text.c_str(), 4, demo ? 0 : 3);
    } else {
        DrawEmptyCard(width, Px(160), "Bluetooth выключен", "Мопс спит. Включи Bluetooth — и он сразу начнёт искать друзей.", 3,
                      m_adapter.canTogglePower ? 2 : 0);
    }
    Gap(Px(28));
}

void App::DrawTipsCard(float width)
{
    const auto& pal = theme::Get();
    GlassCard card;
    BeginGlassCard(card, width);
    const float iw = width - card.pad * 2.f;
    CardTitle("Как подружить клавиатуру или мышь", pug::Icon::Info, iw);
    static const char* const kSteps[] = {
        "Включи режим сопряжения: зажми кнопку Bluetooth или «Connect» на 3–5 секунд, пока не замигает огонёк.",
        "Нажми «Нюхать эфир» — устройство появится в разделе «Рядом».",
        "Нажми «Подружить». Клавиатура может попросить набрать на ней шесть цифр и нажать Enter.",
        "Наушники и колонки обычно входят в режим сопряжения, если долго держать кнопку питания.",
    };
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float fs = Px(14);
    for (int i = 0; i < 4; ++i) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float r = Px(12);
        char num[4];
        std::snprintf(num, sizeof(num), "%d", i + 1);
        dl->AddCircleFilled(ImVec2(p.x + r, p.y + r), r, theme::Col(pal.accent, pal.dark ? 0.85f : 0.9f));
        ui::TextCentered(dl, ui::Bold(), Px(13), ImVec2(p.x + r, p.y + r), theme::Col(pal.accentText), num);
        const float tw = iw - r * 2.f - Px(12);
        const float th = ui::Measure(ui::Regular(), fs, kSteps[i], nullptr, tw).y;
        ui::Text(dl, ui::Regular(), fs, ImVec2(p.x + r * 2.f + Px(12), p.y + (r * 2.f - fs) * 0.5f), theme::Col(pal.text, 0.9f), kSteps[i],
                 nullptr, tw);
        ImGui::Dummy(ImVec2(iw, std::max(r * 2.f, th + (r * 2.f - fs) * 0.5f) + Px(10)));
    }
    EndGlassCard(card, Px(10));
}

// ============================================================================
// Сетка карточек: позиции анимируются, поэтому карточки «переплывают»
// ============================================================================
void App::DrawDeviceGrid(const std::vector<const bt::Device*>& list, float width)
{
    ImGuiWindow* win = ImGui::GetCurrentWindow();
    const float gap = Px(14);
    const float minW = Px(300);
    const int cols = std::max(1, int((width + gap) / (minW + gap)));
    const float cardW = std::floor((width - gap * float(cols - 1)) / float(cols));
    const float cardH = Px(148);
    const ImVec2 start = ImGui::GetCursorScreenPos();
    const ImVec2 base(win->Pos.x, win->Pos.y - win->Scroll.y);  // начало содержимого без учёта прокрутки

    for (size_t i = 0; i < list.size(); ++i) {
        const bt::Device& d = *list[i];
        const int c = int(i) % cols, r = int(i) / cols;
        const ImVec2 target(start.x + float(c) * (cardW + gap) - base.x, start.y + float(r) * (cardH + gap) - base.y);
        const ImGuiID ax = ImHashStr(d.id.c_str(), 0, 0x51u), ay = ImHashStr(d.id.c_str(), 0, 0x52u),
                      aa = ImHashStr(d.id.c_str(), 0, 0x53u);
        if (m_seen.insert(d.id).second) {
            ui::AnimSet(ax, target.x);
            ui::AnimSet(ay, target.y + Px(18));
            ui::AnimSet(aa, 0.f);
        }
        const float px = ui::Approach(ax, target.x, 12.f);
        const float py = ui::Approach(ay, target.y, 12.f);
        const float appear = ui::Approach(aa, 1.f, 8.f);
        DrawDeviceCard(d, ImVec2(base.x + px, base.y + py), ImVec2(cardW, cardH), appear);
    }
    const int rows = (int(list.size()) + cols - 1) / cols;
    ImGui::SetCursorScreenPos(start);
    ImGui::Dummy(ImVec2(width, rows > 0 ? float(rows) * cardH + float(rows - 1) * gap : 0.f));
}

void App::DrawDeviceCard(const bt::Device& d, ImVec2 pos, ImVec2 size, float appear)
{
    const auto& pal = theme::Get();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGui::PushID(d.id.c_str());

    ImGui::SetCursorScreenPos(pos);
    ImGui::SetNextItemAllowOverlap();
    const bool clicked = ImGui::InvisibleButton("##card", size);
    const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenOverlappedByItem);
    const bool held = ImGui::IsItemActive();
    if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (clicked) Select(d.id);
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) PrimaryAction(d);

    const float hov = ui::Approach(ImGui::GetID("##hov"), hovered ? 1.f : 0.f, 12.f);
    const float prs = ui::Approach(ImGui::GetID("##prs"), held ? 1.f : 0.f, 20.f);
    const float sel = ui::Approach(ImGui::GetID("##sel"), m_selected == d.id ? 1.f : 0.f, 12.f);
    const float a = appear;
    const float lift = Px(3) * hov - Px(1.5f) * prs;
    const float grow = (1.f - a) * Px(10);
    const ImVec2 mn(pos.x + grow, pos.y - lift + grow), mx(pos.x + size.x - grow, pos.y + size.y - lift - grow);

    gfx::GlassParams gp;
    gp.tint = pal.cardTint;
    if (d.connected) {
        const float k = pal.dark ? 0.10f : 0.07f;
        gp.tint = ImVec4(gp.tint.x + (pal.good.x - gp.tint.x) * k, gp.tint.y + (pal.good.y - gp.tint.y) * k,
                         gp.tint.z + (pal.good.z - gp.tint.z) * k, gp.tint.w);
    }
    gp.radius = Px(26);
    gp.bevel = Px(18);
    gp.shadow = (0.13f + 0.10f * hov) * a;
    gp.shadowRadius = Px(16.f + 8.f * hov);
    gp.shadowOffset = Px(5.f + 5.f * hov);
    gp.brighten = 0.035f * hov + 0.03f * sel;
    gp.alpha = a;
    gp.saturation = 1.25f;
    gfx::GetGlass().Panel(dl, mn, mx, gp);
    if (sel > 0.01f)
        dl->AddRect(mn - ImVec2(1.5f, 1.5f), mx + ImVec2(1.5f, 1.5f), theme::Col(pal.accent, sel * a), gp.radius + 1.5f, Px(2.2f));

    if (a < 0.2f) {
        ImGui::PopID();
        return;
    }
    auto C = [&](const ImVec4& c, float m = 1.f) { return theme::Col(c, m * a); };

    // Аватар
    const float av = Px(76);
    const ImVec2 ac(mn.x + Px(16) + av * 0.5f, mn.y + Px(16) + av * 0.5f);
    dl->AddCircleFilled(ac, av * 0.5f, theme::Col(ImVec4(1, 1, 1, pal.dark ? 0.06f : 0.34f), a));
    dl->AddCircle(ac, av * 0.5f, IM_COL32(255, 255, 255, int((pal.dark ? 26 : 120) * a)), 0, 1.f);
    pug::Look look = LookFor(d);
    look.alpha = a;
    const ImVec2 mp = ImGui::GetIO().MousePos;
    if (hovered && ImGui::IsMousePosValid(&mp)) {
        look.lookX = std::clamp((mp.x - ac.x) / Px(160), -1.f, 1.f);
        look.lookY = std::clamp((mp.y - ac.y) / Px(160), -1.f, 1.f);
    }
    pug::DrawPug(dl, ImVec2(ac.x, ac.y + Px(2)), av * 0.94f, look);

    // Сигнал — в правом верхнем углу
    float nameRight = mx.x - Px(16);
    if (d.hasRssi) {
        const float sh = Px(13);
        const float sw = sh * 3.9f;
        pug::DrawSignalPaws(dl, ImVec2(mx.x - Px(16) - sw, mn.y + Px(20)), sh, bt::SignalLevel(d), C(pal.accent),
                            C(pal.textFaint, 0.35f));
        nameRight -= sw + Px(8);
    }

    // Имя, тип, статус
    const float tx = ac.x + av * 0.5f + Px(14);
    const std::string name = ui::Ellipsize(ui::Bold(), Px(16.5f), DisplayName(d), nameRight - tx);
    ui::Text(dl, ui::Bold(), Px(16.5f), ImVec2(tx, mn.y + Px(18)), C(pal.text), name.c_str());
    std::string kind = bt::KindName(d.kind);
    if (d.lowEnergy) kind += " · LE";
    if (!d.trusted && d.paired) kind += " · не доверено";
    ui::Text(dl, ui::Regular(), Px(13), ImVec2(tx, mn.y + Px(41)), C(pal.textDim),
             ui::Ellipsize(ui::Regular(), Px(13), kind, mx.x - tx - Px(16)).c_str());
    if (a > 0.6f) {
        const std::string st = StatusText(d);
        ui::StatusChip(dl, ImVec2(tx, mn.y + Px(64)), Px(24), st.c_str(), StatusColor(d), d.connected, d.busy != bt::Busy::None);
    }

    // Нижняя строка: батарейка-косточка и кнопка действия
    const float btnH = Px(34);
    const float by = mx.y - Px(16) - btnH;
    const float rowCy = by + btnH * 0.5f;
    if (d.battery >= 0) {
        const float x = mn.x + Px(20);
        const ImVec4 bc = d.battery <= 15 ? pal.bad : d.battery <= 35 ? pal.warn : pal.good;
        pug::DrawBatteryBone(dl, ImVec2(x, rowCy - Px(7)), ImVec2(x + Px(40), rowCy + Px(7)), float(d.battery) / 100.f, C(bc),
                             C(pal.textFaint, 0.3f));
        char b[16];
        std::snprintf(b, sizeof(b), "%d%%", d.battery);
        ui::Text(dl, ui::Bold(), Px(13), ImVec2(x + Px(47), rowCy - Px(13) * 0.5f), C(pal.textDim), b);
    }

    std::string label;
    ui::ButtonOpts bo;
    bo.fontSize = 14.f;
    bo.hasIcon = true;
    if (d.busy == bt::Busy::Pairing) { label = "Отмена"; bo.tone = ui::Tone::Neutral; bo.icon = pug::Icon::Close; }
    else if (d.busy != bt::Busy::None) { label = bt::BusyText(d.busy); bo.busy = true; bo.tone = ui::Tone::Neutral; }
    else if (!d.paired) { label = "Подружить"; bo.tone = ui::Tone::Accent; bo.icon = pug::Icon::Heart; }
    else if (d.connected) {
        if (d.canConnect) { label = "Отключить"; bo.tone = ui::Tone::Neutral; bo.icon = pug::Icon::Unplug; }
    }
    else if (d.canConnect) { label = "Подключить"; bo.tone = ui::Tone::Accent; bo.icon = pug::Icon::Plug; }
    if (!m_adapter.powered && d.busy == bt::Busy::None) bo.disabled = true;  // мопс спит — сначала разбудить
    if (!label.empty() && a > 0.6f) {
        const float bw = std::max(Px(118), ui::Measure(ui::Bold(), Px(14), label.c_str()).x + Px(56));
        ImGui::SetCursorScreenPos(ImVec2(mx.x - Px(16) - bw, by));
        if (ui::Button("##act", label.c_str(), ImVec2(bw, btnH), bo)) PrimaryAction(d);
    }
    ImGui::PopID();
}

// ============================================================================
// Инспектор — стеклянная панель справа
// ============================================================================
void App::DrawInspector(ImVec2 pos, ImVec2 size, float anim)
{
    const auto& pal = theme::Get();
    const float off = (1.f - anim) * (size.x + Px(48));
    const ImVec2 p(pos.x + off, pos.y);
    ImGui::SetNextWindowPos(p);
    ImGui::SetNextWindowSize(size);
    ImGuiWindowFlags fl = kLayerFlags | ImGuiWindowFlags_NoScrollbar;
    if (anim < 0.05f) fl |= ImGuiWindowFlags_NoInputs;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::Begin("##inspector", nullptr, fl);
    // Окно создаётся всегда (ради постоянного порядка слоёв), но рисуем только когда оно видно.
    if (anim < 0.003f || m_inspectorId.empty()) {
        ImGui::End();
        ImGui::PopStyleVar(2);
        return;
    }
    if (const bt::Device* live = FindDevice(m_inspectorId)) m_inspectorDev = *live;
    const bt::Device& d = m_inspectorDev;
    const bool alive = FindDevice(m_inspectorId) != nullptr;
    ImDrawList* dl = ImGui::GetWindowDrawList();

    gfx::GlassParams gp;
    gp.tint = pal.strongTint;
    gp.radius = Px(30);
    gp.bevel = Px(22);
    gp.shadow = 0.24f;
    gp.shadowRadius = Px(26);
    gp.shadowOffset = Px(10);
    gp.unclipped = true;
    gp.alpha = std::clamp(anim * 1.6f, 0.f, 1.f);
    gfx::GetGlass().Panel(dl, p, p + size, gp);

    const float pad = Px(22);
    const float w = size.x - pad * 2.f;
    const float x0 = p.x + pad;
    const float sy = ImGui::GetScrollY();
    float y = p.y + Px(22) - sy;

    ImGui::SetCursorScreenPos(ImVec2(p.x + size.x - Px(14) - Px(34), p.y + Px(14) - sy));
    if (ui::IconButton("##close", pug::Icon::Close, Px(34), ui::Tone::Ghost, "Закрыть (Esc)")) m_selected.clear();

    // Большой мопс
    const float av = std::min(Px(150), w * 0.62f);
    const ImVec2 ac(p.x + size.x * 0.5f, y + Px(8) + av * 0.5f);
    dl->AddCircleFilled(ac, av * 0.58f, theme::Col(ImVec4(1, 1, 1, pal.dark ? 0.05f : 0.30f)));
    dl->AddCircle(ac, av * 0.58f, IM_COL32(255, 255, 255, pal.dark ? 28 : 130), 0, 1.2f);
    pug::Look look = LookFor(d);
    const ImVec2 mp = ImGui::GetIO().MousePos;
    if (ImGui::IsMousePosValid(&mp)) {
        look.lookX = std::clamp((mp.x - ac.x) / Px(260), -1.f, 1.f);
        look.lookY = std::clamp((mp.y - ac.y) / Px(260), -1.f, 1.f);
    }
    pug::DrawPug(dl, ac, av, look);
    y += Px(8) + av + Px(20);

    // Имя, тип, статус
    const float nfs = Px(21);
    const float nameH = CenteredText(dl, ui::Bold(), nfs, ImVec2(p.x + size.x * 0.5f, y), w, theme::Col(pal.text), DisplayName(d).c_str());
    y += nameH + Px(4);
    std::string kind = bt::KindName(d.kind);
    if (d.lowEnergy) kind += " · Bluetooth LE";
    CenteredText(dl, ui::Regular(), Px(14), ImVec2(p.x + size.x * 0.5f, y), w, theme::Col(pal.textDim), kind.c_str());
    y += Px(26);
    {
        const std::string st = alive ? StatusText(d) : std::string("Пропало из эфира");
        const float ch = Px(26);
        const float cw = ChipWidth(st.c_str(), ch);
        ui::StatusChip(dl, ImVec2(p.x + (size.x - cw) * 0.5f, y), ch, st.c_str(), alive ? StatusColor(d) : pal.textFaint,
                       d.connected, d.busy != bt::Busy::None);
        y += ch + Px(20);
    }

    // Главное действие
    {
        std::string label;
        ui::ButtonOpts bo;
        bo.glass = true;
        bo.hasIcon = true;
        bo.fontSize = 15.5f;
        if (!alive) { label = "Устройство пропало"; bo.disabled = true; bo.icon = pug::Icon::Unknown; }
        else if (d.busy == bt::Busy::Pairing) { label = "Отменить знакомство"; bo.icon = pug::Icon::Close; }
        else if (d.busy != bt::Busy::None) { label = bt::BusyText(d.busy); bo.busy = true; }
        else if (!d.paired) { label = "Подружить"; bo.tone = ui::Tone::Accent; bo.icon = pug::Icon::Heart; }
        else if (d.connected && d.canConnect) { label = "Отключить"; bo.icon = pug::Icon::Unplug; }
        else if (d.connected) { label = "На связи"; bo.disabled = true; bo.icon = pug::Icon::Plug; }
        else if (d.canConnect) { label = "Подключить"; bo.tone = ui::Tone::Accent; bo.icon = pug::Icon::Plug; }
        else { label = "Подключается само"; bo.disabled = true; bo.icon = pug::Icon::Plug; }
        if (!m_adapter.powered && d.busy == bt::Busy::None) bo.disabled = true;
        ImGui::SetCursorScreenPos(ImVec2(x0, y));
        if (ui::Button("##primary", label.c_str(), ImVec2(w, Px(46)), bo) && alive) PrimaryAction(d);
        y += Px(46) + Px(20);
    }

    // Сведения
    {
        const float ip = Px(16);
        const int rows = 5;
        const float rowH = Px(34) + 1.f;
        const float boxH = ip * 2.f + rowH * float(rows) - 1.f;
        dl->AddRectFilled(ImVec2(x0, y), ImVec2(x0 + w, y + boxH), theme::Col(pal.control, 0.85f), Px(20));
        dl->AddRect(ImVec2(x0, y), ImVec2(x0 + w, y + boxH), theme::Col(pal.controlBorder, 0.6f), Px(20), 1.f);
        ImGui::SetCursorScreenPos(ImVec2(x0 + ip, y + ip));
        ImGui::BeginGroup();
        const float iw = w - ip * 2.f;
        RowValue("Адрес", d.address.empty() ? std::string("неизвестен") : d.address, iw);
        RowValue("Связь", d.lowEnergy ? "Bluetooth LE" : "Классический", iw);
        char buf[64];
        if (d.hasRssi) std::snprintf(buf, sizeof(buf), "%d дБм · %s", d.rssi, bt::SignalLevel(d) >= 3 ? "громко" : bt::SignalLevel(d) >= 2 ? "нормально" : "еле слышно");
        else std::snprintf(buf, sizeof(buf), "%s", d.connected ? "на связи" : "не слышно");
        RowValue("Сигнал", buf, iw);
        if (d.battery >= 0) std::snprintf(buf, sizeof(buf), "%d%%", d.battery);
        else std::snprintf(buf, sizeof(buf), "не сообщает");
        RowValue("Батарея", buf, iw);
        RowValue("Сопряжено", d.paired ? "да, дружим" : "ещё нет", iw, true);
        ImGui::EndGroup();
        y += boxH + Px(16);
    }

    // Доверие
    if (d.paired && d.canTrust) {
        ImGui::SetCursorScreenPos(ImVec2(x0 + Px(4), y));
        ImGui::BeginGroup();
        bool trusted = d.trusted;
        if (RowToggle("##trust", "Доверять", "Подключаться самому, без лишних вопросов", &trusted, w - Px(8), !alive) && m_backend)
            m_backend->SetTrusted(d.id, trusted);
        ImGui::EndGroup();
        y = ImGui::GetItemRectMax().y + Px(4);
    }

    // Забыть
    if (d.paired) {
        ImGui::SetCursorScreenPos(ImVec2(x0, y));
        ui::ButtonOpts bo;
        bo.tone = ui::Tone::Danger;
        bo.hasIcon = true;
        bo.icon = pug::Icon::Trash;
        bo.disabled = !alive || d.busy != bt::Busy::None;
        if (ui::Button("##forget", "Забыть устройство", ImVec2(w, Px(42)), bo)) {
            m_forgetId = d.id;
            m_forgetName = DisplayName(d);
            m_forgetKind = d.kind;
            m_openForget = true;
        }
        y += Px(42) + Px(18);
    }

    // Подсказка по типу устройства
    const char* tip = nullptr;
    switch (d.kind) {
    case bt::DeviceKind::Keyboard: tip = "Если клавиатура не подключается сама — нажми на ней любую клавишу, чтобы разбудить."; break;
    case bt::DeviceKind::Mouse: tip = "Мышки засыпают, чтобы беречь батарейку. Пошевели её — и она вернётся."; break;
    case bt::DeviceKind::Headphones: tip = "Наушники держат связь с одним устройством. Если они «заняты» телефоном — отключи их там."; break;
    case bt::DeviceKind::Gamepad: tip = "Для сопряжения геймпада обычно зажимают кнопку Share/Select вместе с логотипом."; break;
    case bt::DeviceKind::Speaker: tip = "Колонка запомнит компьютер и в следующий раз подключится сама."; break;
    default: tip = "Если устройство капризничает — забудь его и подружи заново. Мопс не обидится."; break;
    }
    {
        const float tw = w - Px(34);
        const float th = ui::Measure(ui::Regular(), Px(13), tip, nullptr, tw).y;
        const ImVec2 tmn(x0, y), tmx(x0 + w, y + th + Px(24));
        dl->AddRectFilled(tmn, tmx, theme::Col(pal.accent, pal.dark ? 0.12f : 0.10f), Px(16));
        pug::DrawPaw(dl, ImVec2(x0 + Px(16), y + Px(19)), Px(14), theme::Col(pal.accent), -0.3f);
        ui::Text(dl, ui::Regular(), Px(13), ImVec2(x0 + Px(30), y + Px(12)), theme::Col(pal.text, 0.85f), tip, nullptr, tw);
        y = tmx.y + Px(20);
    }

    ImGui::SetCursorScreenPos(ImVec2(x0, y));
    ImGui::Dummy(ImVec2(w, 1.f));
    ImGui::End();
    ImGui::PopStyleVar(2);
}
