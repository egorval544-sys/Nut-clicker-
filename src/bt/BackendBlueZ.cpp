// Мопстуз — настоящий Bluetooth для Linux: BlueZ через системную шину D-Bus (sd-bus).
//
// Вся работа с D-Bus идёт в одном фоновом потоке. Он:
//   * следит за объектами BlueZ (ObjectManager + PropertiesChanged) и собирает
//     из них снимки адаптера и устройств для UI;
//   * асинхронно выполняет команды UI (поиск, сопряжение, подключение, ...);
//   * держит собственного агента сопряжения org.bluez.Agent1, поэтому коды,
//     PIN и подтверждения показываются прямо в окне мопса;
//   * переживает перезапуск bluetoothd и даже потерю связи с шиной.
//
// UI-поток только кладёт команды в очередь и забирает готовые снимки под мьютексом.
// Отладочный журнал: PUGTOOTH_DEBUG=1 ./pugtooth
#include "Bluetooth.h"

#include <systemd/sd-bus.h>

#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <functional>
#include <iterator>
#include <list>
#include <map>
#include <thread>
#include <vector>

namespace bt {
namespace {

constexpr const char* kService      = "org.bluez";
constexpr const char* kAdapterIface = "org.bluez.Adapter1";
constexpr const char* kDeviceIface  = "org.bluez.Device1";
constexpr const char* kBatteryIface = "org.bluez.Battery1";
constexpr const char* kAgentIface   = "org.bluez.Agent1";
constexpr const char* kPropsIface   = "org.freedesktop.DBus.Properties";
constexpr const char* kAgentPath    = "/org/pugtooth/agent";

constexpr uint64_t kSec = 1000000ull;  // микросекунд в секунде (таймауты sd-bus)

// ---------------------------------------------------------------------------
// Журнал
// ---------------------------------------------------------------------------
bool DebugEnabled()
{
    static const bool on = std::getenv("PUGTOOTH_DEBUG") != nullptr;
    return on;
}

__attribute__((format(printf, 1, 2))) void Log(const char* fmt, ...)
{
    if (!DebugEnabled()) return;
    std::va_list ap;
    va_start(ap, fmt);
    std::fputs("[bluez] ", stderr);
    std::vfprintf(stderr, fmt, ap);
    std::fputc('\n', stderr);
    va_end(ap);
}

uint64_t MonotonicUsec()
{
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return uint64_t(ts.tv_sec) * kSec + uint64_t(ts.tv_nsec) / 1000u;
}

// ---------------------------------------------------------------------------
// Свойства объектов BlueZ
// ---------------------------------------------------------------------------
struct Value {
    bool        isStr = false;
    std::string s;
    int64_t     i = 0;
};
using PropMap = std::map<std::string, Value>;

struct Obj {
    std::map<std::string, PropMap> ifaces;  // только интересные нам интерфейсы
    double lastSeen = 0.0;
};

bool Interesting(const char* iface)
{
    return iface && (!std::strcmp(iface, kAdapterIface) || !std::strcmp(iface, kDeviceIface) ||
                     !std::strcmp(iface, kBatteryIface));
}

const Value* Prop(const Obj& o, const char* iface, const char* name)
{
    const auto it = o.ifaces.find(iface);
    if (it == o.ifaces.end()) return nullptr;
    const auto jt = it->second.find(name);
    return jt == it->second.end() ? nullptr : &jt->second;
}

std::string Str(const Obj& o, const char* iface, const char* name)
{
    const Value* v = Prop(o, iface, name);
    return v && v->isStr ? v->s : std::string();
}

int64_t Int(const Obj& o, const char* iface, const char* name, int64_t def = 0)
{
    const Value* v = Prop(o, iface, name);
    return v && !v->isStr ? v->i : def;
}

bool Bool(const Obj& o, const char* iface, const char* name) { return Int(o, iface, name) != 0; }
bool Has(const Obj& o, const char* iface) { return o.ifaces.count(iface) != 0; }

std::string Basename(const std::string& path)
{
    const size_t p = path.rfind('/');
    return p == std::string::npos ? path : path.substr(p + 1);
}

// ---------------------------------------------------------------------------
// Разбор сообщений D-Bus
// ---------------------------------------------------------------------------

// Читает вариант. Возвращает 1 — значение прочитано, 0 — тип нам не нужен (пропущен), <0 — ошибка.
int ReadVariant(sd_bus_message* m, Value& out)
{
    char type = 0;
    const char* contents = nullptr;
    int r = sd_bus_message_peek_type(m, &type, &contents);
    if (r < 0) return r;
    if (r == 0 || type != SD_BUS_TYPE_VARIANT || !contents) return -EBADMSG;
    const char t = contents[0];
    if (contents[1] != 0 || !t || !std::strchr("sogbynqiuxt", t)) {
        r = sd_bus_message_skip(m, "v");
        return r < 0 ? r : 0;
    }
    r = sd_bus_message_enter_container(m, SD_BUS_TYPE_VARIANT, contents);
    if (r < 0) return r;
    out = Value{};
    switch (t) {
    case 's': case 'o': case 'g': {
        const char* s = nullptr;
        r = sd_bus_message_read_basic(m, t, &s);
        out.isStr = true;
        if (s) out.s = s;
        break;
    }
    case 'b': { int v = 0;      r = sd_bus_message_read_basic(m, t, &v); out.i = v; break; }
    case 'y': { uint8_t v = 0;  r = sd_bus_message_read_basic(m, t, &v); out.i = v; break; }
    case 'n': { int16_t v = 0;  r = sd_bus_message_read_basic(m, t, &v); out.i = v; break; }
    case 'q': { uint16_t v = 0; r = sd_bus_message_read_basic(m, t, &v); out.i = v; break; }
    case 'i': { int32_t v = 0;  r = sd_bus_message_read_basic(m, t, &v); out.i = v; break; }
    case 'u': { uint32_t v = 0; r = sd_bus_message_read_basic(m, t, &v); out.i = v; break; }
    case 'x': { int64_t v = 0;  r = sd_bus_message_read_basic(m, t, &v); out.i = v; break; }
    case 't': { uint64_t v = 0; r = sd_bus_message_read_basic(m, t, &v); out.i = int64_t(v); break; }
    default: break;
    }
    if (r < 0) return r;
    r = sd_bus_message_exit_container(m);
    return r < 0 ? r : 1;
}

// a{sv}
int ReadProps(sd_bus_message* m, PropMap& props)
{
    int r = sd_bus_message_enter_container(m, SD_BUS_TYPE_ARRAY, "{sv}");
    if (r <= 0) return r < 0 ? r : -EBADMSG;
    while ((r = sd_bus_message_enter_container(m, SD_BUS_TYPE_DICT_ENTRY, "sv")) > 0) {
        const char* key = nullptr;
        if ((r = sd_bus_message_read_basic(m, 's', &key)) < 0) return r;
        Value v;
        if ((r = ReadVariant(m, v)) < 0) return r;
        if (r > 0 && key) props[key] = std::move(v);
        if ((r = sd_bus_message_exit_container(m)) < 0) return r;
    }
    if (r < 0) return r;
    return sd_bus_message_exit_container(m);
}

// a{sa{sv}}
int ReadInterfaces(sd_bus_message* m, Obj& o)
{
    int r = sd_bus_message_enter_container(m, SD_BUS_TYPE_ARRAY, "{sa{sv}}");
    if (r <= 0) return r < 0 ? r : -EBADMSG;
    while ((r = sd_bus_message_enter_container(m, SD_BUS_TYPE_DICT_ENTRY, "sa{sv}")) > 0) {
        const char* iface = nullptr;
        if ((r = sd_bus_message_read_basic(m, 's', &iface)) < 0) return r;
        if (Interesting(iface)) r = ReadProps(m, o.ifaces[iface]);
        else r = sd_bus_message_skip(m, "a{sv}");
        if (r < 0) return r;
        if ((r = sd_bus_message_exit_container(m)) < 0) return r;
    }
    if (r < 0) return r;
    return sd_bus_message_exit_container(m);
}

int ReadStrv(sd_bus_message* m, std::vector<std::string>& out)
{
    char** strv = nullptr;
    const int r = sd_bus_message_read_strv(m, &strv);
    if (r < 0) return r;
    if (strv) {
        for (char** p = strv; *p; ++p) {
            out.emplace_back(*p);
            std::free(*p);
        }
        std::free(strv);
    }
    return r;
}

// ---------------------------------------------------------------------------
// Ошибки BlueZ → понятный мопсу русский
// ---------------------------------------------------------------------------
bool Is(const sd_bus_error* e, const char* name) { return sd_bus_error_has_name(e, name) > 0; }
bool Says(const sd_bus_error* e, const char* needle) { return e->message && std::strstr(e->message, needle); }

std::string Raw(const sd_bus_error* e)
{
    if (e->message && *e->message) return e->message;
    return e->name ? e->name : "неизвестная ошибка";
}

// Общие для всех операций причины. Пустая строка — ничего общего не нашлось.
std::string CommonReason(const sd_bus_error* e)
{
    if (Is(e, "org.freedesktop.DBus.Error.ServiceUnknown") || Is(e, "org.freedesktop.DBus.Error.NameHasNoOwner"))
        return "Служба Bluetooth не запущена. Запусти её: sudo systemctl enable --now bluetooth";
    if (Is(e, "org.freedesktop.DBus.Error.AccessDenied") || Is(e, "org.bluez.Error.NotAuthorized") ||
        Is(e, "org.bluez.Error.NotPermitted"))
        return "Мопсу не хватает прав на Bluetooth. Добавь себя в группу bluetooth: sudo usermod -aG bluetooth $USER";
    if (Is(e, "org.bluez.Error.Blocked") || Says(e, "rfkill"))
        return "Bluetooth заблокирован (rfkill). Разблокируй: rfkill unblock bluetooth";
    if (Is(e, "org.bluez.Error.NotReady"))
        return "Bluetooth выключен — сначала разбуди мопса.";
    if (Is(e, "org.freedesktop.DBus.Error.UnknownObject") || Is(e, "org.freedesktop.DBus.Error.UnknownMethod") ||
        Is(e, "org.bluez.Error.DoesNotExist"))
        return "Устройство уже пропало из эфира.";
    return {};
}

bool IsUnreachable(const sd_bus_error* e)
{
    return Is(e, "org.bluez.Error.ConnectionAttemptFailed") || Says(e, "page-timeout") || Says(e, "Page Timeout") ||
           Says(e, "Host is down") || Says(e, "le-connection-abort-by-local") || Says(e, "No route to host") ||
           Says(e, "Connection timed out");
}

std::string PairError(const sd_bus_error* e, const std::string& label)
{
    if (Is(e, "org.bluez.Error.AuthenticationFailed"))
        return "Не вышло подружиться с " + label + ": код не подошёл. Попробуй ещё раз.";
    if (Is(e, "org.bluez.Error.AuthenticationRejected"))
        return label + " отказалось знакомиться.";
    if (Is(e, "org.bluez.Error.AuthenticationTimeout") || Is(e, "org.freedesktop.DBus.Error.NoReply") ||
        Is(e, "org.freedesktop.DBus.Error.Timeout"))
        return "Время на знакомство с " + label + " вышло.";
    if (IsUnreachable(e))
        return label + " не отвечает. Включи на нём режим сопряжения и поднеси поближе.";
    std::string c = CommonReason(e);
    if (!c.empty()) return c;
    return "Не вышло подружиться с " + label + ": " + Raw(e);
}

std::string ConnectError(const sd_bus_error* e, const std::string& label, DeviceKind dk)
{
    if (Says(e, "profile-unavailable") || Says(e, "create-socket")) {
        if (dk == DeviceKind::Headphones || dk == DeviceKind::Speaker)
            return "Чтобы подключить " + label + ", нужен PipeWire или PulseAudio с поддержкой Bluetooth.";
        return label + " не умеет работать с этим компьютером: нет подходящих профилей.";
    }
    if (IsUnreachable(e) || Is(e, "org.freedesktop.DBus.Error.NoReply"))
        return "Не дозвался " + label + ": оно далеко или выключено.";
    if (Says(e, "refused") || Says(e, "aborted-by-remote") || Says(e, "Connection reset"))
        return label + " отказалось подключаться — может, оно занято другим компьютером?";
    std::string c = CommonReason(e);
    if (!c.empty()) return c;
    return "Не получилось подключить " + label + ": " + Raw(e);
}

// ---------------------------------------------------------------------------
// Команды из UI и асинхронные вызовы
// ---------------------------------------------------------------------------
enum class CmdKind : uint8_t { Power, StartScan, StopScan, Pair, CancelPair, Connect, Disconnect, Remove, Trust, Respond };

struct Cmd {
    CmdKind     kind = CmdKind::StartScan;
    std::string path;
    bool        flag = false;
    uint64_t    promptId = 0;
    std::string input;
};

enum class CallKind : uint8_t {
    Objects, RegisterAgent, Power, StartScan, StopScan, Pair, CancelPair, Connect, AutoConnect, Disconnect, Remove,
    Trust, AutoTrust
};

class BlueZBackend;

struct PendingCall {
    BlueZBackend* self = nullptr;
    CallKind      kind = CallKind::Objects;
    std::string   path;    // объект, к которому относится операция
    std::string   label;   // «имя» устройства на момент вызова (устройство может исчезнуть)
    DeviceKind    dk = DeviceKind::Unknown;
    bool          flag = false;
    sd_bus_slot*  slot = nullptr;
};

// Запрос агента, на который BlueZ ждёт ответа (PIN, подтверждение, ...).
struct AgentRequest {
    sd_bus_message* msg = nullptr;
    PromptKind      kind = PromptKind::None;
    uint64_t        promptId = 0;
    std::string     path;
};

// ---------------------------------------------------------------------------
// Бэкенд
// ---------------------------------------------------------------------------
class BlueZBackend final : public Backend {
public:
    explicit BlueZBackend(sd_bus* bus)
        : m_bus(bus)
    {
        m_wakeFd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        m_status = "Спрашиваю BlueZ, что тут есть…";
        m_thread = std::thread([this] { Run(); });
    }

