#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace RayTracer {
    // Small RAII wrapper around a POSIX TCP socket (libc only, allowed by the subject).
    // All send / receive helpers loop until every byte is transferred and return false
    // on error or disconnection instead of throwing, so callers can recover.
    class Socket {
        private:
            int fd = -1;

        public:
            Socket() = default;
            explicit Socket(int descriptor) : fd(descriptor) {}
            ~Socket();
            Socket(const Socket &) = delete;
            Socket &operator=(const Socket &) = delete;
            Socket(Socket &&other) noexcept;
            Socket &operator=(Socket &&other) noexcept;

            bool isValid() const { return fd >= 0; }
            void close();

            // Client side: connect with a timeout (seconds). Returns an invalid socket on failure.
            static Socket connectTo(const std::string &host, int port, int timeoutSeconds, std::string &error);
            // Server side: listening socket on all interfaces.
            static Socket listenOn(int port, std::string &error);
            Socket accept() const;

            void setReceiveTimeout(int seconds);

            bool sendAll(const void *data, std::size_t size);
            bool recvAll(void *data, std::size_t size);
            bool sendU32(std::uint32_t value);
            bool recvU32(std::uint32_t &value);
            // Length-prefixed string / byte buffer (max `maxSize` bytes accepted on receive)
            bool sendString(const std::string &text);
            bool recvString(std::string &text, std::uint32_t maxSize);
    };
}
