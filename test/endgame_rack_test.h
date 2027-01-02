#ifndef ENDGAME_RACK_TEST_H
#define ENDGAME_RACK_TEST_H

void test_endgame_rack(void);
void test_endgame_rack_long(void);
// "<key>=<value>[,<key>=<value>...]"; see endgame_rack_test.c for the keys.
void endgame_rack_run_spec(const char *spec);

#endif
