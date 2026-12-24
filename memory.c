/// @file memory.c
/// @author Dzaky RAZZANSYAH
/// @ai Wrote Code
/// @ai Wrote Comments
/// @aitool Claude
/// @aidetails Claude wrote this file
/// Memory allocation helpers that stop the program when memory runs out.
#define _GNU_SOURCE
#include "memory.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/**
 * Allocates memory, or stops the program with EXIT_NO_RESOURCES.
 * @param size number of bytes needed
 * @returns the new memory block, caller must free
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
void* allocate(size_t size)
{
    void* memory = malloc(size > 0 ? size : 1);
    if (!memory) {
        fprintf(stderr, "%s: out of memory\n", program_invocation_short_name);
        // _exit, because exit() could wait for other threads
        _exit(EXIT_NO_RESOURCES);
    }
    return memory;
}

/**
 * Copies text into new memory and adds a null terminator.
 * @param text characters to copy
 * @param length number of characters to copy
 * @returns the copy, caller must free
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
char* copy_text(const char* text, size_t length)
{
    char* copy = allocate(length + 1);
    memcpy(copy, text, length);
    copy[length] = '\0';
    return copy;
}
