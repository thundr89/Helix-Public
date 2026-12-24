/*
 * cod4_net_adapter — HXNET1 <-> CoD4 1.7 protocol bridge implementation.
 *
 * Copyright (C) 2026 Helix-Public contributors
 * Licensed under GNU General Public License v3.0 or later.
 */
#include "cod4_net_adapter.h"
#include "helix/game/iclient_net_adapter.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* md5("vcodprobe") — matches janost/vcod KEY_HASH for keyless servers */
static const char kDefaultKeyHash[] = "97c8407fc937bc7c1eddecf36de89e75";
static const char kDefaultUserinfo[] =
    "\\cg_predictItems\\1\\cl_punkbuster\\0\\cl_anonymous\\0\\color\\4"
    "\\head\\default\\model\\multi\\snaps\\20\\rate\\25000";

static void emit_hx(Cod4NetAdapter* ad, const char* body) {
    char pkt[HX_CLIENT_ADAPTER_MAX_PACKET + 1];
    int n;
    if (!ad || !ad->send_helix || ad->hx_session == 0 || !body) return;
    n = snprintf(pkt, sizeof(pkt), "%s %llu %s",
                 HX_CLIENT_ADAPTER_MARKER,
                 (unsigned long long)ad->hx_session,
                 body);
    if (n > 0 && n <= HX_CLIENT_ADAPTER_MAX_PACKET) {
        ad->send_helix(ad->send_userdata, (const uint8_t*)pkt, (size_t)n);
    }
}

static void send_server_oob(Cod4NetAdapter* ad, const char* text) {
    uint8_t buf[COD4_NET_MAX_PACKET];
    size_t n;
    if (!ad || !ad->send_server || !text) return;
    n = strlen(text);
    if (n + 4u > sizeof(buf)) return;
    buf[0] = buf[1] = buf[2] = buf[3] = 0xffu;
    memcpy(buf + 4, text, n);
    ad->send_server(ad->send_userdata, buf, n + 4u);
}

static void sanitize_token(const char* src, char* dst, size_t cap, const char* fallback) {
    size_t i = 0;
    if (src && *src) {
        while (src[i] && i + 1 < cap) {
            unsigned char c = (unsigned char)src[i];
            if (isalnum(c) || c == '_' || c == '-') dst[i] = (char)c;
            else dst[i] = '_';
            i++;
        }
    }
    dst[i] = '\0';
    if (i == 0 && fallback) {
        snprintf(dst, cap, "%s", fallback);
    }
}

void cod4_adapter_queue_cmd(Cod4NetAdapter* ad, const char* cmd) {
    int slot;
    if (!ad || !cmd || !*cmd) return;
    if (ad->pending_cmd_tail - ad->pending_cmd_head >= COD4_NET_RELIABLE_RING) return;
    ad->last_rel_seq++;
    slot = ad->pending_cmd_tail & (COD4_NET_RELIABLE_RING - 1);
    ad->pending_cmd_seqs[slot] = ad->last_rel_seq;
    snprintf(ad->pending_cmd_texts[slot], COD4_NET_MAX_CMD, "%s", cmd);
    ad->pending_cmd_tail++;
    cod4_netchan_store_reliable(&ad->netchan, ad->last_rel_seq, cmd);
}

static void on_gamestate_cb(void* userdata) {
    Cod4NetAdapter* ad = (Cod4NetAdapter*)userdata;
    char map[64], mode[64], body[256], cp_cmd[64];
    sanitize_token(ad->client.map_name, map, sizeof(map), "mp_killhouse");
    sanitize_token(ad->client.gametype, mode, sizeof(mode), "dm");
    ad->state = COD4_ADAPTER_ACTIVE;
    ad->snap_seq_out = 0;
    ad->last_ps_event_seq = 0;
    snprintf(cp_cmd, sizeof(cp_cmd), "cp @ %d", (int)ad->client.checksum_feed);
    cod4_adapter_queue_cmd(ad, cp_cmd);
    snprintf(body, sizeof(body), "READY %d %s %s", (int)ad->client.client_num, map, mode);
    emit_hx(ad, body);
}

