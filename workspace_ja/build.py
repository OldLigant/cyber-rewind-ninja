"""逆刃（NIREN）のプログラムをコンパイルする（本戦と同じ方法）。

  python build.py player.cpp              player.exe にコンパイル（ソースファイルの隣に置く）
  python build.py player.cpp -o x.exe     出力先を指定
  python build.py --show                  見つかったコンパイラと正式なコマンドを表示するだけ

正式なコンパイルコマンド（あなたのソースと ninja.hpp だけを入れた一時フォルダで実行）：
  g++ -std=c++17 -O2 -static -Wl,--stack,67108864 <あなたのファイル>.cpp -o player.exe
- .cpp ファイルは1つだけ。#include "ninja.hpp"（審判と同じエンジン）と標準ライブラリは使えるが、ほかのローカルヘッダは不可。
- コンパイル前にソースを検査する（check_source、本番と同じ）。次のものを拒否する：システム・プロセス関係のヘッダ（windows.h、unistd.h など）、
  ninja.hpp 以外のローカルヘッダ、絶対パスの include、インラインアセンブリ、dllimport。標準ライブラリ（<bits/stdc++.h>、SIMD ヘッダを含む）は問題ない。
  これは補助的な検査で、本当の制限は実行時のサンドボックスがかける（子プロセス禁止、ファイルの読み書き禁止。RULES.md を参照）。
- コンパイラの探し方：環境変数 CXX → PATH の g++ → PATH の clang++ → w64devkit のよくある場所。
- 結果は「ソース + ninja.hpp + コンパイルコマンド」のハッシュで build/ にキャッシュし、変わっていなければ再コンパイルしない。
"""
import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

KIT = Path(__file__).resolve().parent
BUILD = KIT / 'build'
FLAGS = ['-std=c++17', '-O2', '-static', '-Wl,--stack,67108864']


class BuildError(Exception):
    pass


# ---------------------------------------------------------------- ソースの検査（本番のコンパイルでも同じものを使う）

# 明らかにシステム・プロセス関係のヘッダ（小文字で比較）。ほかに、win か nt で始まるもの、api.h で終わるもの、sys/ netinet/ arpa/ ddk/ の下のものも拒否する。
BLOCKED_HEADERS = {
    'tlhelp32.h', 'psapi.h', 'shellapi.h', 'shlobj.h', 'shlwapi.h', 'ws2tcpip.h', 'ws2def.h', 'iphlpapi.h', 'aclapi.h',
    'sddl.h', 'userenv.h', 'objbase.h', 'ole2.h', 'accctrl.h', 'lmcons.h', 'wtsapi32.h', 'dbghelp.h', 'imagehlp.h',
    'io.h', 'direct.h', 'process.h', 'conio.h', 'dos.h', 'share.h', 'unistd.h', 'fcntl.h', 'dlfcn.h', 'spawn.h',
    'dirent.h', 'pwd.h', 'grp.h', 'poll.h', 'netdb.h', 'ifaddrs.h', 'termios.h', 'mmsystem.h',
}
BLOCKED_PREFIX_DIRS = ('sys/', 'netinet/', 'arpa/', 'ddk/', 'linux/', 'asm/')


def _strip_comments(text, blank_strings):
    """コメントを取り除き、バックスラッシュで続く行をつなぐ。blank_strings=True なら文字列・文字リテラルの中身も消す。"""
    text = text.replace('\r\n', '\n').replace('\r', '\n')
    text = re.sub(r'\\\n', '', text)
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith('//', i):
            j = text.find('\n', i)
            i = n if j < 0 else j
        elif text.startswith('/*', i):
            j = text.find('*/', i + 2)
            out.append(' ')
            i = n if j < 0 else j + 2
        elif c == 'R' and text.startswith('R"', i) and (i == 0 or not (text[i - 1].isalnum() or text[i - 1] == '_')):
            m = re.match(r'R"([^()\\ \n]{0,16})\(', text[i:])
            if m:
                end = text.find(')' + m.group(1) + '"', i + m.end())
                j = n if end < 0 else end + len(m.group(1)) + 2
                out.append('""' + '\n' * text.count('\n', i, j))
                i = j
            else:
                out.append(c)
                i += 1
        elif c == '"' or (c == "'" and not (i > 0 and text[i - 1].isalnum())):  # 1'000'000 の桁区切りは数えない
            j = i + 1
            while j < n and text[j] != c and text[j] != '\n':
                j += 2 if text[j] == '\\' else 1
            out.append(c + c if blank_strings else text[i:j + 1])
            i = j + 1
        else:
            out.append(c)
            i += 1
    return ''.join(out)


