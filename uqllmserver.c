/// @file uqllmserver.c
/// @author Dzaky RAZZANSYAH
/// @ai Inspiration
/// @aitool Claude
/// TCP server that proxies client prompts to a local LLM process.
#define _GNU_SOURCE
#include "http.h"
#include "json.h"
#include "memory.h"
#include "sockets.h"
#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <netdb.h>
#include <unistd.h>
#include <signal.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdint.h>

#define DECIMAL_BASE 10
#define LISTEN_BACKLOG 128
#define MIN_ARGC 3
#define MAX_ARGC 4
#define MAX_CONNECTIONS 10000
#define MAX_CHAT_LEN 10
#define LLM_CONNECT_RETRIES 25
#define LLM_REQUEST_ATTEMPTS 3
#define LLM_EXIT_CHECKS 100
#define SHORT_PAUSE_US 10000
#define MODEL_VARIABLE "UQLLM_MODEL"
#define DEFAULT_MODEL "smollm2"
#ifndef HOME_PAGE
#define HOME_PAGE "home.html"
#endif
#define PORT_STR_SIZE 16
#define MAX_PORT 65535
#define JSON_ESCAPE_MAX 6
#define EXIT_USAGE 20
#define EXIT_LISTEN_FAIL 4
#define EXIT_LLM_START_FAIL 14
#define EXIT_STATS_LISTEN_FAIL 16
#define EXIT_LLM_CONNECT_FAIL 17
#define HTTP_OK 200
#define HTTP_NOT_FOUND 404
#define HTTP_METHOD_NOT_ALLOWED 405
#define HTTP_CONTENT_TOO_LARGE 413
#define HTTP_SERVICE_UNAVAILABLE 503
#define MAX_PROMPT_BYTES 2048
#define ERROR_MSG_SIZE 64
#define HIST_TMPL                                                              \
    "%s<|im_start|>user\\n%s<|im_end|>\\n<|im_start|>assistant\\n%s<|im_end|>" \
    "\\n"
#define FINAL_TMPL                                                             \
    "%s<|im_start|>user\\n%s<|im_end|>\\n<|im_start|>assistant\\n\","          \
    "\"n_predict\": 256,\"cache_prompt\": false}"

/**
 * Shared server state passed to all threads via pthread_create arg.
 * @ai Wrote Comments
 * @aidetails Wrote Comments
 */
typedef struct {
    /* smollm2 connection - mutex protected */
    pthread_mutex_t llmMutex; /**< protects llmRead and llmWrite */
    FILE* llmRead; /**< read FILE* for smollm2, NULL if not connected */
    FILE* llmWrite; /**< write FILE* for smollm2, NULL if not connected */
    pid_t llmPid; /**< smollm2 child process pid */
    int llmPort; /**< port smollm2 is listening on */

    /* stats - mutex protected */
    pthread_mutex_t statsMutex; /**< protects all stats counters */
    uint32_t connectedClients; /**< currently connected clients */
    uint32_t totalConnected; /**< total clients ever connected */
    uint32_t totalSessionsDone; /**< total completed sessions */
    uint32_t numPrompts; /**< total prompts received */
    uint32_t tokensEvaluated; /**< total LLM tokens evaluated */

    /* config - read only after startup */
    int chatLength; /**< max chat history entries per client */
    int maxConnections; /**< connection limit, 0 = unlimited */

    /* connection limiting */
    sem_t connSem; /**< connection limiting semaphore */

    /* listening fd */
    int statsListenFd; /**< stats port fd, -1 if unused */
} ServerState;

/**
 * Per-client thread state allocated for each accepted connection.
 * @ai Debugging
 * @aidetails Added an extra pointer to prompts
 */
typedef struct {
    int clientFd; /**< accepted client socket fd */
    ServerState* state; /**< pointer to shared server state */
    char** prompts; /**< chat history - user prompts */
    char** responses; /**< chat history - assistant responses */
    int historyCount; /**< number of history entries stored */
} ClientState;

/**
 * One connection to the statistics port.
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this struct
 */
typedef struct {
    int fd; /**< accepted socket fd */
    ServerState* state; /**< pointer to shared server state */
} StatsClient;

/**
 * Result of one request to smollm2.
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this enum
 */
typedef enum {
    LLM_OK, /**< smollm2 answered the prompt */
    LLM_REJECTED, /**< smollm2 replied, but did not accept the prompt */
    LLM_BROKEN /**< the connection closed or the reply was not valid HTTP */
} LlmResult;

/**
 * Parses a long integer from str, checking bounds and no trailing chars.
 * Called by: validate_args,
 * @param str the string to parse
 * @param min inclusive lower bound
 * @param max inclusive upper bound
 * @returns parsed value, or -1 on any error
 * @ai Not Used
 */
static long parse_int(const char* str, long min, long max)
{
    // strtol would also skip spaces in front of the number
    if (!str || !(isdigit((unsigned char)str[0]) || str[0] == '+')) {
        return -1;
    }
    char* end; // points to the first character it can't convert.
    errno = 0; // resets any leftover error from a previous function
    long val = strtol(str, &end, DECIMAL_BASE);
    if (end == str || *end != '\0' || errno != 0 || val < min || val > max) {

        return -1;
    }
    return val;
}

/**
 * Validates command line arguments, exiting on any error.
 * Calls: parse_int,
 * @param argc argument count
 * @param argv argument vector
 * @return portnum string to listen on
 * @ai Not Used
 */
