// The tests that a big build leaves out, because they test the insides of the
// normal build's wordmap and BitRack. Their own files are empty there. bigwmp
// and wordmapmovegen test the big ones.
#include "../src/util/io_util.h"
#include "bit_rack_test.h"
#include "rollout_wmp_test.h"
#include "wmp_maker_test.h"
#include "wmp_move_gen_test.h"
#include "wmp_test.h"
#include "word_map_embedding_test.h"

#ifdef MAGPIE_BIG

static void log_left_out(const char *name) {
  log_warn("%s is not a test of a big build", name);
}

void test_bit_rack(void) { log_left_out("test_bit_rack"); }

void test_rollout_wmp(void) { log_left_out("test_rollout_wmp"); }

void test_wmp_maker(void) { log_left_out("test_wmp_maker"); }

void test_wmp_move_gen(void) { log_left_out("test_wmp_move_gen"); }

void test_wmp(void) { log_left_out("test_wmp"); }

void test_word_map_embedding(void) { log_left_out("test_word_map_embedding"); }

#endif // MAGPIE_BIG
