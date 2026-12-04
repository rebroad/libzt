# libzt C API usage examples

## Links

 - Getting Started: [docs.zerotier.com/sockets](https://docs.zerotier.com/sockets/tutorial.html)
 - C API [Reference docs](https://docs.zerotier.com/autogen/libzt/files/_zero_tier_sockets_8h)
 - C API [Header](../../include/ZeroTierSockets.h)

## Rotating port packet counter

`port-statistics` joins the test network `e3918db4832a3056` and displays cumulative physical ZeroTier UDP datagrams sent and received for a pool of candidate ports. Pass `RANGE_SIZE|PORT_RANGE [ACTIVE_PORTS [PORT_HITS]]`; for example, `port-statistics 30 3 100` selects a 30-port pool, while `port-statistics 43098-43117` binds and activates all exact ports 43098 through 43117 with rotation disabled. Supplying only `ACTIVE_PORTS` also leaves rotation disabled; rotation requires an explicit positive `PORT_HITS`. Packet totals are cumulative; the displayed activation hit count resets to zero when a port is deactivated or activated. Ports that cannot be rebound are shown as stolen in grey; active ports are green. Rows are ordered by most recently received datagram, with never-seen ports last; `last seen` shows the age of that datagram. A port displays `probed` when it receives the recognized probe marker while active, with the sender address in the last column. With no arguments the defaults are a 30-port pool, all active, no rotation (`30 30 0`).

Each port row shows every emoji for source IPs that have sent a datagram to that port. The source index below the table lists IPs ordered by total received packets, with per-IP packet counts. The 100 most-seen sources get distinct animal emojis; additional sources get a numbered diamond marker. Legend entries are highlighted and tagged when that IP sent the recognized standalone probe. Counts include ordinary ZeroTier UDP traffic and standalone probes.

Incoming counts include datagrams delivered to libzt whether or not they contain valid ZeroTier packets; outgoing counts include UDP sends accepted by the local socket. A `probed` state specifically means the datagram payload matched `ZTS_PORT_PROBE_MAGIC`; it does not mean that ZeroTier authenticated the packet. The listener remains active for normal ZeroTier transport traffic.

On Unix builds, `port-probe HOST PORT|START-END` sends the recognized marker once to each requested UDP port. For example, run `port-probe 88.157.116.13 43098-43117` on `pi3`, then check `port-statistics` for `probed` rows and their observed source addresses. The sender only confirms that its local OS accepted the UDP sends; receipt is confirmed by the `port-statistics` display. The host firewall and any upstream NAT must permit the probe packets to reach the listener.

Build it with the host examples enabled, then run `port-statistics` from the directory where you want its node identity and cache stored. The node must be authorized on the test network.
