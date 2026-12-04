// arena.cpp: the NIREN referee / match program (Windows). All rules come from ninja.hpp.
// Adapted from arena.cpp in episode 11 of meow-ai-arena (MIT license): process management, timing, sandbox and fault handling are unchanged, only the game-specific parts were changed.
// (That one came from the arena.cpp of the racing game: sandbox, Job Object, CPU timing, reader threads and fault handling unchanged, only the game-specific parts changed.)
//
// Build: g++ -std=c++17 -O2 -static arena.cpp -o arena.exe -lshell32 -luserenv -ladvapi32
//
// Usage:
//   arena play <exe path> <exe path> [...] [options]
//       Plays one game (one round). The number of programs must equal the players of the event (MODE 0 = 1v1 -> 2, 1 = four-player free-for-all -> 4, 2 = 4v4 -> 8),
//       order = seat number. The same exe may be given several times (each is a separate process). The engine assigns the teams (4v4: seats 0..3 and seats 4..7).
//       Options: --seed S (default 1)  --mode 0|1|2 (same as --cfg MODE=)  --names n0,n1,...  --replay file  --json file
//       Without --json the result JSON goes to standard output; a readable one-line summary goes to standard error as well.
//   arena batch [options] < tasks
//       Tasks (UTF-8): lines "BOT <index> <name> <path>" (no spaces in the name, spaces in the path are fine),
//                     or "BOTCMD <index> <name> <whole command line>" (for testing; no sandbox, no limit on processes)
//                     and lines "GAME <game> <seed> <index,index,...> [KEY=VAL ...]"
//                       The number of indices = the players of MODE in this game (2 / 4 / 8), order = seat number; the same index may appear several times;
//                       KEY=VAL applies only to this game (overrides the common --cfg).
//                       Example: GAME 0 5 0,1 MODE=0       GAME 1 5 0,1,2,3 MODE=1
//       Every finished game prints one line of JSON to standard output (in order of completion). Fatal errors print a line "X description", exit code 3.
//       Options: --workers K (games in parallel, default logical CPU cores / 8, at least 1: up to 8 processes per game)
//             --replay-dir directory (replays are written as g<game>.txt)
//   arena calib            print the "cycles per CPU millisecond" of this machine
//   Common options:
//     --step-ms 10         CPU budget per step (ms, CPU time of the contestant's process tree)
//     --first-ms 1000      CPU budget of step 0 (from process start, including reading the opening information and init)
//     --wall-ms 1000       wall clock limit per step: a reply that arrives after the deadline -> "not responding", the process tree is terminated and does nothing from then on
//     --first-wall-ms 5000 wall clock limit of step 0
//     --max-timeouts 20    when timeouts reach this total -> the process tree is terminated and does nothing from then on (0 = unlimited)
//     --mem-mb 1024        memory limit of each program's process tree (MB, total committed memory of the Job Object, 0 = unlimited)
//     --max-procs 1        limit on simultaneous processes per program (1 = cannot create child processes; 0 = unlimited, testing only)
//     --sandbox appcontainer|none
//                          appcontainer (default): AppContainers from a fixed pool of identities (8 parallel slots x 8 seats): low integrity level, no network,
//                          can read only system directories and its own copy of the program, cannot open the referee or the processes of other programs; program directories are cleaned up after the game, identities are kept. none: no isolation (default for contestants locally)
//     --stderr-dir dir     standard error of the programs goes to dir/g<game>_p<seat>.txt (at most 1 MB per program and game, discarded by default)
//     --cfg KEY=VAL        change a rule parameter (for example MODE=1, STEPS=400), may be repeated. Checked with cfg_problem
//                          (batch checks again after merging the KEY=VAL of each game); inconsistent parameters are a fatal error
//   Sandbox directory: environment variable DART_BOX_ROOT -> _dart_box\ next to arena.exe -> C:\bench\_dart_box\ (see setup_common).
//   Timing conversion: the environment variable DART_CYCLES_PER_MS can give the "cycles per millisecond" directly.
//
// Replay: header (ninja::replay_header, with a line "LIMITS <step_ms> <first_ms>" after the PLAYER lines) -> every step: S line (state before the step),
//       A line (the actions actually carried out), any E lines (events of this step), any F lines ("F <step> <seat> <kind> <description>", faults of this step)
//       -> final S line -> END line + one RESULT line per player.
//       Kinds of F lines (the same in faults of the result JSON): timeout invalid crash lost flood spawn killed.
//
// Timing: one Job Object per program (active process limit 1 by default). CPU used in a step = sum of the CPU cycles
//       of all processes in the Job when the reply of this step is read - the reading at the previous reply (step 0 counts from 0), read with QueryProcessCycleTime and converted with the cycle rate of this machine.
//       So CPU used secretly between two steps ("while others are thinking") counts toward the next step, and so does the CPU of all threads.
// Characters that are out: the program still receives every step (so it can watch to the end), and is still timed and checked for faults (timeouts, crashes and so on go into the results),
//       but its replies do not affect the game (the engine ignores the actions of characters that are out).
// Timeout (CPU over budget): the action of this step is void (nothing is done, Action.ok=false); the reply is still awaited to stay in sync.
// Invalid output (not exactly the required integers, numbers out of range, line too long, see ninja::parse_action): nothing is done in this step. Empty lines are ignored.
// Crash / exit / closed standard output / not responding / too much output / failed to start: the whole process tree is terminated and does nothing in this and every later step;
//       the character stays in the arena without moving (g.retire).

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <shellapi.h>
#include <userenv.h>

#include "ninja.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#if defined(__x86_64__) || defined(__i386__)
#include <cpuid.h>
#include <x86intrin.h>
#endif

using ninja::i64;
using ninja::MAXP;

namespace {

// -------------------------------------------------------------------- settings and limits

struct Limits {
    double step_ms = 10, first_ms = 1000, wall_ms = 1000, first_wall_ms = 5000;
    int max_timeouts = 20;
    long long mem_mb = 1024;
    int max_procs = 1;
    bool sandbox = true;
};

constexpr size_t MAX_LINE = 1000;             // a line with more characters than this -> invalid
constexpr size_t MAX_PARTIAL = 100000;        // data without a newline collected up to this size -> discarded, counted as one "line too long"
constexpr size_t MAX_PENDING = 64;            // more complete lines than this not yet taken by the referee -> too much output, the process tree is terminated
constexpr size_t MAX_OUT_BYTES = 8u << 20;    // limit on the total bytes of standard output in a game (a normal game of 800 steps is about 20 KB)
constexpr size_t STDERR_CAP = 1u << 20;       // limit on the standard error saved per player and game
constexpr DWORD THREAD_JOIN_MS = 2000;        // limit on waiting for reader threads at the end

Limits g_lim;
ninja::Config g_cfg;  // common parameters (--cfg); each game actually uses Job::cfg (batch can add the KEY=VAL of the game)
std::wstring g_stderr_dir, g_replay_dir;
double g_per_ms = 1;
std::mutex g_out_mu;
std::wstring g_box_root;  // root of the sandbox directories (see setup_common)

void emit(const std::string& line) {
    std::lock_guard<std::mutex> lk(g_out_mu);
    if (std::fputs(line.c_str(), stdout) < 0 || std::fputc('\n', stdout) == EOF || std::fflush(stdout) != 0)
        ExitProcess(4);  // the results cannot be delivered: must not pretend success
}

[[noreturn]] void fatal(const std::string& what) {
    {
        std::lock_guard<std::mutex> lk(g_out_mu);
        std::fputs(("X " + what + "\n").c_str(), stdout);
        std::fflush(stdout);
    }
    std::fflush(nullptr);
    ExitProcess(3);
}

std::wstring widen(const std::string& s) {
    if (s.empty()) return L"";
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), &w[0], n);
    return w;
}

std::string narrow(const std::wstring& w) {
    if (w.empty()) return "";
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), &s[0], n, nullptr, nullptr);
    return s;
}

// Repair any byte string into valid UTF-8: invalid bytes become U+FFFD
std::string utf8_fix(const std::string& s) {
    std::string o;
    o.reserve(s.size());
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        const unsigned char c = (unsigned char)s[i];
        size_t len = 0;
        unsigned cp = 0;
        if (c < 0x80) len = 1, cp = c;
        else if ((c & 0xE0) == 0xC0) len = 2, cp = c & 0x1F;
        else if ((c & 0xF0) == 0xE0) len = 3, cp = c & 0x0F;
        else if ((c & 0xF8) == 0xF0) len = 4, cp = c & 0x07;
        bool ok = len > 0 && i + len <= n;
        for (size_t k = 1; ok && k < len; ++k) {
            const unsigned char d = (unsigned char)s[i + k];
            if ((d & 0xC0) != 0x80) ok = false;
            else cp = (cp << 6) | (d & 0x3F);
        }
        if (ok && ((len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) || (len == 4 && (cp < 0x10000 || cp > 0x10FFFF)) ||
                   (cp >= 0xD800 && cp <= 0xDFFF)))
            ok = false;
        if (ok) {
            o.append(s, i, len);
            i += len;
        } else {
            o += "\xEF\xBF\xBD";
            ++i;
        }
    }
    return o;
}

// Raw contestant output -> pure ASCII: printable characters as they are (backslash as \\), other bytes as \xHH; at most maxlen raw bytes
std::string safe_raw(const std::string& s, size_t maxlen = 80) {
    std::string o;
    const size_t n = s.size() < maxlen ? s.size() : maxlen;
    for (size_t i = 0; i < n; ++i) {
        const unsigned char c = (unsigned char)s[i];
        if (c == '\\') o += "\\\\";
        else if (c >= 0x20 && c < 0x7F) o += char(c);
        else {
            char b[8];
            std::snprintf(b, sizeof b, "\\x%02X", c);
            o += b;
        }
    }
    if (s.size() > maxlen) o += "...";
    return o;
}

std::string json_str(const std::string& raw) {
    const std::string s = utf8_fix(raw);
    std::string o = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') o += '\\', o += char(c);
        else if (c < 0x20 || c == 0x7F) {
            char b[8];
            std::snprintf(b, sizeof b, "\\u%04x", c);
            o += b;
        } else o += char(c);
    }
    return o + "\"";
}

std::string num2(double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.3f", v);
    return b;
}

std::string win_err(DWORD e) { return std::to_string(e); }

