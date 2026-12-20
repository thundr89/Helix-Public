#include "gametype.h"
#include <string.h>
#include <math.h>

void goldsrc_gametype_init(goldsrc_gametype_t* gt, const goldsrc_gametype_ops_t* ops, void* userdata) {
    if (!gt) return;
    memset(gt, 0, sizeof(*gt));
    if (ops) {
        gt->ops = *ops;
    }
    gt->userdata = userdata;
    gt->state = GS_ROUND_WAITING;
    gt->freeze_time_ms   = 3000;
    gt->round_time_ms    = 105000;
    gt->restart_delay_ms = 5000;
    gt->bomb_time_ms     = 35000;
    gt->bomb_timer_ms    = 35000;
}

void goldsrc_gametype_set_timers(goldsrc_gametype_t* gt, int freeze_ms, int round_ms, int delay_ms, int bomb_ms) {
    if (!gt) return;
    if (freeze_ms > 0) gt->freeze_time_ms = freeze_ms;
    if (round_ms > 0)  gt->round_time_ms = round_ms;
    if (delay_ms > 0)  gt->restart_delay_ms = delay_ms;
    if (bomb_ms > 0) {
        gt->bomb_time_ms = bomb_ms;
        if (!gt->bomb_planted) gt->bomb_timer_ms = bomb_ms;
    }
}

void goldsrc_gametype_set_state(goldsrc_gametype_t* gt, gs_round_state_t new_state) {
    if (!gt) return;
    gt->state = new_state;
    gt->elapsed_state_ms = 0;

    if (new_state == GS_ROUND_FREEZE) {
        gt->round_number++;
        gt->bomb_planted = 0;
        gt->bomb_timer_ms = gt->bomb_time_ms;
        if (gt->ops.on_round_start) {
            gt->ops.on_round_start(gt, gt->userdata);
        }
    }
}

void goldsrc_gametype_plant_bomb(goldsrc_gametype_t* gt) {
    if (!gt || gt->state != GS_ROUND_ACTIVE) return;
    gt->bomb_planted = 1;
    gt->bomb_timer_ms = gt->bomb_time_ms;
}

void goldsrc_gametype_defuse_bomb(goldsrc_gametype_t* gt) {
    if (!gt || gt->state != GS_ROUND_ACTIVE || !gt->bomb_planted) return;
    gt->bomb_planted = 0;
    gt->last_winner = 2; /* CT win */
    gt->last_reason = "Bomb Defused";
    gt->ct_score++;
    if (gt->ops.on_round_end) {
        gt->ops.on_round_end(gt, 2, "Bomb Defused", gt->userdata);
    }
    goldsrc_gametype_set_state(gt, GS_ROUND_OVER);
}

void goldsrc_gametype_think(goldsrc_gametype_t* gt, int delta_ms) {
    if (!gt || delta_ms < 0) return;

    switch (gt->state) {
    case GS_ROUND_WAITING: {
        gt->elapsed_state_ms += delta_ms;
        if (gt->ops.check_start_condition && gt->ops.check_start_condition(gt, gt->userdata)) {
            goldsrc_gametype_set_state(gt, GS_ROUND_FREEZE);
        }
        break;
    }

    case GS_ROUND_FREEZE: {
        gt->elapsed_state_ms += delta_ms;
        if (gt->ops.check_start_condition && !gt->ops.check_start_condition(gt, gt->userdata)) {
            goldsrc_gametype_set_state(gt, GS_ROUND_WAITING);
            return;
        }
        if (gt->elapsed_state_ms >= gt->freeze_time_ms) {
            goldsrc_gametype_set_state(gt, GS_ROUND_ACTIVE);
        }
        break;
    }

    case GS_ROUND_ACTIVE: {
        gt->elapsed_state_ms += delta_ms;
        if (gt->ops.check_start_condition && !gt->ops.check_start_condition(gt, gt->userdata)) {
            goldsrc_gametype_set_state(gt, GS_ROUND_WAITING);
            return;
        }

        /* Bomb countdown or round timer */
        if (gt->bomb_planted) {
            gt->bomb_timer_ms -= delta_ms;
            if (gt->bomb_timer_ms <= 0) {
                /* Bomb exploded -> Terrorists win */
                gt->last_winner = 1;
                gt->last_reason = "Target Bombed";
                gt->t_score++;
                if (gt->ops.on_round_end) {
                    gt->ops.on_round_end(gt, 1, "Target Bombed", gt->userdata);
                }
                goldsrc_gametype_set_state(gt, GS_ROUND_OVER);
                return;
            }
        } else if (gt->elapsed_state_ms >= gt->round_time_ms) {
            /* Round time expired with unplanted bomb -> CT win */
            gt->last_winner = 2;
            gt->last_reason = "Round Time Expired";
            gt->ct_score++;
            if (gt->ops.on_round_end) {
                gt->ops.on_round_end(gt, 2, "Round Time Expired", gt->userdata);
            }
            goldsrc_gametype_set_state(gt, GS_ROUND_OVER);
            return;
        }

        /* Tick active logic (e.g. bomb planting action, buy time) */
        if (gt->ops.on_round_think) {
            gt->ops.on_round_think(gt, delta_ms, gt->userdata);
        }

        /* Check game mode win conditions (e.g. team wiped) */
        if (gt->ops.check_win_conditions) {
            int winner = 0;
            const char* reason = NULL;
            if (gt->ops.check_win_conditions(gt, gt->userdata, &winner, &reason)) {
                gt->last_winner = winner;
                gt->last_reason = reason;
                if (winner == 1) gt->t_score++;
                else if (winner == 2) gt->ct_score++;
                if (gt->ops.on_round_end) {
                    gt->ops.on_round_end(gt, winner, reason, gt->userdata);
                }
                goldsrc_gametype_set_state(gt, GS_ROUND_OVER);
                return;
            }
        }
        break;
    }

    case GS_ROUND_OVER: {
        gt->elapsed_state_ms += delta_ms;
        if (gt->elapsed_state_ms >= gt->restart_delay_ms) {
            if (gt->ops.check_start_condition && gt->ops.check_start_condition(gt, gt->userdata)) {
                goldsrc_gametype_set_state(gt, GS_ROUND_FREEZE);
            } else {
                goldsrc_gametype_set_state(gt, GS_ROUND_WAITING);
            }
        }
        break;
    }
    }
}

