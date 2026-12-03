#include "platform.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <uv.h>

#if defined(_WIN32)
#include <iphlpapi.h>
#include <tlhelp32.h>
#elif defined(__APPLE__)
#include <libproc.h>
#elif defined(__linux__)
#include <dirent.h>
#include <unistd.h>
#endif

const char *program_basename(const char *path)
{
    const char *base = path;
    for (const char *p = path; *p != '\0'; p++) {
        if (*p == '/' || *p == '\\') {
            base = p + 1;
        }
    }
    return base;
}

static bool prefix_equal(const char *left, const char *right, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        if (tolower((unsigned char)left[i]) != tolower((unsigned char)right[i])) {
            return false;
        }
    }
    return true;
}

bool program_is(const char *path, const char *name)
{
    const char *base = program_basename(path);
    size_t length = strlen(base);
    if (length >= 4 && prefix_equal(base + length - 4, ".exe", 4)) {
        length -= 4;
    }
    return length == strlen(name) && prefix_equal(base, name, length);
}

bool shell_name_is_known(const char *path)
{
    static const char *const shells[] = {
        "cmd", "powershell", "pwsh", "bash", "zsh", "fish", "sh", "dash", "ash",
        "ksh", "ksh93", "mksh", "csh", "tcsh", "nu", "xonsh", "elvish", "yash",
    };
    for (size_t i = 0; i < sizeof shells / sizeof shells[0]; i++) {
        if (program_is(path, shells[i])) {
            return true;
        }
    }
    return false;
}

const char *proxy_process_name(const char *path)
{
    static const struct { const char *process; const char *client; } clients[] = {
        {"clash", "Clash"}, {"clash-meta", "Clash Meta"}, {"clash-premium", "Clash Premium"},
        {"clash-win64", "Clash for Windows"}, {"clash for windows", "Clash for Windows"},
        {"clashx", "ClashX"}, {"clashx pro", "ClashX Pro"}, {"clash-verge", "Clash Verge"},
        {"clash verge", "Clash Verge"}, {"verge-mihomo", "Clash Verge (Mihomo)"},
        {"verge-mihomo-alpha", "Clash Verge (Mihomo)"}, {"mihomo", "Mihomo"},
        {"clash-party", "Clash Party"}, {"mihomo-party", "Mihomo Party"}, {"flclash", "FlClash"},
        {"sing-box", "sing-box"}, {"xray", "Xray"}, {"v2ray", "V2Ray"},
        {"v2rayn", "v2rayN"}, {"v2rayu", "V2rayU"}, {"v2raya", "v2rayA"},
        {"qv2ray", "Qv2ray"}, {"nekoray", "NekoRay"}, {"nekobox", "NekoBox"},
        {"nekobox_core", "NekoBox"}, {"nekoray_core", "NekoRay"},
        {"hiddify", "Hiddify"}, {"hiddify-next", "Hiddify"}, {"hiddify-core", "Hiddify"},
        {"surge", "Surge"}, {"surge-bridge", "Surge"}, {"stash", "Stash"},
        {"shadowsocks", "Shadowsocks"}, {"shadowsocksx-ng", "ShadowsocksX-NG"},
        {"ss-local", "Shadowsocks"}, {"sslocal", "Shadowsocks"}, {"shadowsocksr", "ShadowsocksR"},
        {"tor", "Tor"}, {"tor.real", "Tor"}, {"privoxy", "Privoxy"},
        {"squid", "Squid"}, {"tinyproxy", "Tinyproxy"}, {"gost", "GOST"},
        {"naive", "NaiveProxy"}, {"naiveproxy", "NaiveProxy"},
        {"ssh", "OpenSSH"}, {"tailscaled", "Tailscale"}, {"warp-svc", "Cloudflare WARP"},
        {"charles", "Charles"}, {"fiddler", "Fiddler"}, {"fiddler everywhere", "Fiddler Everywhere"},
        {"mitmproxy", "mitmproxy"}, {"mitmdump", "mitmproxy"}, {"mitmweb", "mitmproxy"},
    };
    for (size_t i = 0; i < sizeof clients / sizeof clients[0]; i++) {
        if (program_is(path, clients[i].process)) {
            return clients[i].client;
        }
    }
    /* Some release archives leave the target triplet in the executable name. */
    static const struct { const char *prefix; const char *client; } release_names[] = {
        {"mihomo-linux-", "Mihomo"}, {"mihomo-darwin-", "Mihomo"}, {"mihomo-windows-", "Mihomo"},
        {"clash-linux-", "Clash"}, {"clash-darwin-", "Clash"},
        {"xray-linux-", "Xray"}, {"v2ray-linux-", "V2Ray"}, {"sing-box-", "sing-box"},
    };
    const char *base = program_basename(path);
    size_t length = strlen(base);
    for (size_t i = 0; i < sizeof release_names / sizeof release_names[0]; i++) {
        size_t prefix = strlen(release_names[i].prefix);
        if (length > prefix && prefix_equal(base, release_names[i].prefix, prefix)) {
            return release_names[i].client;
        }
    }
    return NULL;
}

