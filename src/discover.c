#include "platform.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <uv.h>

#if defined(_WIN32)
#include <windows.h>
#include <winhttp.h>
#elif defined(__APPLE__)
#include <SystemConfiguration/SystemConfiguration.h>
#endif

enum { PORT_LIMIT = 56 };
typedef struct {
    uint16_t port;
    const char *config;
    const char *listener[2];
} PortHint;

typedef struct {
    PortHint hints[PORT_LIMIT];
    size_t count;
} ScanHints;

static char *trim(char *value)
{
    while (isspace((unsigned char)*value)) {
        value++;
    }
    char *end = value + strlen(value);
    while (end > value && isspace((unsigned char)end[-1])) {
        *--end = '\0';
    }
    return value;
}

static void add(Discovery *found, const Profile *profile)
{
    if (found->count == PROFILE_LIMIT ||
        (profile->value[PROXY_HTTP][0] == '\0' && profile->value[PROXY_HTTPS][0] == '\0' &&
         profile->value[PROXY_ALL][0] == '\0')) {
        return;
    }
    for (size_t i = 0; i < found->count; i++) {
        bool same = true;
        for (size_t field = 0; field < PROXY_FIELDS; field++) {
            if (strcmp(found->items[i].value[field], profile->value[field]) != 0) {
                same = false;
                break;
            }
        }
        if (same) {
            return;
        }
    }
    found->items[found->count++] = *profile;
}

#if defined(__APPLE__) || defined(__linux__)
static void host_and_port(Profile *profile, ProxyField field, const char *host, long port)
{
    if (*host == '\0' || port < 1 || port > 65535) {
        return;
    }
    char endpoint[VALUE_SIZE];
    bool bracket = strchr(host, ':') != NULL && *host != '[';
    int length = snprintf(endpoint, sizeof endpoint, "%s%s%s:%ld",
                          bracket ? "[" : "", host, bracket ? "]" : "", port);
    if (length >= 0 && (size_t)length < sizeof endpoint) {
        proxy_url(profile->value[field], endpoint, field == PROXY_ALL ? "socks5h" : "http");
    }
}

#endif

static void add_bypass(Profile *profile, const char *item)
{
    char *list = profile->value[PROXY_NO];
    size_t length = strlen(list);
    char value[VALUE_SIZE];
    if (*item == '\0' || !proxy_bypass(value, item) ||
        length + strlen(value) + 1 >= VALUE_SIZE) {
        return;
    }
    snprintf(list + length, VALUE_SIZE - length, "%s%s", length == 0 ? "" : ",", value);
}

static FILE *open_config(const char *path)
{
#ifdef _WIN32
    wchar_t wide[PATH_CAPACITY];
    int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, PATH_CAPACITY);
    return length == 0 ? NULL : _wfopen(wide, L"rb");
#else
    return fopen(path, "rb");
#endif
}

static PortHint *add_port(ScanHints *scan, uint16_t port)
{
    if (port == 0) {
        return NULL;
    }
    for (size_t i = 0; i < scan->count; i++) {
        if (scan->hints[i].port == port) {
            return &scan->hints[i];
        }
    }
    if (scan->count == PORT_LIMIT) {
        return NULL;
    }
    PortHint *hint = &scan->hints[scan->count++];
    hint->port = port;
    return hint;
}

static void running_listener(uint16_t port, unsigned int family, const char *client, void *data)
{
    PortHint *hint = add_port(data, port);
    if (hint != NULL && hint->listener[family] == NULL) {
        hint->listener[family] = client;
    }
}

