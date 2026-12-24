/// @file sockets.h
/// @author Dzaky RAZZANSYAH
/// @ai Wrote Code
/// @ai Wrote Comments
/// @aitool Claude
/// @aidetails Claude wrote this file
/// Socket helpers that the client and the server share.
#ifndef SOCKETS_H
#define SOCKETS_H

#include <stdbool.h>
#include <stdio.h>

bool is_valid_port(const char* port);
bool open_streams(int fd, FILE** from, FILE** to);

#endif // SOCKETS_H
