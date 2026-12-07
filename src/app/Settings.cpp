#include "Settings.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

fs::path Settings::ConfigDir()
{
    fs::path dir;
#if defined(_WIN32)
    if (const wchar_t* appdata = _wgetenv(L"APPDATA")) dir = fs::path(appdata) / L"PugTooth";
#elif defined(__APPLE__)
    if (const char* home = std::getenv("HOME")) dir = fs::path(home) / "Library" / "Application Support" / "PugTooth";
#else
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) dir = fs::path(xdg) / "pugtooth";
    else if (const char* home = std::getenv("HOME")) dir = fs::path(home) / ".config" / "pugtooth";
#endif
    if (dir.empty()) return {};
    std::error_code ec;
    fs::create_directories(dir, ec);
    return ec ? fs::path() : dir;
}

std::string Settings::PathText(const fs::path& p)
{
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

std::string Settings::Serialize() const
{
    std::ostringstream o;
    o << "# Мопстуз — настройки\n";
    o << "dark_theme=" << darkTheme << "\n";
    o << "live_wallpaper=" << liveWallpaper << "\n";
    o << "simple_glass=" << simpleGlass << "\n";
    o << "blur=" << blur << "\n";
    o << "refraction=" << refraction << "\n";
    o << "specular=" << specular << "\n";
    o << "tint=" << tint << "\n";
    o << "ui_zoom=" << uiZoom << "\n";
    o << "scan_on_start=" << scanOnStart << "\n";
    o << "scan_timeout=" << scanTimeout << "\n";
    o << "auto_trust=" << autoTrust << "\n";
    o << "auto_connect=" << autoConnect << "\n";
    o << "show_unnamed=" << showUnnamed << "\n";
    o << "demo_mode=" << demoMode << "\n";
    return o.str();
}

bool Settings::Load()
{
    const fs::path dir = ConfigDir();
    if (dir.empty()) return false;
    std::ifstream in(dir / "settings.ini");
    if (!in) return false;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        auto B = [&](bool& dst) { dst = (v == "1" || v == "true"); };
        auto F = [&](float& dst, float lo, float hi) {
            try { const float f = std::stof(v); if (f >= lo && f <= hi) dst = f; } catch (...) {}
        };
        if (k == "dark_theme") B(darkTheme);
        else if (k == "live_wallpaper") B(liveWallpaper);
        else if (k == "simple_glass") B(simpleGlass);
        else if (k == "blur") F(blur, 0.f, 2.f);
        else if (k == "refraction") F(refraction, 0.f, 2.f);
        else if (k == "specular") F(specular, 0.f, 2.f);
        else if (k == "tint") F(tint, 0.f, 2.f);
        else if (k == "ui_zoom") F(uiZoom, 0.75f, 1.75f);
        else if (k == "scan_on_start") B(scanOnStart);
        else if (k == "scan_timeout") { try { scanTimeout = std::max(0, std::min(600, std::stoi(v))); } catch (...) {} }
        else if (k == "auto_trust") B(autoTrust);
        else if (k == "auto_connect") B(autoConnect);
        else if (k == "show_unnamed") B(showUnnamed);
        else if (k == "demo_mode") B(demoMode);
    }
    return true;
}

bool Settings::Save() const
{
    const fs::path dir = ConfigDir();
    if (dir.empty()) return false;
    std::ofstream out(dir / "settings.ini", std::ios::trunc);
    if (!out) return false;
    out << Serialize();
    return bool(out);
}
