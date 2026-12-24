/// @file uqllmclient.c
/// @author Dzaky RAZZANSYAH
/// @ai Inspiration
/// @aitool Claude
/// TCP client that sends user prompts to uqllmserver and prints responses.
#define _GNU_SOURCE
#include "http.h"
#include "sockets.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <netdb.h>
#include <unistd.h>
#include <signal.h>

#define EXIT_USAGE 4
#define EXIT_INVALID_PORT 19
#define EXIT_CONNECT_FAIL 10
#define EXIT_COMM_ERROR 5
#define HTTP_OK 200

/**
 * Connects to localhost on the given port string.
 * @param portnum port number as a string
 * @return open socket fd on success, -1 on failure
 * @ai Not Used
 */
static int connect_to_server(const char* portnum)
{
    struct addrinfo hints = {0}; // zero-out all fields
    hints.ai_family = AF_INET; // IPv4
    hints.ai_socktype = SOCK_STREAM; // TCP, not UDP

    struct addrinfo* res;
    if (!is_valid_port(portnum)) {
        return -1;
    }

    // Resolves localhost and portnum into usable socket address.
    // Use first result of res (res is linked-list)
    if (getaddrinfo("localhost", portnum, &hints, &res) != 0) {
        return -1;
    }

    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        freeaddrinfo(res);
        return -1;
    }

    if (connect(fd, res->ai_addr, res->ai_addrlen) != 0) {
        close(fd);
        freeaddrinfo(res);
        return -1;
    }

    freeaddrinfo(res); // Always free
    return fd;
}

/**
 * Runs the prompt loop: reads stdin, sends HTTP POST, prints response.
 * Exits on EOF (status 0) or communication error (status EXIT_COMM_ERROR).
 * @param toServer FILE* for writing to the server
 * @param fromServer FILE* for reading from the server
 * @ai Inspiration
 * @aidetails Extracted from main function to maintain function length
 */
static void run_prompt_loop(FILE* toServer, FILE* fromServer)
{
    char* line = NULL; // getline() reuses this buffer
    size_t lineSize = 0;
    while (1) {
        printf("Enter your prompt:\n");
        fflush(stdout);
        ssize_t lineLen = getline(&line, &lineSize, stdin);
        if (lineLen < 0) {
            free(line);
            fclose(toServer);
            fclose(fromServer);
            exit(0);
        }
        if (line[lineLen - 1] == '\n') {
            lineLen--;
        }
        /* Hand-craft the HTTP POST. Body = prompt + newline; Content-Length
         * must include that byte */
        fprintf(toServer, "POST / HTTP/1.1\r\n");
        fprintf(toServer, "Host: localhost\r\n");
        fprintf(toServer, "Content-Length: %zd\r\n", lineLen + 1);
        fprintf(toServer, "\r\n");
        fwrite(line, 1, lineLen, toServer);
        fputc('\n', toServer);
        fflush(toServer);

        HttpResponse response;
        if (!read_http_response(fromServer, &response)) {
            free(line);
            fprintf(stderr, "uqllmclient: unexpected communication error\n");
            fclose(toServer);
            fclose(fromServer);
            exit(EXIT_COMM_ERROR);
        }

        /* 200 OK goes to stdout, anything else to stderr */
        FILE* output = response.status == HTTP_OK ? stdout : stderr;
        fprintf(output, "Response:\n");
        fwrite(response.body, 1, response.bodySize, output);
        fflush(output);
        free_http_response(&response);
    }
}

/**
 * Entry point for uqllmclient. Validates arguments, connects to the
 * server, sets up communication streams, and starts the prompt loop.
 * @param argc - number of command line arguments
 * @param argv - null-terminated array of command line argument strings
 * @return 0 on success, non-zero on error
 * @ai Wrote Comments
 * @aidetails Wrote Comments
 */
int main(int argc, char* argv[])
{
    // Checks number of arguments
    if (argc != 2) {
        fprintf(stderr, "Usage: uqllmclient portnum\n");
        exit(EXIT_USAGE);
    }

    // Checks empty string for port
    const char* portnum = argv[1];
    if (portnum[0] == '\0') {
        fprintf(stderr, "uqllmclient: invalid port\n");
        exit(EXIT_INVALID_PORT);
    }

    /* Ignore SIGPIPE so broken pipe returns -1 */
    struct sigaction sa = {.sa_handler = SIG_IGN};
    sigaction(SIGPIPE, &sa, NULL);

    /* connect to localhost:portnum */
    int fd = connect_to_server(portnum);
    if (fd < 0) {
        fprintf(stderr, "uqllmclient: cannot connect to the server\n");
        exit(EXIT_CONNECT_FAIL);
    }

    /* Wrap sockets into FILE*: for sending and receiving*/
    FILE* toServer;
    FILE* fromServer;
    if (!open_streams(fd, &fromServer, &toServer)) {
        fprintf(stderr, "uqllmclient: cannot connect to the server\n");
        exit(EXIT_CONNECT_FAIL);
    }

    /* Welcome message */
    printf("Welcome to uqllmclient.\n");
    fflush(stdout);

    /* Prompt loop */
    run_prompt_loop(toServer, fromServer);

    return 0;
}
