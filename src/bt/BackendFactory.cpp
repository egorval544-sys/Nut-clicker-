#include "Bluetooth.h"

namespace bt {

#if defined(PUGTOOTH_HAVE_BLUEZ)
std::unique_ptr<Backend> CreateBlueZBackend(std::string& why);
#endif
#if defined(PUGTOOTH_HAVE_WINRT)
std::unique_ptr<Backend> CreateWinRTBackend(std::string& why);
#endif

bool HasNativeBackend()
{
#if defined(PUGTOOTH_HAVE_BLUEZ) || defined(PUGTOOTH_HAVE_WINRT)
    return true;
#else
    return false;
#endif
}

std::unique_ptr<Backend> CreateNativeBackend(std::string& why)
{
#if defined(PUGTOOTH_HAVE_BLUEZ)
    return CreateBlueZBackend(why);
#elif defined(PUGTOOTH_HAVE_WINRT)
    return CreateWinRTBackend(why);
#else
    why = "Эта сборка умеет только демо-режим (нет поддержки Bluetooth для этой ОС).";
    return nullptr;
#endif
}

} // namespace bt
