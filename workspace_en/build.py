"""Compile a NIREN program (the same way as the official contest).

  python build.py player.cpp              compile to player.exe (next to the source file)
  python build.py player.cpp -o x.exe     choose the output
  python build.py --show                  only show the compiler found and the official command

Official compile command (run in a temporary directory with only your source file and ninja.hpp):
  g++ -std=c++17 -O2 -static -Wl,--stack,67108864 <your file>.cpp -o player.exe
- It must be a single .cpp file. It may #include "ninja.hpp" (the same engine the referee uses) and the standard library, but no other local headers.
- The source is checked before compiling (check_source, the same as in the official build). It rejects system / process headers (windows.h, unistd.h and so on),
  local headers other than ninja.hpp, absolute include paths, inline assembly and dllimport. The standard library (including <bits/stdc++.h> and SIMD headers) is not affected.
  This is only an auxiliary check; the real limits are enforced by the sandbox at run time (no child processes, no file access; see RULES.md).
- How the compiler is found: environment variable CXX, then g++ in PATH, then clang++ in PATH, then common w64devkit locations.
- Results are cached in build/ by the hash of source + ninja.hpp + compile command; nothing is recompiled unless it changed.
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


# ---------------------------------------------------------------- source check (the official build uses this one too)

# Obvious system / process headers (compared in lower case). Headers that start with win or nt or end with api.h, and headers under sys/ netinet/ arpa/ ddk/, are rejected too.
BLOCKED_HEADERS = {
    'tlhelp32.h', 'psapi.h', 'shellapi.h', 'shlobj.h', 'shlwapi.h', 'ws2tcpip.h', 'ws2def.h', 'iphlpapi.h', 'aclapi.h',
    'sddl.h', 'userenv.h', 'objbase.h', 'ole2.h', 'accctrl.h', 'lmcons.h', 'wtsapi32.h', 'dbghelp.h', 'imagehlp.h',
    'io.h', 'direct.h', 'process.h', 'conio.h', 'dos.h', 'share.h', 'unistd.h', 'fcntl.h', 'dlfcn.h', 'spawn.h',
    'dirent.h', 'pwd.h', 'grp.h', 'poll.h', 'netdb.h', 'ifaddrs.h', 'termios.h', 'mmsystem.h',
}
BLOCKED_PREFIX_DIRS = ('sys/', 'netinet/', 'arpa/', 'ddk/', 'linux/', 'asm/')


def _strip_comments(text, blank_strings):
    """Remove comments and join backslash-continued lines; with blank_strings=True also blank out string / character literals."""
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
        elif c == '"' or (c == "'" and not (i > 0 and text[i - 1].isalnum())):  # the digit separator in 1'000'000 does not count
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
    """Check the source of a contestant. Returns a list of problems (empty = passed). Only blocks obvious system / process usage and ignores the standard library."""
    probs = []
    code = _strip_comments(text, False)
    for no, line in enumerate(code.split('\n'), 1):
        s = line.strip()
        if s.startswith('%:'):          # the digraph %: is the same as #
            s = '#' + s[2:]
        m = re.match(r'#\s*(include_next|include|import)\b\s*(.*)$', s)
        if not m:
            continue
        arg = m.group(2).strip()
        if m.group(1) != 'include':
            probs.append(f'Line {no}: #{m.group(1)} is not allowed')
            continue
        q = re.match(r'"([^"]*)"', arg)
        a = re.match(r'<([^>]*)>', arg)
        if q:
            if q.group(1).strip() != 'ninja.hpp':
                probs.append(f'Line {no}: only #include "ninja.hpp" is allowed, no other local files ("{q.group(1)}")')
        elif a:
            h = a.group(1).strip().replace('\\', '/')
            low = h.lower()
            base = low.rsplit('/', 1)[-1]
            if ':' in h or low.startswith('/') or '..' in low:
                probs.append(f'Line {no}: absolute paths and parent directories are not allowed in includes (<{h}>)')
            elif (low in BLOCKED_HEADERS or low.startswith(BLOCKED_PREFIX_DIRS) or
                  (('/' not in low) and (base.startswith('win') or base.startswith('nt') or base.endswith('api.h')))):
                probs.append(f'Line {no}: system / process header <{h}> is not allowed (only the standard library and ninja.hpp)')
        else:
            probs.append(f'Line {no}: #include must be written as <standard header> or "ninja.hpp" (no macros)')
    flat = re.sub(r'\s+', ' ', _strip_comments(text, True))
    if re.search(r'(?<![A-Za-z0-9_])(asm|__asm|__asm__)(?![A-Za-z0-9_])', flat):
        probs.append('Inline assembly (asm / __asm__) is not allowed')
    if re.search(r'(?<![A-Za-z0-9_])dllimport(?![A-Za-z0-9_])', flat):
        probs.append('dllimport (calling system functions directly) is not allowed')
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
    """Compile one .cpp and return the exe path (Path). Raises BuildError on failure (with the compiler output)."""
    src = Path(src).resolve()
    if not src.is_file():
        raise BuildError(f'Source file not found: {src}')
    cxx = find_compiler()
    if not cxx:
        raise BuildError('No C++ compiler found (g++ or clang++). Add its bin directory to PATH or set the environment variable CXX.')
    data = src.read_bytes()
    probs = check_source(data.decode('utf-8', errors='replace'))
    if probs:
        raise BuildError(f'Source check failed ({src.name}):\n  ' + '\n  '.join(probs))
    if not (KIT / 'ninja.hpp').is_file():
        raise BuildError(f'ninja.hpp not found (it should be in the same directory as build.py: {KIT})')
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
            # compile in a temporary directory with relative paths, to avoid non-ASCII characters and spaces in the path
            try:
                r = subprocess.run([cxx, *FLAGS, 'player.cpp', '-o', 'player.exe'], cwd=work, capture_output=True,
                                   text=True, encoding='utf-8', errors='replace', env=env, timeout=300)
            except subprocess.TimeoutExpired:
                raise BuildError('Compilation took more than 300 seconds')
            if r.returncode != 0 or not (work / 'player.exe').is_file():
                msg = (r.stderr or r.stdout).replace('player.cpp', src.name)
                raise BuildError(f'Compilation failed ({src.name}):\n' + msg[-4000:].rstrip())
            os.replace(work / 'player.exe', cached)
        finally:
            shutil.rmtree(work, ignore_errors=True)
    if out is None:
        return cached
    out = Path(out)
    shutil.copyfile(cached, out)
    return out


def main():
    ap = argparse.ArgumentParser(description='Compile a NIREN program (the same way as the official contest)')
    ap.add_argument('src', nargs='?')
    ap.add_argument('-o', '--out')
    ap.add_argument('--show', action='store_true')
    a = ap.parse_args()
    if a.show or not a.src:
        print('Compiler:', find_compiler() or 'not found')
        print('Official compile command:', 'g++ ' + ' '.join(FLAGS) + ' <your file>.cpp -o player.exe   (with ninja.hpp in the same directory)')
        return
    try:
        out = compile_cpp(a.src, a.out or Path(a.src).with_suffix('.exe'))
    except BuildError as e:
        print(e, file=sys.stderr)
        sys.exit(1)
    print(f'Compiled: {out}')


if __name__ == '__main__':
    main()
