# -*- coding: utf-8 -*-
"""一键编译：裁判 workspace/arena.exe，和 8 个陪练 workspace/bots/*.exe（和当时发给选手的选手包一样）。

需要 Windows 和 g++。找编译器的办法同 workspace/build.py：环境变量 CXX → PATH 里的 g++ / clang++ → 常见的 w64devkit 位置。
用法：python build_engine.py
六位 AI 的程序不用先编：match.py 拿到 .cpp 会按正式比赛的方式自动编译（缓存在 workspace/build/）。
"""
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent
WS = ROOT / 'workspace'
SP = ROOT / 'sparring'
sys.path.insert(0, str(WS))
import build  # noqa: E402  选手包里的编译工具，编译参数和正式比赛一样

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
        sys.exit('裁判 arena.exe 用 Windows 的 AppContainer 隔离选手程序，只能在 Windows 上编译和运行。')
    cxx = build.find_compiler()
    if not cxx:
        sys.exit('没有找到 g++。装好 w64devkit（或 MinGW-w64），把 bin 目录加进 PATH，或设置环境变量 CXX。')
    print('编译器：' + cxx)
    # 裁判：复制到纯英文的临时目录再编，避开路径里的中文
    with tempfile.TemporaryDirectory() as tmp:
        for name in ('arena.cpp', 'ninja.hpp'):
            shutil.copy(WS / name, Path(tmp) / name)
        print('编译裁判 arena.exe ...')
        r = subprocess.run([cxx, '-std=c++17', '-O2', '-static', 'arena.cpp', '-o', 'arena.exe',
                            '-lshell32', '-luserenv', '-ladvapi32'], cwd=tmp, capture_output=True, text=True)
        if r.returncode or not (Path(tmp) / 'arena.exe').is_file():
            sys.exit('裁判编译失败：\n' + (r.stderr or r.stdout)[-3000:])
        shutil.copy(Path(tmp) / 'arena.exe', WS / 'arena.exe')
    (WS / 'bots').mkdir(exist_ok=True)
    for name, src in SPARRING.items():
        print('编译陪练 %-8s ← %s' % (name, src.name))
        exe = build.compile_cpp(src, quiet=True)
        shutil.copy(exe, WS / 'bots' / (name + '.exe'))
    print('好了。试一局：cd workspace，然后 python match.py play ..\\bots\\gpt-6.2-astra\\player.cpp ..\\bots\\claude-fable-5.2\\player.cpp')


if __name__ == '__main__':
    main()