#if defined(_WIN32) || defined(__APPLE__) || defined(__linux__)
static bool loopback4(uint32_t address)
{
    return address == 0 || address == htonl(INADDR_LOOPBACK);
}

static bool loopback6(const void *address)
{
    static const unsigned char wildcard[16] = {0};
    static const unsigned char loopback[16] = {[15] = 1};
    return memcmp(address, wildcard, sizeof wildcard) == 0 ||
           memcmp(address, loopback, sizeof loopback) == 0;
}
#endif

#if defined(_WIN32)
static bool as_utf8(const wchar_t *input, char *out, int capacity)
{
    return WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, input, -1, out, capacity,
                               NULL, NULL) != 0;
}

bool parent_shell(char out[PATH_CAPACITY])
{
    HANDLE parent = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)uv_os_getppid());
    if (parent == NULL) {
        return false;
    }
    wchar_t path[PATH_CAPACITY];
    DWORD capacity = PATH_CAPACITY;
    BOOL read = QueryFullProcessImageNameW(parent, 0, path, &capacity);
    CloseHandle(parent);
    return read && as_utf8(path, out, PATH_CAPACITY) && shell_name_is_known(out);
}

static void *listener_table(ULONG family)
{
    DWORD size = 0;
    GetExtendedTcpTable(NULL, &size, FALSE, family, TCP_TABLE_OWNER_PID_LISTENER, 0);
    void *buffer = NULL;
    for (int retry = 0; retry < 3 && size != 0; retry++) {
        void *larger = realloc(buffer, size);
        if (larger == NULL) {
            break;
        }
        buffer = larger;
        DWORD result = GetExtendedTcpTable(buffer, &size, FALSE, family, TCP_TABLE_OWNER_PID_LISTENER, 0);
        if (result == NO_ERROR) {
            return buffer;
        }
        if (result != ERROR_INSUFFICIENT_BUFFER) {
            break;
        }
    }
    free(buffer);
    return NULL;
}

void visit_proxy_listeners(ListenerVisitor visit, void *data)
{
    HANDLE processes = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (processes == INVALID_HANDLE_VALUE) {
        return;
    }
    const MIB_TCPTABLE_OWNER_PID *ipv4 = listener_table(AF_INET);
    const MIB_TCP6TABLE_OWNER_PID *ipv6 = listener_table(AF_INET6);
    PROCESSENTRY32W entry = {.dwSize = sizeof entry};
    for (BOOL more = Process32FirstW(processes, &entry); more; more = Process32NextW(processes, &entry)) {
        char name[PATH_CAPACITY];
        const char *client = as_utf8(entry.szExeFile, name, PATH_CAPACITY) ? proxy_process_name(name) : NULL;
        if (client == NULL) {
            continue;
        }
        for (DWORD i = 0; ipv4 != NULL && i < ipv4->dwNumEntries; i++) {
            const MIB_TCPROW_OWNER_PID *row = &ipv4->table[i];
            if (row->dwOwningPid == entry.th32ProcessID && loopback4(row->dwLocalAddr)) {
                visit(ntohs((uint16_t)row->dwLocalPort), 0, client, data);
            }
        }
        for (DWORD i = 0; ipv6 != NULL && i < ipv6->dwNumEntries; i++) {
            const MIB_TCP6ROW_OWNER_PID *row = &ipv6->table[i];
            if (row->dwOwningPid == entry.th32ProcessID && loopback6(row->ucLocalAddr)) {
                visit(ntohs((uint16_t)row->dwLocalPort), 1, client, data);
            }
        }
    }
    free((void *)ipv4);
    free((void *)ipv6);
    CloseHandle(processes);
}
#elif defined(__APPLE__)
bool parent_shell(char out[PATH_CAPACITY])
{
    return proc_pidpath(uv_os_getppid(), out, PATH_CAPACITY) > 0 && shell_name_is_known(out);
}

