// Scratch only: records static self-play games for cube experiments.
#include "cube_record_test.h"
#include "../src/ent/bag.h"
#include "../src/ent/equity.h"
#include "../src/ent/game.h"
#include "../src/ent/klv.h"
#include "../src/ent/letter_distribution.h"
#include "../src/ent/move.h"
#include "../src/ent/player.h"
#include "../src/ent/rack.h"
#include "../src/impl/config.h"
#include "../src/impl/gameplay.h"
#include "../src/impl/move_gen.h"
#include "test_util.h"
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

enum { REC_MAX_TURNS = 80 };
// What a rack's best play has: its score, and the value of its leave and its
// equity in tenths of a point.
typedef struct { int16_t score, leave, equity; } RecPlay;
// One turn, before the mover plays. x is of the mover's best play and y of the
// other player's, if it were their turn.
typedef struct { int16_t lead; RecPlay x, y; uint8_t bag, mover, xtiles, ytiles; } RecTurn;
typedef struct { uint64_t seed; int32_t num_turns; int32_t spread0; } RecGame;
typedef struct { Game *game; uint64_t first, count; const char *prefix; int id; } RecJob;

static int16_t tenths(const Equity e) {
  double v = equity_to_double(e) * 10.0;
  if (v > 32000) v = 32000;
  if (v < -32000) v = -32000;
  return (int16_t)v;
}

static RecPlay rec_play(const Game *game, const Move *move, const int player_index) {
  if (move_get_type(move) == GAME_EVENT_PASS) return (RecPlay){0, -300, -300};
  Rack leave;
  rack_set_dist_size(&leave, ld_get_size(game_get_ld(game)));
  rack_copy(&leave, player_get_rack(game_get_player(game, player_index)));
  return (RecPlay){(int16_t)equity_to_int(move_get_score(move)),
                   tenths(get_leave_value_for_move(player_get_klv(game_get_player(game, player_index)), move, &leave)),
                   tenths(move_get_equity(move))};
}

static void *rec_worker(void *arg) {
  RecJob *job = arg;
  Game *game = job->game;
  MoveList *ml = move_list_create(1);
  char fn[512];
  snprintf(fn, sizeof fn, "%s_%d.bin", job->prefix, job->id);
  FILE *f = fopen(fn, "wb");
  for (uint64_t g = 0; g < job->count; g++) {
    RecGame rg = {.seed = job->first + g};
    RecTurn turns[REC_MAX_TURNS];
    game_reset(game);
    game_seed(game, rg.seed);
    game_set_starting_player_index(game, 0);
    draw_starting_racks(game);
    while (!game_over(game) && rg.num_turns < REC_MAX_TURNS) {
      const int m = game_get_player_on_turn_index(game);
      const Player *pm = game_get_player(game, m);
      const Player *po = game_get_player(game, 1 - m);
      RecTurn *t = &turns[rg.num_turns++];
      t->lead = (int16_t)(equity_to_int(player_get_score(pm)) -
                          equity_to_int(player_get_score(po)));
      t->bag = (uint8_t)bag_get_letters(game_get_bag(game));
      t->mover = (uint8_t)m;
      // tiles, blanks << 3, whether the best play uses seven tiles << 5
      t->xtiles = (uint8_t)(rack_get_total_letters(player_get_rack(pm)) |
                            rack_get_letter(player_get_rack(pm), 0) << 3);
      t->ytiles = (uint8_t)(rack_get_total_letters(player_get_rack(po)) |
                            rack_get_letter(player_get_rack(po), 0) << 3);
      game_set_player_on_turn_index(game, 1 - m);
      const Move *om = get_top_equity_move(game, ml);
      t->y = rec_play(game, om, 1 - m);
      if (move_get_type(om) == GAME_EVENT_TILE_PLACEMENT_MOVE && move_get_tiles_played(om) == 7) t->ytiles |= 32;
      game_set_player_on_turn_index(game, m);
      const Move *mm = get_top_equity_move(game, ml);
      t->x = rec_play(game, mm, m);
      if (move_get_type(mm) == GAME_EVENT_TILE_PLACEMENT_MOVE && move_get_tiles_played(mm) == 7) t->xtiles |= 32;
      play_move(mm, game, NULL);
    }
    rg.spread0 = equity_to_int(player_get_score(game_get_player(game, 0))) -
                 equity_to_int(player_get_score(game_get_player(game, 1)));
    fwrite(&rg, sizeof rg, 1, f);
    fwrite(turns, sizeof(RecTurn), (size_t)rg.num_turns, f);
  }
  fclose(f);
  move_list_destroy(ml);
  return NULL;
}

