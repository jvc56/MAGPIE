#include "player.h"

#include "../def/move_defs.h"
#include "../util/io_util.h"
#include "eqnet.h"
#include "equity.h"
#include "klv.h"
#include "kwg.h"
#include "letter_distribution.h"
#include "pat.h"
#include "pat_board_cache.h"
#include "peg_adjust.h"
#include "players_data.h"
#include "pool_shift.h"
#include "rack.h"
#include "rack_info_table.h"
#include "wmp.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

struct Player {
  // All const fields are owned
  // by the caller and are
  // treated as read-only
  int index;
  Rack *rack;
  Rack *known_rack_from_phonies;
  Equity score;
  move_sort_t move_sort_type;
  move_record_t move_record_type;
  const KWG *kwg;
  const KLV *klv;
  const WMP *wmp;
  const RackInfoTable *rack_info_table;
  const PATWeights *pat;
  // How this player's move generation uses pat: loaded from PlayersData,
  // and switched to the simming player's rollout settings inside a sim's
  // rollouts (see player_set_pat_usage).
  bool pat_disabled;
  uint32_t pat_disabled_classes_mask;
  // Not owned; see player_set_pat_board_cache.
  PATBoardCache *pat_board_cache;
  const PegAdjust *peg_adjust;
  // The pool shift (see pool_shift.h): NULL and 0 for none.
  const PoolShiftTable *pool_shift_table;
  int pool_shift_weight;
  // The static player's equity net (see eqnet.h), its slack and the largest
  // bag it is used at: NULL when the player has none. Not owned.
  const EqNet *eqnet;
  Equity eqnet_slack;
  int eqnet_max_bag;
};

void player_reset(Player *player) {
  rack_reset(player->rack);
  rack_reset(player->known_rack_from_phonies);
  player->score = 0;
}

void player_update(const PlayersData *players_data, Player *player) {
  player->move_sort_type =
      players_data_get_move_sort_type(players_data, player->index);
  player->move_record_type =
      players_data_get_move_record_type(players_data, player->index);
  player->kwg = players_data_get_kwg(players_data, player->index);
  player->klv = players_data_get_klv(players_data, player->index);
  player->wmp = players_data_get_wmp(players_data, player->index);
  player->rack_info_table =
      players_data_get_rack_info_table(players_data, player->index);
  player->pat = players_data_get_pat(players_data, player->index);
  player->pat_disabled =
      players_data_get_pat_candidates_disabled(players_data, player->index);
  player->pat_disabled_classes_mask =
      players_data_get_pat_disabled_classes_mask(players_data, player->index);
  player->pat_board_cache = NULL;
  player->peg_adjust = players_data_get_peg_adjust(players_data, player->index);
  player->pool_shift_table =
      players_data_get_pool_shift_table(players_data, player->index);
  player->pool_shift_weight =
      players_data_get_pool_shift_weight(players_data, player->index);
}

Player *player_create(const PlayersData *players_data,
                      const LetterDistribution *ld, int player_index) {
  Player *player = malloc_or_die(sizeof(Player));
  player->index = player_index;
  player->score = 0;
  player->rack = rack_create(ld_get_size(ld));
  player->known_rack_from_phonies = rack_create(ld_get_size(ld));
  player->eqnet = NULL;
  player->eqnet_slack = 0;
  player->eqnet_max_bag = 0;
  player_update(players_data, player);

  return player;
}

Player *player_duplicate(const Player *player) {
  Player *new_player = malloc_or_die(sizeof(Player));
  new_player->index = player->index;
  new_player->rack = rack_duplicate(player->rack);
  new_player->known_rack_from_phonies =
      rack_duplicate(player->known_rack_from_phonies);
  new_player->score = player->score;
  new_player->move_sort_type = player->move_sort_type;
  new_player->move_record_type = player->move_record_type;
  new_player->kwg = player->kwg;
  new_player->klv = player->klv;
  new_player->wmp = player->wmp;
  new_player->rack_info_table = player->rack_info_table;
  new_player->pat = player->pat;
  new_player->pat_disabled = player->pat_disabled;
  new_player->pat_disabled_classes_mask = player->pat_disabled_classes_mask;
  new_player->pat_board_cache = player->pat_board_cache;
  new_player->peg_adjust = player->peg_adjust;
  new_player->pool_shift_table = player->pool_shift_table;
  new_player->pool_shift_weight = player->pool_shift_weight;
  new_player->eqnet = player->eqnet;
  new_player->eqnet_slack = player->eqnet_slack;
  new_player->eqnet_max_bag = player->eqnet_max_bag;
  return new_player;
}