static const char* validate_args(int argc, char* argv[])
{
    if (argc < MIN_ARGC || argc > MAX_ARGC) {
        fprintf(stderr,
                "Usage: uqllmserver maxconnections chatlength [portnum]\n");
        exit(EXIT_USAGE);
    }
    if (parse_int(argv[1], 0, MAX_CONNECTIONS) < 0
            || parse_int(argv[2], 1, MAX_CHAT_LEN) < 0) {
        fprintf(stderr,
                "Usage: uqllmserver maxconnections chatlength [portnum]\n");
        exit(EXIT_USAGE);
    }
    if (argc == MAX_ARGC && argv[MAX_ARGC - 1][0] == '\0') {
        fprintf(stderr,
                "Usage: uqllmserver maxconnections chatlength [portnum]\n");
        exit(EXIT_USAGE);
    }
    return (argc == MAX_ARGC) ? argv[MAX_ARGC - 1] : "0";
}

/**
 * Creates a listening TCP socket on the given port string.
 * Only programs on this computer can connect.
 * Pass "0" for an temporary port.
 * Called by: main, setup_stats_port
 * @param portnum port number as a string
 * @returns listening socket fd on success, -1 on failure
 * @ai Debugging
 * @aidetails Prevent 'address in use' when restarting server
 */
static int setup_listener(const char* portnum)
{
    struct addrinfo hints = {0};
    hints.ai_family = AF_INET; // IPv4 only
    hints.ai_socktype = SOCK_STREAM; // TCP

    struct addrinfo* res;
    if (!is_valid_port(portnum)
            || getaddrinfo("localhost", portnum, &hints, &res) != 0) {
        // getaddrinfo translates human readable address into usable machine
        // address
        return -1;
    }

    // SOCK_CLOEXEC: smollm2 must not inherit the socket
    int fd = socket(res->ai_family, res->ai_socktype | SOCK_CLOEXEC,
            res->ai_protocol); // asks OS to set up TCP socket for the address
    if (fd < 0) {
        freeaddrinfo(res);
        return -1;
    }

    // Allow reuse so restarting server doesn't hit 'address in use'
    // Without this, the OS holds the port in TIME_WAIT for ~60s after shutdown
    int on = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));

    // Attach the socket to the local address/port resolved above
    if (bind(fd, res->ai_addr, res->ai_addrlen) != 0) {
        close(fd);
        freeaddrinfo(res);
        return -1;
    }
    // Mark the socket as passive, it will accept incoming connections, not
    // initiate them. LISTEN_BACKLOG caps how many can queue up before accept()
    // is called.
    if (listen(fd, LISTEN_BACKLOG) != 0) {
        close(fd);
        freeaddrinfo(res);
        return -1;
    }

    freeaddrinfo(res);
    return fd;
}

/**
 * Returns the port number a bound socket is actually listening on.
 * Needed when portnum was "0" (temporary).
 * @param fd a bound/listening socket fd
 * @returns the port number in host byte order
 * @ai Debugging
 * @aidetails Helped casting
 */
static int get_port(int fd)
{
    struct sockaddr_in addr;
    socklen_t len = sizeof(addr);
    getsockname(fd, (struct sockaddr*)&addr, &len);
    return ntohs(addr.sin_port); // network to host short (Big-Endian to
                                 // Little-Endian)
}

/**
 * Connect to localhost on given port. Used for smollm2 connection
 * Called by: connect_to_llm,
 * @param portnum port number as a string
 * @return open socket fd on success, -1 on failure
 * @ai Not Used
 */
static int connect_to_port(const char* portnum)
{
    struct addrinfo hints = {0};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo* res;
    if (getaddrinfo("localhost", portnum, &hints, &res) != 0) {
        return -1;
    }

    int fd = socket(res->ai_family, res->ai_socktype | SOCK_CLOEXEC,
            res->ai_protocol);
    if (fd < 0) {
        freeaddrinfo(res);
        return -1;
    }
    // Try TCP connection
    if (connect(fd, res->ai_addr, res->ai_addrlen) != 0) {
        close(fd);
        freeaddrinfo(res);
        return -1;
    }
    freeaddrinfo(res);
    return fd;
}

/**
 * Stops smollm2 and reaps it.
 * @param s shared server state
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
static void stop_llm(ServerState* s)
{
    kill(s->llmPid, SIGKILL);
    waitpid(s->llmPid, NULL, 0);
}

/**
 * Forks and execs smollm2, reads its port from the pipe.
 * The environment variable UQLLM_MODEL can name another program.
 * Called by: start_and_connect_llm,
 * @param s shared server state, llmPid and llmPort are set on success
 * @returns true on success, false on failure
 * @ai Debugging
 * @aidetails Help close fd after dup2
 */
