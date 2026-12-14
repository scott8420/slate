cmake_minimum_required(VERSION 3.20)
project(slate VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
    # Debug by default so the solver's asserts are LIVE. Several of them are
    # load-bearing scope boundaries -- "english is not implemented", "this
    # motion state is a documented hole" -- and a Release build silently
    # removes exactly the guards that stop the core answering questions it
    # cannot actually answer.
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

# ── slate_core -- the physics ledger. NO GTK ON THIS LINK LINE, BY DESIGN. ────
# The seam between the physics and everything else is enforced by the build
# graph, not by code review: a stray gtkmm include under core/ fails to
# compile. That is what keeps the core headless-testable, and headless-testable
# is the same property as "an AI player can call it without a screen"
# (Cairn docs/two-layer-seam.md: one engine, three heads).
add_library(slate_core STATIC
    src/core/Motion.cpp
    src/core/Poly.cpp
    src/core/Rack.cpp
    src/core/Strike.cpp
    src/core/Cushion.cpp
    src/core/Pocket.cpp
    src/core/Table.cpp
    src/core/Collision.cpp
    src/core/Shot.cpp
)
target_include_directories(slate_core PUBLIC include)

# ── slate_rules -- 8-ball, on top of the core's event seam. STILL NO GTK. ────
# A SECOND library rather than more files in slate_core, and the separation is
# the architecture rather than tidiness: the rules link against the core and
# the core does not link against the rules, so the physics cannot come to
# depend on the game. That is the seam the README draws, expressed in the build
# graph where it is checkable, exactly as the no-gtkmm-on-slate_core rule is.
add_library(slate_rules STATIC
    src/rules/Report.cpp
    src/rules/Rules.cpp
    src/rules/Adjudicate.cpp
)
target_include_directories(slate_rules PUBLIC include)
target_link_libraries(slate_rules PUBLIC slate_core)

# ── slate_game -- a whole match as a value. STILL NO GTK. ────────────────────
# A THIRD library, for the same reason slate_rules was a second one. The core
# knows no game; the rules deliberately know no coordinate. A match needs both:
# a rack seed and a ball-in-hand placement are coordinates, a call and a rule
# set are not. This is where they meet, and making it its own library puts that
# meeting in the build graph where it is checkable -- slate_game links rules and
# core, and neither links back, so the rules module still has nowhere to get a
# coordinate from.
add_library(slate_game STATIC
    src/game/Match.cpp
    src/game/Session.cpp
    src/game/Player.cpp
)
target_include_directories(slate_game PUBLIC include)
target_link_libraries(slate_game PUBLIC slate_rules slate_core)

# ── slate_cue -- how a human produces a Strike. STILL NO GTK. ───────────────
# A FOURTH library, and the justification is the same one that made the other
# three: it is a seam worth having the build graph enforce.
#
# This is the arithmetic of a HEAD -- pointer to aim, drag to speed, a point on
# a ball's face to a tip offset, and the viewport factor that turns widget-px
# into table-metres. None of it touches a toolkit, and until s9 all of it either
# did not exist or was trapped inside a header that includes gtkmm, where the
# selftest could not reach it. `Viewport` in particular spent five sessions as
# the one place the px-per-metre factor lives AND the one place the suite could
# not assert on.
#
# What the seam buys, beyond testability: an AI player and a replayed match file
# are the same kind of citizen as the mouse. All three are functions that end in
# a Strike, and none of them needs a display -- which is the claim the README has
# made since s1. slate_cue links slate_core and nothing links slate_cue except
# the heads.
add_library(slate_cue STATIC
    src/cue/Viewport.cpp
    src/cue/Aim.cpp
)
target_include_directories(slate_cue PUBLIC include)
target_link_libraries(slate_cue PUBLIC slate_core)

# ── slate_selftest -- exercises the core with no display ─────────────────────
# Asserts against closed-form analytic results, several of them independent of
# every constant in the project. This is the empirical half of acceptance.
add_executable(slate_selftest src/selftest.cpp)
target_link_libraries(slate_selftest PRIVATE slate_core slate_rules slate_game slate_cue)

enable_testing()
add_test(NAME selftest COMMAND slate_selftest)

# ── slate -- the GTK app ─────────────────────────────────────────────────────
# Conditional ON PURPOSE, and noisily so. The core above must build and test in
# an environment with no GTK at all -- that is the seam being real rather than
# asserted. A missing toolkit therefore skips the app instead of failing the
# build, but it says so loudly: a silently-skipped target is a surprise, and
# surprise-free builds are the rule (CANON).
find_package(PkgConfig REQUIRED)
pkg_check_modules(GTKMM gtkmm-4.0)
find_package(spdlog QUIET)

if(GTKMM_FOUND AND spdlog_FOUND)
    # The Shell is a SPLIT CLASS across TUs by category (see the index in
    # include/Shell.hpp); all parts compile into the one slate::Shell.
    add_executable(slate
        src/main.cpp
        src/App.cpp
        src/Appearance.cpp
        src/Shell.cpp
        src/Shell_zones.cpp
        src/Shell_bindings.cpp
        src/Shell_handlers.cpp
        src/TableView.cpp
        src/TipView.cpp
        src/Registry.cpp
        src/Log.cpp
        src/AboutWindow.cpp
    )
    target_compile_definitions(slate PRIVATE SLATE_VERSION="${PROJECT_VERSION}")
    # The app icon, compiled into the binary so an uninstalled build has it too.
    find_program(GLIB_COMPILE_RESOURCES glib-compile-resources)
    if(GLIB_COMPILE_RESOURCES)
        set(SLATE_GRESOURCE_C ${CMAKE_CURRENT_BINARY_DIR}/slate_resources.c)
        add_custom_command(
            OUTPUT  ${SLATE_GRESOURCE_C}
            COMMAND ${GLIB_COMPILE_RESOURCES} --target=${SLATE_GRESOURCE_C}
                    --sourcedir=${CMAKE_CURRENT_SOURCE_DIR}/data --generate-source
                    ${CMAKE_CURRENT_SOURCE_DIR}/data/slate.gresource.xml
            DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/data/slate.gresource.xml
                    ${CMAKE_CURRENT_SOURCE_DIR}/data/io.github.scott8420.Slate.svg
                    ${CMAKE_CURRENT_SOURCE_DIR}/data/slate-logo-symbolic.svg
            VERBATIM)
        enable_language(C)
        target_sources(slate PRIVATE ${SLATE_GRESOURCE_C})
    else()
        message(STATUS "slate: glib-compile-resources not found -- the icon shows only once installed.")
    endif()
    target_include_directories(slate PRIVATE include ${GTKMM_INCLUDE_DIRS})
    target_link_libraries(slate     PRIVATE ${GTKMM_LIBRARIES} slate_core slate_rules slate_game slate_cue spdlog::spdlog)
    target_link_directories(slate   PRIVATE ${GTKMM_LIBRARY_DIRS})
    target_compile_options(slate    PRIVATE ${GTKMM_CFLAGS_OTHER})
    message(STATUS "slate: GTK app target ENABLED")
else()
    message(STATUS "slate: GTK app target SKIPPED -- gtkmm-4.0 and/or spdlog not found.")
    message(STATUS "slate: the GTK-free core and its selftest still build and run.")
    message(STATUS "slate: install libgtkmm-4.0-dev libspdlog-dev to build the app.")
endif()