static void on_server_cmd_cb(void* userdata, int32_t seq, const char* text) {
    Cod4NetAdapter* ad = (Cod4NetAdapter*)userdata;
    char msg[600];
    cod4_netchan_store_server_cmd(&ad->netchan, seq, text);
    if (!text || !*text) return;
    /* Translate common CoD4 server commands to HXNET1 events */
    if ((text[0] == 'e' || text[0] == 'f' || text[0] == 'g' || text[0] == 'h') && text[1] == ' ') {
        const char* p = text + 2;
        if (*p == '"') p++;
        snprintf(msg, sizeof(msg), "PRINT %s", p);
        {
            size_t n = strlen(msg);
            while (n > 6 && (msg[n - 1] == '"' || msg[n - 1] == '\n' || msg[n - 1] == '\r')) {
                msg[--n] = '\0';
            }
        }
        emit_hx(ad, msg);
    } else if (strncmp(text, "t ", 2) == 0) {
        /* Open script menu: "t <menu_index>" */
        int idx = atoi(text + 2);
        int cs_idx = COD4_CS_MENUS_START + idx;
        if (cs_idx >= 0 && cs_idx < COD4_MAX_CONFIGSTRINGS && ad->client.configstrings[cs_idx]) {
            char mname[64];
            sanitize_token(ad->client.configstrings[cs_idx], mname, sizeof(mname), "");
            if (mname[0]) {
                snprintf(msg, sizeof(msg), "MENU %s", mname);
                emit_hx(ad, msg);
            }
        }
    }
}

static void emit_snapshot_entities(Cod4NetAdapter* ad, const Cod4Snapshot* snap, int32_t out_seq) {
    char pkt[HX_CLIENT_ADAPTER_MAX_PACKET];
    int i, chunk_count = 0, sent_any = 0;
    size_t pos = 0;

    for (i = 0; i < snap->entity_count; ++i) {
        const Cod4EntityState* es = &snap->entities[i];
        uint32_t etype = es->words[1];
        char kind = 0;
        int model_or_client = 0;
        int health = 100;
        int body = 0;
        float org[3], ang[3], vel[3];
        char entry[192];
        int en;

        if (etype == COD4_ET_PLAYER) {
            int cnum = cod4_es_get_client_num(es);
            uint32_t ef = cod4_es_get_eflags(es);
            if (cnum == ad->client.client_num) continue;
            if (cnum < 0 || cnum >= 64) continue;
            kind = 'P';
            model_or_client = cnum;
            body = (ef & COD4_EF_PRONE) ? 3 : ((ef & COD4_EF_CROUCH) ? 2 : 1);
            health = 100;
        } else if (etype == COD4_ET_MISSILE) {
            kind = 'R';
            model_or_client = (int)es->words[196 / 4];
            health = 1;
        } else if (etype == COD4_ET_ITEM) {
            kind = 'I';
            model_or_client = (int)es->words[136 / 4];
            health = 1;
        } else {
            continue;
        }

        cod4_es_get_origin(es, org);
        cod4_es_get_angles(es, ang);
        cod4_es_get_velocity(es, vel);
        en = snprintf(entry, sizeof(entry),
                      " %u %c %d %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f %d %d %u %u",
                      (unsigned)es->words[0], kind, model_or_client,
                      org[0], org[1], org[2],
                      ang[0], ang[1], ang[2],
                      vel[0], vel[1], vel[2],
                      health, body, (unsigned)cod4_es_get_eflags(es), (unsigned)es->words[160 / 4]);
        if (en <= 0 || (size_t)en >= sizeof(entry)) continue;

        if (chunk_count > 0 && pos + (size_t)en + 64u > HX_CLIENT_ADAPTER_MAX_PACKET) {
            char header[64];
            char full[HX_CLIENT_ADAPTER_MAX_PACKET];
            snprintf(header, sizeof(header), "ENT %d %d %d", (int)out_seq, sent_any ? 0 : 1, chunk_count);
            snprintf(full, sizeof(full), "%s%s", header, pkt);
            emit_hx(ad, full);
            sent_any = 1;
            chunk_count = 0;
            pos = 0;
        }
        memcpy(pkt + pos, entry, (size_t)en);
        pos += (size_t)en;
        pkt[pos] = '\0';
        chunk_count++;
    }
    if (chunk_count > 0) {
        char header[64];
        char full[HX_CLIENT_ADAPTER_MAX_PACKET];
        snprintf(header, sizeof(header), "ENT %d %d %d", (int)out_seq, sent_any ? 0 : 1, chunk_count);
        snprintf(full, sizeof(full), "%s%s", header, pkt);
        emit_hx(ad, full);
    }
}

