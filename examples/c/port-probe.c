/* Send the marker recognized by port-statistics to one UDP port or a range. */
#include "ZeroTierSockets.h"

#include <arpa/inet.h>
#include <netdb.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int parse_port(const char* text, unsigned int* port)
{
    char* end = NULL;
    unsigned long value = strtoul(text, &end, 10);
    if (!text[0] || !end || *end || value < 1 || value > 65535) {
        return 0;
    }
    *port = (unsigned int)value;
    return 1;
}

int main(int argc, char** argv)
{
    if (argc != 3) {
        fprintf(stderr, "Usage: %s HOST PORT|START-END\n", argv[0]);
        return 2;
    }

    unsigned int first = 0;
    unsigned int last = 0;
    const char* dash = strchr(argv[2], '-');
    if (dash) {
        char start_text[6] = { 0 };
        size_t start_len = (size_t)(dash - argv[2]);
        if (strchr(dash + 1, '-') || !start_len || start_len >= sizeof(start_text)) {
            fprintf(stderr, "Invalid port range: %s\n", argv[2]);
            return 2;
        }
        memcpy(start_text, argv[2], start_len);
        if (!parse_port(start_text, &first) || !parse_port(dash + 1, &last)
            || last < first || last - first > 254) {
            fprintf(stderr, "Invalid port range (maximum 255 ports): %s\n", argv[2]);
            return 2;
        }
    }
    else if (!parse_port(argv[2], &first)) {
        fprintf(stderr, "Invalid UDP port: %s\n", argv[2]);
        return 2;
    }
    else {
        last = first;
    }

    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    struct addrinfo* addresses = NULL;
    int rc = getaddrinfo(argv[1], NULL, &hints, &addresses);
    if (rc != 0) {
        fprintf(stderr, "Cannot resolve %s: %s\n", argv[1], gai_strerror(rc));
        return 1;
    }

    unsigned int sent = 0;
    for (struct addrinfo* address = addresses; address; address = address->ai_next) {
        for (unsigned int port = first; port <= last; ++port) {
            struct sockaddr_storage destination;
            memset(&destination, 0, sizeof(destination));
            memcpy(&destination, address->ai_addr, address->ai_addrlen);
            if (destination.ss_family == AF_INET) {
                ((struct sockaddr_in*)&destination)->sin_port = htons((uint16_t)port);
            }
            else if (destination.ss_family == AF_INET6) {
                ((struct sockaddr_in6*)&destination)->sin6_port = htons((uint16_t)port);
            }
            else {
                continue;
            }
            int fd = socket(address->ai_family, SOCK_DGRAM, 0);
            if (fd < 0) {
                perror("socket");
                freeaddrinfo(addresses);
                return 1;
            }
            ssize_t n = sendto(fd, ZTS_PORT_PROBE_MAGIC, sizeof(ZTS_PORT_PROBE_MAGIC) - 1, 0,
                               (struct sockaddr*)&destination, address->ai_addrlen);
            close(fd);
            if (n != (ssize_t)(sizeof(ZTS_PORT_PROBE_MAGIC) - 1)) {
                perror("sendto");
                freeaddrinfo(addresses);
                return 1;
            }
            ++sent;
        }
    }
    freeaddrinfo(addresses);
    printf("Sent %u recognized UDP probe%s to %s:%u-%u; check port-statistics for receipt.\n",
           sent, sent == 1 ? "" : "s", argv[1], first, last);
    return sent ? 0 : 1;
}
