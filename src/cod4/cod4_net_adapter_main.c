/*
 * cod4_net_adapter — standalone loopback UDP runner for legacy CoD4 1.7 servers.
 * Usage: cod4_net_adapter <listen-port> <server-ip:port>
 *
 * Copyright (C) 2026 Helix-Public contributors
 * Licensed under GNU General Public License v3.0 or later.
 */
#include "cod4_net_adapter.h"
#include "helix/game/iclient_net_adapter.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET hx_sock_t;
#define HX_INVALID_SOCK INVALID_SOCKET
#define hx_close_sock closesocket
static int64_t now_ms(void) { return (int64_t)GetTickCount64(); }
static void sleep_ms(int ms) { Sleep((DWORD)ms); }
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
typedef int hx_sock_t;
#define HX_INVALID_SOCK (-1)
#define hx_close_sock close
static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
static void sleep_ms(int ms) { usleep((useconds_t)ms * 1000u); }
#endif

typedef struct RunnerCtx {
    hx_sock_t hx_sock;
    hx_sock_t sv_sock;
    struct sockaddr_in hx_peer;
    int have_hx_peer;
    struct sockaddr_in sv_addr;
} RunnerCtx;

static void set_nonblocking(hx_sock_t s) {
#if defined(_WIN32)
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
#else
    int flags = fcntl(s, F_GETFL, 0);
    if (flags >= 0) fcntl(s, F_SETFL, flags | O_NONBLOCK);
#endif
}

static void runner_send_server(void* userdata, const uint8_t* data, size_t len) {
    RunnerCtx* ctx = (RunnerCtx*)userdata;
    (void)sendto(ctx->sv_sock, (const char*)data, (int)len, 0,
                 (const struct sockaddr*)&ctx->sv_addr, sizeof(ctx->sv_addr));
}

static void runner_send_helix(void* userdata, const uint8_t* data, size_t len) {
    RunnerCtx* ctx = (RunnerCtx*)userdata;
    if (!ctx->have_hx_peer) return;
    (void)sendto(ctx->hx_sock, (const char*)data, (int)len, 0,
                 (const struct sockaddr*)&ctx->hx_peer, sizeof(ctx->hx_peer));
}

static int parse_ipv4_port(const char* s, struct sockaddr_in* out) {
    char ip[64];
    const char* colon = strchr(s, ':');
    int port;
    if (!colon || (size_t)(colon - s) >= sizeof(ip)) return 0;
    memcpy(ip, s, (size_t)(colon - s));
    ip[colon - s] = '\0';
    port = atoi(colon + 1);
    if (port <= 0 || port > 65535) return 0;
    memset(out, 0, sizeof(*out));
    out->sin_family = AF_INET;
    out->sin_port = htons((uint16_t)port);
    return inet_pton(AF_INET, ip, &out->sin_addr) == 1;
}

int main(int argc, char** argv) {
    RunnerCtx ctx;
    Cod4NetAdapter ad;
    struct sockaddr_in bind_addr;
    int listen_port;
    uint8_t buf[2048];

    if (argc < 3) {
        fprintf(stderr, "Usage: %s <listen-port> <server-ipv4:port>\n", argv[0]);
        return 1;
    }
    listen_port = atoi(argv[1]);
    if (listen_port <= 0 || listen_port > 65535) {
        fprintf(stderr, "Invalid listen port: %s\n", argv[1]);
        return 1;
    }

#if defined(_WIN32)
    {
        WSADATA wsa;
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 1;
    }
#endif
    memset(&ctx, 0, sizeof(ctx));
    if (!parse_ipv4_port(argv[2], &ctx.sv_addr)) {
        fprintf(stderr, "Invalid server endpoint: %s\n", argv[2]);
        return 1;
    }

    ctx.hx_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    ctx.sv_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (ctx.hx_sock == HX_INVALID_SOCK || ctx.sv_sock == HX_INVALID_SOCK) {
        fprintf(stderr, "Failed to open UDP sockets\n");
        return 1;
    }
    memset(&bind_addr, 0, sizeof(bind_addr));
    bind_addr.sin_family = AF_INET;
    bind_addr.sin_port = htons((uint16_t)listen_port);
    inet_pton(AF_INET, "127.0.0.1", &bind_addr.sin_addr);
    if (bind(ctx.hx_sock, (const struct sockaddr*)&bind_addr, sizeof(bind_addr)) != 0) {
        fprintf(stderr, "Failed to bind 127.0.0.1:%d\n", listen_port);
        return 1;
    }
    set_nonblocking(ctx.hx_sock);
    set_nonblocking(ctx.sv_sock);

    if (!cod4_adapter_init(&ad, (uint16_t)(listen_port ^ 0x4c48u),
                           runner_send_server, runner_send_helix, &ctx)) {
        fprintf(stderr, "Failed to initialize CoD4 adapter\n");
        return 1;
    }
    fprintf(stderr, "CoD4 1.7 HXNET1 adapter listening on 127.0.0.1:%d -> %s\n",
            listen_port, argv[2]);

    for (;;) {
        int64_t t = now_ms();
        for (;;) {
            struct sockaddr_in from;
            socklen_t from_len = sizeof(from);
            int n = recvfrom(ctx.hx_sock, (char*)buf, sizeof(buf) - 1, 0,
                             (struct sockaddr*)&from, &from_len);
            if (n <= 0) break;
            if (from.sin_addr.s_addr == htonl(INADDR_LOOPBACK)) {
                ctx.hx_peer = from;
                ctx.have_hx_peer = 1;
                (void)cod4_adapter_on_helix_packet(&ad, (const char*)buf, (size_t)n, t);
            }
        }
        for (;;) {
            struct sockaddr_in from;
            socklen_t from_len = sizeof(from);
            int n = recvfrom(ctx.sv_sock, (char*)buf, sizeof(buf), 0,
                             (struct sockaddr*)&from, &from_len);
            if (n <= 0) break;
            if (from.sin_addr.s_addr == ctx.sv_addr.sin_addr.s_addr &&
                from.sin_port == ctx.sv_addr.sin_port) {
                cod4_adapter_on_server_packet(&ad, buf, (size_t)n, t);
            }
        }
        cod4_adapter_tick(&ad, t);
        sleep_ms(5);
    }

    cod4_adapter_free(&ad);
    hx_close_sock(ctx.hx_sock);
    hx_close_sock(ctx.sv_sock);
    return 0;
}
