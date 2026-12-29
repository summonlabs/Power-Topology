// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// export_import() promises a text that parses to the same generation: the same canonical digest,
// whatever the topology holds. The tool's export carries that text into a file.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <locale>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "test_framework.hpp"
#include "test_rng.hpp"

#include "contract/run_program.hpp"
#include "contract/scratch.hpp"
#include "dccp/power_topology/canonical.hpp"
#include "dccp/power_topology/import.hpp"
#include "dccp/power_topology/limits.hpp"
#include "dccp/power_topology/model.hpp"
#include "dccp/power_topology/topology.hpp"

namespace {

using namespace dccp::power_topology;

NodeId node_id(const std::string& text) {
  const auto parsed = NodeId::parse(text);
  PT_REQUIRE_OK(parsed);
  return parsed.value();
}

ExternalRef reference(ExternalRefKind kind, const std::string& identity, std::uint64_t generation = 0) {
  const auto created = ExternalRef::create(kind, identity, ExternalGeneration(generation));
  PT_REQUIRE_OK(created);
  return created.value();
}

TopologyDraft empty_draft() {
  TopologyDraft draft;
  draft.facility = reference(ExternalRefKind::Facility, "dc-1", 7);
  draft.provenance.producer = "round trip";
  return draft;
}

void add_node(TopologyDraft& draft, const std::string& id, NodeAttributes attributes, std::string name = std::string(),
              std::vector<ExternalRef> references = {}) {
  auto node = Node::create(node_id(id), std::move(attributes), std::move(name), std::move(references));
  PT_REQUIRE_OK(node);
  draft.nodes.push_back(node.value());
}

void add_edge(TopologyDraft& draft, const std::string& id, EdgeKind kind, const std::string& from, PortRole from_port,
              const std::string& to, PortRole to_port) {
  const auto name = EdgeId::parse(id);
  PT_REQUIRE_OK(name);
  const auto edge = Edge::create(name.value(), kind, Endpoint{node_id(from), from_port}, Endpoint{node_id(to), to_port});
  PT_REQUIRE_OK(edge);
  draft.edges.push_back(edge.value());
}

RedundancyMember member(const std::string& id, std::optional<ExternalRef> failure_domain = std::nullopt) {
  RedundancyMember made;
  made.node = node_id(id);
  made.declared = id;
  made.failure_domain = std::move(failure_domain);
  return made;
}

void add_group(TopologyDraft& draft, const std::string& id, RedundancyScheme scheme, const std::string& name,
               std::vector<RedundancyMember> members, bool distinct = false, bool independent = false) {
  const auto parsed = RedundancyGroupId::parse(id);
  PT_REQUIRE_OK(parsed);
  auto group = RedundancyGroup::create(parsed.value(), scheme, name, std::move(members), distinct, independent);
  PT_REQUIRE_OK(group);
  draft.groups.push_back(group.value());
}

// Exports the generation, reads the text back and compares. Returns false after a failure.
bool survives(const Topology& original, const std::string& about) {
  const std::string text = export_import(original);
  const Result<TopologyDraft> parsed = parse_import(text);
  if (!parsed.has_value()) {
    PT_FAIL(about + ": the export is refused: " + parsed.error().to_string());
    return false;
  }
  const Result<Topology> again =
      Topology::create(original.generation(), original.parent_generation(), original.parent_digest(), parsed.value());
  if (!again.has_value()) {
    PT_FAIL(about + ": the export is no valid topology: " + again.error().to_string());
    return false;
  }
  if (!(again.value().digest() == original.digest())) {
    PT_FAIL(about + ": the export is another topology");
    return false;
  }
  if (export_import(again.value()) != text) {
    PT_FAIL(about + ": the second export differs");
    return false;
  }
  return true;
}

bool survives(const TopologyDraft& draft, const std::string& about) {
  const Result<Topology> topology = Topology::create_first(draft);
  if (!topology.has_value()) {
    PT_FAIL(about + ": no valid topology: " + topology.error().to_string());
    return false;
  }
  return survives(topology.value(), about);
}

// -- random topologies --------------------------------------------------------

class Generator {
 public:
  explicit Generator(std::uint64_t seed) : random_(seed) {}