static void mac_listeners(int pid, const char *client, ListenerVisitor visit, void *data)
{
    int bytes = proc_pidinfo(pid, PROC_PIDLISTFDS, 0, NULL, 0);
    if (bytes <= 0 || bytes > INT_MAX - 1024) {
        return;
    }
    bytes += 1024;
    struct proc_fdinfo *descriptors = malloc((size_t)bytes);
    if (descriptors == NULL) {
        return;
    }
    int filled = proc_pidinfo(pid, PROC_PIDLISTFDS, 0, descriptors, bytes);
    size_t count = filled > 0 ? (size_t)filled / sizeof *descriptors : 0;
    for (size_t i = 0; i < count; i++) {
        if (descriptors[i].proc_fdtype != PROX_FDTYPE_SOCKET) {
            continue;
        }
        struct socket_fdinfo socket;
        if (proc_pidfdinfo(pid, descriptors[i].proc_fd, PROC_PIDFDSOCKETINFO,
                           &socket, sizeof socket) != sizeof socket ||
            socket.psi.soi_kind != SOCKINFO_TCP) {
            continue;
        }
        const struct tcp_sockinfo *tcp = &socket.psi.soi_proto.pri_tcp;
        if (tcp->tcpsi_state != TSI_S_LISTEN) {
            continue;
        }
        const struct in_sockinfo *ip = &tcp->tcpsi_ini;
        uint16_t port = ntohs((uint16_t)ip->insi_lport);
        if ((ip->insi_vflag & INI_IPV4) != 0 && loopback4(ip->insi_laddr.ina_46.i46a_addr4.s_addr)) {
            visit(port, 0, client, data);
        }
        if ((ip->insi_vflag & INI_IPV6) != 0 && loopback6(&ip->insi_laddr.ina_6)) {
            visit(port, 1, client, data);
        }
    }
    free(descriptors);
}

void visit_proxy_listeners(ListenerVisitor visit, void *data)
{
    int bytes = proc_listpids(PROC_ALL_PIDS, 0, NULL, 0);
    if (bytes <= 0 || bytes > INT_MAX - 1024) {
        return;
    }
    bytes += 1024;
    pid_t *processes = malloc((size_t)bytes);
    if (processes == NULL) {
        return;
    }
    int filled = proc_listpids(PROC_ALL_PIDS, 0, processes, bytes);
    size_t count = filled > 0 ? (size_t)filled / sizeof *processes : 0;
    for (size_t i = 0; i < count; i++) {
        char name[PATH_CAPACITY];
        if (processes[i] > 0 && proc_name(processes[i], name, sizeof name) > 0) {
            const char *client = proxy_process_name(name);
            if (client != NULL) {
                mac_listeners(processes[i], client, visit, data);
            }
        }
    }
    free(processes);
}
#elif defined(__linux__)
bool parent_shell(char out[PATH_CAPACITY])
{
    char link[64];
    snprintf(link, sizeof link, "/proc/%ld/exe", (long)uv_os_getppid());
    ssize_t length = readlink(link, out, PATH_CAPACITY - 1);
    if (length <= 0) {
        return false;
    }
    out[length] = '\0';
    return shell_name_is_known(out);
}

typedef struct {
    unsigned long long inode;
    uint16_t port;
    unsigned int family;
} LinuxListener;

static int compare_inode(const void *first, const void *second)
{
    const LinuxListener *a = first;
    const LinuxListener *b = second;
    return (a->inode > b->inode) - (a->inode < b->inode);
}

