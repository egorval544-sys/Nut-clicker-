// Мопстуз — настоящий Bluetooth для Windows 10/11.
//
//  * Список и поиск устройств — DeviceWatcher по «конечным точкам связи» (AEP)
//    классического Bluetooth и Bluetooth LE.
//  * Сопряжение — DeviceInformationCustomPairing: коды, PIN и подтверждения
//    показываются в окне мопса, как и на Linux.
//  * Питание — Windows.Devices.Radios.
//  * Подключение и отключение наушников/колонок — тем же способом, что и
//    «Параметры Windows»: свойство KSPROPERTY_ONESHOT_RECONNECT/DISCONNECT
//    у KS-фильтра Bluetooth-аудио. Клавиатуры и мыши Windows подключает сама.
//  * Заряд батареи — свойство DEVPKEY_Bluetooth_Battery, если устройство его сообщает.
//
// Всё асинхронно: корутины C++/WinRT уходят в пул потоков, UI только читает снимки.
#include "Bluetooth.h"

#include <windows.h>
#include <objbase.h>
#include <mmdeviceapi.h>
#include <devicetopology.h>

// C++/WinRT выбирает корутины по __cpp_lib_coroutine: libstdc++ объявляет его
// только в <coroutine>/<version>, поэтому подключаем заранее (MSVC это не мешает).
#if __has_include(<coroutine>)
#include <coroutine>
#endif
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Devices.Bluetooth.h>
#include <winrt/Windows.Devices.Enumeration.h>
#include <winrt/Windows.Devices.Radios.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <condition_variable>
#include <cwctype>
#include <map>
#include <set>
#include <thread>
#include <vector>

#ifndef KSPROPERTY_TYPE_GET
#define KSPROPERTY_TYPE_GET 0x00000001
#endif

