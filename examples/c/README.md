# libzt C API usage examples

## Links

 - Getting Started: [docs.zerotier.com/sockets](https://docs.zerotier.com/sockets/tutorial.html)
 - C API [Reference docs](https://docs.zerotier.com/autogen/libzt/files/_zero_tier_sockets_8h)
 - C API [Header](../../include/ZeroTierSockets.h)

## Rotating port packet counter

`port-statistics` joins the test network `e3918db4832a3056` and displays cumulative physical ZeroTier UDP datagrams sent and received for a pool of candidate ports. Pass `RANGE_SIZE|PORT_RANGE [ACTIVE_PORTS [PORT_HITS]]`; for example, `port-statistics 30 3 100` selects a 30-port pool, while `port-statistics 43098-43117` binds and activates all exact ports 43098 through 43117 with rotation disabled. Supplying only `ACTIVE_PORTS` also leaves rotation disabled; rotation requires an explicit positive `PORT_HITS`. Packet totals are cumulative; the displayed activation hit count resets to zero when a port is deactivated or activated. Active ports are green; ports that cannot be rebound are shown in grey. Rows are ordered by most recently received datagram, with never-seen ports last; `last seen` shows the age of that datagram. With no arguments the defaults are a 30-port pool, all active, no rotation (`30 30 0`).

Each port row shows every emoji for source endpoints that have sent a datagram to that port. The source index lists sources by packet count. Traffic from the shared external IP of LEAF peers `1f5eb76bcf` and `b992819903` is split by UDP source port (for example `82.1.79.142/9993`); the shared IP is detected from their active paths, with `82.1.79.142` as a fallback. Other IPs are aggregated across source ports. The 100 most-seen sources get distinct animal emojis; additional sources get a numbered diamond marker. Legend entries are highlighted and tagged when that endpoint sent the recognized standalone probe. Counts include ordinary ZeroTier UDP traffic and standalone probes.

Incoming counts include datagrams delivered to libzt whether or not they contain valid ZeroTier packets; outgoing counts include UDP sends accepted by the local socket. A `probed` state specifically means the datagram payload matched `ZTS_PORT_PROBE_MAGIC`; it does not mean that ZeroTier authenticated the packet. The listener remains active for normal ZeroTier transport traffic.

The source section compares the existing raw endpoint counters with authenticated origin attribution. Raw counts group packets by observed IP address and UDP port; the new rows pair that endpoint with the NodeID returned by packet authentication, so multiple authenticated origins can share one endpoint. Direct/relayed columns summarize the mutable hop field observed on authenticated packets. They describe the observed route and are not proof that a packet was or was not relayed. The endpoint and peer-stat snapshots are sampled separately, so totals can differ slightly while traffic is arriving.

On Unix builds, `port-probe HOST PORT|START-END` sends the recognized marker once to each requested UDP port. For example, run `port-probe 88.157.116.13 43098-43117` on `pi3`, then check `port-statistics` for `probed` rows and their observed source addresses. The sender only confirms that its local OS accepted the UDP sends; receipt is confirmed by the `port-statistics` display. The host firewall and any upstream NAT must permit the probe packets to reach the listener.

Build it with the host examples enabled, then run `port-statistics` from the directory where you want its node identity and cache stored. The node must be authorized on the test network.
