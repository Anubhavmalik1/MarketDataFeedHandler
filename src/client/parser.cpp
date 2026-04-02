#pragma once
#include "common/protocol.h"
#include <cstddef>
#include <cstdint>
#include <functional>

struct ParseStats {
  uint64_t messages_parsed;
  uint64_t gap_count;
  uint64_t error_count;
};

class MessageParser {
public:
  MessageParser();

  // Sets the callback invoked when a complete, valid message is parsed
  void setCallback(std::function<void(MessageType, const void *, size_t)> cb);

  // MAIN HOT PATH: Feed incoming TCP bytes into the zero-allocation parser ring
  // buffer
  void feedBytes(const uint8_t *data, size_t len);

  // Extract runtime operational stats cleanly
  ParseStats getStats() const;

private:
  enum class ParseState { WAIT_HEADER, WAIT_PAYLOAD };

  // Fast-path helper for contiguous extraction handling wraparound gracefully
  size_t getContiguousBytes(uint8_t *dest, size_t offset, size_t length) const;

  // Inlined checksum validator matching the XOR constraint
  inline bool validateChecksum(const uint8_t *msg, size_t total_len) const;

  // Fixed static memory pre-allocated ring
  uint8_t ring_[65536];
  size_t write_pos_ = 0;
  size_t read_pos_ = 0;

  // State tracking
  uint32_t last_seq_num_ = 0;
  bool first_msg_ = true;

  // Metrics
  uint64_t gap_count_ = 0;
  uint64_t error_count_ = 0;
  uint64_t messages_parsed_ = 0;

  ParseState state_ = ParseState::WAIT_HEADER;
  size_t expected_payload_len_ = 0;

  // Invoked callback routing
  std::function<void(MessageType, const void *, size_t)> cb_;
};
#include <cstring>
#include <iostream>

MessageParser::MessageParser() = default;

void MessageParser::setCallback(
    std::function<void(MessageType, const void *, size_t)> cb) {
  cb_ = std::move(cb);
}

ParseStats MessageParser::getStats() const {
  return {messages_parsed_, gap_count_, error_count_};
}

size_t MessageParser::getContiguousBytes(uint8_t *dest, size_t offset,
                                         size_t length) const {
  size_t ring_size = sizeof(ring_);
  size_t start_idx = offset % ring_size;

  // Handle sequential read vs boundary wraparound read
  if (start_idx + length <= ring_size) {
    std::memcpy(dest, &ring_[start_idx], length);
  } else {
    size_t part1 = ring_size - start_idx;
    size_t part2 = length - part1;
    std::memcpy(dest, &ring_[start_idx], part1);
    std::memcpy(dest + part1, &ring_[0], part2);
  }
  return length;
}

// Inline the checksum loop directly testing the XOR logic explicitly onto the
// buffer structure
inline bool MessageParser::validateChecksum(const uint8_t *msg,
                                            size_t total_len) const {
  if (total_len < 4)
    return false;

  // XOR all bytes except last 4
  uint32_t calculated = 0;
  size_t data_len = total_len - 4;
  for (size_t i = 0; i < data_len; ++i) {
    calculated ^= msg[i];
  }

  // Reconstruct the 4 bytes securely enforcing strictly little-endian
  uint32_t received = 0;
  received |= static_cast<uint32_t>(msg[data_len]);
  received |= static_cast<uint32_t>(msg[data_len + 1]) << 8;
  received |= static_cast<uint32_t>(msg[data_len + 2]) << 16;
  received |= static_cast<uint32_t>(msg[data_len + 3]) << 24;

  return calculated == received;
}

void MessageParser::feedBytes(const uint8_t *data, size_t len) {
  size_t ring_size = sizeof(ring_);
  size_t start_idx = write_pos_ % ring_size;

  // Copy incoming data block directly optimizing system calls efficiently
  // without byte iterations
  if (start_idx + len <= ring_size) {
    std::memcpy(&ring_[start_idx], data, len);
  } else {
    // Handle physical hardware wraparound injection organically
    size_t part1 = ring_size - start_idx;
    size_t part2 = len - part1;
    std::memcpy(&ring_[start_idx], data, part1);
    std::memcpy(&ring_[0], data + part1, part2);
  }
  write_pos_ += len;

  // Loop continuously parsing one complete message per frame reliably
  while (true) {
    size_t available = write_pos_ - read_pos_;

    if (state_ == ParseState::WAIT_HEADER) {
      // WAIT_HEADER: need exactly 16 contiguous bytes
      if (available < sizeof(MessageHeader)) {
        break; // Await more network bytes
      }

      // Read MessageHeader dynamically
      uint8_t header_buf[sizeof(MessageHeader)];
      getContiguousBytes(header_buf, read_pos_, sizeof(MessageHeader));

      const MessageHeader *header =
          reinterpret_cast<const MessageHeader *>(header_buf);

      switch (header->type) {
      case MessageType::TRADE:
        expected_payload_len_ = sizeof(TradePayload);
        break;
      case MessageType::QUOTE:
        expected_payload_len_ = sizeof(QuotePayload);
        break;
      case MessageType::HEARTBEAT:
        expected_payload_len_ = sizeof(HeartbeatPayload);
        break;
      default:
        error_count_++;
        read_pos_++;
        continue;
      }
      state_ = ParseState::WAIT_PAYLOAD;
    }

    if (state_ == ParseState::WAIT_PAYLOAD) {
      size_t total_msg_len = sizeof(MessageHeader) + expected_payload_len_;
      if (available < total_msg_len) {
        break; // Await the payload completion fragments across TCP stack
      }

      // Reconstruct block cleanly utilizing purely O(1) static Stack footprint
      // Absolute max size required dynamically operates purely under 50 bytes
      // uniformly per loop
      uint8_t msg_buf[128];
      getContiguousBytes(msg_buf, read_pos_, total_msg_len);

      // COMPLETE: validate XOR checksum constraint perfectly natively checking
      // sequential logic
      if (!validateChecksum(msg_buf, total_msg_len)) {
        error_count_++;
      } else {
        const MessageHeader *header =
            reinterpret_cast<const MessageHeader *>(msg_buf);
        uint32_t seq = header->seq_num;

        // Track internal gap counts
        if (first_msg_) {
          last_seq_num_ = seq;
          first_msg_ = false;
        } else {
          if (seq != last_seq_num_ + 1) {
            gap_count_++;
          }
          last_seq_num_ = seq;
        }

        messages_parsed_++;

        if (cb_) {
          cb_(header->type, msg_buf, total_msg_len);
        }
      }

      // Loop resolution cleanup moving cleanly structurally toward advancing
      // buffer blocks dynamically
      read_pos_ += total_msg_len;
      state_ = ParseState::WAIT_HEADER;
    }
  }
}