  TopologyDraft draft() {
    TopologyDraft made;
    made.facility = ExternalRef{ExternalRefKind::Facility, text(true, 40), ExternalGeneration(number())};
    made.provenance.producer = text(false, 20);
    made.provenance.origin = static_cast<ProvenanceOrigin>(random_.uniform_below(4));
    made.provenance.witness = random_.chance(1, 3) ? std::string() : text(false, 60);
    if (random_.chance(1, 2)) {
      made.provenance.source_reference = external();
    }
    made.provenance.authority_epoch = AuthorityEpoch(number());

    const std::size_t single = 3 + random_.uniform_below(8);
    for (std::size_t index = 0; index < single; ++index) {
      add(made, attributes(static_cast<std::size_t>(random_.uniform_below(6))));
    }
    // A distribution unit with its circuits and the loads behind them.
    const auto level = static_cast<VoltageClass>(random_.uniform_below(4));
    const std::string pdu = add(made, PduAttributes{static_cast<PduKind>(random_.uniform_below(3)), level});
    const std::size_t loads = random_.uniform_below(4);
    for (std::size_t index = 0; index < loads; ++index) {
      const auto cords = static_cast<AttachmentKind>(random_.uniform_below(2));
      const std::string load = add(made, LoadAttachmentPointAttributes{cords, external()});
      for (std::size_t cord = 0; cord <= static_cast<std::size_t>(cords); ++cord) {
        CircuitAttributes circuit;
        if (random_.chance(1, 2)) {
          circuit.voltage = level;
        }
        const std::string branch = add(made, circuit);
        add_edge(made, id(), EdgeKind::Contains, pdu, PortRole::Enclosure, branch, PortRole::Enclosed);
        add_edge(made, id(), EdgeKind::Feeds, pdu, PortRole::Output, branch, PortRole::Line);
        add_edge(made, id(), EdgeKind::Feeds, branch, PortRole::Load, load, PortRole::Attachment);
      }
    }
    const std::string left = add(made, BusAttributes{BusKind::Main, level});
    const std::string right = add(made, SwitchgearAttributes{SwitchgearKind::MainSwitchboard, level});
    add_edge(made, id(), EdgeKind::Tie, left, PortRole::Tie, right, PortRole::Tie);

    std::vector<std::pair<std::string, std::string>> members;  // identity, spelling
    std::vector<Endpoint> endpoints;
    for (const Node& node : made.nodes) {
      if (is_redundancy_member_kind(node.kind())) {
        members.emplace_back(node.id.str(), node.id.str());
      }
      for (std::uint8_t port = 0; port <= static_cast<std::uint8_t>(PortRole::Enclosed); ++port) {
        if (port_allowed_for_kind(node.kind(), static_cast<PortRole>(port)) && random_.chance(1, 3)) {
          const auto role = static_cast<PortRole>(port);
          const auto* transformer = node.as_transformer();
          const auto* gear = node.as_switchgear();
          // A port the kind may have but this element does not is no member of a constraint.
          const bool absent =
              (role == PortRole::Tertiary && transformer != nullptr && !transformer->tertiary_class.has_value()) ||
              ((role == PortRole::InputA || role == PortRole::InputB) && gear != nullptr &&
               gear->kind != SwitchgearKind::AutomaticTransferSwitch &&
               gear->kind != SwitchgearKind::StaticTransferSwitch);
          if (!absent) {
            endpoints.push_back(Endpoint{node.id, role});
          }
        }
      }
    }
    for (auto& entry : members) {
      if (random_.chance(1, 3)) {
        const auto alias = AliasId::parse(id());
        PT_REQUIRE_OK(alias);
        made.aliases.push_back(Alias{alias.value(), node_id(entry.first)});
        entry.second = alias.value().str();
      }
    }
    const std::size_t groups = random_.uniform_below(4);
    for (std::size_t index = 0; index < groups; ++index) {
      random_.shuffle(members);
      std::vector<RedundancyMember> chosen;
      const bool distinct = random_.chance(1, 3);
      const std::size_t count = 1 + random_.uniform_below(members.size());
      for (std::size_t place = 0; place < count; ++place) {
        RedundancyMember one = member(members[place].second);
        one.node = node_id(random_.chance(1, 2) ? members[place].first : members[place].second);
        if (distinct || random_.chance(1, 2)) {
          one.failure_domain = external();
          // Any reference may stand there, but only one of this kind counts as a failure domain.
          if (distinct) {
            one.failure_domain->kind = ExternalRefKind::FailureDomain;
          }
          one.failure_domain->identity = std::to_string(place) + "=" + one.failure_domain->identity;
        }
        chosen.push_back(std::move(one));
      }
      add_group(made, id(), static_cast<RedundancyScheme>(random_.uniform_below(4)), name(), std::move(chosen), distinct,
                count == 1);
    }
    if (endpoints.size() >= 2) {
      random_.shuffle(endpoints);
      const auto parsed = ExclusivityConstraintId::parse(id());
      PT_REQUIRE_OK(parsed);
      const std::size_t count = 2 + random_.uniform_below(endpoints.size() - 1);
      const std::vector<Endpoint> chosen(endpoints.begin(), endpoints.begin() + static_cast<std::ptrdiff_t>(count));
      const auto constraint = ExclusivityConstraint::create(
          parsed.value(), name(), chosen, static_cast<std::uint32_t>(1 + random_.uniform_below(count - 1)));
      PT_REQUIRE_OK(constraint);
      made.constraints.push_back(constraint.value());
    }
    return made;
  }

