// Мопстуз — главный экран: логика, раскладка, боковая панель и тулбар.
#include "App.h"
#include "AppUi.h"
#include "pugtooth_version.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace appui;

// ============================================================================
// Помощники (appui)
// ============================================================================
namespace appui {

ImVec4 StatusColor(const bt::Device& d)
{
    const auto& p = theme::Get();
    if (d.busy != bt::Busy::None) return p.warn;
    if (d.connected) return p.good;
    if (d.paired) return p.textFaint;
    return p.accent;
}

std::string StatusText(const bt::Device& d)
{
    if (d.busy != bt::Busy::None) return bt::BusyText(d.busy);
    if (d.connected) return "Подключено";
    if (d.paired) return "Не подключено";
    return "Рядом";
}

ImU32 KindAccent(bt::DeviceKind k)
{
    using K = bt::DeviceKind;
    switch (k) {
    case K::Keyboard:   return IM_COL32(98, 132, 255, 255);
    case K::Mouse:      return IM_COL32(46, 190, 152, 255);
    case K::Gamepad:    return IM_COL32(150, 104, 255, 255);
    case K::Headphones: return IM_COL32(244, 98, 152, 255);
    case K::Speaker:    return IM_COL32(255, 146, 54, 255);
    case K::Phone:      return IM_COL32(64, 170, 255, 255);
    case K::Computer:   return IM_COL32(118, 128, 150, 255);
    case K::Watch:      return IM_COL32(255, 176, 32, 255);
    case K::Tablet:     return IM_COL32(40, 190, 178, 255);
    case K::Tv:         return IM_COL32(92, 106, 255, 255);
    case K::Printer:    return IM_COL32(140, 152, 172, 255);
    default:            return IM_COL32(205, 160, 120, 255);
    }
}

unsigned Hash(const std::string& s)
{
    unsigned h = 2166136261u;
    for (unsigned char c : s) { h ^= c; h *= 16777619u; }
    return h;
}

std::string Fold(const std::string& s)
{
    std::string out;
    out.reserve(s.size());
    const char* p = s.c_str();
    const char* end = p + s.size();
    while (p < end) {
        unsigned int c = 0;
        const int n = ImTextCharFromUtf8(&c, p, end);
        if (n <= 0) break;
        p += n;
        if (c >= 'A' && c <= 'Z') c += 32;
        else if (c >= 0x410 && c <= 0x42F) c += 0x20;
        else if (c == 0x401 || c == 0x451) c = 0x435;  // Ё/ё → е
        char buf[5] = {};
        const int m = ImTextCharToUtf8(buf, c);
        out.append(buf, size_t(m));
    }
    return out;
}

const char* Plural(int n, const char* one, const char* few, const char* many)
{
    n = std::abs(n) % 100;
    const int n1 = n % 10;
    if (n > 10 && n < 20) return many;
    if (n1 > 1 && n1 < 5) return few;
    if (n1 == 1) return one;
    return many;
}

float EaseOut(float t)
{
    t = std::clamp(t, 0.f, 1.f);
    const float u = 1.f - t;
    return 1.f - u * u * u;
}

float EaseOutBack(float t)
{
    t = std::clamp(t, 0.f, 1.f);
    const float c1 = 1.70158f, c3 = c1 + 1.f;
    const float u = t - 1.f;
    return 1.f + c3 * u * u * u + c1 * u * u;
}

float ChipWidth(const char* text, float height)
{
    const float fs = height * 0.52f;
    const ImVec2 ts = ui::Measure(ui::Bold(), fs, text);
    const float dotR = height * 0.17f;
    const float padL = height * 0.38f;
    return padL + dotR * 2.f + height * 0.28f + ts.x + height * 0.42f;
}

void BeginGlassCard(GlassCard& c, float width, float pad)
{
    c.dl = ImGui::GetWindowDrawList();
    c.start = ImGui::GetCursorScreenPos();
    c.width = width;
    c.pad = pad > 0.f ? pad : Px(22);
    c.radius = Px(28);
    c.dl->ChannelsSplit(2);
    c.dl->ChannelsSetCurrent(1);
    ImGui::SetCursorScreenPos(ImVec2(c.start.x + c.pad, c.start.y + c.pad));
    ImGui::BeginGroup();
}

void EndGlassCard(GlassCard& c, float gapAfter)
{
    ImGui::EndGroup();
    const float bottom = ImGui::GetItemRectMax().y + c.pad;
    c.dl->ChannelsSetCurrent(0);
    const auto& pal = theme::Get();
    gfx::GlassParams gp;
    gp.tint = pal.cardTint;
    gp.radius = c.radius;
    gp.bevel = Px(18);
    gp.shadow = 0.14f;
    gp.shadowRadius = Px(18);
    gp.shadowOffset = Px(6);
    gp.saturation = 1.25f;
    gfx::GetGlass().Panel(c.dl, c.start, ImVec2(c.start.x + c.width, bottom), gp);
    c.dl->ChannelsMerge();
    ImGui::SetCursorScreenPos(ImVec2(c.start.x, bottom));
    ImGui::Dummy(ImVec2(c.width, gapAfter));
}

void CardTitle(const char* title, pug::Icon icon, float width)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const auto& p = theme::Get();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float h = Px(32);
    const ImVec2 c(pos.x + h * 0.5f, pos.y + h * 0.5f);
    dl->AddCircleFilled(c, h * 0.5f, theme::Col(p.accent, p.dark ? 0.24f : 0.17f));
    pug::DrawIcon(dl, icon, c, Px(18), theme::Col(p.accent));
    const float fs = Px(18.5f);
    ui::Text(dl, ui::Bold(), fs, ImVec2(pos.x + h + Px(12), pos.y + (h - fs) * 0.5f), theme::Col(p.text), title);
    ImGui::Dummy(ImVec2(width, h + Px(14)));
}

bool RowToggle(const char* id, const char* label, const char* desc, bool* v, float width, bool disabled)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const auto& p = theme::Get();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float ctrlW = Px(54), ctrlH = Px(32);
    const float textW = std::max(Px(80), width - ctrlW - Px(24));
    const float ls = Px(15), ds = Px(13);
    const ImVec2 dsz = desc ? ui::Measure(ui::Regular(), ds, desc, nullptr, textW) : ImVec2(0, 0);
    const float textH = ls + (desc ? Px(4) + dsz.y : 0.f);
    const float h = std::max(ctrlH, textH);
    const float ty = pos.y + (h - textH) * 0.5f;
    const float alpha = disabled ? 0.5f : 1.f;
    ui::Text(dl, ui::Bold(), ls, ImVec2(pos.x, ty), theme::Col(p.text, alpha), label);
    if (desc)
        ui::Text(dl, ui::Regular(), ds, ImVec2(pos.x, ty + ls + Px(4)), theme::Col(p.textDim, alpha), desc, nullptr, textW);
    ImGui::SetCursorScreenPos(ImVec2(pos.x + width - ctrlW, pos.y + (h - ctrlH) * 0.5f));
    const bool changed = ui::Toggle(id, v, disabled);
    ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + h));
    ImGui::Dummy(ImVec2(width, Px(16)));
    return changed;
}

