#ifndef OPENING_BOOK_BUILDER_H
#define OPENING_BOOK_BUILDER_H

#include "../util/io_util.h"

// Builds the opening book (opening_book.h) `book_filename` from the pooled
// file `pooled_filename`, which MAGPIE-DATA's opening_book.py writes:
//
//   {"format":"magpie-pooled-openings","version":1,"lexicon":"CSW24",
//    "rule":"pooled-blended-utility","source_export_sha256":"...",
//    "job":{"job":{"letter_distribution":"english","layout":"standard15",
//                  "variant":"classic","bingo_bonus":50,...},
//           "opening_racks":{"rack_size":7,"total_racks":3199724,...},
//           "players":[...]}}
//   {"rack":"??AAAAA","sims":2,"top_votes":2,"runner_up_votes":0,
//    "no_consensus":false,"vote_top":"(exch AAAA)","ranked":100,
//    "moves":[{"move":"(exch AAAA)","score":0,"equity":42.238,
//              "iterations":869386,"win_pct":62.97,"utility":0.5938,
//              "votes":2,"plies":[[28.53,9.91],[79.90,92.71]]},...]}
//   ...
//
// The first line is the header, which the book keeps as its settings. Every
// other line is a rack and its plays, best first. Each play is checked on an
// empty board of the lexicon, letter distribution, layout, bingo bonus and
// variant the header names, all loaded from `data_paths`, and must score what
// the line says. A malformed line, an illegal play, a rack given twice, a
// statistic the book cannot hold, or a number of racks other than the job's
// total_racks is an error that names its line. Returns the number of racks
// written.
int opening_book_build(const char *data_paths, const char *pooled_filename,
                       const char *book_filename, ErrorStack *error_stack);

#endif