 private:
  std::uint64_t number() {
    switch (random_.uniform_below(4)) {
      case 0:
        return 0;
      case 1:
        return UINT64_MAX;
      case 2:
        return random_.next();
      default:
        return random_.uniform_below(5000);
    }
  }

  // Identifiers of every shape, unique by their number.
  std::string id() {
    static const char* const starts[] = {"n", "A", "7", "require-", "require-independent-paths-", "row:", "a.b", "x--"};
    return starts[random_.uniform_below(8)] + std::to_string(++last_);
  }

  std::string text(bool control_characters, std::size_t longest) {
    static const char* const pieces[] = {"a",        "Z",   "0",  " ",   "\"",  "\\", "#",         "=",  ":",
                                         "@",        ".",   ",",  "->",  "\\n", "'",  "\xC3\xBC",  "\xE2\x82\xAC",
                                         "\xF0\x9F\x94\x8C", "\\\"", "@7", "\t",  "\n", "\r",        "\x01", "\x7F",
                                         "\xC2\x85"};
    std::string made;
    const std::size_t count = 1 + random_.uniform_below(longest / 4);
    for (std::size_t index = 0; index < count; ++index) {
      made += pieces[random_.uniform_below(control_characters ? 26 : 20)];
    }
    return made;
  }

  std::string name() { return random_.chance(1, 3) ? std::string() : text(false, 60); }

  ExternalRef external() {
    return ExternalRef{static_cast<ExternalRefKind>(random_.uniform_below(7)), text(true, 60),
                       ExternalGeneration(number())};
  }

  std::optional<VoltageClass> voltage() {
    if (random_.chance(1, 3)) {
      return std::nullopt;
    }
    return static_cast<VoltageClass>(random_.uniform_below(4));
  }

  VoltageClass level() { return static_cast<VoltageClass>(random_.uniform_below(4)); }

  NodeAttributes attributes(std::size_t kind) {
    switch (kind) {
      case 0:
        return UtilityFeedAttributes{static_cast<FeedClass>(random_.uniform_below(4)), voltage()};
      case 1:
        return SwitchgearAttributes{static_cast<SwitchgearKind>(random_.uniform_below(5)), level()};
      case 2: {
        TransformerAttributes made;
        made.primary_class = level();
        made.secondary_class = level();
        made.tertiary_class = voltage();
        if (random_.chance(2, 3)) {
          made.winding = static_cast<WindingConfiguration>(random_.uniform_below(5));
        }
        return made;
      }
      case 3:
        return UpsAttributes{static_cast<UpsTopology>(random_.uniform_below(4)), voltage()};
      case 4:
        return BusAttributes{static_cast<BusKind>(random_.uniform_below(3)), level()};
      default: {
        TransferLinkAttributes made;
        made.kind = static_cast<TransferKind>(random_.uniform_below(3));
        if (random_.chance(2, 3)) {
          made.transition = static_cast<TransferTransition>(random_.uniform_below(2));
        }
        made.voltage = voltage();
        return made;
      }
    }
  }

