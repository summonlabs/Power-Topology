// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// What the encoder writes, the decoder reads; the image and the content
// identity of a draft depend on the draft alone.

#include <algorithm>
#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "contract/scratch.hpp"
#include "contract/codec_support.hpp"
#include "test_framework.hpp"
#include "test_support.hpp"
#include "store_support.hpp"

#include "dccp/power_topology/canonical.hpp"
#include "dccp/power_topology/digest.hpp"
#include "dccp/power_topology/mutation.hpp"
#include "dccp/power_topology/topology.hpp"

namespace {

using namespace dccp::power_topology;
using ptest::DraftChange;
using ptest::rich_draft;
using ptest::undecodable_values;

Result<std::string> encode_draft(const TopologyDraft& draft) {
  TopologyHeader header;
  header.generation = TopologyGeneration(1);
  header.facility = draft.facility;
  header.provenance = draft.provenance;
  return encode_topology(header, draft.nodes, draft.edges, draft.groups, draft.aliases, draft.constraints);
}

TopologyDraft reversed(TopologyDraft draft) {
  std::reverse(draft.nodes.begin(), draft.nodes.end());
  std::reverse(draft.edges.begin(), draft.edges.end());
  std::reverse(draft.groups.begin(), draft.groups.end());
  std::reverse(draft.aliases.begin(), draft.aliases.end());
  std::reverse(draft.constraints.begin(), draft.constraints.end());
  return draft;
}

}  // namespace

PT_TEST(contract_encoding, a_generation_that_can_be_built_can_be_read_back) {
  PT_REQUIRE_OK(Topology::create_first(rich_draft()));
  for (const DraftChange& change : undecodable_values()) {
    TopologyDraft draft = rich_draft();
    change.apply(draft);
    const auto built = Topology::create_first(draft);
    if (!built.has_value()) {
      continue;
    }
    const auto bytes = built.value().canonical_bytes();
    if (!bytes.has_value()) {
      PT_FAIL(change.what + ": the generation was built and has no image");
      continue;
    }
    const auto decoded = Topology::decode(bytes.value());
    if (!decoded.has_value()) {
      PT_FAIL(change.what + ": the generation was built and cannot be read: " + decoded.error().to_string());
    }
  }
}

PT_TEST(contract_encoding, the_encoder_writes_no_value_the_decoder_refuses) {
  for (const DraftChange& change : undecodable_values()) {
    TopologyDraft draft = rich_draft();
    change.apply(draft);
    if (encode_draft(draft).has_value()) {
      PT_FAIL(change.what + ": the encoder wrote it");
    }
  }
}

PT_TEST(contract_encoding, the_encoder_writes_no_table_the_decoder_refuses) {
  TopologyDraft members = rich_draft();
  members.groups.front().members.resize(limits::kMaxGroupMemberCount + 1, members.groups.front().members.front());
  PT_CHECK_ERROR(encode_draft(members), ErrorCode::LimitExceeded);
  TopologyDraft endpoints = rich_draft();
  endpoints.constraints.front().members.resize(limits::kMaxExclusivityMemberCount + 1,
                                               endpoints.constraints.front().members.front());
  PT_CHECK_ERROR(encode_draft(endpoints), ErrorCode::LimitExceeded);
}

PT_TEST(contract_encoding, the_encoder_writes_no_other_schema_version) {
  const auto topology = Topology::create_first(rich_draft());
  PT_REQUIRE_OK(topology);
  TopologyHeader header = topology.value().header();
  header.schema_version = static_cast<std::uint16_t>(kCanonicalSchemaVersion + 1);
  const TopologyDraft draft = topology.value().to_draft();
  PT_CHECK_ERROR(encode_topology(header, draft.nodes, draft.edges, draft.groups, draft.aliases, draft.constraints),
                 ErrorCode::UnsupportedSchemaVersion);
}

PT_TEST(contract_encoding, a_refused_publication_leaves_nothing_staged) {
  ptest::Scratch scratch;
  auto store = ptest::create_store(scratch.file("store"));
  PT_REQUIRE_OK(store);
  auto request = ptest::make_request(store.value(), rich_draft(), "mutation-1");
  PT_REQUIRE_OK(request);
  request.value().draft.constraints.front().display_name = "a\x01";
  PT_CHECK_FALSE(store.value().publish(request.value()).has_value());
  PT_CHECK_EQ(scratch.names("store/staging").size(), std::size_t{0});
  PT_CHECK_EQ(scratch.names("store/generations").size(), std::size_t{0});

  request.value().draft = rich_draft();
  const auto published = store.value().publish(request.value());
  PT_REQUIRE_OK(published);
  PT_CHECK_EQ(published.value().generation.value(), std::uint64_t{1});
}

PT_TEST(contract_encoding, the_image_does_not_depend_on_the_order_of_the_tables) {
  const TopologyDraft draft = rich_draft();
  const auto topology = Topology::create_first(draft);
  PT_REQUIRE_OK(topology);
  const std::string expected = topology.value().canonical_bytes().value();
  const auto as_given = encode_draft(draft);
  PT_REQUIRE_OK(as_given);
  PT_CHECK(as_given.value() == expected);
  const auto backwards = encode_draft(reversed(draft));
  PT_REQUIRE_OK(backwards);
  PT_CHECK(backwards.value() == expected);
}

