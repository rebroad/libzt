/**
 * Join the test network and show physical ZeroTier UDP packet counts by
 * local listening port.
 */

#include "ZeroTierSockets.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <limits.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#ifdef _WIN32
#include <winsock2.h>
#else
#include <arpa/inet.h>
#endif

#define TEST_NETWORK_ID UINT64_C(0xe3918db4832a3056)
#define SOURCE_INITIAL_CAPACITY 64
#define PEER_ENDPOINT_CAPACITY 32768
#define PEER_ID_CAPACITY 8192
#define FALLBACK_PORT_AWARE_IP "82.1.79.142"

typedef struct {
    char address[64];
    unsigned short port;
    uint64_t peer_id;
    uint64_t packets;
    unsigned int probed;
    uint64_t port_mask[4];
} displayed_source_t;

static const char* source_emoji[] = {
    "🐶", "🐱", "🐳", "🐧", "🐭", "🐹", "🐰", "🦊", "🐻", "🐼",
    "🦥", "🐨", "🐯", "🦁", "🐮", "🐷", "🐸", "🐵", "🙈", "🦝",
    "🙊", "🐔", "🐦", "🐤", "🦆", "🦅", "🦉", "🦇", "🐺", "🐗",
    "🐴", "🦄", "🐝", "🪱", "🐛", "🦋", "🐌", "🐞", "🐜", "🪰",
    "🦟", "🦗", "🕷", "🦂", "🐢", "🐍", "🦎", "🦖", "🦕", "🐙",
    "🦑", "🐬", "🐟", "🐠", "🐡", "🦈", "🦭", "🐊", "🦓", "🦍",
    "🦧", "🐘", "🦛", "🦏", "🐪", "🐫", "🦒", "🦘", "🦬", "🐃",
    "🐂", "🐄", "🐎", "🐖", "🐏", "🐑", "🦙", "🐐", "🦌", "🐕",
    "🐩", "🦮", "🐈", "🐓", "🦃", "🦚", "🦜", "🦢", "🦩", "🕊"
};

static volatile sig_atomic_t stopping = 0;
static int parse_uint64(const char* text, uint64_t* value);

typedef struct {
    char address[64];
    unsigned short port;
    uint64_t peer_id;
} peer_endpoint_t;

static peer_endpoint_t peer_endpoints[PEER_ENDPOINT_CAPACITY];
static unsigned int peer_endpoint_count = 0;
static pthread_mutex_t peer_endpoints_mutex = PTHREAD_MUTEX_INITIALIZER;
static uint64_t peer_ids[PEER_ID_CAPACITY];
static unsigned int peer_id_count = 0;
static pthread_mutex_t peer_ids_mutex = PTHREAD_MUTEX_INITIALIZER;

static void on_zts_event(void* message)
{
    const zts_event_msg_t* event = (const zts_event_msg_t*)message;
    if (!event || !event->peer
        || (event->event_code != ZTS_EVENT_PEER_DIRECT
            && event->event_code != ZTS_EVENT_PEER_RELAY
            && event->event_code != ZTS_EVENT_PEER_UNREACHABLE
            && event->event_code != ZTS_EVENT_PEER_PATH_DISCOVERED
            && event->event_code != ZTS_EVENT_PEER_PATH_DEAD)) return;

    pthread_mutex_lock(&peer_ids_mutex);
    unsigned int i = 0;
    while (i < peer_id_count && peer_ids[i] != event->peer->peer_id) ++i;
    if (i == peer_id_count && peer_id_count < PEER_ID_CAPACITY) {
        peer_ids[peer_id_count++] = event->peer->peer_id;
    }
    pthread_mutex_unlock(&peer_ids_mutex);
}

static uint64_t matching_peer_id(const char* address, unsigned short port)
{
    uint64_t peer_id = 0;
    pthread_mutex_lock(&peer_endpoints_mutex);
    for (unsigned int i = 0; i < peer_endpoint_count; ++i) {
        if (peer_endpoints[i].port == port
            && strcmp(peer_endpoints[i].address, address) == 0) {
            peer_id = peer_endpoints[i].peer_id;
            break;
        }
    }
    pthread_mutex_unlock(&peer_endpoints_mutex);
    return peer_id;
}

