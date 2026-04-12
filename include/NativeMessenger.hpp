#ifndef NATIVE_MESSENGER_HPP
#define NATIVE_MESSENGER_HPP

#include <string>
#include <cstddef>

// All messages are length-prefixed JSON (Chrome Native Messaging protocol)
// 4-byte little-endian uint32 length header + UTF-8 JSON body

class NativeMessenger {
public:
    // Read one message from stdin; blocks until available
    // Returns empty string on EOF/error
    std::string ReadMessage();

    // Write one message to stdout
    void WriteMessage(const std::string& jsonPayload);

private:
    std::string _ReadExact(size_t bytes);
};

#endif // NATIVE_MESSENGER_HPP