static void on_snapshot_cb(void* userdata, const Cod4Snapshot* snap) {
    Cod4NetAdapter* ad = (Cod4NetAdapter*)userdata;
    float org[3], vel[3], ang[3], vh, ads;
    int health, pm_type, spectating, ev_seq;
    char body[512];

    ad->snap_seq_out++;
    emit_snapshot_entities(ad, snap, ad->snap_seq_out);

    cod4_ps_get_origin(&snap->ps, org);
    cod4_ps_get_velocity(&snap->ps, vel);
    cod4_ps_get_viewangles(&snap->ps, ang);
    vh = cod4_ps_get_viewheight(&snap->ps);
    ads = cod4_ps_get_ads(&snap->ps);
    health = cod4_ps_get_health(&snap->ps);
    pm_type = cod4_ps_get_pm_type(&snap->ps);
    spectating = (pm_type == COD4_PM_SPECTATOR || pm_type == COD4_PM_INTERMISSION) ? 1 : 0;
    ev_seq = cod4_ps_get_event_seq(&snap->ps);
    if (ev_seq != ad->last_ps_event_seq) {
        ad->last_ps_event_seq = ev_seq;
        /* Event 26 is EV_FIRE_WEAPON in CoD4 */
        if ((snap->ps.words[184 / 4] & 0xffu) == 26u ||
            (snap->ps.words[188 / 4] & 0xffu) == 26u) {
            ad->fire_seq++;
        }
    }

    snprintf(body, sizeof(body),
             "SNAP %d %d %d %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %d %d "
             "- - - - - 0 0 30 90 %llu %.3f 0 0 0",
             (int)ad->snap_seq_out,
             (int)snap->server_time,
             (int)snap->ps.words[0],
             org[0], org[1], org[2],
             vel[0], vel[1], vel[2],
             ang[0], ang[1], ang[2],
             vh, health, spectating,
             (unsigned long long)ad->fire_seq,
             ads);
    emit_hx(ad, body);
}

int cod4_adapter_init(Cod4NetAdapter* ad, uint16_t qport,
                      Cod4SendFn send_server, Cod4SendFn send_helix, void* userdata) {
    memset(ad, 0, sizeof(*ad));
    ad->qport = qport ? qport : 0x1234;
    ad->send_server = send_server;
    ad->send_helix = send_helix;
    ad->send_userdata = userdata;
    cod4_stats_init_fresh(ad->stats);
    if (!cod4_client_init(&ad->client)) return 0;
    ad->client.on_gamestate = on_gamestate_cb;
    ad->client.on_server_cmd = on_server_cmd_cb;
    ad->client.on_snapshot = on_snapshot_cb;
    ad->client.cb_userdata = ad;
    return 1;
}

void cod4_adapter_free(Cod4NetAdapter* ad) {
    if (!ad) return;
    cod4_netchan_free(&ad->netchan);
    cod4_client_free(&ad->client);
}

static void send_challenge_request(Cod4NetAdapter* ad) {
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "getchallenge 0 \"%s\"", kDefaultKeyHash);
    send_server_oob(ad, cmd);
    ad->last_oob_ms = ad->now_ms;
}

static void send_connect_request(Cod4NetAdapter* ad) {
    char cmd[512];
    snprintf(cmd, sizeof(cmd),
             "connect \"%s\\name\\%s\\protocol\\6\\challenge\\%d\\qport\\%u\"",
             kDefaultUserinfo,
             ad->player_name[0] ? ad->player_name : "HelixPlayer",
             (int)ad->challenge,
             (unsigned)ad->qport);
    send_server_oob(ad, cmd);
    ad->last_oob_ms = ad->now_ms;
}

