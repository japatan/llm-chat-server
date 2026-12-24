/// @file http.c
/// @author Dzaky RAZZANSYAH
/// @ai Wrote Code
/// @ai Wrote Comments
/// @aitool Claude
/// @aidetails Claude wrote this file to replace course library code
/// Reads and writes the small part of HTTP/1.1 that uqllm needs.
#include "http.h"
#include "memory.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MAX_LINE_LENGTH 8192
#define MAX_HEADERS 100
#define MAX_BODY_SIZE (1024 * 1024)
#define DECIMAL_BASE 10
#define STATUS_DIGITS 3
#define VERSION_START "HTTP/1."

/**
 * Reads one line and removes its line ending.
 * @param from stream to read from
 * @param line set to the text, room for MAX_LINE_LENGTH characters
 * @returns false if the input ends early, or if the line is too long or
 * contains a null character
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
static bool read_http_line(FILE* from, char line[MAX_LINE_LENGTH])
{
    size_t length = 0;
    int next;
    while ((next = getc(from)) != '\n') {
        if (next == EOF || next == '\0' || length + 1 == MAX_LINE_LENGTH) {
            return false;
        }
        line[length++] = (char)next;
    }
    if (length > 0 && line[length - 1] == '\r') {
        length--;
    }
    line[length] = '\0';
    return true;
}

/**
 * Reads the value of a Content-Length header.
 * @param value header text after the colon
 * @param size set to the body size
 * @returns false if the value is not a number or more than MAX_BODY_SIZE
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
static bool parse_body_size(const char* value, size_t* size)
{
    value += strspn(value, " \t");
    if (!isdigit((unsigned char)*value)) {
        return false;
    }
    char* end;
    unsigned long number = strtoul(value, &end, DECIMAL_BASE);
    end += strspn(end, " \t");
    *size = number;
    // A number that is too big for unsigned long becomes ULONG_MAX
    return *end == '\0' && number <= MAX_BODY_SIZE;
}

/**
 * Reads all headers and the empty line after them. Only the headers that say
 * how long the body is matter here. The others are ignored.
 * @param from stream to read from
 * @param bodySize set to the Content-Length, or 0 if there is none
 * @returns false if a header is invalid or there are too many
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
static bool read_headers(FILE* from, size_t* bodySize)
{
    char line[MAX_LINE_LENGTH];
    bool hasSize = false;
    *bodySize = 0;
    for (int count = 0; count <= MAX_HEADERS; count++) {
        if (!read_http_line(from, line)) {
            return false;
        }
        if (line[0] == '\0') {
            return true;
        }
        size_t nameLength = strcspn(line, ": \t");
        if (nameLength == 0 || line[nameLength] != ':') {
            return false;
        }
        line[nameLength] = '\0';
        if (strcasecmp(line, "Content-Length") == 0) {
            size_t size;
            if (!parse_body_size(line + nameLength + 1, &size)
                    || (hasSize && size != *bodySize)) {
                return false;
            }
            hasSize = true;
            *bodySize = size;
        } else if (strcasecmp(line, "Transfer-Encoding") == 0) {
            return false; // bodies sent in chunks are not supported
        }
    }
    return false;
}

/**
 * Reads the headers and then the body.
 * @param from stream to read from
 * @param body set to the body plus a null terminator, caller must free
 * @param bodySize set to the number of body bytes
 * @returns false if the input is invalid or ends early
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
static bool read_headers_and_body(FILE* from, char** body, size_t* bodySize)
{
    if (!read_headers(from, bodySize)) {
        return false;
    }
    char* bytes = allocate(*bodySize + 1);
    if (fread(bytes, 1, *bodySize, from) != *bodySize) {
        free(bytes);
        return false;
    }
    bytes[*bodySize] = '\0';
    *body = bytes;
    return true;
}

/**
 * Reads one request, for example "GET / HTTP/1.1" with its headers and body.
 * @param from stream to read from
 * @param request filled in on success, release it with free_http_request()
 * @returns false if the connection closed or the request is not valid
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
bool read_http_request(FILE* from, HttpRequest* request)
{
    char line[MAX_LINE_LENGTH];
    if (!read_http_line(from, line)) {
        return false;
    }
    // The line has three parts with one space between them
    size_t methodLength = strcspn(line, " ");
    if (methodLength == 0 || line[methodLength] == '\0') {
        return false;
    }
    const char* address = line + methodLength + 1;
    size_t addressLength = strcspn(address, " ");
    if (addressLength == 0 || address[addressLength] == '\0'
            || strncmp(address + addressLength + 1, VERSION_START,
                       strlen(VERSION_START))
                    != 0) {
        return false;
    }
    if (!read_headers_and_body(from, &request->body, &request->bodySize)) {
        return false;
    }
    request->method = copy_text(line, methodLength);
    request->address = copy_text(address, addressLength);
    return true;
}

/**
 * Releases the memory of a request.
 * @param request request that read_http_request() filled in
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
void free_http_request(HttpRequest* request)
{
    free(request->method);
    free(request->address);
    free(request->body);
}

/**
 * Reads one response, for example "HTTP/1.1 200 OK" with its headers and body.
 * @param from stream to read from
 * @param response filled in on success, release it with free_http_response()
 * @returns false if the connection closed or the response is not valid
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
bool read_http_response(FILE* from, HttpResponse* response)
{
    char line[MAX_LINE_LENGTH];
    if (!read_http_line(from, line)
            || strncmp(line, VERSION_START, strlen(VERSION_START)) != 0) {
        return false;
    }
    const char* status = line + strcspn(line, " ");
    status += strspn(status, " ");
    size_t digits = strspn(status, "0123456789");
    if (digits != STATUS_DIGITS
            || (status[digits] != ' ' && status[digits] != '\0')) {
        return false;
    }
    response->status = atoi(status);
    return read_headers_and_body(from, &response->body, &response->bodySize);
}

/**
 * Releases the memory of a response.
 * @param response response that read_http_response() filled in
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
void free_http_response(HttpResponse* response)
{
    free(response->body);
}

/**
 * Sends one complete response.
 * @param to stream to write to
 * @param status status code, for example 200
 * @param reason status text, for example "OK"
 * @param contentType value of the Content-Type header
 * @param body body bytes
 * @param bodySize number of body bytes
 * @returns false if the connection is broken
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
bool send_http_response(FILE* to, int status, const char* reason,
        const char* contentType, const char* body, size_t bodySize)
{
    fprintf(to,
            "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n\r\n",
            status, reason, contentType, bodySize);
    fwrite(body, 1, bodySize, to);
    return fflush(to) == 0 && !ferror(to);
}