int goldsrc_team_join_allowed(const int counts[2], int current, int requested, int limit) {
    if (requested < 1 || requested > 2) return 0;
    if (limit <= 0 || current == requested) return 1;
    const int own = counts[requested - 1] + 1;
    const int other = counts[2 - requested] - (current == 3 - requested);
    return own <= other || own - other <= limit;
}

int goldsrc_direction_is_frontal(float yaw_degrees, const float direction[3]) {
    const float horizontal = hypotf(direction[0], direction[1]);
    const float yaw = yaw_degrees * (3.14159265358979323846f / 180.f);
    return horizontal > .001f && fabsf(direction[2]) < horizontal &&
           -(cosf(yaw) * direction[0] + sinf(yaw) * direction[1]) >= horizontal * .6f;
}

int goldsrc_should_swap_sides(int completed_rounds, int rounds_per_side) {
    return rounds_per_side > 0 && completed_rounds > 0 && completed_rounds % rounds_per_side == 0;
}

int goldsrc_team_excess(const int counts[2], int tolerance) {
    const int difference = counts[0] - counts[1];
    if (difference > tolerance) return 1;
    if (difference < -tolerance) return 2;
    return 0;
}

int goldsrc_match_limit_reached(int rounds, int score_a, int score_b, int elapsed_ms,
                                int round_limit, int win_limit, float time_limit_minutes) {
    return (round_limit > 0 && rounds >= round_limit) ||
           (win_limit > 0 && (score_a >= win_limit || score_b >= win_limit)) ||
           (time_limit_minutes > 0 && elapsed_ms >= (double)time_limit_minutes * 60000.0);
}

/* Return the number of usable entries, and copy the requested one-based entry. */
int goldsrc_mapcycle_count(const unsigned char* text, unsigned size, unsigned index,
                           char* name, unsigned capacity) {
    unsigned count = 0;
    if (name && capacity) name[0] = 0;
    for (unsigned pos = 0; pos < size;) {
        const unsigned line = pos;
        while (pos < size && text[pos] != '\n') ++pos;
        const unsigned end = pos;
        if (pos < size) ++pos;
        unsigned start = line;
        while (start < end && (text[start] == ' ' || text[start] == '\t')) ++start;
        unsigned stop = start;
        while (stop < end && ((text[stop] >= 'a' && text[stop] <= 'z') ||
               (text[stop] >= 'A' && text[stop] <= 'Z') ||
               (text[stop] >= '0' && text[stop] <= '9') ||
               text[stop] == '_' || text[stop] == '-')) ++stop;
        const unsigned length = stop - start;
        if (!length || length > 63 ||
            (stop < end && text[stop] != ' ' && text[stop] != '\t' && text[stop] != '\r'))
            continue;
        ++count;
        if (count == index && name && length < capacity) {
            for (unsigned i = 0; i < length; ++i) name[i] = (char)text[start + i];
            name[length] = 0;
        }
    }
    return (int)count;
}