bool RowSegmented(const char* id, const char* label, const char* desc, int* cur, const char* const* labels, int count,
                  float width, float segWidth)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const auto& p = theme::Get();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float ls = Px(15), ds = Px(13), ctrlH = Px(38);
    const bool stacked = width - segWidth < Px(190);
    const float textW = stacked ? width : width - segWidth - Px(24);
    const ImVec2 dsz = desc ? ui::Measure(ui::Regular(), ds, desc, nullptr, textW) : ImVec2(0, 0);
    const float textH = ls + (desc ? Px(4) + dsz.y : 0.f);
    bool changed = false;
    if (stacked) {
        ui::Text(dl, ui::Bold(), ls, pos, theme::Col(p.text), label);
        if (desc) ui::Text(dl, ui::Regular(), ds, ImVec2(pos.x, pos.y + ls + Px(4)), theme::Col(p.textDim), desc, nullptr, textW);
        ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + textH + Px(10)));
        changed = ui::Segmented(id, cur, labels, count, width);
        ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + textH + Px(10) + ctrlH));
    } else {
        const float h = std::max(ctrlH, textH);
        const float ty = pos.y + (h - textH) * 0.5f;
        ui::Text(dl, ui::Bold(), ls, ImVec2(pos.x, ty), theme::Col(p.text), label);
        if (desc) ui::Text(dl, ui::Regular(), ds, ImVec2(pos.x, ty + ls + Px(4)), theme::Col(p.textDim), desc, nullptr, textW);
        ImGui::SetCursorScreenPos(ImVec2(pos.x + width - segWidth, pos.y + (h - ctrlH) * 0.5f));
        changed = ui::Segmented(id, cur, labels, count, segWidth);
        ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + h));
    }
    ImGui::Dummy(ImVec2(width, Px(16)));
    return changed;
}

bool RowSlider(const char* id, const char* label, float* v, float vmin, float vmax, const char* fmt, float width)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const auto& p = theme::Get();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float h = Px(30), ls = Px(15);
    const float sw = std::min(Px(330), width * 0.58f);
    ui::Text(dl, ui::Bold(), ls, ImVec2(pos.x, pos.y + (h - ls) * 0.5f), theme::Col(p.text), label);
    ImGui::SetCursorScreenPos(ImVec2(pos.x + width - sw, pos.y));
    const bool changed = ui::Slider(id, v, vmin, vmax, sw, fmt);
    ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + h));
    ImGui::Dummy(ImVec2(width, Px(12)));
    return changed;
}

void RowValue(const char* label, const std::string& value, float width, bool last)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const auto& p = theme::Get();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float h = Px(34), fs = Px(14);
    ui::Text(dl, ui::Regular(), fs, ImVec2(pos.x, pos.y + (h - fs) * 0.5f), theme::Col(p.textDim), label);
    const float labelW = ui::Measure(ui::Regular(), fs, label).x;
    const std::string v = ui::Ellipsize(ui::Bold(), fs, value, std::max(Px(40), width - labelW - Px(16)));
    const float vw = ui::Measure(ui::Bold(), fs, v.c_str()).x;
    ui::Text(dl, ui::Bold(), fs, ImVec2(pos.x + width - vw, pos.y + (h - fs) * 0.5f), theme::Col(p.text), v.c_str());
    if (!last) dl->AddLine(ImVec2(pos.x, pos.y + h), ImVec2(pos.x + width, pos.y + h), theme::Col(p.textFaint, 0.22f), 1.f);
    ImGui::Dummy(ImVec2(width, h + 1.f));
}

void Paragraph(const char* text, float width, ImVec4 col, float size, ImFont* font)
{
    ImFont* f = font ? font : ui::Regular();
    const float fs = Px(size);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 sz = ui::Measure(f, fs, text, nullptr, width);
    ui::Text(ImGui::GetWindowDrawList(), f, fs, pos, theme::Col(col), text, nullptr, width);
    ImGui::Dummy(ImVec2(width, sz.y));
}

void Gap(float h) { ImGui::Dummy(ImVec2(1.f, h)); }

float CenteredText(ImDrawList* dl, ImFont* f, float size, ImVec2 tc, float wrap, ImU32 col, const char* text, bool draw)
{
    const char* s = text;
    const char* end = text + std::strlen(text);
    const float lineH = size * 1.08f;
    float y = tc.y;
    while (s < end) {
        const char* nl = static_cast<const char*>(std::memchr(s, '\n', size_t(end - s)));
        const char* segEnd = nl ? nl : end;
        if (s == segEnd) { y += lineH; s = segEnd + 1; continue; }
        const char* lineEnd = f->CalcWordWrapPosition(size, s, segEnd, wrap);
        if (lineEnd <= s) {
            unsigned int c = 0;
            lineEnd = s + std::max(1, ImTextCharFromUtf8(&c, s, segEnd));
        }
        const char* e = lineEnd;
        while (e > s && e[-1] == ' ') --e;
        if (draw) {
            const float w = ui::Measure(f, size, s, e).x;
            dl->AddText(f, size, ImVec2(std::floor(tc.x - w * 0.5f), std::floor(y)), col, s, e);
        }
        y += lineH;
        s = lineEnd;
        while (s < segEnd && *s == ' ') ++s;
        if (s >= segEnd && nl) s = nl + 1;
    }
    return y - tc.y;
}