    ~BlueZBackend() override
    {
        m_quit = true;
        Wake();
        if (m_thread.joinable()) m_thread.join();
        if (m_wakeFd >= 0) close(m_wakeFd);
    }

    const char* Name() const override { return "BlueZ"; }

    Adapter GetAdapter() override
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        return m_viewAdapter;
    }

    std::vector<Device> GetDevices() override
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        return m_viewDevices;
    }

    std::optional<PairingPrompt> GetPrompt() override
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        return m_prompt;
    }

    std::vector<Event> PollEvents() override { return DrainEvents(); }

    std::string StatusLine() override
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        return m_status;
    }

    void SetPowered(bool on) override                          { Post(CmdKind::Power, {}, on); }
    void StartDiscovery() override                              { Post(CmdKind::StartScan); }
    void StopDiscovery() override                               { Post(CmdKind::StopScan); }
    void Pair(const std::string& id) override                   { Post(CmdKind::Pair, id); }
    void CancelPairing(const std::string& id) override          { Post(CmdKind::CancelPair, id); }
    void Connect(const std::string& id) override                { Post(CmdKind::Connect, id); }
    void Disconnect(const std::string& id) override             { Post(CmdKind::Disconnect, id); }
    void Remove(const std::string& id) override                 { Post(CmdKind::Remove, id); }
    void SetTrusted(const std::string& id, bool trusted) override { Post(CmdKind::Trust, id, trusted); }

    void RespondPrompt(uint64_t promptId, bool accept, const std::string& input) override
    {
        Cmd c;
        c.kind = CmdKind::Respond;
        c.promptId = promptId;
        c.flag = accept;
        c.input = input;
        Post(std::move(c));
    }

