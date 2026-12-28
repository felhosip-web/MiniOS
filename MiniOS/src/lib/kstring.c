#include "lib/kstring.h"

int streq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

int startswith(const char *s, const char *p) {
    while (*p) { if (*s++ != *p++) return 0; }
    return 1;
}

u32 parse_uint(const char *s) {
    u32 v = 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
        for (;;) {
            char c = *s++; u32 d;
            if (c >= '0' && c <= '9')      d = c - '0';
            else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
            else break;
            v = v * 16 + d;
        }
        return v;
    }
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return v;
}

u32 kstrlen(const char *s) {
    u32 n = 0;
    while (s[n]) n++;
    return n;
}
