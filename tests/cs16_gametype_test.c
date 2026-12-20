#include "gametype.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    int players_ready;
    int round_start_calls;
    int round_think_calls;
    int round_end_calls;
    int win_winner;
    const char* win_reason;
} TestContext;

static int test_check_start(goldsrc_gametype_t* gt, void* userdata) {
    (void)gt;
    TestContext* ctx = (TestContext*)userdata;
    return ctx->players_ready;
}

static void test_on_round_start(goldsrc_gametype_t* gt, void* userdata) {
    (void)gt;
    TestContext* ctx = (TestContext*)userdata;
    ctx->round_start_calls++;
}

static void test_on_round_think(goldsrc_gametype_t* gt, int delta_ms, void* userdata) {
    (void)gt;
    (void)delta_ms;
    TestContext* ctx = (TestContext*)userdata;
    ctx->round_think_calls++;
}

static int test_check_win(goldsrc_gametype_t* gt, void* userdata, int* out_winner, const char** out_reason) {
    (void)gt;
    TestContext* ctx = (TestContext*)userdata;
    if (ctx->win_winner > 0) {
        *out_winner = ctx->win_winner;
        *out_reason = ctx->win_reason;
        return 1;
    }
    return 0;
}

static void test_on_round_end(goldsrc_gametype_t* gt, int winner, const char* reason, void* userdata) {
    (void)gt;
    (void)winner;
    (void)reason;
    TestContext* ctx = (TestContext*)userdata;
    ctx->round_end_calls++;
}

int main(void) {
    TestContext ctx;
    memset(&ctx, 0, sizeof(ctx));

    goldsrc_gametype_ops_t ops = {
        test_check_start,
        test_on_round_start,
        test_on_round_think,
        test_check_win,
        test_on_round_end
    };

    goldsrc_gametype_t gt;
    goldsrc_gametype_init(&gt, &ops, &ctx);

    /* 1. Initial state is WAITING, running think does not advance to FREEZE */
    assert(gt.state == GS_ROUND_WAITING);
    goldsrc_gametype_think(&gt, 1000);
    assert(gt.state == GS_ROUND_WAITING);
    assert(gt.round_number == 0);
    assert(ctx.round_start_calls == 0);

    /* 2. When player joins, transitions to FREEZE */
    ctx.players_ready = 1;
    goldsrc_gametype_think(&gt, 100);
    assert(gt.state == GS_ROUND_FREEZE);
    assert(gt.round_number == 1);
    assert(ctx.round_start_calls == 1);

    /* 3. Freeze time lasts 3000 ms by default */
    goldsrc_gametype_think(&gt, 2000);
    assert(gt.state == GS_ROUND_FREEZE);
    goldsrc_gametype_think(&gt, 1000);
    assert(gt.state == GS_ROUND_ACTIVE);

    /* 4. Active gameplay ticks think callback */
    int prev_thinks = ctx.round_think_calls;
    goldsrc_gametype_think(&gt, 50);
    assert(ctx.round_think_calls > prev_thinks);

    /* 5. Team elimination win */
    ctx.win_winner = 1;
    ctx.win_reason = "Terrorists Win";
    goldsrc_gametype_think(&gt, 50);
    assert(gt.state == GS_ROUND_OVER);
    assert(gt.last_winner == 1);
    assert(gt.t_score == 1);
    assert(ctx.round_end_calls == 1);

    /* 6. Intermission restart delay */
    ctx.win_winner = 0;
    goldsrc_gametype_think(&gt, 4000);
    assert(gt.state == GS_ROUND_OVER);
    goldsrc_gametype_think(&gt, 1100);
    /* Now restarted into round 2 freeze */
    assert(gt.state == GS_ROUND_FREEZE);
    assert(gt.round_number == 2);
    assert(ctx.round_start_calls == 2);

    /* Advance to active again */
    goldsrc_gametype_think(&gt, 3000);
    assert(gt.state == GS_ROUND_ACTIVE);

    /* 7. Bomb plant & detonation */
    goldsrc_gametype_plant_bomb(&gt);
    assert(gt.bomb_planted == 1);
    goldsrc_gametype_think(&gt, 34000);
    assert(gt.state == GS_ROUND_ACTIVE);
    goldsrc_gametype_think(&gt, 1100); /* 35s reached */
    assert(gt.state == GS_ROUND_OVER);
    assert(gt.last_winner == 1);
    assert(strcmp(gt.last_reason, "Target Bombed") == 0);
    assert(gt.t_score == 2);

    /* 8. Bomb defusal */
    goldsrc_gametype_set_state(&gt, GS_ROUND_ACTIVE);
    goldsrc_gametype_plant_bomb(&gt);
    goldsrc_gametype_defuse_bomb(&gt);
    assert(gt.state == GS_ROUND_OVER);
    assert(gt.last_winner == 2);
    assert(strcmp(gt.last_reason, "Bomb Defused") == 0);
    assert(gt.ct_score == 1);

    /* 9. Player disconnects -> drops back to WAITING */
    ctx.players_ready = 0;
    goldsrc_gametype_think(&gt, 5000);
    assert(gt.state == GS_ROUND_WAITING);

    const float frontal[] = {-1.f, 0.f, 0.f};
    const float rear[] = {1.f, 0.f, 0.f};
    assert(goldsrc_direction_is_frontal(0.f, frontal));
    assert(!goldsrc_direction_is_frontal(0.f, rear));
    assert(goldsrc_direction_is_frontal(180.f, rear));
    assert(!goldsrc_should_swap_sides(2, 3));
    assert(goldsrc_should_swap_sides(3, 3));
    assert(!goldsrc_should_swap_sides(0, 3));

    const int teams[] = {3, 1};
    assert(!goldsrc_team_join_allowed(teams, 0, 1, 2));
    assert(goldsrc_team_join_allowed(teams, 0, 2, 2));
    assert(!goldsrc_team_join_allowed(teams, 2, 1, 3));
    assert(goldsrc_team_excess(teams, 1) == 1);
    assert(goldsrc_match_limit_reached(6, 3, 3, 1000, 6, 0, 0.f));
    assert(goldsrc_match_limit_reached(3, 1, 2, 1000, 0, 2, 0.f));
    assert(goldsrc_match_limit_reached(1, 1, 0, 90000, 0, 0, 1.5f));
    assert(!goldsrc_match_limit_reached(6, 3, 3, 90000, 7, 4, 2.f));
    const unsigned char cycle[] = "// Comment\r\n de_dust2\r\n../bad\ncs_italy \"rules\"\n";
    char map[64];
    assert(goldsrc_mapcycle_count(cycle, sizeof(cycle)-1, 2, map, sizeof(map)) == 2);
    assert(strcmp(map, "cs_italy") == 0);

    printf("cs16_gametype_test: all tests passed\n");
    return 0;
}
