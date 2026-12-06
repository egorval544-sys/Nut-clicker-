#pragma once

#include <string>

namespace gfx {

// Сохраняет RGBA8 (строки сверху вниз) в PNG без сжатия. Нужна для скриншотов.
bool WritePng(const std::string& path, int width, int height, const unsigned char* rgba);

} // namespace gfx
