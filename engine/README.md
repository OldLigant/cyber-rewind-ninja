# 规则引擎是怎么来的

选手、裁判、渲染器用的都是同一份规则引擎：单个头文件 [`workspace/ninja.hpp`](../workspace/ninja.hpp)。它由下面这些拼出来：

| 文件 | 内容 |
|---|---|
| `original/dart.hpp` | 原项目 meow-ai-arena 第 11 集《回旋镖大作战》的引擎（MIT，原样）。整数工具、地图、撞墙、选手工具函数这几段直接沿用 |
| `part_head.hpp`、`part_config.hpp`、`part_core.hpp`、`part_main.hpp` | 改写的部分：三把飞刀、飞刀回溯、自身回溯、踢击、冲刺、视野遮挡、过载装置、计分 |
| `build_header.py` | 拼装脚本。按行号从 `original/dart.hpp` 取沿用的几段，和 `part_*.hpp` 拼成 `workspace/ninja.hpp` |
| `tests/` | 规则自测 |

重新拼一遍：

```bat
python engine\build_header.py
```

拼出来的 `ninja.hpp` 应该和仓库里的那份一字不差，比赛时用的就是这一份。规则数值（刀速、冷却、视野等）是怎么定的，见 [`../docs/设计文档.md`](../docs/设计文档.md)。
