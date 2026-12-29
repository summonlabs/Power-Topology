// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// Internal canonical decoding support. Not installed.

#ifndef DCCP_POWER_TOPOLOGY_SRC_CANONICAL_INTERNAL_HPP
#define DCCP_POWER_TOPOLOGY_SRC_CANONICAL_INTERNAL_HPP

#include <string>
#include <string_view>
#include <vector>

#include "dccp/power_topology/model.hpp"
#include "dccp/power_topology/result.hpp"
#include "dccp/power_topology/topology.hpp"

namespace dccp::power_topology::internal {

/// Decoded canonical image. The caller re-validates the tables through
/// Topology::create so that a decoded generation is subject to exactly the same
/// structural rules as a draft.
struct DecodedImage {
  TopologyHeader header;
  std::vector<Node> nodes;
  std::vector<Edge> edges;
  std::vector<RedundancyGroup> groups;
  std::vector<Alias> aliases;
  std::vector<ExclusivityConstraint> constraints;
};

/// Decodes a canonical generation image. Rejects a truncated, oversized,
/// malformed or unsupported-version image; never partially applies one.
/// So is an image that is not in canonical order: it would be a second spelling
/// of one generation.
Result<DecodedImage> decode_image(std::string_view bytes);

struct CanonicalTables;

/// Every value of the header and the tables as it is, also those that no
/// canonical image can hold. No decoder reads it; it tells such drafts apart.
Result<std::string> encode_verbatim(const TopologyHeader& header, const CanonicalTables& tables);

}  // namespace dccp::power_topology::internal

#endif  // DCCP_POWER_TOPOLOGY_SRC_CANONICAL_INTERNAL_HPP
