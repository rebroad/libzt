import createZTModule from "./zt-browser-node.mjs";

const startButton = document.querySelector("#start");
const probeButton = document.querySelector("#probe");
const message = document.querySelector("#message");
const stats = document.querySelector("#stats");

let module;
let socket;
let writer;
let sendQueue = Promise.resolve();
let started = false;

function showStatus() {
  if (!module) return;
  const value = JSON.parse(module.UTF8ToString(module._zt_status_json()));
  stats.textContent = [
    `online: ${value.online ? "yes" : "no"}`,
    `node: ${value.node_id}`,
    `network: ${value.network_id || "—"}  status=${value.network_status}`,
    `managed IPv4: ${value.managed_ipv4 || "—"}`,
    `UDP local port: ${value.local_port || "—"}`,
    `physical packets: in ${value.in} / out ${value.out}`,
    `physical bytes:   in ${value.bytes_in} / out ${value.bytes_out}`,
    `user messages received: ${value.user_messages}`,
    `last ZeroTier event: ${value.last_event}`,
  ].join("\n");
}

globalThis.ztDirectSocketsSend = (remoteAddress, remotePort, data) => {
  if (!writer) return false;
  const message = { data, remoteAddress, remotePort };
  sendQueue = sendQueue.then(() => writer.write(message)).catch(error => {
    document.querySelector("#message").textContent = `UDP send failed: ${error}`;
  });
  return true;
};

async function receiveLoop(readable) {
  const reader = readable.getReader();
  try {
    for (;;) {
      const { value, done } = await reader.read();
      if (done) return;
      const address = module.allocateUTF8(value.remoteAddress);
      const packet = module._malloc(value.data.byteLength);
      module.HEAPU8.set(value.data, packet);
      module._zt_receive(address, value.remotePort, packet, value.data.byteLength);
      module._free(packet);
      module._free(address);
    }
  } catch (error) {
    if (started) message.textContent = `UDP receive stopped: ${error}`;
  }
}

startButton.addEventListener("click", async () => {
  startButton.disabled = true;
  message.textContent = "Opening browser UDP socket…";
  try {
    if (typeof UDPSocket !== "function") {
      throw new Error("Direct Sockets is available only in a Chrome Isolated Web App");
    }
    socket = new UDPSocket({ localAddress: "0.0.0.0" });
    const opened = await socket.opened;
    writer = opened.writable.getWriter();

    module = await createZTModule();
    const startResult = module._zt_start();
    if (startResult !== 0) throw new Error(`ZT_Node_new failed: ${startResult}`);
    module._zt_set_local_port(opened.localPort);

    const networkId = module.allocateUTF8(document.querySelector("#network-id").value.trim());
    const joinResult = module._zt_join(networkId);
    module._free(networkId);
    if (joinResult !== 0 && joinResult !== 1) throw new Error(`ZT_Node_join failed: ${joinResult}`);

    started = true;
    void receiveLoop(opened.readable);
    setInterval(() => {
      module._zt_tick();
      showStatus();
    }, 100);
    probeButton.disabled = false;
    message.textContent = "Node started. Waiting for root and network traffic.";
  } catch (error) {
    message.textContent = `Could not start: ${error}`;
    startButton.disabled = false;
    if (socket) await socket.close().catch(() => {});
  }
});

probeButton.addEventListener("click", () => {
  const peerId = module.allocateUTF8(document.querySelector("#peer-id").value.trim());
  const sent = module._zt_send_probe(peerId);
  module._free(peerId);
  message.textContent = sent
    ? "Authenticated ZeroTier probe queued for the selected peer."
    : "Probe was not queued. Check the peer ID and wait for it to appear in the peer table.";
  showStatus();
});
