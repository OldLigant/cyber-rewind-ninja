# -*- coding: utf-8 -*-
"""一键编译：裁判 workspace/arena.exe，和 8 个陪练 workspace/bots/*.exe（和当时发给选手的选手包一样）。

需要 Windows 和 g++。找编译器的办法同 workspace/build.py：环境变量 CXX → PATH 里的 g++ / clang++ → 常见的 w64devkit 位置。
用法：python build_engine.py               编到 workspace/（中文原版）
      python build_engine.py --lang en     compile into workspace_en/ (English contestant pack)
      python build_engine.py --lang ja     workspace_ja/ にコンパイル（日本語の選手パック）
六位 AI 的程序不用先编：match.py 拿到 .cpp 会按正式比赛的方式自动编译（缓存在 workspace/build/）。
"""
import argparse
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent
ap = argparse.ArgumentParser(description='Compile the referee (arena.exe) and the 8 sparring bots.')
ap.add_argument('--lang', choices=['zh', 'en', 'ja'], default='zh', help='zh: workspace/ (default), en: workspace_en/, ja: workspace_ja/')
LANG = ap.parse_args().lang if __name__ == '__main__' else 'zh'
WS = ROOT / ('workspace' if LANG == 'zh' else 'workspace_' + LANG)
SP = ROOT / 'sparring'
sys.path.insert(0, str(WS))
import build  # noqa: E402  选手包里的编译工具，编译参数和正式比赛一样

MSG = {
    'zh': {'win': '裁判 arena.exe 用 Windows 的 AppContainer 隔离选手程序，只能在 Windows 上编译和运行。',
           'cxx': '没有找到 g++。装好 w64devkit（或 MinGW-w64），把 bin 目录加进 PATH，或设置环境变量 CXX。',
           'found': '编译器：', 'arena': '编译裁判 arena.exe ...', 'fail': '裁判编译失败：', 'bot': '编译陪练 %-8s ← %s', 'ok': '好了。试一局：cd %s，然后 '},
    'en': {'win': 'The referee arena.exe isolates programs with Windows AppContainer, so it compiles and runs on Windows only.',
           'cxx': 'g++ not found. Install w64devkit (or MinGW-w64) and add its bin folder to PATH, or set the environment variable CXX.',
           'found': 'Compiler: ', 'arena': 'Compiling the referee arena.exe ...', 'fail': 'The referee failed to compile:', 'bot': 'Compiling sparring bot %-8s <- %s', 'ok': 'Done. To play a game: cd %s, then '},
    'ja': {'win': '審判 arena.exe は Windows の AppContainer でプログラムを隔離するため、Windows でしかコンパイル・実行できません。',
           'cxx': 'g++ が見つかりません。w64devkit（または MinGW-w64）の bin フォルダを PATH に追加するか、環境変数 CXX を設定してください。',
           'found': 'コンパイラ：', 'arena': '審判 arena.exe をコンパイル中 ...', 'fail': '審判のコンパイルに失敗しました：', 'bot': '練習相手をコンパイル中 %-8s ← %s', 'ok': '完了。1試合やってみるには：cd %s のあと '},
}[LANG]

# 选手包里的陪练名字 → 源码（weak 就是 template.cpp 编出来的）
SPARRING = {
    'weak': WS / 'template.cpp',
    'weak2': SP / 'mid_los.cpp',
    'mid': SP / 'strong_sol_v08f.cpp',
    'mid2': SP / 'strong_opus_v08f.cpp',
    'strong': SP / 'strong_fable_v08f.cpp',
    'strong2': SP / 'strong_astra_v08f.cpp',
    'strong3': SP / 'strong_neon_v08f.cpp',
    'strong4': SP / 'strong_carbon_v08f_t.cpp',
}


def main():
    if sys.platform != 'win32':
        sys.exit(MSG['win'])
    cxx = build.find_compiler()
    if not cxx:
        sys.exit(MSG['cxx'])
    print(MSG['found'] + cxx)
    # 裁判：复制到纯英文的临时目录再编，避开路径里的中文
    with tempfile.TemporaryDirectory() as tmp:
        for name in ('arena.cpp', 'ninja.hpp'):
            shutil.copy(WS / name, Path(tmp) / name)
        print(MSG['arena'])
        r = subprocess.run([cxx, '-std=c++17', '-O2', '-static', 'arena.cpp', '-o', 'arena.exe',
                            '-lshell32', '-luserenv', '-ladvapi32'], cwd=tmp, capture_output=True, text=True)
        if r.returncode or not (Path(tmp) / 'arena.exe').is_file():
            sys.exit(MSG['fail'] + '\n' + (r.stderr or r.stdout)[-3000:])
        shutil.copy(Path(tmp) / 'arena.exe', WS / 'arena.exe')
    (WS / 'bots').mkdir(exist_ok=True)
    for name, src in SPARRING.items():
        print(MSG['bot'] % (name, src.name))
        exe = build.compile_cpp(src, quiet=True)
        shutil.copy(exe, WS / 'bots' / (name + '.exe'))
    print(MSG['ok'] % WS.name + 'python match.py play ..\\bots\\gpt-6.2-astra\\player.cpp ..\\bots\\claude-fable-5.2\\player.cpp')


if __name__ == '__main__':
    main()
