#include "proxy.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <uv.h>

const char *const proxy_names[PROXY_FIELDS] = {
    "http_proxy", "https_proxy", "all_proxy", "no_proxy",
};

const char *const proxy_upper_names[PROXY_FIELDS] = {
    "HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY", "NO_PROXY",
};

static bool is_token_char(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_';
}

static bool valid_port(const char *port)
{
    if (*port == '\0') {
        return false;
    }
    unsigned int value = 0;
    for (; *port >= '0' && *port <= '9'; port++) {
        value = value * 10 + (unsigned int)(*port - '0');
        if (value > 65535) {
            return false;
        }
    }
    return value > 0 && *port == '\0';
}

static bool valid_authority(const char *authority)
{
    const char *host = strrchr(authority, '@');
    if (host != NULL) {
        if (host == authority || strchr(authority, '@') != host) {
            return false;
        }
        host++;
    } else {
        host = authority;
    }

    const char *port;
    if (*host == '[') {
        const char *end = strchr(++host, ']');
        char ipv6[46];
        if (end == NULL || (size_t)(end - host) >= sizeof ipv6) {
            return false;
        }
        memcpy(ipv6, host, (size_t)(end - host));
        ipv6[end - host] = '\0';
        struct sockaddr_in6 address;
        if (uv_ip6_addr(ipv6, 0, &address) != 0) {
            return false;
        }
        port = end + 1;
    } else {
        port = host;
        while (is_token_char((unsigned char)*port)) {
            port++;
        }
        if (port == host) {
            return false;
        }
    }
    return *port == '\0' || (*port == ':' && valid_port(port + 1));
}

bool proxy_url(char out[VALUE_SIZE], const char *input, const char *default_scheme)
{
    if (input == NULL || *input == '\0') {
        return false;
    }
    const char *separator = strstr(input, "://");
    const char *scheme = separator == NULL ? default_scheme : input;
    if (scheme == NULL) {
        return false;
    }
    const char *authority = separator == NULL ? input : separator + 3;
    size_t scheme_length = separator == NULL ? strlen(scheme) : (size_t)(separator - scheme);
    const char *const supported[] = {"http", "https", "socks4", "socks4a", "socks5", "socks5h"};
    bool scheme_ok = false;
    for (size_t i = 0; i < sizeof supported / sizeof supported[0]; i++) {
        if (strlen(supported[i]) == scheme_length &&
            strncmp(supported[i], scheme, scheme_length) == 0) {
            scheme_ok = true;
            break;
        }
    }
    size_t length = strlen(authority);
    if (length != 0 && authority[length - 1] == '/') {
        length--;
    }
    if (!scheme_ok || length == 0 || scheme_length + 3 + length >= VALUE_SIZE) {
        return false;
    }
    for (size_t i = 0; i < length; i++) {
        unsigned char c = (unsigned char)authority[i];
        if (c <= 32 || c >= 127 || strchr("/?#\\", c) != NULL) {
            return false;
        }
    }
    char normalized[VALUE_SIZE];
    snprintf(normalized, sizeof normalized, "%.*s://%.*s", (int)scheme_length,
             scheme, (int)length, authority);
    if (!valid_authority(normalized + scheme_length + 3)) {
        return false;
    }
    strcpy(out, normalized);
    return true;
}

bool proxy_bypass(char out[VALUE_SIZE], const char *input)
{
    if (input == NULL || strlen(input) >= VALUE_SIZE) {
        return false;
    }
    for (const unsigned char *c = (const unsigned char *)input; *c != '\0'; c++) {
        if (*c < 32 || *c >= 127) {
            return false;
        }
    }
    strcpy(out, input);
    return true;
}

bool profile_env_field(Profile *profile, ProxyField field)
{
    char value[VALUE_SIZE];
    size_t size = sizeof value;
    int status = uv_os_getenv(proxy_names[field], value, &size);
    if (status != 0 || *value == '\0') {
        size = sizeof value;
        status = uv_os_getenv(proxy_upper_names[field], value, &size);
    }
    if (status != 0 || *value == '\0') {
        return false;
    }
    return field == PROXY_NO ? proxy_bypass(profile->value[field], value)
                             : proxy_url(profile->value[field], value, "http");
}

bool profile_from_url(Profile *profile, const char *input, const char *source)
{
    *profile = (Profile){.source = source};
    if (!proxy_url(profile->value[PROXY_HTTP], input, NULL)) {
        return false;
    }
    strcpy(profile->value[PROXY_HTTPS], profile->value[PROXY_HTTP]);
    strcpy(profile->value[PROXY_ALL], profile->value[PROXY_HTTP]);
    if (!profile_env_field(profile, PROXY_NO)) {
        strcpy(profile->value[PROXY_NO], "localhost,127.0.0.1,::1");
    }
    return true;
}

static void safe_label(const char *url, char *out, size_t capacity)
{
    const char *host = strrchr(url, '@');
    if (host == NULL) {
        snprintf(out, capacity, "%s", url);
    } else {
        const char *scheme_end = strstr(url, "://") + 3;
        snprintf(out, capacity, "%.*s%s", (int)(scheme_end - url), url, host + 1);
    }
}

void profile_summary(const Profile *profile, char *out, size_t capacity)
{
    const char *http = profile->value[PROXY_HTTP];
    const char *https = profile->value[PROXY_HTTPS];
    const char *all = profile->value[PROXY_ALL];
    const char *first = *http != '\0' ? http : (*https != '\0' ? https : all);
    char label[VALUE_SIZE];
    safe_label(first, label, sizeof label);
    bool multiple = (*https != '\0' && strcmp(first, https) != 0) ||
                    (*all != '\0' && strcmp(first, all) != 0);
    snprintf(out, capacity, "%s  |  %s%s", profile->source, label,
             multiple ? " (+ more)" : "");
}
