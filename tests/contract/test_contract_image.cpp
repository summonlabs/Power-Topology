// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// One generation has one image. The images here are written by a second
// encoder, made from the documented layout, so that tables can be put down in
// an order the library never writes.

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "contract/codec_support.hpp"
#include "test_framework.hpp"

#include "dccp/power_topology/canonical.hpp"
#include "dccp/power_topology/digest.hpp"
#include "dccp/power_topology/topology.hpp"

namespace {

using namespace dccp::power_topology;

class Bytes {
 public:
  void number(std::uint64_t value, unsigned width) {
    for (unsigned index = 0; index < width; ++index) {
      out_.push_back(static_cast<char>(static_cast<unsigned char>((value >> (8 * index)) & 0xFFu)));
    }
  }
  template <class Enum>
  void token(Enum value) {
    number(static_cast<std::uint8_t>(value), 1);
  }
  template <class Enum>
  void maybe(const std::optional<Enum>& value) {
    number(value.has_value() ? 1 : 0, 1);
    if (value.has_value()) {
      token(*value);
    }
  }
  void text(std::string_view value) {
    number(value.size(), 4);
    out_.append(value);
  }
  void reference(const ExternalRef& value) {
    token(value.kind);
    text(value.identity);
    number(value.generation.value(), 8);
  }
  void maybe_reference(const std::optional<ExternalRef>& value) {
    number(value.has_value() ? 1 : 0, 1);
    if (value.has_value()) {
      reference(*value);
    }
  }
  void endpoint(const Endpoint& value) {
    text(value.node.value());
    token(value.port);
  }
  void raw(std::string_view value) { out_.append(value); }
  const std::string& str() const { return out_; }

 private:
  std::string out_;
};

void put_attributes(Bytes& out, const NodeAttributes& attributes) {
  std::visit(
      [&out](const auto& value) {
        using Attributes = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<Attributes, UtilityFeedAttributes>) {
          out.token(value.feed_class);
          out.maybe(value.nominal_voltage);
        } else if constexpr (std::is_same_v<Attributes, TransformerAttributes>) {
          out.token(value.primary_class);
          out.token(value.secondary_class);
          out.maybe(value.tertiary_class);
          out.maybe(value.winding);
        } else if constexpr (std::is_same_v<Attributes, UpsAttributes>) {
          out.token(value.topology);
          out.maybe(value.voltage);
        } else if constexpr (std::is_same_v<Attributes, CircuitAttributes>) {
          out.token(value.kind);
          out.maybe(value.voltage);
        } else if constexpr (std::is_same_v<Attributes, TransferLinkAttributes>) {
          out.token(value.kind);
          out.maybe(value.transition);
          out.maybe(value.voltage);
        } else if constexpr (std::is_same_v<Attributes, LoadAttachmentPointAttributes>) {
          out.token(value.attachment);
          out.reference(value.consumer);
        } else {
          out.token(value.kind);
          out.token(value.voltage);
        }
      },
      attributes);
}

/// The image of generation 1 of a draft, every table in the order given.
std::string image_as_given(const TopologyDraft& draft) {
  Bytes out;
  out.number(1, 2);
  out.number(0, 2);
  out.number(1, 8);
  out.number(0, 8);
  out.raw(std::string(32, '\0'));
  out.reference(draft.facility);
  out.text(draft.provenance.producer);
  out.token(draft.provenance.origin);
  out.text(draft.provenance.witness);
  out.maybe_reference(draft.provenance.source_reference);
  out.number(draft.provenance.authority_epoch.value(), 8);
  out.number(draft.nodes.size(), 4);
  for (const Node& node : draft.nodes) {
    out.text(node.id.value());
    out.text(node.display_name);
    out.number(node.attributes.index(), 1);
    out.number(node.references.size(), 4);
    for (const ExternalRef& reference : node.references) {
      out.reference(reference);
    }
    put_attributes(out, node.attributes);
  }
  out.number(draft.edges.size(), 4);
  for (const Edge& edge : draft.edges) {
    out.text(edge.id.value());
    out.token(edge.kind);
    out.endpoint(edge.from);
    out.endpoint(edge.to);
  }
  out.number(draft.groups.size(), 4);
  for (const RedundancyGroup& group : draft.groups) {
    out.text(group.id.value());
    out.token(group.scheme);
    out.text(group.display_name);
    out.number((group.require_distinct_failure_domains ? 1u : 0u) + (group.require_independent_paths ? 2u : 0u), 1);
    out.number(group.members.size(), 4);
    for (const RedundancyMember& member : group.members) {
      out.text(member.node.value());
      out.text(member.declared);
      out.maybe_reference(member.failure_domain);
    }
  }
  out.number(draft.aliases.size(), 4);
  for (const Alias& alias : draft.aliases) {
    out.text(alias.id.value());
    out.text(alias.target.value());
  }
  out.number(draft.constraints.size(), 4);
  for (const ExclusivityConstraint& constraint : draft.constraints) {
    out.text(constraint.id.value());
    out.text(constraint.display_name);
    out.number(constraint.max_energized, 4);
    out.number(constraint.members.size(), 4);
    for (const Endpoint& member : constraint.members) {
      out.endpoint(member);
    }
  }
  return out.str();
}

