#pragma once
#include <vector>
#include <unordered_map>
#include <cstdint>
#include <cstddef>

struct ClientState {
    int fd;
    uint64_t bytes_sent{0};
    uint64_t bytes_dropped{0};
    bool slow{false};
    int eagain_count{0};
};

class ClientManager {
public:
    void addClient(int fd);
    void removeClient(int fd);
    void markSlow(int fd);
    void markFast(int fd);
    bool isSlow(int fd);
    std::vector<int> getAll() const;

    void recordSend(int fd, size_t bytes);
    void recordDrop(int fd, size_t bytes);
    void handleEagain(int fd);
    void resetEagain(int fd);

private:
    std::unordered_map<int, ClientState> clients_;
};

void ClientManager::addClient(int fd) {
    clients_.emplace(fd, ClientState{fd, 0, 0, false, 0});
}

void ClientManager::removeClient(int fd) {
    clients_.erase(fd);
}

void ClientManager::markSlow(int fd) {
    auto it = clients_.find(fd);
    if (it != clients_.end()) {
        it->second.slow = true;
    }
}

void ClientManager::markFast(int fd) {
    auto it = clients_.find(fd);
    if (it != clients_.end()) {
        it->second.slow = false;
        it->second.eagain_count = 0;
    }
}

bool ClientManager::isSlow(int fd) {
    auto it = clients_.find(fd);
    if (it != clients_.end()) {
        return it->second.slow;
    }
    return false;
}

std::vector<int> ClientManager::getAll() const {
    std::vector<int> fds;
    fds.reserve(clients_.size());
    for (const auto& pair : clients_) {
        fds.push_back(pair.first);
    }
    return fds;
}

void ClientManager::recordSend(int fd, size_t bytes) {
    auto it = clients_.find(fd);
    if (it != clients_.end()) {
        it->second.bytes_sent += bytes;
    }
}

void ClientManager::recordDrop(int fd, size_t bytes) {
    auto it = clients_.find(fd);
    if (it != clients_.end()) {
        it->second.bytes_dropped += bytes;
    }
}

void ClientManager::handleEagain(int fd) {
    auto it = clients_.find(fd);
    if (it != clients_.end()) {
        // Slow detection: if send() returns EAGAIN twice in a row, mark slow
        if (++it->second.eagain_count >= 2) {
            it->second.slow = true;
        }
    }
}

void ClientManager::resetEagain(int fd) {
    auto it = clients_.find(fd);
    if (it != clients_.end()) {
        it->second.eagain_count = 0;
    }
}
