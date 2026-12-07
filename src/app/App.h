// Мопстуз — главный экран приложения.
#pragma once

#include "Settings.h"
#include "bt/Bluetooth.h"
#include "imgui.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

struct GLFWwindow;

namespace pug { struct Look; }

class App {
public:
    struct Options {
        bool        forceDemo = false;
        std::string scenario;     // сценарий для автоматических скриншотов
        int         darkOverride = -1;
    };

    App(GLFWwindow* window, const Options& opt);
    ~App();

    void  Frame();                  // между ImGui::NewFrame() и ImGui::Render()
    float UiZoom() const { return m_settings.uiZoom; }
    float WallpaperTime() const { return m_wallTime; }
    bool  StyleDirty() { bool d = m_styleDirty; m_styleDirty = false; return d; }

    // Мопс для иконки окна.
    static void DrawAppIcon(ImDrawList* dl, ImVec2 center, float size);

private:
    enum class Page { All, Input, Audio, Gaming, Other, Settings, About, Count };

    struct Toast {
        uint64_t       id = 0;
        std::string    text;
        bt::EventKind  kind = bt::EventKind::Info;
        bt::DeviceKind deviceKind = bt::DeviceKind::Unknown;
        double         born = 0.0;
        double         life = 4.5;
        bool           dismissed = false;
        float          dismissAt = 0.f;
        bool           placed = false;     // уже занял место в стопке (для анимации)
    };

    struct ScriptStep {
        double t;
        std::function<void(App&)> fn;
        bool done = false;
    };

    // Логика
    void SwitchBackend(bool demo);
    void Poll();
    void HandleShortcuts();
    void ApplyLook();
    void SaveSettingsIfChanged();
    void PushToast(bt::EventKind kind, const std::string& text, bt::DeviceKind dk = bt::DeviceKind::Unknown);
    void SetupScenario();
    void RunScenario();
    void SetPage(Page p);
    const bt::Device* FindDevice(const std::string& id) const;
    const bt::Device* FindByName(const std::string& name) const;
    bool IsDevicePage() const { return m_page != Page::Settings && m_page != Page::About; }
    bool InCategory(const bt::Device& d, Page p) const;
    bool Matches(const bt::Device& d) const;
    int  CountFor(Page p) const;
    std::string DisplayName(const bt::Device& d) const;
    pug::Look LookFor(const bt::Device& d) const;
    void StartScan();
    void ToggleScan();
    void PrimaryAction(const bt::Device& d);
    void Select(const std::string& id);

    // Отрисовка
    void DrawDecorations(ImDrawList* bg, ImVec2 origin, ImVec2 size, float inspShown);
    void DrawSidebar(ImVec2 pos, ImVec2 size);
    void DrawToolbar(ImVec2 pos, ImVec2 size);
    void DrawContent(ImVec2 pos, ImVec2 size, float topInset);
    void DrawDevicesPage(float width);
    void DrawDeviceGrid(const std::vector<const bt::Device*>& list, float width);
    void DrawDeviceCard(const bt::Device& d, ImVec2 pos, ImVec2 size, float appear);
    void DrawEmptyCard(float width, float height, const char* title, const char* text, int mood, int button);
    void DrawSectionHeader(const char* title, int count, float width, const char* right, bool spinner);
    void DrawTipsCard(float width);
    void DrawSettingsPage(float width);
    void DrawAboutPage(float width);
    void DrawInspector(ImVec2 pos, ImVec2 size, float anim);
    void DrawToasts(ImVec2 origin, ImVec2 size);
    void DrawPromptModal();
    void DrawForgetModal();
    void DrawAdapterState(float width);

    GLFWwindow* m_window = nullptr;
    Options     m_opt;
    Settings    m_settings;
    std::string m_savedSettings;
    bool        m_persist = true;      // сохранять ли настройки (в сценариях — нет)
    bool        m_styleDirty = true;

    std::unique_ptr<bt::Backend> m_backend;
    std::string m_backendNote;
    bt::Adapter m_adapter;
    std::vector<bt::Device> m_devices;
    std::optional<bt::PairingPrompt> m_prompt;

    // Окно сопряжения живёт чуть дольше запроса — ради анимации закрытия.
    bt::PairingPrompt m_promptView;
    bool        m_promptOpen = false;
    float       m_promptAnim = 0.f;
    uint64_t    m_answeredPromptId = 0;
    char        m_pinBuf[16] = {};
    bool        m_focusPin = false;

    Page        m_page = Page::All;
    float       m_pageAnim = 1.f;       // 0→1 при смене страницы
    std::string m_selected;
    std::string m_inspectorId;          // что показывает инспектор (живёт дольше выбора — для анимации)
    bt::Device  m_inspectorDev;         // последний известный снимок устройства в инспекторе
    char        m_search[128] = {};
    bool        m_focusSearch = false;
    std::unordered_set<std::string> m_seen;

    bool   m_didAutoScan = false;
    bool   m_wasDiscovering = false;
    double m_scanStart = 0.0;
    double m_happyUntil = 0.0;          // большой мопс радуется после удачного подключения

    std::vector<Toast> m_toasts;
    uint64_t m_toastCounter = 0;

    std::string m_forgetId;
    std::string m_forgetName;
    bt::DeviceKind m_forgetKind = bt::DeviceKind::Unknown;
    bool        m_openForget = false;

    float m_time = 0.f;
    float m_wallTime = 0.f;
    int   m_frame = 0;
    float m_scrollTarget = 0.f;
    float m_scrollActivity = -10.f;     // когда последний раз крутили список (для индикатора)

    std::vector<ScriptStep> m_script;
    double m_scriptStart = -1.0;
};
