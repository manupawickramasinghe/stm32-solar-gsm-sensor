#include "settings.h"
#include "app_config.h"
#include "port.h"
#include <string.h>

#ifdef DEFAULTS_ARE_EMPTY
#pragma message("No phone_numbers.h: the board sends nothing until you pair a phone (see README).")
#endif

#define MAGIC 0x53475331u   /* "SGS1" */

typedef struct {
    uint32_t   magic;
    uint32_t   seq;
    settings_t s;
    uint16_t   pad;
    uint32_t   crc;
} record_t;
_Static_assert(sizeof(record_t) % 4 == 0, "flash is written in words");

static uint32_t crc32(const void *data, size_t len)
{
    const uint8_t *p = data;
    uint32_t crc = 0xFFFFFFFFu;
    while (len--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static bool page_get(int page, record_t *r)
{
    memcpy(r, port_cfg_page(page), sizeof *r);
    return r->magic == MAGIC && r->crc == crc32(r, offsetof(record_t, crc));
}

/* newest valid page, or -1 */
static int newest(record_t *r)
{
    record_t a, b;
    bool va = page_get(0, &a), vb = page_get(1, &b);
    if (!va && !vb)
        return -1;
    int page = (va && (!vb || (int32_t)(a.seq - b.seq) > 0)) ? 0 : 1;
    *r = page == 0 ? a : b;
    return page;
}

void settings_load(settings_t *s)
{
    record_t r;
    if (newest(&r) >= 0) {
        *s = r.s;
        return;
    }
    memset(s, 0, sizeof *s);
    strncpy(s->phone[0], DEFAULT_PHONE_A, PHONE_LEN - 1);
    strncpy(s->phone[1], DEFAULT_PHONE_B, PHONE_LEN - 1);
    strncpy(s->phone[2], DEFAULT_PHONE_C, PHONE_LEN - 1);
    strncpy(s->id, DEFAULT_CUSTOMER_ID, ID_LEN - 1);
}

/* The two pages take turns. A power cut while one is written leaves the other
 * one, with the previous settings, untouched. */
bool settings_save(const settings_t *s)
{
    record_t old, r;
    int page = newest(&old);

    memset(&r, 0, sizeof r);
    r.magic = MAGIC;
    r.seq = page >= 0 ? old.seq + 1 : 1;
    r.s = *s;
    r.crc = crc32(&r, offsetof(record_t, crc));
    int target = page == 0 ? 1 : 0;
    return port_cfg_write(target, &r, sizeof r) &&
           memcmp(port_cfg_page(target), &r, sizeof r) == 0;
}

static bool is_digit(char c) { return c >= '0' && c <= '9'; }

bool phone_is_valid(const char *p)
{
    int n = 0;
    if (*p == '+')
        p++;
    for (; *p; p++, n++)
        if (!is_digit(*p))
            return false;
    return n >= 7 && n <= 15;
}

/* "+94712345678" and "0712345678" are the same phone. Two full international
 * numbers must match exactly; otherwise the last 9 digits decide. */
bool phone_matches(const char *a, const char *b)
{
    if (!phone_is_valid(a) || !phone_is_valid(b))
        return false;
    if ((*a == '+') == (*b == '+'))
        return strcmp(a, b) == 0;
    size_t la = strlen(a), lb = strlen(b);
    return la >= 10 && lb >= 10 && strcmp(a + la - 9, b + lb - 9) == 0;
}

bool id_is_valid(const char *id)
{
    size_t n = strlen(id);
    if (n < 1 || n > ID_LEN - 1)
        return false;
    for (; *id; id++)
        if (!is_digit(*id) && !(*id >= 'A' && *id <= 'Z') && *id != '-' && *id != '.')
            return false;
    return true;
}