// Write a file: first a temporary file, checking the bytes of every write, flush, close, and only after all succeeded atomically replace the target. Returns a description on failure (empty = success)
std::string write_file_atomic(const std::wstring& path, const std::string& data) {
    const std::wstring tmp = path + L".tmp" + std::to_wstring(GetCurrentProcessId()) + L"_" +
                             std::to_wstring(GetCurrentThreadId());
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return "cannot create the file (error " + win_err(GetLastError()) + ")";
    size_t done = 0;
    std::string err;
    while (done < data.size()) {
        const DWORD want = DWORD(std::min<size_t>(data.size() - done, 1u << 24));
        DWORD w = 0;
        if (!WriteFile(f, data.data() + done, want, &w, nullptr) || w == 0) {
            err = "write failed (error " + win_err(GetLastError()) + ", written " + std::to_string(done) + " / " +
                  std::to_string(data.size()) + " bytes)";
            break;
        }
        done += w;
    }
    if (err.empty() && !FlushFileBuffers(f)) err = "flush failed (error " + win_err(GetLastError()) + ")";
    if (!CloseHandle(f) && err.empty()) err = "close failed (error " + win_err(GetLastError()) + ")";
    if (err.empty() && !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        err = "replacing the target file failed (error " + win_err(GetLastError()) + ")";
    if (!err.empty()) DeleteFileW(tmp.c_str());
    return err;
}

double measure_per_ms() {
    if (const char* t = std::getenv("DART_CYCLES_PER_MS"))
        if (std::atof(t) > 0) return std::atof(t);
#if defined(__x86_64__) || defined(__i386__)
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (__get_cpuid_max(0, nullptr) >= 0x15 && __get_cpuid(0x15, &a, &b, &c, &d) && a && b && c) {
        const unsigned long long hz = (unsigned long long)c * b / a;
        if (hz > 100000000ULL) return double(hz / 1000);
    }
    LARGE_INTEGER f, t0, t1;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t0);
    const unsigned long long c0 = __rdtsc();
    do QueryPerformanceCounter(&t1);
    while (double(t1.QuadPart - t0.QuadPart) / double(f.QuadPart) < 0.25);
    const unsigned long long c1 = __rdtsc();
    const double ms = 1000.0 * double(t1.QuadPart - t0.QuadPart) / double(f.QuadPart);
    return double((long long)(double(c1 - c0) / ms / 100.0 + 0.5) * 100);
#else
    return 1e6;
#endif
}

double now_ms() {
    static LARGE_INTEGER f = [] {
        LARGE_INTEGER x;
        QueryPerformanceFrequency(&x);
        return x;
    }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return 1000.0 * double(t.QuadPart) / double(f.QuadPart);
}

// -------------------------------------------------------------------- measuring the CPU of a process tree

// Sum of the CPU cycles of all processes in the Job of one contestant. Every reading opens processes that are new in the Job and keeps their handles
// (after a process exits, its handle still gives the cycles it used). The active process limit is 1 by default, so only the main process of the contestant is in the Job.
struct CpuTracker {
    std::mutex mu;
    HANDLE job = nullptr;  // a copy we hold ourselves
    std::vector<std::pair<DWORD, HANDLE>> procs;

    ~CpuTracker() {
        for (auto& p : procs) CloseHandle(p.second);
        if (job) CloseHandle(job);
    }
    void add(DWORD pid, HANDLE h) {
        std::lock_guard<std::mutex> lk(mu);
        HANDLE d = nullptr;
        if (DuplicateHandle(GetCurrentProcess(), h, GetCurrentProcess(), &d, PROCESS_QUERY_LIMITED_INFORMATION, FALSE, 0))
            procs.push_back({pid, d});
    }
    double cycles() {
        std::lock_guard<std::mutex> lk(mu);
        if (job) {
            struct {
                JOBOBJECT_BASIC_PROCESS_ID_LIST h;
                ULONG_PTR more[255];
            } buf{};
            buf.h.NumberOfAssignedProcesses = 256;
            if (QueryInformationJobObject(job, JobObjectBasicProcessIdList, &buf, sizeof buf, nullptr) ||
                GetLastError() == ERROR_MORE_DATA) {
                for (ULONG i = 0; i < buf.h.NumberOfProcessIdsInList && i < 256; ++i) {
                    const DWORD pid = DWORD(buf.h.ProcessIdList[i]);
                    bool known = false;
                    for (auto& p : procs)
                        if (p.first == pid) known = true;
                    if (!known)
                        if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) procs.push_back({pid, h});
                }
            }
        }
        double s = 0;
        double tracked_ms = 0;  // CPU time of the tracked processes (GetProcessTimes, the same accounting as the Job)
        for (auto& p : procs) {
            ULONG64 c = 0;
            QueryProcessCycleTime(p.second, &c);
            s += double(c);
            FILETIME a, b, k, u;
            if (GetProcessTimes(p.second, &a, &b, &k, &u))
                tracked_ms += double((ULONGLONG(k.dwHighDateTime) << 32 | k.dwLowDateTime) +
                                     (ULONGLONG(u.dwHighDateTime) << 32 | u.dwLowDateTime)) / 1e4;
        }
        // Child processes born and gone between two readings (possible only when the process limit is lifted) cannot be opened in time and their cycles cannot be read:
        // make up for them with the cumulative CPU time of the Job (including exited processes) minus the time of the tracked processes (precision about 15.6 ms)
        if (job) {
            JOBOBJECT_BASIC_ACCOUNTING_INFORMATION a{};
            if (QueryInformationJobObject(job, JobObjectBasicAccountingInformation, &a, sizeof a, nullptr) &&
                a.TotalProcesses > procs.size()) {
                const double dead_ms = double(a.TotalUserTime.QuadPart + a.TotalKernelTime.QuadPart) / 1e4 - tracked_ms;
                if (dead_ms > 0) s += dead_ms * g_per_ms;
            }
        }
        if (s < last) s = last;  // readings never go backward
        last = s;
        return s;
    }
    double last = 0;
    // Cumulative CPU time of the Job (user + kernel, including exited processes). Windows accounts by clock interrupts (about 15.6 ms), so it is only for checks after the game
    double job_ms() {
        std::lock_guard<std::mutex> lk(mu);
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION a{};
        if (!job || !QueryInformationJobObject(job, JobObjectBasicAccountingInformation, &a, sizeof a, nullptr)) return -1;
        return double(a.TotalUserTime.QuadPart + a.TotalKernelTime.QuadPart) / 1e4;
    }
};

// -------------------------------------------------------------------- reader threads (standard output / standard error)

struct Notifier {
    std::mutex mu;
    std::condition_variable cv;
    void notify() {
        std::lock_guard<std::mutex> lk(mu);
        cv.notify_all();
    }
};

struct Line {
    std::string text;  // empty for lines that are too long
    double cycles;     // CPU cycles of the process tree when this line was read
    double recv_ms;    // wall clock when this line was read
    bool too_long;
    size_t len;
};

// State shared by reader threads and Player (shared_ptr: if a reader thread cannot be ended, it does not touch freed memory after the Player is destroyed)
struct OutState {
    std::mutex mu;
    std::deque<Line> lines;
    bool eof = false;
    bool flood = false;
    std::string flood_why;
    size_t total = 0;
    std::atomic<bool> stop{false};
    HANDLE pipe = nullptr;  // closed by the reader thread
    HANDLE job = nullptr;   // a copy; on too much output the reader thread terminates the process tree directly; closed by the reader thread
    std::shared_ptr<Notifier> note;
    std::shared_ptr<CpuTracker> cpu;
};

DWORD WINAPI out_reader(LPVOID arg) {
    std::shared_ptr<OutState> st = *static_cast<std::shared_ptr<OutState>*>(arg);
    delete static_cast<std::shared_ptr<OutState>*>(arg);
    std::string buf;
    char chunk[4096];
    bool overflow = false;
    auto flood = [&](const std::string& why) {
        {
            std::lock_guard<std::mutex> lk(st->mu);
            st->flood = true;
            st->flood_why = why;
        }
        if (st->job) TerminateJobObject(st->job, 1);
    };
    while (!st->stop) {
        DWORD n = 0;
        if (!ReadFile(st->pipe, chunk, sizeof chunk, &n, nullptr) || n == 0) break;
        st->total += n;
        if (st->total > MAX_OUT_BYTES) {
            flood("total standard output exceeds " + std::to_string(MAX_OUT_BYTES >> 20) + " MB");
            break;
        }
        buf.append(chunk, n);
        size_t pos;
        bool stop_now = false;
        while ((pos = buf.find('\n')) != std::string::npos) {
            std::string line = buf.substr(0, pos);
            buf.erase(0, pos + 1);
            const bool too_long = overflow || line.size() > MAX_LINE;
            const size_t len = overflow ? MAX_PARTIAL + line.size() : line.size();
            overflow = false;
            if (!too_long && line.find_first_not_of(" \t\r") == std::string::npos) continue;  // empty line: ignored (but counted in the total bytes)
            const double cyc = st->cpu->cycles();
            const double rt = now_ms();
            size_t pending;
            {
                std::lock_guard<std::mutex> lk(st->mu);
                st->lines.push_back({too_long ? std::string() : line, cyc, rt, too_long, len});
                pending = st->lines.size();
            }
            st->note->notify();
            if (pending > MAX_PENDING) {
                flood("untaken output lines exceed " + std::to_string(MAX_PENDING) + " (only one line per step is expected)");
                stop_now = true;
                break;
            }
        }
        if (stop_now) break;
        if (buf.size() > MAX_PARTIAL) {  // line too long: discarded, counted as one invalid output
            buf.clear();
            overflow = true;
        }
    }
    {
        std::lock_guard<std::mutex> lk(st->mu);
        st->eof = true;
    }
    st->note->notify();
    CloseHandle(st->pipe);
    if (st->job) CloseHandle(st->job);
    return 0;
}

struct ErrState {
    std::atomic<bool> stop{false};
    HANDLE pipe = nullptr;  // closed by the reader thread
    HANDLE file = nullptr;  // closed by the reader thread
};

// standard error: always read (so the contestant never blocks on stderr), only the first STDERR_CAP bytes are saved
DWORD WINAPI err_reader(LPVOID arg) {
    std::shared_ptr<ErrState> st = *static_cast<std::shared_ptr<ErrState>*>(arg);
    delete static_cast<std::shared_ptr<ErrState>*>(arg);
    char chunk[4096];
    size_t saved = 0;
    bool noted = false;
    while (!st->stop) {
        DWORD n = 0;
        if (!ReadFile(st->pipe, chunk, sizeof chunk, &n, nullptr) || n == 0) break;
        if (saved < STDERR_CAP) {
            const DWORD k = DWORD(std::min<size_t>(n, STDERR_CAP - saved));
            DWORD w = 0;
            WriteFile(st->file, chunk, k, &w, nullptr);
            saved += k;
        }
        if (saved >= STDERR_CAP && !noted) {
            static const char msg[] = "\n[arena: standard error exceeds 1 MB, the rest is discarded]\n";
            DWORD w = 0;
            WriteFile(st->file, msg, DWORD(sizeof msg - 1), &w, nullptr);
            noted = true;
        }
    }
    CloseHandle(st->pipe);
    CloseHandle(st->file);
    return 0;
}