static void send_next_stat_packet(Cod4NetAdapter* ad) {
    int i, pick = -1;
    int64_t oldest = ad->now_ms + 1;
    for (i = 0; i < COD4_STAT_PACKETS; ++i) {
        if ((ad->stat_mask & (1u << i)) == 0) continue;
        if (ad->stat_sent_ms[i] == 0) {
            pick = i;
            break;
        }
        if (ad->now_ms - ad->stat_sent_ms[i] >= 100 && ad->stat_sent_ms[i] < oldest) {
            oldest = ad->stat_sent_ms[i];
            pick = i;
        }
    }
    if (pick >= 0) {
        uint8_t pkt[COD4_NET_MAX_PACKET];
        size_t n = cod4_stats_build_oob_packet(ad->stats, ad->qport, pick, pkt, sizeof(pkt));
        if (n > 0 && ad->send_server) {
            ad->send_server(ad->send_userdata, pkt, n);
            ad->stat_sent_ms[pick] = ad->now_ms ? ad->now_ms : 1;
        }
    }
}

static void send_move_packet(Cod4NetAdapter* ad) {
    int32_t seqs[16];
    const char* texts[16];
    int cmd_count = 0;
    int idx;
    Cod4UserCmd ucmd;
    uint8_t ops[COD4_NET_MAX_PACKET];
    uint8_t pkt[COD4_NET_MAX_PACKET];
    size_t ops_len, pkt_len;
    float pred_org[3] = {0, 0, 0};
    float delta_ang[3] = {0, 0, 0};
    const char* key_cmd;

    /* Drop acknowledged pending commands */
    while (ad->pending_cmd_head < ad->pending_cmd_tail) {
        int slot = ad->pending_cmd_head & (COD4_NET_RELIABLE_RING - 1);
        if (ad->pending_cmd_seqs[slot] <= ad->reliable_sent_ack) {
            ad->pending_cmd_head++;
        } else {
            break;
        }
    }
    for (idx = ad->pending_cmd_head; idx < ad->pending_cmd_tail && cmd_count < 16; ++idx) {
        int slot = idx & (COD4_NET_RELIABLE_RING - 1);
        seqs[cmd_count] = ad->pending_cmd_seqs[slot];
        texts[cmd_count] = ad->pending_cmd_texts[slot];
        cmd_count++;
    }

    memset(&ucmd, 0, sizeof(ucmd));
    if (ad->client.have_snap && ad->client.last_snap_slot >= 0) {
        const Cod4Snapshot* last = &ad->client.snap_ring[ad->client.last_snap_slot];
        cod4_ps_get_origin(&last->ps, pred_org);
        cod4_ps_get_delta_angles(&last->ps, delta_ang);
        ucmd.weapon = (uint8_t)cod4_ps_get_weapon(&last->ps);
        ucmd.offhand = (uint8_t)cod4_ps_get_offhand(&last->ps);
        if (ad->cmd_time < last->server_time) ad->cmd_time = last->server_time;
    }
    ad->cmd_time += 20;
    ucmd.server_time = ad->cmd_time;
    ucmd.forwardmove = ad->input_forward;
    ucmd.rightmove = ad->input_right;
    {
        double p = ((double)ad->input_pitch - (double)delta_ang[0]) * (65536.0 / 360.0) + 0.5;
        double y = ((double)ad->input_yaw - (double)delta_ang[1]) * (65536.0 / 360.0) + 0.5;
        ucmd.angles[0] = (uint16_t)(int32_t)p;
        ucmd.angles[1] = (uint16_t)(int32_t)y;
    }
    if (ad->input_actions & HX_CLIENT_ADAPTER_ATTACK) ucmd.buttons |= COD4_BTN_ATTACK;
    if (ad->input_actions & HX_CLIENT_ADAPTER_JUMP) ucmd.buttons |= COD4_BTN_JUMP;
    if (ad->input_actions & HX_CLIENT_ADAPTER_CROUCH) ucmd.buttons |= COD4_BTN_CROUCH;
    if (ad->input_actions & HX_CLIENT_ADAPTER_USE) ucmd.buttons |= COD4_BTN_USE;
    if (ad->input_actions & HX_CLIENT_ADAPTER_RELOAD) ucmd.buttons |= COD4_BTN_RELOAD;
    if (ad->input_actions & HX_CLIENT_ADAPTER_ADS) ucmd.buttons |= COD4_BTN_ADS;
    if (ad->input_actions & HX_CLIENT_ADAPTER_GRENADE) ucmd.buttons |= COD4_BTN_FRAG;

    key_cmd = ad->netchan.server_cmds[ad->client.server_command_seq & (COD4_NET_RELIABLE_RING - 1)];
    ops_len = cod4_build_client_ops(&ad->client, ad->msg_ack, key_cmd,
                                    seqs, texts, cmd_count,
                                    ad->state == COD4_ADAPTER_ACTIVE ? &ucmd : NULL,
                                    ad->state == COD4_ADAPTER_ACTIVE ? 1 : 0,
                                    0, pred_org, ad->cmd_time,
                                    ops, sizeof(ops));
    if (ops_len == 0) return;
    pkt_len = cod4_netchan_build_out(&ad->netchan, &ad->client.huff,
                                     ad->client.server_id, ad->msg_ack,
                                     ad->client.server_command_seq,
                                     ops, ops_len, pkt, sizeof(pkt));
    if (pkt_len > 0 && ad->send_server) {
        ad->send_server(ad->send_userdata, pkt, pkt_len);
        ad->last_move_ms = ad->now_ms;
    }
}

