# Endgame and PEG positions for trying the GUI

Each line of `endgames.txt` and `peg.txt` is a CGP. To open one, type a file's path into the Import box in the top row (or open the file in MAGPIEdx ▸ Open GCG…, Ctrl+O) and choose a position from the list, or paste a single line into the Import box. Times are the command line's with the GUI's settings (11 threads, Depth 25, Lines shown 5, solver memory 0.25; PEG solved completely, endgame depth 3), on this machine, one solve at a time. The lexicon is CSW24. The answers are at the end.

## Endgames (`endgames.txt`, in this order)

| # | Time | Player on turn | Opponent | Scores | Note |
|---|---|---|---|---|---|
| 1 | 65 s | GNRSTVW | DEILNNO | 380/432 |  |
| 2 | 37 s | AEEFLNP | RUVY? | 475/495 |  |
| 3 | 33 s | DFLNQUX | CEEGLRT | 398/305 |  |
| 4 | 27 s | AAEGNWY | KLLNRT | 402/458 |  |
| 5 | 24 s | DEEELRS | GLSTZ | 339/541 |  |
| 6 | 13 s | HILNTU? | EFINRST | 362/360 |  |
| 7 | 287 s | HLNNRT? | AADEEU | 391/420 | Solves in 0.9 s; the other four lines of Lines shown: 5 take the rest (see below). |

## Pre-endgames (`peg.txt`, in this order)

Each has a best move that stands out (or two). The opponent's rack is left out: the GUI solves a pre-endgame from the player's side, over every way the unseen tiles could be split between the bag and the other rack, so each is a real choice rather than a known draw.

| # | Time | In the bag | Player on turn | Scores |
|---|---|---|---|---|
| 1 | 10 s | 1 | ACHJMRV | 422/413 |
| 2 | 27 s | 1 | AEENRSX | 352/334 |
| 3 | 15 s | 1 | CENNRT? | 320/397 |
| 4 | 4 s | 1 | AABFQRT | 401/395 |
| 5 | 16 s | 1 | EHRSSY? | 331/398 |
| 6 | 47 s | 1 | BGIMRW? | 432/493 |
| 7 | 39 s | 1 | EIILN?? | 337/391 |
| 8 | 5 s | 2 | HIQSSTU | 395/425 |
| 9 | 9 s | 2 | EEKLRTY | 378/403 |
| 10 | 15 s | 2 | EMOQRRT | 372/379 |

## Known engine problems these show

- Endgame 7 with Lines shown 5: the search finishes in 0.9 s and reports that time, then one thread alone finds the other four lines, with no time limit, for about 285 s (`resolve_multi_pv_lines` in `src/impl/endgame.c`). With Lines shown 1 it takes 1.3 s.
- Not included, two 1-in-bag PEG positions. The first went past 6 GB with solver memory 0.25 (killed at that cap after 17 s); the second hadn't finished after 5 minutes:
  `7AVI1HOED/5KET1FLEME1/10L4/9BAD1S1/9ONO1U1/9WOW1QI/2A5S2D2B/MINO3UPLAYS1E/2T5R3PIX/1ILIAD1CUZ1JOG1/2I1YO2C2ERG1/2AVENTRE2AR2/2E5S2NAH1/8T3NU1/13G1 AEFORT?/ 372/388 0 -lex CSW24`
  `7F6I/3o3R3F2N/3R2JIB2A2C/3G1PATOOTIE1A/2YAD6R2V/2ANI6N1HI/2KIN2ATHLETE1/3ZOOID3S1XU/2ME5PES3/1MARL4OU4/2V6GO4/2I6GU4/2E5WEALD2/3TUBENOSE4/6WYN6 DEELQRS/ 455/392 0 -lex CSW24`

## Answers

Endgames, the best line as the solver prints it: the first move, V (the spread it gains by the end) and S (the final spread), then the replies:

1. `F12 VR(O)W 10  -13 -65 12D LI(V)ED 22   N9 ST 19       I11 NON 14 (GN +6)`
2. `I3 NE(E)LE 32  36 16 K9 (O)VaRY 20   3E FAP 22 (U +2)`
3. `C13 Q(I) 22    -2  91 14J ERG 10     13N X(I) 18    D3 TELC(O) 14 (DFLNU +18)`
4. `15D WANEY 88  85 29 D12 KN(EW) 22  N3 AG 11 (LLRT +8)`
5. `N13 RED 19      27 -175 M12 S(E)Z 23   E8 (IBEX)ES 24             9C G(ABY) 12   11C (VOX)EL 15 (LT +4)`
6. `13C UNLeT 35  24 26 14A FRETS 31    D2 (P)HI 16 (IN +4)`
7. `12H LaNTH(O)RN 74 (AADEEU +14) 88 59`

Pre-endgames, the best move and its chance of winning, then the next best (≤: its solve was cut short, so at most that):

1. H12 (SO)JA, 100.0%; next F2 JA(GI)R, 87.5%
2. pass, 100.0%; next 4H RE(C)ANE, 87.5%
3. 12B N(UR), 12.5%; next 9E (E)N, 0.0%
4. 15L FRAB, 37.5%; next I3 BA, 18.8%
5. L1 H(M), 25.0%; next 14N (E)H, ≤18.8%
6. N6 W(E), 25.0%; next 1G W(A)G, ≤12.5%
7. 2F (V)EILINgs or 2F (V)EINLIke, 81.2%; next 7G I(S), ≤75.0%
8. L1 QUIT(C)H, 91.7%; next 14N (T)I, ≤90.3%
9. A8 YER, 26.4%; next A12 (H)YTE, 25.0%
10. 5G QORM(A), 22.2%; next O14 Q(I), ≤20.8%
