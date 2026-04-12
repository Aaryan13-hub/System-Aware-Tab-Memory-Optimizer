#include "NativeMessenger.hpp"
#include <cstdint>
#include <cstring>
#include <iostream>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#endif

std::string NativeMessenger::_ReadExact(size_t bytes) {
    std::string buf(bytes, '\0');
    if (!std::cin.read(&buf[0], static_cast<std::streamsize>(bytes)))
        return {};
    return buf;
}

std::string NativeMessenger::ReadMessage() {
#ifdef _WIN32
    _setmode(0, _O_BINARY);
    _setmode(1, _O_BINARY);
#endif
    std::string header = _ReadExact(4);
    if (header.size() < 4) return {};

    uint32_t length = 0;
    std::memcpy(&length, header.data(), 4);  // little-endian on x86/x64

    return _ReadExact(length);
}

void NativeMessenger::WriteMessage(const std::string& jsonPayload) {
    uint32_t length = static_cast<uint32_t>(jsonPayload.size());
    std::cout.write(reinterpret_cast<const char*>(&length), 4);
    std::cout.write(jsonPayload.data(), static_cast<std::streamsize>(length));
    std::cout.flush();
}
