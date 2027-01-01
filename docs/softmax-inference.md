# Softmax inference

Inference uses static score-plus-leave evaluation. Where the data has a
temperature table for the player's leaves (see [Temperatures by
bag](#temperatures-by-bag)), inference uses softmax weighting with the table's
temperature for the bag and no margin cutoff. Otherwise the default is
unchanged from earlier releases: temperature zero with a 5-point admission
margin, which keeps every rack whose best play beats the observed play by at
most 5 points and weights it by draw count ("hard margin"). A positive
temperature enables softmax weighting. PAT and neural inference experiments
have been removed.

`set -inftemp 2 -imargin 10` selects temperature 2 and admission margin 10.
`set -inftemp 8 -imargin 10000` gives T8 with effectively no cutoff, the
setting validated in [the static temperature report](static-temperature-validation-20261103.md).
Decision tests against a 4-ply simulation opponent found constant T8 slightly
worse than the hard margin (−0.046 ±0.035 win percentage points per decision
with 8 or more tiles in the bag), so constant T8 is not a default.
`-inftemp1` and `-inftemp2` override the temperature for each autoplay player;
setting `-inftemp` also sets both players' temperatures.

For each admitted candidate rack, inference computes the observed move's equity
and the best available move's equity. Its unnormalized posterior weight is

```
draw_count * exp(-max(0, best_equity - observed_equity) / temperature)
```

The margin still rejects racks whose best move beats the observed move by more
than the margin. For exchanges, the observed equity is that of the best exchange
of the observed size. Empty-bag racks retain the existing admission exception.
Opening placement adjustments and preendgame/endgame adjustments apply as in
static inference.

Letter probabilities, leave-value statistics, common-leave ordering, and
simulation sampling use posterior weights. Displayed draw counts remain exact
integers. Results show the temperature when weighting is enabled. Alias tables
are deterministic across worker counts; floating-point statistics agree within
rounding tolerance. If all weights underflow to zero, the sampler reports no
available posterior instead of sampling an invalid table.

Cutoff inference can still reject a rack as soon as a move exceeds the margin.
For admitted racks, anchor pruning uses the observed equity so it retains moves
needed to compute regret. Empty-bag weighted inference uses a full search because
its admission exception also accepts moves above the margin.

When at least four tiles are unknown, eligible positions use census play scores
to evaluate candidate racks. Empty boards include the legacy vowel placement
adjustment in each table entry before selecting its maximum; blank substitution
changes face score but preserves the represented letter's vowel penalty. This
accelerates inference without changing admission or softmax weights. See the
[performance and parity report](census-inference-performance.md).

## Temperatures by bag

The best temperature depends on how many tiles are in the bag: low (sharp)
early in the game, when a player's leave is what their play is chosen for,
and high (flat) near the end. A temperature table,
`<data path>/strategy/<name>.csv`, gives it as knots:

```
# comments start with #
4,12
10,6
17,5
25,4
38,3
53,2
75,1.5
exchange,3
```

Each `bag,temperature` row is a knot for the number of tiles in the bag before
the observed play, in ascending order (1 to 64 rows); between knots the
temperature is interpolated in log temperature, and outside them it is the
nearest knot's. The optional `exchange` row is the temperature for inferring
an exchange; without it an exchange uses the bag's temperature.

`-inftemps auto` (the default for the command line program and
`magpie_create()`) gives each player its leaves' own table,
`<leaves>_inftemp`, when the data has one. `-inftemps <name>` names a table,
and `-inftemps none` turns tables off, so inference uses `-inftemp` and
`-imargin`. `-inftemps1` and `-inftemps2` set one player's. A player with a
table ignores `-inftemp` and `-imargin` when it infers. The TUI infers the
same way: with its lexicon's table when the data has one, and with a hard
margin of 5 points otherwise.

The tables shipped for the English lexica and FRA20 are the one above. It was
fitted on CSW24 self-play between 4-ply, 100,000-rollout simulation players, by
the likelihood of the leave really kept; separate fits on NWL23 and FRA20 games
choose the same temperatures within one grid step, and using the CSW24 table
costs them at most 0.04 nats per move, which is not significant. In a decision
test against the same player (CSW24, 400 games, each changed decision scored by
a 4-ply simulation told the opponent's kept tiles), the table against the hard
margin was −0.003 ±0.022 win percentage points per decision with 8 or more
tiles in the bag and +0.298 ±0.200 with 1 to 7 (95% intervals clustered by
game). Lexica with other tile distributions, and the 21x21 board, have no table
yet.

`inftempfit <games> [<name>]` fits a table: it plays `<games>` games with the
players as set and, at each placement that keeps tiles with tiles in the bag
and at each exchange, infers the mover's leave at temperatures from 0.5 to 32
points. Each bag band's knot is its mean bag with the temperature that gives
the leave really kept the highest probability. The table is written to
`<data path>/strategy/<leaves>_inftemp.csv` unless `<name>` is given, and its
header records each band's count and gain over the draw prior. The result does
not depend on the thread count.

## Carry-over between turns

A play says something about the tiles kept from it, and those tiles are most
of the player's next rack. Without carry-over each inference starts again
from the draw alone. With it, a softmax inference also writes a table: for
each leave the player may have kept, its weight over the number of ways to
draw it, which is how much more or less likely than chance the play made that
leave. The inference of the player's next play multiplies each rack's weight
by the mean of that table over the ways to choose which of the rack's tiles
were the ones kept, plus a floor of 0.001 of the table's largest entry, so
that the earlier play alone rules no rack out. That inference writes the
table for the play after, so a table reflects every play since the player
last played a whole rack. A pass leaves it as it is. A play or an exchange of
the whole rack, tiles taken back after a challenge, an inference with a hard
margin and a play from an empty bag each end it.

`-icarry true` (the default) turns it on, and `-icarry false` off, for both
players. An inference from a game history (`infer` with no arguments, and a
simulation with `-sinfer true`) gives the same result however the position
was reached: if the table is not already up to the player's last play, the
plays it lacks are inferred first, oldest first. Stepping through a game
turn by turn infers each play once. A table is used again only when the
history up to its play, the racks its inference took as known, the lexica,
the leaves, the temperatures and the rules are all the same; otherwise the
play is inferred again. An earlier play that cannot be inferred from the
history is skipped. An inference given the play directly
(`infer <player> <tiles> ...`) carries nothing over. Autoplay keeps a table
for each game, and drops a player's when one of their plays goes by without
an inference, which happens on a turn that was not simulated.

In the decision test of the temperature table above (CSW24, both players
4-ply, 100,000-rollout simulations, each changed decision scored by a 4-ply
simulation told the opponent's kept tiles), the table with carry-over against
the table alone was +0.006 ±0.006 win percentage points per decision with 8
or more tiles in the bag (618 games, 10,705 decisions on three machines, 95%
interval clustered by game). That test ran the research implementation
(`research/inference-partial-m5`), which weighs racks the same way except
after an exchange that kept one copy of a letter and threw another back: it
counted the ways to draw the kept tiles without the tiles thrown back, which
this one counts.

Carry-over costs inference time, not simulation time. On one thread of an M5
Max, the 84 inferences of three passes through a 28-play game took 2.87
seconds without it and 4.44 with it, about 19 milliseconds more per
inference. With `-icarry false` the time and the results are those of an
inference without the option. Each player inferred has two tables of one
float per leave of the KLV, 3.7 MB each for the English leaves, allocated at
the first softmax inference.

## The doubling cube

In a game with a doubling cube, what a player did with it says something of
their rack too. `-icube <trust>` makes softmax inferences use it: the weight of
each rack is multiplied by how likely the player was to do what they did, had
they held it. `-icube1` and `-icube2` set the trust of one player, as the one
who infers. It is 0, off, by default. Three things count:

- the player doubled before the play, and the double was accepted;
- they could have doubled before it, and did not;
- they accepted a double on the turn before, holding the same tiles.

How likely each is comes from the strategy of MAGPIE's own cube player
(`src/ent/cube_strategy.c`). The trust, up to 0.99, is the share of that
strategy in the likelihood. The rest is a player who doubles, or accepts, as
often in that position but without looking at their rack, which says nothing
about it. The output of `infer` then has a line such as
`Doubling cube: doubled`.

Nobody else doubles as MAGPIE does, so the trust matters. In bits of extra weight
on the tiles really kept, added up over a game, for doubles accepted and not made:

| The opponent doubles | Trust 0.25 | 0.5 | 0.75 | 0.99 |
| --- | --- | --- | --- | --- |
| as MAGPIE does | +0.10 | +0.17 | +0.24 | +0.30 |
| with a 70% chance of winning or more | +0.07 | +0.11 | +0.13 | +0.11 |
| with a 60% chance of winning or more | +0.07 | +0.12 | +0.14 | -0.05 |
| as often as MAGPIE would there, but blind to their rack | -0.01 | -0.05 | -0.16 | -0.85 |

Against anyone but MAGPIE, 0.5 is a sensible value: it gets more than half of what
there is to gain, and loses little to a player whose doubles say nothing. The
figures come from 3,499 plays of 420 CSW24 games between static players who choose
by a softmax.

A double accepted says much (+0.56 bits, standard error 0.09), accepting one says
less (+0.32, 0.06), and not doubling next to nothing (+0.013, 0.002) but on nearly
every turn. That did not show in play: over 2,000 pairs of games between 2-ply
players, one trusting the other's cube fully won 0.019 points a game more than one
who ignored it, with a standard error of 0.039. How this was measured, and more of
what was found, is in `notes/doubling_cube`.

The cube is not used by an inference with a hard margin, by the belief
networks, by `inftempfit`, or by one given the play directly
(`infer <player> <tiles> ...`), nor when the player kept no tiles, nor in a match
(`-match`), where the score changes what a double says. An inference
takes about 10% longer with it, and more than twice as long after an accepted
double, whose board has to be scored as well. With `-icube 0`, or without a cube,
the time and the results are those of an inference without the option. A
carry-over table made with one trust is not used with another.

## Sim steering

The weight of a rack is `exp(-loss / T)`, where the loss is how much static
equity the play gives up against the rack's best static play. A player who
simulates does not choose by static equity, so the static loss is only a
stand-in for what the play cost them. Sim steering measures that cost for a
sample of the racks and fits a correction to all of them.

For each of `-isteerracks` racks drawn at random from the tiles the player
might have held with the tiles played, the rack's ten best static plays and
the play made are each rolled out `-isteerrollouts` times: the play, then two
plies of the best static play, valued by the spread plus the difference in
leave values. Every play of a rack gets the same draws. The play's simulated
loss is the best of the ten plays' mean values less its own. A ridge
regression of the simulated loss on the static loss, on the count of each
tile kept and on which pairs of tiles were kept (a pair that at least two
sampled racks kept) is then applied to every rack the inference walks, in
place of its static loss. Racks whose static loss is above 40 points are left
out of the fit and keep their static loss, and a simulated loss counts as at
most 40.

It is on by default (`-isteer false` turns it off) for a play made with
`-isteerbag` tiles or fewer in the bag, 20 by default. Only a softmax
inference of a tile placement that keeps some tiles and draws some is
steered, and only when the play itself is known and not just its tiles: an
inference from a game history, autoplay's, and the play chooser's. An
exchange, an inference with a hard margin and one given the tiles directly
(`infer <player> <tiles> ...`) are inferred as without it. When fewer than
eight sampled racks can be fitted, the inference is not steered. With
carry-over, a steered inference writes its steered weights to the table, and
the earlier plays that a game history's inference infers first are steered
too, each by its own bag. The sample's draws are seeded from the position
and the play, so the same play is always inferred the same way, on any
number of threads.

Steering adds a fixed time to each steered inference, in proportion to the
number of racks times the number of rollouts. With the default 500 racks and
60 rollouts that is about 0.7 seconds on the 18 threads of an M5 Max, about
2.6 seconds on the 8 threads of an M2, and 10 seconds or more on one thread.
A game history's inference that first infers earlier plays pays it for each
of them that is steered: a first inference late in a game took 3 seconds on
18 threads and 41 seconds on one. A player short of threads or time should
turn it off or lower `-isteerracks` and `-isteerrollouts`; smaller samples
have not been evaluated. With `-isteer false` the results are those of an
inference without the option.

The play chooser gives the steering of an inference a quarter of its sim's
time at most. A fit that runs out of time is made on the racks sampled by
then when they are at least half of the sample, and otherwise the inference
is not steered. Such a result depends on the machine. A chooser with too
little time or too few threads for half the sample spends that quarter and
gets an unsteered inference, so it should turn steering off.

The limit of 20 tiles is where steering measurably sharpens the inference.
Over the 8,011 inferences of 1,499 games on three machines, steered only
with 30 or fewer tiles in the bag before the play, the log-probability given
to the tiles really kept rose by 0.10 ±0.02 nats over carry-over alone:

| Bag before the play | Inferences | Nats | Win pp per decision |
| ------------------- | ---------- | ---- | ------------------- |
| 1 to 7 | 1,510 | +0.18 ±0.05 | +0.02 ±0.16 |
| 8 to 13 | 1,815 | +0.16 ±0.04 | +0.09 ±0.11 |
| 14 to 20 | 2,012 | +0.09 ±0.03 | +0.04 ±0.04 |
| 21 to 30 | 2,674 | +0.02 ±0.03 | +0.02 ±0.03 |

In an earlier run that steered every play it lowered the log-probability
with more tiles in the bag: -0.06 ±0.07 nats from 31 to 50 tiles and -0.19
±0.07 above 50. The last column is the decision test of carry-over above,
for the decision that follows each inference: the change in win percentage
points when the play chosen with the steered inference replaces the play
chosen with carry-over alone. Over all 9,604 decisions of those games it was
+0.035 ±0.036 win percentage points (equity +0.13 ±0.07 points). So the
inference is better late in the game, and the gain in play that follows from
it is small and not yet separated from zero. The sample is also noisy: the
same inference steered with another seed moves the probability of the true
tiles by 0.22 nats in the median.

Those tests ran the research implementation
(`research/inference-partial-m5`); on 222 positions this one gave the same
static results and steered results that agree with it on average (+0.02
±0.07 nats), differing position by position as two seeds do.