static bool start_smollm2(ServerState* s)
{
    const char* program = getenv(MODEL_VARIABLE);
    if (!program || program[0] == '\0') {
        program = DEFAULT_MODEL;
    }
    int pipefd[2];
    if (pipe2(pipefd, O_CLOEXEC) != 0) {
        return false;
    }
    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return false;
    }
    if (pid == 0) {
        // child: wire stdout to pipe, silence stderr, exec smollm2. The
        // original fds close by themselves in exec because of O_CLOEXEC
        int devnull = open("/dev/null",
                O_WRONLY | O_CLOEXEC); // everything gone in devnull
        if (dup2(pipefd[1], STDOUT_FILENO) < 0 // stdout to pipe write end
                || dup2(devnull, STDERR_FILENO)
                        < 0) { // silencing stderr (redirected to devnull)
            _exit(1);
        }
        /* Reset signals so smollm2 receives all signals normally */
        struct sigaction sa = {.sa_handler = SIG_DFL};
        sigaction(SIGPIPE, &sa, NULL);
        sigset_t emptyMask;
        sigemptyset(&emptyMask);
        sigprocmask(SIG_SETMASK, &emptyMask, NULL);
        execlp(program, program, (char*)NULL);
        _exit(1);
    }
    // parent: close write end. Otherwise read blocks forever
    close(pipefd[1]);
    s->llmPid = pid;
    s->llmPort = -1;
    char line[PORT_STR_SIZE];
    FILE* fromLlm = fdopen(pipefd[0], "r");
    if (!fromLlm) {
        close(pipefd[0]);
    } else {
        if (fgets(line, sizeof(line), fromLlm)) {
            line[strcspn(line, "\r\n")] = '\0';
            s->llmPort = (int)parse_int(line, 1, MAX_PORT);
        }
        fclose(fromLlm);
    }
    if (s->llmPort < 0) {
        stop_llm(s);
        return false;
    }
    return true;
}

/**
 * Connects to smollm2 on given port. Keep retrying up to LLM_CONNECT_RETRIES
 * times.
 * Calls: connect_to_port,
 * Called by: start_and_connect_llm,
 * @param port port number smollm2 is listening on
 * @returns open socket fd on success, -1 after all retries fail
 * @ai Not Used
 */
static int connect_to_llm(int port)
{
    char portnum[PORT_STR_SIZE];
    snprintf(portnum, sizeof(portnum), "%d", port);
    for (int i = 0; i < LLM_CONNECT_RETRIES; i++) {
        // (start_smollm2 may still be in progress by the time connect_to_llm is
        // executed)
        int fd = connect_to_port(portnum);
        if (fd >= 0) {
            return fd;
        }
    }
    return -1;
}

/**
 * Opens a new connection to the running smollm2 process.
 * Calls: connect_to_llm,
 * @param s shared server state, llmRead and llmWrite are set on success
 * @returns true on success, false after all retries fail
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
static bool open_llm_connection(ServerState* s)
{
    int fd = connect_to_llm(s->llmPort);
    return fd >= 0 && open_streams(fd, &s->llmRead, &s->llmWrite);
}

/**
 * Closes the connection to smollm2, if there is one.
 * @param s shared server state
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
static void close_llm_connection(ServerState* s)
{
    if (s->llmRead) {
        fclose(s->llmRead);
        fclose(s->llmWrite);
    }
    s->llmRead = NULL;
    s->llmWrite = NULL;
}

/**
 * Stops smollm2 and the server, because smollm2 runs but does not accept a
 * connection. Uses _exit() because exit() can wait for streams that other
 * threads are reading.
 * @param s shared server state
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
static void exit_without_connection(ServerState* s)
{
    fprintf(stderr, "uqllmserver: could not connect to the LLM\n");
    stop_llm(s);
    _exit(EXIT_LLM_CONNECT_FAIL);
}

/**
 * Forks smollm2 and connects to it. Exits on failure.
 * Must be called with llmMutex held once other threads are running.
 * Calls: start_smollm2, open_llm_connection,
 * Called by: main, ensure_llm_connection
 * @param s shared server state, all llm fields are set
 * @ai Not Used
 */
static void start_and_connect_llm(ServerState* s)
{
    if (!start_smollm2(s)) {
        fprintf(stderr, "uqllmserver: unable to start the LLM\n");
        _exit(EXIT_LLM_START_FAIL);
    }
    if (!open_llm_connection(s)) {
        exit_without_connection(s);
    }
}

/**
 * Sends an HTTP error response to the client.
 * @param to FILE* to write response to
 * @param status HTTP status code
 * @param explanation status text
 * @param body response body string
 * @ai Not Used
 */
static void send_error(
        FILE* to, int status, const char* explanation, const char* body)
{
    send_http_response(
            to, status, explanation, "text/plain", body, strlen(body));
}

/**
 * Serves the home page HTML file as a 200 OK response.
 * Calls: send_error,
 * Called by: client_thread
 * @param to FILE* to write response to
 * @ai Debugging
 * @aidetails Recommended using fseek and ftell to enforce file size
 */
static void handle_get(FILE* to)
{
    FILE* f = fopen(HOME_PAGE, "re");
    if (!f) {
        send_error(to, HTTP_NOT_FOUND, "Not Found", "Not Found\n");
        return;
    }

    /* Get file size */
    fseek(f, 0, SEEK_END); // move FILE pointer to the end
    long fileSize
            = ftell(f); // returns current position as byte offset from start
    if (fileSize < 0) {
        fclose(f);
        send_error(to, HTTP_NOT_FOUND, "Not Found", "Not Found\n");
        return;
    }
    fseek(f, 0, SEEK_SET); // rewind to beginning

    /* Read entire file into buffer */
    char* content = allocate(fileSize);
    size_t bytesRead = fread(content, 1, fileSize, f);
    fclose(f);

    /* Send response */
    if (bytesRead == (size_t)fileSize) {
        send_http_response(to, HTTP_OK, "OK", "text/html", content, bytesRead);
    } else {
        send_error(to, HTTP_NOT_FOUND, "Not Found", "Not Found\n");
    }
    free(content);
}

