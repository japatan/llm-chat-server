/// @file http.h
/// @author Dzaky RAZZANSYAH
/// @ai Wrote Code
/// @ai Wrote Comments
/// @aitool Claude
/// @aidetails Claude wrote this file to replace course library code
/// Reads and writes the small part of HTTP/1.1 that uqllm needs.
#ifndef HTTP_H
#define HTTP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

/** One request. The body has an extra null terminator after bodySize bytes. */
typedef struct {
    char* method; /**< for example "GET" */
    char* address; /**< for example "/stats" */
    char* body; /**< body bytes, never NULL after a successful read */
    size_t bodySize; /**< number of body bytes */
} HttpRequest;

/** One response. The body has an extra null terminator after bodySize bytes. */
typedef struct {
    int status; /**< for example 200 */
    char* body; /**< body bytes, never NULL after a successful read */
    size_t bodySize; /**< number of body bytes */
} HttpResponse;

bool read_http_request(FILE* from, HttpRequest* request);
void free_http_request(HttpRequest* request);
bool read_http_response(FILE* from, HttpResponse* response);
void free_http_response(HttpResponse* response);
bool send_http_response(FILE* to, int status, const char* reason,
        const char* contentType, const char* body, size_t bodySize);

#endif // HTTP_H