/// The rich draft with its tables in canonical order.
TopologyDraft sorted_draft() {
  const auto topology = Topology::create_first(ptest::rich_draft());
  PT_REQUIRE_OK(topology);
  return topology.value().to_draft();
}

void check_refused(const TopologyDraft& draft, const std::string& what) {
  const std::string image = image_as_given(draft);
  const auto decoded = Topology::decode(image);
  if (decoded.has_value()) {
    PT_FAIL(what + ": a second image of the generation was accepted, " +
            (decoded.value().digest() == digest_bytes(image) ? "with its own digest" : "with the digest of the first"));
  } else if (decoded.error().code() != ErrorCode::MalformedRecord) {
    PT_FAIL(what + ": " + decoded.error().to_string());
  }
}

}  // namespace

PT_TEST(contract_image, the_image_is_the_documented_layout) {
  const TopologyDraft draft = sorted_draft();
  const std::string image = image_as_given(draft);
  const auto topology = Topology::create_first(draft);
  PT_REQUIRE_OK(topology);
  PT_CHECK(topology.value().canonical_bytes().value() == image);
  const auto decoded = Topology::decode(image);
  PT_REQUIRE_OK(decoded);
  PT_CHECK_EQ(decoded.value().digest().to_hex(), digest_bytes(image).to_hex());
}

PT_TEST(contract_image, a_table_out_of_order_is_refused) {
  TopologyDraft draft = sorted_draft();
  std::swap(draft.nodes.front(), draft.nodes.back());
  check_refused(draft, "nodes");
  draft = sorted_draft();
  std::swap(draft.edges.front(), draft.edges.back());
  check_refused(draft, "edges");
  draft = sorted_draft();
  std::swap(draft.groups.front(), draft.groups.back());
  check_refused(draft, "groups");
  draft = sorted_draft();
  std::swap(draft.aliases.front(), draft.aliases.back());
  check_refused(draft, "aliases");
  draft = sorted_draft();
  std::swap(draft.constraints.front(), draft.constraints.back());
  check_refused(draft, "constraints");
}

PT_TEST(contract_image, a_reference_through_an_alias_is_refused) {
  const NodeId alias = NodeId::parse("util-a-old").value();
  const NodeId node = NodeId::parse("util-a").value();
  TopologyDraft base = ptest::rich_draft();
  Alias entry;
  entry.id = AliasId::parse("util-a-old").value();
  entry.target = node;
  base.aliases.push_back(entry);
  const auto topology = Topology::create_first(base);
  PT_REQUIRE_OK(topology);
  const TopologyDraft canonical = topology.value().to_draft();
  PT_REQUIRE_OK(Topology::decode(image_as_given(canonical)));

  TopologyDraft edge = canonical;
  const auto feed = std::find_if(edge.edges.begin(), edge.edges.end(),
                                 [&node](const Edge& candidate) { return candidate.from.node == node; });
  PT_REQUIRE(feed != edge.edges.end());
  feed->from.node = alias;
  check_refused(edge, "edge");

  TopologyDraft constraint = canonical;
  PT_REQUIRE(constraint.constraints.back().members.front().node == node);
  constraint.constraints.back().members.front().node = alias;
  check_refused(constraint, "constraint");

  TopologyDraft group = canonical;
  group.groups.front().members.front().node = NodeId::parse("pdu-a-legacy").value();
  check_refused(group, "group");
}