void Keycap(ImDrawList* dl, ImVec2 mn, ImVec2 mx, const char* label, float pressed, float highlight)
{
    const auto& p = theme::Get();
    const float r = Px(11);
    const float depth = Px(5);
    const float sink = depth * pressed;
    const ImVec4 side = p.dark ? ImVec4(0.03f, 0.02f, 0.03f, 0.85f) : ImVec4(0.52f, 0.36f, 0.28f, 0.45f);
    dl->AddRectFilled(ImVec2(mn.x, mn.y + depth), ImVec2(mx.x, mx.y + depth), theme::Col(side), r);
    const ImVec2 tmn(mn.x, mn.y + sink), tmx(mx.x, mx.y + sink);
    ImVec4 top = p.dark ? ImVec4(0.25f, 0.22f, 0.25f, 0.96f) : ImVec4(1.f, 1.f, 1.f, 0.94f);
    const ImVec4& acc = p.accent;
    top = ImVec4(top.x + (acc.x - top.x) * highlight, top.y + (acc.y - top.y) * highlight,
                 top.z + (acc.z - top.z) * highlight, top.w + (1.f - top.w) * highlight);
    dl->AddRectFilled(tmn, tmx, theme::Col(top), r);
    dl->AddRectFilled(ImVec2(tmn.x + 2, tmn.y + 2), ImVec2(tmx.x - 2, tmn.y + (tmx.y - tmn.y) * 0.45f),
                      IM_COL32(255, 255, 255, p.dark ? 14 : 70), r - 2, ImDrawFlags_RoundTop);
    dl->AddRect(tmn, tmx, IM_COL32(255, 255, 255, p.dark ? 36 : 170), r, 1.f);
    const ImU32 tc = highlight > 0.5f ? theme::Col(p.accentText) : theme::Col(p.text);
    const float fs = std::min((mx.y - mn.y) * 0.52f, (mx.x - mn.x) * 0.62f);
    ui::TextCentered(dl, ui::Bold(), fs, ImVec2((tmn.x + tmx.x) * 0.5f, (tmn.y + tmx.y) * 0.5f), tc, label);
}

} // namespace appui

// ============================================================================
// Навигация
// ============================================================================
namespace {

struct NavDef {
    const char* label;
    pug::Icon icon;
};

const NavDef kNav[] = {
    {"Все устройства",    pug::Icon::Paw},
    {"Клавиатуры и мыши", pug::Icon::Keyboard},
    {"Звук",              pug::Icon::Headphones},
    {"Геймпады",          pug::Icon::Gamepad},
    {"Остальное",         pug::Icon::Bone},
    {"Настройки",         pug::Icon::Gear},
    {"О Мопстузе",        pug::Icon::Heart},
};
constexpr int kNavCount = int(sizeof(kNav) / sizeof(kNav[0]));

bool LessDevice(const bt::Device& a, const bt::Device& b)
{
    if (a.paired != b.paired) return a.paired;
    if (a.paired) {
        if (a.connected != b.connected) return a.connected;
    } else {
        const bool an = !a.name.empty(), bn = !b.name.empty();
        if (an != bn) return an;
    }
    if (a.name != b.name) return a.name < b.name;
    return a.address < b.address;
}

} // namespace

// ============================================================================
// Жизненный цикл
// ============================================================================
App::App(GLFWwindow* window, const Options& opt)
    : m_window(window), m_opt(opt)
{
    m_persist = opt.scenario.empty();
    if (m_persist) m_settings.Load();
    if (opt.darkOverride >= 0) m_settings.darkTheme = opt.darkOverride != 0;
    m_savedSettings = m_settings.Serialize();
    ApplyLook();
    SwitchBackend(opt.forceDemo || m_settings.demoMode || !bt::HasNativeBackend());
    if (!m_persist) SetupScenario();
}

App::~App()
{
    SaveSettingsIfChanged();
    m_backend.reset();
}

void App::SwitchBackend(bool demo)
{
    m_backend.reset();
    m_devices.clear();
    m_prompt.reset();
    m_promptOpen = false;
    m_adapter = bt::Adapter{};
    m_selected.clear();
    m_seen.clear();
    m_didAutoScan = false;
    m_wasDiscovering = false;
    m_backendNote.clear();

    if (!demo) {
        std::string why;
        m_backend = bt::CreateNativeBackend(why);
        if (!m_backend) {
            m_backendNote = why;
            PushToast(bt::EventKind::Warning, "Настоящий Bluetooth недоступен, включён демо-режим. " + why);
        }
    }
    if (!m_backend) m_backend = bt::CreateDemoBackend();
    m_backend->SetAutoTrust(m_settings.autoTrust);
    m_backend->SetAutoConnect(m_settings.autoConnect);
}

void App::ApplyLook()
{
    theme::SetDark(m_settings.darkTheme);
    gfx::Glass& g = gfx::GetGlass();
    g.blurStrength = m_settings.blur;
    g.refraction = m_settings.refraction;
    g.specular = m_settings.specular;
    g.tintScale = m_settings.tint;
    g.enabled = !m_settings.simpleGlass;
    g.SetTheme(theme::Get().wallpaper);
    m_styleDirty = true;
}

void App::SaveSettingsIfChanged()
{
    if (!m_persist) return;
    const std::string now = m_settings.Serialize();
    if (now == m_savedSettings) return;
    if (m_settings.Save()) m_savedSettings = now;
}

void App::PushToast(bt::EventKind kind, const std::string& text, bt::DeviceKind dk)
{
    for (Toast& t : m_toasts)
        if (!t.dismissed && t.text == text && m_time - t.born < 2.0) { t.born = m_time; return; }
    Toast t;
    t.id = ++m_toastCounter;
    t.text = text;
    t.kind = kind;
    t.deviceKind = dk;
    t.born = m_time;
    t.life = kind == bt::EventKind::Error ? 7.0 : kind == bt::EventKind::Warning ? 6.5 : 4.5;
    m_toasts.push_back(t);
    int alive = 0;
    for (auto it = m_toasts.rbegin(); it != m_toasts.rend(); ++it)
        if (!it->dismissed && ++alive > 4) { it->dismissed = true; it->dismissAt = m_time; }
    if (kind == bt::EventKind::Success) m_happyUntil = m_time + 3.5;
}

// ============================================================================
// Данные
// ============================================================================
const bt::Device* App::FindDevice(const std::string& id) const
{
    if (id.empty()) return nullptr;
    for (const auto& d : m_devices)
        if (d.id == id) return &d;
    return nullptr;
}

const bt::Device* App::FindByName(const std::string& name) const
{
    for (const auto& d : m_devices)
        if (d.name == name) return &d;
    return nullptr;
}

bool App::InCategory(const bt::Device& d, Page p) const
{
    using K = bt::DeviceKind;
    const bool input = d.kind == K::Keyboard || d.kind == K::Mouse || d.kind == K::Tablet;
    const bool audio = d.kind == K::Headphones || d.kind == K::Speaker;
    const bool gaming = d.kind == K::Gamepad;
    switch (p) {
    case Page::All:    return true;
    case Page::Input:  return input;
    case Page::Audio:  return audio;
    case Page::Gaming: return gaming;
    case Page::Other:  return !input && !audio && !gaming;
    default:           return false;
    }
}