// Wait for the thread to end, at most THREAD_JOIN_MS; if the reader thread is stuck in a synchronous ReadFile, wake it with CancelSynchronousIo. Returns whether it has ended
bool join_reader(HANDLE th) {
    if (!th) return true;
    const double t0 = now_ms();
    while (WaitForSingleObject(th, 20) != WAIT_OBJECT_0) {
        CancelSynchronousIo(th);
        if (now_ms() - t0 > THREAD_JOIN_MS) return false;
    }
    return true;
}

// -------------------------------------------------------------------- sandbox (AppContainer)

// A fixed 8 parallel game slots per session, 8 seats per slot; the mutex spans referees and installation directories.
constexpr int POOL_SLOTS = 8;
std::mutex g_pool_mu;
bool g_pool_used[POOL_SLOTS]{};
std::wstring pool_name(int slot, int seat) {
    if (slot < 0 || slot >= POOL_SLOTS || seat < 0 || seat >= MAXP) fatal("identity pool index out of range, refusing to generate a name");
    return L"ninjarw.pool.v1.s" + std::to_wstring(slot) + L".p" + std::to_wstring(seat);
}
struct PoolSlot {
    HANDLE lock = nullptr;
    int index = -1;
    explicit PoolSlot(bool enabled = true) {
        if (!enabled) return;
        std::lock_guard<std::mutex> guard(g_pool_mu);
        for (int i = 0; i < POOL_SLOTS; ++i) {
            if (g_pool_used[i]) continue;
            const auto name = L"Global\\ninjarw_pool_v1_s" + std::to_wstring(i);
            HANDLE h = CreateMutexW(nullptr, FALSE, name.c_str());
            if (!h) fatal("creating the identity pool lock failed: " + win_err(GetLastError()));
            const DWORD w = WaitForSingleObject(h, 0);
            if (w == WAIT_OBJECT_0 || w == WAIT_ABANDONED) { lock = h; index = i; g_pool_used[i] = true; return; }
            CloseHandle(h);
        }
        fatal("all 8 parallel slots of the sandbox identity pool are busy; keep the total number of parallel games of all referees below 8 and try again");
    }
    ~PoolSlot() { if (lock) { std::lock_guard<std::mutex> guard(g_pool_mu); ReleaseMutex(lock); CloseHandle(lock); g_pool_used[index] = false; } }
    PoolSlot(const PoolSlot&) = delete;
    PoolSlot& operator=(const PoolSlot&) = delete;
};

struct Box {
    std::wstring name, dir, exe;
    PSID sid = nullptr;
    bool profile = false;
    int pool_slot = 0, seat = 0;

    // Create the AppContainer profile + a dedicated directory (only this container may read and execute) + a copy of the program. Returns a description on failure
    std::string create(const std::wstring& src_exe, bool& src_missing) {
        src_missing = false;
        name = pool_name(pool_slot, seat);
        HRESULT hr = CreateAppContainerProfile(name.c_str(), name.c_str(), L"ninjarw player sandbox", nullptr, 0, &sid);
        if (hr == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS)) {
            hr = DeriveAppContainerSidFromAppContainerName(name.c_str(), &sid);
        }
        if (FAILED(hr)) return "creating the AppContainer failed (HRESULT 0x" + [&] {
            char b[16];
            std::snprintf(b, sizeof b, "%08lX", (unsigned long)hr);
            return std::string(b);
        }() + ")";
        profile = true;
        {
            // The AppContainer's own storage directory (%LOCALAPPDATA%\Packages\<name>\, TEMP is in there too) is writable by default:
            // remove the explicit rights of the container on AC\ (in tests, only adding a deny ACE did not stop writes; the reason was not investigated),
            // and add an inherited deny-write on the root. So contestants cannot write to disk at all (prevents filling the disk or leaving things between games).
            wchar_t la[MAX_PATH];
            const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH);
            if (n == 0 || n >= MAX_PATH) return "cannot get LOCALAPPDATA";
            const std::wstring pk0 = std::wstring(la) + L"\\Packages\\" + name;
            for (const std::wstring& pk_c : {pk0, pk0 + L"\\AC"}) {
            std::wstring pk = pk_c;
            EXPLICIT_ACCESSW deny{};
            deny.grfAccessPermissions = FILE_WRITE_DATA | FILE_APPEND_DATA | FILE_WRITE_EA | FILE_WRITE_ATTRIBUTES |
                                        FILE_DELETE_CHILD | DELETE | WRITE_DAC | WRITE_OWNER;
            // root: add an inherited deny-write; AC\: remove the explicit "full control" the system gave the container (it comes before the inherited deny)
            deny.grfAccessMode = pk_c == pk0 ? DENY_ACCESS : REVOKE_ACCESS;
            deny.grfInheritance = SUB_CONTAINERS_AND_OBJECTS_INHERIT;
            deny.Trustee.TrusteeForm = TRUSTEE_IS_SID;
            deny.Trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP;
            deny.Trustee.ptstrName = (LPWSTR)sid;
            PACL oacl = nullptr, nacl = nullptr;
            PSECURITY_DESCRIPTOR psd = nullptr;
            DWORD e = GetNamedSecurityInfoW(pk.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &oacl,
                                            nullptr, &psd);
            PACL base = nullptr;
            if (e == ERROR_SUCCESS && pk_c == pk0) {
                deny.grfAccessMode = REVOKE_ACCESS;
                e = SetEntriesInAclW(1, &deny, oacl, &base);
                deny.grfAccessMode = DENY_ACCESS;
            }
            if (e == ERROR_SUCCESS) e = SetEntriesInAclW(1, &deny, base ? base : oacl, &nacl);
            if (base) LocalFree(base);
            if (e == ERROR_SUCCESS)
                e = SetNamedSecurityInfoW(&pk[0], SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, nacl, nullptr);
            if (nacl) LocalFree(nacl);
            if (psd) LocalFree(psd);
            if (e != ERROR_SUCCESS) return "blocking writes to the sandbox storage directory failed (error " + win_err(e) + ")";
            }
        }
        {
            wchar_t la[32768];
            DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", la, 32768);
            if (!n || n >= 32768) return "cannot get LOCALAPPDATA";
            const std::wstring marker = std::wstring(la) + L"\\Packages\\" + name + L"\\ninjarw-program-dir.txt";
            HANDLE f = CreateFileW(marker.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
            if (f != INVALID_HANDLE_VALUE) {
                wchar_t old[32768]{}; DWORD got = 0;
                const BOOL read = ReadFile(f, old, sizeof(old)-sizeof(wchar_t), &got, nullptr);
                CloseHandle(f);
                if (!read || got % 2) return "the identity pool directory record is damaged";
                const std::wstring prior(old, got/2), suffix = L"\\" + name;
                if (prior.size() <= suffix.size() || prior.substr(prior.size()-suffix.size()) != suffix)
                    return "the identity pool directory record is invalid";
                DeleteFileW((prior + L"\\bot.exe").c_str());
                if (!RemoveDirectoryW(prior.c_str()) && GetLastError()!=ERROR_PATH_NOT_FOUND && GetLastError()!=ERROR_FILE_NOT_FOUND)
                    return "the old sandbox directory cannot be cleaned up, refusing to reuse the identity";
            } else if (GetLastError()!=ERROR_FILE_NOT_FOUND && GetLastError()!=ERROR_PATH_NOT_FOUND) return "cannot read the identity pool directory record";
            const std::wstring current = g_box_root + name;
            f = CreateFileW(marker.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
            if (f == INVALID_HANDLE_VALUE) return "cannot write the identity pool directory record";
            DWORD wrote = 0;
            const BOOL ok = WriteFile(f, current.data(), DWORD(current.size()*2), &wrote, nullptr);
            const BOOL flushed = FlushFileBuffers(f); CloseHandle(f);
            if (!ok || !flushed || wrote != current.size()*2) return "writing the identity pool directory record failed";
        }
        dir = g_box_root + name;
        // Deletes only the read-only copy of this slot and seat; refuses to reuse the directory if it contains anything else.
        DeleteFileW((dir + L"\\bot.exe").c_str());
        RemoveDirectoryW(dir.c_str());
        if (!CreateDirectoryW(dir.c_str(), nullptr)) return "creating the sandbox directory failed (error " + win_err(GetLastError()) + ")";
        PSID owner = nullptr; PSECURITY_DESCRIPTOR oldsd = nullptr, priv = nullptr;
        DWORD e = GetNamedSecurityInfoW(dir.c_str(), SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION,
                                        &owner, nullptr, nullptr, nullptr, &oldsd);
        LPWSTR ownstr = nullptr, sidstr = nullptr;
        if (e == ERROR_SUCCESS && (!ConvertSidToStringSidW(owner, &ownstr) || !ConvertSidToStringSidW(sid, &sidstr))) e = GetLastError();
        if (e == ERROR_SUCCESS) {
            const std::wstring acl = L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;" + std::wstring(ownstr) + L")(A;OICI;GRGX;;;" + sidstr + L")";
            if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(acl.c_str(), SDDL_REVISION_1, &priv, nullptr)) e = GetLastError();
            else if (!SetFileSecurityW(dir.c_str(), DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, priv)) e = GetLastError();
        }
        if (ownstr) LocalFree(ownstr); if (sidstr) LocalFree(sidstr);
        if (priv) LocalFree(priv); if (oldsd) LocalFree(oldsd);
        if (e != ERROR_SUCCESS) return "setting the rights of the sandbox directory failed (error " + win_err(e) + ")";
        exe = dir + L"\\bot.exe";
        if (!CopyFileW(src_exe.c_str(), exe.c_str(), TRUE)) {
            const DWORD ce = GetLastError();
            src_missing = ce == ERROR_FILE_NOT_FOUND || ce == ERROR_PATH_NOT_FOUND || ce == ERROR_ACCESS_DENIED ||
                          ce == ERROR_INVALID_NAME;
            return "copying the program failed (error " + win_err(ce) + ")";
        }
        return "";
    }
    void destroy() {
        if (!exe.empty())
            for (int i = 0; i < 50 && !DeleteFileW(exe.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND; ++i) Sleep(20);
        if (!dir.empty() && !RemoveDirectoryW(dir.c_str()) && GetLastError() != ERROR_PATH_NOT_FOUND && GetLastError() != ERROR_FILE_NOT_FOUND)
            fatal("cannot clean up the sandbox program directory, it will not be reused: " + narrow(dir));
        // Profiles are kept permanently; only sandbox-clean deletes them explicitly.
        if (sid) FreeSid(sid);
        sid = nullptr;
        profile = false;
        exe.clear();
        dir.clear();
    }
};

