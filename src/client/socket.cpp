#include <string>
#include <vector>
#include <cstdint>
#include <cstddef>
#include <sys/types.h>

class MarketDataSocket {
public:
    MarketDataSocket() = default;
    ~MarketDataSocket();

    // Connects to the host/port with a timeout. Configures O_NONBLOCK and initial options.
    bool connect(const std::string& host, uint16_t port, uint32_t timeout_ms = 5000);

    // Non-blocking recv() into the buffer
    ssize_t receive(void* buffer, size_t max_len);

    // Formats and sends subscription requests reliably over non-blocking socket loop
    bool send_subscription(const std::vector<uint16_t>& symbol_ids);

    // 10 attempts max with exponential backoff delay_ms = min(100 * 2^attempt, 30000)
    bool reconnect_with_backoff(const std::string& host, uint16_t port);

    bool is_connected() const;
    void disconnect();

    // Socket Options Configuration
    bool set_tcp_nodelay(bool enable);
    bool set_recv_buffer_size(size_t size);
    bool set_socket_priority(int priority);
    bool setup_keepalive();

    // Export internal file descriptor for the external client epoll event loop
    int fd() const;

private:
    int fd_ = -1;
    bool connected_ = false;
    std::string last_host_;
    uint16_t last_port_ = 0;
};

#pragma once
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/select.h>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <iostream>

MarketDataSocket::~MarketDataSocket() {
    disconnect();
}

void MarketDataSocket::disconnect() {
    if (fd_ >= 0) {
        close(fd_);
        fd_ = -1;
    }
    connected_ = false;
}

bool MarketDataSocket::is_connected() const {
    return connected_;
}

int MarketDataSocket::fd() const {
    return fd_;
}

bool MarketDataSocket::set_tcp_nodelay(bool enable) {
    if (fd_ < 0) return false;
    int flag = enable ? 1 : 0;
    return (setsockopt(fd_, IPPROTO_TCP, TCP_NODELAY, &flag, sizeof(flag)) == 0);
}

bool MarketDataSocket::set_recv_buffer_size(size_t size) {
    if (fd_ < 0) return false;
    int optval = static_cast<int>(size);
    return (setsockopt(fd_, SOL_SOCKET, SO_RCVBUF, &optval, sizeof(optval)) == 0);
}

bool MarketDataSocket::set_socket_priority(int priority) {
    if (fd_ < 0) return false;
    return (setsockopt(fd_, SOL_SOCKET, SO_PRIORITY, &priority, sizeof(priority)) == 0);
}

bool MarketDataSocket::setup_keepalive() {
    if (fd_ < 0) return false;
    int optval = 1;
    if (setsockopt(fd_, SOL_SOCKET, SO_KEEPALIVE, &optval, sizeof(optval)) < 0) return false;

#ifdef TCP_KEEPIDLE
    int idle = 5;
    setsockopt(fd_, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle));
#endif
#ifdef TCP_KEEPINTVL
    int intvl = 1;
    setsockopt(fd_, IPPROTO_TCP, TCP_KEEPINTVL, &intvl, sizeof(intvl));
#endif
#ifdef TCP_KEEPCNT
    int cnt = 3;
    setsockopt(fd_, IPPROTO_TCP, TCP_KEEPCNT, &cnt, sizeof(cnt));
#endif
    return true;
}