bool App::Matches(const bt::Device& d) const
{
    if (!InCategory(d, m_page)) return false;
    if (!d.paired && d.name.empty() && !m_settings.showUnnamed) return false;
    if (m_search[0]) {
        const std::string q = Fold(m_search);
        const std::string hay = Fold(DisplayName(d) + " " + d.address + " " + bt::KindName(d.kind));
        if (hay.find(q) == std::string::npos) return false;
    }
    return true;
}

int App::CountFor(Page p) const
{
    int n = 0;
    for (const auto& d : m_devices)
        if (InCategory(d, p) && (d.paired || !d.name.empty() || m_settings.showUnnamed)) ++n;
    return n;
}

std::string App::DisplayName(const bt::Device& d) const
{
    if (!d.name.empty()) return d.name;
    if (!d.address.empty()) return "Без имени " + d.address;
    return "Безымянный зверь";
}

pug::Look App::LookFor(const bt::Device& d) const
{
    pug::Look l;
    const unsigned h = Hash(d.address.empty() ? d.id : d.address);
    l.prop = pug::PropForKind(d.kind);
    l.black = (h % 4u) == 1u;
    l.time = m_time + float(h % 997u) * 0.37f;
    l.blink = pug::BlinkCurve(m_time, h);
    l.accent = KindAccent(d.kind);
    if (d.busy == bt::Busy::Pairing) l.mood = pug::Mood::Surprised;
    else if (d.busy != bt::Busy::None) l.mood = pug::Mood::Sniff;
    else if (d.connected) l.mood = pug::Mood::Happy;
    else if (d.paired) l.mood = pug::Mood::Sleepy;
    else {
        l.mood = pug::Mood::Neutral;
        l.lookX = std::sin(m_time * 0.6f + float(h % 100u)) * 0.6f;
    }
    return l;
}

// ============================================================================
// Действия
// ============================================================================
void App::StartScan()
{
    if (!m_backend || !m_adapter.powered) return;
    m_backend->StartDiscovery();
    m_scanStart = bt::NowSeconds();
}

void App::ToggleScan()
{
    if (!m_backend) return;
    if (m_adapter.discovering) m_backend->StopDiscovery();
    else StartScan();
}

void App::PrimaryAction(const bt::Device& d)
{
    if (!m_backend) return;
    if (d.busy == bt::Busy::Pairing) m_backend->CancelPairing(d.id);
    else if (d.busy != bt::Busy::None || !m_adapter.powered) return;
    else if (!d.paired) m_backend->Pair(d.id);
    else if (!d.canConnect) return;  // этим устройством управляет сама ОС (например, клавиатуры в Windows)
    else if (d.connected) m_backend->Disconnect(d.id);
    else m_backend->Connect(d.id);
}

void App::Select(const std::string& id)
{
    m_selected = id;
    if (!id.empty()) m_inspectorId = id;
}

void App::SetPage(Page p)
{
    if (p == m_page) return;
    m_page = p;
    m_pageAnim = 0.f;
    m_scrollTarget = 0.f;
    if (!IsDevicePage()) m_selected.clear();
}

void App::Poll()
{
    if (!m_backend) return;
    m_adapter = m_backend->GetAdapter();
    m_devices = m_backend->GetDevices();
    std::stable_sort(m_devices.begin(), m_devices.end(), LessDevice);
    m_prompt = m_backend->GetPrompt();
    for (const bt::Event& e : m_backend->PollEvents()) PushToast(e.kind, e.text, e.deviceKind);

    for (auto it = m_seen.begin(); it != m_seen.end();)
        it = FindDevice(*it) ? std::next(it) : m_seen.erase(it);

    const double now = bt::NowSeconds();
    if (m_adapter.discovering && !m_wasDiscovering) m_scanStart = now;
    m_wasDiscovering = m_adapter.discovering;
    if (m_adapter.discovering && m_settings.scanTimeout > 0 && now - m_scanStart > double(m_settings.scanTimeout)) {
        m_backend->StopDiscovery();
        m_scanStart = now;  // не спамим запросами, пока адаптер не ответит
    }

    if (!m_didAutoScan && m_adapter.present && m_adapter.powered) {
        m_didAutoScan = true;
        if (m_settings.scanOnStart && m_persist) StartScan();
    }

    if (!m_selected.empty() && !FindDevice(m_selected)) m_selected.clear();

    // Окно сопряжения
    if (m_prompt && m_prompt->id != m_answeredPromptId) {
        if (!m_promptOpen || m_promptView.id != m_prompt->id) {
            m_pinBuf[0] = 0;
            m_focusPin = true;
        }
        m_promptView = *m_prompt;
        m_promptOpen = true;
    } else {
        m_promptOpen = false;
    }
}

void App::HandleShortcuts()
{
    if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) return;
    const ImGuiIO& io = ImGui::GetIO();
    const bool ctrl = io.KeyCtrl;
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_F, false)) {
        if (!IsDevicePage()) SetPage(Page::All);
        m_focusSearch = true;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_F5, false) || (ctrl && ImGui::IsKeyPressed(ImGuiKey_R, false))) ToggleScan();
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_T, false)) {
        m_settings.darkTheme = !m_settings.darkTheme;
        ApplyLook();
    }
    for (int i = 0; i < kNavCount; ++i)
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey(ImGuiKey_1 + i), false)) SetPage(Page(i));
    if (io.WantTextInput) return;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        if (!m_selected.empty()) m_selected.clear();
        else if (m_search[0]) m_search[0] = 0;
    }
    if (const bt::Device* d = FindDevice(m_selected)) {
        if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) PrimaryAction(*d);
        if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) && d->paired) {
            m_forgetId = d->id;
            m_forgetName = DisplayName(*d);
            m_forgetKind = d->kind;
            m_openForget = true;
        }
    }
}

