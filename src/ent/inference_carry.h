#ifndef INFERENCE_CARRY_H
#define INFERENCE_CARRY_H

#include "inference_carry_model.h"
#include "inference_carry_slot.h"
#include "klv.h"
#include <stdbool.h>
#include <stdint.h>

// Carry-over of an inference between a player's turns.
//
// An inference of a player's play weighs each rack they might have held by
// the ways to draw it and by how well the play fits it. The tiles they kept
// are most of their next rack, so what one turn says about the tiles kept
// bears on the next turn's racks, and the next inference would otherwise
// start again from the draw alone.
//
// An InferenceCarry holds, for each player whose plays are inferred (the
// target), a table with one slot for each leave of the target's KLV. After an
// inference the slot of a leave the target may have kept holds that leave's
// weight over the number of ways to draw it: how much more or less likely
// than chance the play made it. The target's next inference multiplies each
// rack's weight by the mean of the table over the ways to choose which of the
// rack's tiles were the ones kept, plus a small floor (see
// INFERENCE_CARRY_FLOOR_FRACTION), and writes the table for the turn after.
// Only softmax inferences (a temperature above 0) carry over.
//
// The table is only right for the target's next play. With a game history,
// inference keeps it right by itself: it brings the table up to the play
// before the one inferred, inferring earlier plays again where it has to. A
// caller that infers without a game history (autoplay) must say when the
// table no longer applies: inference_carry_reset for a new game, and
// inference_carry_break when a play of the target's other than a pass went by
// without being inferred.

//
// A table can go on in another process, as a model of a few hundred bytes (see
// inference_carry_model.h): inference_carry_get_model makes the target's, and
// inference_carry_set_saved_model gives it to the other's InferenceCarry. An
// inference with a game history uses it if it is of one of the plays it would
// otherwise infer again.

typedef struct InferenceCarry InferenceCarry;

InferenceCarry *inference_carry_create(void);
void inference_carry_destroy(InferenceCarry *carry);

// Forgets both players' tables.
void inference_carry_reset(InferenceCarry *carry);
// Forgets the target's table.
void inference_carry_break(InferenceCarry *carry, int target_index);

// How many of the target's plays inferences have brought the table up to
// date with, in all, whether or not the play left anything to carry over:
// for tests and diagnostics, which tell from it how many plays an inference
// inferred again to catch up.
uint64_t inference_carry_get_plays_inferred(const InferenceCarry *carry,
                                            int target_index);

// How many of the target's plays inferences took from a saved model instead.
uint64_t inference_carry_get_plays_restored(const InferenceCarry *carry,
                                            int target_index);

// Makes the model of the target's table. Returns false when there is none, or
// it isn't from an inference with a game history.
bool inference_carry_get_model(const InferenceCarry *carry, int target_index,
                               const KLV *klv, InferenceCarryModel *model);
// Copies the model, for inferences to use until the carry-over is reset or
// another is set.
void inference_carry_set_saved_model(InferenceCarry *carry, int target_index,
                                     const InferenceCarryModel *model);
// The play that the target's table is of, under a name that every process has
// for it, or 0 when that is not known or there is no table.
uint64_t inference_carry_get_shared_key(const InferenceCarry *carry,
                                        int target_index);

// The rest is for inference itself.

// The target's table from their last inferred play, when there is one and it
// has number_of_leaves slots, with the number of tiles kept on that play and
// the floor; otherwise NULL.
const InferenceCarrySlot *inference_carry_get_table(const InferenceCarry *carry,
                                                    int target_index,
                                                    uint32_t number_of_leaves,
                                                    int *tiles_kept,
                                                    double *floor);
// A zeroed table of number_of_leaves slots for the play being inferred. The
// target's current table stays as it is until the next one is finished.
InferenceCarrySlot *inference_carry_start_next_table(InferenceCarry *carry,
                                                     int target_index,
                                                     uint32_t number_of_leaves);
// Makes the table started the target's table, for a play that kept tiles_kept
// tiles, or leaves the target without a table when nothing was written to it
// or the play kept no tiles or all of them. key names the play (see
// inference_carry_get_key).
void inference_carry_finish_next_table(InferenceCarry *carry, int target_index,
                                       int tiles_kept, uint64_t key);
// Says of the table just finished what a model of it needs: the play's shared
// key, and the tiles that the ones kept were drawn from.
void inference_carry_describe_table(InferenceCarry *carry, int target_index,
                                    uint64_t shared_key, const int *pool,
                                    int ld_size);
// Whether the target has a saved model.
bool inference_carry_has_saved_model(const InferenceCarry *carry,
                                     int target_index);
// Makes a table from the target's saved model the target's table, if the model
// is of the play that shared_key names. key names the same play.
bool inference_carry_restore_table(InferenceCarry *carry, int target_index,
                                   const KLV *klv, uint64_t shared_key,
                                   uint64_t key);
// Leaves the target without a table as of the play key names.
void inference_carry_break_at_key(InferenceCarry *carry, int target_index,
                                  uint64_t key);
// The key of the play that the target's table, or lack of one, is up to date
// with, or 0 when that is not known.
uint64_t inference_carry_get_key(const InferenceCarry *carry, int target_index);

#endif
