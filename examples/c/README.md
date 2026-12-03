# libzt C API usage examples

## Links

 - Getting Started: [docs.zerotier.com/sockets](https://docs.zerotier.com/sockets/tutorial.html)
 - C API [Reference docs](https://docs.zerotier.com/autogen/libzt/files/_zero_tier_sockets_8h)
 - C API [Header](../../include/ZeroTierSockets.h)

## Four-port packet counter

`port-statistics` joins the test network `e3918db4832a3056`, selects four distinct UDP listening ports, and displays cumulative physical ZeroTier datagrams sent and received on each port. Incoming counts include datagrams delivered to libzt whether or not they contain valid ZeroTier packets; outgoing counts include UDP sends accepted by the local socket.

Build it with the host examples enabled, then run `port-statistics` from the directory where you want its node identity and cache stored. The node must be authorized on the test network.