// Contestants in the sandbox get only a minimal set of environment variables (no paths, keys and so on from the organizer's environment leak out)
std::vector<wchar_t> minimal_env() {
    std::vector<std::wstring> kv;
    // TEMP, TMP, LOCALAPPDATA and so on are rewritten by the system to this container's own directories (without them CreateProcess reports 203)
    for (const wchar_t* k : {L"SystemRoot", L"windir", L"SystemDrive", L"NUMBER_OF_PROCESSORS", L"PROCESSOR_ARCHITECTURE",
                             L"USERPROFILE", L"LOCALAPPDATA", L"APPDATA", L"TEMP", L"TMP"}) {
        wchar_t v[1024];
        const DWORD n = GetEnvironmentVariableW(k, v, 1024);
        if (n > 0 && n < 1024) kv.push_back(std::wstring(k) + L"=" + v);
    }
    wchar_t sr[512];
    const DWORD n = GetEnvironmentVariableW(L"SystemRoot", sr, 512);
    const std::wstring root = n > 0 && n < 512 ? sr : L"C:\\Windows";
    kv.push_back(L"PATH=" + root + L"\\system32;" + root);
    std::sort(kv.begin(), kv.end(), [](const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
    std::vector<wchar_t> blk;
    for (auto& s : kv) {
        blk.insert(blk.end(), s.begin(), s.end());
        blk.push_back(L'\0');
    }
    blk.push_back(L'\0');
    return blk;
}

// -------------------------------------------------------------------- one contestant (one process tree)

enum Status { ST_OK, ST_START_FAIL, ST_CRASH, ST_LOST, ST_TIMEOUT_LIMIT, ST_OUTPUT_LIMIT };
const char* STATUS_NAME[] = {"ok", "start_fail", "crash", "lost", "timeout_limit", "output_limit"};

struct Fault {
    i64 t;
    std::string kind, detail;
};

struct Player {
    std::wstring path;
    std::wstring cmdline;  // if not empty, start with this command line directly (BOTCMD, testing only; no sandbox, no limit on processes)
    int slot = 0;          // seat number 0..7
    const ninja::Config* cfg = nullptr;  // parameters of this game (needed to judge replies)
    int game = 0;
    HANDLE proc = nullptr, job = nullptr, in_w = nullptr, rd_thread = nullptr, er_thread = nullptr;
    std::shared_ptr<OutState> out;
    std::shared_ptr<ErrState> err;
    std::shared_ptr<CpuTracker> cpu;
    std::shared_ptr<Notifier> note;
    Box box;
    bool sandboxed = false;
    bool dead = false;  // no longer asked (crashed / lost / too many timeouts / failed to start / too much output)
    bool finished = false;
    Status status = ST_OK;
    i64 dead_step = -1;
    double mark = 0;
    double asked_at = 0;
    bool waiting = false;
    // statistics
    double first_ms = 0, sum_ms = 0, max_ms = 0, total_cpu_ms = 0, job_cpu_ms = -1;
    int counted = 0, timeouts = 0, invalid = 0;
    unsigned long exit_code = 0;
    std::vector<Fault> faults;

    ~Player() { finish(); }

    void start_failed(const std::string& why) {
        dead = true;
        status = ST_START_FAIL;
        dead_step = 0;
        faults.push_back({0, "spawn", why});
    }

    bool start(const std::string& header, const std::shared_ptr<Notifier>& nt) {
        note = nt;
        const bool test_cmd = !cmdline.empty();
        sandboxed = g_lim.sandbox && !test_cmd;
        // One Job per contestant: lifetime, number of processes, total memory, no dialogs on errors
        job = CreateJobObjectW(nullptr, nullptr);
        if (!job) fatal("creating the Job Object failed (error " + win_err(GetLastError()) + ")");
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
        const int procs = test_cmd ? 0 : g_lim.max_procs;
        if (procs > 0) {
            info.BasicLimitInformation.LimitFlags |= JOB_OBJECT_LIMIT_ACTIVE_PROCESS;
            info.BasicLimitInformation.ActiveProcessLimit = DWORD(procs);
        }
        if (g_lim.mem_mb > 0) {
            info.BasicLimitInformation.LimitFlags |= JOB_OBJECT_LIMIT_JOB_MEMORY;
            info.JobMemoryLimit = SIZE_T(g_lim.mem_mb) << 20;
        }
        if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof info))
            fatal("configuring the Job Object failed (error " + win_err(GetLastError()) + ")");
        JOBOBJECT_BASIC_UI_RESTRICTIONS ui{};
        ui.UIRestrictionsClass = JOB_OBJECT_UILIMIT_DESKTOP | JOB_OBJECT_UILIMIT_DISPLAYSETTINGS |
                                 JOB_OBJECT_UILIMIT_EXITWINDOWS | JOB_OBJECT_UILIMIT_GLOBALATOMS |
                                 JOB_OBJECT_UILIMIT_HANDLES | JOB_OBJECT_UILIMIT_READCLIPBOARD |
                                 JOB_OBJECT_UILIMIT_SYSTEMPARAMETERS | JOB_OBJECT_UILIMIT_WRITECLIPBOARD;
        if (!SetInformationJobObject(job, JobObjectBasicUIRestrictions, &ui, sizeof ui))
            fatal("setting the UI restrictions of the Job failed (error " + win_err(GetLastError()) + ")");
        cpu = std::make_shared<CpuTracker>();
        if (!DuplicateHandle(GetCurrentProcess(), job, GetCurrentProcess(), &cpu->job, 0, FALSE, DUPLICATE_SAME_ACCESS))
            fatal("duplicating the Job handle failed");

        std::wstring exe = path;
        if (sandboxed) {
            bool missing = false;
            const std::string e = box.create(path, missing);
            if (!e.empty()) {
                if (missing) {  // the program itself does not exist / cannot be read: counts as the contestant failing to start
                    box.destroy();
                    start_failed(e);
                    return false;
                }
                fatal("sandbox: " + e);
            }
            exe = box.exe;
        }

        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        HANDLE in_r = nullptr, out_r = nullptr, out_w = nullptr, err_r = nullptr, err_w = nullptr, err_file = nullptr;
        // make the pipe larger (1 MB): about 1 KB is sent to a contestant per step, and normal programs read it every step
        if (!CreatePipe(&in_r, &in_w, &sa, 1 << 20) || !CreatePipe(&out_r, &out_w, &sa, 1 << 20)) fatal("creating a pipe failed");
        SetHandleInformation(in_w, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
        // writing the contestant's input does not block: if the pipe is full (the contestant does not read), we know at once and the referee is not held up
        DWORD mode = PIPE_NOWAIT;
        SetNamedPipeHandleState(in_w, &mode, nullptr, nullptr);
        if (!g_stderr_dir.empty()) {
            const std::wstring p = g_stderr_dir + L"\\g" + std::to_wstring(game) + L"_p" + std::to_wstring(slot) + L".txt";
            err_file = CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (err_file == INVALID_HANDLE_VALUE) fatal("cannot write the standard error file: " + narrow(p));
            if (!CreatePipe(&err_r, &err_w, &sa, 1 << 16)) fatal("creating a pipe failed");
            SetHandleInformation(err_r, HANDLE_FLAG_INHERIT, 0);
        } else {
            err_w = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
        }
        HANDLE inherit[3] = {in_r, out_w, err_w};
        SECURITY_CAPABILITIES caps{};
        caps.AppContainerSid = box.sid;
        SIZE_T sz = 0;
        InitializeProcThreadAttributeList(nullptr, 3, 0, &sz);
        std::vector<char> attr_buf(sz);
        auto attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_buf.data());
        if (!InitializeProcThreadAttributeList(attrs, 3, 0, &sz) ||
            !UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof inherit, nullptr, nullptr))
            fatal("setting the child process attributes failed");
        if (!UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &job, sizeof job, nullptr, nullptr))
            fatal("setting the atomic Job assignment of the child process failed, refusing to start");
        if (sandboxed &&
            !UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES, &caps, sizeof caps, nullptr, nullptr))
            fatal("setting the AppContainer attributes failed");
        STARTUPINFOEXW si{};
        si.StartupInfo.cb = sizeof si;
        si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput = in_r;
        si.StartupInfo.hStdOutput = out_w;
        si.StartupInfo.hStdError = err_w;
        si.lpAttributeList = attrs;
        PROCESS_INFORMATION pi{};
        std::wstring cmd = test_cmd ? cmdline : L"\"" + exe + L"\"";
        // working directory: the sandbox directory (read-only) in the sandbox; the program's directory without isolation
        std::wstring dir = sandboxed ? box.dir : path;
        if (!sandboxed) {
            const size_t cut = dir.find_last_of(L"\\/");
            dir = cut == std::wstring::npos || test_cmd ? L"." : dir.substr(0, cut);
        }
        std::vector<wchar_t> env;
        if (sandboxed) env = minimal_env();
        const BOOL ok = CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE,
                                       EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_SUSPENDED |
                                           CREATE_UNICODE_ENVIRONMENT,
                                       sandboxed ? env.data() : nullptr, dir.c_str(), &si.StartupInfo, &pi);
        const DWORD ce = GetLastError();
        DeleteProcThreadAttributeList(attrs);
        CloseHandle(in_r);
        CloseHandle(out_w);
        if (err_w && err_w != INVALID_HANDLE_VALUE) CloseHandle(err_w);
        if (!ok) {
            CloseHandle(in_w);
            in_w = nullptr;
            CloseHandle(out_r);
            if (err_r) CloseHandle(err_r);
            if (err_file && err_file != INVALID_HANDLE_VALUE) CloseHandle(err_file);
            if (sandboxed && ce == ERROR_NO_SYSTEM_RESOURCES)
                fatal("AppContainer CreateProcess error 1450 (ERROR_NO_SYSTEM_RESOURCES): stop the official contest and save the results. The root cause has not been found, so this must not be counted as a contestant failing to start.");
            start_failed("CreateProcess error " + win_err(ce));
            return false;
        }
        proc = pi.hProcess;
        cpu->add(pi.dwProcessId, proc);
        // reader threads (with CreateThread: gives a thread handle, so we can use CancelSynchronousIo and a limited wait at the end)
        out = std::make_shared<OutState>();
        out->pipe = out_r;
        out->note = note;
        out->cpu = cpu;
        DuplicateHandle(GetCurrentProcess(), job, GetCurrentProcess(), &out->job, 0, FALSE, DUPLICATE_SAME_ACCESS);
        rd_thread = CreateThread(nullptr, 0, out_reader, new std::shared_ptr<OutState>(out), 0, nullptr);
        if (!rd_thread) fatal("creating a reader thread failed");
        if (err_r) {
            err = std::make_shared<ErrState>();
            err->pipe = err_r;
            err->file = err_file;
            er_thread = CreateThread(nullptr, 0, err_reader, new std::shared_ptr<ErrState>(err), 0, nullptr);
            if (!er_thread) fatal("creating a reader thread failed");
        }
        ResumeThread(pi.hThread);
        CloseHandle(pi.hThread);
        mark = 0;
        send(header);  // the opening information is about 1 to 2 KB (including the map) and fits in the 1 MB pipe
        return true;
    }

    // Write to the contestant (does not block). Returns false = the pipe is full (the contestant does not read its input)
    bool send(const std::string& text) {
        if (!in_w) return true;
        DWORD w = 0;
        if (!WriteFile(in_w, text.data(), DWORD(text.size()), &w, nullptr)) return true;  // the other side closed its input: wait for the reader thread to notice the exit
        return w == text.size();
    }

    void kill_tree() {
        if (job) TerminateJobObject(job, 1);
    }

    void kill_now(Status st, i64 t, const std::string& kind, const std::string& detail) {
        dead = true;
        status = st;
        dead_step = t;
        waiting = false;
        faults.push_back({t, kind, detail});
        kill_tree();
    }

    bool flooded(std::string& why) {
        if (!out) return false;
        std::lock_guard<std::mutex> lk(out->mu);
        why = out->flood_why;
        return out->flood;
    }

    void ask(const std::string& obs, i64 t) {
        std::string why;
        if (!dead && flooded(why)) kill_now(ST_OUTPUT_LIMIT, t, "flood", why);
        waiting = !dead;
        asked_at = now_ms();
        if (waiting && !send(obs))
            kill_now(ST_LOST, t, "lost", "the input pipe is full (the program does not read its input)");
    }

    // 0 = still waiting; 1 = this step is decided (act is filled in)
    int poll(i64 t, ninja::Action& act) {
        if (!waiting) {
            act.ok = false;
            return 1;
        }
        const double limit = t == 0 ? g_lim.first_ms : g_lim.step_ms;
        const double deadline = asked_at + (t == 0 ? g_lim.first_wall_ms : g_lim.wall_ms);
        std::unique_lock<std::mutex> lk(out->mu);
        if (out->flood) {
            const std::string why = out->flood_why;
            lk.unlock();
            kill_now(ST_OUTPUT_LIMIT, t, "flood", why);
            act.ok = false;
            return 1;
        }
        if (!out->lines.empty()) {
            const Line ln = out->lines.front();
            out->lines.pop_front();
            lk.unlock();
            judge(t, ln, limit, deadline, act);
            return 1;
        }
        const bool eof = out->eof;
        lk.unlock();
        if (eof) {
            DWORD code = 0;
            const bool exited = proc && WaitForSingleObject(proc, 100) == WAIT_OBJECT_0;
            if (exited && GetExitCodeProcess(proc, &code)) exit_code = code;
            char b[160];
            if (exited) std::snprintf(b, sizeof b, "exit code %lu (0x%08lX)", exit_code, exit_code);
            else std::snprintf(b, sizeof b, "closed standard output (the process was still running and has been terminated)");
            kill_now(ST_CRASH, t, "crash", b);
            act.ok = false;
            return 1;
        }
        const double now = now_ms();
        if (now > deadline) {
            DWORD code = 0;
            if (proc && WaitForSingleObject(proc, 0) == WAIT_OBJECT_0 && GetExitCodeProcess(proc, &code)) {
                // the main process has exited but standard output is still held by another process (a child it started) without an end mark: treated as crash / exit
                exit_code = code;
                char b[200];
                std::snprintf(b, sizeof b, "exit code %lu (0x%08lX); standard output still held by another process, the whole process tree has been terminated", exit_code,
                              exit_code);
                kill_now(ST_CRASH, t, "crash", b);
                act.ok = false;
                return 1;
            }
            const double ms = (cpu->cycles() - mark) / g_per_ms;
            kill_now(ST_LOST, t, "lost",
                     "no reply, wall clock " + num2(now - asked_at) + " ms (CPU " + num2(ms) + " ms)");
            act.ok = false;
            return 1;
        }
        return 0;
    }

    // Judge one reply. The deadline is compared with the moment the reader thread read the line: replies that arrived before it are accepted (even if the referee handles them a little later), later ones count as lost
    void judge(i64 t, const Line& ln, double limit, double deadline, ninja::Action& act) {
        waiting = false;
        if (ln.recv_ms > deadline) {
            const double ms = (ln.cycles - mark) / g_per_ms;
            kill_now(ST_LOST, t, "lost",
                     "the reply arrived after the deadline (wall clock " + num2(ln.recv_ms - asked_at) + " ms, CPU " + num2(ms) + " ms)");
            act.ok = false;
            return;
        }
        const double ms = (ln.cycles - mark) / g_per_ms;
        mark = ln.cycles;
        if (t == 0) first_ms = ms;
        else {
            sum_ms += ms;
            if (ms > max_ms) max_ms = ms;
            ++counted;
        }
        if (ms > limit) {
            ++timeouts;
            act.ok = false;
            std::string d = num2(ms) + " ms";
            if (!ln.too_long) d += "; raw reply \"" + safe_raw(ln.text) + "\"";
            faults.push_back({t, "timeout", d});
            if (g_lim.max_timeouts > 0 && timeouts >= g_lim.max_timeouts)
                kill_now(ST_TIMEOUT_LIMIT, t + 1, "killed", "timeouts in total: " + std::to_string(timeouts) + "");
            return;
        }
        if (ln.too_long) {
            act.ok = false;
            ++invalid;
            faults.push_back({t, "invalid", "line too long (" + std::to_string(ln.len) + " bytes)"});
            return;
        }
        act = ninja::parse_action(ln.text, *cfg);
        if (!act.ok) {
            ++invalid;
            faults.push_back({t, "invalid", safe_raw(ln.text, 60)});
        }
    }

    // Finish: close the input, allow 0.5 seconds to exit by itself, then terminate the whole process tree; limited waiting for the reader threads. Every wait has a limit
    void finish() {
        if (finished) return;
        finished = true;
        if (in_w) {
            CloseHandle(in_w);
            in_w = nullptr;
        }
        if (proc && !dead) WaitForSingleObject(proc, 500);
        if (cpu && proc) total_cpu_ms = cpu->cycles() / g_per_ms;
        kill_tree();
        if (proc && WaitForSingleObject(proc, 1000) != WAIT_OBJECT_0)
            fatal("a sandbox process cannot be terminated; stopping the referee, an identity that is still running must not be reused");
        if (cpu) job_cpu_ms = cpu->job_ms();
        if (out) out->stop = true;
        if (err) err->stop = true;
        if (rd_thread) {
            if (!join_reader(rd_thread)) std::fprintf(stderr, "arena: the reader thread of game %d seat %d could not be ended, no longer waiting\n", game, slot);
            CloseHandle(rd_thread);
            rd_thread = nullptr;
        }
        if (er_thread) {
            if (!join_reader(er_thread))
                std::fprintf(stderr, "arena: the standard error reader thread of game %d seat %d could not be ended, no longer waiting\n", game, slot);
            CloseHandle(er_thread);
            er_thread = nullptr;
        }
        if (proc) CloseHandle(proc), proc = nullptr;
        if (job) CloseHandle(job), job = nullptr;  // KILL_ON_JOB_CLOSE: anything left over is terminated too
        box.destroy();
    }
};

