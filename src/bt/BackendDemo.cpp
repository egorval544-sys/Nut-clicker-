// Демо-бэкенд: виртуальная стая устройств, чтобы приложение можно было
// потрогать без настоящего Bluetooth. Имитирует все виды сопряжения.
#include "Bluetooth.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <random>
#include <thread>

namespace bt {
namespace {

enum class PairFlow : uint8_t { JustWorks, DisplayPasskey, ConfirmPasskey, EnterPin, Authorize, Fail };

struct SimDevice {
    Device   d;
    double   appearAt  = 0.0;   // через сколько секунд после начала поиска появляется
    bool     visible   = false;
    bool     reachable = true;  // «рядом ли» (для сопряжённых)
    PairFlow flow      = PairFlow::JustWorks;
    int      rssiBase  = -60;

    // Текущая операция
    double   opStart   = 0.0;
    int      stage     = 0;
    uint64_t promptId  = 0;
};

class DemoBackend final : public Backend {
public:
    DemoBackend()
        : m_rng(std::random_device{}())
    {
        m_adapter.present = true;
        m_adapter.powered = true;
        m_adapter.name = "Мопсо-адаптер (демо)";
        m_adapter.address = "50:55:47:00:00:01";

        auto add = [&](const char* name, DeviceKind kind, bool paired, bool connected, int battery,
                       bool le, PairFlow flow, double appearAt, int rssi, bool reachable = true) {
            SimDevice s;
            s.d.id = "demo:" + std::to_string(m_devs.size() + 1);
            s.d.address = RandomAddress();
            s.d.name = name;
            s.d.kind = kind;
            s.d.paired = paired;
            s.d.trusted = paired;
            s.d.connected = connected;
            s.d.battery = battery;
            s.d.lowEnergy = le;
            s.flow = flow;
            s.appearAt = appearAt;
            s.rssiBase = rssi;
            s.visible = paired;
            s.reachable = reachable;
            m_devs.push_back(s);
        };

        // Уже знакомые мопсу устройства
        add("Мопс-клавиатура K380",   DeviceKind::Keyboard,   true,  true,  76, false, PairFlow::DisplayPasskey, 0, -50);
        add("Мышка «Хрюндель»",       DeviceKind::Mouse,      true,  false, 14, true,  PairFlow::JustWorks,      0, -62);
        add("Наушники «Мопсоны Pro»", DeviceKind::Headphones, true,  true,  52, false, PairFlow::JustWorks,      0, -57);
        add("Старые «Ушастики»",      DeviceKind::Headphones, true,  false, -1, false, PairFlow::JustWorks,      0, -95, false);
        m_devs.back().d.trusted = false;

        // Те, что найдутся при поиске
        add("Клавиатура «Лапки»",       DeviceKind::Keyboard, false, false, 90, true,  PairFlow::DisplayPasskey, 1.2, -48);
        add("",                         DeviceKind::Unknown,  false, false, -1, true,  PairFlow::JustWorks,      2.0, -91);
        add("Геймпад «Пуговка»",        DeviceKind::Gamepad,  false, false, 63, false, PairFlow::EnterPin,       2.6, -60);
        add("Колонка «Гав-Бас»",        DeviceKind::Speaker,  false, false, 81, false, PairFlow::Authorize,      3.4, -70);
        add("Телефон хозяина",          DeviceKind::Phone,    false, false, 47, false, PairFlow::ConfirmPasskey, 4.4, -58);
        add("Мышь «Сырок»",             DeviceKind::Mouse,    false, false, 100, true, PairFlow::JustWorks,      5.3, -66);
        add("Телевизор «Большой Мопс»", DeviceKind::Tv,       false, false, -1, false, PairFlow::Authorize,      6.3, -75);
        add("Часы «Ошейник»",           DeviceKind::Watch,    false, false, 33, true,  PairFlow::ConfirmPasskey, 7.1, -82);
        add("Пульт от холодильника",    DeviceKind::Unknown,  false, false, -1, true,  PairFlow::Fail,           9.0, -86);

        m_thread = std::thread([this] { Run(); });
    }