// ============================================================================
// Кадр
// ============================================================================
void App::Frame()
{
    const ImGuiIO& io = ImGui::GetIO();
    const float dt = std::clamp(io.DeltaTime, 0.f, 0.1f);
    m_time += dt;
    if (m_settings.liveWallpaper) m_wallTime += dt;
    ++m_frame;

    RunScenario();
    Poll();
    HandleShortcuts();

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 origin = vp->Pos, size = vp->Size;

    const float M = Px(14);
    const float sideW = size.x < Px(900) ? Px(78) : Px(258);
    const float toolH = Px(62);
    const float inspW = std::clamp(size.x * 0.3f, Px(290), Px(350));
    const float inspTarget = (!m_selected.empty() && IsDevicePage()) ? 1.f : 0.f;
    const float insp = ui::Spring(ImGui::GetID("##inspectorAnim"), inspTarget, 200.f, 24.f);
    const float inspShown = std::clamp(insp, 0.f, 1.f);
    DrawDecorations(ImGui::GetBackgroundDrawList(), origin, size, inspShown);

    const float mainX0 = origin.x + M + sideW + M;
    const float mainX1 = std::max(mainX0 + Px(200), origin.x + size.x - M - (inspW + M) * inspShown);
    const float contentTop = origin.y + M + toolH * 0.5f;

    // Порядок окон = порядок отрисовки: стекло «верхних» слоёв преломляет то, что под ним.
    DrawSidebar(ImVec2(origin.x + M, origin.y + M), ImVec2(sideW, size.y - 2.f * M));
    DrawContent(ImVec2(mainX0 - Px(12), contentTop), ImVec2(mainX1 - mainX0 + Px(24), origin.y + size.y - contentTop),
                toolH * 0.5f + Px(20));
    DrawToolbar(ImVec2(mainX0, origin.y + M), ImVec2(mainX1 - mainX0, toolH));
    DrawInspector(ImVec2(origin.x + size.x - M - inspW, origin.y + M), ImVec2(inspW, size.y - 2.f * M), insp);
    DrawToasts(ImVec2(mainX0, origin.y), ImVec2(mainX1 - mainX0, size.y));
    // ImGui кладёт окна с NoBringToFrontOnFocus в самый низ при создании, поэтому
    // порядок слоёв задаём явно: снизу вверх sidebar → content → toolbar → inspector → toasts.
    for (const char* name : {"##toasts", "##inspector", "##toolbar", "##content", "##sidebar"})
        if (ImGuiWindow* w = ImGui::FindWindowByName(name)) ImGui::BringWindowToDisplayBack(w);
    DrawPromptModal();
    DrawForgetModal();

    m_pageAnim = std::min(1.f, m_pageAnim + dt * 3.5f);
    if (m_frame % 30 == 0 && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) SaveSettingsIfChanged();
}

// ============================================================================
// Фон: дрейфующие косточки и большой мопс (рисуются ЗА стеклом)
// ============================================================================
void App::DrawDecorations(ImDrawList* bg, ImVec2 origin, ImVec2 size, float inspShown)
{
    const auto& pal = theme::Get();
    struct Floater {
        float x, y, size, speed, sway, phase;
        int shape;
    };
    static const Floater kFloat[] = {
        {0.10f, 0.22f, 30.f, 9.0f, 18.f, 0.0f, 0},
        {0.31f, 0.78f, 24.f, 6.0f, 14.f, 1.7f, 1},
        {0.55f, 0.36f, 28.f, 7.0f, 22.f, 3.1f, 0},
        {0.78f, 0.64f, 22.f, 8.0f, 16.f, 4.4f, 1},
        {0.45f, 0.08f, 20.f, 5.0f, 12.f, 2.2f, 2},
        {0.88f, 0.16f, 26.f, 6.5f, 20.f, 5.3f, 2},
        {0.68f, 0.92f, 18.f, 7.5f, 10.f, 0.9f, 1},
    };
    const ImU32 col = pal.dark ? IM_COL32(255, 196, 160, 30) : IM_COL32(255, 255, 255, 115);
    const float travel = size.y + Px(140);
    for (const Floater& f : kFloat) {
        float y = f.y * travel - m_wallTime * Px(f.speed);
        y = y - std::floor(y / travel) * travel - Px(70);
        const float x = f.x * size.x + std::sin(m_wallTime * 0.35f + f.phase) * Px(f.sway);
        const float rot = std::sin(m_wallTime * 0.27f + f.phase) * 0.5f;
        const ImVec2 c(origin.x + x, origin.y + y);
        if (f.shape == 0) pug::DrawBone(bg, c, Px(f.size) * 1.7f, Px(f.size) * 0.55f, col, rot);
        else if (f.shape == 1) pug::DrawPaw(bg, c, Px(f.size), col, rot);
        else pug::DrawIcon(bg, pug::Icon::Heart, c, Px(f.size), col);
    }

    // Большой мопс выглядывает из-за края окна и следит за курсором.
    // Когда выезжает инспектор, мопс приседает за край, чтобы не рябить под стеклом.
    const float S = std::min(size.y * 0.50f, size.x * 0.34f);
    const float duck = inspShown * inspShown * (3.f - 2.f * inspShown);
    if (duck > 0.995f) return;
    const ImVec2 c(origin.x + size.x - S * 0.58f, origin.y + size.y - S * 0.02f + S * 0.62f * duck);
    pug::Look look;
    look.alpha = 1.f - 0.5f * duck;
    look.black = pal.dark;
    look.time = m_time;
    look.blink = pug::BlinkCurve(m_time, 7u);
    look.shadow = false;
    look.tilt = std::sin(m_time * 0.6f) * 0.05f - 0.08f;
    if (!m_adapter.present) look.mood = pug::Mood::Sad;
    else if (!m_adapter.powered) look.mood = pug::Mood::Sleepy;
    else if (m_time < m_happyUntil) look.mood = pug::Mood::Happy;
    else if (m_adapter.discovering) look.mood = pug::Mood::Sniff;
    const ImVec2 mp = ImGui::GetIO().MousePos;
    if (ImGui::IsMousePosValid(&mp)) {
        look.lookX = std::clamp((mp.x - c.x) / (S * 1.4f), -1.f, 1.f);
        look.lookY = std::clamp((mp.y - c.y) / (S * 1.4f), -1.f, 1.f);
    }
    pug::DrawPug(bg, c, S, look);
}

