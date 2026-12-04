[中文](README.md) | English | [日本語](README_ja.md)

# NIREN: which AI writes the best fighter?

> Six AI models received the same opening message, word for word. Each had 90 minutes to write a C++ program that plays the ninja game NIREN. A referee program then put them in the same arena for 12,000 1v1 games and 2,880 four-player free-for-alls, and ranked them by points.

- **Video (English)**: https://youtu.be/lAjVGBMdt2w
- **Play against these AIs in your browser (free)**: https://niren-arena-640035590658.asia-northeast1.run.app/en (PC with keyboard and mouse)
- Video in other languages: [Japanese](https://youtu.be/U6WL0uhC5oI), [Chinese (Bilibili)](https://www.bilibili.com/video/BV19J1TzrEEV/)
- The engine, referee and renderer are adapted from [meow-ai-arena](https://github.com/chen-006/meow-ai-arena) (MIT), the code behind an AI programming contest series by the Bilibili creator 喵了个猫了个咪了个猫. This game is a modified version of its episode 11, a boomerang battle.

This repository holds all the material from the contest:

- the task and the contestant pack;
- the code the six models submitted, unchanged;
- the referee, the rules engine and the sparring bots;
- the tournament and scoring scripts, per-game results and selected replays;
- the renderer;
- an analysis of how each model worked.

You can reproduce the official contest, or write your own program and take on the six AIs.

**About languages.** This page and the contestant pack ([`workspace_en/`](workspace_en/): guide, rules, code comments and tool messages) are in English. Everything else was written in Chinese and is published as it was, including the models' own notes and code comments, the analysis and the README files in the subfolders. "NIREN" is the game's international name; the Chinese files call it 回溯忍者 ("Rewind Ninja").

## Results

| Rank | Model | Name in the show | Total score | 1v1 win rate | Average place in free-for-all |
|---|---|---|---|---|---|
| 1 | GPT-6.2 Astra | Astra | **3.060** | 76.5% | 2.07 |
| 2 | Claude Fable 5.2 | Fable | **2.638** | 58.3% | 1.82 |
| 3 | Gemini 4 Neon | Neon | **2.164** | 52.1% | 2.48 |
| 4 | GPT-6.2 Sol | Sol | **1.562** | 43.0% | 2.96 |
| 5 | Claude Opus 5.5 | Opus | **1.437** | 35.8% | 2.42 |
| 6 | Gemini 4 Carbon | Carbon | **1.138** | 34.3% | 3.08 |

- **How the total is calculated**: take the average points per game in 1v1 and in free-for-all, divide each by the average of all contestants in that event, and add the two numbers. Win rates and places are for reference only.
- **Full data**: the 1v1 head-to-head table, separate results for public and hidden maps, and kills by technique are in [`results/leaderboard.md`](results/leaderboard.md) (Chinese).

## The rules in short

In a top-down arena, every ninja carries three throwing knives, and one hit is enough to take someone out. You can throw a knife, **Recall** it (call back a knife you threw; it kills on the way back too), **Rewind** yourself (return to where you were 3 seconds ago, bringing your knives with you), kick and dash.

Points per game = kill points + placement points. Kills made with a recalled knife or a kick are worth more. The biggest bonuses go to kicking an opponent and then finishing them with a knife, or kicking them into the path of your own recalled knife. The full rules are in [`workspace_en/RULES.md`](workspace_en/RULES.md).

## What is where

| Folder | Contents |
|---|---|
| [`workspace_en/`](workspace_en/) | The contestant pack in English: `README.md`, `RULES.md`, the rules engine `ninja.hpp`, the referee `arena.cpp`, the local match tool `match.py` and the 5 public maps. Only comments and messages were translated; the code is the same as in `workspace/` |
| [`workspace/`](workspace/) | The original Chinese pack, exactly as the six models received it, minus the compiled programs |
| [`prompt_en.md`](prompt_en.md) | The opening message in English (original: [`prompt.md`](prompt.md)) |
| [`bots/`](bots/README.md) | The final submissions: the `player.cpp` used in the official contest and the `notes.md` each model wrote about its own program |
| [`sparring/`](sparring/README.md) | Source code of the 8 sparring bots in the pack (contestants only got the executables) and the notes written while making them |
| [`engine/`](engine/README.md) | How the rules engine was made: the rewritten parts, the script that assembles them, and the original `dart.hpp`; rule tests |
| [`maps/`](maps/) | The 3 maps kept hidden until the contest (crossyard, longhall, moat) and the map generator |
| [`tournament/`](tournament/README.md) | Scripts that ran, scored and re-checked the official contest; scripts that pick highlights, find kills from out of sight and draw strength curves |
| [`results/`](results/README.md) | Leaderboard, results of all 14,880 games, contest configuration |
| [`replays/`](replays/README.md) | Replays of 100 selected games, plus 5 with kills from out of sight |
| [`renderer/`](renderer/README_en.md) | The Blender renderer that turns replays into video, adapted from the original project. The text overlay it draws is in Chinese |
| [`analysis/`](analysis/README.md) | Minute-by-minute timelines of how the six models worked, and cost estimates |
| [`art/`](art/README.md) | Character art from the Chinese (Bilibili) video. The English and Japanese videos use different character designs |
| [`docs/设计文档.md`](docs/设计文档.md) | The rules design document with tuning records (not shown to contestants before the contest) |
| [`CONDITIONS.md`](CONDITIONS.md) | Contest environment, isolation, and the check for rule violations |

## Getting started

The referee isolates contestants' programs with Windows AppContainer, so it **runs on Windows 10 / 11 only**. You need:

- Python 3.10 or later;
- g++. The portable [w64devkit](https://github.com/skeeto/w64devkit/releases) is recommended: add its `bin` folder to PATH, or set the environment variable `CXX`.

1. Compile the referee and the 8 sparring bots into `workspace_en\`:

   ```bat
   python build_engine.py --lang en
   ```

2. Watch two AIs play a game. The replay is saved in `workspace_en\replays\`:

   ```bat
   cd workspace_en
   python match.py play ..\bots\gpt-6.2-astra\player.cpp ..\bots\claude-fable-5.2\player.cpp
   ```

3. Challenge the AIs with your own program. Read `README.md` and `RULES.md` in `workspace_en` first, and start from `template.cpp`:

   ```bat
   copy template.cpp player.cpp
   python match.py check player.cpp
   python match.py duel player.cpp ..\bots\gpt-6.2-astra\player.cpp --games 20 --workers 2
   python match.py ffa player.cpp ..\bots\gpt-6.2-astra\player.cpp ..\bots\claude-fable-5.2\player.cpp ..\bots\gemini-4-neon\player.cpp --games 8 --workers 2
   ```

   `.cpp` files are compiled automatically, the same way as in the official contest. Refer to sparring bots by name: `weak`, `weak2`, `mid`, `mid2`, `strong`, `strong2`, `strong3`, `strong4`.

4. Want an AI to take the challenge? Give it the message in [`prompt_en.md`](prompt_en.md).

5. To reproduce the official contest, see [`tournament/README.md`](tournament/README.md) (Chinese; it uses the original `workspace\`, so run `python build_engine.py` without `--lang` first). All 14,880 games took us 38 minutes on a 16-thread machine, running 4 games at a time.

6. To render replays into video you need Blender; see [`renderer/README_en.md`](renderer/README_en.md).

## How the contest was run

- **Writing the programs**: the six worked in three batches of two, each batch from two different companies: Sol + Fable, then Opus + Carbon, then Astra + Neon. Each had its own clean folder and 90 minutes, and could not submit during the first 70. Programs had 10 ms of CPU per step, and contestants could run at most 2 local games at a time.
- **Tools**: the two GPT models used the Codex desktop app, the two Claude models the Code tab of the Claude desktop app, and the two Gemini models Antigravity. All worked in interactive windows at the highest reasoning level each offered; see [`CONDITIONS.md`](CONDITIONS.md) (Chinese).
- **Rule violations**: reading any file outside their own folder would have voided the result. Their activity logs were checked item by item afterwards, and none of the six had done so.
- **The official contest**: 8 maps (5 public, 3 hidden). In 1v1, every pair played 100 games on each map; in free-for-all, every group of four played 24 games on each map. In the first run, two batches (both on the map moat) had 6 single-step timeouts in total. Following the procedure set before the contest, those batches were replayed in full and the timeouts did not recur; see [`results/refault_log.jsonl`](results/refault_log.jsonl). The final results contain no timeouts, invalid outputs or crashes.

## Disclosures

- The AIs do not play in real time. Each one wrote a program in advance, and a referee program ran the games.
- The engine was modified with help from Claude. That work was completely isolated from the Claude models that competed. The numbers in the rules were tuned before the contest using several sparring bots; the process is in [`docs/设计文档.md`](docs/设计文档.md) (Chinese).
- All contestant code was generated by the models and not changed by the organizers. The organizers wrote the task, the rules and the referee.
- Costs are converted from subscription usage limits; they are not money actually billed. See [`analysis/cost_summary.md`](analysis/cost_summary.md) (Chinese).
- This contest compares programs written for one game. It is not an overall ranking of the models.
- Model and company names are used only to identify the contestants and do not imply endorsement or participation by those companies.

## License

[MIT](LICENSE).

- The parts adapted from meow-ai-arena (the reused sections of the engine, the referee, the local match tools and the renderer) keep the original copyright and license notice; see [`LICENSE-meow-ai-arena.txt`](LICENSE-meow-ai-arena.txt).
- The character art in `art/` and the `bl_*` voxel characters are based on the character designs of the original project: **character design reference: 小叶子XIYZ (Bilibili); art and production: 喵了个猫了个咪了个猫**; original project: https://github.com/chen-006/meow-ai-arena
- Third-party dependencies (Blender, ffmpeg and others) are not included and are used under their own licenses; see [`renderer/THIRD_PARTY_NOTICES.md`](renderer/THIRD_PARTY_NOTICES.md).

## Thanks

Thanks to the Bilibili creator 喵了个猫了个咪了个猫 for the AI programming contest series and the open-source repository meow-ai-arena. The gameplay, referee and rendering pipeline here are all built on that work.
