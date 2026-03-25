// src/itch/moldudp64.cpp
// MoldUDP64 transport framing — implementation notes.
//
// The header-only implementation in moldudp64.hpp is sufficient for most
// use cases. This file exists to provide a compilation unit for the module
// and to document edge cases.
//
// Edge cases:
//   - Heartbeat packets: MessageCount == 0, no message data follows
//   - End-of-session packets: SessionEnd indicator in session field
//   - Retransmission requests: handled at the UDP layer, not here
//
// The .itch historical file format is simply MoldUDP64 packets written
// sequentially without any inter-packet framing. The file reader maintains
// state across packet boundaries.

#include "itch/moldudp64.hpp"

// All logic is inline in moldudp64.hpp.
// This compilation unit is intentionally minimal.

namespace itch {
namespace moldudp64 {

// Validate that the PacketHeader struct is the expected size.
// This fires a linker error if the struct is incorrectly padded.
static_assert(sizeof(PacketHeader) == HEADER_SIZE,
              "MoldUDP64 PacketHeader size mismatch — check struct packing");

} // namespace moldudp64
} // namespace itch