// ============================================================================
// Боковая панель
// ============================================================================
void App::DrawSidebar(ImVec2 pos, ImVec2 size)
{
    const auto& pal = theme::Get();
    gfx::Glass& glass = gfx::GetGlass();
    const bool slim = size.x < Px(140);

    ImGui::SetNextWindowPos(pos);
    ImGui::SetNextWindowSize(size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::Begin("##sidebar", nullptr, kLayerFlags | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    gfx::GlassParams gp;
    gp.tint = pal.glassTint;
    gp.radius = Px(30);
    gp.bevel = Px(22);
    gp.shadow = 0.22f;
    gp.shadowRadius = Px(26);
    gp.shadowOffset = Px(10);
    gp.unclipped = true;
    glass.Panel(dl, pos, pos + size, gp);

    // Шапка: мопс и название
    pug::Look logo;
    logo.prop = pug::Prop::Bluetooth;
    logo.mood = pug::Mood::Happy;
    logo.time = m_time;
    logo.blink = pug::BlinkCurve(m_time, 3u);
    logo.black = pal.dark;
    logo.shadow = false;
    logo.accent = theme::Col(pal.accent);
    float y = pos.y + Px(18);
    if (!slim) {
        pug::DrawPug(dl, ImVec2(pos.x + Px(44), y + Px(25)), Px(54), logo);
        ui::Text(dl, ui::Bold(), Px(23), ImVec2(pos.x + Px(80), y + Px(5)), theme::Col(pal.text), "Мопстуз");
        ui::Text(dl, ui::Regular(), Px(12.5f), ImVec2(pos.x + Px(81), y + Px(31)), theme::Col(pal.textDim), "Bluetooth для мопсов");
    } else {
        pug::DrawPug(dl, ImVec2(pos.x + size.x * 0.5f, y + Px(25)), Px(50), logo);
    }
    y += Px(70);

    // Пункты меню
    const float itemH = Px(42), itemGap = Px(4), sectionGap = Px(26);
    const float itemX0 = slim ? pos.x + (size.x - itemH) * 0.5f : pos.x + Px(12);
    const float itemX1 = slim ? itemX0 + itemH : pos.x + size.x - Px(12);
    auto itemY = [&](int i) { return y + float(i) * (itemH + itemGap) + (i >= int(Page::Settings) ? sectionGap : 0.f); };

    // «Жидкая» подсветка: голова догоняет цель быстро, хвост — лениво, а шейдер
    // сливает их в одну каплю (smooth-min двух скруглённых прямоугольников).
    const int sel = int(m_page);
    const float head = ui::Spring(ui::Id("##navHead"), itemY(sel), 380.f, 30.f);
    const float tail = ui::Spring(ui::Id("##navTail"), itemY(sel), 140.f, 20.f);
    if (glass.Ready() && glass.enabled) {
        const float dist = std::fabs(head - tail);
        const float shrink = std::min(1.f, dist / (itemH * 3.f)) * itemH * 0.2f;
        glass.CaptureBackdrop(dl, false);
        gfx::GlassParams pp;
        pp.captured = true;
        pp.tint = ImVec4(pal.accent.x, pal.accent.y, pal.accent.z, pal.dark ? 0.32f : 0.26f);
        pp.radius = itemH * 0.5f;
        pp.frost = 0.f;
        pp.bevel = Px(14);
        pp.refraction = 1.3f;
        pp.zoom = 1.04f;
        pp.shadow = 0.12f;
        pp.shadowRadius = Px(10);
        pp.shadowOffset = Px(3);
        pp.saturation = 1.35f;
        pp.unclipped = true;
        pp.hasSecond = true;
        pp.min2 = ImVec2(itemX0 + shrink, tail + shrink);
        pp.max2 = ImVec2(itemX1 - shrink, tail + itemH - shrink);
        pp.radius2 = (itemH - 2.f * shrink) * 0.5f;
        pp.merge = Px(24);
        glass.Panel(dl, ImVec2(itemX0, head), ImVec2(itemX1, head + itemH), pp);
    } else {
        ImVec4 f = pal.accent;
        f.w = 0.22f;
        dl->AddRectFilled(ImVec2(itemX0, head), ImVec2(itemX1, head + itemH), theme::Col(f), itemH * 0.5f);
    }

    const ImVec4 selCol = pal.dark ? ImVec4(1.f, 0.80f, 0.66f, 1.f) : ImVec4(0.58f, 0.25f, 0.06f, 1.f);
    for (int i = 0; i < kNavCount; ++i) {
        const float iy = itemY(i);
        const bool isSel = (i == sel);
        ImGui::PushID(i);
        ImGui::SetCursorScreenPos(ImVec2(itemX0, iy));
        const bool clicked = ImGui::InvisibleButton("##nav", ImVec2(itemX1 - itemX0, itemH));
        const bool hovered = ImGui::IsItemHovered();
        if (slim) ui::Tooltip(kNav[i].label);
        ImGui::PopID();
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (clicked) SetPage(Page(i));
        const float hov = ui::Approach(ui::Id("##navHover", i), hovered && !isSel ? 1.f : 0.f, 14.f);
        if (hov > 0.01f)
            ui::ControlCapsule(dl, ImVec2(itemX0, iy), ImVec2(itemX1, iy + itemH), itemH * 0.5f, hov, 0.f, ui::Tone::Ghost);
        const ImU32 col = theme::Col(isSel ? selCol : pal.textDim);
        if (slim) {
            pug::DrawIcon(dl, kNav[i].icon, ImVec2(itemX0 + itemH * 0.5f, iy + itemH * 0.5f), Px(20), col);
        } else {
            pug::DrawIcon(dl, kNav[i].icon, ImVec2(itemX0 + Px(23), iy + itemH * 0.5f), Px(19), col);
            const float fs = Px(15);
            ui::Text(dl, isSel ? ui::Bold() : ui::Regular(), fs, ImVec2(itemX0 + Px(46), iy + (itemH - fs) * 0.5f),
                     theme::Col(isSel ? (pal.dark ? pal.text : selCol) : pal.text, isSel ? 1.f : 0.86f), kNav[i].label);
            if (i < int(Page::Settings)) {
                const int n = CountFor(Page(i));
                if (n > 0) {
                    char buf[16];
                    std::snprintf(buf, sizeof(buf), "%d", n);
                    const float bfs = Px(12.5f);
                    const ImVec2 ts = ui::Measure(ui::Bold(), bfs, buf);
                    const float bw = std::max(Px(24), ts.x + Px(14)), bh = Px(22);
                    const ImVec2 bmn(itemX1 - Px(10) - bw, iy + (itemH - bh) * 0.5f);
                    dl->AddRectFilled(bmn, bmn + ImVec2(bw, bh), theme::Col(isSel ? pal.accent : pal.textFaint, isSel ? 0.9f : 0.18f), bh * 0.5f);
                    ui::TextCentered(dl, ui::Bold(), bfs, bmn + ImVec2(bw * 0.5f, bh * 0.5f),
                                     isSel ? theme::Col(pal.accentText) : theme::Col(pal.textDim), buf);
                }
            }
        }
    }
    const float divY = itemY(int(Page::Settings)) - sectionGap * 0.5f - itemGap * 0.5f;
    dl->AddLine(ImVec2(pos.x + Px(24), divY), ImVec2(pos.x + size.x - Px(24), divY), theme::Col(pal.textFaint, 0.25f), 1.f);

    // Карточка адаптера внизу
    const bool present = m_adapter.present, on = present && m_adapter.powered;
    const float cardH = slim ? Px(96) : Px(122);
    const ImVec2 cmn(pos.x + Px(12), pos.y + size.y - Px(12) - cardH), cmx(pos.x + size.x - Px(12), pos.y + size.y - Px(12));
    if (cmn.y > itemY(kNavCount - 1) + itemH + Px(8)) {
        const float cr = Px(22);
        dl->AddRectFilled(cmn, cmx, theme::Col(pal.control, 0.9f), cr);
        dl->AddRect(cmn, cmx, theme::Col(pal.controlBorder, 0.7f), cr, 1.f);
        if (slim) {
            const ImVec2 bc(cmn.x + (cmx.x - cmn.x) * 0.5f, cmn.y + Px(26));
            dl->AddCircleFilled(bc, Px(16), on ? theme::Col(pal.accent) : theme::Col(pal.textFaint, 0.35f));
            pug::DrawIcon(dl, pug::Icon::Bluetooth, bc, Px(17), on ? theme::Col(pal.accentText) : theme::Col(pal.textDim));
            ImGui::SetCursorScreenPos(ImVec2(cmn.x + ((cmx.x - cmn.x) - Px(54)) * 0.5f, cmn.y + Px(52)));
            bool v = m_adapter.powered;
            if (ui::Toggle("##power", &v, !present || !m_adapter.canTogglePower)) m_backend->SetPowered(v);
        } else {
            const ImVec2 bc(cmn.x + Px(30), cmn.y + Px(32));
            if (m_adapter.discovering) {
                const float ph = std::fmod(m_time * 0.9f, 1.f);
                dl->AddCircle(bc, Px(17) + ph * Px(14), theme::Col(pal.accent, (1.f - ph) * 0.6f), 0, Px(2));
            }
            dl->AddCircleFilled(bc, Px(17), on ? theme::Col(pal.accent) : theme::Col(pal.textFaint, 0.35f));
            pug::DrawIcon(dl, pug::Icon::Bluetooth, bc, Px(18), on ? theme::Col(pal.accentText) : theme::Col(pal.textDim));

            const float tx = cmn.x + Px(56), tw = cmx.x - tx - Px(72);
            std::string name = present ? (m_adapter.name.empty() ? std::string("Bluetooth-адаптер") : m_adapter.name)
                                       : std::string("Адаптера нет");
            name = ui::Ellipsize(ui::Bold(), Px(14), name, tw);
            ui::Text(dl, ui::Bold(), Px(14), ImVec2(tx, cmn.y + Px(15)), theme::Col(pal.text), name.c_str());
            const char* st = !present ? "Не найден" : !m_adapter.powered ? "Выключен" : m_adapter.discovering ? "Нюхает эфир…" : "Включён";
            ui::Text(dl, ui::Regular(), Px(12.5f), ImVec2(tx, cmn.y + Px(34)), theme::Col(pal.textDim), st);

            ImGui::SetCursorScreenPos(ImVec2(cmx.x - Px(54) - Px(14), cmn.y + Px(16)));
            bool v = m_adapter.powered;
            if (ui::Toggle("##power", &v, !present || !m_adapter.canTogglePower)) m_backend->SetPowered(v);

            // Строка бэкенда: щелчок открывает настройки.
            const float ly = cmn.y + Px(70);
            const ImVec2 lmn(cmn.x + Px(10), ly), lmx(cmx.x - Px(10), cmx.y - Px(10));
            ImGui::SetCursorScreenPos(lmn);
            if (ImGui::InvisibleButton("##backend", lmx - lmn)) SetPage(Page::Settings);
            const bool bh = ImGui::IsItemHovered();
            if (bh) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            ui::Tooltip("Открыть настройки Bluetooth");
            if (bh) dl->AddRectFilled(lmn, lmx, theme::Col(pal.control, 0.8f), (lmx.y - lmn.y) * 0.5f);
            const bool demo = m_backend && m_backend->IsDemo();
            const float chipH = Px(22);
            const char* chip = demo ? "Демо" : (m_backend ? m_backend->Name() : "—");
            float cw = 0.f;
            ui::StatusChip(dl, ImVec2(lmn.x + Px(6), ly + ((lmx.y - lmn.y) - chipH) * 0.5f), chipH, chip,
                           demo ? pal.pink : pal.good, false, false, &cw);
            const char* hint = demo ? "воображаемые друзья" : "настоящий Bluetooth";
            ui::Text(dl, ui::Regular(), Px(12.5f), ImVec2(lmn.x + Px(14) + cw, ly + ((lmx.y - lmn.y) - Px(12.5f)) * 0.5f),
                     theme::Col(pal.textDim), ui::Ellipsize(ui::Regular(), Px(12.5f), hint, lmx.x - lmn.x - cw - Px(20)).c_str());
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

// ============================================================================
// Тулбар — парит над прокручиваемыми карточками и преломляет их
// ============================================================================
void App::DrawToolbar(ImVec2 pos, ImVec2 size)
{
    const auto& pal = theme::Get();
    gfx::Glass& glass = gfx::GetGlass();
    ImGui::SetNextWindowPos(pos);
    ImGui::SetNextWindowSize(size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::Begin("##toolbar", nullptr, kLayerFlags | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    glass.CaptureBackdrop(dl, true);
    gfx::GlassParams gp;
    gp.captured = true;
    gp.tint = pal.glassTint;
    gp.radius = size.y * 0.5f;
    gp.bevel = Px(20);
    gp.shadow = 0.18f;
    gp.shadowRadius = Px(20);
    gp.shadowOffset = Px(8);
    gp.unclipped = true;
    glass.Panel(dl, pos, pos + size, gp);

    // Заголовок и подзаголовок
    const float padX = Px(26);
    const char* title = kNav[int(m_page)].label;
    char sub[160];
    if (m_page == Page::Settings) std::snprintf(sub, sizeof(sub), "Стекло, поиск и поведение мопса");
    else if (m_page == Page::About) std::snprintf(sub, sizeof(sub), "Версия %s", PUGTOOTH_VERSION);
    else if (!m_adapter.present) std::snprintf(sub, sizeof(sub), "Адаптер не найден");
    else if (!m_adapter.powered) std::snprintf(sub, sizeof(sub), "Bluetooth выключен");
    else {
        int connected = 0, nearby = 0;
        for (const auto& d : m_devices) {
            if (!InCategory(d, m_page)) continue;
            if (d.connected) ++connected;
            if (!d.paired && (!d.name.empty() || m_settings.showUnnamed)) ++nearby;
        }
        std::snprintf(sub, sizeof(sub), "Подключено: %d · рядом: %d%s", connected, nearby, m_adapter.discovering ? " · нюхаю…" : "");
    }
    const float tfs = Px(19), sfs = Px(12.5f);
    ui::Text(dl, ui::Bold(), tfs, ImVec2(pos.x + padX, pos.y + Px(11)), theme::Col(pal.text), title);
    ui::Text(dl, ui::Regular(), sfs, ImVec2(pos.x + padX, pos.y + Px(34)), theme::Col(pal.textDim), sub);
    const float titleRight = pos.x + padX + std::max(ui::Measure(ui::Bold(), tfs, title).x, ui::Measure(ui::Regular(), sfs, sub).x) + Px(18);

    // Кнопки справа налево
    const float cy = pos.y + size.y * 0.5f;
    float x = pos.x + size.x - Px(11);
    const float ib = Px(40);
    x -= ib;
    ImGui::SetCursorScreenPos(ImVec2(x, cy - ib * 0.5f));
    if (ui::IconButton("##theme", pal.dark ? pug::Icon::Sun : pug::Icon::Moon, ib, ui::Tone::Ghost,
                       pal.dark ? "Палевый мопс — светлая тема (Ctrl+T)" : "Чёрный мопс — тёмная тема (Ctrl+T)")) {
        m_settings.darkTheme = !m_settings.darkTheme;
        ApplyLook();
    }

    if (IsDevicePage()) {
        const bool scanning = m_adapter.discovering;
        const char* label = scanning ? "Нюхаю…" : "Нюхать эфир";
        const float bh = Px(40);
        const float bw = ui::Measure(ui::Bold(), Px(15), label).x + Px(66);
        x -= Px(8) + bw;
        ImGui::SetCursorScreenPos(ImVec2(x, cy - bh * 0.5f));
        ui::ButtonOpts bo;
        bo.tone = scanning ? ui::Tone::Neutral : ui::Tone::Accent;
        bo.hasIcon = true;
        bo.icon = pug::Icon::Radar;
        bo.spinner = scanning;
        bo.glass = true;
        bo.disabled = !m_adapter.powered;
        if (ui::Button("##scan", label, ImVec2(bw, bh), bo)) ToggleScan();
        ui::Tooltip(scanning ? "Хватит нюхать (F5)" : "Искать устройства рядом (F5)");

        const float avail = x - Px(10) - titleRight;
        if (avail > Px(120)) {
            const float sw = std::min(Px(300), avail);
            x -= Px(10) + sw;
            ImGui::SetCursorScreenPos(ImVec2(x, cy - Px(20)));
            ui::SearchField("##search", m_search, sizeof(m_search), sw, "Найти мопса… (Ctrl+F)", m_focusSearch);
        }
        m_focusSearch = false;
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

// ============================================================================
// Сценарии для автоматических скриншотов (--scenario)
// ============================================================================
void App::SetupScenario()
{
    const std::string& s = m_opt.scenario;
    auto at = [this](double t, std::function<void(App&)> fn) { m_script.push_back(ScriptStep{t, std::move(fn)}); };
    auto pairByName = [](const char* name) {
        return [name](App& a) {
            if (const bt::Device* d = a.FindByName(name)) a.m_backend->Pair(d->id);
        };
    };
    auto selectByName = [](const char* name) {
        return [name](App& a) {
            if (const bt::Device* d = a.FindByName(name)) a.Select(d->id);
        };
    };

    at(0.1, [](App& a) { a.StartScan(); });
    if (s == "inspector") {
        at(1.0, selectByName("Наушники «Мопсоны Pro»"));
    } else if (s == "pair") {
        at(1.6, pairByName("Клавиатура «Лапки»"));
    } else if (s == "confirm") {
        at(4.8, pairByName("Телефон хозяина"));
    } else if (s == "pin") {
        at(2.9, pairByName("Геймпад «Пуговка»"));
        at(4.2, [](App&) {  // «печатаем» в поле, как человек: активное InputText не видит правку буфера снаружи
            for (const char* c = "0000"; *c; ++c) ImGui::GetIO().AddInputCharacter(ImWchar(*c));
        });
    } else if (s == "authorize") {
        at(3.6, pairByName("Колонка «Гав-Бас»"));
    } else if (s == "settings") {
        at(0.2, [](App& a) { a.SetPage(Page::Settings); });
    } else if (s == "about") {
        at(0.2, [](App& a) { a.SetPage(Page::About); });
    } else if (s == "input") {
        at(0.2, [](App& a) { a.SetPage(Page::Input); });
    } else if (s == "forget") {
        at(1.0, [](App& a) {
            if (const bt::Device* d = a.FindByName("Мышка «Хрюндель»")) {
                a.Select(d->id);
                a.m_forgetId = d->id;
                a.m_forgetName = a.DisplayName(*d);
                a.m_forgetKind = d->kind;
                a.m_openForget = true;
            }
        });
    } else if (s == "toast") {
        at(0.8, [](App& a) {
            if (const bt::Device* d = a.FindByName("Мышка «Хрюндель»")) a.m_backend->Connect(d->id);
        });
        at(1.2, pairByName("Клавиатура «Лапки»"));
    } else if (s == "off") {
        at(0.6, [](App& a) { a.m_backend->SetPowered(false); });
    }
}

void App::RunScenario()
{
    if (m_script.empty()) return;
    if (m_scriptStart < 0.0) m_scriptStart = m_time;
    const double t = double(m_time) - m_scriptStart;
    for (ScriptStep& st : m_script)
        if (!st.done && t >= st.t) {
            st.done = true;
            st.fn(*this);
        }
}

// ============================================================================
// Иконка приложения
// ============================================================================
void App::DrawAppIcon(ImDrawList* dl, ImVec2 c, float s)
{
    const float r = s * 0.23f;
    const ImVec2 mn(c.x - s * 0.5f, c.y - s * 0.5f), mx(c.x + s * 0.5f, c.y + s * 0.5f);
    dl->AddRectFilled(mn, mx, IM_COL32(255, 150, 92, 255), r);
    dl->AddRectFilled(ImVec2(mn.x, c.y), mx, IM_COL32(240, 104, 120, 90), r, ImDrawFlags_RoundBottom);
    dl->AddRectFilled(ImVec2(mn.x + s * 0.035f, mn.y + s * 0.035f), ImVec2(mx.x - s * 0.035f, c.y - s * 0.05f),
                      IM_COL32(255, 255, 255, 50), r * 0.85f, ImDrawFlags_RoundTop);
    pug::Look look;
    look.mood = pug::Mood::Happy;
    look.prop = pug::Prop::Bluetooth;
    look.accent = IM_COL32(70, 120, 255, 255);
    look.shadow = false;
    pug::DrawPug(dl, ImVec2(c.x, c.y + s * 0.05f), s * 0.88f, look);
}
