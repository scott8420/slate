#include "Log.hpp"

#include <spdlog/sinks/stdout_color_sinks.h>

#include <array>
#include <cstdlib>
#include <string>

namespace slate::log {

namespace {
constexpr int kAreaCount = 5;

const char* area_name(Area a) {
    switch (a) {
        case Area::App:      return "app";
        case Area::Shell:    return "shell";
        case Area::Registry: return "registry";
        case Area::Physics:  return "physics";
        case Area::View:     return "view";
    }
    return "?";
}

std::array<std::shared_ptr<spdlog::logger>, kAreaCount>& loggers() {
    static std::array<std::shared_ptr<spdlog::logger>, kAreaCount> a{};
    return a;
}
}  // namespace

void init() {
    auto sink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
    auto& a = loggers();
    for (int i = 0; i < kAreaCount; ++i) {
        auto lg = std::make_shared<spdlog::logger>(area_name(static_cast<Area>(i)), sink);
        lg->set_level(spdlog::level::info);
        a[static_cast<std::size_t>(i)] = lg;
    }

    // ── SLATE_TRACE=view,physics -- log mode, from outside ───────────────────
    // The runtime toggle already existed as a menu item, which is the right
    // affordance for Scott mid-session and useless to a HARNESS: by the time a
    // script could click it, the thing it wanted to watch has happened. The
    // working rules say two failures drop to log mode; s9's smoke hit that bar
    // and could not get there, because turning an area up needed a hand.
    //
    // Areas are named exactly as they are printed, so the thing you read in the
    // log is the thing you type to get more of it.
    if (const char* spec = std::getenv("SLATE_TRACE")) {
        const std::string s{spec};
        for (int i = 0; i < kAreaCount; ++i) {
            const std::string nm = area_name(static_cast<Area>(i));
            if (s.find(nm) != std::string::npos) {
                a[static_cast<std::size_t>(i)]->set_level(spdlog::level::trace);
                a[static_cast<std::size_t>(i)]->info("area at TRACE (SLATE_TRACE)");
            }
        }
    }
}

std::shared_ptr<spdlog::logger> get(Area area) {
    return loggers()[static_cast<std::size_t>(area)];
}

void set_level(Area area, spdlog::level::level_enum level) {
    if (auto lg = get(area)) lg->set_level(level);
}

}  // namespace slate::log