/**
 * Checks for the markers that separate chat roles in a smollm2 prompt.
 * @param s text to check
 * @returns true if s starts with a marker
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
static bool starts_with_marker(const char* s)
{
    const char* markers[] = {"<|im_start|>", "<|im_end|>", "<|endoftext|>"};
    for (size_t i = 0; i < sizeof(markers) / sizeof(markers[0]); i++) {
        if (strncmp(s, markers[i], strlen(markers[i])) == 0) {
            return true;
        }
    }
    return false;
}

/**
 * JSON-escapes a string, returning a heap-allocated escaped copy.
 * Bytes that are not valid UTF-8 are replaced, and chat role markers are
 * broken up so that a prompt cannot pretend to be another speaker.
 * Called by: build_llm_json,
 * @param s input string to escape
 * @returns heap-allocated escaped string, caller must free
 * @ai Testing
 * @aidetails Enforced character guards
 */
static char* json_escape(const char* s)
{
    /* Allocate worst-case size: every char could become 6 chars (e.g. \u0001)
     * +1 for null terminator */
    size_t len = strlen(s);
    char* out = allocate(len * JSON_ESCAPE_MAX + 1);
    size_t j = 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"') {
            /* " would end the JSON string early - escape it as \" */
            out[j++] = '\\';
            out[j++] = '"';
        } else if (c == '\\') {
            /* lone \ is invalid JSON - escape it as \\ */
            out[j++] = '\\';
            out[j++] = '\\';
        } else if (c == '\n') {
            /* raw newline (ASCII 10) not allowed in JSON string
             * replace with two characters: backslash + n */
            out[j++] = '\\';
            out[j++] = 'n';
        } else if (c == '\r') {
            /* carriage return - same idea, replace with \r */
            out[j++] = '\\';
            out[j++] = 'r';
        } else if (c == '\t') {
            /* tab character - replace with \t */
            out[j++] = '\\';
            out[j++] = 't';
        } else if (c < ' ') {
            /* other control characters are only allowed as \u00XX */
            j += sprintf(out + j, "\\u%04x", c);
        } else if (starts_with_marker(s + i)) {
            /* a space after the < makes it normal text */
            out[j++] = '<';
            out[j++] = ' ';
        } else {
            size_t charLen = get_utf8_length(s + i);
            if (charLen == 0) {
                /* not valid text - use the "unknown character" sign */
                j += sprintf(out + j, "\\ufffd");
            } else {
                /* normal character - copy as-is, it can have several bytes */
                memcpy(out + j, s + i, charLen);
                j += charLen;
                i += charLen - 1;
            }
        }
    }
    out[j] = '\0'; /* null terminate the output string */
    return out;
}

/**
 * Builds the JSON prompt body to send to smollm2, including chat history.
 * Calls: json_escape,
 * Called by: handle_post,
 * @param cs client state containing history
 * @param prompt current user prompt (not yet escaped)
 * @returns heap-allocated JSON string, caller must free
 * @ai Debugging
 * @aidetails Differentiates escaped quote and literl
 */
static char* build_llm_json(ClientState* cs, const char* prompt)
{
    /* Start with the system block - always first, never removed
     * \" is an escaped quote in C string literal
     * \\n is a literal backslash+n (not a newline) - required by JSON */
    const char* start = "{\"prompt\": \"<|im_start|>system\\nYou are a helpful "
                        "assistant.<|im_end|>\\n";
    char* json = copy_text(start, strlen(start));

    /* Build prompt from history and current input */
    for (int i = 0; i < cs->historyCount; i++) {
        /* Escape special chars in stored history before putting in JSON */
        char* ep = json_escape(cs->prompts[i]);
        char* er = json_escape(cs->responses[i]);
        /* Calculate size without writing when passing NULL as the buffer and 0
         * as the size */
        int tmpSz = snprintf(NULL, 0, HIST_TMPL, json, ep, er) + 1;
        /* Now allocate exactly the right size and build the string */
        char* tmp = allocate(tmpSz);
        snprintf(tmp, tmpSz, HIST_TMPL, json, ep, er);
        free(json);
        free(ep);
        free(er);
        json = tmp; // json now points to the grown string
    }

    /* Escape and append the CURRENT prompt + close the JSON */
    char* ep = json_escape(prompt);
    int sz = snprintf(NULL, 0, FINAL_TMPL, json, ep) + 1;
    char* result = allocate(sz);
    /* FINAL_TMPL closes the JSON: adds current prompt + n_predict +
     * cache_prompt */
    snprintf(result, sz, FINAL_TMPL, json, ep);
    free(json);
    free(ep);
    return result;
}

/**
 * Sends one HTPP POST to smollm2 and reads the response.
 * Must be called with llmMutex held.
 * @param s shared server state
 * @param jsonBody JSON body to be sent
 * @param jsonLen length of jsonBody
 * @param bodyOut set to response body on LLM_OK, caller must free
 * @return LLM_OK on HTTP 200, otherwise the kind of failure
 * @ai Not Used
 */
