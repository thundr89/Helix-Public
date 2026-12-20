#ifndef GOLDSRC_GAMETYPE_H
#define GOLDSRC_GAMETYPE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    GS_ROUND_WAITING = 0, /* Waiting for minimum players, timers stopped */
    GS_ROUND_FREEZE  = 1, /* Freezetime: buy open, movement locked, weapons/bomb given */
    GS_ROUND_ACTIVE  = 2, /* Active gameplay: round time ticks, combat/objectives live */
    GS_ROUND_OVER    = 3  /* Post-round intermission: winner declared, stats/money awarded */
} gs_round_state_t;

typedef struct goldsrc_gametype_t goldsrc_gametype_t;

typedef struct goldsrc_gametype_ops_t {
    /* Return 1 if there are enough players to start/continue rounds, 0 to wait */
    int  (*check_start_condition)(goldsrc_gametype_t* gt, void* userdata);

    /* Called when entering GS_ROUND_FREEZE: respawn players, assign bomb, cleanup drops */
    void (*on_round_start)(goldsrc_gametype_t* gt, void* userdata);

    /* Called every tick in GS_ROUND_ACTIVE: bomb planting/defusing progress, buy zone */
    void (*on_round_think)(goldsrc_gametype_t* gt, int delta_ms, void* userdata);

    /* Check if round win condition is met. Return 1 if ended with out_winner (1=T, 2=CT) and out_reason */
    int  (*check_win_conditions)(goldsrc_gametype_t* gt, void* userdata, int* out_winner, const char** out_reason);

    /* Called when entering GS_ROUND_OVER: award money, update scores, play radio */
    void (*on_round_end)(goldsrc_gametype_t* gt, int winner, const char* reason, void* userdata);
} goldsrc_gametype_ops_t;

struct goldsrc_gametype_t {
    gs_round_state_t state;
    goldsrc_gametype_ops_t ops;
    void* userdata;

    int round_number;
    int t_score;
    int ct_score;

    int elapsed_state_ms;
    int freeze_time_ms;     /* Default: 3000 ms */
    int round_time_ms;      /* Default: 105000 ms (1:45) */
    int restart_delay_ms;   /* Default: 5000 ms */

    int bomb_planted;
    int bomb_time_ms;       /* Default: 35000 ms */
    int bomb_timer_ms;

    int last_winner;        /* 0 = None/Draw, 1 = T, 2 = CT */
    const char* last_reason;
};

/* Initialize gametype in GS_ROUND_WAITING state */
void goldsrc_gametype_init(goldsrc_gametype_t* gt, const goldsrc_gametype_ops_t* ops, void* userdata);

/* Configure timers in milliseconds */
void goldsrc_gametype_set_timers(goldsrc_gametype_t* gt, int freeze_ms, int round_ms, int delay_ms, int bomb_ms);

/* Run state machine for elapsed delta_ms */
void goldsrc_gametype_think(goldsrc_gametype_t* gt, int delta_ms);

/* Force state transition */
void goldsrc_gametype_set_state(goldsrc_gametype_t* gt, gs_round_state_t new_state);

/* Plant bomb (switches active countdown to bomb_timer_ms) */
void goldsrc_gametype_plant_bomb(goldsrc_gametype_t* gt);

/* Defuse bomb (CTs win) */
void goldsrc_gametype_defuse_bomb(goldsrc_gametype_t* gt);

/* Counts exclude spectators. Team numbers are 1 and 2. */
int goldsrc_team_join_allowed(const int counts[2], int current, int requested, int limit);
int goldsrc_direction_is_frontal(float yaw_degrees, const float direction[3]);
int goldsrc_should_swap_sides(int completed_rounds, int rounds_per_side);
int goldsrc_team_excess(const int counts[2], int tolerance);
int goldsrc_match_limit_reached(int rounds, int score_a, int score_b, int elapsed_ms,
                                int round_limit, int win_limit, float time_limit_minutes);
int goldsrc_mapcycle_count(const unsigned char* text, unsigned size, unsigned index,
                           char* name, unsigned capacity);

#ifdef __cplusplus
}
#endif

#endif /* GOLDSRC_GAMETYPE_H */