static int parse_path_endpoint(const char* path, char* address,
                               size_t address_size, unsigned short* port)
{
    const char* slash = path ? strrchr(path, '/') : NULL;
    if (!slash || slash == path || (size_t)(slash - path) >= address_size) return 0;
    uint64_t parsed_port = 0;
    if (!parse_uint64(slash + 1, &parsed_port) || parsed_port > 65535) return 0;
    const size_t address_length = (size_t)(slash - path);
    memcpy(address, path, address_length);
    address[address_length] = '\0';
    *port = (unsigned short)parsed_port;
    return 1;
}

static void refresh_peer_endpoints(void)
{
    static uint64_t peer_ids_snapshot[PEER_ID_CAPACITY];
    static peer_endpoint_t refreshed[PEER_ENDPOINT_CAPACITY];
    unsigned int peer_count = 0;
    unsigned int refreshed_count = 0;

    pthread_mutex_lock(&peer_ids_mutex);
    peer_count = peer_id_count;
    memcpy(peer_ids_snapshot, peer_ids, (size_t)peer_count * sizeof(peer_ids[0]));
    pthread_mutex_unlock(&peer_ids_mutex);

    if (zts_core_lock_obtain() == ZTS_ERR_OK) {
        for (unsigned int peer = 0; peer < peer_count && refreshed_count < PEER_ENDPOINT_CAPACITY; ++peer) {
            const int path_count = zts_core_query_path_count(peer_ids_snapshot[peer]);
            for (int path_index = 0; path_index < path_count && refreshed_count < PEER_ENDPOINT_CAPACITY; ++path_index) {
                char path[128];
                peer_endpoint_t* endpoint = &refreshed[refreshed_count];
                if (zts_core_query_path(peer_ids_snapshot[peer], (unsigned int)path_index,
                                        path, sizeof(path)) == ZTS_ERR_OK
                    && parse_path_endpoint(path, endpoint->address,
                                           sizeof(endpoint->address), &endpoint->port)) {
                    endpoint->peer_id = peer_ids_snapshot[peer];
                    ++refreshed_count;
                }
            }
        }
        zts_core_lock_release();
    }

    pthread_mutex_lock(&peer_endpoints_mutex);
    memcpy(peer_endpoints, refreshed, (size_t)refreshed_count * sizeof(peer_endpoints[0]));
    peer_endpoint_count = refreshed_count;
    pthread_mutex_unlock(&peer_endpoints_mutex);
}

static int parse_uint64(const char* text, uint64_t* value)
{
    uint64_t parsed = 0;
    if (!text || !text[0]) {
        return 0;
    }
    for (const char* p = text; *p; ++p) {
        if (*p < '0' || *p > '9') {
            return 0;
        }
        const unsigned int digit = (unsigned int)(*p - '0');
        if (parsed > (UINT64_MAX - digit) / 10) {
            return 0;
        }
        parsed = parsed * 10 + digit;
    }
    *value = parsed;
    return 1;
}

static int parse_pool(const char* text, unsigned int* range_size,
                      unsigned short* start_port, unsigned short* end_port,
                      int* explicit_range)
{
    const char* dash = text ? strchr(text, '-') : NULL;
    uint64_t first = 0;
    uint64_t last = 0;
    if (!dash) {
        if (!parse_uint64(text, &first) || first < 1 || first > 255) {
            return 0;
        }
        *range_size = (unsigned int)first;
        *explicit_range = 0;
        return 1;
    }
    if (strchr(dash + 1, '-') || dash == text || !dash[1]) {
        return 0;
    }
    char start_text[6] = { 0 };
    const size_t start_len = (size_t)(dash - text);
    if (start_len >= sizeof(start_text)) {
        return 0;
    }
    memcpy(start_text, text, start_len);
    if (!parse_uint64(start_text, &first) || !parse_uint64(dash + 1, &last)
        || first < 1 || last < first || last > 65535 || last - first + 1 > 255) {
        return 0;
    }
    *start_port = (unsigned short)first;
    *end_port = (unsigned short)last;
    *range_size = (unsigned int)(last - first + 1);
    *explicit_range = 1;
    return 1;
}

