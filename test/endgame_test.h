#ifndef ENDGAME_TEST_H
#define ENDGAME_TEST_H

void test_endgame_solves_share_lexica(void);
void test_endgame(void);
void test_endgame_pause(void);
void test_incremental_movegen_identical(void);
void test_endgame_wasm(void);
void test_endgame_outplay_zobrist_overflow(void);
void test_multi_pv(void);
void test_topk_no_duplicates(void);
void test_topk50_overflow_repro(void);
void test_kue(void);
void test_eldar_v_stick(void);
void test_monster_q(void);
void test_via_mover_must_bingo_every_depth(void);
void test_via_mover_bingo_one_ply(void);
void test_via_opp_must_block_every_depth(void);
void test_via_interrupted_reasonable_under_time_pressure(void);
void test_endgame_dynamic_worker_injection(void);
void test_endgame_tt_pv_bound_repeat(void);
void test_endgame_pass_transposition_depth(void);
void test_endgame_first_win_sign(void);
void test_endgame_first_win_probe(void);
void test_before_search_callback(void);
void test_endgame_progress_stream(void);

#endif
