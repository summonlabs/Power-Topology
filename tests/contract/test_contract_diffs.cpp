// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// Generation diff: every field of every table shows up, both directions mirror one
// another, and what is explained is safe to print.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "contract/query_support.hpp"
#include "test_rng.hpp"

namespace {

using namespace dccp::power_topology;
using ptest::build;
using ptest::draft_of;
using ptest::id;

/// The reference facility with a second group member set and one constraint.
std::string document() {
  return std::string(ptest::reference_document()) +
         "node pdu-c pdu kind=floor voltage=low_voltage\n"
         "node ups-1 ups topology=double_conversion voltage=low_voltage\n"
         "node tl-1 transfer_link kind=automatic transition=break_before_make voltage=low_voltage\n"
         "exclusive x-1 max=1 name=\"interlock\" sw-a.input sw-b.input\n";
}

TopologyDiff diff_of(const TopologyDraft& before, const TopologyDraft& after) {
  auto diff = diff_topologies(build(before), build(after));
  PT_REQUIRE_OK(diff);
  return diff.value();
}

std::string entries(const TopologyDiff& diff) {
  std::string out;
  for (const DiffEntry& entry : diff.entries) {
    out += std::string(to_token(entry.kind)) + " " + entry.subject + ": " + entry.detail + "\n";
  }
  return out;
}

ExternalRef reference(ExternalRefKind kind, const std::string& identity, std::uint64_t generation) {
  ExternalRef out;
  out.kind = kind;
  out.identity = identity;
  out.generation = ExternalGeneration(generation);
  return out;
}

Node& node_of(TopologyDraft& draft, const std::string& name) {
  for (Node& node : draft.nodes) {
    if (node.id.str() == name) {
      return node;
    }
  }
  PT_FAIL("no node " + name);
  throw ptest::TestAborted{};
}

struct Change {
  std::string name;
  std::string kind;
  std::string subject;
  std::function<void(TopologyDraft&)> apply;
};

/// One change for every field of every table that leaves the draft valid.
std::vector<Change> every_change() {
  const auto lv = VoltageClass::LowVoltage;
  return {
      {"feed class", "node_changed", "util-a",
       [](TopologyDraft& d) { std::get<UtilityFeedAttributes>(node_of(d, "util-a").attributes).feed_class = FeedClass::Dedicated; }},
      {"feed voltage", "node_changed", "util-a",
       [](TopologyDraft& d) { std::get<UtilityFeedAttributes>(node_of(d, "util-a").attributes).nominal_voltage.reset(); }},
      {"switchgear kind", "node_changed", "sw-a",
       [](TopologyDraft& d) { std::get<SwitchgearAttributes>(node_of(d, "sw-a").attributes).kind = SwitchgearKind::Panelboard; }},
      {"transformer tertiary", "node_changed", "xfmr-1",
       [lv](TopologyDraft& d) { std::get<TransformerAttributes>(node_of(d, "xfmr-1").attributes).tertiary_class = lv; }},
      {"transformer winding", "node_changed", "xfmr-1",
       [](TopologyDraft& d) { std::get<TransformerAttributes>(node_of(d, "xfmr-1").attributes).winding.reset(); }},
      {"ups topology", "node_changed", "ups-1",
       [](TopologyDraft& d) { std::get<UpsAttributes>(node_of(d, "ups-1").attributes).topology = UpsTopology::Rotary; }},
      {"ups voltage", "node_changed", "ups-1",
       [](TopologyDraft& d) { std::get<UpsAttributes>(node_of(d, "ups-1").attributes).voltage.reset(); }},
      {"bus kind", "node_changed", "bus-a",
       [](TopologyDraft& d) { std::get<BusAttributes>(node_of(d, "bus-a").attributes).kind = BusKind::Remote; }},
      {"pdu kind", "node_changed", "pdu-a",
       [](TopologyDraft& d) { std::get<PduAttributes>(node_of(d, "pdu-a").attributes).kind = PduKind::Rack; }},
      {"pdu voltage", "node_changed", "pdu-c",
       [](TopologyDraft& d) { std::get<PduAttributes>(node_of(d, "pdu-c").attributes).voltage = VoltageClass::HighVoltage; }},
      {"circuit voltage", "node_changed", "c-a1",
       [lv](TopologyDraft& d) { std::get<CircuitAttributes>(node_of(d, "c-a1").attributes).voltage = lv; }},
      {"transfer kind", "node_changed", "tl-1",
       [](TopologyDraft& d) { std::get<TransferLinkAttributes>(node_of(d, "tl-1").attributes).kind = TransferKind::Manual; }},
      {"transfer transition", "node_changed", "tl-1",
       [](TopologyDraft& d) { std::get<TransferLinkAttributes>(node_of(d, "tl-1").attributes).transition.reset(); }},
      {"transfer voltage", "node_changed", "tl-1",
       [](TopologyDraft& d) { std::get<TransferLinkAttributes>(node_of(d, "tl-1").attributes).voltage.reset(); }},
      {"consumer", "node_changed", "lap-1",
       [](TopologyDraft& d) { std::get<LoadAttachmentPointAttributes>(node_of(d, "lap-1").attributes).consumer.identity = "rack-43"; }},
      {"consumer generation", "node_changed", "lap-1",
       [](TopologyDraft& d) {
         std::get<LoadAttachmentPointAttributes>(node_of(d, "lap-1").attributes).consumer.generation = ExternalGeneration(9);
       }},
      {"display name", "node_changed", "bus-a", [](TopologyDraft& d) { node_of(d, "bus-a").display_name = "Main bus"; }},
      {"references", "node_changed", "bus-a",
       [](TopologyDraft& d) { node_of(d, "bus-a").references.push_back(reference(ExternalRefKind::Rack, "r-1", 2)); }},
      {"node kind", "node_changed", "tl-1",
       [](TopologyDraft& d) {
         BusAttributes bus;
         bus.voltage = VoltageClass::LowVoltage;
         node_of(d, "tl-1").attributes = bus;
       }},
      {"edge endpoint", "edge_changed", "e-pa",
       [](TopologyDraft& d) {
         for (Edge& edge : d.edges) {
           if (edge.id.str() == "e-pa") {
             edge.to.port = PortRole::InputB;
           }
         }
       }},
      {"group scheme", "group_changed", "rg-1", [](TopologyDraft& d) { d.groups[0].scheme = RedundancyScheme::NPlusOne; }},
      {"group name", "group_changed", "rg-1", [](TopologyDraft& d) { d.groups[0].display_name = "single feed"; }},
      {"group requirement", "group_changed", "rg-1",
       [](TopologyDraft& d) { d.groups[0].require_distinct_failure_domains = true; }},
      {"group member", "group_changed", "rg-1",
       [](TopologyDraft& d) {
         d.groups[0].members[1].node = id("pdu-c");
         d.groups[0].members[1].declared = "pdu-c";
       }},
      {"group member spelling", "group_changed", "rg-1",
       [](TopologyDraft& d) { d.groups[0].members[0].declared = "pdu-a-legacy"; }},
      {"group member failure domain", "group_changed", "rg-1",
       [](TopologyDraft& d) { d.groups[0].members[1].failure_domain = reference(ExternalRefKind::FailureDomain, "fd-z", 0); }},
      {"group member count", "group_changed", "rg-1", [](TopologyDraft& d) { d.groups[0].members.pop_back(); }},
      {"constraint name", "constraint_changed", "x-1", [](TopologyDraft& d) { d.constraints[0].display_name.clear(); }},
      {"constraint member", "constraint_changed", "x-1",
       [](TopologyDraft& d) { d.constraints[0].members[1] = Endpoint{id("sw-b"), PortRole::Output}; }},
      {"constraint member count", "constraint_changed", "x-1",
       [](TopologyDraft& d) { d.constraints[0].members.push_back(Endpoint{id("bus-a"), PortRole::Input}); }},
  };
}

PT_TEST(contract_diffs, every_field_of_every_table_is_a_difference) {
  const TopologyDraft before = draft_of(document());
  PT_CHECK_EQ(entries(diff_of(before, before)), std::string());
  for (const Change& change : every_change()) {
    TopologyDraft after = before;
    change.apply(after);
    const TopologyDiff diff = diff_of(before, after);
    if (diff.entries.size() != 1 || std::string(to_token(diff.entries[0].kind)) != change.kind ||
        diff.entries[0].subject != change.subject || diff.entries[0].detail.empty()) {
      PT_FAIL(change.name + " is reported as: " + entries(diff));
    }
    PT_CHECK_EQ(diff.node_delta, 0);
    PT_CHECK_EQ(diff.edge_delta, 0);
  }
}

PT_TEST(contract_diffs, a_replaced_group_member_is_named) {
  TopologyDraft after = draft_of(document());
  after.groups[0].members[1].node = id("pdu-c");
  after.groups[0].members[1].declared = "pdu-c";
  const std::string text = entries(diff_of(draft_of(document()), after));
  PT_CHECK(text.find("pdu-b") != std::string::npos);
  PT_CHECK(text.find("pdu-c") != std::string::npos);
}

PT_TEST(contract_diffs, a_replaced_constraint_member_is_named) {
  TopologyDraft after = draft_of(document());
  after.constraints[0].members[1] = Endpoint{id("sw-b"), PortRole::Output};
  const std::string text = entries(diff_of(draft_of(document()), after));
  PT_CHECK(text.find("sw-b.input") != std::string::npos);
  PT_CHECK(text.find("sw-b.output") != std::string::npos);
}

PT_TEST(contract_diffs, a_summary_that_was_reported_before_keeps_its_text) {
  TopologyDraft after = draft_of(document());
  after.groups[0].scheme = RedundancyScheme::N;
  PT_CHECK_EQ(entries(diff_of(draft_of(document()), after)),
              std::string("group_changed rg-1: two_n members=2 -> n members=2\n"));
}

PT_TEST(contract_diffs, an_element_of_another_kind_still_shows_its_name_and_references) {
  const TopologyDraft before = draft_of(document());
  TopologyDraft after = before;
  Node& node = node_of(after, "tl-1");
  node.attributes = BusAttributes{};
  node.display_name = "Bus now";
  node.references.push_back(reference(ExternalRefKind::Asset, "a-7", 3));
  PT_CHECK_EQ(entries(diff_of(before, after)),
              std::string("node_changed tl-1: display_name=\"\"->\"Bus now\"\n"
                          "node_changed tl-1: kind=transfer_link->bus\n"
                          "node_changed tl-1: references=0->1\n"));
}

PT_TEST(contract_diffs, preserved_external_text_is_safe_to_print) {
  const TopologyDraft before = draft_of(document());
  TopologyDraft after = before;
  // Any UTF-8 without NUL is a legal external identity.
  std::get<LoadAttachmentPointAttributes>(node_of(after, "lap-1").attributes).consumer.identity =
      "rack\n  impact: util-a has no structural source path\x1b[2J";
  after.groups[0].members[0].failure_domain = reference(ExternalRefKind::FailureDomain, "fd\r\nfd", 1);
  const TopologyDiff diff = diff_of(before, after);
  PT_CHECK_EQ(diff.entries.size(), std::size_t{2});
  for (const std::string& line : explain_diff(diff)) {
    for (const char byte : line) {
      PT_CHECK(static_cast<unsigned char>(byte) >= 0x20 && byte != 0x7F);
    }
  }
  // Plain identities read as they always did.
  std::get<LoadAttachmentPointAttributes>(node_of(after, "lap-1").attributes).consumer.identity = "rack-43";
  PT_CHECK(entries(diff_of(before, after)).find("consumer=asset:rack-42@0->asset:rack-43@0") != std::string::npos);
}

/// The entry as the opposite direction has to report it, where that is plain text.
std::vector<std::string> mirrored(const TopologyDiff& diff, bool turned) {
  static const std::vector<std::pair<std::string, std::string>> opposites{
      {"node_added", "node_removed"}, {"edge_added", "edge_removed"},           {"group_added", "group_removed"},
      {"alias_added", "alias_removed"}, {"constraint_added", "constraint_removed"}};
  std::vector<std::string> out;
  for (const DiffEntry& entry : diff.entries) {
    std::string kind(to_token(entry.kind));
    bool one_sided = false;
    for (const auto& [added, removed] : opposites) {
      if (kind == added || kind == removed) {
        one_sided = true;
        if (turned) {
          kind = kind == added ? removed : added;
        }
        break;
      }
    }
    out.push_back(kind + " " + entry.subject + (one_sided ? ": " + entry.detail : ""));
  }
  std::sort(out.begin(), out.end());
  return out;
}

PT_TEST(contract_diffs, both_directions_mirror_one_another) {
  ptest::Rng rng(232);
  const TopologyDraft base = draft_of(document());
  const std::vector<Change> changes = every_change();
  for (int round = 0; round < 60; ++round) {
    TopologyDraft before = base;
    TopologyDraft after = base;
    for (int step = 0; step < 4; ++step) {
      const Change& change = changes[static_cast<std::size_t>(rng.uniform_below(changes.size()))];
      if (change.name == "node kind" || change.name.rfind("transfer", 0) == 0) {
        continue;  // one of them changes the kind the others need
      }
      change.apply(rng.chance(1, 2) ? before : after);
    }
    if (rng.chance(1, 2)) {
      (rng.chance(1, 2) ? before : after).aliases.clear();
    }
    if (rng.chance(1, 2)) {
      (rng.chance(1, 2) ? before : after).constraints.clear();
    }
    if (rng.chance(1, 3)) {
      after.groups.clear();
    }
    if (rng.chance(1, 2)) {
      std::vector<Edge>& edges = (rng.chance(1, 2) ? before : after).edges;
      edges.erase(std::remove_if(edges.begin(), edges.end(), [](const Edge& edge) { return edge.kind == EdgeKind::Tie; }),
                  edges.end());
    }
    const TopologyDiff there = diff_of(before, after);
    const TopologyDiff back = diff_of(after, before);
    PT_CHECK_EQ(mirrored(there, true), mirrored(back, false));
    PT_CHECK_EQ(there.node_delta, -back.node_delta);
    PT_CHECK_EQ(there.edge_delta, -back.edge_delta);
    PT_CHECK_EQ(there.before_digest.to_hex(), back.after_digest.to_hex());
    // No entry and an equal content are the same thing: facility and provenance never change here.
    PT_CHECK_EQ(there.entries.empty(), there.before_digest == there.after_digest);
    for (std::size_t index = 1; index < there.entries.size(); ++index) {
      const DiffEntry& previous = there.entries[index - 1];
      const DiffEntry& current = there.entries[index];
      PT_CHECK(std::make_pair(static_cast<int>(previous.kind), previous.subject) <=
               std::make_pair(static_cast<int>(current.kind), current.subject));
    }
  }
}

PT_TEST(contract_diffs, a_diff_of_exactly_the_documented_size_is_answered) {
#if defined(NDEBUG) && !defined(__SANITIZE_ADDRESS__)
  const auto feeds_named = [](const std::string& prefix, std::size_t count) {
    TopologyDraft draft = draft_of(ptest::document_head() + ptest::feed("common"));
    for (std::size_t index = 0; index < count; ++index) {
      Node node = draft.nodes.front();
      node.id = id(prefix + std::to_string(index));
      draft.nodes.push_back(node);
    }
    return draft;
  };
  const TopologyDraft before = feeds_named("a", limits::kMaxNodeCount - 1);
  TopologyDraft after = feeds_named("b", limits::kMaxNodeCount - 1);
  for (const char* alias : {"x1", "x2"}) {
    Alias entry;
    entry.id = AliasId::parse(alias).value();
    entry.target = id("common");
    after.aliases.push_back(entry);
  }
  const Topology old_side = build(before);
  auto exact = diff_topologies(old_side, build(after));
  PT_REQUIRE_OK(exact);
  PT_CHECK_EQ(exact.value().entries.size(), limits::kMaxDiffEntries);
  after.aliases.push_back(after.aliases.back());
  after.aliases.back().id = AliasId::parse("x3").value();
  PT_CHECK_ERROR(diff_topologies(old_side, build(after)), ErrorCode::LimitExceeded);
#endif
}

}  // namespace