// -------------------------------------------------------------------- one game

struct Job {
    int id = 0;
    unsigned long long seed = 1;
    std::wstring path[MAXP];     // seat number -> program (number of players = cfg.nplayers())
    std::wstring cmdline[MAXP];
    std::string name[MAXP];
    ninja::Config cfg;            // parameters of this game (the common --cfg, plus the KEY=VAL of this game in batch)
    std::wstring replay;         // empty = no replay is written
    std::shared_ptr<const ninja::Map> map;  // map (--map or MAP= on the GAME line; if neither is given = the built-in open floor)
};

// no whitespace in names (the PLAYER line of a replay is split at spaces)
std::string clean_name(std::string s) {
    s = utf8_fix(s);
    for (char& c : s)
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') c = '_';
    if (s.empty()) s = "_";
    return s;
}

// steps -> seconds (1 decimal)
std::string steps_sec(i64 steps) {
    char b[32];
    std::snprintf(b, sizeof b, "%.1f", double(steps) / double(ninja::TICKS));
    return b;
}

std::string play_game(const Job& job, std::string* summary = nullptr) {
    PoolSlot pool(g_lim.sandbox);
    const bool want_replay = !job.replay.empty();
    ninja::Game g(job.cfg, job.map, want_replay, job.seed);  // record = record events (needed only when writing a replay; does not affect the game itself)
    const int nc = g.n;                            // players in this game (decided by MODE)
    auto note = std::make_shared<Notifier>();
    std::vector<std::unique_ptr<Player>> pl;
    for (int p = 0; p < nc; ++p) {
        pl.emplace_back(new Player());
        Player& P = *pl.back();
        P.path = job.path[p];
        P.cmdline = job.cmdline[p];
        P.slot = p;
        P.box.pool_slot = pool.index;
        P.box.seat = p;
        P.game = job.id;
        P.cfg = &g.cf;
    }
    const bool tdbg = std::getenv("ARENA_DEBUG_TIMING") != nullptr;  // debugging: print the wall clock of each phase to standard error
    const double t_start0 = now_ms();
    {
        // start in parallel: creating an AppContainer profile takes a few hundred milliseconds each, so starting one after another would take several seconds per game
        std::vector<std::thread> st;
        for (int p = 0; p < nc; ++p)
            st.emplace_back([&, p] {
                pl[size_t(p)]->start(ninja::protocol_header(g.info_for(p, (i64)g_lim.step_ms, (i64)g_lim.first_ms)), note);
            });
        for (auto& x : st) x.join();
    }
    const double t_start1 = now_ms();

    std::string rep;
    if (want_replay) {
        rep.reserve(1 << 22);
        std::string nm[MAXP];
        for (int p = 0; p < nc; ++p) nm[p] = clean_name(job.name[p]);
        rep += ninja::replay_header(g, nm);
        rep += "LIMITS " + num2(g_lim.step_ms) + " " + num2(g_lim.first_ms) + "\n";
    }
    size_t ev_done = 0;
    auto flush_events = [&] {
        for (; ev_done < g.events.size(); ++ev_done) rep += ninja::replay_event(g.events[ev_done]);
    };
    if (want_replay) flush_events();  // events that exist before the game starts (usually none)
    size_t fault_done[MAXP] = {};
    while (!g.over) {
        const i64 t = g.t;
        if (want_replay) rep += ninja::replay_state(g);
        ninja::Action acts[MAXP];
        for (int p = 0; p < nc; ++p) pl[size_t(p)]->ask(ninja::protocol_step(g.observe(p), g.K()), t);
        bool done[MAXP] = {};
        for (;;) {
            bool all = true;
            for (int p = 0; p < nc; ++p)
                if (!done[p]) {
                    if (pl[size_t(p)]->poll(t, acts[p])) done[p] = true;
                    else all = false;
                }
            if (all) break;
            std::unique_lock<std::mutex> lk(note->mu);
            note->cv.wait_for(lk, std::chrono::milliseconds(5));
        }
        for (int p = 0; p < nc; ++p)
            if (pl[size_t(p)]->dead) g.retire(p);  // the program has been terminated: its actions are all 0 from now on and the character stays in the arena
        g.step(acts);
        if (want_replay) {
            rep += ninja::replay_actions(t, acts, nc, g.cf);  // invalid / timed out / terminated ones are written as all 0
            flush_events();
            for (int p = 0; p < nc; ++p) {
                auto& F = pl[size_t(p)]->faults;
                for (; fault_done[p] < F.size(); ++fault_done[p]) {
                    std::string d = utf8_fix(F[fault_done[p]].detail);
                    for (char& c : d)
                        if (c == '\n' || c == '\r') c = ' ';
                    rep += "F " + std::to_string(F[fault_done[p]].t) + " " + std::to_string(p) + " " +
                           F[fault_done[p]].kind + " " + d + "\n";
                }
            }
        }
    }
    const double t_play1 = now_ms();
    {
        // finish in parallel (each waits at most 0.5 seconds for a normal exit + deleting the sandbox)
        std::vector<std::thread> st;
        for (int p = 0; p < nc; ++p) st.emplace_back([&, p] { pl[size_t(p)]->finish(); });
        for (auto& x : st) x.join();
    }
    if (tdbg)
        std::fprintf(stderr, "arena timing: starting %d programs %.1f ms, game %.1f ms (%lld steps), finishing %.1f ms\n", nc,
                     t_start1 - t_start0, t_play1 - t_start1, (long long)g.t, now_ms() - t_play1);
    if (want_replay) {
        // faults found only while finishing (such as too much output reported after the last step) are not written; faults were already written after their steps
        rep += ninja::replay_state(g);
        rep += ninja::replay_end(g);
        const std::string e = write_file_atomic(job.replay, rep);
        if (!e.empty()) fatal("cannot write the replay file " + narrow(job.replay) + ": " + e);
    }

    int rank[MAXP] = {};
    g.ranks(rank);
    i64 rank_pts[MAXP] = {};
    g.rank_scores(rank_pts);
    const int mode = int(ninja::iclamp(g.cf.mode, 0, 2));
    std::string o = "{\"id\":" + std::to_string(job.id) + ",\"seed\":" + std::to_string(job.seed) + ",\"map\":" + json_str(g.M().name) +
                    ",\"mode\":" + std::to_string(g.cf.mode) + ",\"mode_name\":\"" + ninja::MODE_NAME[mode] +
                    "\",\"n\":" + std::to_string(nc) + ",\"steps\":" + std::to_string(g.t) +
                    ",\"winner\":" + std::to_string(g.winner) + ",\"digest\":\"" + g.digest() + "\",\"players\":[";
    for (int p = 0; p < nc; ++p) {
        Player& P = *pl[size_t(p)];
        const ninja::Player& C = g.p[p];
        const int cause = int(ninja::iclamp(C.cause, 0, 2));
        auto kv = [](const char* k, i64 v) { return std::string(",\"") + k + "\":" + std::to_string(v); };
        o += std::string(p ? "," : "") + "{\"seat\":" + std::to_string(p) + ",\"name\":" + json_str(job.name[p]) +
             ",\"path\":" + json_str(narrow(job.path[p])) + kv("team", C.team) + kv("alive", C.alive ? 1 : 0) +
             kv("rank", rank[p]) + kv("dead_t", C.dead_t) + ",\"cause\":" + std::to_string(cause) + ",\"cause_name\":\"" +
             ninja::CAUSE_NAME[cause] + "\"" + kv("killer", C.killer) + kv("kills", C.kills) + kv("throws", C.n_throw) +
             kv("kicks", C.n_kick) + kv("dashes", C.n_dash) + kv("recalls", C.n_recall) + kv("rewinds", C.n_rewind) +
             kv("catches", C.n_catch) + kv("clashes", C.n_clash) + kv("dash_kicks", C.n_dash_kick) +
             kv("k_knife", C.k_knife) + kv("k_fall", C.k_fall) + kv("k_team", C.k_team) +
             kv("kick_hits", C.kick_hits) + kv("ret_kills", C.ret_kills) + kv("saves", C.saves) + kv("dodges", C.dodges) +
             kv("grass_steps", C.grass_steps) + kv("empty_steps", C.empty_steps) + kv("dash_steps", C.dash_steps) +
             kv("gap_dashes", C.gap_dash) +
             kv("score", C.score + rank_pts[p]) + kv("kill_pts", C.score) + kv("rank_pts", rank_pts[p]) +
             ",\"how\":[" + std::to_string(C.how[0]) + "," + std::to_string(C.how[1]) + "," + std::to_string(C.how[2]) + "," +
             std::to_string(C.how[3]) + "," + std::to_string(C.how[4]) + "," + std::to_string(C.how[5]) + "]" +
             ",\"status\":\"" + STATUS_NAME[P.status] + "\",\"dead_step\":" + std::to_string(P.dead_step) +
             ",\"timeouts\":" + std::to_string(P.timeouts) + ",\"invalid\":" + std::to_string(P.invalid) +
             ",\"first_ms\":" + num2(P.first_ms) + ",\"avg_ms\":" + num2(P.counted ? P.sum_ms / P.counted : 0) +
             ",\"max_ms\":" + num2(P.max_ms) + ",\"cpu_total_ms\":" + num2(P.total_cpu_ms) +
             ",\"job_cpu_ms\":" + num2(P.job_cpu_ms) + ",\"sandbox\":" + (P.sandboxed ? "true" : "false") + ",\"faults\":[";
        const size_t nf = P.faults.size() < 20 ? P.faults.size() : 20;
        for (size_t i = 0; i < nf; ++i)
            o += std::string(i ? "," : "") + "[" + std::to_string(P.faults[i].t) + "," + json_str(P.faults[i].kind) + "," +
                 json_str(P.faults[i].detail) + "]";
        o += "],\"faults_total\":" + std::to_string(P.faults.size()) + "}";
    }
    o += "]";
    if (want_replay) o += ",\"replay\":" + json_str(narrow(job.replay));
    o += "}";
    if (summary) {  // a one-line summary for people (play prints it to standard error)
        auto who = [&](int k) { return std::to_string(k) + ": " + clean_name(job.name[k]); };
        std::string s = std::string("arena: ") + ninja::MODE_NAME[mode] + ", map " + g.M().name + ", seed " + std::to_string(job.seed) + "  " +
                        std::to_string(g.t) + " steps = " + steps_sec(g.t) + " s  ";
        if (g.winner < 0) s += "no winner (draw)";
        else if (g.cf.mode == ninja::M_TEAM) s += "winner: team " + std::to_string(g.winner) + "";
        else s += "winner " + who(int(g.winner));
        // order and manner of elimination (by step, earliest first; within a step by seat number)
        std::vector<int> out;
        for (int k = 0; k < nc; ++k)
            if (!g.p[k].alive) out.push_back(k);
        std::stable_sort(out.begin(), out.end(), [&](int a, int b) { return g.p[a].dead_t < g.p[b].dead_t; });
        s += "  eliminated: ";
        if (out.empty()) s += "none";
        for (size_t i = 0; i < out.size(); ++i) {
            const ninja::Player& C = g.p[out[i]];
            const int cause = int(ninja::iclamp(C.cause, 0, 3));
            s += std::string(i ? ", " : "") + who(out[i]) + " (" + steps_sec(C.dead_t) + " s " + ninja::CAUSE_NAME[cause] +
                 (C.killer >= 0 ? " by " + std::to_string(C.killer) + "" : std::string()) + ")";
        }
        std::string bad;
        for (int k = 0; k < nc; ++k) {
            const Player& P = *pl[size_t(k)];
            if (P.status != ST_OK || P.timeouts || P.invalid)
                bad += (bad.empty() ? "" : ", ") + who(k) + " (" + STATUS_NAME[P.status] + ", timeouts " + std::to_string(P.timeouts) +
                       ", invalid " + std::to_string(P.invalid) + ")";
        }
        s += "  programs with faults: " + (bad.empty() ? std::string("none") : bad);
        *summary = s;
    }
    return o;
}

