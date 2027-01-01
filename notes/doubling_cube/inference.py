# Sums up the lines of the infcubebench test: how much more weight an inference
# gives the tiles really kept when it uses the cube, in bits.
#
#   inference.py LINES_FILE [TRUST]
#
# TRUST is the trust the lines were made with, 0.99 by default.
import sys

import numpy as np

rows = np.loadtxt(sys.argv[1], usecols=range(1, 20))
trust = float(sys.argv[2]) if len(sys.argv) > 2 else 0.99
(game, turn, bag, kept, redouble, public, chance, double, accept, off, yes, no,
 seconds_off, seconds_on, accepted, accepted_redouble, told_accepted,
 seconds_accepted, position_rate) = rows.T
num_games = len(np.unique(game))
gain_yes, gain_no = np.log2(yes / off), np.log2(no / off)
informed = yes != off


def mean(value, weight, chosen=None):
    """The weighted mean and its standard error, clustered by game."""
    if chosen is not None:
        weight = weight * chosen
    total = weight.sum()
    if total == 0:
        return 'none'
    average = (value * weight).sum() / total
    by_game = np.bincount(game.astype(int), (value - average) * weight)
    return (f'{average:+.4f} (se {np.sqrt((by_game ** 2).sum()) / total:.4f}, '
            f'{total / num_games:.3f} a game)')


print(num_games, 'games,', len(game), 'plays by a player who could double;',
      f'the cube says something on {informed.mean():.0%}')
went_on = double * accept
print('doubled and accepted', mean(gain_yes, went_on))
print('  first double      ', mean(gain_yes, went_on, redouble == 0))
print('  redouble          ', mean(gain_yes, went_on, redouble == 1))
print('did not double      ', mean(gain_no, 1 - double))
print('  where it says something', mean(gain_no, (1 - double) * informed))
weight = went_on + 1 - double
gain = np.divide(went_on * gain_yes + (1 - double) * gain_no, weight,
                 out=np.zeros_like(weight), where=weight > 0)
print('all                 ', mean(gain, weight),
      f'= {(gain * weight).sum() / num_games:.3f} bits a game')
for low, high in ((1, 7), (8, 20), (21, 40), (41, 60), (61, 100)):
    chosen = (bag >= low) & (bag <= high)
    print(f'  bag {low}-{high}', mean(gain, weight, chosen),
          '| doubled', mean(gain_yes, went_on, chosen))

gain_accepted = np.where(accepted == 1, np.log2(
    np.where(accepted == 1, told_accepted, 1) / off), 0)
print('had accepted a double', mean(gain_accepted, accepted))
print('  first double       ', mean(gain_accepted, accepted,
                                    accepted_redouble == 0))
print('  redouble           ', mean(gain_accepted, accepted,
                                    accepted_redouble == 1))

# Other trusts, and other players. If a is the model's probability of a double
# with the real rack and b its mean over the inferred racks, the lines' two
# answers give yes / off = a / b and no / off = (1 - a) / (1 - b), and so a and b
# wherever the two differ.
ratio_yes, ratio_no = yes / off, no / off
usable = np.abs(ratio_yes - ratio_no) > 1e-3
b = np.full(len(off), np.nan)
b[usable] = ((1 - ratio_no) / np.where(usable, ratio_yes - ratio_no, 1))[usable]
a = ratio_yes * b
wrong = usable & (np.abs(a - double) > 0.1)
print(f'{usable.sum()} plays tell the two probabilities. The cube player, who '
      f'counts what plays open,\ndiffers by more than 0.1 from the inference '
      f'on {wrong.sum() / usable.sum():.1%} of them')


def replay(new_trust, doubles):
    """Bits per accepted double, per turn without one, and a game with its
    standard error, at a trust, against a player who doubles this often."""
    # What is not trust goes to the base rate, as in inference_cube.c. Where the
    # two answers are the same, neither gains anything.
    base_rate = np.clip(position_rate, 0.05, 0.95)
    scale = new_trust / trust
    new_a = scale * np.where(usable, a, 0.5) + (1 - scale) * base_rate
    new_b = scale * np.where(usable, b, 0.5) + (1 - scale) * base_rate
    new_yes = np.where(usable, np.log2(np.maximum(new_a, 1e-9) / new_b), 0)
    new_no = np.where(
        usable, np.log2(np.maximum(1 - new_a, 1e-9) / (1 - new_b)), 0)
    chance_yes, chance_no = doubles * accept, 1 - doubles
    by_game = np.bincount(np.unique(game, return_inverse=True)[1],
                          new_yes * chance_yes + new_no * chance_no)
    return ((new_yes * chance_yes).sum() / max(chance_yes.sum(), 1e-9),
            (new_no * chance_no).sum() / chance_no.sum(), by_game.mean(),
            by_game.std() / np.sqrt(num_games))


players = {
    'as MAGPIE does': double,
    # As often as MAGPIE over all racks in the position. The plays counted here
    # keep tiles, so MAGPIE's racks were worse than that.
    'as often in the position, but blind to the rack': position_rate,
    'from a 70% chance of winning up': (chance >= 0.7).astype(float),
    'from a 60% chance of winning up': (chance >= 0.6).astype(float),
}
print('bits per accepted double, per turn without, and a game, against a player '
      'who doubles:')
for name, doubles in players.items():
    print(f'  {name}')
    for new_trust in (0.1, 0.25, 0.5, 0.75, 0.9, 0.99):
        print(f'    trust {new_trust:4.2f}: '
              '%+.3f %+.4f %+.3f (se %.3f)' % replay(new_trust, doubles))
print(f'seconds an inference: {seconds_off.mean():.4f} without the cube, '
      f'{seconds_on.mean():.4f} with it; {seconds_off[accepted == 1].mean():.4f} '
      f'and {seconds_accepted[accepted == 1].mean():.4f} after an accept')
