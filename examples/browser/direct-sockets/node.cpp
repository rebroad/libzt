// Browser adapter for the ZeroTier C Node API.
// UDP I/O and persistent state are provided by the IWA JavaScript host.

#include <ZeroTierOne.h>

#include <emscripten.h>
#include <emscripten/emscripten.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

ZT_Node* node = nullptr;
volatile int64_t next_background_task = 0;
unsigned int local_udp_port = 0;
uint64_t packets_in = 0;
uint64_t packets_out = 0;
uint64_t bytes_in = 0;
uint64_t bytes_out = 0;
unsigned int last_event = 0;
unsigned int user_messages = 0;
unsigned int network_status = 0;
uint64_t joined_network = 0;
char managed_ipv4[INET_ADDRSTRLEN] = "";

EM_JS(int, browser_store_get, (const char* key, void* output, unsigned int max_length), {
    try {
        const encoded = localStorage.getItem(UTF8ToString(key));
        if (encoded === null) return -1;
        const binary = atob(encoded);
        if (binary.length > max_length) return -1;
        for (let i = 0; i < binary.length; ++i) HEAPU8[output + i] = binary.charCodeAt(i);
        return binary.length;
    } catch (_) {
        return -1;
    }
});

EM_JS(void, browser_store_put, (const char* key, const void* input, unsigned int length), {
    try {
        const bytes = HEAPU8.subarray(input, input + length);
        let binary = "";
        for (let i = 0; i < bytes.length; i += 0x8000) {
            binary += String.fromCharCode.apply(null, bytes.subarray(i, Math.min(i + 0x8000, bytes.length)));
        }
        localStorage.setItem(UTF8ToString(key), btoa(binary));
    } catch (_) {
        // A later state read will fail clearly if the browser blocks storage.
    }
});

EM_JS(void, browser_store_remove, (const char* key), {
    try { localStorage.removeItem(UTF8ToString(key)); } catch (_) {}
});

EM_JS(int, browser_send_udp, (const char* address, unsigned int port, const void* bytes, unsigned int length), {
    if (typeof globalThis.ztDirectSocketsSend !== "function") return -1;
    return globalThis.ztDirectSocketsSend(
        UTF8ToString(address), port, HEAPU8.slice(bytes, bytes + length)) ? 0 : -1;
});

void stateKey(char key[80], enum ZT_StateObjectType type, const uint64_t id[2])
{
    std::snprintf(key, 80, "zt-node-%u-%016llx-%016llx", (unsigned int)type,
        static_cast<unsigned long long>(id[0]), static_cast<unsigned long long>(id[1]));
}

void statePut(ZT_Node*, void*, void*, enum ZT_StateObjectType type,
    const uint64_t id[2], const void* data, int length)
{
    char key[80];
    stateKey(key, type, id);
    if (length < 0) {
        browser_store_remove(key);
    } else if (data && length > 0) {
        browser_store_put(key, data, static_cast<unsigned int>(length));
    }
}

int stateGet(ZT_Node*, void*, void*, enum ZT_StateObjectType type,
    const uint64_t id[2], void* data, unsigned int max_length)
{
    char key[80];
    stateKey(key, type, id);
    return browser_store_get(key, data, max_length);
}

int wirePacketSend(ZT_Node*, void*, void*, int64_t,
    const struct sockaddr_storage* remote, const void* data,
    unsigned int length, unsigned int)
{
    if (!remote || !data || !length) return -1;

    char address[INET6_ADDRSTRLEN] = {};
    unsigned int port = 0;
    if (remote->ss_family == AF_INET) {
        const auto* v4 = reinterpret_cast<const struct sockaddr_in*>(remote);
        if (!inet_ntop(AF_INET, &v4->sin_addr, address, sizeof(address))) return -1;
        port = ntohs(v4->sin_port);
    } else if (remote->ss_family == AF_INET6) {
        const auto* v6 = reinterpret_cast<const struct sockaddr_in6*>(remote);
        if (!inet_ntop(AF_INET6, &v6->sin6_addr, address, sizeof(address))) return -1;
        port = ntohs(v6->sin6_port);
    } else {
        return -1;
    }

    if (browser_send_udp(address, port, data, length) != 0) return -1;
    ++packets_out;
    bytes_out += length;
    return 0;
}

void virtualNetworkFrame(ZT_Node*, void*, void*, uint64_t, void**,
    uint64_t, uint64_t, unsigned int, unsigned int, const void*, unsigned int)
{
    // The sample demonstrates ZeroTier peer transport and control messages.
    // Applications can replace this callback with a TAP or an IP stack.
}

int virtualNetworkConfig(ZT_Node*, void*, void*, uint64_t nwid, void**,
    enum ZT_VirtualNetworkConfigOperation operation, const ZT_VirtualNetworkConfig* config)
{
    if (operation == ZT_VIRTUAL_NETWORK_CONFIG_OPERATION_DESTROY) {
        joined_network = 0;
        managed_ipv4[0] = '\0';
        network_status = 0;
        return 0;
    }
    if (!config) return -1;

    joined_network = nwid;
    network_status = static_cast<unsigned int>(config->status);
    managed_ipv4[0] = '\0';
    for (unsigned int i = 0; i < config->assignedAddressCount; ++i) {
        const auto* address = reinterpret_cast<const struct sockaddr*>(&config->assignedAddresses[i]);
        if (address->sa_family == AF_INET) {
            const auto* v4 = reinterpret_cast<const struct sockaddr_in*>(address);
            inet_ntop(AF_INET, &v4->sin_addr, managed_ipv4, sizeof(managed_ipv4));
            break;
        }
    }
    return 0;
}

