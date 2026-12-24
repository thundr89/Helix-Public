/*
 * CoD4 1.7 wire protocol: gamestate, delta snapshot/entity/playerstate/clientstate
 * decoder and usercmd/clc_move encoder.
 *
 * Ported from janost/vcod (GPL-3.0) crates/cod4/src/net/{delta,parse,clmsg}.rs.
 *
 * Copyright (C) 2026 Helix-Public contributors
 * Licensed under GNU General Public License v3.0 or later.
 */
#ifndef COD4_NET_PROTO_H
#define COD4_NET_PROTO_H

#include "cod4_net_codec.h"

#include <stdint.h>

#define COD4_SVC_NOP 0
#define COD4_SVC_GAMESTATE 1
#define COD4_SVC_CONFIGSTRING 2
#define COD4_SVC_BASELINE 3
#define COD4_SVC_SERVERCOMMAND 4
#define COD4_SVC_DOWNLOAD 5
#define COD4_SVC_SNAPSHOT 6
#define COD4_SVC_EOF 7

#define COD4_CLC_MOVE 0
#define COD4_CLC_MOVE_NO_DELTA 1
#define COD4_CLC_CLIENT_COMMAND 2
#define COD4_CLC_EOF 3

#define COD4_MAX_CONFIGSTRINGS 2442
#define COD4_CS_SERVERINFO 0
#define COD4_CS_SYSTEMINFO 1
#define COD4_CS_MAPCENTER 12
#define COD4_CS_MODELS_START 830
#define COD4_CS_SOUNDS_START 1342
#define COD4_CS_MENUS_START 1970

#define COD4_ENTITYNUM_NONE 1023u
#define COD4_ENTITYNUM_WORLD 1022u
#define COD4_GENTITYNUM_BITS 10
#define COD4_CLIENTNUM_BITS 6
#define COD4_ENTITY_WORDS 61
#define COD4_CLIENT_WORDS 25
#define COD4_HUDELEM_WORDS 40
#define COD4_OBJECTIVE_WORDS 7
#define COD4_PLAYER_WORDS 553
#define COD4_MAX_HUDELEMS 31
#define COD4_MAX_OBJECTIVES 16
#define COD4_PACKET_BACKUP 32
#define COD4_MAX_SNAP_ENTITIES 256
#define COD4_MAX_SNAP_CLIENTS 64

/* eType constants */
#define COD4_ET_GENERAL 0
#define COD4_ET_PLAYER 1
#define COD4_ET_PLAYER_CORPSE 2
#define COD4_ET_ITEM 3
#define COD4_ET_MISSILE 4

/* eFlags bits */
#define COD4_EF_CROUCH 0x4u
#define COD4_EF_PRONE 0x8u

/* pm_type constants */
#define COD4_PM_NORMAL 0
#define COD4_PM_SPECTATOR 5
#define COD4_PM_DEAD 6
#define COD4_PM_INTERMISSION 8

/* usercmd_s.buttons bits */
#define COD4_BTN_ATTACK 0x1u
#define COD4_BTN_MELEE 0x4u
#define COD4_BTN_USE 0x8u
#define COD4_BTN_RELOAD 0x10u
#define COD4_BTN_PRONE 0x100u
#define COD4_BTN_CROUCH 0x200u
#define COD4_BTN_JUMP 0x400u
#define COD4_BTN_ADS 0x800u
#define COD4_BTN_FRAG 0x4000u
#define COD4_BTN_SMOKE 0x8000u

typedef struct Cod4EntityState {
    uint32_t words[COD4_ENTITY_WORDS];
} Cod4EntityState;

typedef struct Cod4ClientState {
    uint32_t words[COD4_CLIENT_WORDS];
} Cod4ClientState;

typedef struct Cod4HudElem {
    uint32_t words[COD4_HUDELEM_WORDS];
} Cod4HudElem;

typedef struct Cod4Objective {
    uint32_t state;
    uint32_t words[COD4_OBJECTIVE_WORDS];
} Cod4Objective;

typedef struct Cod4PlayerState {
    uint32_t words[COD4_PLAYER_WORDS];
    int32_t stats[5];
    int32_t ammo[64];
    int32_t ammoclip[128];
    Cod4Objective objectives[COD4_MAX_OBJECTIVES];
    Cod4HudElem hud_archival[COD4_MAX_HUDELEMS];
    Cod4HudElem hud_current[COD4_MAX_HUDELEMS];
    uint8_t weapon_models[128];
    int origin_sent;
} Cod4PlayerState;