namespace bt {
namespace {

namespace wf  = winrt::Windows::Foundation;
namespace wde = winrt::Windows::Devices::Enumeration;
namespace wdb = winrt::Windows::Devices::Bluetooth;
namespace wdr = winrt::Windows::Devices::Radios;

constexpr const wchar_t* kAddrProp       = L"System.Devices.Aep.DeviceAddress";
constexpr const wchar_t* kConnectedProp  = L"System.Devices.Aep.IsConnected";
constexpr const wchar_t* kPairedProp     = L"System.Devices.Aep.IsPaired";
constexpr const wchar_t* kRssiProp       = L"System.Devices.Aep.SignalStrength";
constexpr const wchar_t* kCodMajorProp   = L"System.Devices.Aep.Bluetooth.Cod.Major";
constexpr const wchar_t* kCodMinorProp   = L"System.Devices.Aep.Bluetooth.Cod.Minor";
constexpr const wchar_t* kAppearanceProp = L"System.Devices.Aep.Bluetooth.Le.Appearance";
constexpr const wchar_t* kContainerProp  = L"System.Devices.Aep.ContainerId";
constexpr const wchar_t* kBatteryProp    = L"{104EA319-6EE2-4701-BD47-8DDBF425BBE5} 2";  // DEVPKEY_Bluetooth_Battery

// Core Audio / KS (объявлены здесь, чтобы не зависеть от __uuidof и версий заголовков)
constexpr GUID kClsidMMDeviceEnumerator = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
constexpr GUID kIidMMDeviceEnumerator   = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
constexpr GUID kIidDeviceTopology       = {0x2A07407E, 0x6497, 0x4A18, {0x97, 0x87, 0x32, 0xF7, 0x9B, 0xD0, 0xD9, 0x8F}};
constexpr GUID kIidKsControl            = {0x28F54685, 0x06FD, 0x11D2, {0xB2, 0x7A, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96}};
constexpr GUID kKsPropSetBtAudio        = {0x7FA06C40, 0xB8F6, 0x4C7E, {0x85, 0x56, 0xE8, 0xC3, 0x3A, 0x12, 0xE5, 0x4D}};
constexpr ULONG kOneShotReconnect  = 0;  // KSPROPERTY_ONESHOT_RECONNECT
constexpr ULONG kOneShotDisconnect = 1;  // KSPROPERTY_ONESHOT_DISCONNECT

// ---------------------------------------------------------------------------
// Мелочи
// ---------------------------------------------------------------------------
std::optional<int64_t> AsInt(const wf::IInspectable& v)
{
    if (!v) return std::nullopt;
    if (auto r = v.try_as<wf::IReference<int32_t>>())  return r.Value();
    if (auto r = v.try_as<wf::IReference<uint32_t>>()) return r.Value();
    if (auto r = v.try_as<wf::IReference<int16_t>>())  return r.Value();
    if (auto r = v.try_as<wf::IReference<uint16_t>>()) return r.Value();
    if (auto r = v.try_as<wf::IReference<uint8_t>>())  return r.Value();
    if (auto r = v.try_as<wf::IReference<int64_t>>())  return r.Value();
    if (auto r = v.try_as<wf::IReference<uint64_t>>()) return int64_t(r.Value());
    if (auto r = v.try_as<wf::IReference<bool>>())     return r.Value() ? 1 : 0;
    return std::nullopt;
}

wf::IInspectable Lookup(const wf::Collections::IMapView<winrt::hstring, wf::IInspectable>& props, const wchar_t* key)
{
    try {
        const winrt::hstring k(key);
        return props.HasKey(k) ? props.Lookup(k) : nullptr;
    } catch (...) {
        return nullptr;
    }
}

std::optional<bool> AsBool(const wf::IInspectable& v)
{
    if (!v) return std::nullopt;
    if (auto r = v.try_as<wf::IReference<bool>>()) return r.Value();
    if (auto i = AsInt(v)) return *i != 0;
    return std::nullopt;
}

std::string AsString(const wf::IInspectable& v)
{
    if (!v) return {};
    return winrt::to_string(winrt::unbox_value_or<winrt::hstring>(v, winrt::hstring{}));
}

std::string Upper(std::string s)
{
    for (char& c : s)
        if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    return s;
}

std::wstring HexAddressLower(const std::string& addr)
{
    std::wstring out;
    for (char c : addr)
        if (std::isxdigit(static_cast<unsigned char>(c))) out += wchar_t(std::towlower(wchar_t(c)));
    return out;
}

std::string ComputerName()
{
    wchar_t buf[256];
    DWORD size = 256;
    if (GetComputerNameExW(ComputerNamePhysicalDnsHostname, buf, &size) && size > 0)
        return winrt::to_string(std::wstring_view(buf, size));
    return "Этот компьютер";
}

std::string Describe(const winrt::hresult_error& e)
{
    std::string m = winrt::to_string(e.message());
    while (!m.empty() && (m.back() == '\n' || m.back() == '\r' || m.back() == ' ' || m.back() == '.')) m.pop_back();
    char code[32];
    std::snprintf(code, sizeof(code), "0x%08X", unsigned(int32_t(e.code())));
    return m.empty() ? std::string(code) : m + " (" + code + ")";
}

// Подключить/отключить Bluetooth-аудио так же, как это делает Windows:
// найти KS-фильтры, чей идентификатор содержит адрес устройства, и дёрнуть у них
// «одноразовое» свойство. Возвращает, сколько фильтров откликнулось.
int KsOneShot(const std::wstring& addrHex, ULONG property)
{
    if (addrHex.size() != 12) return 0;
    const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    int touched = 0;
    {
        winrt::com_ptr<IMMDeviceEnumerator> en;
        if (SUCCEEDED(CoCreateInstance(kClsidMMDeviceEnumerator, nullptr, CLSCTX_ALL, kIidMMDeviceEnumerator, en.put_void()))) {
            winrt::com_ptr<IMMDeviceCollection> all;
            UINT count = 0;
            if (SUCCEEDED(en->EnumAudioEndpoints(eAll, DEVICE_STATEMASK_ALL, all.put())) && SUCCEEDED(all->GetCount(&count))) {
                std::set<std::wstring> seen;
                for (UINT i = 0; i < count; ++i) {
                    winrt::com_ptr<IMMDevice> endpoint;
                    winrt::com_ptr<IDeviceTopology> topology;
                    winrt::com_ptr<IConnector> connector;
                    if (FAILED(all->Item(i, endpoint.put()))) continue;
                    if (FAILED(endpoint->Activate(kIidDeviceTopology, CLSCTX_ALL, nullptr, topology.put_void()))) continue;
                    if (FAILED(topology->GetConnector(0, connector.put()))) continue;
                    LPWSTR raw = nullptr;
                    if (FAILED(connector->GetDeviceIdConnectedTo(&raw)) || !raw) continue;
                    const std::wstring filterId(raw);
                    CoTaskMemFree(raw);
                    std::wstring lower = filterId;
                    std::transform(lower.begin(), lower.end(), lower.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
                    if (lower.find(addrHex) == std::wstring::npos || !seen.insert(lower).second) continue;

                    winrt::com_ptr<IMMDevice> filter;
                    winrt::com_ptr<IKsControl> ks;
                    if (FAILED(en->GetDevice(filterId.c_str(), filter.put()))) continue;
                    if (FAILED(filter->Activate(kIidKsControl, CLSCTX_ALL, nullptr, ks.put_void()))) continue;
                    KSPROPERTY prop{};
                    prop.Set = kKsPropSetBtAudio;
                    prop.Id = property;
                    prop.Flags = KSPROPERTY_TYPE_GET;
                    ULONG returned = 0;
                    if (SUCCEEDED(ks->KsProperty(&prop, sizeof(prop), nullptr, 0, &returned))) ++touched;
                }
            }
        }
    }
    if (SUCCEEDED(init)) CoUninitialize();
    return touched;
}

std::string PairError(wde::DevicePairingResultStatus s, const std::string& label)
{
    using S = wde::DevicePairingResultStatus;
    switch (s) {
    case S::NotReadyToPair:             return label + " не готово к знакомству: включи на нём режим сопряжения.";
    case S::ConnectionRejected:         return label + " отказалось знакомиться.";
    case S::TooManyConnections:         return "У " + label + " слишком много друзей: отключи его от других устройств.";
    case S::HardwareFailure:            return "Bluetooth-адаптер заупрямился. Выключи и включи Bluetooth — мопс подождёт.";
    case S::AuthenticationTimeout:      return "Время на знакомство с " + label + " вышло.";
    case S::AuthenticationNotAllowed:   return "Windows не разрешила знакомство с " + label + ".";
    case S::AuthenticationFailure:      return "Не вышло подружиться с " + label + ": код не подошёл. Попробуй ещё раз.";
    case S::NoSupportedProfiles:        return label + " не умеет работать с этим компьютером: нет подходящих профилей.";
    case S::AccessDenied:               return "Windows не дала доступ к Bluetooth. Проверь «Конфиденциальность → Другие устройства».";
    case S::RejectedByHandler:          return "Знакомство с " + label + " отклонено.";
    case S::RemoteDeviceHasAssociation: return label + " уже дружит с другим компьютером. Сбрось его и попробуй снова.";
    default:                            return "Не вышло подружиться с " + label + ". Поднеси его поближе и попробуй ещё раз.";
    }
}

// ---------------------------------------------------------------------------
// Ядро бэкенда. Живёт в shared_ptr: корутины держат его, пока не закончат.
// ---------------------------------------------------------------------------
enum class Source : uint8_t { Paired, Scan };

struct Rec {
    wde::DeviceInformation info{nullptr};
    Device      d;
    bool        inPaired = false;
    bool        inScan = false;
    winrt::guid container{};
    bool        hasContainer = false;
};

struct PendingRequest {
    wde::DevicePairingRequestedEventArgs args{nullptr};
    wf::Deferral deferral{nullptr};
    PromptKind   kind = PromptKind::None;
    uint64_t     promptId = 0;
    std::string  id;
};

struct WatcherSlot {
    wde::DeviceWatcher watcher{nullptr};
    wde::DeviceWatcher::Added_revoker added;
    wde::DeviceWatcher::Updated_revoker updated;
    wde::DeviceWatcher::Removed_revoker removed;
    wde::DeviceWatcher::EnumerationCompleted_revoker completed;
    wde::DeviceWatcher::Stopped_revoker stopped;

    // Отписывается и останавливает. Вызывать без мьютекса.
    void Stop()
    {
        added.revoke();
        updated.revoke();
        removed.revoke();
        completed.revoke();
        stopped.revoke();
        if (!watcher) return;
        try {
            const auto st = watcher.Status();
            if (st == wde::DeviceWatcherStatus::Started || st == wde::DeviceWatcherStatus::EnumerationCompleted)
                watcher.Stop();
        } catch (...) {}
        watcher = nullptr;
    }
};

class WinCore : public std::enable_shared_from_this<WinCore> {
public:
    void Start()
    {
        m_wake = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            m_status = "Windows Bluetooth: мопс знакомится с адаптером…";
        }
        StartAdapterWatcher();
        RefreshAdapter();
        StartPairedWatcher();
        BatteryLoop();
    }

    void Shutdown()
    {
        std::vector<wf::IAsyncOperation<wde::DevicePairingResult>> ops;
        std::optional<PendingRequest> req;
        WatcherSlot paired, scan, adapters;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            m_shutdown = true;
            for (auto& kv : m_pairOps) ops.push_back(kv.second);
            m_pairOps.clear();
            req = std::move(m_req);
            m_req.reset();
            paired = std::move(m_paired);
            scan = std::move(m_scan);
            adapters = std::move(m_adapters);
            m_radioRevoker.revoke();
            m_radio = nullptr;
        }
        if (m_wake) SetEvent(m_wake);
        for (auto& op : ops) {
            try { op.Cancel(); } catch (...) {}
        }
        if (req) {
            try { req->deferral.Complete(); } catch (...) {}
        }
        paired.Stop();
        scan.Stop();
        adapters.Stop();

        // Дожидаемся корутин, чтобы ничего не проснулось после выхода из программы.
        std::unique_lock<std::mutex> lk(m_mutex);
        m_idle.wait_for(lk, std::chrono::seconds(3), [this] { return m_active == 0; });
    }