// -------------------------------------------------------------------- command line

struct Args {
    std::vector<std::wstring> w;  // wide character arguments (for paths)
    std::vector<std::string> u;   // UTF-8
};

Args get_args() {
    Args a;
    int n = 0;
    wchar_t** wv = CommandLineToArgvW(GetCommandLineW(), &n);
    for (int i = 0; i < n; ++i) {
        a.w.push_back(wv[i]);
        a.u.push_back(narrow(wv[i]));
    }
    return a;
}

std::wstring abs_path(const std::wstring& p);

// map files (cached by path)
std::wstring g_map_default;
std::mutex g_map_mu;
std::map<std::wstring, std::shared_ptr<const ninja::Map>> g_map_cache;
std::shared_ptr<const ninja::Map> load_map(const std::wstring& path) {
    std::lock_guard<std::mutex> lk(g_map_mu);
    auto it = g_map_cache.find(path);
    if (it != g_map_cache.end()) return it->second;
    std::shared_ptr<const ninja::Map> m;
    if (path.empty()) {
        m = std::make_shared<const ninja::Map>(ninja::default_map(32));
    } else {
        FILE* f = _wfopen(path.c_str(), L"rb");
        if (!f) fatal("cannot open the map file " + narrow(path));
        std::string text;
        char b[4096];
        size_t r;
        while ((r = std::fread(b, 1, sizeof b, f)) > 0) text.append(b, r);
        std::fclose(f);
        if (text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) text.erase(0, 3);
        ninja::Map M;
        const std::string e = ninja::parse_map(text, M);
        if (!e.empty()) fatal("map file " + narrow(path) + " has an error: " + e);
        if (M.name.empty()) M.name = "_";
        for (char& c : M.name)
            if (c == ' ' || c == '\t') c = '_';
        m = std::make_shared<const ninja::Map>(M);
    }
    g_map_cache[path] = m;
    return m;
}
void need_mode(const std::shared_ptr<const ninja::Map>& m, const ninja::Config& cf, const std::string& where) {
    if (!m->modes[ninja::iclamp(cf.mode, 0, 2)])
        fatal(where + "map " + m->name + " does not support event " + std::to_string(cf.mode) + " (not in MODES of the map file)");
}