    ~DemoBackend() override
    {
        m_quit = true;
        if (m_thread.joinable()) m_thread.join();
    }

    const char* Name() const override { return "Демо"; }
    bool IsDemo() const override { return true; }

    Adapter GetAdapter() override
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        return m_adapter;
    }

    std::vector<Device> GetDevices() override
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        std::vector<Device> out;
        for (auto& s : m_devs)
            if (s.visible) out.push_back(s.d);
        return out;
    }

    std::optional<PairingPrompt> GetPrompt() override
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        return m_prompt;
    }

    std::vector<Event> PollEvents() override { return DrainEvents(); }

    std::string StatusLine() override { return "Демо-режим: все устройства воображаемые, мопс — настоящий"; }

    void SetPowered(bool on) override
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        if (m_adapter.powered == on) return;
        m_adapter.powered = on;
        if (!on) {
            m_adapter.discovering = false;
            for (auto& s : m_devs) {
                s.d.connected = false;
                s.d.busy = Busy::None;
                s.d.hasRssi = false;
                if (!s.d.paired) s.visible = false;
            }
            m_prompt.reset();
            m_events.push_back({EventKind::Info, "Блютуз выключен. Мопс ушёл спать.", DeviceKind::Unknown});
        } else {
            m_events.push_back({EventKind::Success, "Блютуз включён — мопс проснулся!", DeviceKind::Unknown});
            m_reconnectAt = Now() + 1.5;
        }
    }

    void StartDiscovery() override
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        if (!m_adapter.powered || m_adapter.discovering) return;
        m_adapter.discovering = true;
        m_scanStart = Now();
    }

    void StopDiscovery() override
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_adapter.discovering = false;
    }

    void Pair(const std::string& id) override
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        SimDevice* s = Find(id);
        if (!s || s->d.busy != Busy::None || s->d.paired || !m_adapter.powered) return;
        s->d.busy = Busy::Pairing;
        s->opStart = Now();
        s->stage = 0;
    }

    void CancelPairing(const std::string& id) override
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        SimDevice* s = Find(id);
        if (!s || s->d.busy != Busy::Pairing) return;
        FailPairing(*s, "Знакомство отменено. Мопс не обиделся.");
    }

    void Connect(const std::string& id) override
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        SimDevice* s = Find(id);
        if (!s || s->d.busy != Busy::None || !s->d.paired || s->d.connected || !m_adapter.powered) return;
        s->d.busy = Busy::Connecting;
        s->opStart = Now();
    }

    void Disconnect(const std::string& id) override
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        SimDevice* s = Find(id);
        if (!s || s->d.busy != Busy::None || !s->d.connected) return;
        s->d.busy = Busy::Disconnecting;
        s->opStart = Now();
    }

    void Remove(const std::string& id) override
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        SimDevice* s = Find(id);
        if (!s || !s->d.paired) return;
        s->d.busy = Busy::Removing;
        s->opStart = Now();
    }

    void SetTrusted(const std::string& id, bool trusted) override
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        if (SimDevice* s = Find(id)) s->d.trusted = trusted;
    }

    void RespondPrompt(uint64_t promptId, bool accept, const std::string& input) override
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        if (!m_prompt || m_prompt->id != promptId) return;
        SimDevice* s = Find(m_prompt->deviceId);
        const PromptKind kind = m_prompt->kind;
        m_prompt.reset();
        if (!s || s->d.busy != Busy::Pairing) return;
        if (!accept) {
            FailPairing(*s, "Знакомство с " + Quoted(DisplayName(*s)) + " отклонено.");
            return;
        }
        if (kind == PromptKind::EnterPin && input != "0000" && input != "1234") {
            FailPairing(*s, "Неверный PIN. Попробуй 0000 — классика мопсов!");
            return;
        }
        // Подтверждено: через полсекунды — успех
        s->stage = 10;
        s->opStart = Now();
    }

