// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.

#include <string>

#include "test_framework.hpp"

#include "dccp/power_topology/limits.hpp"
#include "dccp/power_topology/strong_id.hpp"

namespace {

using namespace dccp::power_topology;

bool alphanumeric(unsigned value) {
  return (value >= '0' && value <= '9') || (value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z');
}

}  // namespace

PT_TEST(contract_identities, every_byte_in_every_position_follows_the_grammar) {
  for (unsigned value = 0; value <= 0xFFu; ++value) {
    const std::string one(1, static_cast<char>(static_cast<unsigned char>(value)));
    const bool edge = alphanumeric(value);
    const bool interior = edge || value == '.' || value == ':' || value == '-';
    PT_CHECK_EQ(NodeId::parse(one).has_value(), edge);
    PT_CHECK_EQ(NodeId::parse(one + "b").has_value(), edge);
    PT_CHECK_EQ(NodeId::parse("a" + one).has_value(), edge);
    PT_CHECK_EQ(NodeId::parse("a" + one + "b").has_value(), interior);
  }
  PT_CHECK_FALSE(NodeId::parse("").has_value());
  PT_CHECK(NodeId::parse(std::string(limits::kMaxIdentifierBytes, 'a')).has_value());
  PT_CHECK_FALSE(NodeId::parse(std::string(limits::kMaxIdentifierBytes + 1, 'a')).has_value());
}

PT_TEST(contract_identities, a_refusal_names_only_bytes_an_identifier_can_hold) {
  // The message lists the interior bytes as "[...]"; each of them must be one.
  const auto refused = NodeId::parse("bus_a");
  PT_CHECK_ERROR(refused, ErrorCode::MalformedIdentifier);
  const std::string message = refused.error().message();
  const std::size_t open = message.find('[');
  const std::size_t close = message.find(']');
  PT_REQUIRE(open != std::string::npos && close != std::string::npos && open < close);
  for (std::size_t index = open + 1; index < close; ++index) {
    const std::string name = std::string("a") + message[index] + "b";
    if (!NodeId::parse(name).has_value()) {
      PT_FAIL("the message offers " + name + ", which is refused");
    }
  }
}
