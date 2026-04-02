#include <cstdlib>
#include <fcntl.h>
#include <iostream>
#include <string>
#include <sys/epoll.h>
#include <unistd.h>
#include <vector>

#include "common/protocol.h"
#include "common/cache.cpp"
#include "common/latency_tracker.cpp"
#include "parser.cpp"
#include "socket.cpp"
#include "visualizer.cpp"
#include <cerrno>
#include <csignal>

volatile sig_atomic_t g_running = 1;

void signal_handler(int /*signum*/) { g_running = 0; }

void set_stdin_nonblocking() {
  int flags = fcntl(STDIN_FILENO, F_GETFL, 0);
  fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK);
}

int main(int argc, char **argv) {
  std::string host = "127.0.0.1";
  uint16_t port = 9876;
  std::string csv_export_path = "";

  if (argc >= 2)
    host = argv[1];
  if (argc >= 3)
    port = static_cast<uint16_t>(std::atoi(argv[2]));

  // Parse export CSV argument strictly cleanly
  for (int i = 1; i < argc; ++i) {
    std::string arg = argv[i];
    if (arg == "--export-csv" && i + 1 < argc) {
      csv_export_path = argv[i + 1];
    }
  }

  SymbolCache cache;
  Visualizer viz(cache);
  MarketDataSocket sock;
  MessageParser parser;
  LatencyTracker tracker;

  if (!sock.reconnect_with_backoff(host, port)) {
    std::cerr << "Fatal: Could not natively route to " << host << ":" << port
              << "\n";
    return EXIT_FAILURE;
  }

  struct sigaction sa;
  sa.sa_handler = signal_handler;
  sigemptyset(&sa.sa_mask);
  sa.sa_flags = 0;
  sigaction(SIGINT, &sa, nullptr);
  sigaction(SIGTERM, &sa, nullptr);

  std::vector<uint16_t> subs;
  subs.reserve(500);
  for (uint16_t i = 0; i < 500; ++i)
    subs.push_back(i);

  if (!sock.send_subscription(subs)) {
    std::cerr << "Warning: Failed to execute subscription natively.\n";
  }

  int epoll_fd = epoll_create1(0);
  if (epoll_fd < 0)
    return EXIT_FAILURE;

  struct epoll_event ev, stdin_ev, events[16];
  ev.events = EPOLLIN | EPOLLET;
  ev.data.fd = sock.fd();
  epoll_ctl(epoll_fd, EPOLL_CTL_ADD, sock.fd(), &ev);

  set_stdin_nonblocking();
  stdin_ev.events = EPOLLIN | EPOLLET;
  stdin_ev.data.fd = STDIN_FILENO;
  epoll_ctl(epoll_fd, EPOLL_CTL_ADD, STDIN_FILENO, &stdin_ev);

  parser.setCallback([&cache, &viz, &tracker](MessageType type,
                                              const void *payload, size_t /*len*/) {
    // Evaluate absolute latency immediately natively safely
    struct timespec current_ts;
    clock_gettime(CLOCK_REALTIME, &current_ts);
    uint64_t now_ns = current_ts.tv_sec * 1000000000ULL + current_ts.tv_nsec;

    const MessageHeader *header =
        reinterpret_cast<const MessageHeader *>(payload);
    const uint8_t *p =
        reinterpret_cast<const uint8_t *>(payload) + sizeof(MessageHeader);

    if (header->timestamp_ns > 0 && now_ns > header->timestamp_ns) {
      tracker.record(now_ns - header->timestamp_ns);
    }

    if (type == MessageType::TRADE) {
      const TradePayload *trade = reinterpret_cast<const TradePayload *>(p);
      cache.updateTrade(header->symbol_id, trade->price, trade->quantity,
                        header->timestamp_ns);
    } else if (type == MessageType::QUOTE) {
      const QuotePayload *quote = reinterpret_cast<const QuotePayload *>(p);
      cache.updateBid(header->symbol_id, quote->bid_price, quote->bid_qty,
                      header->timestamp_ns);
      cache.updateAsk(header->symbol_id, quote->ask_price, quote->ask_qty,
                      header->timestamp_ns);
    }

    viz.incrementMessages(1);
  });

  viz.start();

  // Map contiguous buffer chunk explicitly
  alignas(64) uint8_t recv_buf[65536];
  uint64_t previous_gaps = 0;

  while (g_running) {
    int nfds = epoll_wait(epoll_fd, events, 16, -1);

    if (nfds < 0) {
      if (errno == EINTR)
        continue;
      break;
    }

    for (int i = 0; i < nfds; ++i) {
      if (events[i].data.fd == STDIN_FILENO) {
        char c;
        while (read(STDIN_FILENO, &c, 1) > 0) {
          if (c == 'q' || c == 'Q') {
            g_running = 0;
            break;

          } else if (c == 'r' || c == 'R') {
            viz.resetStats();
            tracker.reset();
          }
        }
      } else if (events[i].data.fd == sock.fd()) {
        if (events[i].events & (EPOLLERR | EPOLLHUP | EPOLLRDHUP)) {
          sock.disconnect();
          if (sock.reconnect_with_backoff(host, port)) {
            ev.data.fd = sock.fd();
            epoll_ctl(epoll_fd, EPOLL_CTL_ADD, sock.fd(), &ev);
            sock.send_subscription(subs);
          } else {
            g_running = 0;
            break;
          }
        } else if (events[i].events & EPOLLIN) {
          while (true) {
            ssize_t bytes = sock.receive(recv_buf, sizeof(recv_buf));

            if (bytes > 0) {
              parser.feedBytes(recv_buf, bytes);

              uint64_t internal_gaps = parser.getStats().gap_count;
              if (internal_gaps > previous_gaps) {
                for (uint64_t g = 0; g < (internal_gaps - previous_gaps); ++g) {
                  viz.incrementGaps();
                }
                previous_gaps = internal_gaps;
              }
            } else if (bytes == 0) {
              break;
            } else {
              sock.disconnect();
              if (sock.reconnect_with_backoff(host, port)) {
                ev.data.fd = sock.fd();
                epoll_ctl(epoll_fd, EPOLL_CTL_ADD, sock.fd(), &ev);
                sock.send_subscription(subs);
              } else {
                g_running = 0;
              }
              break;
            }
          }
        }
      }
    }
  }

  viz.stop();
  close(epoll_fd);

  // Final explicit latency extraction cleanly safely dynamically
  LatencyStats final_stats = tracker.get_stats();
  if (final_stats.sample_count > 0) {
    std::printf(
        "\nTeardown Analytics | P50: %lu ns | P99: %lu ns | P99.9: %lu ns\n",
        final_stats.p50, final_stats.p99, final_stats.p999);
  }

  if (!csv_export_path.empty()) {
    tracker.exportCSV(csv_export_path);
    std::printf("Exported structural latency distribution natively to %s\n",
                csv_export_path.c_str());
  }

  return EXIT_SUCCESS;
}