private:
    static double Now() { return NowSeconds(); }

    std::string RandomAddress()
    {
        std::uniform_int_distribution<int> b(0, 255);
        uint64_t a = 0;
        for (int i = 0; i < 6; ++i) a = (a << 8) | uint64_t(b(m_rng));
        return FormatAddress(a);
    }

    SimDevice* Find(const std::string& id)
    {
        for (auto& s : m_devs)
            if (s.d.id == id) return &s;
        return nullptr;
    }

    static std::string DisplayName(const SimDevice& s) { return s.d.name.empty() ? s.d.address : s.d.name; }

    // Вызывается под m_mutex
    void FailPairing(SimDevice& s, const std::string& text)
    {
        s.d.busy = Busy::None;
        s.stage = 0;
        if (m_prompt && m_prompt->deviceId == s.d.id) m_prompt.reset();
        m_events.push_back({EventKind::Error, text, s.d.kind});
    }

    void SucceedPairing(SimDevice& s)
    {
        s.d.paired = true;
        s.d.trusted = m_autoTrust;
        s.stage = 0;
        m_events.push_back({EventKind::Success, Quoted(DisplayName(s)) + " теперь дружит с мопсом!", s.d.kind});
        if (m_autoConnect) {
            s.d.busy = Busy::Connecting;
            s.opStart = Now();
        } else {
            s.d.busy = Busy::None;
        }
    }

    void ShowPrompt(SimDevice& s, PromptKind kind)
    {
        PairingPrompt p;
        p.id = ++m_promptCounter;
        p.kind = kind;
        p.deviceId = s.d.id;
        p.deviceName = DisplayName(s);
        p.deviceKind = s.d.kind;
        std::uniform_int_distribution<uint32_t> dist(0, 999999);
        p.passkey = dist(m_rng);
        if (kind == PromptKind::DisplayPasskey) p.entered = 0;
        s.promptId = p.id;
        m_prompt = p;
    }

    void Tick()
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        const double now = Now();

        if (m_adapter.discovering) {
            const double t = now - m_scanStart;
            for (auto& s : m_devs) {
                if (!s.visible && !s.d.paired && t >= s.appearAt) s.visible = true;
                if (s.visible && (s.reachable || !s.d.paired)) {
                    s.d.lastSeen = now;
                    s.d.hasRssi = true;
                    std::normal_distribution<double> n(0.0, 2.0);
                    s.d.rssi = int(std::lround(s.rssiBase + 3.0 * std::sin(now * 0.7 + s.appearAt * 3.0) + n(m_rng)));
                }
            }
        } else {
            for (auto& s : m_devs) s.d.hasRssi = false;
        }

        if (m_reconnectAt > 0.0 && now >= m_reconnectAt) {
            m_reconnectAt = 0.0;
            for (auto& s : m_devs)
                if (s.d.paired && s.d.trusted && s.reachable && s.d.busy == Busy::None &&
                    (s.d.kind == DeviceKind::Keyboard || s.d.kind == DeviceKind::Headphones)) {
                    s.d.busy = Busy::Connecting;
                    s.opStart = now;
                }
        }

        for (auto& s : m_devs) {
            const double dt = now - s.opStart;
            switch (s.d.busy) {
            case Busy::Pairing:
                TickPairing(s, dt);
                break;
            case Busy::Connecting:
                if (!s.reachable && dt > 3.0) {
                    s.d.busy = Busy::None;
                    m_events.push_back({EventKind::Error, "Не дозвался " + Quoted(DisplayName(s)) + ": оно далеко или выключено.", s.d.kind});
                } else if (s.reachable && dt > 1.1) {
                    s.d.busy = Busy::None;
                    s.d.connected = true;
                    m_events.push_back({EventKind::Success, Quoted(DisplayName(s)) + " подключено. Гав!", s.d.kind});
                }
                break;
            case Busy::Disconnecting:
                if (dt > 0.6) {
                    s.d.busy = Busy::None;
                    s.d.connected = false;
                    m_events.push_back({EventKind::Info, Quoted(DisplayName(s)) + " отключено.", s.d.kind});
                }
                break;
            case Busy::Removing:
                if (dt > 0.7) {
                    s.d.busy = Busy::None;
                    s.d.paired = s.d.trusted = s.d.connected = false;
                    if (!m_adapter.discovering || s.appearAt <= 0.0) s.visible = false;
                    if (s.appearAt <= 0.0) s.appearAt = 0.8; // забытое устройство снова найдётся при поиске
                    m_events.push_back({EventKind::Info, Quoted(DisplayName(s)) + " забыто. Мопс немного грустит.", s.d.kind});
                }
                break;
            default:
                break;
            }
        }

        // Медленно садим батарейки подключённых устройств
        if (now - m_lastDrain > 45.0) {
            m_lastDrain = now;
            for (auto& s : m_devs)
                if (s.d.connected && s.d.battery > 5) --s.d.battery;
        }
    }

    void TickPairing(SimDevice& s, double dt)
    {
        if (s.stage == 10) { // пользователь подтвердил
            if (dt > 0.6) SucceedPairing(s);
            return;
        }
        switch (s.flow) {
        case PairFlow::JustWorks:
            if (dt > 1.4) SucceedPairing(s);
            break;
        case PairFlow::Fail:
            if (dt > 2.2) FailPairing(s, Quoted(DisplayName(s)) + " не отвечает — наверное, спит в холодильнике.");
            break;
        case PairFlow::DisplayPasskey:
            if (s.stage == 0 && dt > 0.8) {
                ShowPrompt(s, PromptKind::DisplayPasskey);
                s.stage = 1;
            } else if (s.stage == 1 && m_prompt && m_prompt->id == s.promptId) {
                // имитируем, что человек набирает цифры на клавиатуре
                const int typed = int((dt - 2.6) / 0.55);
                m_prompt->entered = typed < 0 ? 0 : (typed > 6 ? 6 : typed);
                if (dt > 2.6 + 0.55 * 7 + 0.4) {
                    m_prompt.reset();
                    SucceedPairing(s);
                }
            }
            break;
        case PairFlow::ConfirmPasskey:
            if (s.stage == 0 && dt > 0.8) { ShowPrompt(s, PromptKind::ConfirmPasskey); s.stage = 1; }
            break;
        case PairFlow::EnterPin:
            if (s.stage == 0 && dt > 0.8) { ShowPrompt(s, PromptKind::EnterPin); s.stage = 1; }
            break;
        case PairFlow::Authorize:
            if (s.stage == 0 && dt > 0.6) { ShowPrompt(s, PromptKind::Authorize); s.stage = 1; }
            break;
        }
        // Если запрос висит слишком долго — как настоящий Bluetooth, сдаёмся
        if (s.d.busy == Busy::Pairing && s.stage == 1 && dt > 60.0)
            FailPairing(s, "Время на знакомство вышло.");
    }

    void Run()
    {
        while (!m_quit) {
            Tick();
            std::this_thread::sleep_for(std::chrono::milliseconds(33));
        }
    }

    std::thread            m_thread;
    std::atomic<bool>      m_quit{false};
    std::mt19937           m_rng;
    Adapter                m_adapter;
    std::vector<SimDevice> m_devs;
    std::optional<PairingPrompt> m_prompt;
    uint64_t               m_promptCounter = 0;
    double                 m_scanStart = 0.0;
    double                 m_reconnectAt = 0.0;
    double                 m_lastDrain = 0.0;
};

} // namespace

std::unique_ptr<Backend> CreateDemoBackend()
{
    return std::make_unique<DemoBackend>();
}

} // namespace bt