static LlmResult llm_request(ServerState* s, const char* jsonBody,
        unsigned long jsonLen, char** bodyOut)
{
    // Server sends to smollm2
    fprintf(s->llmWrite, "POST /completion HTTP/1.1\r\n");
    fprintf(s->llmWrite, "Host: localhost:%d\r\n", s->llmPort);
    fprintf(s->llmWrite, "Content-Type: application/json\r\n");
    fprintf(s->llmWrite, "Content-Length: %lu\r\n", jsonLen);
    fprintf(s->llmWrite, "Connection: keep-alive\r\n");
    fprintf(s->llmWrite, "\r\n%s", jsonBody);
    fflush(s->llmWrite);
    // Read smollm2 response under the same mutex lock
    HttpResponse response;
    /* Server reads smollm2's response */
    if (!read_http_response(s->llmRead, &response)) {
        return LLM_BROKEN;
    }
    if (response.status != HTTP_OK) {
        free_http_response(&response);
        return LLM_REJECTED;
    }
    *bodyOut = response.body;
    return LLM_OK;
}

/**
 * Checks if smollm2 has exited, and reaps it if so.
 * @param s shared server state
 * @returns true if the process is gone
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
static bool has_llm_exited(ServerState* s)
{
    return waitpid(s->llmPid, NULL, WNOHANG) != 0;
}

/**
 * Makes sure that smollm2 runs and is connected. Starts it again only if it
 * has exited. Exits the server if smollm2 cannot start or be reached.
 * Must be called with llmMutex held.
 * @param s shared server state
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
static void ensure_llm_connection(ServerState* s)
{
    if (has_llm_exited(s)) {
        close_llm_connection(s);
        start_and_connect_llm(s);
        return;
    }
    if (s->llmRead || open_llm_connection(s)) {
        return;
    }
    // A process that was just killed refuses connections a moment before
    // waitpid() can see that it is gone
    for (int i = 0; i < LLM_EXIT_CHECKS; i++) {
        if (has_llm_exited(s)) {
            start_and_connect_llm(s);
            return;
        }
        usleep(SHORT_PAUSE_US);
    }
    exit_without_connection(s);
}

/**
 * Sends a JSON prompt to smollm2, reconnecting or restarting on failure.
 * The prompt is sent again after a reconnect or a restart.
 * Calls: ensure_llm_connection, llm_request,
 * @param s shared server state
 * @param jsonBody the JSON string to POST
 * @returns heap-allocated response body on success, NULL on failure
 * @ai Wrote Code
 * @aidetails AI replaced the initial selfwritten function to satisfy test case
 * 19 and 20
 */
static char* send_to_llm(ServerState* s, const char* jsonBody)
{
    unsigned long jsonLen = strlen(jsonBody);
    char* body = NULL;
    LlmResult result = LLM_BROKEN;
    pthread_mutex_lock(&s->llmMutex); // before talking to smollm2
    for (int i = 0; i < LLM_REQUEST_ATTEMPTS && result == LLM_BROKEN; i++) {
        ensure_llm_connection(s);
        result = llm_request(s, jsonBody, jsonLen, &body);
        if (result == LLM_BROKEN) {
            close_llm_connection(s);
        }
    }
    pthread_mutex_unlock(&s->llmMutex);
    return result == LLM_OK ? body : NULL;
}

/**
 * Extracts content string and token count from smollm2 JSON response.
 * @param respBody raw JSON response body from smollm2
 * @param contentOut set to heap-allocated content string, or NULL if missing
 * @param tokensOut set to tokens_evaluated value
 * @ai Debugging
 * @aidetails Fixed typos
 */
static void parse_llm_response(
        const char* respBody, char** contentOut, uint32_t* tokensOut)
{
    *contentOut = get_json_string(respBody, "content");
    if (!get_json_unsigned(respBody, "tokens_evaluated", tokensOut)) {
        *tokensOut = 0;
    }
}

/**
 * Appends prompt and response to client chat history, evicting oldest
 * entry if at capacity.
 * @param cs client state with history arrays and count
 * @param prompt user prompt string to store
 * @param content assistant response string to store
 * @ai Debugging
 * @aidetails Helped with the memmove
 */
static void update_history(
        ClientState* cs, const char* prompt, const char* content)
{
    /* Allocate arrays on first call */
    if (!cs->prompts) {
        cs->prompts = allocate(cs->state->chatLength * sizeof(char*));
        cs->responses = allocate(cs->state->chatLength * sizeof(char*));
    }

    /* Add new entry first */
    cs->prompts[cs->historyCount] = copy_text(prompt, strlen(prompt));
    cs->responses[cs->historyCount] = copy_text(content, strlen(content));
    cs->historyCount++;

    /* Then evict oldest if at capacity. Affects the NEXT request's JSON */
    if (cs->historyCount == cs->state->chatLength) {
        free(cs->prompts[0]);
        free(cs->responses[0]);
        /* Shift to the left */
        memmove(cs->prompts, cs->prompts + 1,
                (cs->historyCount - 1) * sizeof(char*));
        memmove(cs->responses, cs->responses + 1,
                (cs->historyCount - 1) * sizeof(char*));
        cs->historyCount--;
    }
}

/**
 * Sends a 200 OK HTTP response with plain text content to client.
 * @param to FILE* to write to
 * @param content response body string, a newline is added
 * @ai Not Used
 */
static void send_ok_response(FILE* to, const char* content)
{
    size_t len = strlen(content);
    char* body = copy_text(content, len + 1);
    body[len] = '\n'; // takes the place of the null terminator
    send_http_response(to, HTTP_OK, "OK", "text/plain", body, len + 1);
    free(body);
}