void player_copy(Player *dst, const Player *src) {
  dst->index = src->index;
  rack_copy(dst->rack, src->rack);
  rack_copy(dst->known_rack_from_phonies, src->known_rack_from_phonies);
  dst->score = src->score;
  dst->move_sort_type = src->move_sort_type;
  dst->move_record_type = src->move_record_type;
  dst->kwg = src->kwg;
  dst->klv = src->klv;
  dst->wmp = src->wmp;
  dst->rack_info_table = src->rack_info_table;
  dst->pat = src->pat;
  dst->pat_disabled = src->pat_disabled;
  dst->pat_disabled_classes_mask = src->pat_disabled_classes_mask;
  dst->pat_board_cache = src->pat_board_cache;
  dst->peg_adjust = src->peg_adjust;
  dst->pool_shift_table = src->pool_shift_table;
  dst->pool_shift_weight = src->pool_shift_weight;
  dst->eqnet = src->eqnet;
  dst->eqnet_slack = src->eqnet_slack;
  dst->eqnet_max_bag = src->eqnet_max_bag;
}

void player_destroy(Player *player) {
  if (!player) {
    return;
  }
  rack_destroy(player->rack);
  rack_destroy(player->known_rack_from_phonies);
  free(player);
}

int player_get_index(const Player *player) { return player->index; }

Rack *player_get_rack(const Player *player) { return player->rack; }

Rack *player_get_known_rack_from_phonies(const Player *player) {
  return player->known_rack_from_phonies;
}

Equity player_get_score(const Player *player) { return player->score; }

move_sort_t player_get_move_sort_type(const Player *player) {
  return player->move_sort_type;
}

move_record_t player_get_move_record_type(const Player *player) {
  return player->move_record_type;
}

const KWG *player_get_kwg(const Player *player) { return player->kwg; }

const KLV *player_get_klv(const Player *player) { return player->klv; }

const WMP *player_get_wmp(const Player *player) { return player->wmp; }

const RackInfoTable *player_get_rack_info_table(const Player *player) {
  return player->rack_info_table;
}

const PATWeights *player_get_pat(const Player *player) { return player->pat; }

const PegAdjust *player_get_peg_adjust(const Player *player) {
  return player->peg_adjust;
}

void player_set_peg_adjust(Player *player, const PegAdjust *peg_adjust) {
  player->peg_adjust = peg_adjust;
}

const PoolShiftTable *player_get_pool_shift_table(const Player *player) {
  return player->pool_shift_table;
}

int player_get_pool_shift_weight(const Player *player) {
  return player->pool_shift_weight;
}

void player_set_leaves(Player *player, const KLV *klv) {
  player->klv = klv;
  player->rack_info_table = NULL;
}

void player_set_pool_shift(Player *player, const PoolShiftTable *table,
                           int weight_milli) {
  player->pool_shift_table = table;
  player->pool_shift_weight = weight_milli;
}

uint32_t player_get_pat_disabled_classes_mask(const Player *player) {
  return player->pat_disabled_classes_mask;
}

bool player_get_pat_disabled(const Player *player) {
  return player->pat_disabled;
}

void player_set_score(Player *player, Equity score) { player->score = score; }

void player_set_pat(Player *player, const PATWeights *pat) {
  player->pat = pat;
}

void player_set_eqnet(Player *player, const EqNet *eqnet, Equity slack,
                      int max_bag) {
  player->eqnet = eqnet;
  player->eqnet_slack = slack;
  player->eqnet_max_bag = max_bag;
}

const EqNet *player_get_eqnet(const Player *player) { return player->eqnet; }

Equity player_get_eqnet_slack(const Player *player) {
  return player->eqnet_slack;
}

int player_get_eqnet_max_bag(const Player *player) {
  return player->eqnet_max_bag;
}

void player_set_pat_usage(Player *player, bool disabled,
                          uint32_t disabled_classes_mask) {
  player->pat_disabled = disabled;
  player->pat_disabled_classes_mask = disabled_classes_mask;
}

PATBoardCache *player_get_pat_board_cache(const Player *player) {
  return player->pat_board_cache;
}

void player_set_pat_board_cache(Player *player, PATBoardCache *cache) {
  player->pat_board_cache = cache;
}

void player_add_to_score(Player *player, Equity score) {
  player->score += score;
}

void player_set_move_sort_type(Player *player, move_sort_t move_sort_type) {
  player->move_sort_type = move_sort_type;
}

void player_set_move_record_type(Player *player,
                                 move_record_t move_record_type) {
  player->move_record_type = move_record_type;
}
