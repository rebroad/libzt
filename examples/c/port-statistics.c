/**
 * Join the test network and show physical ZeroTier UDP packet counts by
 * local listening port.
 */

#include "ZeroTierSockets.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>

#define TEST_NETWORK_ID UINT64_C(0xe3918db4832a3056)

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

static void handle_signal(int signal_number)
{
    (void)signal_number;
    stopping = 1;
}

int main(int argc, char** argv)
{
    unsigned int range_size = 30;
    unsigned int active_ports = 4;
    uint64_t port_hits = 100;
    if (argc != 1 && argc != 4) {
        fprintf(stderr, "Usage: %s [RANGE_SIZE (1-255) ACTIVE_PORTS (1-RANGE_SIZE) PORT_HITS]\n", argv[0]);
        return 2;
    }
    if (argc == 4) {
        uint64_t parsed_range = 0;
        uint64_t parsed_active = 0;
        if (!parse_uint64(argv[1], &parsed_range) || parsed_range < 1 || parsed_range > 255
            || !parse_uint64(argv[2], &parsed_active) || parsed_active < 1 || parsed_active > parsed_range
            || !parse_uint64(argv[3], &port_hits)) {
            fprintf(stderr, "Expected RANGE_SIZE 1-255, ACTIVE_PORTS 1-RANGE_SIZE, and PORT_HITS 0 or greater\n");
            return 2;
        }
        range_size = (unsigned int)parsed_range;
        active_ports = (unsigned int)parsed_active;
    }

    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);

    if (zts_init_set_port_rotation(range_size, active_ports, port_hits) != ZTS_ERR_OK
        || zts_init_allow_port_mapping(0) != ZTS_ERR_OK) {
        fprintf(stderr, "Unable to configure port rotation\n");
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
    printf("Port rotation: range=%u active-limit=%u port-hits=",
           range_size, active_ports);
    if (hit_counting) {
        printf("%llu\n", (unsigned long long)port_hits);
    }
    else {
        printf("disabled\n");
    }
    while (!stopping) {
        zts_port_stats_t stats[255] = { 0 };
        unsigned int count = 0;
        const int result = zts_node_get_port_stats(stats, &count);
        if (result != ZTS_ERR_OK) {
            fprintf(stderr, "Unable to read listening-port statistics: %d\n", result);
            break;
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
            printf("%-10s %-10s %10s %14s %14s\n", "port", "state", "hits", "packets in", "packets out");
        }
        else {
            printf("%-10s %-10s %14s %14s\n", "port", "state", "packets in", "packets out");
        }
        for (unsigned int i = 0; i < count; ++i) {
            const char* color = "";
            const char* reset = "";
            const char* state = "inactive";
            if (stats[i].state == ZTS_PORT_STATE_ACTIVE) {
                color = "\033[32m";
                reset = "\033[0m";
                state = "active";
            }
            else if (stats[i].state == ZTS_PORT_STATE_STOLEN) {
                color = "\033[90m";
                reset = "\033[0m";
                state = "stolen";
            }
            if (hit_counting) {
                printf("%s%-10u %-10s%s %10llu %14llu %14llu\n",
                       color,
                       (unsigned int)stats[i].port,
                       state,
                       reset,
                       (unsigned long long)stats[i].hits_since_activation,
                       (unsigned long long)stats[i].packets_in,
                       (unsigned long long)stats[i].packets_out);
            }
            else {
                printf("%s%-10u %-10s%s %14llu %14llu\n",
                       color,
                       (unsigned int)stats[i].port,
                       state,
                       reset,
                       (unsigned long long)stats[i].packets_in,
                       (unsigned long long)stats[i].packets_out);
            }
        }
        fflush(stdout);
        zts_util_delay(1000);
    }

    printf("Stopping libzt node\n");
    return zts_node_stop() == ZTS_ERR_OK ? 0 : 1;
}
