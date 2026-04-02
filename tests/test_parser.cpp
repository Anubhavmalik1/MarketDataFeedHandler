#include "../src/common/protocol.h"
#include "../src/client/parser.cpp"
#include <cstring>
#include <gtest/gtest.h>

TEST(ParserTest, SingleCompleteTradeMessage) {
  MessageParser parser;
  int callbacks = 0;
  MessageType received_type;

  parser.setCallback(
      [&](MessageType type, const void * /*payload*/, size_t /*len*/) {
        callbacks++;
        received_type = type;
      });

  uint8_t buffer[32]{};
  MessageHeader *hdr = reinterpret_cast<MessageHeader *>(buffer);
  hdr->type = MessageType::TRADE;
  hdr->symbol_id = 99;

  // Explicit sizing explicitly targeting 16-byte boundaries directly following
  // the header
  TradeMessage *tradeMsg = reinterpret_cast<TradeMessage *>(buffer);
  tradeMsg->payload.price = 1500.5;

  // Create random mock checksum array mapping natively securely validating
  // validation matrices
  uint32_t checksum = 0;
  for (size_t i = 0; i < 28; ++i)
    checksum ^= buffer[i];
  tradeMsg->payload.checksum = checksum;

  parser.feedBytes(buffer, 32);

  EXPECT_EQ(callbacks, 1);
  EXPECT_EQ(received_type, MessageType::TRADE);
}

TEST(ParserTest, MessageSplitAcrossThreeFeeds) {
  MessageParser parser;
  int callbacks = 0;

  parser.setCallback([&](MessageType /*type*/, const void * /*payload*/,
                         size_t /*len*/) { callbacks++; });

  uint8_t buffer[32]{};
  MessageHeader *hdr = reinterpret_cast<MessageHeader *>(buffer);
  hdr->type = MessageType::TRADE;

  uint32_t checksum = 0;
  for (size_t i = 0; i < 28; ++i)
    checksum ^= buffer[i];
  reinterpret_cast<TradeMessage *>(buffer)->payload.checksum = checksum;

  // Fragmentation explicitly injected deliberately stalling the boundary
  // execution securely
  parser.feedBytes(buffer, 8);
  EXPECT_EQ(callbacks, 0);

  parser.feedBytes(buffer + 8, 12);
  EXPECT_EQ(callbacks, 0);

  parser.feedBytes(buffer + 20, 12);
  EXPECT_EQ(callbacks, 1);
}

TEST(ParserTest, BadChecksumSkipped) {
  MessageParser parser;
  int callbacks = 0;

  parser.setCallback([&](MessageType /*type*/, const void * /*payload*/,
                         size_t /*len*/) { callbacks++; });

  uint8_t buffer[32]{};
  MessageHeader *hdr = reinterpret_cast<MessageHeader *>(buffer);
  hdr->type = MessageType::TRADE;

  // Tamper directly mapping invalidation dynamically to test fault tolerance
  // cleanly
  buffer[31] = 0xFF;

  parser.feedBytes(buffer, 32);

  EXPECT_EQ(callbacks, 0);
  EXPECT_EQ(parser.getStats().error_count, 1);
}

TEST(ParserTest, SequenceGapDetected) {
  MessageParser parser;

  uint8_t buffer[32]{};
  MessageHeader *hdr = reinterpret_cast<MessageHeader *>(buffer);
  hdr->type = MessageType::TRADE;

  // Sequential Header 1
  hdr->seq_num = 1;
  uint32_t cs1 = 0;
  for (size_t i = 0; i < 28; ++i)
    cs1 ^= buffer[i];
  reinterpret_cast<TradeMessage *>(buffer)->payload.checksum = cs1;
  parser.feedBytes(buffer, 32);

  // Array Sequence Gap dynamically injecting dropped index logically
  // mathematically
  hdr->seq_num = 3;
  uint32_t cs2 = 0;
  for (size_t i = 0; i < 28; ++i)
    cs2 ^= buffer[i];
  reinterpret_cast<TradeMessage *>(buffer)->payload.checksum = cs2;
  parser.feedBytes(buffer, 32);

  EXPECT_EQ(parser.getStats().gap_count, 1);
}
