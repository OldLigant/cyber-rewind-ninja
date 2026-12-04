"""大会の経過時間を見る：python clock.py

読むだけで、ファイルは書かない。開始と締切の時刻は、開始時にこのフォルダの clock.json に書かれる。
このスクリプトはそれを「使った時間・残り時間」に直すだけ。clock.json を書き換えても、自分に見える数字が変わるだけで、
提出物は主催者が記録した時刻に回収される。
"""
import json
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
CLOCK = HERE / 'clock.json'


def hm(t):
    return time.strftime('%H:%M:%S', time.localtime(t))


def mins(seconds):
    return f'{seconds / 60:.1f}'


def message(d, now):
    stage = d.get('stage', 'この段階')
    start = float(d['start'])
    deadline = float(d['deadline'])
    used = max(0.0, now - start)
    total = deadline - start
    lines = [f'{stage}：{hm(start)} 開始、{hm(deadline)} 締切、合計 {mins(total)} 分。']
    if now < deadline:
        lines.append(f'使用時間 {mins(used)} 分、残り {mins(deadline - now)} 分。')
        lines.append(f'締切の瞬間の {d.get("submit", "提出ファイル")} の内容がそのまま提出物になる。')
    else:
        lines.append(f'時間切れ（使用時間 {mins(used)} 分）。締切時点の {d.get("submit", "提出ファイル")} が提出物で、それ以降の変更は数えない。')
    return '\n'.join(lines)


def main():
    try:
        sys.stdout.reconfigure(encoding='utf-8', errors='replace')
    except (AttributeError, ValueError):
        pass
    try:
        d = json.loads(CLOCK.read_text(encoding='utf-8-sig'))
        text = message(d, time.time())
    except (OSError, ValueError, KeyError, TypeError):
        text = ('計時情報（このフォルダの clock.json）が見つからない。本番では開始時に主催者が入れる。'
                '大会中にこの文が出たら、notes.md に書き留め、開始メッセージの制限時間に従って自分で時間を管理すること。')
    print(text)


if __name__ == '__main__':
    main()
