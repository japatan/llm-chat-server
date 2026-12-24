/// @file json.c
/// @author Dzaky RAZZANSYAH
/// @ai Wrote Code
/// @ai Wrote Comments
/// @aitool Claude
/// @aidetails Claude wrote this file
/// Reads single values from a JSON object.
#include "json.h"
#include "memory.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define DECIMAL_BASE 10
#define HEX_BASE 16
#define HEX_DIGITS 4
#define UNKNOWN_CHARACTER 0xFFFD
#define HIGH_SURROGATE_START 0xD800
#define LOW_SURROGATE_START 0xDC00
#define SURROGATE_END 0xE000
#define SURROGATE_BITS 10
#define FIRST_SURROGATE_PAIR 0x10000

/**
 * Finds the first character that is not white space.
 * @param text text to search
 * @returns pointer to that character or to the null terminator
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
static const char* skip_spaces(const char* text)
{
    return text + strspn(text, " \t\r\n");
}

/**
 * Finds the end of a JSON string.
 * @param text pointer to the opening quote
 * @returns pointer to the closing quote, or NULL if there is none
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
static const char* find_closing_quote(const char* text)
{
    text++;
    while (*text != '"') {
        // A backslash belongs to the character after it
        if (*text == '\\') {
            text++;
        }
        if (*text == '\0') {
            return NULL;
        }
        text++;
    }
    return text;
}

/**
 * Skips one value of any type.
 * @param text pointer to the first character of the value
 * @returns pointer to the first character after it, or NULL if it is invalid
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
static const char* skip_value(const char* text)
{
    int depth = 0; // number of open { and [
    do {
        text = skip_spaces(text);
        if (*text == '"') {
            text = find_closing_quote(text);
            if (!text) {
                return NULL;
            }
            text++;
        } else if (*text == '{' || *text == '[') {
            depth++;
            text++;
        } else if (*text == '\0' || (depth == 0 && strchr("]},:", *text))) {
            return NULL;
        } else if (*text == '}' || *text == ']') {
            depth--;
            text++;
        } else if (*text == ',' || *text == ':') {
            text++;
        } else {
            text += strcspn(text, " \t\r\n\"{}[],:"); // number, true, null
        }
    } while (depth > 0);
    return text;
}

/**
 * Reads the four hex digits of a \u escape.
 * @param digits text after the "u"
 * @returns the number, or -1 if these are not four hex digits
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
static long parse_hex(const char* digits)
{
    if (strspn(digits, "0123456789abcdefABCDEF") < HEX_DIGITS) {
        return -1;
    }
    char number[HEX_DIGITS + 1] = {0};
    memcpy(number, digits, HEX_DIGITS);
    return strtol(number, NULL, HEX_BASE);
}

/**
 * Writes one character as UTF-8.
 * @param out place to write, room for 4 bytes
 * @param character Unicode number of the character
 * @returns pointer to the first byte after it
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
static char* write_utf8(char* out, unsigned long character)
{
    if (character < 0x80) {
        *out++ = (char)character;
    } else if (character < 0x800) {
        *out++ = (char)(0xC0 | character >> 6);
        *out++ = (char)(0x80 | (character & 0x3F));
    } else if (character < 0x10000) {
        *out++ = (char)(0xE0 | character >> 12);
        *out++ = (char)(0x80 | (character >> 6 & 0x3F));
        *out++ = (char)(0x80 | (character & 0x3F));
    } else {
        *out++ = (char)(0xF0 | character >> 18);
        *out++ = (char)(0x80 | (character >> 12 & 0x3F));
        *out++ = (char)(0x80 | (character >> 6 & 0x3F));
        *out++ = (char)(0x80 | (character & 0x3F));
    }
    return out;
}

/**
 * Decodes a \u escape. Characters above FFFF use two escapes in a row.
 * @param text pointer to the "u", moved to the last character that was used
 * @returns Unicode number, or UNKNOWN_CHARACTER if the escape is invalid
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
static unsigned long decode_unicode(const char** text)
{
    long first = parse_hex(*text + 1);
    if (first < 0) {
        return UNKNOWN_CHARACTER;
    }
    *text += HEX_DIGITS;
    if (first >= HIGH_SURROGATE_START && first < LOW_SURROGATE_START
            && (*text)[1] == '\\' && (*text)[2] == 'u') {
        long second = parse_hex(*text + 3);
        if (second >= LOW_SURROGATE_START && second < SURROGATE_END) {
            *text += HEX_DIGITS + 2;
            return FIRST_SURROGATE_PAIR
                    + ((unsigned long)(first - HIGH_SURROGATE_START)
                            << SURROGATE_BITS)
                    + (unsigned long)(second - LOW_SURROGATE_START);
        }
    }
    // Half of a pair is invalid, and a null would end the C string early
    if (first == 0
            || (first >= HIGH_SURROGATE_START && first < SURROGATE_END)) {
        return UNKNOWN_CHARACTER;
    }
    return (unsigned long)first;
}

/**
 * Decodes a JSON string into normal text.
 * @param text pointer to the opening quote
 * @param end pointer to the closing quote
 * @returns the decoded text, caller must free
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
static char* decode_string(const char* text, const char* end)
{
    // Only an invalid \u escape gets longer: 2 bytes become 3
    char* decoded = allocate((size_t)(end - text) * 2);
    char* out = decoded;
    for (text++; text < end; text++) {
        if (*text != '\\') {
            *out++ = *text;
            continue;
        }
        text++;
        const char* names = "bfnrt";
        const char* name = strchr(names, *text);
        if (name) {
            *out++ = "\b\f\n\r\t"[name - names];
        } else if (*text == 'u') {
            out = write_utf8(out, decode_unicode(&text));
        } else {
            *out++ = *text; // \" \\ and \/
        }
    }
    *out = '\0';
    return decoded;
}

/**
 * Finds the value of a key in the outermost object. Text inside strings and
 * inner objects can look like the key, so the whole object is read in order.
 * @param json JSON text that starts with an object
 * @param key name to look for
 * @returns pointer to the first character of the value, or NULL if missing
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
static const char* find_value(const char* json, const char* key)
{
    const char* text = skip_spaces(json);
    if (*text != '{') {
        return NULL;
    }
    do {
        text = skip_spaces(text + 1);
        const char* end = *text == '"' ? find_closing_quote(text) : NULL;
        if (!end) {
            return NULL;
        }
        char* name = decode_string(text, end);
        bool found = strcmp(name, key) == 0;
        free(name);
        text = skip_spaces(end + 1);
        if (*text != ':') {
            return NULL;
        }
        text = skip_spaces(text + 1);
        if (found) {
            return text;
        }
        text = skip_value(text);
        text = text ? skip_spaces(text) : "";
    } while (*text == ',');
    return NULL;
}

/**
 * Gets a text value from a JSON object.
 * @param json JSON text that starts with an object
 * @param key name of the value
 * @returns the decoded text, caller must free, or NULL if there is no such text
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
char* get_json_string(const char* json, const char* key)
{
    const char* value = find_value(json, key);
    const char* end
            = value && *value == '"' ? find_closing_quote(value) : NULL;
    return end ? decode_string(value, end) : NULL;
}

/**
 * Gets a whole number from a JSON object.
 * @param json JSON text that starts with an object
 * @param key name of the value
 * @param number set to the number on success
 * @returns false if there is no such number or it does not fit
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
bool get_json_unsigned(const char* json, const char* key, uint32_t* number)
{
    const char* value = find_value(json, key);
    if (!value || *value < '0' || *value > '9') {
        return false;
    }
    char* end;
    errno = 0;
    unsigned long parsed = strtoul(value, &end, DECIMAL_BASE);
    if (errno != 0 || parsed > UINT32_MAX || !strchr(" \t\r\n,}", *end)) {
        return false;
    }
    *number = (uint32_t)parsed;
    return true;
}

/**
 * Checks that text starts with a valid UTF-8 character.
 * @param text null-terminated text
 * @returns length of the character in bytes, or 0 if it is invalid
 * @ai Wrote Code
 * @ai Wrote Comments
 * @aitool Claude
 * @aidetails Claude wrote this function
 */
size_t get_utf8_length(const char* text)
{
    const unsigned char* bytes = (const unsigned char*)text;
    unsigned char first = bytes[0];
    // Limits of the second byte. They are tighter after some first bytes, to
    // refuse characters that are too long, too big, or half of a pair.
    unsigned char low = 0x80;
    unsigned char high = 0xBF;
    size_t length;
    if (first < 0x80) {
        return 1;
    }
    if (first >= 0xC2 && first <= 0xDF) {
        length = 2;
    } else if (first >= 0xE0 && first <= 0xEF) {
        length = 3;
        low = first == 0xE0 ? 0xA0 : low;
        high = first == 0xED ? 0x9F : high;
    } else if (first >= 0xF0 && first <= 0xF4) {
        length = 4;
        low = first == 0xF0 ? 0x90 : low;
        high = first == 0xF4 ? 0x8F : high;
    } else {
        return 0;
    }
    if (bytes[1] < low || bytes[1] > high) {
        return 0;
    }
    for (size_t i = 2; i < length; i++) {
        if (bytes[i] < 0x80 || bytes[i] > 0xBF) {
            return 0;
        }
    }
    return length;
}
