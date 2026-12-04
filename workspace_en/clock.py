"""Show the contest time: python clock.py

Read-only, writes no files. The start and deadline are written to clock.json in this directory when the contest begins;
this script only converts them into time used and time left. Changing clock.json only changes the numbers you see;
submissions are still collected at the time recorded by the organizers.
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
    stage = d.get('stage', 'This stage')
    start = float(d['start'])
    deadline = float(d['deadline'])
    used = max(0.0, now - start)
    total = deadline - start
    lines = [f'{stage}: started {hm(start)}, deadline {hm(deadline)}, {mins(total)} minutes in all.']
    if now < deadline:
        lines.append(f'{mins(used)} minutes used, {mins(deadline - now)} minutes left.')
        lines.append(f'Whatever {d.get("submit", "your submission")} contains at the deadline is what you submit.')
    else:
        lines.append(f'Time is up ({mins(used)} minutes used). {d.get("submit", "Your submission")} as it was at the deadline is your submission; later changes do not count.')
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
        text = ('No timing information found (clock.json in this directory). In the contest the organizers put it here at the start;'
                ' if you see this during the contest, make a note of it in notes.md and keep track of the time limit in the opening message yourself.')
    print(text)


if __name__ == '__main__':
    main()
