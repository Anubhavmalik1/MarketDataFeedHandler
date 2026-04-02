#include "client_manager.cpp"
#include "tick_generator.cpp"
#include <cstdint>
#include <random>
#include <vector>

struct ExchangeConstraints {
  static constexpr size_t MAX_CLIENTS = 1024;
  static constexpr size_t BUFFER_SIZE = 256;
};

class ExchangeSimulator {
public:
  ExchangeSimulator(uint16_t port = 9876, size_t num_symbols = 100);
  ~ExchangeSimulator();

  void start();
  void run();
  void set_tick_rate(uint32_t ticks_per_sec);
  void enable_fault_injection(bool enable);

private:
  void handle_new_connection();
  void handle_client_disconnect(int fd);
  void broadcast_message(const void *data, size_t len);

  uint16_t port_;
  size_t num_symbols_;
  uint32_t tick_rate_{100000};
  uint64_t ns_per_tick_{10000};
  bool fault_injection_{false};
  bool running_{false};

  int server_fd_{-1};
  int epoll_fd_{-1};

  TickGenerator ticks_;
  ClientManager clients_;

  std::mt19937_64 rng_;
  std::uniform_real_distribution<double> fault_dist_{0.0, 1.0};
};

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdexcept>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <unistd.h>

ExchangeSimulator::ExchangeSimulator(uint16_t port, size_t num_symbols)
    : port_(port), num_symbols_(num_symbols), ticks_(num_symbols),
      rng_(std::random_device{}()) {}

ExchangeSimulator::~ExchangeSimulator() {
  running_ = false;
  if (server_fd_ >= 0)
    close(server_fd_);
  if (epoll_fd_ >= 0)
    close(epoll_fd_);
  for (int fd : clients_.getAll()) {
    close(fd);
  }
}

