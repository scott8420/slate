#pragma once
#include <spdlog/spdlog.h>
#include <memory>

// ─────────────────────────────────────────────────────────────────────────────
// Log -- per-area logging, runtime-toggleable (CANON: "per-area logging areas
// with runtime toggle"). Areas are named by CONCERN, not by file.
//
// `physics` is the one that matters most here: turn it to TRACE and every
// motion-state transition prints with its exact time, which is the empirical
// half of convergent evidence for a domain where "looks about right" is
// worthless.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::log {

enum class Area { App, Shell, Registry, Physics, View };

std::shared_ptr<spdlog::logger> get(Area area);
void init();
void set_level(Area area, spdlog::level::level_enum level);

}  // namespace slate::log