    ~WinCore()
    {
        if (m_wake) CloseHandle(m_wake);
    }

    // ---- Снимки для UI ----------------------------------------------------
    Adapter GetAdapter()
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        Adapter a = m_adapter;
        a.discovering = m_discovering;
        return a;
    }

    std::vector<Device> GetDevices()
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        const double now = NowSeconds();
        std::vector<Device> out;
        for (auto it = m_devs.begin(); it != m_devs.end();) {
            Rec& r = it->second;
            // Чужие устройства, которых давно не слышно, забываем сами (как BlueZ).
            if (!m_discovering && !r.d.paired && !r.inPaired && r.d.busy == Busy::None && now - r.d.lastSeen > 90.0) {
                it = m_devs.erase(it);
                continue;
            }
            Device d = r.d;
            if (!m_discovering) d.hasRssi = false;
            out.push_back(std::move(d));
            ++it;
        }
        return out;
    }

    std::optional<PairingPrompt> GetPrompt()
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        return m_prompt;
    }

    std::vector<Event> DrainEvents()
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        std::vector<Event> out(m_events.begin(), m_events.end());
        m_events.clear();
        return out;
    }

    std::string StatusLine()
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        return m_status;
    }

    // ---- Команды ----------------------------------------------------------
    void StartDiscovery()
    {
        uint64_t gen = 0;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            if (m_shutdown || !m_adapter.present || !m_adapter.powered || m_discovering) return;
            m_discovering = true;
            gen = ++m_scanGen;
        }
        StartScanWatcher(gen);
    }

    void StopDiscovery()
    {
        WatcherSlot old;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            if (!m_discovering) return;
            m_discovering = false;
            ++m_scanGen;
            old = std::move(m_scan);
        }
        StopWatcherAsync(std::move(old));
    }

    winrt::fire_and_forget Pair(std::string id)
    {
        auto self = shared_from_this();
        Active active(*this);
        co_await winrt::resume_background();

        wde::DeviceInformation info{nullptr};
        std::string label;
        DeviceKind dk = DeviceKind::Unknown;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            auto it = m_devs.find(id);
            if (m_shutdown || it == m_devs.end() || it->second.d.busy != Busy::None || !it->second.info) co_return;
            it->second.d.busy = Busy::Pairing;
            info = it->second.info;
            label = LabelLocked(it->second);
            dk = it->second.d.kind;
        }

        auto status = wde::DevicePairingResultStatus::Failed;
        std::string failure;
        try {
            wde::DeviceInformationCustomPairing custom = info.Pairing().Custom();
            std::weak_ptr<WinCore> weak = weak_from_this();
            auto revoker = custom.PairingRequested(winrt::auto_revoke,
                [weak, id](const wde::DeviceInformationCustomPairing&, const wde::DevicePairingRequestedEventArgs& args) {
                    if (auto s = weak.lock()) s->OnPairingRequested(id, args);
                });
            const auto kinds = wde::DevicePairingKinds::ConfirmOnly | wde::DevicePairingKinds::DisplayPin |
                               wde::DevicePairingKinds::ProvidePin | wde::DevicePairingKinds::ConfirmPinMatch;
            auto op = custom.PairAsync(kinds);
            {
                std::lock_guard<std::mutex> lk(m_mutex);
                if (m_shutdown) op.Cancel();
                else m_pairOps[id] = op;
            }
            const wde::DevicePairingResult result = co_await op;
            status = result.Status();
        } catch (const winrt::hresult_canceled&) {
            status = wde::DevicePairingResultStatus::PairingCanceled;
        } catch (const winrt::hresult_error& e) {
            failure = Describe(e);
        } catch (...) {
            failure = "неизвестная ошибка";
        }

        std::optional<PendingRequest> leftover;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            m_pairOps.erase(id);
            if (m_req && m_req->id == id) {
                leftover = std::move(m_req);
                m_req.reset();
            }
            if (m_prompt && m_prompt->deviceId == id) m_prompt.reset();
            auto it = m_devs.find(id);
            if (it != m_devs.end()) {
                it->second.d.busy = Busy::None;
                if (status == wde::DevicePairingResultStatus::Paired || status == wde::DevicePairingResultStatus::AlreadyPaired)
                    it->second.d.paired = true;  // не ждём, пока это заметит наблюдатель
            }
            if (m_shutdown) failure.clear();
        }
        if (leftover) {
            try { leftover->deferral.Complete(); } catch (...) {}
        }
        if (IsShutdown()) co_return;

        using S = wde::DevicePairingResultStatus;
        if (!failure.empty())
            Push(EventKind::Error, "Не вышло подружиться с " + label + ": " + failure, dk);
        else if (status == S::Paired || status == S::AlreadyPaired)
            Push(EventKind::Success, label + " теперь дружит с мопсом!", dk);
        else if (status == S::PairingCanceled)
            Push(EventKind::Info, "Знакомство с " + label + " отменено. Мопс не обиделся.", dk);
        else if (status != S::OperationAlreadyInProgress)
            Push(EventKind::Error, PairError(status, label), dk);
    }

    void CancelPairing(const std::string& id)
    {
        wf::IAsyncOperation<wde::DevicePairingResult> op{nullptr};
        std::optional<PendingRequest> req;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            auto it = m_pairOps.find(id);
            if (it != m_pairOps.end()) op = it->second;
            if (m_req && m_req->id == id) {
                req = std::move(m_req);
                m_req.reset();
            }
            if (m_prompt && m_prompt->deviceId == id) m_prompt.reset();
        }
        if (req) {
            try { req->deferral.Complete(); } catch (...) {}  // без Accept — это отказ
        }
        if (op) {
            try { op.Cancel(); } catch (...) {}
        }
    }

    winrt::fire_and_forget Respond(uint64_t promptId, bool accept, std::string input)
    {
        auto self = shared_from_this();
        Active active(*this);
        co_await winrt::resume_background();

        std::optional<PendingRequest> req;
        std::string cancelId;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            if (m_req && m_req->promptId == promptId) {
                req = std::move(m_req);
                m_req.reset();
            } else if (m_prompt && m_prompt->id == promptId && !accept) {
                cancelId = m_prompt->deviceId;  // «Отмена» при показе кода
            }
            if (m_prompt && m_prompt->id == promptId) m_prompt.reset();
        }
        if (req) {
            try {
                if (accept) {
                    if (req->kind == PromptKind::EnterPin) {
                        if (!input.empty() && input.size() <= 16) req->args.Accept(winrt::to_hstring(input));
                    } else {
                        req->args.Accept();
                    }
                }
                req->deferral.Complete();
            } catch (...) {}
        } else if (!cancelId.empty()) {
            CancelPairing(cancelId);
        }
    }

    winrt::fire_and_forget Remove(std::string id)
    {
        auto self = shared_from_this();
        Active active(*this);
        co_await winrt::resume_background();

        wde::DeviceInformation info{nullptr};
        std::string label;
        DeviceKind dk = DeviceKind::Unknown;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            auto it = m_devs.find(id);
            if (m_shutdown || it == m_devs.end() || !it->second.info) co_return;
            it->second.d.busy = Busy::Removing;
            info = it->second.info;
            label = LabelLocked(it->second);
            dk = it->second.d.kind;
        }
        auto status = wde::DeviceUnpairingResultStatus::Failed;
        std::string failure;
        try {
            const wde::DeviceUnpairingResult r = co_await info.Pairing().UnpairAsync();
            status = r.Status();
        } catch (const winrt::hresult_error& e) {
            failure = Describe(e);
        } catch (...) {
            failure = "неизвестная ошибка";
        }
        using S = wde::DeviceUnpairingResultStatus;
        const bool ok = failure.empty() && (status == S::Unpaired || status == S::AlreadyUnpaired);
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            auto it = m_devs.find(id);
            if (it != m_devs.end()) {
                it->second.d.busy = Busy::None;
                if (ok) {
                    it->second.d.paired = false;
                    it->second.d.connected = false;
                    if (!it->second.inScan) m_devs.erase(it);
                }
            }
        }
        if (IsShutdown()) co_return;
        if (ok)
            Push(EventKind::Info, label + " забыто. Мопс немного грустит.", dk);
        else if (status == S::AccessDenied)
            Push(EventKind::Error, "Windows не дала забыть " + label + ". Попробуй в «Параметрах» → «Bluetooth и устройства».", dk);
        else if (status != S::OperationAlreadyInProgress)
            Push(EventKind::Error, "Не получилось забыть " + label + (failure.empty() ? std::string(".") : ": " + failure), dk);
    }

    // Подключение/отключение наушников и колонок.
    winrt::fire_and_forget ConnectAudio(std::string id, bool connect)
    {
        auto self = shared_from_this();
        Active active(*this);
        co_await winrt::resume_background();

        std::string label, address;
        DeviceKind dk = DeviceKind::Unknown;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            auto it = m_devs.find(id);
            if (m_shutdown || it == m_devs.end() || it->second.d.busy != Busy::None || !it->second.d.canConnect) co_return;
            if (it->second.d.connected == connect) co_return;
            it->second.d.busy = connect ? Busy::Connecting : Busy::Disconnecting;
            label = LabelLocked(it->second);
            address = it->second.d.address;
            dk = it->second.d.kind;
        }

        const int touched = KsOneShot(HexAddressLower(address), connect ? kOneShotReconnect : kOneShotDisconnect);
        bool done = false;
        if (touched > 0) {
            // Ждём, пока Windows отчитается о новом состоянии (до 15 секунд).
            for (int i = 0; i < 150 && !done && !IsShutdown(); ++i) {
                co_await winrt::resume_after(std::chrono::milliseconds(100));
                std::lock_guard<std::mutex> lk(m_mutex);
                auto it = m_devs.find(id);
                done = it == m_devs.end() || it->second.d.connected == connect;
            }
        }
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            auto it = m_devs.find(id);
            if (it != m_devs.end()) it->second.d.busy = Busy::None;
        }
        if (IsShutdown()) co_return;
        if (touched == 0)
            Push(EventKind::Error, "Мопс не нашёл звук у " + label + ". Подключи его в «Параметрах» → «Bluetooth и устройства».", dk);
        else if (done)
            Push(connect ? EventKind::Success : EventKind::Info, label + (connect ? " подключено. Гав!" : " отключено."), dk);
        else if (connect)
            Push(EventKind::Error, "Не дозвался " + label + ": оно далеко или выключено.", dk);
        else
            Push(EventKind::Error, label + " не захотело отключаться. Попробуй ещё раз.", dk);
    }

    winrt::fire_and_forget SetPowered(bool on)
    {
        auto self = shared_from_this();
        Active active(*this);
        co_await winrt::resume_background();
        try {
            const auto access = co_await wdr::Radio::RequestAccessAsync();
            if (access != wdr::RadioAccessStatus::Allowed) {
                Push(EventKind::Error, "Windows не разрешает приложениям управлять Bluetooth. Включи его в «Параметрах» → «Bluetooth и устройства».");
                co_return;
            }
            wdr::Radio radio{nullptr};
            {
                std::lock_guard<std::mutex> lk(m_mutex);
                radio = m_radio;
            }
            if (!radio) co_return;
            if (!on) StopDiscovery();
            const auto r = co_await radio.SetStateAsync(on ? wdr::RadioState::On : wdr::RadioState::Off);
            if (r != wdr::RadioAccessStatus::Allowed)
                Push(EventKind::Error, "Windows не дала переключить Bluetooth (возможно, включён режим «в самолёте»).");
        } catch (const winrt::hresult_error& e) {
            Push(EventKind::Error, "Не получилось переключить Bluetooth: " + Describe(e));
        } catch (...) {}
    }