/**
 * Handles a POST / request - checks size, forwards to smollm2, responds.
 * Calls: build_llm_json, send_to_llm, parse_llm_response, update_history,
 * send_ok_response, Called by: client_thread,
 * @param toClient FILE* to write response to client
 * @param cs client state including shared server state
 * @param body request body bytes
 * @param bodySize number of bytes in body
 * @ai Debugging
 * @aidetails Fixed strings mismatch
 */
static void handle_post(FILE* toClient, ClientState* cs,
        const char* body, unsigned long bodySize)
{
    /* Reject oversized prompts */
    if (bodySize > MAX_PROMPT_BYTES) {
        char msg[ERROR_MSG_SIZE];
        snprintf(msg, sizeof(msg), "Input is too large: %lu bytes\n", bodySize);
        send_error(toClient, HTTP_CONTENT_TOO_LARGE, "Content Too Large", msg);
        return;
    }
    /* Copy raw body bytes into a null-terminated C string */
    char* prompt = copy_text(body, bodySize);
    /* A null byte would cut off the rest of the prompt - make it a space */
    for (size_t i = 0; i < bodySize; i++) {
        if (prompt[i] == '\0') {
            prompt[i] = ' ';
        }
    }
    /* Build JSON with system block + chat history + current prompt */
    char* jsonBody = build_llm_json(cs, prompt);
    /* Send to smollm2 under llmMutex, handle reconnect/restart on failure */
    char* respBody = send_to_llm(cs->state, jsonBody);
    free(jsonBody);
    /* Extract content string and token count from smollm2's JSON response */
    char* content = NULL;
    uint32_t tokens = 0;
    if (respBody) {
        parse_llm_response(respBody, &content, &tokens);
        free(respBody);
    }
    if (!content) {
        free(prompt);
        send_error(toClient, HTTP_SERVICE_UNAVAILABLE, "Service Unavailable",
                "LLM error\n");
        return;
    }
    /* Add this prompt+response pair to per-client rolling history */
    update_history(cs, prompt, content);
    free(prompt); // History has its own copy
    /* Update global stats counters under statsMutex */
    pthread_mutex_lock(&cs->state->statsMutex);
    cs->state->numPrompts++;
    cs->state->tokensEvaluated += tokens;
    pthread_mutex_unlock(&cs->state->statsMutex);

    /* Send 200 OK with content as body */
    send_ok_response(toClient, content);
    free(content);
}

/**
 * Updates disconnect stats, frees history, closes streams, frees state.
 * @param cs client state to clean up
 * @param toClient write FILE* for client socket, NULL if it was not opened
 * @param fromClient read FILE* for client socket, NULL if it was not opened
 * @ai Not Used
 */
static void cleanup_client(ClientState* cs, FILE* toClient, FILE* fromClient)
{
    // Client disconnected
    pthread_mutex_lock(&cs->state->statsMutex);
    cs->state->connectedClients--;
    cs->state->totalSessionsDone++;
    pthread_mutex_unlock(&cs->state->statsMutex);
    // Free chat history
    for (int i = 0; i < cs->historyCount; i++) {
        free(cs->prompts[i]);
        free(cs->responses[i]);
    }
    free(cs->prompts);
    free(cs->responses);
    if (toClient) {
        fclose(toClient);
        fclose(fromClient);
    }
    // Only let the next client in once this connection is really closed
    if (cs->state->maxConnections > 0) {
        sem_post(&cs->state->connSem);
    }
    free(cs);
}

/**
 * Handles a single connected client. Reads HTTP requests, forwards
 * prompts to smollm2, sends responses back. Runs until disconnect.
 * Calls: send_error, handle_get, handle_post, cleanup_client,
 * Called by: run_accept_loop,
 * @param arg pointer to heap-allocated ClientState for this client
 * @returns NULL always
 * @ai Inspiration
 * @aidetails Guided structure of request/response loop
 */
static void* client_thread(void* arg)
{
    ClientState* cs = (ClientState*)arg;
    FILE* toClient;
    FILE* fromClient;
    bool connected = open_streams(cs->clientFd, &fromClient, &toClient);

    /* Update stats: new client connected */
    pthread_mutex_lock(&cs->state->statsMutex);
    cs->state->connectedClients++;
    cs->state->totalConnected++;
    pthread_mutex_unlock(&cs->state->statsMutex);

    HttpRequest request;
    /* Client to server. Stop when reading or writing fails */
    while (connected && !ferror(toClient)
            && read_http_request(fromClient, &request)) {
        if (strcmp(request.method, "GET") != 0
                && strcmp(request.method, "POST") != 0) {
            // Invalid method -> 405
            send_error(toClient, HTTP_METHOD_NOT_ALLOWED, "Method Not Allowed",
                    "Invalid HTTP method\n");
        } else if (strcmp(request.address, "/") != 0) {
            // Invalid address -> 404
            send_error(toClient, HTTP_NOT_FOUND, "Not Found",
                    "Invalid address on request line\n");
        } else if (strcmp(request.method, "GET") == 0) {
            handle_get(toClient); // serves home.html
        } else {
            handle_post(toClient, cs, request.body,
                    request.bodySize); // handles post
        }
        free_http_request(&request);
    }
    cleanup_client(cs, toClient, fromClient);
    return NULL;
}

/**
 * Initialises the ServerState struct with mutexes and config values.
 * @param state pointer to ServerState to initialise
 * @param chatLength max chat history entries per client
 * @param maxConns connection limit, 0 means unlimited
 * @ai Debugging
 * @aidetails Checking and assigning the struct propertis
 */
