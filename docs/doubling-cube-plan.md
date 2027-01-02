# Doubling cube: plan

An optional way to play: games with a backgammon doubling cube, scored as plus
or minus the cube's value. Players will know something of how good their
opponent is, will bluff, and will expect to be bluffed.

Steps 1 to 3 below are done, and so is rack inference from step 5. Nothing else is
built.

## Rules

- On their turn, before playing, a player may double. They decide knowing their
  own rack.
- The double stops the doubler's clock and starts the opponent's, who accepts
  or declines. After an accept the doubler's clock runs again, and the doubler
  still has to play.
- A double is not a turn. It doesn't count as a scoreless turn or reset the
  count of them.
- Either player may double first. After that only the player who last accepted
  one, who holds the cube, may.
- Declining ends the game, and costs the stake it had before the double.
- A finished game is worth the cube's value to its winner. A tie is worth 0.
- The cube stops at 64 by default. The limit is a setting.
- Doubling gives up the challenge of the opponent's last play. Challenge first,
  then double, is allowed. So is doubling and then making a phony: the double
  stands if the play comes off.
- There is no doubling when only a final pass or challenge is left.
- After a decline the doubler's rack stays hidden from the opponent, and is
  saved in the record.
- The spread of a declined game is the score difference at that moment.
- Nobody may double once the game has ended, whatever the score, tied or not.
- A game stands alone, or is part of a match. A match has one score, which starts
  at 0 and moves by each game's points until it reaches +n or -n.

- A match may have a Crawford game, as in backgammon; that is optional. Nobody may
  double in it. It is the first game before which a player needs only 1 point, and
  there is one in a match, even if it ends in a tie. Without it, a player at -(n-1)
  loses the match with any lost game, so a double costs them nothing.
- Who goes first after the first game of a match is a setting: the players take turns,
  or it is drawn every time.
- Losing on time costs the cube's value. A player whose time runs out while they face
  a double has accepted it, and loses the doubled value. MAGPIE itself has no losses
  on time, only penalties for overtime, so this is for programs that do.

How many games a match takes, and how often the better player wins it, from the
stakes of `mixed` against itself (step 3) and the same play at every match score:

| n | Games, equal players | Games, 55% to win each | 55% player wins |
| --- | --- | --- | --- |
| 5 | 7 | 7 | 61% |
| 10 | 22 | 21 | 69% |
| 20 | 77 | 65 | 81% |
| 50 | 445 | 240 | 97% |
| 100 | 1740 | 505 | 99.9% |

Points decide games, and spread only breaks near-ties, so cube play needs its
own weight for it. The default `-uspread 0.5` is much too large: 10 points of
spread would count about as much as 1.2% of winning.

## What to expect

From `winpct_english.csv` and a model where the lead moves at random and nothing
is hidden. That leaves out private racks and bluffing, so these are starting
points and not settings.

| | |
| --- | --- |
| Double from | about 73% to win early, falling to about 60% with the bag empty |
| Decline above | about 78-79% for the doubler |
| Games that end in a decline | about 47% |
| Average final stake | about 1.85 |
| Games that reach 8 | about 1% |
| Standard deviation of a game's points | about 2.1 |
| First player's advantage | about +0.18 points a game |

A turn's score varies by about 20 points, which can hide 9-13% of winning
chance from the opponent. The gap between the doubling and declining points is
about 5% early and 19% with the bag empty, so what a double says about the rack
can decide whether to accept it.

## Steps

1. **Rules and records.** Done; see below.
2. **A basic computer player.** Done; see below.
3. **Testing.** Done; see below. Different cube strategies are replayed over the same
   games: the cube doesn't change the moves, so this compares strategies with
   fewer games than playing each match out.
4. **MAGPIEdx.** The cube, the accept-or-decline prompt, the clocks, hiding the
   doubler's rack, and a review of cube mistakes in points.
5. **Bluffing.** Rack inference learns from doubles, and from turns where the
   opponent could have doubled and didn't: done; see below. Strategies that mix are
   trained against each other: done in step 2.
6. **Opponent models.** How well they play, how readily they double or bluff,
   how readily they accept: started from a rating, updated from their games, and
   exploited only so far as the evidence goes.
