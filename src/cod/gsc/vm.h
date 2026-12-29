/*
 * Small CoD GSC interpreter for map and gametype mains.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */
#ifndef GSC_VM_H
#define GSC_VM_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { GSC_PC_SOUND = 1, GSC_PC_MODEL, GSC_PC_SHADER, GSC_PC_WEAPON, GSC_PC_FX };

/* Borrowed strings are valid for the synchronous call only. No VM pointers cross
 * the host boundary. Native status: 1=handled, 0=unknown, -1=rejected. */
enum { GSC_NATIVE_UNDEFINED, GSC_NATIVE_INT, GSC_NATIVE_FLOAT,
       GSC_NATIVE_STRING, GSC_NATIVE_ENTITY, GSC_NATIVE_VECTOR, GSC_NATIVE_RECORD,
       GSC_NATIVE_ANIMATION, GSC_NATIVE_ANIMTREE };
typedef struct GscNativeField GscNativeField;
typedef struct GscNativeValue {
    int kind, integer;
    double number, vector[3];
    const char* text;
    const GscNativeField* fields; int field_count;
    const char* tree; /* Animation values retain their owning animtree name. */
} GscNativeValue;
struct GscNativeField { const char* name; GscNativeValue value; };
typedef struct GscHost {
    void* user;
    int (*read_file)(void* user, const char* path, char** text, size_t* size);
    void (*ambient)(void* user, const char* name);
    void (*give_weapon)(void* user, const char* name);
    void (*take_weapons)(void* user);
    void (*set_team_names)(void* user, const char* allies, const char* axis);
    void (*set_gametype)(void* user, const char* name);
    void (*precache)(void* user, int kind, const char* name);
    void (*set_cvar)(void* user, const char* name, const char* value);
    const char* (*get_cvar)(void* user, const char* name);
    int (*entity_find)(void* user, const char* key, const char* value, int* ids, int capacity);
    const char* (*entity_key)(void* user, int id, const char* key);
    int (*entity_state)(void* user, int id, int visible, int linked);
    void (*error)(void* user, const char* message);
    int (*place_spawnpoint)(void* user, int id);

    int (*native_call)(void* user, const char* name, int has_receiver, int receiver,
                       const GscNativeValue* args, int argc, GscNativeValue* result);
    /* value=NULL reads, otherwise writes a native property. Same status contract. */
    int (*native_field)(void*, int entity, const char* name,
                        const GscNativeValue* value, GscNativeValue* result);
    int (*sound_alias_exists)(void*,const char*);
    void (*animation_reference)(void*,const char* tree,const char* clip);
} GscHost;

typedef struct GscRuntime GscRuntime;
typedef struct GscArgument { int kind; int integer; double number; const char* text; double vector[3]; } GscArgument;
/* Argument kinds: 1=int, 2=float, 3=string, 4=entity id, 5=vector. Entity -1 is level, -2 is game. */
GscRuntime* gsc_runtime_create(const GscHost* host);
void gsc_runtime_destroy(GscRuntime* runtime);
int gsc_runtime_start(GscRuntime* runtime, const char* path, const char* source, size_t size, const char* function, int self_entity);
/* Queue an already-loaded function without loading or linking code. */
int gsc_runtime_start_loaded(GscRuntime* runtime, const char* path, const char* function, int self_entity);
/* Request the native startup wrapper once, after all main roots finish. */
int gsc_runtime_start_gametype(GscRuntime* runtime);
/* Dispatch the current level function reference. Does not load files or recurse
 * into the scheduler. Arguments are copied before returning. */
int gsc_runtime_call_level(GscRuntime*,const char* field,int self,const GscArgument*,int argc);
/* Borrowed name of an animation stored in an entity script field. */
const char* gsc_runtime_get_entity_animation(GscRuntime*, int entity, const char* field);
int gsc_runtime_get_entity_value(GscRuntime*,int entity,const char* field,const char* key,GscArgument*);
/* Copied entity ids for plugin-side AI; dynamic script fields participate. */
int gsc_runtime_find_entities(GscRuntime*,const char* key,const char* value,int* ids,int capacity);
int gsc_runtime_get_entity_index(GscRuntime*,int entity,const char* field,int index,GscArgument*);
void gsc_runtime_forget_entity(GscRuntime*,int entity);
/* Freeze native fields and detach from the reusable host slot. Existing threads
 * retain their object; a future connection receives a different object. */
void gsc_runtime_cancel_entity_threads(GscRuntime*,int entity);
int gsc_runtime_retire_entity(GscRuntime*,int entity);
int gsc_runtime_entity_busy(const GscRuntime*,int retired_entity);
int gsc_runtime_reset_map(GscRuntime*);
int gsc_runtime_tick(GscRuntime* runtime, int time_ms, int instruction_budget);
/* Host-owned player state enters the same persistent objects scripts read.
 * key=NULL writes a field; otherwise updates a string key in an array field. */
