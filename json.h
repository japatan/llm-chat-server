/// @file json.h
/// @author Dzaky RAZZANSYAH
/// @ai Wrote Code
/// @ai Wrote Comments
/// @aitool Claude
/// @aidetails Claude wrote this file
/// Reads single values from a JSON object.
#ifndef JSON_H
#define JSON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

char* get_json_string(const char* json, const char* key);
bool get_json_unsigned(const char* json, const char* key, uint32_t* number);
size_t get_utf8_length(const char* text);

#endif // JSON_H
