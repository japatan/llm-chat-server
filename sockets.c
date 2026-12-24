/// @file sockets.c
/// @author Dzaky RAZZANSYAH
/// @ai Wrote Code
/// @ai Wrote Comments
/// @aitool Claude
/// @aidetails Claude wrote this file
/// Socket helpers that the client and the server share.
#define _GNU_SOURCE
#include "sockets.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>

#define DECIMAL_BASE 10
#define MAX_PORT 65535

/**
 * Checks a port before it goes to getaddrinfo(), which quietly turns numbers
 * such as 99999 or -1 into another port.
 * @param port port number or service name
 * @returns false if port is empty or a number outside 0 to 65535
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
bool is_valid_port(const char* port)
{
    if (port[0] == '\0') {
        return false;
    }
    char* end;
    errno = 0;
    long number = strtol(port, &end, DECIMAL_BASE);
    if (*end != '\0') {
        return true; // not a number, so it can be a service name like "http"
    }
    return isdigit((unsigned char)port[0]) && errno == 0 && number <= MAX_PORT;
}

/**
 * Opens a read stream and a write stream for one socket. Each stream has its
 * own descriptor, so closing one does not break the other. The socket is
 * closed if this fails.
 * @param fd connected socket, owned by the streams afterwards
 * @param from set to the stream to read from, or NULL on failure
 * @param to set to the stream to write to, or NULL on failure
 * @returns true on success
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
bool open_streams(int fd, FILE** from, FILE** to)
{
    int writeFd = fcntl(fd, F_DUPFD_CLOEXEC, 0);
    if (writeFd < 0) {
        close(fd);
        *from = NULL;
        *to = NULL;
        return false;
    }
    *from = fdopen(fd, "r");
    *to = fdopen(writeFd, "w");
    if (*from && *to) {
        return true;
    }
    if (*from) {
        fclose(*from);
    } else {
        close(fd);
    }
    if (*to) {
        fclose(*to);
    } else {
        close(writeFd);
    }
    *from = NULL;
    *to = NULL;
    return false;
}