static void handle_signal(int signal_number)
{
    (void)signal_number;
    stopping = 1;
}

static void format_last_seen(uint64_t timestamp_ms, char* output, size_t output_size)
{
    if (!timestamp_ms) {
        snprintf(output, output_size, "-");
        return;
    }
    const uint64_t now_ms = (uint64_t)time(NULL) * 1000;
    const uint64_t age_seconds = now_ms > timestamp_ms ? (now_ms - timestamp_ms) / 1000 : 0;
    if (age_seconds < 60) {
        snprintf(output, output_size, "%llus ago", (unsigned long long)age_seconds);
    }
    else if (age_seconds < 3600) {
        snprintf(output, output_size, "%llum ago", (unsigned long long)(age_seconds / 60));
    }
    else {
        snprintf(output, output_size, "%lluh ago", (unsigned long long)(age_seconds / 3600));
    }
}

static const char* source_marker(unsigned int index, char* fallback, size_t fallback_size)
{
    const unsigned int emoji_count = sizeof(source_emoji) / sizeof(source_emoji[0]);
    if (index < emoji_count) return source_emoji[index];
    snprintf(fallback, fallback_size, "🔸%u", index + 1);
    return fallback;
}

static int path_ip(const char* path, char* ip, size_t ip_size)
{
    const char* slash = path ? strrchr(path, '/') : NULL;
    if (!slash || slash == path || (size_t)(slash - path) >= ip_size) return 0;
    const size_t length = (size_t)(slash - path);
    memcpy(ip, path, length);
    ip[length] = '\0';
    return 1;
}

static int find_shared_leaf_ip(char* ip, size_t ip_size)
{
    static const uint64_t leaf_ids[] = {
        UINT64_C(0x1f5eb76bcf), UINT64_C(0xb992819903)
    };
    if (zts_core_lock_obtain() != ZTS_ERR_OK) return 0;

    int found = 0;
    const int first_count = zts_core_query_path_count(leaf_ids[0]);
    const int second_count = zts_core_query_path_count(leaf_ids[1]);
    for (int first = 0; !found && first < first_count; ++first) {
        char first_path[128];
        char first_ip[64];
        if (zts_core_query_path(leaf_ids[0], (unsigned int)first, first_path, sizeof(first_path)) != ZTS_ERR_OK
            || !path_ip(first_path, first_ip, sizeof(first_ip))) continue;
        for (int second = 0; second < second_count; ++second) {
            char second_path[128];
            char second_ip[64];
            if (zts_core_query_path(leaf_ids[1], (unsigned int)second, second_path, sizeof(second_path)) == ZTS_ERR_OK
                && path_ip(second_path, second_ip, sizeof(second_ip))
                && strcmp(first_ip, second_ip) == 0) {
                snprintf(ip, ip_size, "%s", first_ip);
                found = 1;
                break;
            }
        }
    }
    zts_core_lock_release();
    return found;
}

static int compare_source_packets(const void* left, const void* right)
{
    const displayed_source_t* a = (const displayed_source_t*)left;
    const displayed_source_t* b = (const displayed_source_t*)right;
    if (a->packets < b->packets) return 1;
    if (a->packets > b->packets) return -1;
    const int address_order = strcmp(a->address, b->address);
    if (address_order) return address_order;
    if (a->port < b->port) return -1;
    if (a->port > b->port) return 1;
    if (a->peer_id < b->peer_id) return -1;
    if (a->peer_id > b->peer_id) return 1;
    return 0;
}