private:
    // Счётчик живых корутин — Shutdown() ждёт, пока он не обнулится.
    struct Active {
        WinCore& core;
        explicit Active(WinCore& c) : core(c)
        {
            std::lock_guard<std::mutex> lk(core.m_mutex);
            ++core.m_active;
        }
        ~Active()
        {
            std::lock_guard<std::mutex> lk(core.m_mutex);
            if (--core.m_active == 0) core.m_idle.notify_all();
        }
        Active(const Active&) = delete;
        Active& operator=(const Active&) = delete;
    };

    bool IsShutdown()
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        return m_shutdown;
    }

    void Push(EventKind kind, std::string text, DeviceKind dk = DeviceKind::Unknown)
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        PushLocked(kind, std::move(text), dk);
    }

    void PushLocked(EventKind kind, std::string text, DeviceKind dk = DeviceKind::Unknown)
    {
        if (m_shutdown) return;
        m_events.push_back(Event{kind, std::move(text), dk});
        while (m_events.size() > 64) m_events.pop_front();
    }

    static std::string LabelLocked(const Rec& r)
    {
        return Quoted(r.d.name.empty() ? (r.d.address.empty() ? std::string("устройство") : r.d.address) : r.d.name);
    }

    // ---- Адаптер и радио --------------------------------------------------
    winrt::fire_and_forget RefreshAdapter()
    {
        auto self = shared_from_this();
        Active active(*this);
        co_await winrt::resume_background();
        try {
            const wdb::BluetoothAdapter adapter = co_await wdb::BluetoothAdapter::GetDefaultAsync();
            wdr::Radio radio{nullptr};
            if (adapter) radio = co_await adapter.GetRadioAsync();
            std::weak_ptr<WinCore> weak = weak_from_this();
            std::lock_guard<std::mutex> lk(m_mutex);
            if (m_shutdown) co_return;
            const bool hadAdapter = m_adapter.present;
            if (!adapter) {
                m_adapter = Adapter{};
                m_radioRevoker.revoke();
                m_radio = nullptr;
                m_discovering = false;
                m_status = "Windows не видит Bluetooth-адаптер. Проверь драйвер в Диспетчере устройств.";
                if (hadAdapter) PushLocked(EventKind::Warning, "Bluetooth-адаптер пропал. Мопс в растерянности.");
                co_return;
            }
            m_adapter.present = true;
            m_adapter.address = FormatAddress(adapter.BluetoothAddress());
            m_adapter.name = ComputerName();
            if (radio && radio != m_radio) {
                m_radioRevoker = radio.StateChanged(winrt::auto_revoke, [weak](const wdr::Radio& r, const wf::IInspectable&) {
                    if (auto s = weak.lock()) s->OnRadioState(r.State());
                });
                m_radio = radio;
            }
            ApplyRadioStateLocked(radio ? radio.State() : wdr::RadioState::Unknown, false);
            if (!hadAdapter && m_adapterKnown) PushLocked(EventKind::Success, "Мопс нашёл Bluetooth-адаптер!");
            m_adapterKnown = true;
        } catch (const winrt::hresult_error& e) {
            std::lock_guard<std::mutex> lk(m_mutex);
            m_status = "Windows Bluetooth не ответил: " + Describe(e);
        } catch (...) {
        }
    }

    void OnRadioState(wdr::RadioState state)
    {
        bool stopScan = false;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            if (m_shutdown) return;
            stopScan = ApplyRadioStateLocked(state, true);
        }
        if (stopScan) StopDiscovery();
    }

    // Возвращает true, если поиск надо остановить (радио выключилось).
    bool ApplyRadioStateLocked(wdr::RadioState state, bool announce)
    {
        const bool was = m_adapter.powered;
        m_adapter.powered = state == wdr::RadioState::On;
        m_adapter.canTogglePower = m_radio != nullptr && state != wdr::RadioState::Disabled;
        if (state == wdr::RadioState::Disabled)
            m_status = "Bluetooth отключён системой или режимом «в самолёте». Включи его в «Параметрах».";
        else
            m_status = "Windows Bluetooth (WinRT) · " + m_adapter.address;
        if (announce && was != m_adapter.powered)
            PushLocked(m_adapter.powered ? EventKind::Success : EventKind::Info,
                       m_adapter.powered ? "Блютуз включён — мопс проснулся!" : "Блютуз выключен. Мопс ушёл спать.");
        if (!m_adapter.powered) {
            for (auto& kv : m_devs) kv.second.d.connected = false;
            return m_discovering;
        }
        return false;
    }

    // Адаптер может появиться позже (USB-донгл) — следим за ними.
    winrt::fire_and_forget StartAdapterWatcher()
    {
        auto self = shared_from_this();
        Active active(*this);
        co_await winrt::resume_background();
        try {
            WatcherSlot slot;
            slot.watcher = wde::DeviceInformation::CreateWatcher(wdb::BluetoothAdapter::GetDeviceSelector());
            std::weak_ptr<WinCore> weak = weak_from_this();
            auto refresh = [weak](auto&&...) {
                if (auto s = weak.lock()) {
                    if (s->m_adapterWatchReady) s->RefreshAdapter();
                }
            };
            slot.added = slot.watcher.Added(winrt::auto_revoke, [refresh](const wde::DeviceWatcher&, const wde::DeviceInformation&) { refresh(); });
            slot.removed = slot.watcher.Removed(winrt::auto_revoke, [refresh](const wde::DeviceWatcher&, const wde::DeviceInformationUpdate&) { refresh(); });
            slot.completed = slot.watcher.EnumerationCompleted(winrt::auto_revoke, [weak](const wde::DeviceWatcher&, const wf::IInspectable&) {
                if (auto s = weak.lock()) s->m_adapterWatchReady = true;
            });
            slot.watcher.Start();
            std::lock_guard<std::mutex> lk(m_mutex);
            m_adapters = std::move(slot);
        } catch (...) {
            // не страшно: просто не узнаем о новом донгле без перезапуска
        }
    }

    // ---- Наблюдатели за устройствами --------------------------------------
    static std::vector<winrt::hstring> FullProps()
    {
        return {kAddrProp, kConnectedProp, kPairedProp, kRssiProp, kCodMajorProp, kCodMinorProp, kAppearanceProp, kContainerProp};
    }

    static std::vector<winrt::hstring> MinimalProps() { return {kAddrProp, kConnectedProp, kPairedProp, kRssiProp}; }

    static winrt::hstring Selector(bool paired)
    {
        return L"(" + wdb::BluetoothDevice::GetDeviceSelectorFromPairingState(paired) + L") OR (" +
               wdb::BluetoothLEDevice::GetDeviceSelectorFromPairingState(paired) + L")";
    }

    // Если какое-то свойство незнакомо этой версии Windows, просим поменьше.
    static wde::DeviceWatcher CreateDeviceWatcher(const winrt::hstring& aqs)
    {
        try {
            return wde::DeviceInformation::CreateWatcher(aqs, FullProps(), wde::DeviceInformationKind::AssociationEndpoint);
        } catch (const winrt::hresult_error&) {
            return wde::DeviceInformation::CreateWatcher(aqs, MinimalProps(), wde::DeviceInformationKind::AssociationEndpoint);
        }
    }

    WatcherSlot Hook(wde::DeviceWatcher w, Source src, uint64_t gen)
    {
        WatcherSlot slot;
        slot.watcher = w;
        std::weak_ptr<WinCore> weak = weak_from_this();
        slot.added = w.Added(winrt::auto_revoke, [weak, src, gen](const wde::DeviceWatcher&, const wde::DeviceInformation& info) {
            if (auto s = weak.lock()) s->OnAdded(src, gen, info);
        });
        slot.updated = w.Updated(winrt::auto_revoke, [weak, src, gen](const wde::DeviceWatcher&, const wde::DeviceInformationUpdate& u) {
            if (auto s = weak.lock()) s->OnUpdated(src, gen, u);
        });
        slot.removed = w.Removed(winrt::auto_revoke, [weak, src, gen](const wde::DeviceWatcher&, const wde::DeviceInformationUpdate& u) {
            if (auto s = weak.lock()) s->OnRemoved(src, gen, u);
        });
        slot.completed = w.EnumerationCompleted(winrt::auto_revoke, [weak, src](const wde::DeviceWatcher&, const wf::IInspectable&) {
            if (auto s = weak.lock()) {
                std::lock_guard<std::mutex> lk(s->m_mutex);
                if (src == Source::Paired) s->m_pairedReady = true;
            }
        });
        slot.stopped = w.Stopped(winrt::auto_revoke, [weak, src, gen](const wde::DeviceWatcher&, const wf::IInspectable&) {
            if (auto s = weak.lock()) s->OnStopped(src, gen);
        });
        return slot;
    }

    winrt::fire_and_forget StartPairedWatcher()
    {
        auto self = shared_from_this();
        Active active(*this);
        co_await winrt::resume_background();
        try {
            WatcherSlot slot = Hook(CreateDeviceWatcher(Selector(true)), Source::Paired, 0);
            slot.watcher.Start();
            std::lock_guard<std::mutex> lk(m_mutex);
            if (m_shutdown) {
                slot.Stop();
                co_return;
            }
            m_paired = std::move(slot);
        } catch (const winrt::hresult_error& e) {
            std::lock_guard<std::mutex> lk(m_mutex);
            m_status = "Мопс не смог получить список устройств: " + Describe(e);
        } catch (...) {
        }
    }

    winrt::fire_and_forget StartScanWatcher(uint64_t gen)
    {
        auto self = shared_from_this();
        Active active(*this);
        co_await winrt::resume_background();
        try {
            WatcherSlot slot = Hook(CreateDeviceWatcher(Selector(false)), Source::Scan, gen);
            slot.watcher.Start();
            bool stale = false;
            {
                std::lock_guard<std::mutex> lk(m_mutex);
                stale = m_shutdown || gen != m_scanGen || !m_discovering;
                if (!stale) m_scan = std::move(slot);
            }
            if (stale) slot.Stop();
        } catch (const winrt::hresult_error& e) {
            std::lock_guard<std::mutex> lk(m_mutex);
            if (gen == m_scanGen) m_discovering = false;
            PushLocked(EventKind::Error, "Мопс не смог начать поиск: " + Describe(e));
        } catch (...) {
            std::lock_guard<std::mutex> lk(m_mutex);
            if (gen == m_scanGen) m_discovering = false;
        }
    }

    winrt::fire_and_forget StopWatcherAsync(WatcherSlot slot)
    {
        auto self = shared_from_this();
        Active active(*this);
        co_await winrt::resume_background();
        slot.Stop();
    }

    void OnStopped(Source src, uint64_t gen)
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        if (src == Source::Scan && gen == m_scanGen && m_discovering) m_discovering = false;  // наблюдатель сдался сам
    }

    void OnAdded(Source src, uint64_t gen, const wde::DeviceInformation& info)
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        if (m_shutdown || (src == Source::Scan && gen != m_scanGen)) return;
        const std::string id = winrt::to_string(info.Id());
        Rec& r = m_devs[id];
        r.info = info;
        (src == Source::Paired ? r.inPaired : r.inScan) = true;
        if (src == Source::Scan) r.d.lastSeen = NowSeconds();
        Derive(r);
    }

    void OnUpdated(Source src, uint64_t gen, const wde::DeviceInformationUpdate& u)
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        if (m_shutdown || (src == Source::Scan && gen != m_scanGen)) return;
        auto it = m_devs.find(winrt::to_string(u.Id()));
        if (it == m_devs.end() || !it->second.info) return;
        Rec& r = it->second;
        const bool connected0 = r.d.connected;
        const bool paired0 = r.d.paired;
        try {
            r.info.Update(u);
        } catch (...) {
            return;
        }
        if (src == Source::Scan) r.d.lastSeen = NowSeconds();
        Derive(r);
        // Изменения «сами по себе»: не во время наших операций и не при первом обходе.
        if (!m_pairedReady || r.d.busy != Busy::None) return;
        if (!paired0 && r.d.paired) PushLocked(EventKind::Success, LabelLocked(r) + " теперь дружит с мопсом!", r.d.kind);
        if (r.d.paired && connected0 != r.d.connected) {
            if (r.d.connected) PushLocked(EventKind::Success, LabelLocked(r) + " подключилось. Гав!", r.d.kind);
            else PushLocked(EventKind::Info, LabelLocked(r) + " отключилось.", r.d.kind);
        }
    }

    void OnRemoved(Source src, uint64_t gen, const wde::DeviceInformationUpdate& u)
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        if (m_shutdown || (src == Source::Scan && gen != m_scanGen)) return;
        auto it = m_devs.find(winrt::to_string(u.Id()));
        if (it == m_devs.end()) return;
        (src == Source::Paired ? it->second.inPaired : it->second.inScan) = false;
        if (src == Source::Paired) it->second.d.paired = false;
        if (!it->second.inPaired && !it->second.inScan && it->second.d.busy == Busy::None) {
            if (m_prompt && m_prompt->deviceId == it->first) m_prompt.reset();
            m_devs.erase(it);
        }
    }

    // Снимок Device из свойств DeviceInformation (под мьютексом).
    void Derive(Rec& r)
    {
        Device& d = r.d;
        const auto props = r.info.Properties();
        auto get = [&](const wchar_t* key) { return Lookup(props, key); };
        d.id = winrt::to_string(r.info.Id());
        d.address = Upper(AsString(get(kAddrProp)));
        std::string name = winrt::to_string(r.info.Name());
        if (Upper(name) == d.address) name.clear();
        d.name = name;
        bool paired = false;
        try { paired = r.info.Pairing().IsPaired(); } catch (...) {}
        if (auto p = AsBool(get(kPairedProp))) paired = *p;
        d.paired = paired || r.inPaired;
        d.connected = AsBool(get(kConnectedProp)).value_or(false);
        if (auto rssi = AsInt(get(kRssiProp)); rssi && *rssi < 0 && *rssi > -127) {
            d.hasRssi = true;
            d.rssi = int(*rssi);
            d.lastSeen = NowSeconds();
        } else {
            d.hasRssi = false;
        }
        DeviceKind k = DeviceKind::Unknown;
        if (auto major = AsInt(get(kCodMajorProp))) {
            const uint32_t minor = uint32_t(AsInt(get(kCodMinorProp)).value_or(0));
            k = KindFromClassOfDevice(((uint32_t(*major) & 0x1Fu) << 8) | ((minor & 0x3Fu) << 2));
        }
        if (k == DeviceKind::Unknown)
            if (auto app = AsInt(get(kAppearanceProp))) k = KindFromAppearance(uint16_t(*app));
        d.kind = k;
        d.lowEnergy = d.id.rfind("BluetoothLE#", 0) == 0;
        d.canTrust = false;
        d.canConnect = !d.lowEnergy && d.paired && (k == DeviceKind::Headphones || k == DeviceKind::Speaker);
        if (auto c = get(kContainerProp)) {
            if (auto g = c.try_as<wf::IReference<winrt::guid>>()) {
                r.container = g.Value();
                r.hasContainer = true;
            }
        }
    }

    // ---- Агент сопряжения -------------------------------------------------
    void OnPairingRequested(const std::string& id, const wde::DevicePairingRequestedEventArgs& args)
    {
        wde::DevicePairingKinds kind = wde::DevicePairingKinds::None;
        std::string pin;
        try {
            kind = args.PairingKind();
            pin = winrt::to_string(args.Pin());
        } catch (...) {
            return;
        }
        const bool sixDigits = pin.size() == 6 && std::all_of(pin.begin(), pin.end(), [](char c) { return c >= '0' && c <= '9'; });

        PairingPrompt p;
        p.deviceId = id;
        wf::Deferral deferral{nullptr};
        switch (kind) {
        case wde::DevicePairingKinds::DisplayPin:
            // Код набирают на самом устройстве — Windows ждёт, мы только показываем.
            try { args.Accept(); } catch (...) { return; }
            if (sixDigits) {
                p.kind = PromptKind::DisplayPasskey;
                p.passkey = uint32_t(std::stoul(pin));
            } else {
                p.kind = PromptKind::DisplayPin;
                p.pin = pin;
            }
            break;
        case wde::DevicePairingKinds::ConfirmPinMatch:
            p.kind = PromptKind::ConfirmPasskey;
            p.passkey = sixDigits ? uint32_t(std::stoul(pin)) : 0;
            break;
        case wde::DevicePairingKinds::ProvidePin:
            p.kind = PromptKind::EnterPin;
            break;
        case wde::DevicePairingKinds::ConfirmOnly:
            p.kind = PromptKind::Authorize;
            break;
        default:
            return;  // неизвестный вид — не принимаем, Windows сочтёт это отказом
        }
        if (p.kind != PromptKind::DisplayPasskey && p.kind != PromptKind::DisplayPin) {
            try { deferral = args.GetDeferral(); } catch (...) { return; }
        }

        std::optional<PendingRequest> superseded;
        bool refuse = false;
        {
            std::lock_guard<std::mutex> lk(m_mutex);
            if (m_shutdown) {
                refuse = true;
            } else {
                p.id = ++m_promptCounter;
                auto it = m_devs.find(id);
                if (it != m_devs.end()) {
                    p.deviceName = it->second.d.name.empty() ? it->second.d.address : it->second.d.name;
                    p.deviceKind = it->second.d.kind;
                } else {
                    p.deviceName = "Устройство";
                }
                if (deferral) {
                    if (m_req) {
                        superseded = std::move(m_req);
                        m_req.reset();
                    }
                    PendingRequest req;
                    req.args = args;
                    req.deferral = deferral;
                    req.kind = p.kind;
                    req.promptId = p.id;
                    req.id = id;
                    m_req = std::move(req);
                }
                m_prompt = p;
            }
        }
        if (refuse && deferral) {
            try { deferral.Complete(); } catch (...) {}
        }
        if (superseded) {
            try { superseded->deferral.Complete(); } catch (...) {}
        }
    }

    // ---- Батарейки --------------------------------------------------------
    // Раз в минуту спрашиваем Windows о заряде сопряжённых устройств.
    winrt::fire_and_forget BatteryLoop()
    {
        auto self = shared_from_this();
        Active active(*this);
        co_await winrt::resume_background();
        for (int round = 0; !IsShutdown(); ++round) {
            std::vector<std::pair<std::string, winrt::guid>> targets;
            {
                std::lock_guard<std::mutex> lk(m_mutex);
                for (auto& kv : m_devs)
                    if (kv.second.d.paired && kv.second.hasContainer) targets.emplace_back(kv.first, kv.second.container);
            }
            bool unsupported = false;
            for (auto& t : targets) {
                if (IsShutdown()) break;
                int best = -1;
                try {
                    // to_hstring(guid) уже даёт «{...}» с фигурными скобками
                    const winrt::hstring aqs = L"System.Devices.ContainerId:=\"" + winrt::to_hstring(t.second) + L"\"";
                    const auto found = co_await wde::DeviceInformation::FindAllAsync(
                        aqs, std::vector<winrt::hstring>{kBatteryProp}, wde::DeviceInformationKind::Device);
                    for (const auto& di : found)
                        if (auto v = AsInt(Lookup(di.Properties(), kBatteryProp))) best = std::max(best, int(*v));
                } catch (...) {
                    unsupported = true;  // эта Windows не знает такого свойства
                    break;
                }
                std::lock_guard<std::mutex> lk(m_mutex);
                auto it = m_devs.find(t.first);
                if (it != m_devs.end() && best >= 0 && best <= 100) it->second.d.battery = best;
            }
            if (unsupported) co_return;
            // Первые проходы почаще — устройства только что нашлись.
            const auto wait = round < 3 ? std::chrono::seconds(5) : std::chrono::seconds(60);
            co_await winrt::resume_on_signal(m_wake, wait);
        }
    }

    // ---- Данные -----------------------------------------------------------
    std::mutex                    m_mutex;
    std::condition_variable       m_idle;
    int                           m_active = 0;
    bool                          m_shutdown = false;
    HANDLE                        m_wake = nullptr;

    Adapter                       m_adapter;
    bool                          m_adapterKnown = false;
    std::atomic<bool>             m_adapterWatchReady{false};
    bool                          m_discovering = false;
    bool                          m_pairedReady = false;
    uint64_t                      m_scanGen = 0;
    std::string                   m_status;
    std::deque<Event>             m_events;
    std::map<std::string, Rec>    m_devs;
    std::optional<PairingPrompt>  m_prompt;
    std::optional<PendingRequest> m_req;
    uint64_t                      m_promptCounter = 0;
    std::map<std::string, wf::IAsyncOperation<wde::DevicePairingResult>> m_pairOps;

    wdr::Radio                    m_radio{nullptr};
    wdr::Radio::StateChanged_revoker m_radioRevoker;
    WatcherSlot                   m_paired, m_scan, m_adapters;
};