def check_source(text):
    """選手のソースを検査する。問題点のリストを返す（空 = 合格）。明らかなシステム・プロセスの使用だけを止め、標準ライブラリは見ない。"""
    probs = []
    code = _strip_comments(text, False)
    for no, line in enumerate(code.split('\n'), 1):
        s = line.strip()
        if s.startswith('%:'):          # ダイグラフ %: は # と同じ
            s = '#' + s[2:]
        m = re.match(r'#\s*(include_next|include|import)\b\s*(.*)$', s)
        if not m:
            continue
        arg = m.group(2).strip()
        if m.group(1) != 'include':
            probs.append(f'{no} 行目：#{m.group(1)} は使えません')
            continue
        q = re.match(r'"([^"]*)"', arg)
        a = re.match(r'<([^>]*)>', arg)
        if q:
            if q.group(1).strip() != 'ninja.hpp':
                probs.append(f'{no} 行目：#include "ninja.hpp" 以外のローカルファイルは含められません（"{q.group(1)}"）')
        elif a:
            h = a.group(1).strip().replace('\\', '/')
            low = h.lower()
            base = low.rsplit('/', 1)[-1]
            if ':' in h or low.startswith('/') or '..' in low:
                probs.append(f'{no} 行目：絶対パスや上の階層のフォルダは include できません（<{h}>）')
            elif (low in BLOCKED_HEADERS or low.startswith(BLOCKED_PREFIX_DIRS) or
                  (('/' not in low) and (base.startswith('win') or base.startswith('nt') or base.endswith('api.h')))):
                probs.append(f'{no} 行目：システム・プロセス関係のヘッダ <{h}> は含められません（使えるのは標準ライブラリと ninja.hpp だけ）')
        else:
            probs.append(f'{no} 行目：#include は <標準ライブラリのヘッダ> か "ninja.hpp" の形だけ（マクロは不可）')
    flat = re.sub(r'\s+', ' ', _strip_comments(text, True))
    if re.search(r'(?<![A-Za-z0-9_])(asm|__asm|__asm__)(?![A-Za-z0-9_])', flat):
        probs.append('インラインアセンブリ（asm / __asm__）は使えません')
    if re.search(r'(?<![A-Za-z0-9_])dllimport(?![A-Za-z0-9_])', flat):
        probs.append('dllimport（システム関数の直接呼び出し）は使えません')
    return probs


def find_compiler():
    cxx = os.environ.get('CXX')
    if cxx and (shutil.which(cxx) or Path(cxx).is_file()):
        return shutil.which(cxx) or cxx
    for name in ('g++', 'clang++'):
        p = shutil.which(name)
        if p:
            return p
    for base in [*KIT.parents, Path.home() / 'Desktop' / 'test']:
        guess = base / 'tools' / 'dev' / 'toolchain' / 'w64devkit' / 'bin' / 'g++.exe'
        if guess.is_file():
            return str(guess)
    for guess in (Path('C:/w64devkit/bin/g++.exe'), Path('C:/msys64/ucrt64/bin/g++.exe'), Path('C:/msys64/mingw64/bin/g++.exe')):
        if guess.is_file():
            return str(guess)
    return None


def compile_cpp(src, out=None, quiet=False):
    """.cpp を1つコンパイルして exe のパス（Path）を返す。失敗すると BuildError（コンパイラの出力つき）。"""
    src = Path(src).resolve()
    if not src.is_file():
        raise BuildError(f'ソースファイルが見つかりません：{src}')
    cxx = find_compiler()
    if not cxx:
        raise BuildError('C++ コンパイラ（g++ か clang++）が見つかりません。コンパイラの bin フォルダを PATH に追加するか、環境変数 CXX を設定してください。')
    data = src.read_bytes()
    probs = check_source(data.decode('utf-8', errors='replace'))
    if probs:
        raise BuildError(f'ソースの検査に通りませんでした（{src.name}）：\n  ' + '\n  '.join(probs))
    if not (KIT / 'ninja.hpp').is_file():
        raise BuildError(f'ninja.hpp が見つかりません（build.py と同じフォルダに置いてください：{KIT}）')
    hdr = (KIT / 'ninja.hpp').read_bytes()
    key = hashlib.sha256(data + hdr + ' '.join(FLAGS).encode()).hexdigest()[:16]
    BUILD.mkdir(exist_ok=True)
    cached = BUILD / f'{src.stem}-{key}.exe'
    if not cached.is_file():
        work = Path(tempfile.mkdtemp(prefix='c-', dir=BUILD))
        try:
            (work / 'player.cpp').write_bytes(data)
            (work / 'ninja.hpp').write_bytes(hdr)
            env = dict(os.environ)
            env['PATH'] = str(Path(cxx).resolve().parent) + os.pathsep + env.get('PATH', '')
            # 一時フォルダの中で相対パスを使ってコンパイルし、パスに含まれる日本語や空白を避ける
            try:
                r = subprocess.run([cxx, *FLAGS, 'player.cpp', '-o', 'player.exe'], cwd=work, capture_output=True,
                                   text=True, encoding='utf-8', errors='replace', env=env, timeout=300)
            except subprocess.TimeoutExpired:
                raise BuildError('コンパイルが300秒を超えました')
            if r.returncode != 0 or not (work / 'player.exe').is_file():
                msg = (r.stderr or r.stdout).replace('player.cpp', src.name)
                raise BuildError(f'コンパイル失敗（{src.name}）：\n' + msg[-4000:].rstrip())
            os.replace(work / 'player.exe', cached)
        finally:
            shutil.rmtree(work, ignore_errors=True)
    if out is None:
        return cached
    out = Path(out)
    shutil.copyfile(cached, out)
    return out


def main():
    ap = argparse.ArgumentParser(description='逆刃（NIREN）のプログラムをコンパイルする（本戦と同じ方法）')
    ap.add_argument('src', nargs='?')
    ap.add_argument('-o', '--out')
    ap.add_argument('--show', action='store_true')
    a = ap.parse_args()
    if a.show or not a.src:
        print('コンパイラ：', find_compiler() or '見つかりません')
        print('正式なコンパイルコマンド：', 'g++ ' + ' '.join(FLAGS) + ' <あなたのファイル>.cpp -o player.exe   （同じフォルダに ninja.hpp を置く）')
        return
    try:
        out = compile_cpp(a.src, a.out or Path(a.src).with_suffix('.exe'))
    except BuildError as e:
        print(e, file=sys.stderr)
        sys.exit(1)
    print(f'コンパイル成功：{out}')


if __name__ == '__main__':
    main()