// Parse a common option; returns false if there is none at i
bool common_opt(const Args& a, size_t& i) {
    const std::string& k = a.u[i];
    if (i + 1 >= a.u.size()) return false;
    const std::string& v = a.u[i + 1];
    if (k == "--step-ms") g_lim.step_ms = std::atof(v.c_str());
    else if (k == "--first-ms") g_lim.first_ms = std::atof(v.c_str());
    else if (k == "--wall-ms") g_lim.wall_ms = std::atof(v.c_str());
    else if (k == "--first-wall-ms") g_lim.first_wall_ms = std::atof(v.c_str());
    else if (k == "--max-timeouts") g_lim.max_timeouts = std::atoi(v.c_str());
    else if (k == "--mem-mb") g_lim.mem_mb = std::atoll(v.c_str());
    else if (k == "--max-procs") g_lim.max_procs = std::atoi(v.c_str());
    else if (k == "--sandbox") {
        if (v == "appcontainer") g_lim.sandbox = true;
        else if (v == "none") g_lim.sandbox = false;
        else fatal("--sandbox must be appcontainer or none");
    } else if (k == "--stderr-dir") g_stderr_dir = a.w[i + 1];
    else if (k == "--replay-dir") g_replay_dir = a.w[i + 1];
    else if (k == "--map") g_map_default = abs_path(a.w[i + 1]);
    else if (k == "--cfg") {
        const size_t e = v.find('=');
        if (e == std::string::npos || !g_cfg.set(v.substr(0, e), v.substr(e + 1))) fatal("wrong --cfg parameter: " + v);
    } else return false;
    ++i;
    return true;
}

int usage() {
    std::fprintf(stderr,
                 "Usage:\n"
                 "  arena play <exe path> <exe path> [...] (count = players of the event: MODE 0 -> 2, 1 -> 4, 2 -> 8; order = seat)\n"
                 "             [--seed S] [--mode 0|1|2] [--names n0,n1,...] [--replay file] [--json file] [common options]\n"
                 "             (the map is given with the common option --map file; the seed decides the spawn offset)\n"
                 "  arena batch [--workers K] [--replay-dir dir] [common options] < tasks\n"
                 "      task lines: BOT <index> <name> <exe>   BOTCMD <index> <name> <command line>\n"
                 "              GAME <game> <seed> <index,index,...> [KEY=VAL ...] [MAP=map file (to the end of the line)]\n"
                 "  arena calib\n"
                 "Common options: --step-ms 10 --first-ms 1000 --wall-ms 1000 --first-wall-ms 5000 --max-timeouts 20\n"
                 "          --mem-mb 1024 --max-procs 1 --sandbox appcontainer|none --stderr-dir dir --cfg KEY=VAL --map map-file\n"
                 "See the top of arena.cpp for details\n");
    return 2;
}

std::wstring abs_path(const std::wstring& p) {
    wchar_t buf[4096];
    const DWORD n = GetFullPathNameW(p.c_str(), 4096, buf, nullptr);
    if (n == 0 || n >= 4096) return p;
    return buf;
}

constexpr DWORD PROBE_EXIT = 77;  // exit code of "arena __probe": the sign that the sandbox trial run succeeded

// Run a sandbox process once under root (ending in \): copy arena.exe itself into a sandbox directory, start it with __probe in an AppContainer;
// it should exit at once with PROBE_EXIT. Returns an empty string on success, otherwise the reason.
// Purpose: on some machines (antivirus / attack surface reduction rules) freshly copied exe files are blocked in some places, and another place is used then.
std::string probe_box_root(const std::wstring& root) {
    if (!CreateDirectoryW(root.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
        return "cannot create the directory (error " + win_err(GetLastError()) + ")";
    wchar_t self[4096];
    const DWORD n = GetModuleFileNameW(nullptr, self, 4096);
    if (n == 0 || n >= 4096) return "cannot get the path of arena.exe itself";
    const std::wstring saved = g_box_root;
    g_box_root = root;
    PoolSlot pool;
    Box box;
    box.pool_slot = pool.index;
    bool missing = false;
    std::string res = box.create(self, missing);
    if (res.empty()) {
        SECURITY_CAPABILITIES caps{};
        caps.AppContainerSid = box.sid;
        SIZE_T sz = 0;
        HANDLE probe_job = CreateJobObjectW(nullptr, nullptr);
        if (!probe_job) { box.destroy(); g_box_root=saved; return "creating the probe Job failed"; }
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION ji{};
        ji.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(probe_job, JobObjectExtendedLimitInformation, &ji, sizeof ji)) { CloseHandle(probe_job); box.destroy(); g_box_root=saved; return "limiting the probe Job failed"; }
        InitializeProcThreadAttributeList(nullptr, 2, 0, &sz);
        std::vector<char> buf(sz);
        auto attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buf.data());
        const bool attr_ok=InitializeProcThreadAttributeList(attrs, 2, 0, &sz)!=FALSE;
        if (!attr_ok ||
            !UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &probe_job, sizeof probe_job, nullptr, nullptr) ||
            !UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES, &caps, sizeof caps, nullptr,
                                       nullptr)) {
            res = "setting the AppContainer attributes failed";
        } else {
            STARTUPINFOEXW si{};
            si.StartupInfo.cb = sizeof si;
            si.lpAttributeList = attrs;
            PROCESS_INFORMATION pi{};
            std::wstring cmd = L"\"" + box.exe + L"\" __probe";
            std::vector<wchar_t> env = minimal_env();
            const BOOL ok = CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE,
                                           EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
                                           env.data(), box.dir.c_str(), &si.StartupInfo, &pi);
            const DWORD ce = GetLastError();

            if (!ok) {
                res = "trial run: CreateProcess error " + win_err(ce);
            } else {
                if (WaitForSingleObject(pi.hProcess, 10000) != WAIT_OBJECT_0) {
                    TerminateProcess(pi.hProcess, 1);
                    WaitForSingleObject(pi.hProcess, 2000);
                    res = "the trial run did not finish within 10 seconds";
                } else {
                    DWORD code = 0;
                    GetExitCodeProcess(pi.hProcess, &code);
                    if (code != PROBE_EXIT) res = "trial run: exit code " + std::to_string(code) + " (blocked or cannot be loaded)";
                }
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            }
        }
        if (attr_ok) DeleteProcThreadAttributeList(attrs);
        CloseHandle(probe_job);
    }
    box.destroy();
    g_box_root = saved;
    return res;
}

void setup_common() {
    // child processes inherit the error mode: no dialog on a crash
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    if (!g_lim.sandbox) return;
    // Root of the sandbox directories (every slot/seat recreates a directory with a fixed name below it; directories are deleted after the game, identities are kept):
    //   1. if the environment variable DART_BOX_ROOT is given, only that is used (an error if the trial run fails);
    //   2. otherwise _dart_box\ next to arena.exe is tried first;
    //   3. if the trial run fails there (for example because antivirus software blocks freshly copied exe files) -> fall back to C:\bench\_dart_box\.
    // Every candidate gets a trial run first (see probe_box_root), so that a whole contest cannot end in "failed to start".
    auto with_slash = [](std::wstring r) {
        if (!r.empty() && r.back() != L'\\' && r.back() != L'/') r += L'\\';
        return r;
    };
    std::vector<std::wstring> cands;
    wchar_t v[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"DART_BOX_ROOT", v, MAX_PATH);
    const bool from_env = n > 0 && n < MAX_PATH;
    if (from_env) {
        cands.push_back(with_slash(abs_path(v)));
    } else {
        wchar_t self[4096];
        n = GetModuleFileNameW(nullptr, self, 4096);
        if (n > 0 && n < 4096) {
            std::wstring d = self;
            const size_t cut = d.find_last_of(L"\\/");
            if (cut != std::wstring::npos) cands.push_back(d.substr(0, cut + 1) + L"_dart_box\\");
        }
        CreateDirectoryW(L"C:\\bench", nullptr);
        cands.push_back(L"C:\\bench\\_dart_box\\");
    }
    std::string why;
    for (const auto& c : cands) {
        const std::string e = probe_box_root(c);
        if (e.empty()) {
            g_box_root = c;
            if (!why.empty())  // using the fallback directory: mention it on standard error (the result JSON does not change)
                std::fprintf(stderr, "arena: using sandbox directory %s instead (earlier candidates cannot be used: %s)\n", narrow(c).c_str(), why.c_str());

            return;
        }
        why += "\n  " + narrow(c) + ": " + e;
        if (e.find("1450") != std::string::npos)
            fatal("AppContainer CreateProcess error 1450 (ERROR_NO_SYSTEM_RESOURCES). This login session cannot start the identity, and another directory does not help. Stop the official contest and keep the diagnostics; restarting is no substitute for an investigation. For local tests you can use --sandbox none." + why);
        RemoveDirectoryW(c.c_str());  // deleted only if it is an empty directory
    }
    fatal(std::string("no sandbox directory can be used") + (from_env ? " (from the environment variable DART_BOX_ROOT)" : "") + ": " + why +
          "\n  Set the environment variable DART_BOX_ROOT to a directory where freshly copied exe files can run, or use --sandbox none (testing only)");
}

