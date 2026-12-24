/*
 * cod4_net_adapter — HXNET1 loopback protocol adapter for legacy CoD4 1.7 servers.
 *
 * Bridges Helix Runtime (--net-adapter 127.0.0.1:PORT) to a stock CoD4 1.7
 * (protocol 6) UDP server without exposing any engine internals.
 *
 * Copyright (C) 2026 Helix-Public contributors
 * Licensed under GNU General Public License v3.0 or later.
 */
#ifndef COD4_NET_ADAPTER_H
#define COD4_NET_ADAPTER_H

#include "cod4_net_proto.h"

#include <stddef.h>
#include <stdint.h>

typedef enum Cod4AdapterState {
    COD4_ADAPTER_IDLE = 0,
    COD4_ADAPTER_CHALLENGING,
    COD4_ADAPTER_CONNECTING,
    COD4_ADAPTER_SENDING_STATS,
    COD4_ADAPTER_WAIT_GAMESTATE,
    COD4_ADAPTER_ACTIVE
} Cod4AdapterState;

typedef void (*Cod4SendFn)(void* userdata, const uint8_t* data, size_t len);

typedef struct Cod4NetAdapter {
    Cod4AdapterState state;
    uint64_t hx_session;
    char player_name[64];
    char target_addr[64];
    uint16_t qport;
    int32_t challenge;
    uint8_t stats[COD4_STATS_BYTES];
    uint8_t stat_mask;
    int64_t stat_sent_ms[COD4_STAT_PACKETS];
    int64_t last_oob_ms;
    int64_t last_move_ms;
    int64_t now_ms;

    Cod4Netchan netchan;
    Cod4ClientStateMachine client;
    int32_t msg_ack;
    int32_t last_rel_seq;
    int32_t reliable_sent_ack;

    /* Pending reliable client commands ring */
    int32_t pending_cmd_seqs[COD4_NET_RELIABLE_RING];
    char pending_cmd_texts[COD4_NET_RELIABLE_RING][COD4_NET_MAX_CMD];
    int pending_cmd_head;
    int pending_cmd_tail;

    /* Latest HXNET1 INPUT state */
    int have_input;
    float input_pitch;
    float input_yaw;
    int8_t input_forward;
    int8_t input_right;
    int8_t input_up;
    uint32_t input_actions;
    int32_t cmd_time;
    uint64_t fire_seq;
    int last_ps_event_seq;
    int32_t snap_seq_out;

    Cod4SendFn send_server;
    Cod4SendFn send_helix;
    void* send_userdata;
} Cod4NetAdapter;

int cod4_adapter_init(Cod4NetAdapter* ad, uint16_t qport,
                      Cod4SendFn send_server, Cod4SendFn send_helix, void* userdata);
void cod4_adapter_free(Cod4NetAdapter* ad);

/* Feed an incoming HXNET1 datagram from Helix Runtime. Returns 1 if accepted. */
int cod4_adapter_on_helix_packet(Cod4NetAdapter* ad, const char* data, size_t len, int64_t now_ms);

/* Feed an incoming UDP datagram from the CoD4 1.7 server. */
void cod4_adapter_on_server_packet(Cod4NetAdapter* ad, const uint8_t* data, size_t len, int64_t now_ms);

/* Periodic tick (handles OOB retries, stats packets, and outgoing clc_move). */
void cod4_adapter_tick(Cod4NetAdapter* ad, int64_t now_ms);

/* Queue a reliable CoD4 client command (e.g. "cp @ ...", "say ...", "mr ..."). */
void cod4_adapter_queue_cmd(Cod4NetAdapter* ad, const char* cmd);

#endif
