// Мопстуз — общий интерфейс Bluetooth-бэкендов.
// Все бэкенды (BlueZ, Windows, демо) работают в своих потоках, а UI каждый кадр
// забирает потокобезопасные снимки состояния.
#pragma once

#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace bt {

enum class DeviceKind : uint8_t {
    Unknown,
    Keyboard,
    Mouse,
    Gamepad,
    Headphones,
    Speaker,
    Phone,
    Computer,
    Watch,
    Tablet,
    Tv,
    Printer,
    Count
};

// Что сейчас происходит с устройством.
enum class Busy : uint8_t { None, Pairing, Connecting, Disconnecting, Removing };

struct Device {
    std::string id;          // уникальный идентификатор внутри бэкенда (D-Bus путь, WinRT id, ...)
    std::string address;     // "AA:BB:CC:DD:EE:FF"
    std::string name;        // отображаемое имя; пустое — у устройства нет имени
    DeviceKind  kind = DeviceKind::Unknown;
    bool paired     = false;
    bool connected  = false;
    bool trusted    = false;
    bool lowEnergy  = false;
    bool canConnect = true;  // умеет ли бэкенд подключать/отключать именно это устройство
    bool canTrust   = true;  // поддерживается ли флаг «доверять»
    bool hasRssi    = false;
    int  rssi       = 0;     // dBm
    int  battery    = -1;    // 0..100, -1 — неизвестно
    Busy busy       = Busy::None;
    double lastSeen = 0.0;   // секунды (монотонное время), когда устройство последний раз «пахло» рядом
};

struct Adapter {
    bool present        = false;
    bool powered        = false;
    bool discovering    = false;
    bool canTogglePower = true;
    std::string name;
    std::string address;
};

enum class PromptKind : uint8_t {
    None,
    DisplayPasskey,  // показать 6 цифр — их набирают на клавиатуре (типично для клавиатур)
    ConfirmPasskey,  // сравнить 6 цифр на обоих устройствах (телефоны, компьютеры)
    EnterPin,        // ввести PIN (старые устройства, часто 0000)
    EnterPasskey,    // ввести 6 цифр, показанные на устройстве
    Authorize,       // просто подтвердить сопряжение
    DisplayPin       // показать PIN, который нужно ввести на устройстве
};

struct PairingPrompt {
    uint64_t    id = 0;
    PromptKind  kind = PromptKind::None;
    std::string deviceId;
    std::string deviceName;
    DeviceKind  deviceKind = DeviceKind::Unknown;
    uint32_t    passkey = 0;   // для *Passkey
    std::string pin;           // для DisplayPin
    int         entered = -1;  // сколько цифр уже набрано на клавиатуре (если бэкенд знает), иначе -1
};

enum class EventKind : uint8_t { Info, Success, Warning, Error };

struct Event {
    EventKind   kind = EventKind::Info;
    std::string text;
    DeviceKind  deviceKind = DeviceKind::Unknown;
};

// Абстрактный бэкенд. Все методы потокобезопасны и не блокируют UI.
class Backend {
public:
    virtual ~Backend() = default;

    virtual const char* Name() const = 0;   // "BlueZ", "Windows", "Демо"
    virtual bool IsDemo() const { return false; }

    virtual Adapter GetAdapter() = 0;
    virtual std::vector<Device> GetDevices() = 0;
    virtual std::optional<PairingPrompt> GetPrompt() = 0;
    virtual std::vector<Event> PollEvents() = 0;
    virtual std::string StatusLine() { return {}; }   // необязательная строка диагностики

    virtual void SetPowered(bool on) = 0;
    virtual void StartDiscovery() = 0;
    virtual void StopDiscovery() = 0;
    virtual void Pair(const std::string& id) = 0;
    virtual void CancelPairing(const std::string& id) = 0;
    virtual void Connect(const std::string& id) = 0;
    virtual void Disconnect(const std::string& id) = 0;
    virtual void Remove(const std::string& id) = 0;
    virtual void SetTrusted(const std::string& id, bool trusted) = 0;

    // Ответ на запрос сопряжения. input — PIN/цифры для Enter*.
    virtual void RespondPrompt(uint64_t promptId, bool accept, const std::string& input) = 0;

    // Поведение после успешного сопряжения (настраивается в UI).
    void SetAutoTrust(bool v)   { std::lock_guard<std::mutex> lk(m_mutex); m_autoTrust = v; }
    void SetAutoConnect(bool v) { std::lock_guard<std::mutex> lk(m_mutex); m_autoConnect = v; }

protected:
    // Общие хелперы для реализаций.
    void PushEvent(EventKind kind, std::string text, DeviceKind dk = DeviceKind::Unknown) {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_events.push_back(Event{kind, std::move(text), dk});
        while (m_events.size() > 64) m_events.pop_front();
    }
    std::vector<Event> DrainEvents() {
        std::lock_guard<std::mutex> lk(m_mutex);
        std::vector<Event> out(m_events.begin(), m_events.end());
        m_events.clear();
        return out;
    }
    bool AutoTrust()   { std::lock_guard<std::mutex> lk(m_mutex); return m_autoTrust; }
    bool AutoConnect() { std::lock_guard<std::mutex> lk(m_mutex); return m_autoConnect; }

    std::mutex        m_mutex;
    std::deque<Event> m_events;
    bool m_autoTrust   = true;
    bool m_autoConnect = true;
};

// ---- Фабрика ----------------------------------------------------------------

// Пытается создать «настоящий» бэкенд для текущей ОС. Возвращает nullptr и
// заполняет why, если не получилось.
std::unique_ptr<Backend> CreateNativeBackend(std::string& why);
std::unique_ptr<Backend> CreateDemoBackend();
bool HasNativeBackend();   // собран ли вообще настоящий бэкенд для этой платформы

// ---- Полезные функции (DeviceInfo.cpp) ----------------------------------------

const char* KindName(DeviceKind k);          // «Клавиатура», «Наушники», ...
const char* KindNamePlural(DeviceKind k);
DeviceKind  KindFromClassOfDevice(uint32_t cod);
DeviceKind  KindFromAppearance(uint16_t appearance);
DeviceKind  KindFromBlueZIcon(const std::string& icon);
std::string FormatAddress(uint64_t addr);    // 0x112233445566 -> "11:22:33:44:55:66"
double      NowSeconds();                    // монотонные часы
int         SignalLevel(const Device& d);     // 0..4 «лапки» сигнала
std::string BusyText(Busy b);
std::string Quoted(const std::string& name);  // «имя», внутренние «» превращаются в „“

} // namespace bt