static void read_tcp_table(const char *path, unsigned int family, LinuxListener **table, size_t *count)
{
    FILE *file = fopen(path, "r");
    if (file == NULL) {
        return;
    }
    char line[512];
    size_t capacity = *count;
    while (fgets(line, sizeof line, file) != NULL) {
        char addr[33];
        unsigned int port, state;
        unsigned long long inode;
        if (sscanf(line, " %*u: %32[0-9A-Fa-f]:%x %*s %x %*s %*s %*s %*u %*u %llu",
                   addr, &port, &state, &inode) != 5 || state != 0x0a || port > 65535 || inode == 0) {
            continue;
        }
        unsigned int words[4];
        bool local = family == 0
            ? sscanf(addr, "%8x", words) == 1 && loopback4(words[0])
            : sscanf(addr, "%8x%8x%8x%8x", &words[0], &words[1], &words[2], &words[3]) == 4 &&
              loopback6(words);
        if (!local) {
            continue;
        }
        if (*count == capacity) {
            capacity = capacity == 0 ? 64 : capacity * 2;
            LinuxListener *next = realloc(*table, capacity * sizeof *next);
            if (next == NULL) {
                break;
            }
            *table = next;
        }
        (*table)[(*count)++] = (LinuxListener){inode, (uint16_t)port, family};
    }
    fclose(file);
}

static void linux_fds(const char *dir, const char *client, const LinuxListener *table, size_t count,
                      ListenerVisitor visit, void *data)
{
    DIR *fds = opendir(dir);
    if (fds == NULL) {
        return;
    }
    struct dirent *entry;
    while ((entry = readdir(fds)) != NULL) {
        char path[PATH_CAPACITY], link[80];
        int length = snprintf(path, sizeof path, "%s/%s", dir, entry->d_name);
        if (length < 0 || (size_t)length >= sizeof path) {
            continue;
        }
        ssize_t n = readlink(path, link, sizeof link - 1);
        if (n <= 0) {
            continue;
        }
        link[n] = '\0';
        LinuxListener key = {0};
        if (sscanf(link, "socket:[%llu]", &key.inode) == 1) {
            const LinuxListener *row = bsearch(&key, table, count, sizeof *table, compare_inode);
            if (row != NULL) {
                visit(row->port, row->family, client, data);
            }
        }
    }
    closedir(fds);
}

void visit_proxy_listeners(ListenerVisitor visit, void *data)
{
    DIR *processes = opendir("/proc");
    if (processes == NULL) {
        return;
    }
    LinuxListener *table = NULL;
    size_t count = 0;
    read_tcp_table("/proc/net/tcp", 0, &table, &count);
    read_tcp_table("/proc/net/tcp6", 1, &table, &count);
    if (count != 0) {
        qsort(table, count, sizeof *table, compare_inode);
        struct dirent *entry;
        while ((entry = readdir(processes)) != NULL) {
            if (strspn(entry->d_name, "0123456789") != strlen(entry->d_name)) {
                continue;
            }
            char path[PATH_CAPACITY], name[PATH_CAPACITY];
            snprintf(path, sizeof path, "/proc/%s/exe", entry->d_name);
            ssize_t length = readlink(path, name, sizeof name - 1);
            const char *client = NULL;
            if (length > 0) {
                name[length] = '\0';
                client = proxy_process_name(name);
            }
            if (client == NULL) {
                snprintf(path, sizeof path, "/proc/%s/comm", entry->d_name);
                FILE *file = fopen(path, "r");
                if (file != NULL) {
                    if (fgets(name, sizeof name, file) != NULL) {
                        name[strcspn(name, "\r\n")] = '\0';
                        client = proxy_process_name(name);
                    }
                    fclose(file);
                }
            }
            if (client != NULL) {
                snprintf(path, sizeof path, "/proc/%s/fd", entry->d_name);
                linux_fds(path, client, table, count, visit, data);
            }
        }
    }
    free(table);
    closedir(processes);
}
#else
bool parent_shell(char out[PATH_CAPACITY])
{
    (void)out;
    return false;
}

void visit_proxy_listeners(ListenerVisitor visit, void *data)
{
    (void)visit;
    (void)data;
}
#endif