int cod4_adapter_on_helix_packet(Cod4NetAdapter* ad, const char* data, size_t len, int64_t now_ms) {
    char buf[HX_CLIENT_ADAPTER_MAX_PACKET + 1];
    unsigned long long sess = 0;
    char marker[16] = {0}, kind[16] = {0};
    int consumed = 0;

    if (!ad || !data || len == 0 || len > HX_CLIENT_ADAPTER_MAX_PACKET) return 0;
    memcpy(buf, data, len);
    buf[len] = '\0';
    ad->now_ms = now_ms;

    if (sscanf(buf, "%15s %llu %15s%n", marker, &sess, kind, &consumed) < 3) return 0;
    if (strcmp(marker, HX_CLIENT_ADAPTER_MARKER) != 0 || sess == 0) return 0;

    if (strcmp(kind, "OPEN") == 0) {
        char target[64] = {0};
        const char* rest = buf + consumed;
        int tcons = 0;
        while (*rest == ' ') rest++;
        if (sscanf(rest, "%63s%n", target, &tcons) < 1) return 0;
        rest += tcons;
        while (*rest == ' ') rest++;
        if (ad->hx_session != (uint64_t)sess || ad->state == COD4_ADAPTER_IDLE) {
            ad->hx_session = (uint64_t)sess;
            snprintf(ad->target_addr, sizeof(ad->target_addr), "%s", target);
            snprintf(ad->player_name, sizeof(ad->player_name), "%s", *rest ? rest : "HelixPlayer");
            ad->state = COD4_ADAPTER_CHALLENGING;
            ad->challenge = 0;
            ad->msg_ack = 0;
            ad->last_rel_seq = 0;
            ad->reliable_sent_ack = 0;
            ad->pending_cmd_head = ad->pending_cmd_tail = 0;
            cod4_client_reset_gamestate(&ad->client);
            send_challenge_request(ad);
        }
        return 1;
    }

    if ((uint64_t)sess != ad->hx_session) return 0;

    if (strcmp(kind, "INPUT") == 0) {
        float pitch = 0, yaw = 0;
        int fwd = 0, right = 0, up = 0;
        unsigned actions = 0;
        if (sscanf(buf + consumed, "%f %f %d %d %d %u",
                   &pitch, &yaw, &fwd, &right, &up, &actions) == 6) {
            ad->have_input = 1;
            ad->input_pitch = pitch;
            ad->input_yaw = yaw;
            ad->input_forward = (int8_t)(fwd > 127 ? 127 : (fwd < -127 ? -127 : fwd));
            ad->input_right = (int8_t)(right > 127 ? 127 : (right < -127 ? -127 : right));
            ad->input_up = (int8_t)(up > 127 ? 127 : (up < -127 ? -127 : up));
            ad->input_actions = actions;
        }
        return 1;
    }

    if (strcmp(kind, "TEXT") == 0) {
        const char* rest = buf + consumed;
        while (*rest == ' ') rest++;
        if (*rest) cod4_adapter_queue_cmd(ad, rest);
        return 1;
    }

    if (strcmp(kind, "CLOSE") == 0) {
        if (ad->state != COD4_ADAPTER_IDLE) {
            cod4_adapter_queue_cmd(ad, "disconnect");
            send_move_packet(ad);
        }
        ad->state = COD4_ADAPTER_IDLE;
        ad->hx_session = 0;
        return 1;
    }
    return 0;
}

