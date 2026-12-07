#pragma once

#include <filesystem>
#include <string>

struct Settings {
    bool  darkTheme     = false;
    bool  liveWallpaper = true;
    bool  simpleGlass   = false;
    float blur          = 1.0f;
    float refraction    = 1.0f;
    float specular      = 1.0f;
    float tint          = 1.0f;
    float uiZoom        = 1.0f;
    bool  scanOnStart   = true;
    int   scanTimeout   = 60;   // секунд, 0 — без ограничения
    bool  autoTrust     = true;
    bool  autoConnect   = true;
    bool  showUnnamed   = false;
    bool  demoMode      = false;

    bool Load();
    bool Save() const;
    std::string Serialize() const;

    // Папка настроек (создаётся при необходимости). Пустой путь — не удалось.
    static std::filesystem::path ConfigDir();

    // Путь в UTF-8 (одинаково для C++17 и C++20, где u8string() стал std::u8string).
    static std::string PathText(const std::filesystem::path& p);
};
