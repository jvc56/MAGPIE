# Writes the fitted winning chances and the trained strategy as C tables.
# export.py FIT.npz STRATEGY.tab STEPS_PER_UNIT OUT.h [ROUNDED.tab]
import sys
import numpy as np

fit, tab, steps, out = np.load(sys.argv[1]), sys.argv[2], int(sys.argv[3]), sys.argv[4]
BAGS = [1, 3, 5, 7, 10, 14, 20, 28, 38, 50, 62, 74, 87]
PUBLIC_RANGE, RACK_RANGE = 4, 2.25
num_public, num_rack = 8 * steps + 1, 9 * steps // 2 + 1
tables = np.fromfile(tab, '<f4').reshape(4, len(BAGS), num_public, num_rack)
CODES = '0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz'
levels = np.rint(np.clip(tables, 0, 1) * (len(CODES) - 1)).astype(int)
fit_bags = [int(b) for b in fit['KN']]


def ints(values):
    return '{' + ', '.join(map(str, values)) + '}'


def weights(name, key):
    rows = ',\n'.join('{' + ', '.join(f'{float(v):.6g}' if '.' in f'{float(v):.6g}' or 'e' in f'{float(v):.6g}'
                                      else f'{float(v):.6g}.0' for v in row) + '}' for row in fit[key])
    return (f'static const double CUBE_WIN_CHANCE_{name}_WEIGHTS[CUBE_WIN_CHANCE_NUM_BAGS]\n'
            f'[CUBE_WIN_CHANCE_NUM_{name}_FEATURES] = {{\n{rows}}};\n')


blocks = []
for table in levels:
    bags = []
    for bag, rows in zip(BAGS, table):
        bags.append('{// ' + f'{bag} in the bag\n' + ',\n'.join('"' + ''.join(CODES[v] for v in row) + '"' for row in rows) + '}')
    blocks.append('{' + ',\n'.join(bags) + '}')
text = f'''#ifndef CUBE_STRATEGY_DEFS_H
#define CUBE_STRATEGY_DEFS_H

// The numbers behind cube_strategy.h. notes/doubling_cube/export.py wrote this
// file.

// The log odds of the doubler's chance of winning are a sum of features by these
// weights, a row for each of some bags. See cube_strategy.c for the features.
enum {{
  CUBE_WIN_CHANCE_NUM_BAGS = {len(fit_bags)},
  CUBE_WIN_CHANCE_NUM_PUBLIC_FEATURES = {fit['p'].shape[1]},
  CUBE_WIN_CHANCE_NUM_DOUBLER_FEATURES = {fit['x'].shape[1]},
  CUBE_WIN_CHANCE_NUM_OPPONENT_FEATURES = {fit['y'].shape[1]},
}};

static const int CUBE_WIN_CHANCE_BAGS[CUBE_WIN_CHANCE_NUM_BAGS] = {ints(fit_bags)};

{weights('PUBLIC', 'p')}
{weights('DOUBLER', 'x')}
{weights('OPPONENT', 'y')}
// How often to double and to accept. Each table has a block for each of some
// bags, in it a row for each public chance of the doubler's, and in that a
// character for each way the player's own rack moves the chance: 0-9, A-Z and
// a-z, from never to always. Both steps are of the log odds, the rows from
// -CUBE_STRATEGY_PUBLIC_RANGE up and the characters from
// -CUBE_STRATEGY_RACK_RANGE up.
enum {{
  CUBE_STRATEGY_NUM_BAGS = {len(BAGS)},
  CUBE_STRATEGY_STEPS_PER_UNIT = {steps},
  CUBE_STRATEGY_NUM_PUBLIC_NODES = {num_public},
  CUBE_STRATEGY_NUM_RACK_NODES = {num_rack},
  CUBE_STRATEGY_MAX_LEVEL = {len(CODES) - 1},
}};

#define CUBE_STRATEGY_PUBLIC_RANGE {PUBLIC_RANGE:.1f}
#define CUBE_STRATEGY_RACK_RANGE {RACK_RANGE}
// The strategy treats a chance nearer to 0 or 1 than this as this near.
#define CUBE_STRATEGY_MIN_WIN_CHANCE 0.0005

typedef enum {{
  CUBE_STRATEGY_FIRST_DOUBLE,
  CUBE_STRATEGY_REDOUBLE,
  CUBE_STRATEGY_ACCEPT_FIRST_DOUBLE,
  CUBE_STRATEGY_ACCEPT_REDOUBLE,
  NUMBER_OF_CUBE_STRATEGY_TABLES,
}} cube_strategy_table_t;

static const int CUBE_STRATEGY_BAGS[CUBE_STRATEGY_NUM_BAGS] = {ints(BAGS)};

static const char CUBE_STRATEGY_TABLES[NUMBER_OF_CUBE_STRATEGY_TABLES][CUBE_STRATEGY_NUM_BAGS]
[CUBE_STRATEGY_NUM_PUBLIC_NODES][CUBE_STRATEGY_NUM_RACK_NODES + 1] = {{
{(','+chr(10)).join(blocks)}}};

#endif
'''
open(out, 'w').write(text)
# The same strategy as the C code will read it, to test what the rounding costs.
if len(sys.argv) > 5:
    (levels / (len(CODES) - 1)).astype('<f4').tofile(sys.argv[5])