typedef struct Cod4Snapshot {
    int valid;
    int32_t message_num;
    int32_t server_time;
    int32_t delta_num;
    uint8_t snap_flags;
    Cod4PlayerState ps;
    int entity_count;
    Cod4EntityState entities[COD4_MAX_SNAP_ENTITIES];
    int client_count;
    Cod4ClientState clients[COD4_MAX_SNAP_CLIENTS];
} Cod4Snapshot;

typedef struct Cod4UserCmd {
    int32_t server_time;
    uint32_t buttons;
    uint16_t angles[3];
    uint8_t weapon;
    uint8_t offhand;
    int8_t forwardmove;
    int8_t rightmove;
    uint8_t selected_location[2];
    uint16_t melee_charge_yaw;
    uint8_t melee_charge_dist;
} Cod4UserCmd;

typedef void (*Cod4ServerCmdFn)(void* userdata, int32_t seq, const char* text);
typedef void (*Cod4GamestateFn)(void* userdata);
typedef void (*Cod4SnapshotFn)(void* userdata, const Cod4Snapshot* snap);

typedef struct Cod4ClientStateMachine {
    Cod4Huffman huff;
    int have_gamestate;
    int32_t client_num;
    int32_t checksum_feed;
    int32_t server_id;
    int32_t server_command_seq;
    float map_center[3];
    char map_name[64];
    char gametype[64];
    char* configstrings[COD4_MAX_CONFIGSTRINGS];
    Cod4EntityState* baselines; /* 1024 entries */
    uint8_t baseline_present[1024];
    Cod4Snapshot* snap_ring;    /* COD4_PACKET_BACKUP entries */
    int last_snap_slot;
    int have_snap;
    Cod4ServerCmdFn on_server_cmd;
    Cod4GamestateFn on_gamestate;
    Cod4SnapshotFn on_snapshot;
    void* cb_userdata;
} Cod4ClientStateMachine;

int cod4_client_init(Cod4ClientStateMachine* cl);
void cod4_client_free(Cod4ClientStateMachine* cl);
void cod4_client_reset_gamestate(Cod4ClientStateMachine* cl);

/* Parses one unscrambled, still-Huffman-compressed server message block (bytes 4.. of netchan payload). */
int cod4_client_parse_server_message(Cod4ClientStateMachine* cl, uint32_t seq,
                                     const uint8_t* comp_block, size_t comp_len);

/* Encodes client commands + usercmds (CLC_CLIENT_COMMAND*, CLC_MOVE/CLC_MOVE_NO_DELTA, CLC_EOF). */
size_t cod4_build_client_ops(const Cod4ClientStateMachine* cl,
                             int32_t msg_ack, const char* key_server_cmd,
                             const int32_t* cmd_seqs, const char* const* cmd_texts, int cmd_count,
                             const Cod4UserCmd* ucmds, int ucmd_count,
                             int no_delta,
                             const float predicted_origin[3], int32_t origin_time,
                             uint8_t* out_ops, size_t out_cap);

/* Helpers to read key fields from Cod4PlayerState / Cod4EntityState */
float cod4_u32_to_f32(uint32_t u);
uint32_t cod4_f32_to_u32(float f);
void cod4_ps_get_origin(const Cod4PlayerState* ps, float out[3]);
void cod4_ps_get_velocity(const Cod4PlayerState* ps, float out[3]);
void cod4_ps_get_viewangles(const Cod4PlayerState* ps, float out[3]);
void cod4_ps_get_delta_angles(const Cod4PlayerState* ps, float out[3]);
float cod4_ps_get_viewheight(const Cod4PlayerState* ps);
float cod4_ps_get_ads(const Cod4PlayerState* ps);
int cod4_ps_get_health(const Cod4PlayerState* ps);
int cod4_ps_get_pm_type(const Cod4PlayerState* ps);
int cod4_ps_get_weapon(const Cod4PlayerState* ps);
int cod4_ps_get_offhand(const Cod4PlayerState* ps);
uint32_t cod4_ps_get_eflags(const Cod4PlayerState* ps);
int cod4_ps_get_event_seq(const Cod4PlayerState* ps);
void cod4_es_get_origin(const Cod4EntityState* es, float out[3]);
void cod4_es_get_angles(const Cod4EntityState* es, float out[3]);
void cod4_es_get_velocity(const Cod4EntityState* es, float out[3]);
int cod4_es_get_client_num(const Cod4EntityState* es);
uint32_t cod4_es_get_eflags(const Cod4EntityState* es);

/* Info string helper: extracts \key\value\ from serverinfo/systeminfo */
int cod4_info_value(const char* info, const char* key, char* out, size_t out_cap);

#endif
