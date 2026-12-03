#ifndef TERMPROXY_PROXY_H
#define TERMPROXY_PROXY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { VALUE_SIZE = 1024, PROFILE_LIMIT = 160 };

typedef enum { PROXY_HTTP, PROXY_HTTPS, PROXY_ALL, PROXY_NO, PROXY_FIELDS } ProxyField;

typedef struct {
    const char *source;
    char value[PROXY_FIELDS][VALUE_SIZE];
} Profile;

typedef struct {
    Profile items[PROFILE_LIMIT];
    size_t count;
} Discovery;

extern const char *const proxy_names[PROXY_FIELDS];
extern const char *const proxy_upper_names[PROXY_FIELDS];

bool proxy_url(char out[VALUE_SIZE], const char *input, const char *default_scheme);
bool proxy_bypass(char out[VALUE_SIZE], const char *input);
bool profile_env_field(Profile *profile, ProxyField field);
bool profile_from_url(Profile *profile, const char *input, const char *source);
void profile_summary(const Profile *profile, char *out, size_t capacity);
void discover(Discovery *result);
bool probe_loopback(const uint16_t ports[], size_t count, unsigned char results[][2]);
/* Address columns: 127.0.0.1 and ::1. Values are a bitmask of these protocols. */
enum { FOUND_HTTP = 1, FOUND_SOCKS = 2 };

typedef enum { MENU_APPLY, MENU_OFF, MENU_CANCEL, MENU_ERROR } MenuResult;
MenuResult menu(const Discovery *discovery, Profile *selection);

#endif
