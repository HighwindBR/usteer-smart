# usteer-ng remote peer boundary — lab threat review

Scope: branch `w6x/smart-telemetry-0.2.0`, candidate RC2.10 (r21). This is a design review, not a penetration test or an authorization to enable remote exchange.

## Verified implementation details

- The daemon publishes native libubox blob datagrams over UDP port 16720 (IPv4 or IPv6 multicast/broadcast as configured) with a process-local host ID, a sequence number, and AP/station information.
- Incoming messages are accepted only when an incoming interface matches the configured local interface list. This is a network-interface filter, **not sender authentication**.
- The native wire envelope and nested fields are validated for lengths and types before parsing (RC2.9.1), and remote node updates use checked allocations (RC2.8). These checks protect against malformed inputs and some memory faults; they do not establish the identity of the sender or freshness of claims.
- There is no cryptographic MAC/signature, shared secret or replay-proof authenticated sequence in the inspected remote announcement format. The peer ID is not a trust credential.
- With `local_mode=true`, the receiving handler drops announcements and the daemon's remote update path does not perform its usual multi-AP exchange; do not infer that setting alone is a validated complete deployment configuration.

## Risk and recommendations

In multi-AP mode, a device able to inject datagrams on an allowed L2 segment may be able to spoof observed remote AP/station information. In a network where steering policy consumes this information, that can influence candidate selection or service availability. A validly formatted packet may still contain dishonest values. Memory-safe parsing is not packet authentication.

For a **single-AP, observation-only** laboratory plan, keep remote exchange disabled unless it is explicitly necessary, retain the normal firewall/LAN boundaries, and avoid exposing the protocol to WAN or untrusted guest networks. For genuine multi-AP deployment, require a separate design for authenticated peers and bounded replay handling (or a strictly isolated management link) and an independent interop test with real peers.

This candidate does **not** add peer authentication, prove a secure multi-AP topology, change RF steering, deploy to the physical W6x, or certify any production configuration. Preserve the existing rollback/deployment gate.