static void init_server_state(ServerState* state, int chatLength, int maxConns)
{
    memset(state, 0, sizeof(ServerState)); // all counters start at 0
    pthread_mutex_init(&state->llmMutex, NULL); // protects smollm2 connection
    pthread_mutex_init(&state->statsMutex, NULL); // protects stats counter
    if (maxConns > 0) {
        sem_init(&state->connSem, 0, maxConns);
    }
    state->chatLength = chatLength;
    state->maxConnections = maxConns;
    state->statsListenFd = -1;
}

/**
 * Builds heap-allocated stats body string from current server state.
 * Caller must free. Locks statsMutex internally.
 * @param state pointer to shared server state
 * @returns heap-allocated stats string
 * @ai Inspiration
 * @aidetails Recommended using snprintf
 */
static char* build_stats_body(ServerState* state)
{
    // Lock stats and build response body
    pthread_mutex_lock(&state->statsMutex);
    int sz = snprintf(NULL, 0,
                     "Connected clients: %u\n"
                     "Total clients connected: %u\n"
                     "Total sessions completed: %u\n"
                     "Num prompts received: %u\n"
                     "Tokens evaluated: %u\n",
                     state->connectedClients, state->totalConnected,
                     state->totalSessionsDone, state->numPrompts,
                     state->tokensEvaluated)
            + 1;
    char* body = allocate(sz);
    snprintf(body, sz,
            "Connected clients: %u\n"
            "Total clients connected: %u\n"
            "Total sessions completed: %u\n"
            "Num prompts received: %u\n"
            "Tokens evaluated: %u\n",
            state->connectedClients, state->totalConnected,
            state->totalSessionsDone, state->numPrompts,
            state->tokensEvaluated);
    pthread_mutex_unlock(&state->statsMutex);
    return body;
}

/**
 * Waits for SIGHUP and prints server stats to stderr each time it fires.
 * @param arg pointer to shared ServerState
 * @returns NULL always
 * @ai Debugging
 * @aidetails added mutex unlock
 */
static void* signal_thread(void* arg)
{
    ServerState* state = (ServerState*)arg;
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGHUP);
    while (1) {
        int sig;
        sigwait(&set, &sig); // waits for SIGHUP to arrive
        char* body = build_stats_body(state);
        fputs(body, stderr);
        fflush(stderr);
        free(body);
    }
    return NULL;
}

/**
 * Sends current server stats as a 200 OK HTTP response.
 * @param to FILE* to write to
 * @param state pointer to shared server state
 * @ai Not Used
 */
static void send_stats_response(FILE* to, ServerState* state)
{
    char* sb = build_stats_body(state);
    send_http_response(to, HTTP_OK, "OK", "text/plain", sb, strlen(sb));
    free(sb);
}

/**
 * Handles one stats client connection, serving request until disconnect
 * @param arg heap-allocated StatsClient, freed here
 * @return NULL always
 * @ai Debugging
 * @aidetails Help guide fixing casting
 */
static void* stats_client_thread(void* arg)
{
    StatsClient* client = (StatsClient*)arg;
    ServerState* state = client->state;
    FILE* toClient;
    FILE* fromClient;
    bool connected = open_streams(client->fd, &fromClient, &toClient);
    free(client);
    if (!connected) {
        return NULL;
    }
    HttpRequest request;
    // Serve requests until client disconnects
    while (!ferror(toClient) && read_http_request(fromClient, &request)) {
        if (strcmp(request.method, "GET") != 0) {
            send_error(toClient, HTTP_METHOD_NOT_ALLOWED, "Method Not Allowed",
                    "Invalid HTTP method\n");
        } else if (strcmp(request.address, "/stats") != 0) {
            send_error(toClient, HTTP_NOT_FOUND, "Not Found",
                    "Invalid address on request line\n");
        } else {
            send_stats_response(toClient, state);
        }
        free_http_request(&request);
    }
    fclose(toClient);
    fclose(fromClient);
    return NULL;
}

/**
 * Waits for the next connection. Errors such as "too many open files" can
 * last a while, so it pauses before it tries again.
 * @param listenFd listening socket fd
 * @returns socket fd of the new connection
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
static int accept_connection(int listenFd)
{
    int fd;
    while ((fd = accept4(listenFd, NULL, NULL, SOCK_CLOEXEC)) < 0) {
        if (errno != EINTR && errno != ECONNABORTED) {
            usleep(SHORT_PAUSE_US);
        }
    }
    return fd;
}

/**
 * Starts a thread that cleans up after itself when it ends.
 * @param function function to run
 * @param arg argument for the function
 * @returns true on success, false if the system has no room for a thread
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
static bool start_thread(void* (*function)(void*), void* arg)
{
    pthread_t tid;
    if (pthread_create(&tid, NULL, function, arg) != 0) {
        return false;
    }
    pthread_detach(tid);
    return true;
}

/**
 * Accepts stats port connections, spawning a thread per client.
 * @param arg pointer to shared ServerState
 * @returns NULL always
 * @ai Not Used
 */
static void* stats_thread(void* arg)
{
    ServerState* state = (ServerState*)arg;
    while (1) {
        StatsClient* client = allocate(sizeof(StatsClient));
        client->fd = accept_connection(state->statsListenFd);
        client->state = state;
        if (!start_thread(stats_client_thread, client)) {
            close(client->fd);
            free(client);
        }
    }
    return NULL;
}