void eventCallback(ZT_Node*, void*, void*, enum ZT_Event event, const void*)
{
    last_event = static_cast<unsigned int>(event);
    if (event == ZT_EVENT_USER_MESSAGE) ++user_messages;
}

uint64_t parseNetworkId(const char* text)
{
    if (!text || std::strlen(text) != 16) return 0;
    char* end = nullptr;
    const unsigned long long value = std::strtoull(text, &end, 16);
    return (end && *end == '\0') ? static_cast<uint64_t>(value) : 0;
}

} // namespace

extern "C" {

EMSCRIPTEN_KEEPALIVE int zt_start()
{
    if (node) return ZT_RESULT_OK;

    ZT_Node_Callbacks callbacks = {};
    callbacks.version = 0;
    callbacks.statePutFunction = statePut;
    callbacks.stateGetFunction = stateGet;
    callbacks.wirePacketSendFunction = wirePacketSend;
    callbacks.virtualNetworkFrameFunction = virtualNetworkFrame;
    callbacks.virtualNetworkConfigFunction = virtualNetworkConfig;
    callbacks.eventCallback = eventCallback;

    ZT_Node_Config config = {};
    const ZT_ResultCode result = ZT_Node_new(&node, &config, nullptr, nullptr, &callbacks,
        static_cast<int64_t>(emscripten_get_now()));
    return static_cast<int>(result);
}

EMSCRIPTEN_KEEPALIVE int zt_join(const char* network_id)
{
    if (!node) return ZT_RESULT_ERROR_BAD_PARAMETER;
    const uint64_t nwid = parseNetworkId(network_id);
    if (!nwid) return ZT_RESULT_ERROR_BAD_PARAMETER;
    joined_network = nwid;
    return static_cast<int>(ZT_Node_join(node, nwid, nullptr, nullptr));
}

EMSCRIPTEN_KEEPALIVE void zt_set_local_port(unsigned int port)
{
    local_udp_port = port;
}

EMSCRIPTEN_KEEPALIVE int zt_receive(const char* remote_address, unsigned int remote_port,
    const void* data, unsigned int length)
{
    if (!node || !remote_address || !data || !length) return ZT_RESULT_ERROR_BAD_PARAMETER;

    struct sockaddr_storage remote = {};
    auto* v4 = reinterpret_cast<struct sockaddr_in*>(&remote);
    auto* v6 = reinterpret_cast<struct sockaddr_in6*>(&remote);
    if (inet_pton(AF_INET, remote_address, &v4->sin_addr) == 1) {
        v4->sin_family = AF_INET;
        v4->sin_port = htons(static_cast<uint16_t>(remote_port));
    } else if (inet_pton(AF_INET6, remote_address, &v6->sin6_addr) == 1) {
        v6->sin6_family = AF_INET6;
        v6->sin6_port = htons(static_cast<uint16_t>(remote_port));
    } else {
        return ZT_RESULT_ERROR_BAD_PARAMETER;
    }

    ++packets_in;
    bytes_in += length;
    return static_cast<int>(ZT_Node_processWirePacketWithPort(node, nullptr,
        static_cast<int64_t>(emscripten_get_now()), 0, &remote, data, length,
        &next_background_task, local_udp_port));
}

EMSCRIPTEN_KEEPALIVE void zt_tick()
{
    if (node) {
        ZT_Node_processBackgroundTasks(node, nullptr,
            static_cast<int64_t>(emscripten_get_now()), &next_background_task);
    }
}

EMSCRIPTEN_KEEPALIVE int zt_send_probe(const char* peer_id)
{
    if (!node || !peer_id || std::strlen(peer_id) != 10) return 0;
    char* end = nullptr;
    const unsigned long long peer = std::strtoull(peer_id, &end, 16);
    if (!end || *end != '\0' || peer == 0) return 0;
    static const char message[] = "libzt-browser-probe";
    return ZT_Node_sendUserMessage(node, nullptr, static_cast<uint64_t>(peer),
        UINT64_C(0x4c5a5450524f4245), message, sizeof(message) - 1);
}

EMSCRIPTEN_KEEPALIVE const char* zt_status_json()
{
    static char output[512];
    ZT_NodeStatus status = {};
    if (node) ZT_Node_status(node, &status);
    std::snprintf(output, sizeof(output),
        "{\"node_id\":\"%010llx\",\"online\":%s,\"local_port\":%u,"
        "\"network_id\":\"%016llx\",\"network_status\":%u,\"managed_ipv4\":\"%s\","
        "\"last_event\":%u,\"user_messages\":%u,\"in\":%llu,\"out\":%llu,"
        "\"bytes_in\":%llu,\"bytes_out\":%llu}",
        static_cast<unsigned long long>(node ? ZT_Node_address(node) : 0),
        status.online ? "true" : "false", local_udp_port,
        static_cast<unsigned long long>(joined_network), network_status, managed_ipv4,
        last_event, user_messages, static_cast<unsigned long long>(packets_in),
        static_cast<unsigned long long>(packets_out), static_cast<unsigned long long>(bytes_in),
        static_cast<unsigned long long>(bytes_out));
    return output;
}

EMSCRIPTEN_KEEPALIVE void zt_stop()
{
    if (node) ZT_Node_delete(node);
    node = nullptr;
}

} // extern "C"