// ---------------------------------------------------------------------------
// Обёртка-бэкенд для UI
// ---------------------------------------------------------------------------
class WinRTBackend final : public Backend {
public:
    explicit WinRTBackend(std::shared_ptr<WinCore> core)
        : m_core(std::move(core))
    {
        m_core->Start();
    }

    ~WinRTBackend() override
    {
        // Останавливаем в отдельном MTA-потоке: так не важно, в каком COM-режиме главный поток.
        std::thread([core = m_core] {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            core->Shutdown();
            winrt::uninit_apartment();
        }).join();
    }

    const char* Name() const override { return "Windows"; }

    Adapter GetAdapter() override                         { return m_core->GetAdapter(); }
    std::vector<Device> GetDevices() override             { return m_core->GetDevices(); }
    std::optional<PairingPrompt> GetPrompt() override     { return m_core->GetPrompt(); }
    std::vector<Event> PollEvents() override              { return m_core->DrainEvents(); }
    std::string StatusLine() override                     { return m_core->StatusLine(); }

    void SetPowered(bool on) override                     { m_core->SetPowered(on); }
    void StartDiscovery() override                        { m_core->StartDiscovery(); }
    void StopDiscovery() override                         { m_core->StopDiscovery(); }
    void Pair(const std::string& id) override             { m_core->Pair(id); }
    void CancelPairing(const std::string& id) override    { m_core->CancelPairing(id); }
    void Connect(const std::string& id) override          { m_core->ConnectAudio(id, true); }
    void Disconnect(const std::string& id) override       { m_core->ConnectAudio(id, false); }
    void Remove(const std::string& id) override           { m_core->Remove(id); }
    void SetTrusted(const std::string&, bool) override    {}  // в Windows нет такого понятия

    void RespondPrompt(uint64_t promptId, bool accept, const std::string& input) override
    {
        m_core->Respond(promptId, accept, input);
    }

private:
    std::shared_ptr<WinCore> m_core;
};

} // namespace

std::unique_ptr<Backend> CreateWinRTBackend(std::string& why)
{
    // Проверяем, что Bluetooth-API WinRT вообще есть (Windows 10 и новее).
    bool ok = false;
    std::thread([&] {
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            ok = !wdb::BluetoothAdapter::GetDeviceSelector().empty();
            winrt::uninit_apartment();
        } catch (const winrt::hresult_error& e) {
            why = "Bluetooth-API Windows недоступен (" + Describe(e) + "). Нужна Windows 10 или новее.";
        } catch (...) {
            why = "Bluetooth-API Windows недоступен. Нужна Windows 10 или новее.";
        }
    }).join();
    if (!ok) {
        if (why.empty()) why = "Bluetooth-API Windows недоступен. Нужна Windows 10 или новее.";
        return nullptr;
    }
    return std::make_unique<WinRTBackend>(std::make_shared<WinCore>());
}

} // namespace bt
