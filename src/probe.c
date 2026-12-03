#include "proxy.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <uv.h>

enum { PROBE_TIMEOUT_MS = 450 };
static char http_request[] =
    "CONNECT 127.0.0.1:443 HTTP/1.1\r\nHost: 127.0.0.1:443\r\nConnection: close\r\n\r\n";
static char socks_request[] = {5, 2, 0, 2};

typedef struct {
    uv_tcp_t socket;
    uv_connect_t connect;
    uv_write_t write;
    unsigned char *result;
    unsigned char protocol;
    size_t used;
    char response[1024];
} Probe;

typedef struct {
    uv_timer_t timer;
    Probe *probes;
    size_t count;
    size_t pending;
} Scan;

static void finish(Probe *probe)
{
    if (uv_is_closing((uv_handle_t *)&probe->socket)) {
        return;
    }
    Scan *scan = probe->socket.loop->data;
    uv_close((uv_handle_t *)&probe->socket, NULL);
    if (--scan->pending == 0 && !uv_is_closing((uv_handle_t *)&scan->timer)) {
        uv_close((uv_handle_t *)&scan->timer, NULL);
    }
}

static void timed_out(uv_timer_t *timer)
{
    Scan *scan = timer->loop->data;
    for (size_t i = 0; i < scan->count; i++) {
        if (scan->probes[i].result != NULL) {
            finish(&scan->probes[i]);
        }
    }
}

static void allocate(uv_handle_t *handle, size_t suggested, uv_buf_t *buffer)
{
    (void)suggested;
    Probe *probe = handle->data;
    *buffer = uv_buf_init(probe->response + probe->used,
                          (unsigned int)(sizeof probe->response - probe->used - 1));
}

static bool proxy_header(const char *line, const char *end)
{
    const char *const names[] = {"proxy-agent:", "proxy-authenticate:", "proxy-status:", "x-squid-error:"};
    while (line != NULL && line < end) {
        line++;
        for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
            size_t length = strlen(names[i]);
            if ((size_t)(end - line) < length) {
                continue;
            }
            size_t ch = 0;
            while (ch < length && tolower((unsigned char)line[ch]) == names[i][ch]) {
                ch++;
            }
            if (ch == length) {
                return true;
            }
        }
        line = strchr(line, '\n');
    }
    return false;
}

static void received(uv_stream_t *stream, ssize_t count, const uv_buf_t *buffer)
{
    (void)buffer;
    Probe *probe = stream->data;
    if (count <= 0) {
        if (count < 0) {
            finish(probe);
        }
        return;
    }
    probe->used += (size_t)count;
    probe->response[probe->used] = '\0';
    bool complete;
    bool matched = false;
    if (probe->protocol == FOUND_SOCKS) {
        complete = probe->used >= 2;
        unsigned char method = (unsigned char)probe->response[1];
        matched = complete && probe->response[0] == 5 &&
                  (method == 0 || method == 2 || method == 255);
    } else {
        const char *reply = probe->response;
        const char *line = strchr(reply, '\n');
        complete = false;
        if (line != NULL) {
            if (line - reply < 12 ||
                (strncmp(reply, "HTTP/1.1 ", 9) != 0 && strncmp(reply, "HTTP/1.0 ", 9) != 0) ||
                (reply[12] != ' ' && reply[12] != '\r' && reply[12] != '\n')) {
                finish(probe);
                return;
            }
            /* Some proxies deny local CONNECT despite exposing a working listener. */
            matched = strncmp(reply + 9, "200", 3) == 0 || strncmp(reply + 9, "407", 3) == 0 ||
                      strncmp(reply + 9, "502", 3) == 0 || strncmp(reply + 9, "503", 3) == 0 ||
                      strncmp(reply + 9, "504", 3) == 0;
            const char *end = strstr(reply, "\r\n\r\n");
            if (end == NULL) {
                end = strstr(reply, "\n\n");
            }
            matched = matched || proxy_header(line, end == NULL ? reply + probe->used : end);
            complete = matched || end != NULL;
        }
    }
    if (matched) {
        *probe->result |= probe->protocol;
    }
    if (complete || probe->used == sizeof probe->response - 1) {
        finish(probe);
    }
}

static void written(uv_write_t *request, int status)
{
    Probe *probe = request->data;
    if (status < 0 || uv_read_start((uv_stream_t *)&probe->socket, allocate, received) != 0) {
        finish(probe);
    }
}

static void connected(uv_connect_t *request, int status)
{
    Probe *probe = request->data;
    uv_buf_t message = probe->protocol == FOUND_HTTP
        ? uv_buf_init(http_request, sizeof http_request - 1)
        : uv_buf_init(socks_request, sizeof socks_request);
    if (status < 0 || uv_write(&probe->write, (uv_stream_t *)&probe->socket,
                               &message, 1, written) != 0) {
        finish(probe);
    }
}

bool probe_loopback(const uint16_t ports[], size_t count, unsigned char results[][2])
{
    uv_loop_t loop;
    Scan scan = {.count = count * 4};
    scan.probes = calloc(scan.count, sizeof *scan.probes);
    if (scan.probes == NULL) {
        return false;
    }
    if (uv_loop_init(&loop) != 0) {
        free(scan.probes);
        return false;
    }
    loop.data = &scan;
    if (uv_timer_init(&loop, &scan.timer) != 0) {
        uv_loop_close(&loop);
        free(scan.probes);
        return false;
    }
    if (uv_timer_start(&scan.timer, timed_out, PROBE_TIMEOUT_MS, 0) != 0) {
        uv_close((uv_handle_t *)&scan.timer, NULL);
        uv_run(&loop, UV_RUN_DEFAULT);
        uv_loop_close(&loop);
        free(scan.probes);
        return false;
    }

    /* Keep the timer alive while immediate connect failures are being registered. */
    scan.pending = 1;
    for (size_t port = 0; port < count; port++) {
        struct sockaddr_in ipv4;
        struct sockaddr_in6 ipv6;
        uv_ip4_addr("127.0.0.1", ports[port], &ipv4);
        uv_ip6_addr("::1", ports[port], &ipv6);
        const struct sockaddr *addresses[] = {
            (const struct sockaddr *)&ipv4, (const struct sockaddr *)&ipv6,
        };
        for (size_t family = 0; family < 2; family++) {
            for (size_t protocol = 0; protocol < 2; protocol++) {
                Probe *p = &scan.probes[port * 4 + family * 2 + protocol];
                if (uv_tcp_init(&loop, &p->socket) != 0) {
                    continue;
                }
                p->socket.data = p->connect.data = p->write.data = p;
                p->result = &results[port][family];
                p->protocol = protocol == 0 ? FOUND_HTTP : FOUND_SOCKS;
                scan.pending++;
                if (uv_tcp_connect(&p->connect, &p->socket, addresses[family], connected) != 0) {
                    finish(p);
                }
            }
        }
    }
    if (--scan.pending == 0) {
        uv_close((uv_handle_t *)&scan.timer, NULL);
    }
    uv_run(&loop, UV_RUN_DEFAULT);
    uv_loop_close(&loop);
    free(scan.probes);
    return true;
}
