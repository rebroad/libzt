# Browser ZeroTier node (Chrome Isolated Web App)

This example builds the ZeroTier C Node API as WebAssembly and supplies its
physical UDP transport through Chrome's Direct Sockets API. The page joins the
same hardcoded test network as `examples/c/port-statistics`, displays node and
packet status, and can send a ZeroTier-authenticated user message to a peer.
That message uses the normal root and peer path selection, so it can establish
or exercise the ZeroTier UDP path visible to `port-statistics`.

This must run as a Chrome Isolated Web App (IWA). A normal website does not
have a raw UDP socket API. The IWA manifest grants `direct-sockets` and
`cross-origin-isolated`; Direct Sockets binds one local UDP socket and sends
ZeroTier datagrams to the endpoints selected by the ZeroTier core.

## Build

The Emscripten SDK is expected at `~/src/emsdk`:

```sh
source ~/src/emsdk/emsdk_env.sh
export EM_CACHE=/var/tmp/builds/rebroad/src/libzt.build/emscripten-cache
emcmake cmake -S examples/browser/direct-sockets \
  -B /var/tmp/builds/rebroad/src/libzt.build/browser-wasm
cmake --build /var/tmp/builds/rebroad/src/libzt.build/browser-wasm --parallel
```

The generated `zt-browser-node.mjs` and `zt-browser-node.wasm` are written to
the build directory. Copy the example's HTML, JavaScript, CSS, and manifest
beside those generated files before packaging it as an IWA.

## Run

Install the packaged IWA in a Chrome build that supports Direct Sockets. Click
**Start node and join**. The first run creates a browser-local ZeroTier
identity; it remains in that IWA's local storage. If the private network
requires member authorization, authorize the displayed node ID in the network
controller. Once online, enter a peer's 10-digit ZeroTier node ID and click
**Send authenticated probe**. The peer's `port-statistics` output should show
traffic from the browser node when the ZeroTier path is reachable.

The probe is a ZeroTier user message, not a raw UDP port scan. The core chooses
the peer's advertised path and uses its root/planet discovery and hole-punching
logic. This demonstrates browser-to-peer ZeroTier transport; it does not expose
an ordinary site's JavaScript to arbitrary UDP sockets.
