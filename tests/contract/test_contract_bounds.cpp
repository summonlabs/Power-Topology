// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// The bounds of an import document: what stands at a bound is accepted, one more is refused, and
// what the model can hold fits into a document.

#include <cstddef>
#include <cstdint>
#include <string>

#include "test_framework.hpp"

#include "dccp/power_topology/import.hpp"
#include "dccp/power_topology/limits.hpp"
#include "dccp/power_topology/topology.hpp"

namespace {

using namespace dccp::power_topology;

const std::string kFacility = "facility facility:dc-1@7\n";

Result<TopologyDraft> with_line(const std::string& line) { return parse_import(kFacility + line + "\n"); }

PT_TEST(contract_bounds, a_group_of_the_full_member_count_is_one_line) {
  std::string line = "group g1 scheme=two_n name=\"all\" require-distinct-failure-domains require-independent-paths";
  for (std::size_t index = 0; index < limits::kMaxGroupMemberCount; ++index) {
    line += " unit-" + std::to_string(index) + ":failure_domain:row-" + std::to_string(index) + "@1";
  }
  const auto whole = with_line(line);
  PT_REQUIRE_OK(whole);
  PT_CHECK_EQ(whole.value().groups.front().members.size(), limits::kMaxGroupMemberCount);
  const auto more = with_line(line + " unit-more");
  PT_CHECK_ERROR(more, ErrorCode::LimitExceeded);
  for (int count = 0; count < 100; ++count) {
    line += " a";
  }
  PT_CHECK_ERROR(with_line(line), ErrorCode::LimitExceeded);
}

PT_TEST(contract_bounds, a_constraint_of_the_full_member_count_is_one_line) {
  std::string line = "exclusive x1 max=1023 name=\"all\"";
  for (std::size_t index = 0; index < limits::kMaxExclusivityMemberCount; ++index) {
    line += " unit-" + std::to_string(index) + ".input_a";
  }
  const auto whole = with_line(line);
  PT_REQUIRE_OK(whole);
  PT_CHECK_EQ(whole.value().constraints.front().members.size(), limits::kMaxExclusivityMemberCount);
  PT_CHECK_ERROR(with_line(line + " unit-more.input_a"), ErrorCode::LimitExceeded);
}

PT_TEST(contract_bounds, a_node_with_every_long_reference_is_one_line) {
  std::string line = "node n1 load_attachment_point attachment=single_corded name=\"" +
                     std::string(limits::kMaxDisplayNameBytes, 'n') + "\" consumer=" +
                     std::string(limits::kMaxExternalIdentityBytes, 'c') + "@18446744073709551615";
  for (std::size_t index = 0; index < limits::kMaxNodeReferences; ++index) {
    line += " ref=failure_domain:" + std::string(limits::kMaxExternalIdentityBytes, 'r') + "@18446744073709551615";
  }
  const auto whole = with_line(line);
  PT_REQUIRE_OK(whole);
  PT_CHECK_EQ(whole.value().nodes.front().references.size(), limits::kMaxNodeReferences);
  PT_CHECK_ERROR(with_line(line + " ref=a"), ErrorCode::LimitExceeded);
}

PT_TEST(contract_bounds, the_most_quoted_segments_of_a_token_do_not_block_the_parser) {
  // A token of nothing but quoted segments, as long as a token may be and longer than that.
  std::string segments;
  while (segments.size() + 3 <= 8000) {
    segments += "\"a\"";
  }
  PT_CHECK(!with_line("node n1 bus kind=main voltage=low_voltage ref=asset:" + segments).has_value());
  while (segments.size() < 4U * 1024U * 1024U) {
    segments += segments;
  }
  PT_CHECK(!with_line("node n1 bus kind=main voltage=low_voltage ref=asset:" + segments).has_value());
}

PT_TEST(contract_bounds, every_text_is_accepted_at_its_bound_and_refused_above_it) {
  const std::string bus = " bus kind=main voltage=low_voltage";
  const auto text = [](std::size_t size) { return std::string(size, 'a'); };
  PT_CHECK_OK(with_line("node " + text(limits::kMaxIdentifierBytes) + bus));
  PT_CHECK_ERROR(with_line("node " + text(limits::kMaxIdentifierBytes + 1) + bus), ErrorCode::MalformedIdentifier);
  PT_CHECK_OK(with_line("node n1" + bus + " name=" + text(limits::kMaxDisplayNameBytes)));
  PT_CHECK_ERROR(with_line("node n1" + bus + " name=" + text(limits::kMaxDisplayNameBytes + 1)), ErrorCode::TextTooLong);
  PT_CHECK_OK(with_line("group g1 a name=" + text(limits::kMaxDisplayNameBytes)));
  PT_CHECK_ERROR(with_line("group g1 a name=" + text(limits::kMaxDisplayNameBytes + 1)), ErrorCode::TextTooLong);
  const std::string constraint = "exclusive x1 max=1 a.input b.input name=";
  PT_CHECK_OK(with_line(constraint + text(limits::kMaxDisplayNameBytes)));
  PT_CHECK_ERROR(with_line(constraint + text(limits::kMaxDisplayNameBytes + 1)), ErrorCode::TextTooLong);
  PT_CHECK_OK(with_line("provenance origin=authored producer=" + text(limits::kMaxProducerBytes)));
  PT_CHECK_ERROR(with_line("provenance origin=authored producer=" + text(limits::kMaxProducerBytes + 1)),
                 ErrorCode::TextTooLong);
  const std::string witness = "provenance origin=authored producer=p witness=";
  PT_CHECK_OK(with_line(witness + text(limits::kMaxWitnessBytes)));
  PT_CHECK_ERROR(with_line(witness + text(limits::kMaxWitnessBytes + 1)), ErrorCode::TextTooLong);
  // The bound counts the bytes of the text, not of its escaped spelling.
  std::string escaped;
  for (std::size_t index = 0; index < limits::kMaxExternalIdentityBytes; ++index) {
    escaped += "\\x01";
  }
  PT_CHECK_OK(with_line("node n1" + bus + " ref=asset:\"" + escaped + "\""));
  PT_CHECK_ERROR(with_line("node n1" + bus + " ref=asset:\"" + escaped + "\\x01\""), ErrorCode::TextTooLong);
}

PT_TEST(contract_bounds, lines_and_line_lengths_are_accepted_at_their_bounds) {
  std::string document = kFacility;
  document.append(limits::kMaxImportLines - 2, '\n');
  ImportStats stats;
  PT_CHECK_OK(parse_import(document, &stats));
  PT_CHECK_EQ(stats.lines, limits::kMaxImportLines);
  PT_CHECK_ERROR(parse_import(document + "\n"), ErrorCode::LimitExceeded);

  const std::string comment = "#" + std::string(limits::kMaxImportLineBytes - 1, 'x');
  PT_CHECK_OK(parse_import(kFacility + comment + "\r\n"));
  const auto longer = parse_import(kFacility + comment + "x\n");
  PT_CHECK_ERROR(longer, ErrorCode::LimitExceeded);
  PT_CHECK_EQ(longer.error().subject(), std::string("line 2"));
}

}  // namespace