static void read_ports(const char *root, const char *relative, const char *client,
                       ScanHints *scan)
{
    char path[PATH_CAPACITY];
    int length = snprintf(path, sizeof path, "%s/%s", root, relative);
    if (length < 0 || (size_t)length >= sizeof path) {
        return;
    }
    FILE *file = open_config(path);
    if (file == NULL) {
        return;
    }
    char line[512];
    /* These keys are top-level integer scalars. Profiles and subscriptions can be large. */
    for (size_t line_no = 0; line_no < 4096 && fgets(line, sizeof line, file) != NULL; line_no++) {
        if (strchr(line, '\n') == NULL && !feof(file)) {
            int c;
            while ((c = fgetc(file)) != EOF && c != '\n') {
            }
            continue;
        }
        char *key = line;
        if (line_no == 0 && strncmp(key, "\xef\xbb\xbf", 3) == 0) {
            key += 3;
        }
        if (isspace((unsigned char)*key) || *key == '#') {
            continue;
        }
        char *value = strchr(key, ':');
        if (value == NULL) {
            continue;
        }
        *value++ = '\0';
        key = trim(key);
        if (strcmp(key, "mixed-port") != 0 && strcmp(key, "port") != 0 &&
            strcmp(key, "socks-port") != 0 && strcmp(key, "verge_mixed_port") != 0 &&
            strcmp(key, "verge_port") != 0 && strcmp(key, "verge_socks_port") != 0) {
            continue;
        }
        char *comment = strchr(value, '#');
        if (comment != NULL) {
            *comment = '\0';
        }
        value = trim(value);
        size_t size = strlen(value);
        if (size >= 2 && (*value == '"' || *value == '\'') && value[size - 1] == *value) {
            value[size - 1] = '\0';
            value++;
        }
        char *end;
        long port = strtol(value, &end, 10);
        if (*end == '\0' && end != value && port >= 1 && port <= 65535) {
            PortHint *hint = add_port(scan, (uint16_t)port);
            if (hint != NULL && hint->config == NULL) {
                hint->config = client;
            }
        }
    }
    fclose(file);
}

static void read_clash_apps(const char *config, const char *data, ScanHints *scan)
{
    static const struct {
        const char *file;
        const char *client;
    } core[] = {
        {"clash/config.yaml", "Clash config"},
        {"mihomo/config.yaml", "Mihomo config"},
        {"clash-meta/config.yaml", "Clash Meta config"},
        {"clashN/config.yaml", "Clash N config"},
    }, apps[] = {
        {"io.github.clash-verge-rev.clash-verge-rev/clash-verge.yaml", "Clash Verge Rev config"},
        {"io.github.clash-verge-rev.clash-verge-rev/verge.yaml", "Clash Verge Rev config"},
        {"io.github.clash-verge-rev.clash-verge-rev/config.yaml", "Clash Verge Rev config"},
        {"io.github.clash-verge-rev.clash-verge-rev/verge-mihomo.yaml", "Clash Verge Rev config"},
        {"com.clash-verge.Clash-Verge/clash-verge.yaml", "Clash Verge config"},
        {"com.clash-verge.Clash-Verge/verge.yaml", "Clash Verge config"},
        {"mihomo-party/mihomo.yaml", "Mihomo Party config"},
        {"io.github.clashx.ClashX/config.yaml", "ClashX config"},
        {"clash-party/mihomo.yaml", "Clash Party config"},
    };
    for (size_t i = 0; i < sizeof core / sizeof core[0]; i++) {
        read_ports(config, core[i].file, core[i].client, scan);
    }
    for (size_t i = 0; i < sizeof apps / sizeof apps[0]; i++) {
        read_ports(data, apps[i].file, apps[i].client, scan);
    }
}

static void home_path(const char *home, const char *relative, const char *variable,
                      char out[PATH_CAPACITY])
{
    size_t size = PATH_CAPACITY;
    if (variable != NULL && uv_os_getenv(variable, out, &size) == 0 && *out != '\0') {
        return;
    }
    int length = snprintf(out, PATH_CAPACITY, "%s/%s", home, relative);
    if (length < 0 || length >= PATH_CAPACITY) {
        *out = '\0';
    }
}

