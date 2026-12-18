# How similar is Skadi to other engines?

This is the report behind the section with the same name in [HISTORY_AND_CREDITS.md](HISTORY_AND_CREDITS.md). It was made for Skadi 1.0.0. The check was carried out with the help of Claude (Anthropic).

## 1. Shared statements in the search

Measured with chess-search-overlap (MIT), a public tool for the study "Ten engines, one search". It reads the search, the move
ordering and the history code, removes names, types and numbers, and counts the statements that are exactly equal. The
percentage is the number of shared statements divided by the number of statements in the smaller of the two programs.

| Skadi and | Shared |
|---|---|
| Stockfish 5 | 6.3 % |
| Stockfish 8 | 9.1 % |
| Stockfish 9 | 8.6 % |
| Stockfish 10 | 8.6 % |
| Stockfish 11 | 7.8 % |
| Stockfish 13 | 7.5 % |
| Stockfish 16 | 7.3 % |
| Stockfish 19 | 7.4 % |

For comparison, the same measurement for nine other open source engines. The last column is how much that engine shares with a
recent development version of Stockfish.

| Engine | License | Skadi and this engine | This engine and Stockfish |
|---|---|---|---|
| Alexandria | GPL | 7.9 % | 8.3 % |
| Berserk | GPL | 7.0 % | 4.8 % |
| Caissa | MIT | 8.1 % | 7.9 % |
| Ethereal | GPL | 4.3 % | 4.7 % |
| Halogen | GPL | 7.1 % | 7.5 % |
| Obsidian | GPL | 11.1 % | 11.8 % |
| PlentyChess | GPL | 7.6 % | 10.6 % |
| Quanticade | GPL | 5.7 % | 6.4 % |
| Renegade | MIT | 9.4 % | 12.0 % |

The same version of Stockfish shares 28, 30 and 48 % with its own versions 15, 16 and 17. That is what a common origin looks
like.

The shared statements are short. The longest are lines such as `alpha = max(centre - delta, -INFINITE)` and the update of the
two killer moves.

## 2. Text

`tools/compare_stockfish.py` looks for runs of equal text in all of Skadi's source files. The results against Stockfish 5, 8, 9,
10, 11, 13, 16 and 19:

* Word for word (runs of 20 tokens): at most 4.0 % of a file. It is the list of benchmark positions, a list of UCI words and
  the way C++ reads the clock.
* Structure, with all names and numbers removed (runs of 25 tokens): at most 6.9 % of a file. It is nested loops over squares,
  lists of constructor arguments, tables and the last lines of the alpha-beta loop.
* Numbers: no common table of numbers.

Anyone can repeat this:

    git clone --depth 1 --branch sf_11 https://github.com/official-stockfish/Stockfish.git
    python -I tools/compare_stockfish.py --sf Stockfish/src

## 3. Read side by side

A tool does not find code that follows the same steps in other words. The search, the quiescence search, the root, the move
picker, the static exchange evaluation, the time management, the hash table, the network code and the threads were therefore
read side by side with the same eight Stockfish versions. The move generator, the pins and the magic bitboards were read against
Stockfish 11 and 19.

No copied code was found. Parts that had a shared form were rewritten. Changes that could affect
the play were tested in matches. Basic routines with only one right answer were checked to give that answer. What was changed, and the general ideas that remain, are listed in [HISTORY_AND_CREDITS.md](HISTORY_AND_CREDITS.md).

## 4. The old versions

Nine saved early versions were checked in the same way, to find out when the parts close to Stockfish came in.
The numbering was changed later, so all of them are older than Hel 0.0.0.2 and Hel 0.1.0. The order of the versions is explained in
[HISTORY_AND_CREDITS.md](HISTORY_AND_CREDITS.md).

| Version | Word for word, most in any file | Shared statements with Stockfish 11 | Routines that follow Stockfish |
|---|---|---|---|
| Genesis 0.1, the first version | 4.8 % (44 tokens in a very small file) | not measured | none found |
| Genesis 0.2.8 | 1.4 % | not measured | none found |
| BlackSheep 0.2.9c, an early branch | 1.2 % | not measured | none found |
| 0.2.9.1.1, 0.2.9.1.2, 0.2.9.1.3 ("SF11 Ideas") | 0.7 % | 8.9 % | none found |
| 0.2.9.1.4 | 0.7 % | not measured | none found |
| 0.2.9.1.6, 0.2.9.1.7 | 2.0 % | 10.0 % | the list below |

The text matches are the list of benchmark positions, a table with growing numbers and the way C++ reads the clock. No copied code was
found. The shared statements were measured on 0.2.9.1.3 and 0.2.9.1.6. Version 0.2.9.1.5, where Claude wrote a new search and new board
code, was not available by itself, but 0.2.9.1.6 is built on it and contains the same code.

The versions also form one unbroken line. Each one keeps 92 to 100 % of the code lines of the version before it in this table, up to
0.2.9.1.6, where the new search was added beside the old one.

These parts of that code followed Stockfish in form, and some of them had the same formula. None of them is left in Skadi.

| Part | What was the same | Gone since |
|---|---|---|
| Number of quiet moves to try | `3 + depth * depth`, halved when not improving, as in Stockfish 13 and 16 | Hel 0.0.0.17 |
| Null move verification | the ply limit with `3 * (depth - r) / 4`, as in Stockfish 10 to 16 | Hel 0.0.42 |
| Singular extensions | hash score minus `2 * depth`, as in Stockfish 11, and the steps around it | Hel 0.0.42, and again in 0.2.31 |
| Capture cutoff (ProbCut) | the conditions and depths | Hel 0.0.42, and a variant in 0.2.31 |
| Fifty-move scaling, table for late move reductions | the general form | Hel 0.0.42 |
| Magic bitboards and pins | the steps, a trick to avoid clearing a table, and one name (`snipers`) | Hel 0.2.23 |
| Aspiration window after a fail low | `beta = (alpha + beta) / 2` | Hel 0.2.31 |
| The "improving" flag | the rule with two and four plies | Hel 0.2.61 |
| Order of the root moves, lists of tried moves, razoring | the steps | Hel 0.2.65 to 0.2.68 |

## 5. Limits

* Only the nine old versions named above were checked. Other early experiments were not.
* Stockfish 6, 7, 12, 14, 15, 17 and 18 were not read.
* The nine other engines were measured, not read line by line.
* Percentages of this kind depend on how the code is written. They are a sign, not a proof.