  std::string add(TopologyDraft& draft, const NodeAttributes& attributes) {
    const std::string made = id();
    std::vector<ExternalRef> references;
    if (random_.chance(1, 2)) {
      const std::size_t count = random_.uniform_below(limits::kMaxNodeReferences + 1);
      for (std::size_t index = 0; index < count; ++index) {
        references.push_back(external());
      }
    }
    add_node(draft, made, attributes, name(), std::move(references));
    return made;
  }

  ptest::Rng random_;
  std::uint64_t last_ = 0;
};

PT_TEST(contract_roundtrip, every_random_topology_is_exported_and_read_back) {
#if defined(__SANITIZE_ADDRESS__) || !defined(NDEBUG)
  const std::uint64_t rounds = 60;
#else
  const std::uint64_t rounds = 600;
#endif
  for (std::uint64_t round = 1; round <= rounds; ++round) {
    if (!survives(Generator(232000 + round).draft(), "round " + std::to_string(round))) {
      return;
    }
  }
}

// -- single values ------------------------------------------------------------

PT_TEST(contract_roundtrip, an_identity_keeps_every_byte_wherever_it_stands) {
  std::vector<std::string> identities = {"\xC3\xBC", "\xE2\x80\xA8", "\xF0\x9F\x94\x8C", "\\", "\\\"", "a\\", "\"\"",
                                         "@",        ":",            "facility:dc@7",    "->", "#",    " ",   "a b"};
  for (int byte = 1; byte < 0x80; ++byte) {
    identities.push_back("a" + std::string(1, static_cast<char>(byte)) + "b");
    identities.push_back(std::string(1, static_cast<char>(byte)));
  }
  for (const std::string& identity : identities) {
    for (const std::uint64_t generation : {std::uint64_t{0}, std::uint64_t{12}}) {
      TopologyDraft draft = empty_draft();
      draft.facility = reference(ExternalRefKind::Facility, identity, generation);
      draft.provenance.source_reference = reference(ExternalRefKind::Asset, identity, generation);
      add_node(draft, "u1", UtilityFeedAttributes{FeedClass::Dedicated, VoltageClass::HighVoltage}, "after",
               {reference(ExternalRefKind::Rack, identity, generation), reference(ExternalRefKind::Location, "next")});
      add_node(draft, "u2", UtilityFeedAttributes{});
      add_group(draft, "g1", RedundancyScheme::TwoN, std::string(),
                {member("u1", reference(ExternalRefKind::FailureDomain, identity, generation)), member("u2")});
      add_node(draft, "pdu", PduAttributes{});
      add_node(draft, "c1", CircuitAttributes{});
      add_node(draft, "lap",
               LoadAttachmentPointAttributes{AttachmentKind::SingleCorded,
                                             reference(ExternalRefKind::Consumer, identity, generation)});
      add_edge(draft, "e1", EdgeKind::Contains, "pdu", PortRole::Enclosure, "c1", PortRole::Enclosed);
      add_edge(draft, "e2", EdgeKind::Feeds, "pdu", PortRole::Output, "c1", PortRole::Line);
      add_edge(draft, "e3", EdgeKind::Feeds, "c1", PortRole::Load, "lap", PortRole::Attachment);
      if (!survives(draft, "identity [" + identity + "]")) {
        return;
      }
    }
  }
}

PT_TEST(contract_roundtrip, a_member_whose_identity_reads_like_the_grammar_stays_that_member) {
  TopologyDraft draft = empty_draft();
  // "row" and "row:7" are two elements; so are the two that are named like requirements.
  for (const std::string id : {"row", "row:7", "require-independent-paths", "require-x", "name", "scheme"}) {
    add_node(draft, id, BusAttributes{});
  }
  add_group(draft, "g1", RedundancyScheme::NPlusOne, "plain", {member("row:7"), member("require-independent-paths")});
  add_group(draft, "g2", RedundancyScheme::N, "",
            {member("row:7", reference(ExternalRefKind::FailureDomain, "x", 3)),
             member("require-x", reference(ExternalRefKind::Rack, "y:1")), member("name"), member("scheme")});
  const auto alias = AliasId::parse("require-distinct-failure-domains");
  PT_REQUIRE_OK(alias);
  draft.aliases.push_back(Alias{alias.value(), node_id("row")});
  RedundancyMember by_alias = member("row");
  by_alias.declared = "require-distinct-failure-domains";
  add_group(draft, "g3", RedundancyScheme::N, "", {by_alias, member("require-x")});
  survives(draft, "members");
}

PT_TEST(contract_roundtrip, a_stored_member_is_exported_as_the_element_it_is) {
  // An image written by an earlier version may hold a spelling that belongs to another element.
  TopologyDraft draft = empty_draft();
  add_node(draft, "a", BusAttributes{});
  add_node(draft, "b", BusAttributes{});
  add_group(draft, "g1", RedundancyScheme::N, "", {member("a")});
  draft.groups.front().members.front().declared = "b";
  TopologyHeader header;
  header.generation = TopologyGeneration(1);
  header.facility = draft.facility;
  header.provenance = draft.provenance;
  const auto image = encode_topology(header, draft.nodes, draft.edges, draft.groups, draft.aliases, draft.constraints);
  PT_REQUIRE_OK(image);
  const auto stored = Topology::decode(image.value());
  PT_REQUIRE_OK(stored);
  const auto parsed = parse_import(export_import(stored.value()));
  PT_REQUIRE_OK(parsed);
  PT_REQUIRE(parsed.value().groups.size() == 1U && parsed.value().groups.front().members.size() == 1U);
  PT_CHECK_EQ(parsed.value().groups.front().members.front().node.str(), std::string("a"));
}

PT_TEST(contract_roundtrip, the_largest_records_are_read_back) {
  TopologyDraft draft = empty_draft();
  const std::string dark(limits::kMaxExternalIdentityBytes, '\x01');
  std::vector<RedundancyMember> members;
  for (std::size_t index = 0; index < limits::kMaxGroupMemberCount; ++index) {
    std::string id = "pdu-" + std::to_string(index);
    id += std::string(limits::kMaxIdentifierBytes - id.size(), 'x');
    add_node(draft, id, PduAttributes{});
    members.push_back(member(id, reference(ExternalRefKind::FailureDomain, dark, 1000000 + index)));
  }
  add_group(draft, "g1", RedundancyScheme::DistributedRedundant, std::string(limits::kMaxDisplayNameBytes, '"'),
            std::move(members));
  std::vector<Endpoint> endpoints;
  for (std::size_t index = 0; index < limits::kMaxExclusivityMemberCount; ++index) {
    endpoints.push_back(Endpoint{draft.nodes[index].id, PortRole::InputA});
  }
  const auto id = ExclusivityConstraintId::parse("x1");
  PT_REQUIRE_OK(id);
  const auto constraint = ExclusivityConstraint::create(id.value(), "", endpoints, 1);
  PT_REQUIRE_OK(constraint);
  draft.constraints.push_back(constraint.value());
  add_node(draft, "references", BusAttributes{}, "",
           std::vector<ExternalRef>(limits::kMaxNodeReferences,
                                    reference(ExternalRefKind::FailureDomain, dark, UINT64_MAX)));
  survives(draft, "largest records");
}

PT_TEST(contract_roundtrip, a_generation_of_many_megabytes_is_read_back) {
  // 40 MiB of canonical image, well below the 64 MiB a generation may have.
  TopologyDraft draft = empty_draft();
  const std::string identity(limits::kMaxExternalIdentityBytes, 'r');
  for (std::size_t index = 0; index < 5000; ++index) {
    add_node(draft, "bus-" + std::to_string(index), BusAttributes{}, "",
             std::vector<ExternalRef>(limits::kMaxNodeReferences, reference(ExternalRefKind::Rack, identity, 1)));
  }
  survives(draft, "large generation");
}

PT_TEST(contract_roundtrip, the_locale_of_the_program_does_not_reach_the_export) {
  class Grouped : public std::numpunct<char> {
    char do_thousands_sep() const override { return '.'; }
    std::string do_grouping() const override { return "\3"; }
  };
  TopologyDraft draft = empty_draft();
  draft.provenance.authority_epoch = AuthorityEpoch(1234567);
  add_node(draft, "sw", SwitchgearAttributes{});
  const auto topology = Topology::create_first(draft);
  PT_REQUIRE_OK(topology);
  const std::string plain = export_import(topology.value());
  const std::locale before = std::locale::global(std::locale(std::locale::classic(), new Grouped));
  const std::string grouped = export_import(topology.value());
  std::locale::global(before);
  PT_CHECK_EQ(grouped, plain);
  PT_CHECK_OK(parse_import(grouped));
}

// -- the tool -----------------------------------------------------------------

#if defined(PROGRAM_PTOPCTL)

const char* const kDocument =
    "facility facility:\"dc #1\"@4\n"
    "provenance producer=\"cli \\\"x\\\"\" origin=reconciled witness=\"Z\xC3\xBCrich # 2\" source=asset:\"a\\nb\"@9\n"
    "node row:7 pdu kind=rack voltage=low_voltage name=\"unit = 7\"\n"
    "node row:8 pdu kind=rack voltage=low_voltage ref=location:\"b#2\"\n"
    "group g1 scheme=two_n \"row:7\":failure_domain:\"fd=1\" \"row:8\":failure_domain:\"fd=2\"\n";

class Tool {
 public:
  explicit Tool(const ptest::Scratch& scratch) : scratch_(scratch), folder_(ptest::Scratch::utf8(scratch.path())) {}

