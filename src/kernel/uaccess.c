#include "kernel/uaccess.h"

extern void *memcpy(void *d, const void *s, u32 n);
#define P2V(pa) ((void *)(unsigned long)(pa))

/* A teljes tartomanyt elobb vegigellenorizzuk, hogy hiba eseten semmi se legyen felig irva. */
int user_range_ok(const struct aspace *as, u32 uva, u32 len, int write) {
    if (len == 0) return 0;
    if (uva < USER_BASE || uva >= USER_TOP || len > USER_TOP - uva) return -E_FAULT;
    u32 end = uva + len;                           /* <= USER_TOP, nem csordul tul */
    for (u32 p = uva & ~0xFFFu; p < end; p += 4096) {
        u32 pa;
        if (as_user_phys(as, p < uva ? uva : p, write, &pa) != 0) return -E_FAULT;
    }
    return 0;
}

int copy_from_user(void *dst, const struct aspace *as, u32 uva, u32 len) {
    int rc = user_range_ok(as, uva, len, 0);
    if (rc) return rc;
    u8 *d = dst;
    while (len) {
        u32 pa, off = uva & 0xFFFu, n = 4096 - off;
        if (n > len) n = len;
        if (as_user_phys(as, uva, 0, &pa) != 0) return -E_FAULT;
        memcpy(d, P2V(pa), n);
        d += n; uva += n; len -= n;
    }
    return 0;
}

int copy_to_user(const struct aspace *as, u32 uva, const void *src, u32 len) {
    int rc = user_range_ok(as, uva, len, 1);
    if (rc) return rc;
    const u8 *s = src;
    while (len) {
        u32 pa, off = uva & 0xFFFu, n = 4096 - off;
        if (n > len) n = len;
        if (as_user_phys(as, uva, 1, &pa) != 0) return -E_FAULT;
        memcpy(P2V(pa), s, n);
        s += n; uva += n; len -= n;
    }
    return 0;
}

int strncpy_from_user(char *dst, const struct aspace *as, u32 uva, u32 max) {
    if (max == 0) return -E_NAMETOOLONG;
    for (u32 i = 0; i < max; i++) {
        u32 pa, va = uva + i;
        if (va < uva) return -E_FAULT;             /* tulcsordulas */
        if (as_user_phys(as, va, 0, &pa) != 0) return -E_FAULT;
        char c = *(const char *)P2V(pa);
        dst[i] = c;
        if (c == 0) return (int)i;
    }
    dst[max - 1] = 0;
    return -E_NAMETOOLONG;
}