int gsc_runtime_set_entity_value(GscRuntime*,int entity,const char* field,const char* key,const GscArgument* value);
int gsc_runtime_notify(GscRuntime* runtime, int entity, const char* event, const GscArgument* args, int argc);
int gsc_runtime_notify_anim_done(GscRuntime* runtime, int entity, const char* event);
int gsc_runtime_threads(const GscRuntime* runtime);
const char* gsc_runtime_main_status(const GscRuntime* runtime, char* buf, size_t cap);
enum {
    GSC_WAIT_OUTCOME_NONE = 0,
    GSC_WAIT_OUTCOME_WOKEN = 1,
    GSC_WAIT_OUTCOME_ENDED = 2,
    GSC_WAIT_OUTCOME_OTHER = 3
};
typedef struct GscThreadDiag {
    int index;
    int state;          /* 0=ready/run, 1=wait_time, 2=wait_event */
    int self_entity;    /* entity id, -1=level, -2=game, <=-3=player, INT_MIN=none */
    int event_entity;   /* receiver of waittill/waittillmatch, or INT_MIN */
    int wait_until_ms;  /* valid when state==1 */
    int wait_since_ms;  /* runtime clock when thread entered wait state */
    int wait_age_ms;    /* runtime now - wait_since_ms */
    unsigned wait_id;   /* unique monotonic id for this wait instance */
    unsigned wait_since_seq; /* notify sequence watermark when wait began */
    int wait_match_count;
    int wait_match_kind; /* GSC_NATIVE_* kind of match[0], or 0 */
    int wait_mismatch_count; /* mismatches received by THIS wait instance */
    int ip;
    int line;
    char file[96];
    char function[64];
    char wait_event[64];
    char wait_match[64];
    char wait_last_mismatch_arg[64];
    char endon_events[128];
} GscThreadDiag;
/* Inspect live threads (state != 3). Pass filter_entity == INT_MIN for all, or a
 * specific entity id (matches self_entity or event_entity). Returns count written. */
int gsc_runtime_inspect_threads(const GscRuntime* runtime, int filter_entity,
                                GscThreadDiag* out, int cap, int* total_out);
/* Look up how a previously observed wait_id ended (GSC_WAIT_OUTCOME_*). */
int gsc_runtime_wait_outcome(const GscRuntime* runtime, unsigned wait_id);
typedef struct GscNotifyDiag {
    unsigned seq;
    int time_ms;
    int entity;         /* receiver entity id, -1=level, -2=game, <=-3=player, INT_MIN=other */
    int woken;          /* threads woken by waittill/waittillmatch */
    int ended;          /* threads terminated by endon */
    int mismatched;     /* waittillmatch listeners on same (entity,event) that did not match */
    int arg_count;
    int arg0_kind;      /* GSC_NATIVE_* kind of arg0, or 0 */
    char event[64];
    char arg0[64];
} GscNotifyDiag;
/* Inspect recent notify events (newest-first). Pass filter_entity == INT_MIN for all.
 * If only_unmatched != 0, returns only notifies with woken==0 && ended==0 (or mismatched>0). */
int gsc_runtime_inspect_notifies(const GscRuntime* runtime, int filter_entity,
                                 int only_unmatched, GscNotifyDiag* out, int cap, int* total_out);
enum {
    GSC_NOTIFY_MATCH_NO = 0,
    GSC_NOTIFY_MATCH_YES = 1,
    GSC_NOTIFY_MATCH_UNKNOWN = 2
};
/* Evaluate whether historical notify `notify_seq` would satisfy live waiting thread
 * `thread_index` (matching `wait_id`) using exact VM val_eq() semantics across all
 * match arguments. Returns GSC_NOTIFY_MATCH_NO / YES / UNKNOWN. */
int gsc_runtime_notify_matches_wait(const GscRuntime* runtime, unsigned notify_seq,
                                    int thread_index, unsigned wait_id);
int gsc_runtime_errors(const GscRuntime* runtime);
const char* gsc_runtime_level_function(const GscRuntime* runtime, const char* field);
int gsc_runtime_start_dispatched(const GscRuntime* runtime);
int gsc_runtime_start_complete(const GscRuntime*);
int gsc_runtime_loading_pending(const GscRuntime*);
int gsc_runtime_is_waiting(const GscRuntime*,int entity,const char* event);
void gsc_runtime_precache_dependencies(GscRuntime*);
int gsc_runtime_level_int(const GscRuntime* runtime, const char* field, int* value);
const char* gsc_runtime_game_string(const GscRuntime* runtime,const char* field);

/* Full binary snapshot of runtime bytecode, strings, arena, roots, and live threads.
 * Caller frees *out_data with free(). Returns 1 on success, 0 on failure. */
int gsc_runtime_serialize(const GscRuntime* runtime, unsigned char** out_data, size_t* out_size);
int gsc_runtime_deserialize(GscRuntime* runtime, const unsigned char* data, size_t size);
void gsc_runtime_rebase_time(GscRuntime* runtime, int new_now);

/* Runs `func` (usually "main") and records giveWeapon / ambient / team / gametype. */
int gsc_vm_exec(const char* source, size_t size, const char* func, GscHost* host);

/* Literal giveWeapon("name") scan, used when main does not call it directly. */
int gsc_vm_scan_weapons(const char* source, size_t size, char names[][64], int max_names);

/* Last integer value returned by the entry function. Zero when the return was
 * not an integer. Updated on every successful gsc_vm_exec. */
extern int gsc_vm_last_int;

#ifdef __cplusplus
}
#endif

#endif /* GSC_VM_H */
