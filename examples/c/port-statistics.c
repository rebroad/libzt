/**
 * Join the test network and show physical ZeroTier UDP packet counts by
 * local listening port.
 */

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "ZeroTierSockets.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <limits.h>
#include <string.h>
#include <time.h>

#define TEST_NETWORK_ID UINT64_C(0xe3918db4832a3056)
#define SOURCE_INITIAL_CAPACITY 64
typedef struct {
    char address[64];
    unsigned short port;
    uint64_t peer_id;
    uint64_t packets;
    unsigned int probed;
    uint64_t port_mask[4];
} displayed_source_t;

typedef struct {
    char address[64];
    uint64_t peer_id;
    uint64_t authenticated_direct;
    uint64_t authenticated_relayed_by_me;
    uint64_t authenticated_relayed_for_me;
    uint64_t raw_packets;
    zts_peer_role_t role;
} displayed_peer_t;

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

static int udp_port_available(unsigned short port)
{
    struct sockaddr_in address4;
    memset(&address4, 0, sizeof(address4));
    address4.sin_family = AF_INET;
    address4.sin_port = htons(port);
    address4.sin_addr.s_addr = htonl(INADDR_ANY);

#ifdef _WIN32
    SOCKET socket_fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (socket_fd != INVALID_SOCKET) {
        const int result = bind(socket_fd, (const struct sockaddr*)&address4, (int)sizeof(address4));
        closesocket(socket_fd);
        if (result == 0) return 1;
    }
#else
    int socket_fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (socket_fd >= 0) {
        const int result = bind(socket_fd, (const struct sockaddr*)&address4, (socklen_t)sizeof(address4));
        close(socket_fd);
        if (result == 0) return 1;
    }
#endif

    struct sockaddr_in6 address6;
    memset(&address6, 0, sizeof(address6));
    address6.sin6_family = AF_INET6;
    address6.sin6_port = htons(port);
    address6.sin6_addr = in6addr_any;
#ifdef _WIN32
    socket_fd = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
    if (socket_fd == INVALID_SOCKET) return 0;
    const int result = bind(socket_fd, (const struct sockaddr*)&address6, (int)sizeof(address6));
    closesocket(socket_fd);
#else
    socket_fd = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
    if (socket_fd < 0) return 0;
    const int result = bind(socket_fd, (const struct sockaddr*)&address6, (socklen_t)sizeof(address6));
    close(socket_fd);
#endif
    return result == 0;
}