static void local_listeners(Discovery *found)
{
    ScanHints scan = {0};
    visit_proxy_listeners(running_listener, &scan);
    char home[PATH_CAPACITY];
    char config[PATH_CAPACITY];
    char data[PATH_CAPACITY];
    size_t size = sizeof home;
    if (uv_os_homedir(home, &size) == 0) {
        home_path(home, ".config", "XDG_CONFIG_HOME", config);
#if defined(_WIN32)
        home_path(home, "AppData/Roaming", "APPDATA", data);
#elif defined(__APPLE__)
        home_path(home, "Library/Application Support", NULL, data);
        read_ports(home, ".config/clash/config.yml", "Clash config", &scan);
#else
        home_path(home, ".local/share", "XDG_DATA_HOME", data);
        read_ports("/etc", "mihomo/config.yaml", "Mihomo config", &scan);
#endif
        if (*config != '\0' && *data != '\0') {
            read_clash_apps(config, data, &scan);
        }
    }

    /* Common local inbounds for Clash/Mihomo, v2rayN, sing-box, Surge,
       Shadowsocks, Tor, Privoxy and generic HTTP/SOCKS servers. */
    static const uint16_t defaults[] = {
        7890, 7891, 7892, 7893, 7897, 7898, 7899, 1080, 1081, 1086, 1087, 10808,
        10809, 10810, 11808, 2080, 2081, 6152, 6153, 2334, 8888, 8118, 9050,
        9150, 8080, 8081, 3128, 20170, 20171, 1055, 40000,
    };
    for (size_t i = 0; i < sizeof defaults / sizeof defaults[0]; i++) {
        add_port(&scan, defaults[i]);
    }
    uint16_t ports[PORT_LIMIT];
    unsigned char protocols[PORT_LIMIT][2] = {{0}};
    for (size_t i = 0; i < scan.count; i++) {
        ports[i] = scan.hints[i].port;
    }
    if (!probe_loopback(ports, scan.count, protocols)) {
        fprintf(stderr, "Could not scan local proxy ports.\n");
        return;
    }
    const char *const hosts[] = {"127.0.0.1", "[::1]"};
    for (size_t i = 0; i < scan.count; i++) {
        const PortHint *hint = &scan.hints[i];
        for (size_t family = 0; family < 2; family++) {
            const char *source = hint->listener[family];
            if (source == NULL) {
                source = hint->config == NULL ? "Local listener" : hint->config;
            }
            for (unsigned char protocol = FOUND_HTTP; protocol <= FOUND_SOCKS; protocol <<= 1) {
                if ((protocols[i][family] & protocol) == 0) {
                    continue;
                }
                char url[64];
                snprintf(url, sizeof url, "%s://%s:%u",
                         protocol == FOUND_HTTP ? "http" : "socks5h", hosts[family],
                         (unsigned int)ports[i]);
                Profile candidate;
                if (profile_from_url(&candidate, url, source)) {
                    add(found, &candidate);
                }
            }
        }
    }
}

#if defined(_WIN32)
static bool from_wide(const wchar_t *text, char out[VALUE_SIZE])
{
    return text != NULL &&
           WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, -1,
                               out, VALUE_SIZE, NULL, NULL) > 0;
}

static void system_proxy(Profile *profile)
{
    WINHTTP_CURRENT_USER_IE_PROXY_CONFIG config = {0};
    if (!WinHttpGetIEProxyConfigForCurrentUser(&config)) {
        return;
    }
    char buffer[VALUE_SIZE];
    if (from_wide(config.lpszProxy, buffer)) {
        char *context = NULL;
        for (char *entry = strtok_s(buffer, ";", &context); entry != NULL;
             entry = strtok_s(NULL, ";", &context)) {
            entry = trim(entry);
            char *scheme = strchr(entry, '=');
            if (scheme == NULL) {
                if (proxy_url(profile->value[PROXY_HTTP], entry, "http")) {
                    strcpy(profile->value[PROXY_HTTPS], profile->value[PROXY_HTTP]);
                }
                continue;
            }
            *scheme++ = '\0';
            const char *key = trim(entry);
            const char *value = trim(scheme);
            if (_stricmp(key, "http") == 0) {
                proxy_url(profile->value[PROXY_HTTP], value, "http");
            } else if (_stricmp(key, "https") == 0) {
                proxy_url(profile->value[PROXY_HTTPS], value, "http");
            } else if (_stricmp(key, "socks") == 0) {
                proxy_url(profile->value[PROXY_ALL], value, "socks5h");
            }
        }
    }
    if (from_wide(config.lpszProxyBypass, buffer)) {
        char *context = NULL;
        for (char *item = strtok_s(buffer, ";", &context); item != NULL;
             item = strtok_s(NULL, ";", &context)) {
            item = trim(item);
            if (strcmp(item, "<local>") != 0) {
                add_bypass(profile, item);
            }
        }
    }
    GlobalFree(config.lpszProxy);
    GlobalFree(config.lpszProxyBypass);
    GlobalFree(config.lpszAutoConfigUrl);
}
#elif defined(__APPLE__)
static long cf_integer(CFDictionaryRef settings, CFStringRef key)
{
    CFTypeRef value = CFDictionaryGetValue(settings, key);
    long number = 0;
    if (value != NULL && CFGetTypeID(value) == CFNumberGetTypeID()) {
        CFNumberGetValue(value, kCFNumberLongType, &number);
    }
    return number;
}

