// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// The "ptg" grammar of import.hpp: what a line may say, what it means, and what is refused.

#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "test_framework.hpp"

#include "dccp/power_topology/import.hpp"
#include "dccp/power_topology/model.hpp"
#include "dccp/power_topology/result.hpp"
#include "dccp/power_topology/topology.hpp"

namespace {

using namespace dccp::power_topology;

const std::string kFacility = "facility facility:dc-1@7\n";

// The line of an error: its subject starts with it, or it is one of the details.
bool names_line(const Error& error, std::size_t number) {
  const std::string line = "line " + std::to_string(number);
  if (error.subject() == line || error.subject().rfind(line + " ", 0) == 0) {
    return true;
  }
  for (const std::string& detail : error.details()) {
    if (detail == line) {
      return true;
    }
  }
  return false;
}

// The document must be refused with the code, and the error must name the line.
void refused(const std::string& document, ErrorCode code, std::size_t line, int at) {
  const Result<TopologyDraft> parsed = parse_import(document);
  const std::string about = "case at line " + std::to_string(at) + ": ";
  if (parsed.has_value()) {
    PT_FAIL(about + "accepted: " + document);
  } else if (parsed.error().code() != code) {
    PT_FAIL(about + "wrong code: " + parsed.error().to_string());
  } else if (!names_line(parsed.error(), line)) {
    PT_FAIL(about + "does not name line " + std::to_string(line) + ": " + parsed.error().to_string());
  }
}

#define REFUSED(document, code, line) refused((document), (code), (line), __LINE__)

// The one node of a document that holds a facility and this line.
Node node_of(const std::string& line) {
  const Result<TopologyDraft> parsed = parse_import(kFacility + line + "\n");
  PT_REQUIRE_OK(parsed);
  PT_REQUIRE(parsed.value().nodes.size() == 1U);
  return parsed.value().nodes.front();
}

RedundancyGroup group_of(const std::string& line) {
  const Result<TopologyDraft> parsed = parse_import(kFacility + line + "\n");
  PT_REQUIRE_OK(parsed);
  PT_REQUIRE(parsed.value().groups.size() == 1U);
  return parsed.value().groups.front();
}

PT_TEST(contract_grammar, a_required_node_key_that_is_missing_is_refused) {
  const std::vector<std::pair<std::string, std::vector<std::string>>> kinds = {
      {"utility_feed", {"class=dedicated"}},
      {"switchgear", {"kind=panelboard", "voltage=high_voltage"}},
      {"transformer", {"primary=high_voltage", "secondary=medium_voltage"}},
      {"ups", {"topology=rotary"}},
      {"bus", {"kind=remote", "voltage=high_voltage"}},
      {"pdu", {"kind=remote_power_panel", "voltage=high_voltage"}},
      {"circuit", {"kind=feeder"}},
      {"transfer_link", {"kind=manual"}},
      {"load_attachment_point", {"attachment=dual_corded", "consumer=rack-1"}},
  };
  for (const auto& entry : kinds) {
    std::string whole = "node n1 " + entry.first;
    for (const std::string& key : entry.second) {
      whole += " " + key;
    }
    PT_CHECK_OK(parse_import(kFacility + whole + "\n"));
    for (const std::string& missing : entry.second) {
      std::string line = "node n1 " + entry.first + " name=\"unit\"";
      for (const std::string& key : entry.second) {
        line += key == missing ? std::string() : " " + key;
      }
      REFUSED(kFacility + line + "\n", ErrorCode::MissingField, 2);
    }
  }
}

PT_TEST(contract_grammar, provenance_names_its_producer_and_its_origin) {
  REFUSED(kFacility + "provenance\n", ErrorCode::MissingField, 2);
  REFUSED(kFacility + "provenance origin=authored witness=w\n", ErrorCode::MissingField, 2);
  REFUSED(kFacility + "provenance producer=p witness=w\n", ErrorCode::MissingField, 2);
  const auto parsed = parse_import(kFacility + "provenance producer=p origin=recovered\n");
  PT_REQUIRE_OK(parsed);
  PT_CHECK_EQ(parsed.value().provenance.producer, std::string("p"));
  PT_CHECK(parsed.value().provenance.origin == ProvenanceOrigin::Recovered);
  PT_CHECK(parsed.value().provenance.witness.empty());
}

PT_TEST(contract_grammar, a_key_given_twice_is_refused_by_every_command) {
  for (const std::string twice :
       {"producer=q", "origin=authored", "witness=v", "source=registry:b", "authority-epoch=2", "PRODUCER=q"}) {
    REFUSED(kFacility + "provenance producer=p origin=imported witness=w source=registry:a authority-epoch=1 " + twice +
                "\n",
            ErrorCode::DuplicateField, 2);
  }
  REFUSED(kFacility + "group g1 scheme=two_n scheme=n a b\n", ErrorCode::DuplicateField, 2);
  REFUSED(kFacility + "group g1 name=x a name=y b\n", ErrorCode::DuplicateField, 2);
  REFUSED(kFacility + "exclusive x1 max=1 max=2 a.input b.input c.input\n", ErrorCode::DuplicateField, 2);
  REFUSED(kFacility + "exclusive x1 max=1 name=x name=y a.input b.input\n", ErrorCode::DuplicateField, 2);
  REFUSED(kFacility + "node n1 load_attachment_point attachment=dual_corded consumer=a consumer=b\n",
          ErrorCode::DuplicateField, 2);
}

PT_TEST(contract_grammar, consumer_kind_counts_wherever_it_stands) {
  for (const std::string line :
       {"node n1 load_attachment_point attachment=single_corded consumer=rack-7@3 consumer-kind=rack",
        "node n1 load_attachment_point attachment=single_corded consumer-kind=rack consumer=rack-7@3",
        "node n1 load_attachment_point consumer-kind=rack attachment=single_corded consumer=consumer:rack-7@3",
        "node n1 load_attachment_point consumer=\"rack-7\"@3 attachment=single_corded consumer-kind=rack"}) {
    const Node node = node_of(line);
    PT_REQUIRE(node.as_load_attachment_point() != nullptr);
    const ExternalRef& consumer = node.as_load_attachment_point()->consumer;
    PT_CHECK(consumer.kind == ExternalRefKind::Rack);
    PT_CHECK_EQ(consumer.identity, std::string("rack-7"));
    PT_CHECK_EQ(consumer.generation.value(), std::uint64_t{3});
  }
  REFUSED(kFacility + "node n1 load_attachment_point consumer-kind=rack attachment=single_corded\n",
          ErrorCode::MissingField, 2);
}

PT_TEST(contract_grammar, an_empty_quoted_token_is_not_passed_over) {
  REFUSED("facility \"\" facility:dc-1\n", ErrorCode::MalformedRecord, 1);
  REFUSED("facility \"\"\n", ErrorCode::MissingField, 1);
  REFUSED(kFacility + "node n1 bus \"\" kind=main voltage=low_voltage\n", ErrorCode::MalformedRecord, 2);
  REFUSED(kFacility + "edge \"\" e1 feeds a.output -> b.input\n", ErrorCode::MalformedRecord, 2);
  REFUSED(kFacility + "alias a1 \"\" sw\n", ErrorCode::MalformedRecord, 2);
  REFUSED(kFacility + "group g1 a \"\" b\n", ErrorCode::MalformedIdentifier, 2);
  REFUSED(kFacility + "\"\" alias a1 sw\n", ErrorCode::UnknownEnumToken, 2);
  // An empty value is a value.
  PT_CHECK(node_of("node n1 bus name=\"\" kind=main voltage=low_voltage").display_name.empty());
}

PT_TEST(contract_grammar, a_reference_without_an_identity_is_refused) {
  for (const std::string reference :
       {"asset:@5", "asset:\"\"@5", "@5", "\"\"@5", "asset:", "asset:\"\"", "\"\""}) {
    REFUSED(kFacility + "node n1 bus kind=main voltage=low_voltage ref=" + reference + "\n", ErrorCode::MissingField,
            2);
  }
  // In quotes the sign belongs to the identity.
  const Node node = node_of("node n1 bus kind=main voltage=low_voltage ref=asset:\"@5\" ref=\"@5\" ref=\"@\"@5");
  PT_REQUIRE(node.references.size() == 3U);
  PT_CHECK_EQ(node.references[0].identity, std::string("@5"));
  PT_CHECK_EQ(node.references[1].identity, std::string("@5"));
  PT_CHECK_EQ(node.references[2].identity, std::string("@"));
  PT_CHECK_EQ(node.references[2].generation.value(), std::uint64_t{5});
}

PT_TEST(contract_grammar, text_outside_quotes_is_ascii) {
  const std::string name = "Z\xC3\xBCrich";
  REFUSED(kFacility + "node n1 bus kind=main voltage=low_voltage name=" + name + "\n", ErrorCode::MalformedRecord, 2);
  REFUSED(kFacility + "node n1 bus kind=main voltage=low_voltage name=\"a\"" + name + "\n", ErrorCode::MalformedRecord,
          2);
  REFUSED(kFacility + "provenance producer=" + name + " origin=authored\n", ErrorCode::MalformedRecord, 2);
  REFUSED(kFacility + "provenance producer=p origin=authored witness=" + name + "\n", ErrorCode::MalformedRecord, 2);
  REFUSED(kFacility + "group g1 name=" + name + " a b\n", ErrorCode::MalformedRecord, 2);
  REFUSED(kFacility + "exclusive x1 max=1 name=" + name + " a.input b.input\n", ErrorCode::MalformedRecord, 2);
  REFUSED(kFacility + "n\xC3\xB6" "de n1 bus kind=main voltage=low_voltage\n", ErrorCode::UnknownEnumToken, 2);
  REFUSED("\xEF\xBB\xBF" + kFacility, ErrorCode::UnknownEnumToken, 1);
  // Quoted it is fine, as bytes or escaped, and so is a comment.
  PT_CHECK_EQ(node_of("node n1 bus kind=main voltage=low_voltage name=\"" + name + "\" # " + name).display_name, name);
  PT_CHECK_EQ(node_of("node n1 bus kind=main voltage=low_voltage name=\"Z\\xc3\\xbcrich\"").display_name, name);
}

PT_TEST(contract_grammar, an_identity_that_earlier_exports_wrote_unquoted_is_read) {
  const Node node = node_of("node n1 bus kind=main voltage=low_voltage ref=location:Z\xC3\xBCrich@4 ref=asset:a\\b=c");
  PT_REQUIRE(node.references.size() == 2U);
  PT_CHECK_EQ(node.references[0].identity, std::string("Z\xC3\xBCrich"));
  PT_CHECK_EQ(node.references[0].generation.value(), std::uint64_t{4});
  PT_CHECK_EQ(node.references[1].identity, std::string("a\\b=c"));
}

PT_TEST(contract_grammar, every_error_of_a_line_names_the_line) {
  const std::string before = "# first\n\n" + kFacility;  // the bad line is line 4
  for (const std::string line : {
           "node bad/name bus kind=main voltage=low_voltage", "node n1 nothing", "node n1 bus kind=nothing",
           "node n1 bus kind=main voltage=nothing", "node n1 bus kind=main voltage=low_voltage ref=nothing:x",
           "node n1 bus kind=main voltage=low_voltage ref=asset:\"\\x00\"",
           "node n1 bus kind=main voltage=low_voltage name=\"\\q\"", "edge e1 nothing a.input -> b.input",
           "edge e1 feeds a.nothing -> b.input", "edge e/1 feeds a.output -> b.input", "alias a/1 b", "alias a1 b/",
           "group g/1 a b", "group g1 scheme=nothing a b", "group g1 a/ b", "group g1 a:nothing:b c",
           "group g1 name=\"\\x01\" a", "exclusive x/1 max=1 a.input b.input", "exclusive x1 a.input b.input",
           "exclusive x1 max=2 a.input b.input", "exclusive x1 max=1 a.nothing b.input",
           "provenance producer= origin=authored", "provenance producer=\"\\x01\" origin=authored",
           "provenance producer=p origin=nothing", "provenance producer=p origin=authored source=nothing:x"}) {
    const auto parsed = parse_import(before + line + "\n" + "node last bus kind=main voltage=low_voltage\n");
    if (parsed.has_value()) {
      PT_FAIL("accepted: " + line);
    } else if (!names_line(parsed.error(), 4)) {
      PT_FAIL(line + " -> " + parsed.error().to_string());
    }
  }
  const auto twice = parse_import(before + "node n1 bus kind=main voltage=low_voltage\n" +
                                  "node n1 bus kind=main voltage=low_voltage\n");
  PT_CHECK_ERROR(twice, ErrorCode::DuplicateIdentifier);
  PT_CHECK(names_line(twice.error(), 5));
}

PT_TEST(contract_grammar, a_member_can_carry_every_failure_domain_and_every_name) {
  const RedundancyGroup equals = group_of("group g1 a:failure_domain:\"row=1\" b:failure_domain:row=2@4 c:\"x=y\"");
  PT_REQUIRE(equals.members.size() == 3U);
  PT_REQUIRE(equals.members[0].failure_domain.has_value() && equals.members[1].failure_domain.has_value() &&
             equals.members[2].failure_domain.has_value());
  PT_CHECK_EQ(equals.members[0].failure_domain->identity, std::string("row=1"));
  PT_CHECK_EQ(equals.members[1].failure_domain->identity, std::string("row=2"));
  PT_CHECK_EQ(equals.members[1].failure_domain->generation.value(), std::uint64_t{4});
  PT_CHECK_EQ(equals.members[2].failure_domain->identity, std::string("x=y"));

  const RedundancyGroup named = group_of(
      "group g1 \"require-independent-paths\" \"require-x\":failure_domain:fd \"row:7\" \"row:8\":rack:\"r:1\"@2");
  PT_CHECK(!named.require_independent_paths);
  PT_REQUIRE(named.members.size() == 4U);
  PT_CHECK_EQ(named.members[0].declared, std::string("require-independent-paths"));
  PT_CHECK_EQ(named.members[1].declared, std::string("require-x"));
  PT_CHECK_EQ(named.members[2].declared, std::string("row:7"));
  PT_CHECK(!named.members[2].failure_domain.has_value());
  PT_CHECK_EQ(named.members[3].declared, std::string("row:8"));
  PT_REQUIRE(named.members[3].failure_domain.has_value());
  PT_CHECK(named.members[3].failure_domain->kind == ExternalRefKind::Rack);
  PT_CHECK_EQ(named.members[3].failure_domain->identity, std::string("r:1"));
  // Outside quotes both stay what they were.
  PT_CHECK(group_of("group g1 require-independent-paths a").require_independent_paths);
  REFUSED(kFacility + "group g1 require-x a\n", ErrorCode::UnknownEnumToken, 2);
}

// -- controls: what the released parser did right ----------------------------

PT_TEST(contract_grammar, every_value_of_every_key_reaches_the_model) {
  const std::vector<std::string> voltages = {"low_voltage", "medium_voltage", "high_voltage", "extra_high_voltage"};
  for (std::size_t index = 0; index < voltages.size(); ++index) {
    const auto expected = static_cast<VoltageClass>(index);
    const std::string voltage = " voltage=" + voltages[index];
    PT_CHECK(node_of("node n utility_feed class=primary" + voltage).as_utility_feed()->nominal_voltage == expected);
    PT_CHECK(node_of("node n switchgear kind=panelboard" + voltage).as_switchgear()->voltage == expected);
    PT_CHECK(node_of("node n ups topology=rotary" + voltage).as_ups()->voltage == expected);
    PT_CHECK(node_of("node n bus kind=main" + voltage).as_bus()->voltage == expected);
    PT_CHECK(node_of("node n pdu kind=rack" + voltage).as_pdu()->voltage == expected);
    PT_CHECK(node_of("node n circuit kind=branch" + voltage).as_circuit()->voltage == expected);
    PT_CHECK(node_of("node n transfer_link kind=manual" + voltage).as_transfer_link()->voltage == expected);
    const Node transformer = node_of("node n transformer tertiary=" + voltages[index] + " secondary=" +
                                     voltages[3 - index] + " primary=" + voltages[index]);
    PT_CHECK(transformer.as_transformer()->primary_class == expected);
    PT_CHECK(transformer.as_transformer()->secondary_class == static_cast<VoltageClass>(3 - index));
    PT_CHECK(transformer.as_transformer()->tertiary_class == expected);
    PT_CHECK(!transformer.as_transformer()->winding.has_value());
  }
  PT_CHECK(!node_of("node n utility_feed class=tertiary").as_utility_feed()->nominal_voltage.has_value());
  PT_CHECK(!node_of("node n ups topology=rotary").as_ups()->voltage.has_value());
  PT_CHECK(!node_of("node n circuit kind=feeder").as_circuit()->voltage.has_value());
  PT_CHECK(!node_of("node n transfer_link kind=static").as_transfer_link()->transition.has_value());
  PT_CHECK(node_of("node n transfer_link kind=static transition=make_before_break").as_transfer_link()->transition ==
           TransferTransition::MakeBeforeBreak);
}

PT_TEST(contract_grammar, comments_line_ends_and_blanks_change_nothing) {
  const std::string line = "node n1 bus kind=main voltage=low_voltage name=\"a # b\\\" # c\\\\\" ref=asset:\"x#y\"@3";
  const Node expected = node_of(line);
  PT_CHECK_EQ(expected.display_name, std::string("a # b\" # c\\"));
  PT_CHECK_EQ(expected.references.front().identity, std::string("x#y"));
  for (const std::string& document :
       {kFacility + line, kFacility + line + "\r\n", kFacility + line + "# end", kFacility + line + "   \t # \"end",
        "\n\r\n#\n" + kFacility + "\t " + line + "\t\t", kFacility + "NODE n1\tBUS\t KIND=main  VOLTAGE=low_voltage "
        "NAME=\"a # b\\\" # c\\\\\" REF=asset:\"x#y\"@3\n"}) {
    const auto parsed = parse_import(document);
    PT_REQUIRE_OK(parsed);
    PT_REQUIRE(parsed.value().nodes.size() == 1U);
    PT_CHECK_EQ(parsed.value().nodes.front().display_name, expected.display_name);
    PT_CHECK(parsed.value().nodes.front().references == expected.references);
    PT_CHECK(parsed.value().nodes.front().id == expected.id);
  }
}

PT_TEST(contract_grammar, numbers_are_decimal_and_whole) {
  const auto epoch = [](const std::string& text) {
    return parse_import(kFacility + "provenance producer=p origin=authored authority-epoch=" + text + "\n");
  };
  const auto most = epoch("18446744073709551615");
  PT_REQUIRE_OK(most);
  PT_CHECK_EQ(most.value().provenance.authority_epoch.value(), UINT64_MAX);
  for (const std::string text :
       {"", "+1", "-1", "1 x", "1x", "0x10", "1.0", "1e3", "18446744073709551616", "\" 1\"", "\"1 \""}) {
    PT_CHECK(!epoch(text).has_value());
  }
  REFUSED("facility facility:dc-1@\n", ErrorCode::MalformedNumber, 1);
  REFUSED("facility facility:dc-1@7x\n", ErrorCode::MalformedNumber, 1);
  REFUSED("facility facility:dc-1@18446744073709551616\n", ErrorCode::MalformedNumber, 1);
  REFUSED(kFacility + "exclusive x1 max=4294967297 a.input b.input\n", ErrorCode::LimitExceeded, 2);
  REFUSED(kFacility + "exclusive x1 max=4294967295 a.input b.input\n", ErrorCode::ExclusivityCardinality, 2);
}

PT_TEST(contract_grammar, the_order_of_the_lines_does_not_matter) {
  const std::string document =
      "exclusive x1 max=1 pdu.input_a pdu.input_b\n"
      "group g1 scheme=two_n old-c1:fd-a c2:fd-b\n"
      "alias old-c1 c1\n"
      "edge e4 feeds c2.load -> lap.attachment\n"
      "edge e3 feeds pdu.output -> c2.line\n"
      "edge e2 feeds c1.load -> lap.attachment\n"
      "edge e1 feeds pdu.output -> c1.line\n"
      "node lap load_attachment_point attachment=dual_corded consumer=rack-7\n"
      "node c2 circuit in=pdu kind=branch\n"
      "node c1 circuit in=pdu kind=branch\n"
      "node pdu pdu kind=rack voltage=low_voltage\n"
      "provenance producer=p origin=authored\n"
      "facility facility:dc-1@7\n";
  std::vector<std::string> lines;
  for (std::size_t from = 0; from < document.size();) {
    const std::size_t end = document.find('\n', from) + 1;
    lines.push_back(document.substr(from, end - from));
    from = end;
  }
  std::set<std::string> digests;
  for (std::size_t turn = 0; turn < lines.size(); ++turn) {
    std::string turned;
    for (std::size_t index = 0; index < lines.size(); ++index) {
      turned += lines[(index * 5 + turn) % lines.size()];
    }
    const auto parsed = parse_import(turned);
    PT_REQUIRE_OK(parsed);
    const auto topology = Topology::create_first(parsed.value());
    PT_REQUIRE_OK(topology);
    digests.insert(topology.value().digest().to_hex());
  }
  PT_CHECK_EQ(digests.size(), std::size_t{1});
}

PT_TEST(contract_grammar, a_refused_document_leaves_the_statistics_alone) {
  ImportStats stats;
  stats.lines = 77;
  PT_CHECK(!parse_import(kFacility + "node n1 bus kind=main voltage=low_voltage\nbogus\n", &stats).has_value());
  PT_CHECK_EQ(stats.lines, std::size_t{77});
  PT_CHECK_EQ(stats.nodes, std::size_t{0});
}

PT_TEST(contract_grammar, every_error_code_has_a_name_of_its_own) {
  std::set<std::string_view> names;
  const auto last = static_cast<std::uint16_t>(ErrorCode::StructurallyImpossible);
  for (std::uint16_t raw = 0; raw <= last; ++raw) {
    const auto code = static_cast<ErrorCode>(raw);
    PT_CHECK(error_code_name(code) != "UNKNOWN_CODE");
    PT_CHECK(names.insert(error_code_name(code)).second);
    PT_CHECK(error_category_name(error_category(code)) != "UNKNOWN");
    PT_CHECK_EQ(error_category(code) == ErrorCategory::Ok, code == ErrorCode::Ok);
    PT_CHECK_EQ(error_category(code) == ErrorCategory::Internal, code == ErrorCode::InternalError);
  }
  PT_CHECK(error_code_name(static_cast<ErrorCode>(last + 1)) == "UNKNOWN_CODE");
  // A result is never a success without a value.
  const Result<int> nothing = Error();
  PT_CHECK_ERROR(nothing, ErrorCode::InternalError);
  const Result<void> nothing_either = Error();
  PT_CHECK(!nothing_either.has_value());
}

}  // namespace