static int explicit_udp_range_available(
    unsigned short start_port, unsigned short end_port, unsigned int required_count,
    unsigned short* unavailable_port)
{
#ifdef _WIN32
    WSADATA winsock_data;
    if (WSAStartup(MAKEWORD(2, 2), &winsock_data) != 0) return 0;
#endif
    unsigned int available_count = 0;
    unsigned short first_unavailable = 0;
    for (unsigned int port = start_port; port <= end_port; ++port) {
        if (udp_port_available((unsigned short)port)) {
            ++available_count;
        }
        else if (!first_unavailable) {
            first_unavailable = (unsigned short)port;
        }
    }
#ifdef _WIN32
    WSACleanup();
#endif
    if (available_count < required_count) {
        *unavailable_port = first_unavailable;
        return 0;
    }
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

static const zts_port_source_peer_stats_t* authenticated_peer_for_source(
    const zts_port_source_peer_stats_t* peers, unsigned int peer_count,
    const char* address, unsigned short port)
{
    for (unsigned int i = 0; i < peer_count; ++i) {
        if (peers[i].port != port || strcmp(peers[i].address, address) != 0) {
            continue;
        }
        return &peers[i];
    }
    return NULL;
}

static const zts_port_source_peer_stats_t* authenticated_peer_for_id(
    const zts_port_source_peer_stats_t* peers, unsigned int peer_count,
    const char* address, uint64_t peer_id)
{
    for (unsigned int i = 0; i < peer_count; ++i) {
        if (peers[i].zt_peer_id == peer_id && strcmp(peers[i].address, address) == 0) {
            return &peers[i];
        }
    }
    return NULL;
}

static const char* endpoint_color(zts_peer_role_t role)
{
    if (role == ZTS_PEER_ROLE_PLANET) return "\033[1;34m";
    if (role == ZTS_PEER_ROLE_MOON) return "\033[1;35m";
    return "\033[1;32m";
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

static int compare_peer_raw_packets(const void* left, const void* right)
{
    const displayed_peer_t* a = (const displayed_peer_t*)left;
    const displayed_peer_t* b = (const displayed_peer_t*)right;
    if (a->raw_packets < b->raw_packets) return 1;
    if (a->raw_packets > b->raw_packets) return -1;
    const int address_order = strcmp(a->address, b->address);
    if (address_order) return address_order;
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

    if (explicit_range) {
        unsigned short unavailable_port = 0;
        if (!explicit_udp_range_available(start_port, end_port, active_ports, &unavailable_port)) {
            fprintf(stderr,
                    "Unable to provide %u active listeners from the explicitly requested UDP port range; port %u is unavailable or already in use.\n",
                    active_ports, (unsigned int)unavailable_port);
            return 1;
        }
    }

    if ((explicit_range
            && (zts_init_set_random_port_range(start_port, end_port) != ZTS_ERR_OK
                || zts_init_set_port(start_port) != ZTS_ERR_OK))
        || zts_init_set_port_rotation(range_size, active_ports, port_hits) != ZTS_ERR_OK
        || zts_init_allow_port_mapping(0) != ZTS_ERR_OK) {
        fprintf(stderr, "Unable to configure port rotation\n");
        return 1;
    }

    printf("Starting libzt node for network %016llx...\n",
           (unsigned long long)TEST_NETWORK_ID);
    fflush(stdout);
    if (zts_node_start() != ZTS_ERR_OK) {
        fprintf(stderr, "Unable to start libzt node\n");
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
    zts_port_source_stats_t* raw_sources = NULL;
    unsigned int raw_source_capacity = 0;
    zts_port_source_peer_stats_t* authenticated_sources = NULL;
    unsigned int authenticated_source_capacity = 0;
    displayed_peer_t* peer_groups = NULL;
    unsigned int peer_group_capacity = 0;
    displayed_source_t* source_stats = NULL;
    unsigned int source_capacity = 0;
    int network_joined = 0;
    time_t last_startup_display = 0;
    while (!stopping) {
        if (!network_joined && zts_node_is_online()) {
            printf("Node %010llx online; joining %016llx\n",
                   (unsigned long long)zts_node_get_id(),
                   (unsigned long long)TEST_NETWORK_ID);
            fflush(stdout);
            if (zts_net_join(TEST_NETWORK_ID) != ZTS_ERR_OK) {
                fprintf(stderr, "Unable to join network\n");
                break;
            }
            network_joined = 1;
        }
        zts_port_stats_t stats[255] = { 0 };
        zts_port_probe_stats_t probe_stats[255] = { 0 };
        unsigned int count = 0;
        const int result = zts_node_get_port_stats(stats, &count);
        unsigned int probe_count = 0;
        const int probe_result = zts_node_get_port_probe_stats(probe_stats, &probe_count);
        unsigned int raw_source_count = 0;
        unsigned int source_count = 0;
        int source_result = zts_node_get_port_source_stats(NULL, 0, &raw_source_count);
        unsigned int authenticated_source_count = 0;
        int authenticated_source_result = zts_node_get_port_source_peer_stats(
            NULL, 0, &authenticated_source_count);
        const int service_not_ready = result == ZTS_ERR_SERVICE || probe_result == ZTS_ERR_SERVICE
            || source_result == ZTS_ERR_SERVICE || authenticated_source_result == ZTS_ERR_SERVICE;
        const int ports_not_ready = result == ZTS_ERR_OK && count != range_size;
        if (service_not_ready || ports_not_ready) {
            const time_t now = time(NULL);
            if (now != last_startup_display) {
                printf("\033[H\033[J");
                printf("libzt physical UDP packet counts | network %016llx\n",
                       (unsigned long long)TEST_NETWORK_ID);
                printf("Node: starting | online: %s | network transport: waiting\n",
                       zts_node_is_online() ? "yes" : "no");
                printf("Waiting for libzt service initialization; ports ready %u/%u...\n",
                       count, range_size);
                fflush(stdout);
                last_startup_display = now;
            }
            zts_util_delay(100);
            continue;
        }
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
        if (authenticated_source_result == ZTS_ERR_OK
            && authenticated_source_count > authenticated_source_capacity) {
            unsigned int new_capacity = authenticated_source_capacity
                ? authenticated_source_capacity : SOURCE_INITIAL_CAPACITY;
            while (new_capacity < authenticated_source_count && new_capacity <= UINT_MAX / 2) new_capacity *= 2;
            if (new_capacity < authenticated_source_count) new_capacity = authenticated_source_count;
            zts_port_source_peer_stats_t* resized = (zts_port_source_peer_stats_t*)realloc(
                authenticated_sources, (size_t)new_capacity * sizeof(*authenticated_sources));
            if (!resized) {
                fprintf(stderr, "Unable to allocate authenticated source endpoints\n");
                break;
            }
            authenticated_sources = resized;
            authenticated_source_capacity = new_capacity;
        }
        if (authenticated_source_result == ZTS_ERR_OK && authenticated_source_capacity) {
            authenticated_source_result = zts_node_get_port_source_peer_stats(
                authenticated_sources, authenticated_source_capacity, &authenticated_source_count);
            if (authenticated_source_result == ZTS_ERR_OK
                && authenticated_source_count == authenticated_source_capacity) {
                unsigned int required_count = 0;
                authenticated_source_result = zts_node_get_port_source_peer_stats(NULL, 0, &required_count);
                if (authenticated_source_result == ZTS_ERR_OK
                    && required_count > authenticated_source_capacity) {
                    continue;
                }
            }
        }
        if (authenticated_source_count > peer_group_capacity) {
            unsigned int new_capacity = peer_group_capacity ? peer_group_capacity : SOURCE_INITIAL_CAPACITY;
            while (new_capacity < authenticated_source_count && new_capacity <= UINT_MAX / 2) new_capacity *= 2;
            if (new_capacity < authenticated_source_count) new_capacity = authenticated_source_count;
            displayed_peer_t* resized = (displayed_peer_t*)realloc(
                peer_groups, (size_t)new_capacity * sizeof(*peer_groups));
            if (!resized) {
                fprintf(stderr, "Unable to allocate displayed authenticated peer statistics\n");
                break;
            }
            peer_groups = resized;
            peer_group_capacity = new_capacity;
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
                const zts_port_source_peer_stats_t* peer = authenticated_peer_for_source(
                    authenticated_sources, authenticated_source_count,
                    raw_sources[raw].address, raw_sources[raw].port);
                const uint64_t peer_id = peer ? peer->zt_peer_id : 0;
                const unsigned short displayed_port = peer_id ? 0 : raw_sources[raw].port;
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
        if (result != ZTS_ERR_OK || probe_result != ZTS_ERR_OK || source_result != ZTS_ERR_OK
            || authenticated_source_result != ZTS_ERR_OK || probe_count != count) {
            fprintf(stderr, "Unable to read listening-port statistics: %d\n", result);
            break;
        }

        unsigned int peer_group_count = 0;
        for (unsigned int i = 0; i < authenticated_source_count; ++i) {
            const zts_port_source_peer_stats_t* peer = &authenticated_sources[i];
            unsigned int group = 0;
            while (group < peer_group_count
                && (peer_groups[group].peer_id != peer->zt_peer_id
                    || strcmp(peer_groups[group].address, peer->address) != 0)) {
                ++group;
            }
            if (group == peer_group_count) {
                memset(&peer_groups[group], 0, sizeof(peer_groups[group]));
                snprintf(peer_groups[group].address, sizeof(peer_groups[group].address), "%s", peer->address);
                peer_groups[group].peer_id = peer->zt_peer_id;
                peer_groups[group].role = peer->role;
                ++peer_group_count;
            }
            peer_groups[group].authenticated_direct += peer->observed_direct_packets;
            peer_groups[group].authenticated_relayed_for_me += peer->observed_relayed_packets;
        }
        for (unsigned int pair = 0; pair < authenticated_source_count; ++pair) {
            const zts_port_source_peer_stats_t* peer = &authenticated_sources[pair];
            unsigned int group = 0;
            while (group < peer_group_count
                && (peer_groups[group].peer_id != peer->zt_peer_id
                    || strcmp(peer_groups[group].address, peer->address) != 0)) {
                ++group;
            }
            if (group == peer_group_count) continue;
            for (unsigned int raw = 0; raw < raw_source_count; ++raw) {
                if (peer->port == raw_sources[raw].port
                    && strcmp(peer->address, raw_sources[raw].address) == 0) {
                    peer_groups[group].raw_packets += raw_sources[raw].packets;
                    break;
                }
            }
        }
        /* Fold relay observations onto the already displayed origin and relay rows. */
        for (unsigned int pair = 0; pair < authenticated_source_count; ++pair) {
            const zts_port_source_peer_stats_t* relayed = &authenticated_sources[pair];
            if (!relayed->observed_relayed_packets) continue;

            uint64_t relay_peer_id = 0;
            int ambiguous_relay = 0;
            for (unsigned int candidate = 0; candidate < authenticated_source_count; ++candidate) {
                const zts_port_source_peer_stats_t* endpoint = &authenticated_sources[candidate];
                if (endpoint->port != relayed->port
                    || strcmp(endpoint->address, relayed->address) != 0
                    || endpoint->role != ZTS_PEER_ROLE_PLANET
                    || !endpoint->observed_direct_packets) continue;
                if (relay_peer_id && relay_peer_id != endpoint->zt_peer_id) {
                    ambiguous_relay = 1;
                    break;
                }
                relay_peer_id = endpoint->zt_peer_id;
            }
            if (!relay_peer_id || ambiguous_relay || relay_peer_id == relayed->zt_peer_id) continue;

            unsigned int origin_row = peer_group_count;
            unsigned int endpoint_row = peer_group_count;
            unsigned int relay_row = peer_group_count;
            for (unsigned int group = 0; group < peer_group_count; ++group) {
                if (peer_groups[group].peer_id == relayed->zt_peer_id
                    && peer_groups[group].authenticated_direct
                    && (origin_row == peer_group_count
                        || peer_groups[group].authenticated_direct > peer_groups[origin_row].authenticated_direct)) {
                    origin_row = group;
                }
                if (peer_groups[group].peer_id == relayed->zt_peer_id
                    && strcmp(peer_groups[group].address, relayed->address) == 0) {
                    endpoint_row = group;
                }
                if (peer_groups[group].peer_id == relay_peer_id
                    && strcmp(peer_groups[group].address, relayed->address) == 0
                    && peer_groups[group].authenticated_direct) {
                    relay_row = group;
                }
            }
            if (origin_row == peer_group_count || endpoint_row == peer_group_count
                || relay_row == peer_group_count) continue;

            const uint64_t count = relayed->observed_relayed_packets;
            if (peer_groups[endpoint_row].authenticated_relayed_for_me >= count) {
                peer_groups[endpoint_row].authenticated_relayed_for_me -= count;
            }
            peer_groups[origin_row].authenticated_relayed_for_me += count;
            peer_groups[relay_row].authenticated_relayed_by_me += count;
        }

        unsigned int displayed_peer_count = 0;
        for (unsigned int group = 0; group < peer_group_count; ++group) {
            displayed_peer_t* peer = &peer_groups[group];
            if (!peer->authenticated_direct && !peer->authenticated_relayed_for_me) continue;
            if (displayed_peer_count != group) peer_groups[displayed_peer_count] = *peer;
            ++displayed_peer_count;
        }
        peer_group_count = displayed_peer_count;

        for (unsigned int group = 0; group < peer_group_count; ++group) {
            const uint64_t authenticated_packets = peer_groups[group].authenticated_direct
                + peer_groups[group].authenticated_relayed_by_me
                + peer_groups[group].authenticated_relayed_for_me;
            if (peer_groups[group].raw_packets < authenticated_packets) {
                peer_groups[group].raw_packets = authenticated_packets;
            }
        }
        if (peer_group_count > 1) {
            qsort(peer_groups, peer_group_count, sizeof(*peer_groups), compare_peer_raw_packets);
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
            unsigned int source_name_width = 0;
            for (unsigned int i = 0; i < source_count; ++i) {
                char source_name[96];
                if (source_stats[i].peer_id) {
                    snprintf(source_name, sizeof(source_name), "%s:%010llx", source_stats[i].address,
                             (unsigned long long)source_stats[i].peer_id);
                }
                else {
                    snprintf(source_name, sizeof(source_name), "%s:%u", source_stats[i].address,
                             (unsigned int)source_stats[i].port);
                }
                const unsigned int name_width = (unsigned int)strlen(source_name);
                if (name_width > source_name_width) source_name_width = name_width;
            }
            printf("\nExisting API: raw packet totals by observed endpoint\n");
            printf("     %-*s %8s  %s\n", (int)source_name_width, "source IP:ztaddr or IP:port", "pkts", "source ports (packets at first auth)");
            for (unsigned int i = 0; i < source_count; ++i) {
                char fallback_marker[24];
                char source_name[96];
                if (source_stats[i].peer_id) {
                    snprintf(source_name, sizeof(source_name), "%s:%010llx", source_stats[i].address,
                             (unsigned long long)source_stats[i].peer_id);
                }
                else {
                    snprintf(source_name, sizeof(source_name), "%s:%u", source_stats[i].address,
                             (unsigned int)source_stats[i].port);
                }
                const zts_port_source_peer_stats_t* role_peer = source_stats[i].peer_id
                    ? authenticated_peer_for_id(authenticated_sources, authenticated_source_count,
                                                source_stats[i].address, source_stats[i].peer_id)
                    : NULL;
                const char* highlight = role_peer ? endpoint_color(role_peer->role)
                    : (source_stats[i].probed ? "\033[1;35m" : "");
                const char* reset = highlight[0] ? "\033[0m" : "";
                printf("  %s%s%-*s%s %8llu  ",
                       source_marker(i, fallback_marker, sizeof(fallback_marker)),
                       highlight,
                       (int)source_name_width,
                       source_name,
                       reset,
                       (unsigned long long)source_stats[i].packets);
                if (source_stats[i].peer_id) {
                    int first_port = 1;
                    for (unsigned int raw = 0; raw < raw_source_count; ++raw) {
                        if (strcmp(raw_sources[raw].address, source_stats[i].address) != 0) continue;
                        const zts_port_source_peer_stats_t* peer = authenticated_peer_for_source(
                            authenticated_sources, authenticated_source_count,
                            raw_sources[raw].address, raw_sources[raw].port);
                        if (!peer || peer->zt_peer_id != source_stats[i].peer_id) continue;
                        printf("%s%u: %llu", first_port ? "" : "  ",
                               (unsigned int)raw_sources[raw].port,
                               (unsigned long long)peer->packets_at_peer_resolution);
                        first_port = 0;
                    }
                }
                if (source_stats[i].probed) printf("  probe");
                printf("\n");
            }
        }
        if (authenticated_source_count) {
            unsigned int source_name_width = 0;
            unsigned int raw_width = 3;
            unsigned int authenticated_width = (unsigned int)strlen("authenticated");
            for (unsigned int i = 0; i < peer_group_count; ++i) {
                char source_name[96];
                char raw_count[32];
                char authenticated_count[64];
                snprintf(source_name, sizeof(source_name), "%s:%010llx", peer_groups[i].address,
                         (unsigned long long)peer_groups[i].peer_id);
                const unsigned int name_width = (unsigned int)strlen(source_name);
                if (name_width > source_name_width) source_name_width = name_width;
                snprintf(raw_count, sizeof(raw_count), "%llu", (unsigned long long)peer_groups[i].raw_packets);
                const unsigned int this_raw_width = (unsigned int)strlen(raw_count);
                if (this_raw_width > raw_width) raw_width = this_raw_width;
                snprintf(authenticated_count, sizeof(authenticated_count), "%llu, %llu, %llu",
                         (unsigned long long)peer_groups[i].authenticated_direct,
                         (unsigned long long)peer_groups[i].authenticated_relayed_by_me,
                         (unsigned long long)peer_groups[i].authenticated_relayed_for_me);
                const unsigned int this_authenticated_width = (unsigned int)strlen(authenticated_count);
                if (this_authenticated_width > authenticated_width) authenticated_width = this_authenticated_width;
            }
            printf("\nNew API: authenticated counts by peer (direct, relayed-by-me, relayed-for-me)\n");
            printf("     %-*s %*s %*s %s\n", (int)source_name_width,
                   "source IP:ztaddr", (int)raw_width, "raw", (int)authenticated_width, "authenticated",
                   "source ports (packets at first auth)");
            for (unsigned int i = 0; i < peer_group_count; ++i) {
                const displayed_peer_t* peer = &peer_groups[i];
                char source_name[96];
                char authenticated_count[64];
                snprintf(source_name, sizeof(source_name), "%s:%010llx", peer->address,
                         (unsigned long long)peer->peer_id);
                snprintf(authenticated_count, sizeof(authenticated_count), "%llu, %llu, %llu",
                         (unsigned long long)peer->authenticated_direct,
                         (unsigned long long)peer->authenticated_relayed_by_me,
                         (unsigned long long)peer->authenticated_relayed_for_me);
                const unsigned int authenticated_text_width = (unsigned int)strlen(authenticated_count);
                const unsigned int authenticated_padding = authenticated_width > authenticated_text_width
                    ? authenticated_width - authenticated_text_width : 0;
                const unsigned int authenticated_left_padding = authenticated_padding / 2;
                const unsigned int authenticated_right_padding = authenticated_padding - authenticated_left_padding;
                printf("     %s%-*s\033[0m %*llu %*s%s%*s ",
                       endpoint_color(peer->role), (int)source_name_width, source_name,
                       (int)raw_width, (unsigned long long)peer->raw_packets,
                       (int)authenticated_left_padding, "", authenticated_count,
                       (int)authenticated_right_padding, "");
                int first_port = 1;
                for (unsigned int pair = 0; pair < authenticated_source_count; ++pair) {
                    const zts_port_source_peer_stats_t* endpoint_peer = &authenticated_sources[pair];
                    if (endpoint_peer->zt_peer_id != peer->peer_id
                        || strcmp(endpoint_peer->address, peer->address) != 0) continue;
                    printf("%s%u: %llu", first_port ? "" : "  ",
                           (unsigned int)endpoint_peer->port,
                           (unsigned long long)endpoint_peer->packets_at_peer_resolution);
                    first_port = 0;
                }
                printf("\n");
            }
        }
        fflush(stdout);
        zts_util_delay(1000);
    }

    free(raw_sources);
    free(authenticated_sources);
    free(peer_groups);
    free(source_stats);

    printf("Stopping libzt node\n");
    const int stop_result = zts_node_stop();
    return stop_result != ZTS_ERR_OK ? 1 : 0;
}