int main(int argc, char** argv)
{
    unsigned int range_size = 30;
    unsigned int active_ports = 30;
    uint64_t port_hits = 0;
    unsigned short start_port = 0;
    unsigned short end_port = 0;
    int explicit_range = 0;
    if (argc > 4) {
        fprintf(stderr, "Usage: %s [RANGE_SIZE (1-255)|PORT_RANGE (e.g. 43098-43117) [ACTIVE_PORTS [PORT_HITS]]]\n", argv[0]);
        return 2;
    }
    if (argc >= 2) {
        if (!parse_pool(argv[1], &range_size, &start_port, &end_port, &explicit_range)) {
            fprintf(stderr, "Expected RANGE_SIZE 1-255 or a PORT_RANGE containing at most 255 ports\n");
            return 2;
        }
        active_ports = range_size;
    }
    if (argc >= 3) {
        uint64_t parsed_active = 0;
        if (!parse_uint64(argv[2], &parsed_active) || parsed_active < 1 || parsed_active > range_size) {
            fprintf(stderr, "Expected ACTIVE_PORTS between 1 and the pool size (%u)\n", range_size);
            return 2;
        }
        active_ports = (unsigned int)parsed_active;
    }
    if (argc == 4 && !parse_uint64(argv[3], &port_hits)) {
        fprintf(stderr, "Expected PORT_HITS 0 or greater\n");
        return 2;
    }

    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);

    if ((explicit_range
            && (zts_init_set_random_port_range(start_port, end_port) != ZTS_ERR_OK
                || zts_init_set_port(start_port) != ZTS_ERR_OK))
        || zts_init_set_port_rotation(range_size, active_ports, port_hits) != ZTS_ERR_OK
        || zts_init_allow_port_mapping(0) != ZTS_ERR_OK) {
        fprintf(stderr, "Unable to configure port rotation\n");
        return 1;
    }

    if (zts_init_set_event_handler(&on_zts_event) != ZTS_ERR_OK) {
        fprintf(stderr, "Unable to register ZeroTier peer-path event handler\n");
        return 1;
    }

    printf("Starting libzt node for network %016llx...\n",
           (unsigned long long)TEST_NETWORK_ID);
    if (zts_node_start() != ZTS_ERR_OK) {
        fprintf(stderr, "Unable to start libzt node\n");
        return 1;
    }

    while (!stopping && !zts_node_is_online()) {
        zts_util_delay(100);
    }
    if (stopping) {
        zts_node_stop();
        return 0;
    }

    printf("Node %010llx online; joining %016llx\n",
           (unsigned long long)zts_node_get_id(),
           (unsigned long long)TEST_NETWORK_ID);
    if (zts_net_join(TEST_NETWORK_ID) != ZTS_ERR_OK) {
        fprintf(stderr, "Unable to join network\n");
        zts_node_stop();
        return 1;
    }

    const int hit_counting = port_hits > 0 && active_ports < range_size;
    if (explicit_range) {
        printf("Port rotation: range=%u-%u active-limit=%u port-hits=",
               (unsigned int)start_port, (unsigned int)end_port, active_ports);
    }
    else {
        printf("Port rotation: pool-size=%u active-limit=%u port-hits=",
               range_size, active_ports);
    }
    if (hit_counting) {
        printf("%llu\n", (unsigned long long)port_hits);
    }
    else {
        printf("disabled\n");
    }
    char port_aware_ip[64] = FALLBACK_PORT_AWARE_IP;
    int port_aware_ip_autodetected = 0;
    zts_port_source_stats_t* raw_sources = NULL;
    unsigned int raw_source_capacity = 0;
    displayed_source_t* source_stats = NULL;
    unsigned int source_capacity = 0;
    while (!stopping) {
        char detected_ip[64];
        if (find_shared_leaf_ip(detected_ip, sizeof(detected_ip))) {
            snprintf(port_aware_ip, sizeof(port_aware_ip), "%s", detected_ip);
            port_aware_ip_autodetected = 1;
        }
        else {
            snprintf(port_aware_ip, sizeof(port_aware_ip), "%s", FALLBACK_PORT_AWARE_IP);
            port_aware_ip_autodetected = 0;
        }
        refresh_peer_endpoints();
        zts_port_stats_t stats[255] = { 0 };
        zts_port_probe_stats_t probe_stats[255] = { 0 };
        unsigned int count = 0;
        const int result = zts_node_get_port_stats(stats, &count);
        unsigned int probe_count = 0;
        const int probe_result = zts_node_get_port_probe_stats(probe_stats, &probe_count);
        unsigned int raw_source_count = 0;
        unsigned int source_count = 0;
        int source_result = zts_node_get_port_source_stats(NULL, 0, &raw_source_count);
        if (source_result == ZTS_ERR_OK && raw_source_count > raw_source_capacity) {
            unsigned int new_capacity = raw_source_capacity ? raw_source_capacity : SOURCE_INITIAL_CAPACITY;
            while (new_capacity < raw_source_count && new_capacity <= UINT_MAX / 2) new_capacity *= 2;
            if (new_capacity < raw_source_count) new_capacity = raw_source_count;
            zts_port_source_stats_t* resized = (zts_port_source_stats_t*)realloc(raw_sources, (size_t)new_capacity * sizeof(*raw_sources));
            if (!resized) {
                fprintf(stderr, "Unable to allocate source endpoint statistics\n");
                break;
            }
            raw_sources = resized;
            raw_source_capacity = new_capacity;
        }
        if (source_result == ZTS_ERR_OK && raw_source_capacity) {
            source_result = zts_node_get_port_source_stats(raw_sources, raw_source_capacity, &raw_source_count);
            if (source_result == ZTS_ERR_OK && raw_source_count == raw_source_capacity) {
                unsigned int required_count = 0;
                source_result = zts_node_get_port_source_stats(NULL, 0, &required_count);
                if (source_result == ZTS_ERR_OK && required_count > raw_source_capacity) {
                    continue;
                }
            }
        }
        if (source_result == ZTS_ERR_OK && raw_source_count > source_capacity) {
            unsigned int new_capacity = source_capacity ? source_capacity : SOURCE_INITIAL_CAPACITY;
            while (new_capacity < raw_source_count && new_capacity <= UINT_MAX / 2) new_capacity *= 2;
            if (new_capacity < raw_source_count) new_capacity = raw_source_count;
            displayed_source_t* resized = (displayed_source_t*)realloc(source_stats, (size_t)new_capacity * sizeof(*source_stats));
            if (!resized) {
                fprintf(stderr, "Unable to allocate displayed source statistics\n");
                break;
            }
            source_stats = resized;
            source_capacity = new_capacity;
        }
        if (source_result == ZTS_ERR_OK) {
            for (unsigned int raw = 0; raw < raw_source_count; ++raw) {
                const uint64_t peer_id = matching_peer_id(raw_sources[raw].address, raw_sources[raw].port);
                const unsigned short displayed_port = peer_id ? 0
                    : (strcmp(raw_sources[raw].address, port_aware_ip) == 0 ? raw_sources[raw].port : 0);
                unsigned int displayed = 0;
                while (displayed < source_count
                    && (strcmp(source_stats[displayed].address, raw_sources[raw].address) != 0
                        || source_stats[displayed].port != displayed_port
                        || source_stats[displayed].peer_id != peer_id)) {
                    ++displayed;
                }
                if (displayed == source_count) {
                    memset(&source_stats[displayed], 0, sizeof(source_stats[displayed]));
                    snprintf(source_stats[displayed].address, sizeof(source_stats[displayed].address), "%s", raw_sources[raw].address);
                    source_stats[displayed].port = displayed_port;
                    source_stats[displayed].peer_id = peer_id;
                    ++source_count;
                }
                source_stats[displayed].packets += raw_sources[raw].packets;
                source_stats[displayed].probed |= raw_sources[raw].probed;
                for (unsigned int mask = 0; mask < 4; ++mask) {
                    source_stats[displayed].port_mask[mask] |= raw_sources[raw].port_mask[mask];
                }
            }
            qsort(source_stats, source_count, sizeof(*source_stats), compare_source_packets);
        }
        if (result != ZTS_ERR_OK || probe_result != ZTS_ERR_OK || source_result != ZTS_ERR_OK || probe_count != count) {
            fprintf(stderr, "Unable to read listening-port statistics: %d\n", result);
            break;
        }

        unsigned int order[255];
        for (unsigned int i = 0; i < count; ++i) {
            unsigned int position = i;
            while (position > 0) {
                const uint64_t current = probe_stats[order[position - 1]].last_seen_ms;
                const uint64_t candidate = probe_stats[i].last_seen_ms;
                if (current >= candidate) {
                    break;
                }
                order[position] = order[position - 1];
                --position;
            }
            order[position] = i;
        }

        printf("\033[H\033[J");
        printf("libzt physical UDP packet counts | network %016llx\n",
               (unsigned long long)TEST_NETWORK_ID);
        printf("Node: %010llx | online: %s | network transport: %s\n",
               (unsigned long long)zts_node_get_id(),
               zts_node_is_online() ? "yes" : "no",
               zts_net_transport_is_ready(TEST_NETWORK_ID) ? "ready" : "waiting");
        printf("Port-aware source: %s (%s)\n",
               port_aware_ip,
               port_aware_ip_autodetected ? "shared LEAF paths" : "fallback");
        unsigned int active_count = 0;
        for (unsigned int i = 0; i < count; ++i) {
            active_count += stats[i].state == ZTS_PORT_STATE_ACTIVE;
        }
        printf("Ports active: %u/%u", active_count, active_ports);
        if (hit_counting) {
            printf(" | rotate after %llu incoming packets per activation",
                   (unsigned long long)port_hits);
        }
        else {
            printf(" | rotation disabled");
        }
        printf("\n");
        if (hit_counting) {
            printf("%-6s %7s %7s %7s %-9s %s\n", "port", "hits", "in", "out", "last seen", "sources");
        }
        else {
            printf("%-6s %7s %7s %-9s %s\n", "port", "in", "out", "last seen", "sources");
        }
        for (unsigned int i = 0; i < count; ++i) {
            const unsigned int row = order[i];
            const char* color = "";
            const char* reset = "";
            if (stats[row].state == ZTS_PORT_STATE_ACTIVE) {
                color = "\033[32m";
                reset = "\033[0m";
            }
            else if (stats[row].state == ZTS_PORT_STATE_STOLEN) {
                color = "\033[90m";
                reset = "\033[0m";
            }
            char last_seen[16];
            format_last_seen(probe_stats[row].last_seen_ms, last_seen, sizeof(last_seen));
            if (hit_counting) {
                printf("%s%-6u%s %7llu %7llu %7llu %-9s ",
                       color,
                       (unsigned int)stats[row].port,
                       reset,
                       (unsigned long long)stats[row].hits_since_activation,
                       (unsigned long long)stats[row].packets_in,
                       (unsigned long long)stats[row].packets_out,
                       last_seen);
            }
            else {
                printf("%s%-6u%s %7llu %7llu %-9s ",
                       color,
                       (unsigned int)stats[row].port,
                       reset,
                       (unsigned long long)stats[row].packets_in,
                       (unsigned long long)stats[row].packets_out,
                       last_seen);
            }
            int has_source = 0;
            for (unsigned int source = 0; source < source_count; ++source) {
                if (source_stats[source].port_mask[row / 64] & (UINT64_C(1) << (row % 64))) {
                    char fallback_marker[24];
                    printf("%s", source_marker(source, fallback_marker, sizeof(fallback_marker)));
                    has_source = 1;
                }
            }
            if (!has_source) printf("-");
            printf("\n");
        }
        if (source_count) {
            printf("\nSources by packet count:\n");
            for (unsigned int i = 0; i < source_count; ++i) {
                char fallback_marker[24];
                char source_name[96];
                if (source_stats[i].peer_id) {
                    snprintf(source_name, sizeof(source_name), "%s/%010llx", source_stats[i].address,
                             (unsigned long long)source_stats[i].peer_id);
                }
                else if (source_stats[i].port) {
                    snprintf(source_name, sizeof(source_name), "%s/%u", source_stats[i].address, source_stats[i].port);
                }
                else {
                    snprintf(source_name, sizeof(source_name), "%s", source_stats[i].address);
                }
                const char* highlight = source_stats[i].probed ? "\033[1;35m" : "";
                const char* reset = source_stats[i].probed ? "\033[0m" : "";
                printf("%s  %s  %-39s %llu packets%s%s\n",
                       highlight,
                       source_marker(i, fallback_marker, sizeof(fallback_marker)),
                       source_name,
                       (unsigned long long)source_stats[i].packets,
                       source_stats[i].probed ? "  probe" : "",
                       reset);
            }
        }
        fflush(stdout);
        zts_util_delay(1000);
    }

    free(raw_sources);
    free(source_stats);

    printf("Stopping libzt node\n");
    return zts_node_stop() == ZTS_ERR_OK ? 0 : 1;
}
