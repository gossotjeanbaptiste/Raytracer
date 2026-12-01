#include "network/socket.hpp"
#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

using namespace RayTracer;

Socket::~Socket()
{
    close();
}

Socket::Socket(Socket &&other) noexcept : fd(other.fd)
{
    other.fd = -1;
}

Socket &Socket::operator=(Socket &&other) noexcept
{
    if (this != &other) {
        close();
        fd = other.fd;
        other.fd = -1;
    }
    return *this;
}

void Socket::close()
{
    if (fd >= 0) {
        ::close(fd);
        fd = -1;
    }
}

Socket Socket::connectTo(const std::string &host, int port, int timeoutSeconds, std::string &error)
{
    addrinfo hints;
    std::memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo *result = nullptr;
    int rc = getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &result);
    if (rc != 0 || result == nullptr) {
        error = std::string("cannot resolve host: ") + gai_strerror(rc);
        return Socket();
    }
    Socket sock(::socket(result->ai_family, result->ai_socktype, result->ai_protocol));
    if (!sock.isValid()) {
        freeaddrinfo(result);
        error = std::strerror(errno);
        return Socket();
    }
    // Non-blocking connect so that an unreachable worker does not freeze the render.
    int flags = fcntl(sock.fd, F_GETFL, 0);
    fcntl(sock.fd, F_SETFL, flags | O_NONBLOCK);
    rc = ::connect(sock.fd, result->ai_addr, result->ai_addrlen);
    freeaddrinfo(result);
    if (rc < 0 && errno != EINPROGRESS) {
        error = std::strerror(errno);
        return Socket();
    }
    if (rc < 0) {
        pollfd pfd{sock.fd, POLLOUT, 0};
        if (poll(&pfd, 1, timeoutSeconds * 1000) <= 0) {
            error = "connection timed out";
            return Socket();
        }
        int soError = 0;
        socklen_t len = sizeof(soError);
        getsockopt(sock.fd, SOL_SOCKET, SO_ERROR, &soError, &len);
        if (soError != 0) {
            error = std::strerror(soError);
            return Socket();
        }
    }
    fcntl(sock.fd, F_SETFL, flags);
    int one = 1;
    setsockopt(sock.fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    return sock;
}

Socket Socket::listenOn(int port, std::string &error)
{
    Socket sock(::socket(AF_INET, SOCK_STREAM, 0));
    if (!sock.isValid()) {
        error = std::strerror(errno);
        return Socket();
    }
    int one = 1;
    setsockopt(sock.fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in addr;
    std::memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(static_cast<std::uint16_t>(port));
    if (::bind(sock.fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) < 0
        || ::listen(sock.fd, 4) < 0) {
        error = std::strerror(errno);
        return Socket();
    }
    return sock;
}

Socket Socket::accept() const
{
    int client = ::accept(fd, nullptr, nullptr);
    if (client >= 0) {
        int one = 1;
        setsockopt(client, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    }
    return Socket(client);
}

void Socket::setReceiveTimeout(int seconds)
{
    timeval tv;
    tv.tv_sec = seconds;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
}

bool Socket::sendAll(const void *data, std::size_t size)
{
    const char *ptr = static_cast<const char *>(data);
    while (size > 0) {
        // MSG_NOSIGNAL: a closed peer returns an error instead of killing us with SIGPIPE.
        ssize_t sent = ::send(fd, ptr, size, MSG_NOSIGNAL);
        if (sent < 0 && errno == EINTR)
            continue;
        if (sent <= 0)
            return false;
        ptr += sent;
        size -= static_cast<std::size_t>(sent);
    }
    return true;
}

bool Socket::recvAll(void *data, std::size_t size)
{
    char *ptr = static_cast<char *>(data);
    while (size > 0) {
        ssize_t got = ::recv(fd, ptr, size, 0);
        if (got < 0 && errno == EINTR)
            continue;
        if (got <= 0)
            return false;
        ptr += got;
        size -= static_cast<std::size_t>(got);
    }
    return true;
}

bool Socket::sendU32(std::uint32_t value)
{
    std::uint32_t net = htonl(value);
    return sendAll(&net, sizeof(net));
}

bool Socket::recvU32(std::uint32_t &value)
{
    std::uint32_t net = 0;
    if (!recvAll(&net, sizeof(net)))
        return false;
    value = ntohl(net);
    return true;
}

bool Socket::sendString(const std::string &text)
{
    return sendU32(static_cast<std::uint32_t>(text.size())) && sendAll(text.data(), text.size());
}

bool Socket::recvString(std::string &text, std::uint32_t maxSize)
{
    std::uint32_t size = 0;
    if (!recvU32(size) || size > maxSize)
        return false;
    text.assign(size, '\0');
    return size == 0 || recvAll(&text[0], size);
}
