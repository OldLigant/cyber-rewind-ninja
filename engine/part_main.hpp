// ------------------------------------------------------------------ 选手主循环

template <class Bot>
auto call_init(Bot& b, const GameInfo& gi, int) -> decltype(b.init(gi), void()) { b.init(gi); }
template <class Bot>
void call_init(Bot&, const GameInfo&, long) {}

inline const GameInfo*& current_info() {
    static thread_local const GameInfo* p = nullptr;
    return p;
}
// 本局的固定信息（参数、地图、谁是队友）。decide() 里随时可以调。
inline const GameInfo& info() { return *current_info(); }

template <class Bot>
int run_bot() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    static GameInfo gi;
    if (!read_info(std::cin, gi)) return 0;
    current_info() = &gi;
    static Bot bot;
    call_init(bot, gi, 0);
    static Obs o;
    static PathTracker tracker;
    while (read_obs(std::cin, gi, o)) {
        sync_map(gi, o);
        tracker.feed(o, gi.cfg.rewind_back);
        const Action a = bot.decide(o);
        std::cout << a.mx << ' ' << a.my << ' ' << a.act << ' ' << a.ax << ' ' << a.ay << ' ' << a.skill << ' ' << a.arg << ' ' << a.msg
                  << '\n' << std::flush;
    }
    return 0;
}

}  // namespace ninja

#ifndef NINJA_NO_MAIN
#define NINJA_MAIN(BotType) \
    int main() { return ninja::run_bot<BotType>(); }
#else
#define NINJA_MAIN(BotType)
#endif
