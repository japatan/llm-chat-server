/// @file memory.h
/// @author Dzaky RAZZANSYAH
/// @ai Wrote Code
/// @ai Wrote Comments
/// @aitool Claude
/// @aidetails Claude wrote this file
/// Memory allocation helpers that stop the program when memory runs out.
#ifndef MEMORY_H
#define MEMORY_H

#include <stddef.h>

/** Exit status when the system has no memory or threads left */
#define EXIT_NO_RESOURCES 3

void* allocate(size_t size);
char* copy_text(const char* text, size_t length);

#endif // MEMORY_H
