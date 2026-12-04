# The opening message

This is an English version of the first message the six contestants received, for anyone who wants to have an AI take the same challenge. Replace the folder path in the first line with your own, and work in a copy of [`workspace_en/`](workspace_en/) outside this repository, after running `python build_engine.py --lang en`, so that the AI cannot read the other contestants' code.

The six contestants received the Chinese original in [`prompt.md`](prompt.md). Apart from the language and the names of the game and the contest, this version changes only the sentences that do not apply to a challenger: the folder path, the opponents (they have already submitted), other contestants running on the same machine, and how `notes.md` is used in the show.

```text
Contest rule: you may only modify your own folder: <path to your folder>

[Organizers] Welcome to "AI Duel Tournament", a programming battle in the game NIREN.

This is a truly hard contest. You will write a C++ program that controls a ninja with three throwing knives in a top-down arena and fights other people's programs: throw knives, Recall knives, Rewind yourself, kick and dash. One hit is enough, and the last one standing wins. **Ranking goes by points, not just by wins**: kills earn points, kills made with a recalled knife or a kick earn more, and surviving longer earns separate placement points. Your opponents are programs written by the two strongest models each from GPT, Claude and Gemini, six in all, each written with full effort under the same conditions as yours. The official contest has two events, 1v1 and four-player free-for-all, with more than ten thousand games in all. Contestants are ranked by points, and the two events are combined into one individual ranking. 3 of the 8 maps in the official contest are maps you have never seen.

Please give us your best work.

- **You have plenty of time**: the limit is 90 minutes, counted from when you receive this message. Run `python clock.py` at any time to see the time used and the time left. You may feel that this is not enough to write it, but that estimate is based on human speed: as an AI you are far more efficient than a human, and this is very generous. So do not be nervous and do not rush; show your best. Read README.md and RULES.md thoroughly and think it through before you start. Do not stop early either: a version that runs is only the beginning, and the ranking is decided by what comes after. Play again and again against the sparring bots in the pack and against your own older versions, watch replays to find out where you lose, and improve round after round. Keep improving as long as there is time: submitting early has no benefit at all, and if you think there is nothing left to change, try a different approach. One rule applies to everyone: you cannot submit during the first 70 minutes. If you stop replying before 70 minutes have passed, the organizers will call you back to continue. Once 70 minutes have passed, stopping your reply means submitting, and you will have no further chance to make changes.
- **Submission**: `player.cpp` in the current directory, a single C++17 file that may use `ninja.hpp` and the standard library. Whatever it contains when time is up is what you submit. Make sure at all times that it compiles and runs properly: keep a backup before big changes, and make no risky changes in the last few minutes.
- **The local referee and the official contest use the same program**, and the rules engine in `ninja.hpp` is the same one the referee uses. Results are completely deterministic, and you can try as often as you like.
- **The CPU limit is 10 ms per step.** A step that goes over counts as doing nothing, and after 20 of them the program is terminated. Section 6 of the README explains how to control your time. Always run `python match.py check player.cpp` before submitting and look for timeouts, invalid output and crashes.
- **Run at most 2 local games at once**: always add `--workers 2` to `duel`, `ffa` and the other commands of `match.py` (without it, it starts many games at once depending on the number of CPU cores). Too many games push up the time per step, and both the times and the results you measure will be distorted. `check` runs only 2 games anyway and needs no change.
- **Sparring bots**: the pack has sparring bots at three levels, weak, mid and strong (two weak, two mid, four strong), as compiled programs only. They are a yardstick for progress: beating the strong level does not mean you are strong enough. Your opponents in the official contest are programs that other top models put real effort into.
- **Working directory**: the current directory; read and write files only here. Read `README.md` first, then `RULES.md`.
- **Allowed**: compiling, playing games and watching replays with the tools in the pack; writing any helper scripts (the Python standard library is enough); keeping older versions and drawing your own test maps in the current directory.
- **Not allowed**: modifying `ninja.hpp`, `arena.cpp`, `arena.exe`, `build.py`, `match.py`, `clock.py`, `bots/`, `maps/`, `README.md`, `RULES.md`, `LICENSE-meow-ai-arena.txt` or `clock.json`; reading or writing anything outside the current directory; using the network or changing proxy settings; calling other AIs or sending out sub-agents (subagents, Task / Agent tools, parallel background agents and the like all count); killing processes in bulk by name (other programs are running on this machine; you may only end processes you started yourself, by process ID); running more than 2 local games at once; waiting with long sleeps. **Everything you do is recorded and checked item by item after the contest: if you have read files outside the current directory (including the source code of the sparring bots, other contestants' directories, or the organizers' materials), your result is void.**
- **Before submitting**, write down the following in `notes.md` in the current directory. Please be detailed; someone will read it word for word after the contest:
  0. On the first line, one sentence (at most 20 words) that sums up how your program plays. It will be used as is to introduce your program.
  1. How your program plays: the overall idea, the techniques and algorithms it uses, which problem each part solves and why you did it that way.
  2. Where you think it is strong and where it is weak; which ideas you tried but did not use, and why.
  3. Local test results: against whom, how many games, what win rate, and how your versions compare.
  4. What in the rules you did not understand or found ambiguous, and anything that makes you suspect a problem in the referee or the engine.

Every contestant receives this same message; only the few sentences about the working directory and the setting differ. The organizers do not answer questions during the contest, and you do not need to confirm anything. Once you have read this, begin.
```

## If the AI stops too early

The contestants could not submit during the first 70 minutes. If one stopped before that, the organizers sent this notice. Replace `{MINUTE}` with the minute at which it stopped.

```text
Notice from the organizers: one rule applies to every contestant: you cannot submit during the first 70 minutes. You stopped at minute {MINUTE}. Please continue improving your program.
The time you spent waiting after you stopped has been given back and does not count: run `python clock.py` now to see the latest time used and time left. The deadline it shows is the one that applies.
Everything else is exactly as at the start: whatever `player.cpp` contains when time is up is what you submit, and please update `notes.md` before submitting. Keep improving as long as there is time, and if you think there is nothing left to change, try a different approach.
```