// consistency check of the parameters (after all --cfg have been read)
void check_cfg() {
    const std::string p = ninja::cfg_problem(g_cfg);
    if (!p.empty()) fatal("inconsistent rule parameters: " + p);
}

std::vector<std::string> split_commas(const std::string& s) {
    std::vector<std::string> v;
    size_t b = 0;
    for (;;) {
        const size_t e = s.find(',', b);
        v.push_back(s.substr(b, e == std::string::npos ? std::string::npos : e - b));
        if (e == std::string::npos) break;
        b = e + 1;
    }
    return v;
}

// a decimal integer (may have a minus sign); the whole string must be a number
bool parse_int(const std::string& s, long long& v) {
    if (s.empty()) return false;
    char* end = nullptr;
    v = std::strtoll(s.c_str(), &end, 10);
    return end && !*end;
}

int cmd_play(const Args& a) {
    Job job;
    std::vector<std::wstring> exes;
    std::wstring json_path;
    std::string names;
    for (size_t i = 2; i < a.u.size(); ++i) {
        const std::string& k = a.u[i];
        if (common_opt(a, i)) continue;
        if (k == "--seed" && i + 1 < a.u.size()) job.seed = std::strtoull(a.u[++i].c_str(), nullptr, 10);
        else if (k == "--mode" && i + 1 < a.u.size()) {
            if (!g_cfg.set("MODE", a.u[++i])) fatal("--mode must be 0, 1 or 2: " + a.u[i]);
        } else if (k == "--names" && i + 1 < a.u.size()) names = a.u[++i];
        else if (k == "--replay" && i + 1 < a.u.size()) job.replay = a.w[++i];
        else if (k == "--json" && i + 1 < a.u.size()) json_path = a.w[++i];
        else if (k.rfind("--", 0) == 0) return usage();
        else exes.push_back(a.w[i]);
    }
    check_cfg();
    job.cfg = g_cfg;
    job.map = load_map(g_map_default);
    need_mode(job.map, job.cfg, "");
    const int np = job.cfg.nplayers();
    if (int(exes.size()) != np) {
        std::fprintf(stderr, "arena: MODE %lld (%s) needs %d programs (got %d)\n", (long long)job.cfg.mode,
                     ninja::MODE_NAME[job.cfg.mode], np, int(exes.size()));
        return usage();
    }
    const std::vector<std::string> nm = names.empty() ? std::vector<std::string>() : split_commas(names);
    for (int p = 0; p < np; ++p) {
        job.path[p] = abs_path(exes[size_t(p)]);
        if (size_t(p) < nm.size() && !nm[size_t(p)].empty()) job.name[p] = nm[size_t(p)];
        else {
            std::wstring s = exes[size_t(p)];
            const size_t c = s.find_last_of(L"\\/");
            if (c != std::wstring::npos) s = s.substr(c + 1);
            if (s.size() > 4 && (s.substr(s.size() - 4) == L".exe" || s.substr(s.size() - 4) == L".EXE")) s.resize(s.size() - 4);
            job.name[p] = narrow(s);
        }
        job.name[p] = clean_name(job.name[p]);
    }
    if (!g_stderr_dir.empty()) CreateDirectoryW(g_stderr_dir.c_str(), nullptr);
    setup_common();
    std::string summary;
    const std::string res = play_game(job, &summary);
    if (!json_path.empty()) {
        const std::string e = write_file_atomic(json_path, res + "\n");
        if (!e.empty()) fatal("cannot write the result file " + narrow(json_path) + ": " + e);
    } else {
        emit(res);
    }
    std::fprintf(stderr, "%s\n", summary.c_str());
    return 0;
}

int cmd_batch(const Args& a) {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    int workers = int(si.dwNumberOfProcessors) / MAXP;  // up to 8 processes per game (4v4)
    if (workers < 1) workers = 1;
    for (size_t i = 2; i < a.u.size(); ++i) {
        if (common_opt(a, i)) continue;
        if (a.u[i] == "--workers" && i + 1 < a.u.size()) workers = std::atoi(a.u[++i].c_str());
        else return usage();
    }
    if (workers < 1) workers = 1;
    if (workers > POOL_SLOTS) workers = POOL_SLOTS;
    check_cfg();
    struct Bot {
        std::string name;
        std::wstring path;
        std::wstring cmdline;
    };
    std::vector<Bot> bots;
    std::vector<Job> jobs;
    char buf[8192];
    while (std::fgets(buf, sizeof buf, stdin)) {
        std::string l(buf);
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
        if (l.rfind("BOT ", 0) == 0) {
            int idx = 0, off = 0;
            char name[512];
            if (std::sscanf(l.c_str(), "BOT %d %511s %n", &idx, name, &off) < 2 || off == 0 || idx < 0 || idx > 100000)
                fatal("cannot read the BOT line: " + safe_raw(l, 200));
            if (int(bots.size()) <= idx) bots.resize(size_t(idx) + 1);
            bots[size_t(idx)] = {clean_name(name), abs_path(widen(l.substr(size_t(off)))), L""};
        } else if (l.rfind("BOTCMD ", 0) == 0) {
            int idx = 0, off = 0;
            char name[512];
            if (std::sscanf(l.c_str(), "BOTCMD %d %511s %n", &idx, name, &off) < 2 || off == 0 || idx < 0 || idx > 100000)
                fatal("cannot read the BOTCMD line: " + safe_raw(l, 200));
            if (int(bots.size()) <= idx) bots.resize(size_t(idx) + 1);
            const std::wstring c = widen(l.substr(size_t(off)));
            bots[size_t(idx)] = {clean_name(name), c, c};
        } else if (l.rfind("GAME ", 0) == 0) {
            Job j;
            int off = 0;
            if (std::sscanf(l.c_str(), "GAME %d %llu %n", &j.id, &j.seed, &off) < 2 || off == 0)
                fatal("cannot read the GAME line: " + safe_raw(l, 200));
            // followed by: the list of indices, any KEY=VAL, and optionally MAP=<path of a map file> at the end (the path goes to the end of the line and may contain spaces)
            std::vector<std::string> tok;
            std::wstring mapf = g_map_default;
            {
                size_t s = size_t(off);
                while (s < l.size()) {
                    while (s < l.size() && (l[s] == ' ' || l[s] == '\t')) ++s;
                    if (s >= l.size()) break;
                    if (l.compare(s, 4, "MAP=") == 0) {
                        mapf = abs_path(widen(l.substr(s + 4)));
                        break;
                    }
                    size_t e = s;
                    while (e < l.size() && l[e] != ' ' && l[e] != '\t') ++e;
                    tok.push_back(l.substr(s, e - s));
                    s = e;
                }
            }
            if (tok.empty()) fatal("the GAME line must contain <index,index,...>: " + safe_raw(l, 200));
            const std::vector<std::string> ids = split_commas(tok[0]);
            j.cfg = g_cfg;
            for (size_t k = 1; k < tok.size(); ++k) {
                const size_t e = tok[k].find('=');
                if (e == std::string::npos || !j.cfg.set(tok[k].substr(0, e), tok[k].substr(e + 1)))
                    fatal("wrong parameter on the GAME line (write KEY=VAL): " + safe_raw(tok[k], 100) + "  line: " + safe_raw(l, 200));
            }
            const std::string pr = ninja::cfg_problem(j.cfg);
            if (!pr.empty()) fatal("game " + std::to_string(j.id) + ": inconsistent rule parameters: " + pr);
            j.map = load_map(mapf);
            need_mode(j.map, j.cfg, "game " + std::to_string(j.id) + ": ");
            const int np = j.cfg.nplayers();
            if (int(ids.size()) != np)
                fatal("game " + std::to_string(j.id) + ": MODE=" + std::to_string(j.cfg.mode) + " needs " + std::to_string(np) +
                      " programs, but the number on the GAME line is " + std::to_string(ids.size()) + ": " + safe_raw(l, 200));
            for (int p = 0; p < np; ++p) {
                long long b = -1;
                if (!parse_int(ids[size_t(p)], b) || b < 0 || b >= (long long)bots.size() || bots[size_t(b)].path.empty())
                    fatal("wrong bot index on the GAME line: " + safe_raw(l, 200));
                j.path[p] = bots[size_t(b)].path;
                j.cmdline[p] = bots[size_t(b)].cmdline;
                j.name[p] = bots[size_t(b)].name;
            }
            if (!g_replay_dir.empty()) j.replay = g_replay_dir + L"\\g" + std::to_wstring(j.id) + L".txt";
            jobs.push_back(j);
        } else if (!l.empty() && l[0] != '#') {
            fatal("cannot read the task line: " + safe_raw(l, 200));
        }
    }
    if (!g_replay_dir.empty()) CreateDirectoryW(g_replay_dir.c_str(), nullptr);
    if (!g_stderr_dir.empty()) CreateDirectoryW(g_stderr_dir.c_str(), nullptr);
    setup_common();
    std::atomic<size_t> next{0};
    std::vector<std::thread> th;
    for (int w = 0; w < workers; ++w)
        th.emplace_back([&] {
            for (;;) {
                const size_t i = next.fetch_add(1);
                if (i >= jobs.size()) break;
                emit(play_game(jobs[i]));
            }
        });
    for (auto& t : th) t.join();
    return 0;
}

}  // namespace

int main() {
    const Args a = get_args();
    if (a.u.size() < 2) return usage();
    const std::string cmd = a.u[1];
    if (cmd == "__probe") return int(PROBE_EXIT);  // sandbox trial run (see probe_box_root)
    if (cmd == "sandbox-clean") {
        std::vector<std::unique_ptr<PoolSlot>> locks;
        for (int i = 0; i < POOL_SLOTS; ++i) locks.emplace_back(new PoolSlot());
        for (int i = 0; i < POOL_SLOTS; ++i) for (int p = 0; p < MAXP; ++p) {
            const HRESULT hr = DeleteAppContainerProfile(pool_name(i, p).c_str());
            if (FAILED(hr) && hr != HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) && hr != HRESULT_FROM_WIN32(ERROR_NOT_FOUND))
                fatal("deleting an identity failed (another session may still be using it): " + std::to_string((long)hr));
        }
        return 0;
    }
    if (cmd == "calib") {
        std::printf("%.0f\n", measure_per_ms());
        return 0;
    }
    if (cmd == "play" || cmd == "batch") {
        g_per_ms = measure_per_ms();
        return cmd == "play" ? cmd_play(a) : cmd_batch(a);
    }
    return usage();
}