#include "../src/ent/cube.h"
#include "../src/ent/game_history.h"
#include "../src/ent/validated_move.h"
#include "../src/str/move_string.h"
#include "../src/str/rack_string.h"
#include "../src/util/string_util.h"
#include "../src/impl/gcg.h"
#include <string.h>
// Replays sampled games through the real commands and compares the points.
void test_cube_replay(void) {
  Config *config = config_create_or_die("set -lex CSW24 -wmp true -cube 64");
  load_and_exec_config_or_die(config, "newgame");
  Game *game = game_duplicate(config_get_game(config));
  MoveList *ml = move_list_create(1);
  FILE *f = fopen(getenv("REPLAY"), "r");
  int seed, sw, pts, stake, n, games = 0, bad = 0, declined = 0, hist[8] = {0};
  while (fscanf(f, "%d %d %d %d %d", &seed, &sw, &pts, &stake, &n) == 5) {
    int dt[80], da[80];
    for (int i = 0; i < n; i++) if (fscanf(f, "%d %d", &dt[i], &da[i]) != 2) abort();
    game_reset(game); game_seed(game, (uint64_t)seed); game_set_starting_player_index(game, 0); draw_starting_racks(game);
    load_and_exec_config_or_die(config, "newgame");
    int turn = 0, next = 0; bool over = false;
    while (!game_over(game) && !over) {
      const int m = game_get_player_on_turn_index(game);
      StringBuilder *sb = string_builder_create();
      string_builder_add_string(sb, "rack ");
      string_builder_add_rack(sb, player_get_rack(game_get_player(game, m)), game_get_ld(game), false);
      load_and_exec_config_or_die(config, string_builder_peek(sb));
      if (next < n && dt[next] == turn) {
        load_and_exec_config_or_die(config, "double");
        load_and_exec_config_or_die(config, da[next] ? "accept" : "decline");
        over = !da[next++]; declined += over;
      }
      if (!over) {
        const Move *mm = get_top_equity_move(game, ml);
        string_builder_clear(sb); string_builder_add_string(sb, "commit ");
        string_builder_add_ucgi_move(sb, mm, game_get_board(game), game_get_ld(game));
        char *c = string_builder_dump(sb, NULL);
        for (char *q = c + 7; *q; q++) if (*q == '.') *q = ' ';
        load_and_exec_config_or_die(config, c); free(c);
        play_move(mm, game, NULL); turn++;
      }
      string_builder_destroy(sb);
    }
    if (!over && game_history_get_waiting_for_final_pass_or_challenge(config_get_game_history(config))) load_and_exec_config_or_die(config, "commit pass");
    Cube cube; game_history_get_cube(config_get_game_history(config), &cube);
    const Game *cg = config_get_game(config);
    const Equity spread = player_get_score(game_get_player(cg, 0)) - player_get_score(game_get_player(cg, 1));
    const int got = cube_get_points(&cube, 0, spread);
    if (got != pts || cube.value != stake || next != n) { bad++; fprintf(stderr, "REPLAY MISMATCH seed %d want %d x%d got %d x%d\n", seed, pts, stake, got, cube.value); }
    games++; int l = 0; while (1 << l < cube.value) l++; hist[l]++;
    if (getenv("REPLAY_GCG") && games <= 40) { char fn[300]; snprintf(fn, 300, "%s/%d.gcg", getenv("REPLAY_GCG"), seed); ErrorStack *es = error_stack_create(); write_gcg(fn, config_get_ld(config), config_get_game_history(config), es); error_stack_destroy(es); }
  }
  fprintf(stderr, "REPLAY games %d mismatches %d declined %d stakes %d %d %d %d %d\n", games, bad, declined, hist[0], hist[1], hist[2], hist[3], hist[4]);
}

void test_cube_record(void) {
  const char *prefix = getenv("REC_PREFIX");
  const uint64_t count = strtoull(getenv("REC_COUNT"), NULL, 10);
  const uint64_t first = strtoull(getenv("REC_FIRST"), NULL, 10);
  const int nt = atoi(getenv("REC_THREADS"));
  Config *config = config_create_or_die("set -lex CSW24 -wmp true -pat auto -pegadjust auto");
  load_and_exec_config_or_die(config, "cgp 15/15/15/15/15/15/15/15/15/15/15/15/15/15/15 / 0/0 0");
  pthread_t th[16];
  RecJob jobs[16];
  for (int i = 0; i < nt; i++) {
    jobs[i] = (RecJob){game_duplicate(config_get_game(config)), first + (uint64_t)i * count, count, prefix, i};
    pthread_create(&th[i], NULL, rec_worker, &jobs[i]);
  }
  for (int i = 0; i < nt; i++) { pthread_join(th[i], NULL); game_destroy(jobs[i].game); }
  config_destroy(config);
}