/**
 * Runs the main accept loop, spawning a detached thread per client.
 * Calls: client_thread,
 * @param listenFd listening socket fd
 * @param state pointer to shared server state
 * @ai Not Used
 */
static void run_accept_loop(int listenFd, ServerState* state)
{
    while (1) {
        /* Block here when at connection limit */
        if (state->maxConnections > 0) {
            while (sem_wait(&state->connSem) != 0) {
                // a signal interrupted the wait, try again
            }
        }
        ClientState* cs
                = allocate(sizeof(ClientState)); // new allocation per client
        cs->clientFd = accept_connection(listenFd);
        cs->state = state;
        cs->prompts = NULL;
        cs->responses = NULL;
        cs->historyCount = 0;
        if (!start_thread(client_thread, cs)) { // run one thread per client
            /* Give back the slot if the thread did not start */
            close(cs->clientFd);
            free(cs);
            if (state->maxConnections > 0) {
                sem_post(&state->connSem);
            }
        }
    }
}

/**
 * Sets up stats listening socket if A3_STATS_PORT is set.
 * Exits with EXIT_STATS_LISTEN_FAIL if port is invalid.
 * Calls: setup_listener,
 * @returns stats listen fd, or -1 if A3_STATS_PORT not set
 * @ai Not Used
 */
static int setup_stats_port(void)
{
    const char* statsPortEnv = getenv("A3_STATS_PORT");
    if (!statsPortEnv) {
        return -1;
    }
    int fd = setup_listener(statsPortEnv);
    if (fd < 0) {
        fprintf(stderr,
                "uqllmserver: unable to listen on given statistics port"
                " \"%s\"\n",
                statsPortEnv);
        exit(EXIT_STATS_LISTEN_FAIL);
    }
    return fd;
}

/**
 * Sets up SIGPIPE ignore and blocks SIGHUP. Must run before anything else, so
 * that an early SIGHUP waits for signal_thread instead of ending the server.
 * All threads inherit these settings.
 * @ai Inspiration
 * @aidetails Discovered sigemptyset
 */
static void prepare_signals(void)
{
    // Ignore SIGPIPE so broken client socket must not kill server
    struct sigaction sa = {.sa_handler = SIG_IGN};
    sigaction(SIGPIPE, &sa, NULL);
    // waitpid() cannot report smollm2's exit if SIGCHLD is ignored, and an
    // ignored SIGCHLD can be inherited from the program that starts the server
    sa.sa_handler = SIG_DFL;
    sigaction(SIGCHLD, &sa, NULL);
    // Build a signal set containing only SIGHUP
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGHUP);
    // Block SIGHUP so only signal_thread receives it
    pthread_sigmask(SIG_BLOCK, &mask, NULL);
}

/**
 * Spawns signal and stats threads. Exits if a thread cannot be created.
 * Calls: signal_thread, stats_thread
 * @param state pointer to shared server state
 * @param statsLIstenFd stats listen fd or -1 if unused
 * @ai Inspiration
 * @aidetails Discovered sigemptyset
 */
static void spawn_server_threads(ServerState* state, int statsListenFd)
{
    state->statsListenFd = statsListenFd;
    // Spawn signal_thread for SIGHUP stats. The only thread that will sigwait
    // for SIGHUP. Spawn stats thread if stats port configured
    if (!start_thread(signal_thread, state)
            || (statsListenFd >= 0 && !start_thread(stats_thread, state))) {
        fprintf(stderr, "uqllmserver: unable to start a thread\n");
        stop_llm(state);
        _exit(EXIT_NO_RESOURCES);
    }
}

/**
 * Opens /dev/null for every standard stream that is closed. Otherwise a socket
 * could get the number of stderr and receive the error messages.
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
static void open_standard_files(void)
{
    int fd = open("/dev/null", O_RDWR);
    while (fd >= 0 && fd <= STDERR_FILENO) {
        fd = open("/dev/null", O_RDWR);
    }
    if (fd >= 0) {
        close(fd);
    }
}

/**
 * Entry point. Validates args, sets up listening socket, starts smollm2,
 * prints port.
 * @param argc number of command line arguments
 * @param argv null-terminated array of argument strings
 * @returns 0 on success, non-zero on error
 * @ai Inspiration
 * @aidetails Recommended the structured workflow
 */
int main(int argc, char* argv[])
{
    open_standard_files();
    prepare_signals();

    /* Validate args */
    const char* portnum = validate_args(argc, argv);

    int listenFd = setup_listener(portnum);
    if (listenFd < 0) {
        fprintf(stderr, "uqllmserver: unable to listen on given port \"%s\"\n",
                portnum);
        exit(EXIT_LISTEN_FAIL);
    }

    /* Check A3_STATS_PORT */
    int statsListenFd = setup_stats_port();

    /* Initialise mutexes */
    ServerState state; // the entire shared state struct
    init_server_state(&state, (int)parse_int(argv[2], 1, MAX_CHAT_LEN),
            (int)parse_int(argv[1], 0, MAX_CONNECTIONS));

    start_and_connect_llm(&state);
    spawn_server_threads(&state, statsListenFd);

    fprintf(stderr, "%d\n", get_port(listenFd));
    fflush(stderr);

    /* Accept loop - one thread per client. It never returns */
    run_accept_loop(listenFd, &state);
    return 0;
}
