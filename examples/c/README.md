# libzt C API usage examples

## Links

 - Getting Started: [docs.zerotier.com/sockets](https://docs.zerotier.com/sockets/tutorial.html)
 - C API [Reference docs](https://docs.zerotier.com/autogen/libzt/files/_zero_tier_sockets_8h)
 - C API [Header](../../include/ZeroTierSockets.h)

## Rotating port packet counter

`port-statistics` joins the test network `e3918db4832a3056` and displays cumulative physical ZeroTier datagrams sent and received for a fixed pool of candidate ports. Pass `RANGE_SIZE ACTIVE_PORTS PORT_HITS`; for example, `port-statistics 30 3 100` selects a 30-port range, binds at most three ports simultaneously, and rotates an active port after 100 incoming datagrams. Set `PORT_HITS` to `0`, or set `ACTIVE_PORTS` equal to `RANGE_SIZE`, to disable hit counting and rotation; the hit column is hidden in either case. Packet totals are cumulative; the displayed activation hit count resets to zero when a port is deactivated or activated. Ports that cannot be rebound are shown as stolen in grey; active ports are green. With no arguments the defaults are `30 4 100`.

Incoming counts include datagrams delivered to libzt whether or not they contain valid ZeroTier packets; outgoing counts include UDP sends accepted by the local socket.

Build it with the host examples enabled, then run `port-statistics` from the directory where you want its node identity and cache stored. The node must be authorized on the test network.