PT_TEST(contract_encoding, the_image_names_a_node_and_not_its_alias) {
  const TopologyDraft draft = rich_draft();
  const auto expected = encode_draft(Topology::create_first(draft).value().to_draft());
  PT_REQUIRE_OK(expected);
  const NodeId alias = NodeId::parse("pdu-a-legacy").value();
  const NodeId node = NodeId::parse("pdu-a").value();
  // Sorted tables, so that only the spelling is left to the encoder.
  TopologyDraft spelled = Topology::create_first(draft).value().to_draft();
  for (Edge& edge : spelled.edges) {
    if (edge.from.node == node) {
      edge.from.node = alias;
    }
    if (edge.to.node == node) {
      edge.to.node = alias;
    }
  }
  spelled.groups.front().members.front().node = alias;
  const auto encoded = encode_draft(spelled);
  PT_REQUIRE_OK(encoded);
  PT_CHECK(encoded.value() == expected.value());
}

PT_TEST(contract_encoding, different_drafts_without_an_image_have_different_content) {
  std::set<Digest> digests;
  std::size_t drafts = 0;
  for (const DraftChange& change : undecodable_values()) {
    TopologyDraft draft = rich_draft();
    change.apply(draft);
    PT_CHECK(mutation_content_digest(draft) == mutation_content_digest(reversed(draft)));
    digests.insert(mutation_content_digest(draft));
    draft.nodes.front().display_name = "another content";
    digests.insert(mutation_content_digest(draft));
    drafts += 2;
  }
  PT_CHECK_EQ(digests.size(), drafts);
}

PT_TEST(contract_encoding, every_field_of_a_draft_is_part_of_its_content) {
  std::vector<DraftChange> changes;
  const auto add = [&changes](std::string what, std::function<void(TopologyDraft&)> apply) {
    changes.push_back(DraftChange{std::move(what), std::move(apply)});
  };
  add("nothing", [](TopologyDraft&) {});
  add("facility", [](TopologyDraft& d) { d.facility.identity += "x"; });
  add("facility generation", [](TopologyDraft& d) { d.facility.generation = ExternalGeneration(77); });
  add("producer", [](TopologyDraft& d) { d.provenance.producer += "x"; });
  add("origin", [](TopologyDraft& d) { d.provenance.origin = ProvenanceOrigin::Authored; });
  add("witness", [](TopologyDraft& d) { d.provenance.witness += "x"; });
  add("source", [](TopologyDraft& d) { d.provenance.source_reference.reset(); });
  add("source generation",
      [](TopologyDraft& d) { d.provenance.source_reference->generation = ExternalGeneration(10); });
  add("epoch", [](TopologyDraft& d) { d.provenance.authority_epoch = AuthorityEpoch(6); });
  add("winding", [](TopologyDraft& d) {
    ptest::attributes_of<TransformerAttributes>(d, "xfmr-1").winding.reset();
  });
  add("tertiary", [](TopologyDraft& d) {
    ptest::attributes_of<TransformerAttributes>(d, "xfmr-1").tertiary_class.reset();
  });
  add("transition", [](TopologyDraft& d) {
    ptest::attributes_of<TransferLinkAttributes>(d, "link-1").transition.reset();
  });
  add("consumer kind", [](TopologyDraft& d) {
    ptest::attributes_of<LoadAttachmentPointAttributes>(d, "lap-1").consumer.kind = ExternalRefKind::Rack;
  });
  add("node reference", [](TopologyDraft& d) { ptest::node_named(d, "sw-a").references.pop_back(); });
  add("edge identity", [](TopologyDraft& d) { d.edges.back().id = EdgeId::parse("e-other").value(); });
  add("group name", [](TopologyDraft& d) { d.groups.back().display_name += "x"; });
  add("group scheme", [](TopologyDraft& d) { d.groups.back().scheme = RedundancyScheme::N; });
  add("distinct domains", [](TopologyDraft& d) { d.groups.front().require_distinct_failure_domains = true; });
  add("member domain", [](TopologyDraft& d) { d.groups.front().members.front().failure_domain.reset(); });
  add("alias target", [](TopologyDraft& d) { d.aliases.back().target = NodeId::parse("bus-a").value(); });
  add("constraint name", [](TopologyDraft& d) { d.constraints.front().display_name.clear(); });
  add("constraint member",
      [](TopologyDraft& d) { d.constraints.front().members.push_back(d.constraints.back().members.front()); });
  std::set<Digest> contents;
  std::set<Digest> generations;
  for (const DraftChange& change : changes) {
    TopologyDraft draft = rich_draft();
    change.apply(draft);
    const auto topology = Topology::create_first(draft);
    if (!topology.has_value()) {
      PT_FAIL(change.what + ": " + topology.error().to_string());
      continue;
    }
    if (!contents.insert(mutation_content_digest(draft)).second) {
      PT_FAIL(change.what + " is not part of the content identity");
    }
    if (!generations.insert(topology.value().digest()).second) {
      PT_FAIL(change.what + " is not part of the generation digest");
    }
  }
}

PT_TEST(contract_encoding, digests_of_released_generations_stay_the_same) {
  const auto reference = ptest::parse_document(ptest::reference_document());
  PT_REQUIRE_OK(reference);
  PT_CHECK_EQ(Topology::create_first(reference.value()).value().digest().to_hex(),
              std::string("c5da802139d6bbf563570498ed1bbef9380ac2b5173fa3b402c4bc15ebc5b89b"));
  PT_CHECK_EQ(mutation_content_digest(reference.value()).to_hex(),
              std::string("09ac741b707ee8a051960fad63bf9e959cacfae4c60781ea7dbf741cf8a126ec"));
  const TopologyDraft rich = rich_draft();
  PT_CHECK_EQ(Topology::create_first(rich).value().digest().to_hex(),
              std::string("e7904e701effec122e143751962d5921ca3e8717d02f39f866c632a6a72dfd38"));
  PT_CHECK_EQ(mutation_content_digest(rich).to_hex(),
              std::string("62f1c6097aa55aeff6bf1f5d0cec9b8ec7888c40ed39ff722f9af0371cadd384"));
}
