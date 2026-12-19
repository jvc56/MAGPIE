#include "word_lookup.h"

#include "../def/kwg_defs.h"
#include "../def/letter_distribution_defs.h"
#include "../ent/kwg.h"
#include "../ent/letter_distribution.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

// Follows the letters (unblanked) from the list at node_index: whether
// some word starts with them, `end_node` then the node of the last.
static bool walk_letters(const KWG *kwg, uint32_t node_index,
                         const MachineLetter *letters, int length,
                         uint32_t *end_node) {
  for (int letter_idx = 0; letter_idx < length; letter_idx++) {
    if (node_index == 0) {
      return false;
    }
    const uint32_t wanted = get_unblanked_machine_letter(letters[letter_idx]);
    bool found = false;
    for (uint32_t list_idx = node_index;; list_idx++) {
      const uint32_t node = kwg_node(kwg, list_idx);
      if (kwg_node_tile(node) == wanted) {
        *end_node = node;
        node_index = kwg_node_arc_index(node);
        found = true;
        break;
      }
      if (kwg_node_is_end(node)) {
        break;
      }
    }
    if (!found) {
      return false;
    }
  }
  return true;
}

// Whether the letters, read on from the list at node_index, end a word.
static bool accepts_from(const KWG *kwg, uint32_t node_index,
                         const MachineLetter *letters, int length) {
  uint32_t end_node = 0;
  return length > 0 &&
         walk_letters(kwg, node_index, letters, length, &end_node) &&
         kwg_node_accepts(end_node);
}

// Whether the letters (unblanked) spell a word of the KWG.
static bool word_lookup_is_word(const KWG *kwg, const MachineLetter *letters,
                                int length) {
  return length >= 2 &&
         accepts_from(kwg, kwg_get_dawg_root_node_index(kwg), letters, length);
}

// Fills in an entry's hooks from its letters and length.
static void word_lookup_fill_hooks(const KWG *kwg, WordLookupEntry *entry) {
  const uint32_t root = kwg_get_dawg_root_node_index(kwg);
  entry->front_hooks = 0;
  entry->back_hooks = 0;
  // Back hooks: the letters after the word's last that end a word.
  uint32_t end_node = 0;
  if (walk_letters(kwg, root, entry->letters, entry->length, &end_node)) {
    const uint32_t after = kwg_node_arc_index(end_node);
    for (uint32_t list_idx = after; after != 0; list_idx++) {
      const uint32_t node = kwg_node(kwg, list_idx);
      if (kwg_node_accepts(node) && kwg_node_tile(node) < MAX_ALPHABET_SIZE) {
        entry->back_hooks |= (uint64_t)1 << kwg_node_tile(node);
      }
      if (kwg_node_is_end(node)) {
        break;
      }
    }
  }
  // Front hooks: the first letters the word follows to end a word.
  for (uint32_t list_idx = root; root != 0; list_idx++) {
    const uint32_t node = kwg_node(kwg, list_idx);
    if (kwg_node_tile(node) < MAX_ALPHABET_SIZE &&
        accepts_from(kwg, kwg_node_arc_index(node), entry->letters,
                     entry->length)) {
      entry->front_hooks |= (uint64_t)1 << kwg_node_tile(node);
    }
    if (kwg_node_is_end(node)) {
      break;
    }
  }
  entry->inner_front =
      word_lookup_is_word(kwg, entry->letters + 1, entry->length - 1);
  entry->inner_back =
      word_lookup_is_word(kwg, entry->letters, entry->length - 1);
}

typedef struct AnagramSearch {
  const KWG *kwg;
  int counts[MAX_ALPHABET_SIZE];
  int blanks;
  int remaining;
  bool subanagrams;
  MachineLetter word[MAX_KWG_STRING_LENGTH];
  WordLookupEntry *entries;
  int max_entries;
  int count;
  bool truncated;
} AnagramSearch;

static void record_anagram(AnagramSearch *search, int length) {
  if (search->count >= search->max_entries) {
    search->truncated = true;
    return;
  }
  WordLookupEntry *entry = &search->entries[search->count++];
  memcpy(entry->letters, search->word, (size_t)length);
  entry->length = length;
  word_lookup_fill_hooks(search->kwg, entry);
}

// Follows each arc of the list at node_index that a letter left, or a
// blank, can take. A letter is used before a blank, so each word is found
// once, its blanks standing for the letters it has too few of.
static void anagram_search(AnagramSearch *search, uint32_t node_index,
                           int depth) {
  if (node_index == 0 || search->truncated) {
    return;
  }
  for (uint32_t list_idx = node_index; !search->truncated; list_idx++) {
    const uint32_t node = kwg_node(search->kwg, list_idx);
    const uint32_t tile = kwg_node_tile(node);
    bool from_blank = false;
    bool usable = false;
    if (tile > 0 && tile < MAX_ALPHABET_SIZE) {
      if (search->counts[tile] > 0) {
        usable = true;
      } else if (search->blanks > 0) {
        usable = true;
        from_blank = true;
      }
    }
    if (usable) {
      if (from_blank) {
        search->blanks--;
        search->word[depth] = get_blanked_machine_letter((MachineLetter)tile);
      } else {
        search->counts[tile]--;
        search->word[depth] = (MachineLetter)tile;
      }
      search->remaining--;
      if (kwg_node_accepts(node) &&
          (search->remaining == 0 || (search->subanagrams && depth >= 1))) {
        record_anagram(search, depth + 1);
      }
      if (search->remaining > 0) {
        anagram_search(search, kwg_node_arc_index(node), depth + 1);
      }
      search->remaining++;
      if (from_blank) {
        search->blanks++;
      } else {
        search->counts[tile]++;
      }
    }
    if (kwg_node_is_end(node)) {
      break;
    }
  }
}

int word_lookup_anagrams(const KWG *kwg, const MachineLetter *letters,
                         int letter_count, int blanks, bool subanagrams,
                         WordLookupEntry *entries, int max_entries,
                         bool *truncated) {
  AnagramSearch search;
  memset(&search, 0, sizeof(search));
  search.kwg = kwg;
  search.blanks = blanks;
  search.subanagrams = subanagrams;
  search.entries = entries;
  search.max_entries = max_entries;
  for (int letter_idx = 0; letter_idx < letter_count; letter_idx++) {
    const MachineLetter ml = get_unblanked_machine_letter(letters[letter_idx]);
    if (ml > 0 && ml < MAX_ALPHABET_SIZE) {
      search.counts[ml]++;
      search.remaining++;
    }
  }
  search.remaining += blanks;
  if (search.remaining > 0 && search.remaining < MAX_KWG_STRING_LENGTH) {
    anagram_search(&search, kwg_get_dawg_root_node_index(kwg), 0);
  }
  *truncated = search.truncated;
  return search.count;
}
