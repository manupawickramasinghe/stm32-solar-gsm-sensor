/* settings.h - phone numbers and customer ID, kept in flash.
 * Written only when a command changes them, so flash wear is not a concern. */
#ifndef SETTINGS_H
#define SETTINGS_H

#include <stdbool.h>
#include <stdint.h>

#define PHONE_COUNT 3
#define PHONE_LEN   20      /* with the terminating zero */
#define ID_LEN      10

typedef struct {
    char phone[PHONE_COUNT][PHONE_LEN];
    char id[ID_LEN];
} settings_t;

void settings_load(settings_t *s);
bool settings_save(const settings_t *s);

bool phone_is_valid(const char *p);     /* optional +, then 7 to 15 digits   */
bool phone_matches(const char *a, const char *b);
bool id_is_valid(const char *id);       /* 1 to 9 of A-Z 0-9 - .             */

#endif
