/**
 * Join the test network and show physical ZeroTier UDP packet counts by
 * local listening port.
 */

#include "ZeroTierSockets.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>

#define TEST_NETWORK_ID UINT64_C(0xe3918db4832a3056)

static volatile sig_atomic_t stopping = 0;

static void handle_signal(int signal_number)
{
    (void)signal_number;
    stopping = 1;
}

int main(int argc, char** argv)
{
    unsigned int port_count = 4;
    if (argc > 2) {
        fprintf(stderr, "Usage: %s [PORT_COUNT (1-255)]\n", argv[0]);
        return 2;
    }
    if (argc == 2) {
        char* end = NULL;
        const unsigned long parsed = strtoul(argv[1], &end, 10);
        if (argv[1][0] == '\0' || *end != '\0' || parsed < 1 || parsed > 255) {
            fprintf(stderr, "PORT_COUNT must be an integer from 1 to 255\n");
            return 2;
        }
        port_count = (unsigned int)parsed;
    }

    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);

    if (zts_init_set_port_count(port_count) != ZTS_ERR_OK
        || zts_init_allow_port_mapping(0) != ZTS_ERR_OK) {
        fprintf(stderr, "Unable to configure %u listening ports\n", port_count);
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

    printf("Listening-port packet counters (in = received, out = sent)\n");
    while (!stopping) {
        zts_port_stats_t stats[255] = { { 0, 0, 0 } };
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
        printf("%-10s %14s %14s\n", "port", "packets in", "packets out");
        for (unsigned int i = 0; i < count; ++i) {
            printf("%-10u %14llu %14llu\n",
                   (unsigned int)stats[i].port,
                   (unsigned long long)stats[i].packets_in,
                   (unsigned long long)stats[i].packets_out);
        }
        fflush(stdout);
        zts_util_delay(1000);
    }

    printf("Stopping libzt node\n");
    return zts_node_stop() == ZTS_ERR_OK ? 0 : 1;
}