void cod4_adapter_on_server_packet(Cod4NetAdapter* ad, const uint8_t* data, size_t len, int64_t now_ms) {
    if (!ad || !data || len < 4) return;
    ad->now_ms = now_ms;

    /* Out-of-band packet */
    if (data[0] == 0xffu && data[1] == 0xffu && data[2] == 0xffu && data[3] == 0xffu) {
        char text[1400];
        size_t n = len - 4u;
        if (n >= sizeof(text)) n = sizeof(text) - 1;
        memcpy(text, data + 4, n);
        text[n] = '\0';

        if (strncmp(text, "challengeResponse", 17) == 0 && ad->state == COD4_ADAPTER_CHALLENGING) {
            ad->challenge = atoi(text + 18);
            ad->state = COD4_ADAPTER_CONNECTING;
            send_connect_request(ad);
        } else if (strncmp(text, "connectResponse", 15) == 0 && ad->state == COD4_ADAPTER_CONNECTING) {
            cod4_netchan_init(&ad->netchan, ad->qport, ad->challenge);
            ad->state = COD4_ADAPTER_SENDING_STATS;
            ad->stat_mask = (uint8_t)((1u << COD4_STAT_PACKETS) - 1u);
            memset(ad->stat_sent_ms, 0, sizeof(ad->stat_sent_ms));
            send_next_stat_packet(ad);
        } else if (strncmp(text, "statResponse", 12) == 0 && ad->state == COD4_ADAPTER_SENDING_STATS) {
            int mask = atoi(text + 13);
            ad->stat_mask = (uint8_t)(mask & 0x7f);
            if (ad->stat_mask == 0) {
                ad->state = COD4_ADAPTER_WAIT_GAMESTATE;
                send_move_packet(ad);
            } else {
                send_next_stat_packet(ad);
            }
        } else if (strncmp(text, "disconnect", 10) == 0) {
            emit_hx(ad, "DROP Disconnected by CoD4 server");
            ad->state = COD4_ADAPTER_IDLE;
        } else if (strncmp(text, "error", 5) == 0) {
            char drop[256];
            snprintf(drop, sizeof(drop), "DROP %s", text + 6);
            emit_hx(ad, drop);
            ad->state = COD4_ADAPTER_IDLE;
        } else if (strncmp(text, "print", 5) == 0) {
            char pmsg[512];
            const char* p = text + 5;
            while (*p == ' ' || *p == '\n') p++;
            if (*p) {
                snprintf(pmsg, sizeof(pmsg), "PRINT %s", p);
                emit_hx(ad, pmsg);
            }
        }
        return;
    }

    /* Netchan packet */
    if (ad->state == COD4_ADAPTER_WAIT_GAMESTATE || ad->state == COD4_ADAPTER_ACTIVE) {
        uint8_t* payload = (uint8_t*)malloc(COD4_NET_MAX_MSGLEN);
        uint32_t seq = 0;
        int32_t rel_ack = 0;
        size_t payload_len = 0;
        int rc;
        if (!payload) return;
        rc = cod4_netchan_process_in(&ad->netchan, data, len, &seq, &rel_ack,
                                     payload, COD4_NET_MAX_MSGLEN, &payload_len);
        if (rc == 1 && payload_len > 4u) {
            ad->msg_ack = (int32_t)seq;
            if (rel_ack > ad->reliable_sent_ack) ad->reliable_sent_ack = rel_ack;
            (void)cod4_client_parse_server_message(&ad->client, seq,
                                                   payload + 4, payload_len - 4u);
        }
        free(payload);
    }
}

void cod4_adapter_tick(Cod4NetAdapter* ad, int64_t now_ms) {
    if (!ad) return;
    ad->now_ms = now_ms;
    switch (ad->state) {
        case COD4_ADAPTER_CHALLENGING:
            if (now_ms - ad->last_oob_ms >= 1000) send_challenge_request(ad);
            break;
        case COD4_ADAPTER_CONNECTING:
            if (now_ms - ad->last_oob_ms >= 1000) send_connect_request(ad);
            break;
        case COD4_ADAPTER_SENDING_STATS:
            send_next_stat_packet(ad);
            break;
        case COD4_ADAPTER_WAIT_GAMESTATE:
            if (now_ms - ad->last_move_ms >= 500) send_move_packet(ad);
            break;
        case COD4_ADAPTER_ACTIVE:
            if (now_ms - ad->last_move_ms >= 33) send_move_packet(ad);
            break;
        default:
            break;
    }
}
