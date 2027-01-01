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
- Single games first, with their points added up. Matches come later, and need
  their own strategy. A match has one score, which starts at 0 and moves by each
  game's points until it reaches +n or -n.

Not settled: what losing on time costs with the cube turned, and whether matches
need something like backgammon's Crawford rule. A player at -(n-1) loses the match
with any lost game, so a double costs them nothing.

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
7. **Moves that take account of the cube.** A player who holds the cube, or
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
- Count what the cube does to the plays, once inference (`-icube`) or step 7 lets it.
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