static bool cf_text(CFTypeRef value, char out[VALUE_SIZE])
{
    return value != NULL && CFGetTypeID(value) == CFStringGetTypeID() &&
           CFStringGetCString(value, out, VALUE_SIZE, kCFStringEncodingUTF8);
}

static void system_proxy(Profile *profile)
{
    CFDictionaryRef settings = SCDynamicStoreCopyProxies(NULL);
    if (settings == NULL) {
        return;
    }
    const struct {
        CFStringRef enable, host, port;
    } keys[] = {
        {kSCPropNetProxiesHTTPEnable, kSCPropNetProxiesHTTPProxy, kSCPropNetProxiesHTTPPort},
        {kSCPropNetProxiesHTTPSEnable, kSCPropNetProxiesHTTPSProxy, kSCPropNetProxiesHTTPSPort},
        {kSCPropNetProxiesSOCKSEnable, kSCPropNetProxiesSOCKSProxy, kSCPropNetProxiesSOCKSPort},
    };
    char host[VALUE_SIZE];
    for (size_t field = 0; field < sizeof keys / sizeof keys[0]; field++) {
        if (cf_integer(settings, keys[field].enable) != 0 &&
            cf_text(CFDictionaryGetValue(settings, keys[field].host), host)) {
            host_and_port(profile, (ProxyField)field, host, cf_integer(settings, keys[field].port));
        }
    }
    CFArrayRef exceptions = CFDictionaryGetValue(settings, kSCPropNetProxiesExceptionsList);
    if (exceptions != NULL && CFGetTypeID(exceptions) == CFArrayGetTypeID()) {
        for (CFIndex i = 0; i < CFArrayGetCount(exceptions); i++) {
            if (cf_text(CFArrayGetValueAtIndex(exceptions, i), host)) {
                add_bypass(profile, host);
            }
        }
    }
    CFRelease(settings);
}
#elif defined(__linux__)
static bool setting(const char *key, char out[VALUE_SIZE])
{
    char command[128];
    snprintf(command, sizeof command, "gsettings get org.gnome.system.proxy%s 2>/dev/null", key);
    FILE *pipe = popen(command, "r");
    if (pipe == NULL) {
        return false;
    }
    bool got_line = fgets(out, VALUE_SIZE, pipe) != NULL;
    if (pclose(pipe) != 0 || !got_line) {
        return false;
    }
    char *value = trim(out);
    size_t length = strlen(value);
    if (length >= 2 && (*value == '\'' || *value == '"') && value[length - 1] == *value) {
        value[length - 1] = '\0';
        value++;
    }
    memmove(out, value, strlen(value) + 1);
    return true;
}

static void system_proxy(Profile *profile)
{
    char value[VALUE_SIZE];
    if (!setting(" mode", value) || strcmp(value, "manual") != 0) {
        return;
    }
    const char *const hosts[] = {".http host", ".https host", ".socks host"};
    const char *const ports[] = {".http port", ".https port", ".socks port"};
    for (size_t field = 0; field < sizeof hosts / sizeof hosts[0]; field++) {
        char host[VALUE_SIZE];
        if (setting(hosts[field], host) && *host != '\0' && setting(ports[field], value)) {
            char *end = NULL;
            long port = strtol(value, &end, 10);
            if (*end == '\0') {
                host_and_port(profile, (ProxyField)field, host, port);
            }
        }
    }
    if (setting(" ignore-hosts", value)) {
        char *start = value;
        while ((start = strchr(start, '\'')) != NULL) {
            char *end = strchr(++start, '\'');
            if (end == NULL) {
                break;
            }
            *end = '\0';
            add_bypass(profile, start);
            start = end + 1;
        }
    }
}
#else
static void system_proxy(Profile *profile)
{
    (void)profile;
}
#endif

void discover(Discovery *result)
{
    Profile current = {.source = "Current terminal"};
    for (size_t i = 0; i < PROXY_FIELDS; i++) {
        profile_env_field(&current, (ProxyField)i);
    }
    add(result, &current);

    Profile system = {.source = "System proxy"};
    system_proxy(&system);
    if (*system.value[PROXY_HTTP] == '\0' && *system.value[PROXY_HTTPS] == '\0' &&
        *system.value[PROXY_ALL] != '\0') {
        strcpy(system.value[PROXY_HTTP], system.value[PROXY_ALL]);
        strcpy(system.value[PROXY_HTTPS], system.value[PROXY_ALL]);
    }
    add_bypass(&system, "localhost,127.0.0.1,::1");
    add(result, &system);
    local_listeners(result);
}
