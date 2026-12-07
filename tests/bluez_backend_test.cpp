// Автотест настоящего BlueZ-бэкенда против tests/fake_bluez.py.
// Запускается через tests/run_bluez_test.py (он поднимает частную шину D-Bus).
//
// Проверяет весь путь: снимки адаптера/устройств, поиск, все виды сопряжения
// через агента, отмену, ошибки, подключение, доверие, «забыть», питание,
// перезапуск bluetoothd и защиту агента от чужих вызовов.
#include "bt/Bluetooth.h"

#include <systemd/sd-bus.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

namespace bt {
std::unique_ptr<Backend> CreateBlueZBackend(std::string& why);
}

namespace {

int g_failures = 0;
int g_checks = 0;

#define CHECK(cond)                                                                    \
    do {                                                                               \
        ++g_checks;                                                                    \
        if (!(cond)) {                                                                 \
            ++g_failures;                                                              \
            std::fprintf(stderr, "  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
        }                                                                              \
    } while (0)

std::string DevPath(const char* addr)
{
    std::string p = std::string("/org/bluez/hci0/dev_") + addr;
    for (char& c : p)
        if (c == ':') c = '_';
    return p;
}

const char* KindTag(bt::EventKind k)
{
    switch (k) {
    case bt::EventKind::Success: return "ok";
    case bt::EventKind::Warning: return "warn";
    case bt::EventKind::Error:   return "error";
    default:                     return "info";
    }
}

struct Harness {
    std::unique_ptr<bt::Backend> be;
    sd_bus* ctl = nullptr;  // своя связь — для управления подделкой

    bt::Adapter adapter;
    std::vector<bt::Device> devices;
    std::optional<bt::PairingPrompt> prompt;
    std::vector<bt::Event> events;

    void Poll()
    {
        adapter = be->GetAdapter();
        devices = be->GetDevices();
        prompt = be->GetPrompt();
        for (bt::Event& e : be->PollEvents()) {
            std::printf("    [%s] %s\n", KindTag(e.kind), e.text.c_str());
            events.push_back(std::move(e));
        }
    }

    bool WaitFor(const char* what, const std::function<bool()>& pred, double timeout = 5.0)
    {
        const auto start = std::chrono::steady_clock::now();
        for (;;) {
            Poll();
            if (pred()) return true;
            if (std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() > timeout) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
        ++g_checks;
        ++g_failures;
        std::fprintf(stderr, "  FAIL: не дождались: %s\n", what);
        return false;
    }

    const bt::Device* Dev(const char* addr) const
    {
        const std::string id = DevPath(addr);
        for (const bt::Device& d : devices)
            if (d.id == id) return &d;
        return nullptr;
    }

    size_t Mark() const { return events.size(); }

    bool EventSince(size_t mark, bt::EventKind kind, const char* needle) const
    {
        for (size_t i = mark; i < events.size(); ++i)
            if (events[i].kind == kind && events[i].text.find(needle) != std::string::npos) return true;
        return false;
    }

    int CountSince(size_t mark, const char* needle) const
    {
        int n = 0;
        for (size_t i = mark; i < events.size(); ++i)
            if (events[i].text.find(needle) != std::string::npos) ++n;
        return n;
    }

    // ---- управление подделкой ----
    void SetBool(const char* addr, const char* prop, bool v)
    {
        sd_bus_error err = SD_BUS_ERROR_NULL;
        const int r = sd_bus_call_method(ctl, "org.bluez", "/", "org.pugtooth.Fake", "SetDeviceProp", &err, nullptr,
                                         "ssv", addr, prop, "b", int(v));
        if (r < 0) std::fprintf(stderr, "  SetDeviceProp: %s\n", err.message ? err.message : std::strerror(-r));
        sd_bus_error_free(&err);
    }

    void SetByte(const char* addr, const char* prop, uint8_t v)
    {
        sd_bus_error err = SD_BUS_ERROR_NULL;
        const int r = sd_bus_call_method(ctl, "org.bluez", "/", "org.pugtooth.Fake", "SetDeviceProp", &err, nullptr,
                                         "ssv", addr, prop, "y", v);
        if (r < 0) std::fprintf(stderr, "  SetDeviceProp: %s\n", err.message ? err.message : std::strerror(-r));
        sd_bus_error_free(&err);
    }

    void Simple(const char* member)
    {
        sd_bus_error err = SD_BUS_ERROR_NULL;
        sd_bus_call_method(ctl, "org.bluez", "/", "org.pugtooth.Fake", member, &err, nullptr, "");
        sd_bus_error_free(&err);
    }

    std::vector<std::tuple<std::string, std::string, std::string>> Agents()
    {
        std::vector<std::tuple<std::string, std::string, std::string>> out;
        sd_bus_error err = SD_BUS_ERROR_NULL;
        sd_bus_message* reply = nullptr;
        if (sd_bus_call_method(ctl, "org.bluez", "/", "org.pugtooth.Fake", "Agents", &err, &reply, "") >= 0) {
            if (sd_bus_message_enter_container(reply, 'a', "(sss)") > 0) {
                const char *s = nullptr, *p = nullptr, *c = nullptr;
                while (sd_bus_message_read(reply, "(sss)", &s, &p, &c) > 0) out.emplace_back(s, p, c);
            }
        }
        sd_bus_message_unref(reply);
        sd_bus_error_free(&err);
        return out;
    }

    bool OurAgentRegistered()
    {
        for (auto& a : Agents())
            if (std::get<1>(a) == "/org/pugtooth/agent" && std::get<2>(a) == "KeyboardDisplay") return true;
        return false;
    }
};

void Section(const char* name) { std::printf("== %s\n", name); }

// Сопряжение с запросом в агенте: ждём запрос нужного вида и отвечаем.
bool PairWithPrompt(Harness& h, const char* addr, bt::PromptKind kind, bool accept, const std::string& input,
                    uint32_t passkey = 0)
{
    h.be->Pair(DevPath(addr));
    if (!h.WaitFor("запрос сопряжения", [&] { return h.prompt && h.prompt->kind == kind; })) return false;
    CHECK(h.prompt->deviceId == DevPath(addr));
    if (passkey) CHECK(h.prompt->passkey == passkey);
    const bt::Device* d = h.Dev(addr);
    CHECK(d && d->busy == bt::Busy::Pairing);
    h.be->RespondPrompt(h.prompt->id, accept, input);
    return true;
}

} // namespace

int main()
{
    Harness h;
    std::string why;
    h.be = bt::CreateBlueZBackend(why);
    if (!h.be) {
        std::fprintf(stderr, "Не удалось создать бэкенд: %s\n", why.c_str());
        return 2;
    }
    if (sd_bus_open_system(&h.ctl) < 0) {
        std::fprintf(stderr, "Нет шины для управления подделкой\n");
        return 2;
    }

    // ------------------------------------------------------------------
    Section("Старт: адаптер и знакомые устройства");
    h.WaitFor("адаптер и 3 устройства", [&] { return h.adapter.present && h.devices.size() >= 3; });
    CHECK(h.adapter.name == "Мопс-ПК");
    CHECK(h.adapter.address == "50:55:47:00:00:01");
    CHECK(h.adapter.powered);
    CHECK(!h.adapter.discovering);
    if (const bt::Device* k = h.Dev("AA:00:00:00:00:01")) {
        CHECK(k->name == "Клава K380");
        CHECK(k->kind == bt::DeviceKind::Keyboard);
        CHECK(k->paired && k->connected && k->trusted);
        CHECK(k->battery == 76);
        CHECK(!k->lowEnergy);
        CHECK(!k->hasRssi);
    } else CHECK(!"нет K380");
    if (const bt::Device* hp = h.Dev("AA:00:00:00:00:02")) {
        CHECK(hp->kind == bt::DeviceKind::Headphones);
        CHECK(hp->battery == 52 && !hp->connected);
    } else CHECK(!"нет наушников");
    CHECK(h.be->StatusLine().find("BlueZ через D-Bus") != std::string::npos);
    h.WaitFor("агент зарегистрирован", [&] { return h.OurAgentRegistered(); });

    // ------------------------------------------------------------------
    Section("Поиск");
    h.be->StartDiscovery();
    h.WaitFor("найдены соседи", [&] { return h.adapter.discovering && h.Dev("BB:00:00:00:00:0A") != nullptr; });
    if (const bt::Device* d = h.Dev("BB:00:00:00:00:01")) {
        CHECK(d->kind == bt::DeviceKind::Phone);
        CHECK(d->hasRssi && d->rssi == -52);
        CHECK(d->lastSeen > 0.0);
        CHECK(!d->paired);
    } else CHECK(!"нет телефона");
    if (const bt::Device* d = h.Dev("BB:00:00:00:00:08")) CHECK(d->name.empty());  // Alias = адрес через «-»
    else CHECK(!"нет безымянного");
    if (const bt::Device* d = h.Dev("BB:00:00:00:00:04")) {
        CHECK(d->kind == bt::DeviceKind::Watch);
        CHECK(d->lowEnergy);
    } else CHECK(!"нет часов");
    if (const bt::Device* d = h.Dev("BB:00:00:00:00:0A")) CHECK(d->kind == bt::DeviceKind::Gamepad);
    if (const bt::Device* d = h.Dev("BB:00:00:00:00:05")) CHECK(d->kind == bt::DeviceKind::Speaker);
    if (const bt::Device* d = h.Dev("BB:00:00:00:00:02")) CHECK(d->kind == bt::DeviceKind::Mouse);

    // ------------------------------------------------------------------
    Section("Сопряжение: сравнение кода (телефон)");
    size_t mark = h.Mark();
    if (PairWithPrompt(h, "BB:00:00:00:00:01", bt::PromptKind::ConfirmPasskey, true, {}, 123456)) {
        CHECK(h.prompt->deviceName == "Телефон хозяина");
        CHECK(h.prompt->deviceKind == bt::DeviceKind::Phone);
        h.WaitFor("сопряжён и подключён", [&] {
            const bt::Device* d = h.Dev("BB:00:00:00:00:01");
            return d && d->paired && d->connected && d->busy == bt::Busy::None;
        });
        CHECK(!h.prompt);
        CHECK(h.EventSince(mark, bt::EventKind::Success, "теперь дружит с мопсом"));
        h.WaitFor("событие «подключено»", [&] { return h.EventSince(mark, bt::EventKind::Success, "подключено. Гав"); });
        if (const bt::Device* d = h.Dev("BB:00:00:00:00:01")) CHECK(d->trusted);  // «доверять новым» включено по умолчанию
    }

    Section("Сопряжение: PIN (сначала неверный)");
    mark = h.Mark();
    if (PairWithPrompt(h, "BB:00:00:00:00:02", bt::PromptKind::EnterPin, true, "1111")) {
        h.WaitFor("ошибка неверного PIN", [&] { return h.EventSince(mark, bt::EventKind::Error, "код не подошёл"); });
        h.WaitFor("мышь свободна", [&] {
            const bt::Device* d = h.Dev("BB:00:00:00:00:02");
            return d && !d->paired && d->busy == bt::Busy::None && !h.prompt;
        });
    }
    if (PairWithPrompt(h, "BB:00:00:00:00:02", bt::PromptKind::EnterPin, true, "0000"))
        h.WaitFor("мышь сопряжена", [&] { const bt::Device* d = h.Dev("BB:00:00:00:00:02"); return d && d->paired; });

    Section("Сопряжение: код набирают на клавиатуре");
    mark = h.Mark();
    h.be->Pair(DevPath("BB:00:00:00:00:03"));
    if (h.WaitFor("показ кода", [&] { return h.prompt && h.prompt->kind == bt::PromptKind::DisplayPasskey; })) {
        CHECK(h.prompt->passkey == 654321);
        const uint64_t id = h.prompt->id;
        h.WaitFor("набрано 6 цифр", [&] { return h.prompt && h.prompt->entered == 6; });
        if (h.prompt) CHECK(h.prompt->id == id);  // тот же запрос, обновляется только счётчик
        h.WaitFor("клавиатура сопряжена, окно закрыто", [&] {
            const bt::Device* d = h.Dev("BB:00:00:00:00:03");
            return d && d->paired && !h.prompt;
        });
    }

    Section("Сопряжение: отказ");
    mark = h.Mark();
    if (PairWithPrompt(h, "BB:00:00:00:00:04", bt::PromptKind::ConfirmPasskey, false, {})) {
        h.WaitFor("событие об отказе", [&] { return h.EventSince(mark, bt::EventKind::Error, "отказалось знакомиться"); });
        const bt::Device* d = h.Dev("BB:00:00:00:00:04");
        CHECK(d && !d->paired && d->busy == bt::Busy::None);
        CHECK(!h.prompt);
    }

    Section("Сопряжение: просто разрешить");
    if (PairWithPrompt(h, "BB:00:00:00:00:05", bt::PromptKind::Authorize, true, {}))
        h.WaitFor("колонка сопряжена", [&] { const bt::Device* d = h.Dev("BB:00:00:00:00:05"); return d && d->paired; });

    Section("Сопряжение: ввод 6 цифр");
    if (PairWithPrompt(h, "BB:00:00:00:00:0A", bt::PromptKind::EnterPasskey, true, "123456"))
        h.WaitFor("геймпад сопряжён", [&] { const bt::Device* d = h.Dev("BB:00:00:00:00:0A"); return d && d->paired; });

    Section("Сопряжение: отмена из UI");
    mark = h.Mark();
    h.be->Pair(DevPath("BB:00:00:00:00:07"));
    if (h.WaitFor("запрос медленной клавиатуры", [&] { return h.prompt && h.prompt->kind == bt::PromptKind::ConfirmPasskey; })) {
        h.be->CancelPairing(DevPath("BB:00:00:00:00:07"));
        h.WaitFor("отмена", [&] {
            const bt::Device* d = h.Dev("BB:00:00:00:00:07");
            return h.EventSince(mark, bt::EventKind::Info, "отменено") && d && d->busy == bt::Busy::None && !h.prompt;
        });
        CHECK(!h.EventSince(mark, bt::EventKind::Error, ""));
    }

    Section("Сопряжение: устройство не отвечает");
    mark = h.Mark();
    h.be->Pair(DevPath("BB:00:00:00:00:06"));
    h.WaitFor("ошибка «не отвечает»", [&] { return h.EventSince(mark, bt::EventKind::Error, "не отвечает"); });
    h.WaitFor("пульт свободен", [&] { const bt::Device* d = h.Dev("BB:00:00:00:00:06"); return d && d->busy == bt::Busy::None; });

    // ------------------------------------------------------------------
    Section("Подключение и отключение");
    mark = h.Mark();
    h.be->Disconnect(DevPath("AA:00:00:00:00:01"));
    h.WaitFor("K380 отключена", [&] {
        const bt::Device* d = h.Dev("AA:00:00:00:00:01");
        return d && !d->connected && d->busy == bt::Busy::None && h.EventSince(mark, bt::EventKind::Info, "отключено.");
    });
    CHECK(h.CountSince(mark, "отключилось") == 0);  // своё действие — без «само отключилось»
    mark = h.Mark();
    h.be->Connect(DevPath("AA:00:00:00:00:01"));
    h.WaitFor("K380 подключена", [&] {
        const bt::Device* d = h.Dev("AA:00:00:00:00:01");
        return d && d->connected && d->busy == bt::Busy::None && h.EventSince(mark, bt::EventKind::Success, "подключено. Гав");
    });

    Section("Доверие");
    h.be->SetTrusted(DevPath("AA:00:00:00:00:01"), false);
    h.WaitFor("доверие снято", [&] { const bt::Device* d = h.Dev("AA:00:00:00:00:01"); return d && !d->trusted; });
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    h.Poll();
    if (const bt::Device* d = h.Dev("AA:00:00:00:00:01")) CHECK(!d->trusted);

    Section("Колонка без звукового сервера");
    mark = h.Mark();
    h.be->Connect(DevPath("AA:00:00:00:00:09"));
    h.WaitFor("подсказка про PipeWire", [&] { return h.EventSince(mark, bt::EventKind::Error, "PipeWire"); });

    Section("Изменения «сами по себе»");
    mark = h.Mark();
    h.SetBool("AA:00:00:00:00:02", "Connected", true);
    h.WaitFor("наушники подключились сами", [&] {
        const bt::Device* d = h.Dev("AA:00:00:00:00:02");
        return d && d->connected && h.EventSince(mark, bt::EventKind::Success, "подключилось");
    });
    h.SetByte("AA:00:00:00:00:02", "Percentage", 33);
    h.WaitFor("батарейка обновилась", [&] { const bt::Device* d = h.Dev("AA:00:00:00:00:02"); return d && d->battery == 33; });

    Section("Забыть устройство");
    mark = h.Mark();
    h.be->Remove(DevPath("BB:00:00:00:00:05"));
    h.WaitFor("колонка забыта", [&] {
        return !h.Dev("BB:00:00:00:00:05") && h.EventSince(mark, bt::EventKind::Info, "забыто");
    });

    Section("Остановка поиска");
    h.be->StopDiscovery();
    h.WaitFor("поиск остановлен, RSSI сброшен", [&] {
        if (h.adapter.discovering) return false;
        for (const bt::Device& d : h.devices)
            if (d.hasRssi) return false;
        return true;
    });

    // ------------------------------------------------------------------
    Section("Питание");
    mark = h.Mark();
    h.be->SetPowered(false);
    h.WaitFor("адаптер выключен", [&] {
        return !h.adapter.powered && h.EventSince(mark, bt::EventKind::Info, "Блютуз выключен");
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    h.Poll();
    CHECK(h.CountSince(mark, "отключилось") == 0);  // выключили сами — без лавины уведомлений
    for (const bt::Device& d : h.devices) CHECK(!d.connected);
    mark = h.Mark();
    h.be->StartDiscovery();
    h.WaitFor("поиск без питания — подсказка", [&] { return h.EventSince(mark, bt::EventKind::Error, "разбуди мопса"); });
    mark = h.Mark();
    h.be->SetPowered(true);
    h.WaitFor("адаптер включён", [&] {
        return h.adapter.powered && h.EventSince(mark, bt::EventKind::Success, "Блютуз включён");
    });

    // ------------------------------------------------------------------
    Section("Перезапуск bluetoothd");
    mark = h.Mark();
    h.Simple("Restart");
    h.WaitFor("служба пропала", [&] {
        return !h.adapter.present && h.EventSince(mark, bt::EventKind::Warning, "остановилась");
    });
    CHECK(h.devices.empty());
    CHECK(h.be->StatusLine().find("не запущена") != std::string::npos);
    h.WaitFor("служба вернулась", [&] {
        return h.adapter.present && h.devices.size() >= 3 && h.EventSince(mark, bt::EventKind::Info, "запустилась");
    });
    h.WaitFor("агент снова зарегистрирован", [&] { return h.OurAgentRegistered(); });

    // ------------------------------------------------------------------
    Section("Агент не слушает чужих");
    {
        std::string sender;
        for (auto& a : h.Agents())
            if (std::get<1>(a) == "/org/pugtooth/agent") sender = std::get<0>(a);
        CHECK(!sender.empty());
        sd_bus_error err = SD_BUS_ERROR_NULL;
        const int r = sd_bus_call_method(h.ctl, sender.c_str(), "/org/pugtooth/agent", "org.bluez.Agent1",
                                         "RequestAuthorization", &err, nullptr, "o", DevPath("AA:00:00:00:00:01").c_str());
        CHECK(r < 0);
        CHECK(sd_bus_error_has_name(&err, "org.bluez.Error.Rejected"));
        sd_bus_error_free(&err);
        h.Poll();
        CHECK(!h.prompt);
    }

    // ------------------------------------------------------------------
    Section("Завершение");
    const auto t0 = std::chrono::steady_clock::now();
    h.be.reset();
    const double dt = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("    бэкенд закрылся за %.0f мс\n", dt * 1000.0);
    CHECK(dt < 2.0);
    h.Simple("Quit");
    sd_bus_flush_close_unref(h.ctl);

    std::printf("\n%d проверок, провалено: %d\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