7. **Matches.** Done, but for rack inference; see below. Doubling goes by the score of
   the match.
8. **Moves that take account of the cube.** A player who holds the cube, or
   faces it, wants different amounts of risk. This is last because every sim
   result depends on it.

## Step 1

- `src/ent/cube.{h,c}`: the rules, apart from the game. It knows nothing of the
  board, clocks or scoreless turns, so it can't change them.
- `GameHistory` has the limit, a mark on each turn that began with an accepted
  double, and the last double while no turn has followed it. The cube at any
  position is worked out from those. The number and order of events is the same
  as in a game without a cube.
- A declined double doesn't set `Game`'s end reason, since the position could
  still be played. Code that plays games has to ask the history, which autoplay
  and MAGPIEdx don't do yet.
- `src/impl/gcg_cube.{h,c}`: GCG files. GCG has no lines for a cube and programs
  refuse lines they don't know, so it goes in descriptions and notes:

  ```
  #description cube: limit 64
  >jo: AEINRST 8D RETINAS +66 66
  #note cube: doubled to 2, accepted
  #note cube: al doubled to 4, declined
  #rack2 BBEEOWZ
  ```

  The first note belongs to the turn above it. The second is a double after the
  last turn, with the doubler's rack. Without the limit line, notes are only
  notes.
- `-cube <limit>`, `double`, `accept` and `decline`, and a line about the cube
  under the board. With the option off, nothing changes.

## Step 2

- `src/ent/cube_strategy.{h,c}`: a mixed strategy. The doubler's chance of
  winning comes from the lead and the tiles in the bag, which both players see.
  The player who decides adds their own rack: the score and leave of their best
  static play, a bingo, and blanks. Tables then give how often to double, and to
  accept, for those two chances. They were trained by self-play over recorded
  games, so that an opponent who knows the strategy gains little; see
  `notes/doubling_cube`.
- `src/impl/cube_player.{h,c}`: decides from a game and a cube. With the bag
  empty it plays out the best static plays, doubles a won game, and accepts
  unless it is lost. The style `never` doesn't double.
- `PlayChooser` decides with `play_chooser_decide_double` and
  `play_chooser_decide_accept`. A strategy that solves endgames solves this one
  once the bag is empty, on the player's clock.
- `autoplay games` plays with a cube, scores by points, and refuses to train from
  such games. `choosecube` gives the decision for the game that is loaded.

What it doesn't do:

- Use a simulation's estimate of winning. The strategy would have to be trained
  again for it, since a sharper estimate says more about the rack.
- Remember the opponent's earlier doubles, or the turns on which they didn't. Rack
  inference now does, but only to choose plays.
- Take the stake or the cube into account when it chooses plays.
- Weigh the limit: near it, a double gives up less than the strategy thinks.

## Step 3

- `src/ent/cube_style.{h,c}`: how a computer player plays the cube, as a function
  from the chances of winning to how often it doubles or accepts. `mixed` is the
  strategy of step 2, and `never` is that one without doubles. A pair of
  percentages, such as `70/78`, doubles from the first and declines above the second.
- `src/ent/cube_replay.{h,c}`: the turns of one game, and what two styles would have
  made of it. Decisions aren't drawn. Every way the cube can go is followed and
  weighed by how often it happens.
- `autoplay cubestyles <games>`: plays games without a cube, and compares the players
  of `-cubestyles` over them. Each pair plays each game from both seats.
- With players who leave nothing to chance, `autoplay games` with a cube gives the
  same points and doubles, which the test `cubereplay` checks.

Over 100,000 games of static CSW24 players, in points a game for the player on the
left, with the standard error:

| | `never` | `85/62` | `54/90` | `70/78` |
| --- | --- | --- | --- | --- |
| `mixed` | +0.240 (0.001) | +0.118 (0.002) | +0.212 (0.006) | +0.025 (0.002) |

That took a minute on an M2. The first two agree with the experiment's +0.240 and
+0.114. In three comparisons, `autoplay games` in mirrored pairs would have needed
2.4 to 4 times as many games for the same standard error. Most of what is left is the
luck of the tiles.

What it doesn't do:

- Tell which strategy is hardest to beat. `70/78` loses little to `mixed`, but an
  opponent who has worked it out can read its doubles.
- Count what the cube does to the plays, once inference (`-icube`) or step 8 lets it.
- Solve the endgame to decide with the bag empty, as a player who solves them does.
- Replay games from GCG files.

## Rack inference

- `src/ent/inference_cube.{h,c}`: how likely a player was to double, not to double
  or to accept with a rack, from the strategy of step 2 and a trust in it.
- `src/impl/inference.c`: multiplies each rack's weight by it. From a game history
  it works out what the player did with the cube; autoplay and `PlayChooser` say so.
- `-icube`, `-icube1` and `-icube2`: the trust, 0 by default.
- `docs/softmax-inference.md` describes it, and `notes/doubling_cube` has the
  measurements.

What it doesn't do:

- Use an accept on the turn it was made. The player who doubled still has to play,
  and could infer the rack of the opponent who has just accepted. That is a rack
  of new tiles as well as those kept, which these inferences don't describe.
- Learn how an opponent uses the cube. The trust is one number, set by hand, until
  there are opponent models (step 6).
- Help to decide what to do with the cube. The cube player reads a double in its
  own tables, but not the plays that came before it.

## Matches

- `CubeMatch` in `src/ent/cube.{h,c}`: a match's target and score. `GameHistory`
  keeps it with the cube's limit, and GCG files in the same line:

  ```
  #description cube: limit 64, match to 10, score -3
  ```

- `-match <n>` and `-matchscore <score>`. `newgame` counts the game before it.
- `-crawford on` gives the match a Crawford game, and `played` says that it has been
  played. The line above then ends with `, Crawford game ahead`, `, Crawford game` or
  `, Crawford game played`.
- `-matchstart alternate` (the default) or `draw`. The player who goes first has the
  first seat, so `newgame` switches the names and the sign of the score where needed.
  A thread of `autoplay` goes on alternating from one match to the next, so that both
  games of a mirrored pair keep to the rule.
- `src/ent/cube_match_strategy.{h,c}`: what the score changes. A model of the rest of
  the game, a random walk of the lead in which nobody has hidden tiles, gives the
  chances between which to double at each match score, and for points alone. The
  tables of step 2 are then asked about the chance that lies between the second pair
  as the real one does between the first, so that the bluffs stay. Where a higher
  stake changes nothing for a player, they never double, or always do.
- The model needs the chance of winning the match from every score. Up to a target of
  12 those are listed, and beyond that the chance falls evenly with the points needed
  but for the last few. There is a second list for before the Crawford game. Needing 1
  point is worth more there, as that game is even and the other can't raise the stake.
- The style `points` ignores the score, to measure what going by it is worth.
- `autoplay games -match` plays whole matches. `autoplay cubestyles -match` compares
  styles at one score.

What going by the score is worth against a player who uses the same strategy but
plays for points, `-cubestyles mixed,points`, over 3,000 games of static CSW24 players.
It is the chance of winning the match that it adds to a game at that score, in percent
with its standard error, as the mean over both sides of the score:

| Match to | Score | Added |
| --- | --- | --- |
| 3 | 2 | 4.5 (0.2) |
| 3 | 1 | 1.4 (0.1) |
| 5 | 4 | 4.7 (0.2) |
| 10 | 9 | 4.8 (0.2) |
| 10 | 8 | 2.5 (0.1) |
| 10 | 7 | 0.8 (0.1) |
| 10 | 5 | 0.2 (0.04) |
| 10 | 0 | 0.0 (0.01) |

Nearly all of that is gained by the player who is ahead. Over whole matches, played by
`autoplay games`, it won 55.2% (0.3) of those to 3, 57.0% (1.2) of those to 5 and 59.3%
(2.1) of those to 10, and lost points a game while doing so. `notes/doubling_cube` compares
it with players trained for each score.

With a Crawford game going by the score is worth less, as it takes away most of the
free doubles. In whole matches it won 52.3% (1.0) of those to 3 and 53.6% (1.4) of those
to 5.

What it doesn't do:

- Infer racks from the cube in a match. `-icube` has no effect there, since its model
  is of playing for points.
- Play for more or less risk with the tiles, according to the score (step 8).