  ptest::Finished run(const std::vector<std::string>& arguments, const std::string& root = "store") const {
    std::vector<std::string> all = {"--root", root};
    all.insert(all.end(), arguments.begin(), arguments.end());
    return ptest::Program(scratch_, PROGRAM_PTOPCTL, all, folder_).finish();
  }

  void publish(const std::string& document, const std::string& mutation, const std::string& root = "store") const {
    PT_REQUIRE(ptest::write_bytes(scratch_.file(mutation + ".ptg"), document));
    const ptest::Finished done = run({"publish", "--file", mutation + ".ptg", "--mutation", mutation}, root);
    if (done.code != 0) {
      PT_FAIL("publish: " + done.err);
    }
  }

 private:
  const ptest::Scratch& scratch_;
  std::string folder_;
};

// The digest a file of the import grammar has as a first generation.
std::string digest_of(const std::string& document) {
  const auto parsed = parse_import(document);
  PT_REQUIRE_OK(parsed);
  const auto topology = Topology::create_first(parsed.value());
  PT_REQUIRE_OK(topology);
  return topology.value().digest().to_hex();
}

PT_TEST(contract_roundtrip, every_retained_generation_is_exported_by_the_tool) {
  const ptest::Scratch scratch;
  const Tool tool(scratch);
  PT_REQUIRE(tool.run({"init", "--facility", "facility:\"dc #1\"@4"}).code == 0);
  const std::string second = std::string(kDocument) + "node extra bus kind=main voltage=high_voltage\n";
  tool.publish(kDocument, "m1");
  tool.publish(second, "m2");
  PT_CHECK_EQ(tool.run({"export", "--generation", "1", "--file", "first.txt"}).code, 0);
  PT_CHECK_EQ(tool.run({"export", "--generation", "2", "--file", "second.txt"}).code, 0);
  PT_CHECK_EQ(tool.run({"export", "--file", "head.txt"}).code, 0);
  PT_CHECK_EQ(digest_of(ptest::read_bytes(scratch.file("first.txt"))), digest_of(kDocument));
  PT_CHECK_EQ(digest_of(ptest::read_bytes(scratch.file("second.txt"))), digest_of(second));
  PT_CHECK_EQ(ptest::read_bytes(scratch.file("head.txt")), ptest::read_bytes(scratch.file("second.txt")));
  PT_CHECK_EQ(digest_of(tool.run({"export", "--generation", "1"}).out), digest_of(kDocument));

  // The export of one store is the document of another.
  PT_REQUIRE(tool.run({"init", "--facility", "facility:\"dc #1\"@4"}, "other").code == 0);
  tool.publish(ptest::read_bytes(scratch.file("first.txt")), "m1", "other");
  PT_CHECK_EQ(tool.run({"export", "--file", "third.txt"}, "other").code, 0);
  PT_CHECK_EQ(ptest::read_bytes(scratch.file("third.txt")), ptest::read_bytes(scratch.file("first.txt")));
}

PT_TEST(contract_roundtrip, export_replaces_a_file_as_a_whole) {
  const ptest::Scratch scratch;
  const Tool tool(scratch);
  PT_REQUIRE(tool.run({"init", "--facility", "facility:\"dc #1\"@4"}).code == 0);
  tool.publish(kDocument, "m1");
  PT_REQUIRE(ptest::write_bytes(scratch.file("out.ptg"), std::string(100000, 'x')));
  PT_REQUIRE(ptest::write_bytes(scratch.file("out.ptg.part0"), "mine"));
  PT_CHECK_EQ(tool.run({"export", "--file", "out.ptg"}).code, 0);
  PT_CHECK_EQ(digest_of(ptest::read_bytes(scratch.file("out.ptg"))), digest_of(kDocument));
  PT_CHECK_EQ(ptest::read_bytes(scratch.file("out.ptg.part0")), std::string("mine"));

  // Refused: the file keeps what it had, and nothing is left beside it.
  PT_REQUIRE(ptest::write_bytes(scratch.file("kept.ptg"), "kept"));
  PT_CHECK_EQ(tool.run({"export", "--generation", "9", "--file", "kept.ptg"}).code, 5);
  PT_CHECK_EQ(ptest::read_bytes(scratch.file("kept.ptg")), std::string("kept"));
  PT_CHECK_EQ(tool.run({"export", "--file", "no-such-folder/out.ptg"}).code, 5);
  PT_CHECK_EQ(tool.run({"export", "--file", "store"}).code, 5);
  const std::vector<std::string> names = scratch.names();
  PT_CHECK_EQ(std::count_if(names.begin(), names.end(),
                            [](const std::string& name) { return name.find(".part") != std::string::npos; }),
              std::ptrdiff_t{1});
}

PT_TEST(contract_roundtrip, export_writes_a_file_of_any_name) {
  const ptest::Scratch scratch;
  const Tool tool(scratch);
  PT_REQUIRE(tool.run({"init", "--facility", "facility:\"dc #1\"@4"}).code == 0);
  tool.publish(kDocument, "m1");
  const std::string name = "f\xC3\xBC" "r au\xC3\x9F" "en.ptg";
  PT_CHECK_EQ(tool.run({"export", "--file", name}).code, 0);
  PT_CHECK_EQ(digest_of(ptest::read_bytes(scratch.file(name))), digest_of(kDocument));
}

#if defined(_WIN32)
PT_TEST(contract_roundtrip, a_file_that_cannot_be_written_keeps_its_content) {
  const ptest::Scratch scratch;
  const Tool tool(scratch);
  PT_REQUIRE(tool.run({"init", "--facility", "facility:\"dc #1\"@4"}).code == 0);
  tool.publish(kDocument, "m1");
  const std::string path = scratch.file("out.ptg");
  const std::string before = "the export of yesterday\n";
  PT_REQUIRE(ptest::write_bytes(path, before));
  // Somebody else holds the first bytes: the file opens, but writing into it fails.
  const HANDLE holder = ::CreateFileW(ptest::from_utf8(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  PT_REQUIRE(holder != INVALID_HANDLE_VALUE);
  PT_REQUIRE(::LockFile(holder, 0, 0, 16, 0) != 0);
  const ptest::Finished done = tool.run({"export", "--file", "out.ptg"});
  ::CloseHandle(holder);
  PT_CHECK_EQ(done.code, 5);
  PT_CHECK_EQ(ptest::read_bytes(path), before);
  for (const std::string& name : scratch.names()) {
    PT_CHECK(name.find(".part") == std::string::npos);
  }
}
#endif

#endif  // PROGRAM_PTOPCTL

}  // namespace