bool MarketDataSocket::connect(const std::string& host, uint16_t port, uint32_t timeout_ms) {
    disconnect();

    last_host_ = host;
    last_port_ = port;

    fd_ = socket(AF_INET, SOCK_STREAM, 0);
    if (fd_ < 0) return false;

    // Create O_NONBLOCK socket
    int flags = fcntl(fd_, F_GETFL, 0);
    fcntl(fd_, F_SETFL, flags | O_NONBLOCK);

    struct sockaddr_in server_addr;
    std::memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(port);
    if (inet_pton(AF_INET, host.c_str(), &server_addr.sin_addr) <= 0) {
        disconnect();
        return false;
    }

    // Connect() then use select/epoll for timeout execution capability
    int res = ::connect(fd_, (struct sockaddr*)&server_addr, sizeof(server_addr));
    if (res < 0) {
        if (errno == EINPROGRESS) {
            fd_set set;
            FD_ZERO(&set);
            FD_SET(fd_, &set);

            struct timeval tv;
            tv.tv_sec = timeout_ms / 1000;
            tv.tv_usec = (timeout_ms % 1000) * 1000;

            res = select(fd_ + 1, nullptr, &set, nullptr, &tv);
            if (res > 0) {
                int so_error;
                socklen_t len = sizeof(so_error);
                getsockopt(fd_, SOL_SOCKET, SO_ERROR, &so_error, &len);
                if (so_error != 0) {
                    disconnect();
                    return false;
                }
            } else {
                // Timeout or Error internally limits 
                disconnect();
                return false;
            }
        } else {
            disconnect();
            return false;
        }
    }

    connected_ = true;

    // Direct performance overrides mapping precisely to prompt parameters
    set_tcp_nodelay(true);
    set_recv_buffer_size(4 * 1024 * 1024); // 4MB buffer specifically requested
    set_socket_priority(6);
    setup_keepalive();

    return true;
}

ssize_t MarketDataSocket::receive(void* buffer, size_t max_len) {
    if (!connected_ || fd_ < 0) return -1;

    ssize_t bytes = ::recv(fd_, buffer, max_len, 0);
    if (bytes < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return 0; // Return 0 gracefully back to epoll handler without flagging errors
        }
        if (errno == ECONNRESET || errno == EPIPE) {
            connected_ = false;
        }
        return -1;
    } else if (bytes == 0) {
        connected_ = false;
        return -1;
    }
    return bytes;
}

bool MarketDataSocket::send_subscription(const std::vector<uint16_t>& symbol_ids) {
    if (!connected_ || fd_ < 0) return false;

    // Ensure we don't naturally overflow count (2 bytes limit natively)
    size_t count = symbol_ids.size();
    if (count > 65535) return false;

    // Buffer formatting: [0xFF] [count] [id0] [id1] 
    size_t total_len = 1 + sizeof(uint16_t) + count * sizeof(uint16_t);
    std::vector<uint8_t> buffer(total_len);

    buffer[0] = 0xFF;
    uint16_t internal_count = static_cast<uint16_t>(count); // Internal machine order 
    std::memcpy(&buffer[1], &internal_count, sizeof(uint16_t));

    size_t offset = 1 + sizeof(uint16_t);
    for (uint16_t id : symbol_ids) {
        std::memcpy(&buffer[offset], &id, sizeof(uint16_t));
        offset += sizeof(uint16_t);
    }

    // Full blocking send pattern simulating wait intervals across non-blocking FD layer
    size_t total_sent = 0;
    while (total_sent < total_len) {
        ssize_t sent = ::send(fd_, buffer.data() + total_sent, total_len - total_sent, MSG_NOSIGNAL);
        if (sent > 0) {
            total_sent += sent;
        } else if (sent < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                // Poll writeability to gracefully retry on partial writes or initial blockages
                fd_set wset;
                FD_ZERO(&wset);
                FD_SET(fd_, &wset);
                struct timeval tv{1, 0}; // 1-second interval loop guard limit
                int res = select(fd_ + 1, nullptr, &wset, nullptr, &tv);
                if (res <= 0) {
                    return false; // Escalate failure cleanly
                }
            } else {
                return false; 
            }
        } else {
            return false;
        }
    }
    return true;
}

bool MarketDataSocket::reconnect_with_backoff(const std::string& host, uint16_t port) {
    for (int attempt = 0; attempt < 10; ++attempt) {
        if (connect(host, port)) {
            return true;
        }

        double delay_d = 100.0 * std::pow(2.0, attempt);
        uint32_t delay_ms = static_cast<uint32_t>(std::min(delay_d, 30000.0));
        
        usleep(delay_ms * 1000); 
    }
    return false;
}
