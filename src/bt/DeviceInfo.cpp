// Классификация устройств и мелкие утилиты, общие для всех бэкендов.
#include "Bluetooth.h"

#include <chrono>
#include <cstdio>

namespace bt {

const char* KindName(DeviceKind k)
{
    switch (k) {
    case DeviceKind::Keyboard:   return "Клавиатура";
    case DeviceKind::Mouse:      return "Мышь";
    case DeviceKind::Gamepad:    return "Геймпад";
    case DeviceKind::Headphones: return "Наушники";
    case DeviceKind::Speaker:    return "Колонка";
    case DeviceKind::Phone:      return "Телефон";
    case DeviceKind::Computer:   return "Компьютер";
    case DeviceKind::Watch:      return "Часы";
    case DeviceKind::Tablet:     return "Планшет / перо";
    case DeviceKind::Tv:         return "Телевизор";
    case DeviceKind::Printer:    return "Принтер";
    default:                     return "Непонятный зверь";
    }
}

const char* KindNamePlural(DeviceKind k)
{
    switch (k) {
    case DeviceKind::Keyboard:   return "Клавиатуры";
    case DeviceKind::Mouse:      return "Мыши";
    case DeviceKind::Gamepad:    return "Геймпады";
    case DeviceKind::Headphones: return "Наушники";
    case DeviceKind::Speaker:    return "Колонки";
    case DeviceKind::Phone:      return "Телефоны";
    case DeviceKind::Computer:   return "Компьютеры";
    case DeviceKind::Watch:      return "Часы";
    case DeviceKind::Tablet:     return "Планшеты";
    case DeviceKind::Tv:         return "Телевизоры";
    case DeviceKind::Printer:    return "Принтеры";
    default:                     return "Прочее";
    }
}

// Class of Device: биты 8..12 — основной класс, 2..7 — подкласс.
DeviceKind KindFromClassOfDevice(uint32_t cod)
{
    const uint32_t major = (cod >> 8) & 0x1F;
    const uint32_t minor = (cod >> 2) & 0x3F;
    switch (major) {
    case 0x01: return DeviceKind::Computer;
    case 0x02: return DeviceKind::Phone;
    case 0x04: // Audio/Video
        switch (minor) {
        case 0x01: case 0x02: case 0x06: case 0x07: case 0x08: return DeviceKind::Headphones;
        case 0x05: case 0x0A: return DeviceKind::Speaker;
        case 0x0E: case 0x0F: case 0x09: return DeviceKind::Tv;
        case 0x12: return DeviceKind::Gamepad;
        default:   return DeviceKind::Headphones;
        }
    case 0x05: { // Peripheral
        const uint32_t hi = (minor >> 4) & 0x3;
        const uint32_t lo = minor & 0x0F;
        if (lo == 0x01 || lo == 0x02) return DeviceKind::Gamepad;
        if (lo == 0x05 || lo == 0x07) return DeviceKind::Tablet;
        if (hi == 0x1 || hi == 0x3) return DeviceKind::Keyboard;
        if (hi == 0x2) return DeviceKind::Mouse;
        return DeviceKind::Unknown;
    }
    case 0x06: // Imaging
        if (minor & 0x20) return DeviceKind::Printer;
        if (minor & 0x04) return DeviceKind::Tv;
        return DeviceKind::Unknown;
    case 0x07: return DeviceKind::Watch;   // Wearable
    case 0x08: return DeviceKind::Gamepad; // Toy
    default:   return DeviceKind::Unknown;
    }
}

// GAP Appearance (BLE): категория = старшие 10 бит.
DeviceKind KindFromAppearance(uint16_t appearance)
{
    const uint16_t cat = appearance >> 6;
    const uint16_t sub = appearance & 0x3F;
    switch (cat) {
    case 0x001: return DeviceKind::Phone;
    case 0x002: return DeviceKind::Computer;
    case 0x003: return DeviceKind::Watch;
    case 0x005: return DeviceKind::Tv;
    case 0x00A: return DeviceKind::Speaker;
    case 0x00F: // HID
        switch (sub) {
        case 0x01: return DeviceKind::Keyboard;
        case 0x02: case 0x09: return DeviceKind::Mouse;
        case 0x03: case 0x04: return DeviceKind::Gamepad;
        case 0x05: case 0x07: return DeviceKind::Tablet;
        default:   return DeviceKind::Keyboard;
        }
    case 0x021: return DeviceKind::Speaker;      // Audio Sink
    case 0x025: return DeviceKind::Headphones;   // Wearable Audio Device
    case 0x029: return DeviceKind::Printer;
    default:    return DeviceKind::Unknown;
    }
}

DeviceKind KindFromBlueZIcon(const std::string& icon)
{
    if (icon == "input-keyboard")    return DeviceKind::Keyboard;
    if (icon == "input-mouse")       return DeviceKind::Mouse;
    if (icon == "input-gaming")      return DeviceKind::Gamepad;
    if (icon == "input-tablet")      return DeviceKind::Tablet;
    if (icon == "audio-headset" || icon == "audio-headphones") return DeviceKind::Headphones;
    if (icon == "audio-card" || icon == "multimedia-player")   return DeviceKind::Speaker;
    if (icon == "phone" || icon == "modem")                    return DeviceKind::Phone;
    if (icon == "computer")          return DeviceKind::Computer;
    if (icon == "video-display")     return DeviceKind::Tv;
    if (icon == "printer" || icon == "scanner") return DeviceKind::Printer;
    return DeviceKind::Unknown;
}

std::string FormatAddress(uint64_t addr)
{
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X",
                  unsigned((addr >> 40) & 0xFF), unsigned((addr >> 32) & 0xFF),
                  unsigned((addr >> 24) & 0xFF), unsigned((addr >> 16) & 0xFF),
                  unsigned((addr >> 8) & 0xFF),  unsigned(addr & 0xFF));
    return buf;
}

double NowSeconds()
{
    using namespace std::chrono;
    static const steady_clock::time_point start = steady_clock::now();
    return duration<double>(steady_clock::now() - start).count();
}

int SignalLevel(const Device& d)
{
    if (!d.hasRssi) return d.connected ? 4 : -1;
    if (d.rssi >= -55) return 4;
    if (d.rssi >= -67) return 3;
    if (d.rssi >= -78) return 2;
    if (d.rssi >= -90) return 1;
    return 0;
}

std::string BusyText(Busy b)
{
    switch (b) {
    case Busy::Pairing:       return "Знакомимся…";
    case Busy::Connecting:    return "Подключаемся…";
    case Busy::Disconnecting: return "Отключаемся…";
    case Busy::Removing:      return "Забываем…";
    default:                  return {};
    }
}

std::string Quoted(const std::string& name)
{
    std::string inner;
    inner.reserve(name.size() + 8);
    for (size_t i = 0; i < name.size();) {
        if (name.compare(i, 2, "\xC2\xAB") == 0) { inner += "\xE2\x80\x9E"; i += 2; }       // « → „
        else if (name.compare(i, 2, "\xC2\xBB") == 0) { inner += "\xE2\x80\x9C"; i += 2; }  // » → “
        else inner += name[i++];
    }
    return "\xC2\xAB" + inner + "\xC2\xBB";
}

} // namespace bt