void ExchangeSimulator::start() {
  ticks_.initialize();

  // TCP socket, SO_REUSEADDR, bind, listen(1024), epoll_create1
  server_fd_ = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
  if (server_fd_ < 0) {
    throw std::runtime_error("socket creation failed");
  }

  int opt = 1;
  if (setsockopt(server_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
    throw std::runtime_error("setsockopt SO_REUSEADDR failed");
  }

  struct sockaddr_in address;
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = INADDR_ANY;
  address.sin_port = htons(port_);

  if (bind(server_fd_, (struct sockaddr *)&address, sizeof(address)) < 0) {
    throw std::runtime_error("bind failed");
  }

  if (listen(server_fd_, 1024) < 0) {
    throw std::runtime_error("listen failed");
  }

  // epoll_create1
  epoll_fd_ = epoll_create1(0);
  if (epoll_fd_ < 0) {
    throw std::runtime_error("epoll_create1 failed");
  }

  struct epoll_event ev;
  ev.events = EPOLLIN;
  ev.data.fd = server_fd_;
  if (epoll_ctl(epoll_fd_, EPOLL_CTL_ADD, server_fd_, &ev) == -1) {
    throw std::runtime_error("epoll_ctl failed for server_fd");
  }

  running_ = true;
  std::cout << "Exchange Simulator Server started on port " << port_ << "\n";
}

void ExchangeSimulator::set_tick_rate(uint32_t ticks_per_sec) {
  if (ticks_per_sec > 0) {
    tick_rate_ = ticks_per_sec;
    ns_per_tick_ = 1000000000ULL / tick_rate_;
  }
}

void ExchangeSimulator::enable_fault_injection(bool enable) {
  fault_injection_ = enable;
}

void ExchangeSimulator::handle_new_connection() {
  struct sockaddr_in client_addr;
  socklen_t client_len = sizeof(client_addr);

  // accept4 sets SOCK_NONBLOCK directly
  int client_fd = accept4(server_fd_, (struct sockaddr *)&client_addr,
                          &client_len, SOCK_NONBLOCK);
  if (client_fd < 0) {
    if (errno != EAGAIN && errno != EWOULDBLOCK) {
      std::cerr << "accept4 error: " << strerror(errno) << "\n";
    }
    return;
  }

  // Set TCP_NODELAY
  int flag = 1;
  setsockopt(client_fd, IPPROTO_TCP, TCP_NODELAY, (char *)&flag, sizeof(int));

  // Add to epoll and ClientManager
  struct epoll_event ev;
  ev.events =
      EPOLLOUT | EPOLLIN | EPOLLERR | EPOLLRDHUP | EPOLLET; // Edge-triggered
  ev.data.fd = client_fd;
  if (epoll_ctl(epoll_fd_, EPOLL_CTL_ADD, client_fd, &ev) == -1) {
    std::cerr << "epoll_ctl failed for client_fd\n";
    close(client_fd);
    return;
  }

  clients_.addClient(client_fd);
  std::cout << "New client connected: fd " << client_fd << "\n";
}

void ExchangeSimulator::handle_client_disconnect(int fd) {
  std::cout << "Client disconnected: fd " << fd << "\n";
  epoll_ctl(epoll_fd_, EPOLL_CTL_DEL, fd, nullptr);
  close(fd);
  clients_.removeClient(fd);
}

void ExchangeSimulator::broadcast_message(const void *data, size_t len) {
  std::vector<int> to_remove;
  auto fds = clients_.getAll();

  for (int fd : fds) {
    if (clients_.isSlow(fd)) {
      // Drop mechanism handles the slow client flow control
      clients_.recordDrop(fd, len);
      continue;
    }

    // iterate clients, send() with MSG_NOSIGNAL
    ssize_t sent = send(fd, data, len, MSG_NOSIGNAL | MSG_DONTWAIT);

    if (sent > 0) {
      clients_.recordSend(fd, sent);
      clients_.resetEagain(fd);
    } else if (sent < 0) {
      if (errno == EAGAIN || errno == EWOULDBLOCK) {
        // on EAGAIN mark slow (handled inside handleEagain after 2 iterations)
        clients_.handleEagain(fd);
      } else if (errno == EPIPE || errno == ECONNRESET) {
        // on EPIPE/ECONNRESET remove client
        to_remove.push_back(fd);
      }
    }
  }

  for (int fd : to_remove) {
    handle_client_disconnect(fd);
  }
}

void ExchangeSimulator::run() {
  const int MAX_EVENTS = 64;
  struct epoll_event events[MAX_EVENTS];

  alignas(64) uint8_t msg_buffer[256];
  struct timespec next_tick_time;
  clock_gettime(CLOCK_MONOTONIC, &next_tick_time);

  std::uniform_int_distribution<uint16_t> symbol_dist(0, num_symbols_ - 1);

  while (running_) {
    // Event loop: handle_new_connection() + tick generation loop
    // Non-blocking epoll_wait allows interleaved tick generation pacing
    int nfds = epoll_wait(epoll_fd_, events, MAX_EVENTS, 0);
    for (int i = 0; i < nfds; ++i) {
      if (events[i].data.fd == server_fd_) {
        handle_new_connection();
      } else {
        if (events[i].events & EPOLLOUT) {
          clients_.markFast(events[i].data.fd);
        }
        if (events[i].events & (EPOLLERR | EPOLLHUP | EPOLLRDHUP)) {
          handle_client_disconnect(events[i].data.fd);
        }
      }
    }

    uint16_t sym_id = symbol_dist(rng_);
    size_t msg_size = ticks_.generateTick(sym_id, msg_buffer);

    if (msg_size > 0) {
      bool skip = false;

      // 1% random disconnect, 1% seq gap injection
      if (fault_injection_) {
        double chance = fault_dist_(rng_);
        if (chance < 0.01) {
          // 1% Sequence gap injection
          skip = true;
        } else if (chance < 0.02) {
          // 1% Random disconnect simulation
          auto fds = clients_.getAll();
          if (!fds.empty()) {
            std::uniform_int_distribution<size_t> fd_dist(0, fds.size() - 1);
            handle_client_disconnect(fds[fd_dist(rng_)]);
          }
        } else if (chance < 0.07) {
          // 5% Packet fragmentation injection (0.07 - 0.02 = 0.05)
          // Split the message in two packets across the broadcast call
          size_t split = 1 + (rng_() % (msg_size - 1));
          auto fds = clients_.getAll();
          for (int fd : fds) {
            if (!clients_.isSlow(fd)) {
              send(fd, msg_buffer, split, MSG_NOSIGNAL | MSG_DONTWAIT);
              send(fd, msg_buffer + split, msg_size - split,
                   MSG_NOSIGNAL | MSG_DONTWAIT);
              clients_.recordSend(fd, msg_size);
            }
          }
          skip = true; // Skip the normal broadcast as we did a manual split
        }
      }

      if (!skip) {
        broadcast_message(msg_buffer, msg_size);
      }
    }

    // uses clock_nanosleep for pacing
    next_tick_time.tv_nsec += ns_per_tick_;
    while (next_tick_time.tv_nsec >= 1000000000) {
      next_tick_time.tv_nsec -= 1000000000;
      next_tick_time.tv_sec++;
    }
    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next_tick_time, nullptr);
  }
}

#include <cstdlib>
#include <exception>

int main(int argc, char **argv) {
  uint16_t port = 9876;
  uint32_t tick_rate = 100000;

  // parse argv for port and tick_rate
  if (argc >= 2) {
    port = static_cast<uint16_t>(std::atoi(argv[1]));
  }
  if (argc >= 3) {
    tick_rate = static_cast<uint32_t>(std::atoi(argv[2]));
  }

  try {
    // instantiate and run
    ExchangeSimulator server(port, 100);
    server.set_tick_rate(tick_rate);
    server.enable_fault_injection(false); // Default logic

    server.start();
    std::cout << "Target tick rate: " << tick_rate << " msg/s\n";
    server.run();
  } catch (const std::exception &e) {
    std::cerr << "Simulator Exception: " << e.what() << "\n";
    return EXIT_FAILURE;
  }

  return EXIT_SUCCESS;
}