private:
    // ---- Очередь команд ---------------------------------------------------
    void Post(CmdKind kind, std::string path = {}, bool flag = false)
    {
        Cmd c;
        c.kind = kind;
        c.path = std::move(path);
        c.flag = flag;
        Post(std::move(c));
    }

    void Post(Cmd c)
    {
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            m_cmds.push_back(std::move(c));
        }
        Wake();
    }

    void Wake()
    {
        if (m_wakeFd < 0) return;
        const uint64_t one = 1;
        const ssize_t n = write(m_wakeFd, &one, sizeof(one));
        (void)n;
    }

    void DrainWake()
    {
        uint64_t v = 0;
        while (m_wakeFd >= 0 && read(m_wakeFd, &v, sizeof(v)) > 0) {}
    }

    std::vector<Cmd> TakeCommands()
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        std::vector<Cmd> out(std::make_move_iterator(m_cmds.begin()), std::make_move_iterator(m_cmds.end()));
        m_cmds.clear();
        return out;
    }

    // ---- Главный цикл -----------------------------------------------------
    void Run()
    {
        if (m_bus && !SetupBus()) {
            CloseBus(false);
            m_retryAt = NowSeconds() + 2.0;
        }
        while (!m_quit) {
            if (!m_bus) {
                if (NowSeconds() >= m_retryAt) TryConnect();
                if (!m_bus) {
                    TakeCommands();  // без шины выполнять нечего
                    if (m_dirty) RebuildViews();
                    WaitIdle(500);
                    continue;
                }
            }
            if (!Pump()) continue;
            for (Cmd& c : TakeCommands()) Execute(c);
            if (m_dirty) RebuildViews();
            WaitBus();
        }
        if (m_bus) CloseBus(true);
    }

    // Разбирает всё, что пришло по шине. false — связь с шиной потеряна.
    bool Pump()
    {
        for (int guard = 0; guard < 4096 && m_bus; ++guard) {
            const int r = sd_bus_process(m_bus, nullptr);
            if (r < 0) {
                Log("sd_bus_process: %s", std::strerror(-r));
                LoseBus();
                return false;
            }
            if (r == 0) break;
        }
        return m_bus != nullptr;
    }

    void WaitBus()
    {
        const int fd = sd_bus_get_fd(m_bus);
        const int events = sd_bus_get_events(m_bus);
        if (fd < 0 || events < 0) {
            LoseBus();
            return;
        }
        pollfd fds[2];
        int n = 0;
        fds[n++] = pollfd{fd, short(events), 0};
        if (m_wakeFd >= 0) fds[n++] = pollfd{m_wakeFd, POLLIN, 0};

        int timeoutMs = 1000;
        uint64_t until = 0;
        if (sd_bus_get_timeout(m_bus, &until) >= 0 && until != UINT64_MAX) {
            const uint64_t now = MonotonicUsec();
            const uint64_t left = until > now ? until - now : 0;
            timeoutMs = int(std::min<uint64_t>(uint64_t(timeoutMs), (left + 999) / 1000));
        }
        const int r = poll(fds, nfds_t(n), timeoutMs);
        if (r > 0 && n > 1 && (fds[1].revents & POLLIN)) DrainWake();
    }

    void WaitIdle(int ms)
    {
        if (m_wakeFd < 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(ms));
            return;
        }
        pollfd p{m_wakeFd, POLLIN, 0};
        if (poll(&p, 1, ms) > 0) DrainWake();
    }

    // ---- Подключение к шине -----------------------------------------------
    void TryConnect()
    {
        sd_bus* bus = nullptr;
        const int r = sd_bus_open_system(&bus);
        if (r < 0) {
            Log("sd_bus_open_system: %s", std::strerror(-r));
            m_retryAt = NowSeconds() + 3.0;
            return;
        }
        m_bus = bus;
        if (!SetupBus()) {
            CloseBus(false);
            m_retryAt = NowSeconds() + 3.0;
            return;
        }
        if (m_lostBus) {
            m_lostBus = false;
            PushEvent(EventKind::Success, "Связь с системной шиной вернулась. Мопс снова на посту!");
        }
    }

    bool SetupBus()
    {
        struct MatchSpec { const char* rule; sd_bus_message_handler_t fn; };
        static const MatchSpec kMatches[] = {
            {"type='signal',sender='org.bluez',interface='org.freedesktop.DBus.ObjectManager',member='InterfacesAdded'",
             &BlueZBackend::OnInterfacesAdded},
            {"type='signal',sender='org.bluez',interface='org.freedesktop.DBus.ObjectManager',member='InterfacesRemoved'",
             &BlueZBackend::OnInterfacesRemoved},
            {"type='signal',sender='org.bluez',interface='org.freedesktop.DBus.Properties',member='PropertiesChanged',"
             "path_namespace='/org/bluez'",
             &BlueZBackend::OnPropertiesChanged},
            {"type='signal',sender='org.freedesktop.DBus',path='/org/freedesktop/DBus',interface='org.freedesktop.DBus',"
             "member='NameOwnerChanged',arg0='org.bluez'",
             &BlueZBackend::OnNameOwnerChanged},
        };
        for (const MatchSpec& spec : kMatches) {
            sd_bus_slot* slot = nullptr;
            const int r = sd_bus_add_match(m_bus, &slot, spec.rule, spec.fn, this);
            if (r < 0) {
                Log("AddMatch: %s", std::strerror(-r));
                return false;
            }
            m_slots.push_back(slot);
        }

        sd_bus_slot* slot = nullptr;
        int r = sd_bus_add_object(m_bus, &slot, kAgentPath, &BlueZBackend::OnAgentMessage, this);
        if (r < 0) {
            Log("add_object: %s", std::strerror(-r));
            return false;
        }
        m_slots.push_back(slot);

        // Кто сейчас владеет именем org.bluez? Сам bluetoothd при этом не запускаем.
        sd_bus_error err = SD_BUS_ERROR_NULL;
        sd_bus_message* reply = nullptr;
        r = sd_bus_call_method(m_bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                               "GetNameOwner", &err, &reply, "s", kService);
        bool ok = true;
        if (r >= 0) {
            const char* owner = nullptr;
            if (sd_bus_message_read(reply, "s", &owner) >= 0 && owner && *owner) BlueZAppeared(owner, false);
        } else if (sd_bus_error_is_set(&err)) {
            Log("org.bluez пока нет на шине: %s", Raw(&err).c_str());  // служба не запущена — это не авария
        } else {
            Log("GetNameOwner: %s", std::strerror(-r));
            ok = false;  // сломалась сама связь
        }
        sd_bus_error_free(&err);
        sd_bus_message_unref(reply);
        MarkDirty();
        return ok;
    }

    void CloseBus(bool graceful)
    {
        CancelCalls();
        if (m_req) {
            if (graceful && m_bus) sd_bus_reply_method_errorf(m_req->msg, "org.bluez.Error.Canceled", "Agent is closing");
            DropRequest();
        }
        for (sd_bus_slot* s : m_slots) sd_bus_slot_unref(s);
        m_slots.clear();
        if (m_bus) {
            if (graceful) sd_bus_flush(m_bus);
            sd_bus_close(m_bus);
            sd_bus_unref(m_bus);
            m_bus = nullptr;
        }
        m_bluezOwner.clear();
        m_objs.clear();
        m_busy.clear();
        m_ready = false;
        m_agentRegistered = false;
        ClearPrompt({});
        MarkDirty();
    }

    void LoseBus()
    {
        CloseBus(false);
        m_retryAt = NowSeconds() + 2.0;
        if (!m_lostBus) {
            m_lostBus = true;
            PushEvent(EventKind::Warning, "Связь с системной шиной D-Bus потеряна. Мопс пробует переподключиться…");
        }
    }

    // ---- Служба BlueZ появилась / пропала ---------------------------------
    void BlueZAppeared(const std::string& owner, bool announce)
    {
        Log("org.bluez = %s", owner.c_str());
        m_bluezOwner = owner;
        m_ready = false;
        m_agentRegistered = false;
        m_agentError.clear();
        Send(CallKind::RegisterAgent, {}, "/org/bluez", "org.bluez.AgentManager1", "RegisterAgent", 0,
             [](sd_bus_message* m) { return sd_bus_message_append(m, "os", kAgentPath, "KeyboardDisplay"); });
        Send(CallKind::Objects, {}, "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", 0);
        if (announce) PushEvent(EventKind::Info, "Служба Bluetooth запустилась — мопс навострил уши.");
        MarkDirty();
    }

    void BlueZGone(bool announce)
    {
        const bool had = !m_bluezOwner.empty();
        m_bluezOwner.clear();
        m_ready = false;
        m_agentRegistered = false;
        CancelCalls();
        DropRequest();
        ClearPrompt({});
        m_objs.clear();
        m_busy.clear();
        MarkDirty();
        if (had && announce) PushEvent(EventKind::Warning, "Служба Bluetooth остановилась. Мопс ждёт, когда она вернётся.");
    }

    bool FromBlueZ(sd_bus_message* m) const
    {
        const char* sender = sd_bus_message_get_sender(m);
        return sender && !m_bluezOwner.empty() && m_bluezOwner == sender;
    }

    // ---- Асинхронные вызовы BlueZ -----------------------------------------
    using Appender = std::function<int(sd_bus_message*)>;

    PendingCall* Send(CallKind kind, const std::string& target, const char* path, const char* iface,
                      const char* member, uint64_t timeoutUsec, const Appender& append = {})
    {
        if (!m_bus) return nullptr;
        sd_bus_message* msg = nullptr;
        int r = sd_bus_message_new_method_call(m_bus, &msg, kService, path, iface, member);
        if (r >= 0 && append) r = append(msg);
        PendingCall* pc = nullptr;
        if (r >= 0) {
            m_calls.emplace_back();
            pc = &m_calls.back();
            pc->self = this;
            pc->kind = kind;
            pc->path = target;
            if (const Obj* o = FindObj(target)) {
                pc->label = Label(*o);
                pc->dk = KindOf(*o);
            }
            r = sd_bus_call_async(m_bus, &pc->slot, msg, &BlueZBackend::OnReply, pc, timeoutUsec);
            if (r < 0) {
                m_calls.pop_back();
                pc = nullptr;
            }
        }
        sd_bus_message_unref(msg);
        if (r < 0) Log("%s.%s(%s): %s", iface, member, path, std::strerror(-r));
        return pc;
    }

    PendingCall* SetProperty(CallKind kind, const std::string& path, const char* iface, const char* prop, bool value)
    {
        return Send(kind, path, path.c_str(), kPropsIface, "Set", 0, [=](sd_bus_message* m) {
            return sd_bus_message_append(m, "ssv", iface, prop, "b", int(value));
        });
    }

    void CancelCalls()
    {
        for (PendingCall& pc : m_calls) sd_bus_slot_unref(pc.slot);
        m_calls.clear();
    }

    void FinishCall(PendingCall* pc)
    {
        for (auto it = m_calls.begin(); it != m_calls.end(); ++it) {
            if (&*it != pc) continue;
            sd_bus_slot_unref(it->slot);
            m_calls.erase(it);
            return;
        }
    }

    static int OnReply(sd_bus_message* m, void* userdata, sd_bus_error*)
    {
        auto* pc = static_cast<PendingCall*>(userdata);
        BlueZBackend* self = pc->self;
        self->HandleReply(*pc, m);
        self->FinishCall(pc);
        return 1;
    }

    std::string LabelOf(const PendingCall& pc) const
    {
        if (const Obj* o = FindObj(pc.path)) return Label(*o);
        return pc.label.empty() ? Quoted("устройство") : pc.label;
    }

    void HandleReply(PendingCall& pc, sd_bus_message* m)
    {
        const sd_bus_error* e = sd_bus_message_get_error(m);
        if (e && (!m_bus || sd_bus_is_open(m_bus) <= 0)) return;  // соединение закрывается — молчим
        if (e) Log("ответ с ошибкой (%d) для %s: %s: %s", int(pc.kind), pc.path.c_str(), e->name ? e->name : "",
                   e->message ? e->message : "");
        const std::string label = LabelOf(pc);
        Obj* dev = FindDev(pc.path);

        switch (pc.kind) {
        case CallKind::Objects:
            if (e) {
                m_loadError = Raw(e);
                MarkDirty();
                break;
            }
            m_loadError.clear();
            ParseObjects(m);
            break;

        case CallKind::RegisterAgent:
            if (!e || Is(e, "org.bluez.Error.AlreadyExists")) {
                m_agentRegistered = true;
                m_agentError.clear();
            } else {
                m_agentError = Raw(e);
            }
            MarkDirty();
            break;

        case CallKind::Power:
            if (e) {
                std::string c = CommonReason(e);
                PushEvent(EventKind::Error, c.empty() ? "Не получилось переключить Bluetooth: " + Raw(e) : c);
            }
            break;

        case CallKind::StartScan:
            if (e && !Is(e, "org.bluez.Error.InProgress")) {
                std::string c = CommonReason(e);
                PushEvent(EventKind::Error, c.empty() ? "Мопс не смог начать поиск: " + Raw(e) : c);
            }
            break;

        case CallKind::StopScan:
        case CallKind::CancelPair:
        case CallKind::AutoTrust:
            break;  // ошибки тут не важны человеку (например, «поиск запущен не нами»)

        case CallKind::Pair:
            m_busy.erase(pc.path);
            MarkDirty();
            if (m_req && m_req->path == pc.path) DropRequest();
            ClearPrompt(pc.path);
            if (!e || Is(e, "org.bluez.Error.AlreadyExists")) {
                PushEvent(EventKind::Success, label + " теперь дружит с мопсом!", pc.dk);
                if (dev && AutoTrust() && !Bool(*dev, kDeviceIface, "Trusted")) {
                    SetProperty(CallKind::AutoTrust, pc.path, kDeviceIface, "Trusted", true);
                    dev->ifaces[kDeviceIface]["Trusted"].i = 1;
                }
                // Сразу подключаем профили (для классических устройств после сопряжения
                // поднят только канал, а клавиатура/наушники ещё не работают).
                if (dev && AutoConnect() &&
                    Send(CallKind::AutoConnect, pc.path, pc.path.c_str(), kDeviceIface, "Connect", 60 * kSec))
                    m_busy[pc.path] = Busy::Connecting;
            } else if (Is(e, "org.bluez.Error.InProgress")) {
                // уже знакомимся — ответ придёт на первый вызов
            } else if (Is(e, "org.bluez.Error.AuthenticationCanceled")) {
                PushEvent(EventKind::Info, "Знакомство с " + label + " отменено. Мопс не обиделся.", pc.dk);
            } else {
                PushEvent(EventKind::Error, PairError(e, label), pc.dk);
            }
            break;

        case CallKind::Connect:
        case CallKind::AutoConnect:
            m_busy.erase(pc.path);
            MarkDirty();
            if (!e || Is(e, "org.bluez.Error.AlreadyConnected")) {
                PushEvent(EventKind::Success, label + " подключено. Гав!", pc.dk);
            } else if (Is(e, "org.bluez.Error.InProgress")) {
                // кто-то уже подключает
            } else if (pc.kind == CallKind::AutoConnect && (Says(e, "profile-unavailable") || Says(e, "create-socket")) &&
                       pc.dk != DeviceKind::Headphones && pc.dk != DeviceKind::Speaker) {
                PushEvent(EventKind::Info, label + " сопряжено, но подключать к нему нечего — с телефонами так бывает.", pc.dk);
            } else {
                PushEvent(EventKind::Error, ConnectError(e, label, pc.dk), pc.dk);
            }
            break;

        case CallKind::Disconnect:
            m_busy.erase(pc.path);
            MarkDirty();
            if (!e || Is(e, "org.bluez.Error.NotConnected")) {
                PushEvent(EventKind::Info, label + " отключено.", pc.dk);
            } else {
                std::string c = CommonReason(e);
                PushEvent(EventKind::Error, c.empty() ? "Не получилось отключить " + label + ": " + Raw(e) : c, pc.dk);
            }
            break;

        case CallKind::Remove:
            m_busy.erase(pc.path);
            MarkDirty();
            if (!e || Is(e, "org.bluez.Error.DoesNotExist")) {
                PushEvent(EventKind::Info, label + " забыто. Мопс немного грустит.", pc.dk);
            } else {
                std::string c = CommonReason(e);
                PushEvent(EventKind::Error, c.empty() ? "Не получилось забыть " + label + ": " + Raw(e) : c, pc.dk);
            }
            break;

        case CallKind::Trust:
            if (e) {
                if (dev) {
                    dev->ifaces[kDeviceIface]["Trusted"].i = pc.flag ? 0 : 1;  // откатываем оптимистичное значение
                    MarkDirty();
                }
                std::string c = CommonReason(e);
                PushEvent(EventKind::Error, c.empty() ? "Не получилось изменить доверие к " + label + ": " + Raw(e) : c, pc.dk);
            }
            break;
        }
    }

    // ---- Выполнение команд UI ---------------------------------------------
    void Execute(Cmd& c)
    {
        const std::string adapter = AdapterPath();
        switch (c.kind) {
        case CmdKind::Power:
            if (adapter.empty()) return;
            if (!c.flag) m_quietUntil = NowSeconds() + 4.0;  // не сыпем «отключилось» при выключении
            SetProperty(CallKind::Power, adapter, kAdapterIface, "Powered", c.flag);
            break;

        case CmdKind::StartScan:
            if (adapter.empty()) return;
            Send(CallKind::StartScan, adapter, adapter.c_str(), kAdapterIface, "StartDiscovery", 0);
            break;

        case CmdKind::StopScan:
            if (adapter.empty()) return;
            Send(CallKind::StopScan, adapter, adapter.c_str(), kAdapterIface, "StopDiscovery", 0);
            break;

        case CmdKind::Pair:
            if (!FindDev(c.path) || m_busy.count(c.path)) return;
            if (Send(CallKind::Pair, c.path, c.path.c_str(), kDeviceIface, "Pair", 120 * kSec)) {
                m_busy[c.path] = Busy::Pairing;
                MarkDirty();
            }
            break;

        case CmdKind::CancelPair:
            if (m_req && m_req->path == c.path) {
                sd_bus_reply_method_errorf(m_req->msg, "org.bluez.Error.Canceled", "Canceled by user");
                DropRequest();
            }
            ClearPrompt(c.path);
            Send(CallKind::CancelPair, c.path, c.path.c_str(), kDeviceIface, "CancelPairing", 0);
            break;

        case CmdKind::Connect:
            if (!FindDev(c.path) || m_busy.count(c.path)) return;
            if (Send(CallKind::Connect, c.path, c.path.c_str(), kDeviceIface, "Connect", 60 * kSec)) {
                m_busy[c.path] = Busy::Connecting;
                MarkDirty();
            }
            break;

        case CmdKind::Disconnect:
            if (!FindDev(c.path) || m_busy.count(c.path)) return;
            if (Send(CallKind::Disconnect, c.path, c.path.c_str(), kDeviceIface, "Disconnect", 30 * kSec)) {
                m_busy[c.path] = Busy::Disconnecting;
                MarkDirty();
            }
            break;

        case CmdKind::Remove: {
            const Obj* o = FindDev(c.path);
            if (!o) return;
            std::string owner = Str(*o, kDeviceIface, "Adapter");
            if (owner.empty()) owner = adapter;
            if (owner.empty()) return;
            const std::string devPath = c.path;
            if (Send(CallKind::Remove, c.path, owner.c_str(), kAdapterIface, "RemoveDevice", 30 * kSec,
                     [&devPath](sd_bus_message* m) { return sd_bus_message_append(m, "o", devPath.c_str()); })) {
                m_busy[c.path] = Busy::Removing;
                MarkDirty();
            }
            break;
        }

        case CmdKind::Trust: {
            Obj* o = FindDev(c.path);
            if (!o) return;
            if (PendingCall* pc = SetProperty(CallKind::Trust, c.path, kDeviceIface, "Trusted", c.flag)) {
                pc->flag = c.flag;
                o->ifaces[kDeviceIface]["Trusted"].i = c.flag ? 1 : 0;  // переключатель не должен «прыгать» назад
                MarkDirty();
            }
            break;
        }

        case CmdKind::Respond:
            Respond(c.promptId, c.flag, c.input);
            break;
        }
    }

    // ---- Агент сопряжения (org.bluez.Agent1) -----------------------------
    static int OnAgentMessage(sd_bus_message* m, void* userdata, sd_bus_error*)
    {
        return static_cast<BlueZBackend*>(userdata)->HandleAgent(m);
    }

    int HandleAgent(sd_bus_message* m)
    {
        if (!sd_bus_message_is_method_call(m, kAgentIface, nullptr)) return 0;  // остальное — дело sd-bus
        if (!FromBlueZ(m)) {
            sd_bus_reply_method_errorf(m, "org.bluez.Error.Rejected", "Only BlueZ may talk to this agent");
            return 1;
        }
        const std::string member = sd_bus_message_get_member(m) ? sd_bus_message_get_member(m) : "";
        Log("агент: %s", member.c_str());
        const char* dev = nullptr;
        const char* text = nullptr;
        uint32_t passkey = 0;
        uint16_t entered = 0;
        int r = 0;

        if (member == "Release") {
            m_agentRegistered = false;
            MarkDirty();
            sd_bus_reply_method_return(m, nullptr);
            return 1;
        }
        if (member == "Cancel") {
            DropRequest();  // BlueZ уже сдался — отвечать на старый запрос не нужно
            ClearPrompt({});
            sd_bus_reply_method_return(m, nullptr);
            return 1;
        }
        if (member == "RequestPinCode" || member == "RequestPasskey" || member == "RequestAuthorization") {
            if ((r = sd_bus_message_read(m, "o", &dev)) < 0) return BadArgs(m);
            const PromptKind kind = member == "RequestPinCode" ? PromptKind::EnterPin
                                  : member == "RequestPasskey" ? PromptKind::EnterPasskey
                                                               : PromptKind::Authorize;
            Defer(m, kind, dev, 0);
            return 1;
        }
        if (member == "RequestConfirmation") {
            if ((r = sd_bus_message_read(m, "ou", &dev, &passkey)) < 0) return BadArgs(m);
            Defer(m, PromptKind::ConfirmPasskey, dev, passkey);
            return 1;
        }
        if (member == "DisplayPinCode") {
            if ((r = sd_bus_message_read(m, "os", &dev, &text)) < 0) return BadArgs(m);
            ShowPrompt(PromptKind::DisplayPin, dev, 0, text ? text : "", -1);
            sd_bus_reply_method_return(m, nullptr);
            return 1;
        }
        if (member == "DisplayPasskey") {
            if ((r = sd_bus_message_read(m, "ouq", &dev, &passkey, &entered)) < 0) return BadArgs(m);
            bool updated = false;
            {
                std::lock_guard<std::mutex> lk(m_mutex);
                if (m_prompt && m_prompt->kind == PromptKind::DisplayPasskey && m_prompt->deviceId == dev &&
                    m_prompt->passkey == passkey) {
                    m_prompt->entered = entered;  // человек набирает цифры на клавиатуре
                    updated = true;
                }
            }
            if (!updated) ShowPrompt(PromptKind::DisplayPasskey, dev, passkey, {}, entered);
            sd_bus_reply_method_return(m, nullptr);
            return 1;
        }
        if (member == "AuthorizeService") {
            if ((r = sd_bus_message_read(m, "os", &dev, &text)) < 0) return BadArgs(m);
            const Obj* o = FindDev(dev);
            if (o && Bool(*o, kDeviceIface, "Paired"))
                sd_bus_reply_method_return(m, nullptr);
            else
                sd_bus_reply_method_errorf(m, "org.bluez.Error.Rejected", "Unknown device");
            return 1;
        }
        return 0;
    }

    static int BadArgs(sd_bus_message* m)
    {
        sd_bus_reply_method_errorf(m, "org.freedesktop.DBus.Error.InvalidArgs", "Bad arguments");
        return 1;
    }

    void Defer(sd_bus_message* m, PromptKind kind, const char* dev, uint32_t passkey)
    {
        if (m_req) {  // одновременно ждём только один ответ
            sd_bus_reply_method_errorf(m_req->msg, "org.bluez.Error.Canceled", "Superseded");
            DropRequest();
        }
        AgentRequest req;
        req.msg = sd_bus_message_ref(m);
        req.kind = kind;
        req.path = dev ? dev : "";
        req.promptId = ShowPrompt(kind, req.path, passkey, {}, -1);
        m_req = std::move(req);
    }

    void DropRequest()
    {
        if (!m_req) return;
        sd_bus_message_unref(m_req->msg);
        m_req.reset();
    }

    static bool ValidPasskey(const std::string& s, uint32_t& out)
    {
        if (s.empty() || s.size() > 6) return false;
        uint32_t v = 0;
        for (char ch : s) {
            if (ch < '0' || ch > '9') return false;
            v = v * 10 + uint32_t(ch - '0');
        }
        out = v;
        return true;
    }

    void Respond(uint64_t promptId, bool accept, const std::string& input)
    {
        if (m_req && m_req->promptId == promptId) {
            sd_bus_message* msg = m_req->msg;
            uint32_t passkey = 0;
            int r = 0;
            if (!accept) {
                r = sd_bus_reply_method_errorf(msg, "org.bluez.Error.Rejected", "Rejected by user");
            } else if (m_req->kind == PromptKind::EnterPin) {
                if (input.empty() || input.size() > 16)
                    r = sd_bus_reply_method_errorf(msg, "org.bluez.Error.Rejected", "Bad PIN");
                else
                    r = sd_bus_reply_method_return(msg, "s", input.c_str());
            } else if (m_req->kind == PromptKind::EnterPasskey) {
                if (!ValidPasskey(input, passkey))
                    r = sd_bus_reply_method_errorf(msg, "org.bluez.Error.Rejected", "Bad passkey");
                else
                    r = sd_bus_reply_method_return(msg, "u", passkey);
            } else {
                r = sd_bus_reply_method_return(msg, nullptr);
            }
            if (r < 0) Log("ответ агента: %s", std::strerror(-r));
            DropRequest();
            ClearPromptId(promptId);
            return;
        }

        // Показ кода (DisplayPasskey/DisplayPin): «Отмена» прерывает знакомство.
        std::string device;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            if (!m_prompt || m_prompt->id != promptId) return;
            device = m_prompt->deviceId;
            m_prompt.reset();
        }
        if (!accept && !device.empty())
            Send(CallKind::CancelPair, device, device.c_str(), kDeviceIface, "CancelPairing", 0);
    }

    uint64_t ShowPrompt(PromptKind kind, const std::string& path, uint32_t passkey, const std::string& pin, int entered)
    {
        PairingPrompt p;
        p.id = ++m_promptCounter;
        p.kind = kind;
        p.deviceId = path;
        p.passkey = passkey;
        p.pin = pin;
        p.entered = entered;
        if (const Obj* o = FindObj(path)) {
            p.deviceName = NameOrAddress(*o);
            p.deviceKind = KindOf(*o);
        } else {
            p.deviceName = "Устройство";
        }
        std::lock_guard<std::mutex> lk(m_mutex);
        m_prompt = p;
        return p.id;
    }

    void ClearPrompt(const std::string& path)
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        if (m_prompt && (path.empty() || m_prompt->deviceId == path)) m_prompt.reset();
    }

    void ClearPromptId(uint64_t id)
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        if (m_prompt && m_prompt->id == id) m_prompt.reset();
    }

    // ---- Сигналы BlueZ ----------------------------------------------------
    static int OnInterfacesAdded(sd_bus_message* m, void* ud, sd_bus_error*)
    {
        static_cast<BlueZBackend*>(ud)->HandleInterfacesAdded(m);
        return 0;
    }
    static int OnInterfacesRemoved(sd_bus_message* m, void* ud, sd_bus_error*)
    {
        static_cast<BlueZBackend*>(ud)->HandleInterfacesRemoved(m);
        return 0;
    }
    static int OnPropertiesChanged(sd_bus_message* m, void* ud, sd_bus_error*)
    {
        static_cast<BlueZBackend*>(ud)->HandlePropertiesChanged(m);
        return 0;
    }
    static int OnNameOwnerChanged(sd_bus_message* m, void* ud, sd_bus_error*)
    {
        static_cast<BlueZBackend*>(ud)->HandleNameOwnerChanged(m);
        return 0;
    }

    void ParseObjects(sd_bus_message* m)
    {
        std::map<std::string, Obj> objs;
        const double now = NowSeconds();
        int r = sd_bus_message_enter_container(m, SD_BUS_TYPE_ARRAY, "{oa{sa{sv}}}");
        if (r > 0) {
            while ((r = sd_bus_message_enter_container(m, SD_BUS_TYPE_DICT_ENTRY, "oa{sa{sv}}")) > 0) {
                const char* path = nullptr;
                if ((r = sd_bus_message_read_basic(m, 'o', &path)) < 0) break;
                Obj o;
                if ((r = ReadInterfaces(m, o)) < 0) break;
                if (!o.ifaces.empty() && path) {
                    if (Prop(o, kDeviceIface, "RSSI")) o.lastSeen = now;
                    objs.emplace(path, std::move(o));
                }
                if ((r = sd_bus_message_exit_container(m)) < 0) break;
            }
        }
        if (r < 0) Log("GetManagedObjects: разбор не удался: %s", std::strerror(-r));
        m_objs.swap(objs);
        m_ready = true;
        Log("BlueZ: %zu объектов, адаптер: %s", m_objs.size(), AdapterPath().c_str());
        MarkDirty();
    }

    void HandleInterfacesAdded(sd_bus_message* m)
    {
        // Пока не пришёл ответ GetManagedObjects, сигналы не нужны: ответ их уже учтёт.
        if (!FromBlueZ(m) || !m_ready) return;
        const char* path = nullptr;
        if (sd_bus_message_read_basic(m, 'o', &path) < 0 || !path) return;
        Obj fresh;
        if (ReadInterfaces(m, fresh) < 0 || fresh.ifaces.empty()) return;
        const bool hadAdapter = !AdapterPath().empty();
        Obj& o = m_objs[path];
        for (auto& kv : fresh.ifaces) o.ifaces[kv.first] = std::move(kv.second);
        if (Prop(o, kDeviceIface, "RSSI")) o.lastSeen = NowSeconds();
        if (!hadAdapter && !AdapterPath().empty())
            PushEvent(EventKind::Success, "Мопс нашёл Bluetooth-адаптер!");
        MarkDirty();
    }

    void HandleInterfacesRemoved(sd_bus_message* m)
    {
        if (!FromBlueZ(m) || !m_ready) return;
        const char* path = nullptr;
        if (sd_bus_message_read_basic(m, 'o', &path) < 0 || !path) return;
        std::vector<std::string> ifaces;
        if (ReadStrv(m, ifaces) < 0) return;
        const auto it = m_objs.find(path);
        if (it == m_objs.end()) return;
        const std::string adapterBefore = AdapterPath();
        for (const std::string& i : ifaces) it->second.ifaces.erase(i);
        if (it->second.ifaces.empty()) {
            m_objs.erase(it);
            m_busy.erase(path);
            ClearPrompt(path);
        }
        if (!adapterBefore.empty() && AdapterPath().empty())
            PushEvent(EventKind::Warning, "Bluetooth-адаптер пропал. Мопс в растерянности.");
        MarkDirty();
    }

    void HandlePropertiesChanged(sd_bus_message* m)
    {
        if (!FromBlueZ(m) || !m_ready) return;
        const char* path = sd_bus_message_get_path(m);
        const char* iface = nullptr;
        if (!path || sd_bus_message_read_basic(m, 's', &iface) < 0 || !Interesting(iface)) return;
        PropMap changed;
        if (ReadProps(m, changed) < 0) return;
        std::vector<std::string> invalidated;
        ReadStrv(m, invalidated);

        const auto it = m_objs.find(path);
        if (it == m_objs.end()) return;
        Obj& o = it->second;
        const bool isDevice = !std::strcmp(iface, kDeviceIface);
        const bool isAdapter = !std::strcmp(iface, kAdapterIface);
        const bool paired0 = Bool(o, kDeviceIface, "Paired");
        const bool connected0 = Bool(o, kDeviceIface, "Connected");
        const bool powered0 = Bool(o, kAdapterIface, "Powered");
        const bool sawRssi = changed.count("RSSI") != 0;

        PropMap& props = o.ifaces[iface];
        for (auto& kv : changed) props[kv.first] = std::move(kv.second);
        for (const std::string& k : invalidated) props.erase(k);

        if (isDevice) {
            if (sawRssi) o.lastSeen = NowSeconds();
            DeviceEvents(path, o, paired0, connected0);
        }
        if (isAdapter && path == AdapterPath()) {
            const bool powered = Bool(o, kAdapterIface, "Powered");
            if (powered != powered0)
                PushEvent(powered ? EventKind::Success : EventKind::Info,
                          powered ? "Блютуз включён — мопс проснулся!" : "Блютуз выключен. Мопс ушёл спать.");
        }
        MarkDirty();
    }

    // Изменения, которые случились «сами» (не по нашей команде).
    void DeviceEvents(const std::string& path, const Obj& o, bool paired0, bool connected0)
    {
        const bool paired = Bool(o, kDeviceIface, "Paired");
        const bool connected = Bool(o, kDeviceIface, "Connected");
        if (!paired0 && paired) {
            ClearPrompt(path);
            if (m_req && m_req->path == path) DropRequest();
        }
        if (m_busy.count(path) || NowSeconds() < m_quietUntil) return;
        const std::string label = Label(o);
        const DeviceKind dk = KindOf(o);
        if (!paired0 && paired) PushEvent(EventKind::Success, label + " теперь дружит с мопсом!", dk);
        if (paired && connected != connected0) {
            if (connected) PushEvent(EventKind::Success, label + " подключилось. Гав!", dk);
            else PushEvent(EventKind::Info, label + " отключилось.", dk);
        }
    }

    void HandleNameOwnerChanged(sd_bus_message* m)
    {
        const char* sender = sd_bus_message_get_sender(m);
        if (sender && std::strcmp(sender, "org.freedesktop.DBus") != 0) return;
        const char* name = nullptr;
        const char* from = nullptr;
        const char* to = nullptr;
        if (sd_bus_message_read(m, "sss", &name, &from, &to) < 0 || !name || std::strcmp(name, kService) != 0) return;
        Log("NameOwnerChanged: '%s' -> '%s'", from ? from : "", to ? to : "");
        if (!m_bluezOwner.empty()) BlueZGone(!(to && *to));
        if (to && *to) BlueZAppeared(to, true);
    }

    // ---- Снимки для UI -----------------------------------------------------
    const Obj* FindObj(const std::string& path) const
    {
        const auto it = m_objs.find(path);
        return it == m_objs.end() ? nullptr : &it->second;
    }

    Obj* FindDev(const std::string& path)
    {
        const auto it = m_objs.find(path);
        return it != m_objs.end() && Has(it->second, kDeviceIface) ? &it->second : nullptr;
    }

    // Первый адаптер (hci0, если он есть).
    std::string AdapterPath() const
    {
        for (const auto& kv : m_objs)
            if (Has(kv.second, kAdapterIface)) return kv.first;
        return {};
    }

    // BlueZ подставляет в Alias адрес через «-», если имени нет: такое считаем безымянным.
    static std::string NameOf(const Obj& o)
    {
        const std::string alias = Str(o, kDeviceIface, "Alias");
        const std::string addr = Str(o, kDeviceIface, "Address");
        std::string dashed = addr;
        std::replace(dashed.begin(), dashed.end(), ':', '-');
        if (!alias.empty() && alias != dashed && alias != addr) return alias;
        return Str(o, kDeviceIface, "Name");
    }

    static std::string NameOrAddress(const Obj& o)
    {
        std::string n = NameOf(o);
        return n.empty() ? Str(o, kDeviceIface, "Address") : n;
    }

    static std::string Label(const Obj& o) { return Quoted(NameOrAddress(o)); }

    static DeviceKind KindOf(const Obj& o)
    {
        DeviceKind k = DeviceKind::Unknown;
        if (const Value* v = Prop(o, kDeviceIface, "Class")) k = KindFromClassOfDevice(uint32_t(v->i));
        if (k == DeviceKind::Unknown)
            if (const Value* v = Prop(o, kDeviceIface, "Appearance")) k = KindFromAppearance(uint16_t(v->i));
        if (k == DeviceKind::Unknown) k = KindFromBlueZIcon(Str(o, kDeviceIface, "Icon"));
        return k;
    }

    Device MakeDevice(const std::string& path, const Obj& o) const
    {
        Device d;
        d.id = path;
        d.address = Str(o, kDeviceIface, "Address");
        d.name = NameOf(o);
        d.kind = KindOf(o);
        d.paired = Bool(o, kDeviceIface, "Paired");
        d.connected = Bool(o, kDeviceIface, "Connected");
        d.trusted = Bool(o, kDeviceIface, "Trusted");
        d.lowEnergy = !Prop(o, kDeviceIface, "Class") &&
                      (Int(o, kDeviceIface, "Appearance") != 0 || Str(o, kDeviceIface, "AddressType") == "random");
        if (const Value* v = Prop(o, kDeviceIface, "RSSI")) {
            d.hasRssi = true;
            d.rssi = int(v->i);
        }
        if (const Value* v = Prop(o, kBatteryIface, "Percentage")) d.battery = std::clamp(int(v->i), 0, 100);
        const auto it = m_busy.find(path);
        if (it != m_busy.end()) d.busy = it->second;
        d.lastSeen = o.lastSeen;
        return d;
    }

    std::string ComposeStatus(const std::string& adapter) const
    {
        if (!m_bus) return "Нет связи с системной шиной D-Bus — мопс пробует переподключиться…";
        if (m_bluezOwner.empty())
            return "Служба Bluetooth (bluetoothd) не запущена. Включи её: sudo systemctl enable --now bluetooth";
        if (!m_ready)
            return m_loadError.empty() ? "Спрашиваю BlueZ, что тут есть…" : "BlueZ не ответил: " + m_loadError;
        if (adapter.empty())
            return "BlueZ работает, но адаптеров нет. Проверь, что донгл вставлен, а rfkill не блокирует Bluetooth "
                   "(rfkill unblock bluetooth).";
        const Obj& a = m_objs.at(adapter);
        std::string s = "BlueZ через D-Bus · адаптер " + Basename(adapter);
        if (Str(a, kAdapterIface, "PowerState") == "off-blocked")
            s = "Bluetooth заблокирован rfkill. Разблокируй: rfkill unblock bluetooth";
        if (!m_agentError.empty()) s += " · агент сопряжения не зарегистрирован: " + m_agentError;
        return s;
    }

    void MarkDirty() { m_dirty = true; }

    void RebuildViews()
    {
        m_dirty = false;
        Adapter a;
        std::vector<Device> list;
        const std::string ap = AdapterPath();
        if (!ap.empty()) {
            const Obj& o = m_objs.at(ap);
            a.present = true;
            a.powered = Bool(o, kAdapterIface, "Powered");
            a.discovering = Bool(o, kAdapterIface, "Discovering");
            a.canTogglePower = true;
            a.name = Str(o, kAdapterIface, "Alias");
            if (a.name.empty()) a.name = Str(o, kAdapterIface, "Name");
            if (a.name.empty()) a.name = Basename(ap);
            a.address = Str(o, kAdapterIface, "Address");
            const std::string prefix = ap + "/";
            for (const auto& kv : m_objs) {
                if (!Has(kv.second, kDeviceIface)) continue;
                const std::string owner = Str(kv.second, kDeviceIface, "Adapter");
                if (owner.empty() ? kv.first.compare(0, prefix.size(), prefix) != 0 : owner != ap) continue;
                list.push_back(MakeDevice(kv.first, kv.second));
            }
        }
        std::string status = ComposeStatus(ap);
        std::lock_guard<std::mutex> lk(m_mutex);
        m_viewAdapter = a;
        m_viewDevices.swap(list);
        m_status.swap(status);
    }

    // ---- Данные -----------------------------------------------------------
    // Общие с UI (под m_mutex)
    std::deque<Cmd>              m_cmds;
    Adapter                      m_viewAdapter;
    std::vector<Device>          m_viewDevices;
    std::optional<PairingPrompt> m_prompt;
    std::string                  m_status;

    // Только поток шины
    sd_bus*                      m_bus = nullptr;
    std::vector<sd_bus_slot*>    m_slots;
    std::list<PendingCall>       m_calls;
    std::map<std::string, Obj>   m_objs;
    std::map<std::string, Busy>  m_busy;
    std::optional<AgentRequest>  m_req;
    std::string                  m_bluezOwner;
    std::string                  m_agentError;
    std::string                  m_loadError;
    uint64_t                     m_promptCounter = 0;
    double                       m_retryAt = 0.0;
    double                       m_quietUntil = 0.0;
    bool                         m_ready = false;
    bool                         m_agentRegistered = false;
    bool                         m_dirty = true;
    bool                         m_lostBus = false;

    int                          m_wakeFd = -1;
    std::atomic<bool>            m_quit{false};
    std::thread                  m_thread;
};

} // namespace

std::unique_ptr<Backend> CreateBlueZBackend(std::string& why)
{
    sd_bus* bus = nullptr;
    const int r = sd_bus_open_system(&bus);
    if (r < 0) {
        why = std::string("Нет доступа к системной шине D-Bus (") + std::strerror(-r) + ").";
        return nullptr;
    }
    return std::make_unique<BlueZBackend>(bus);
}

} // namespace bt
