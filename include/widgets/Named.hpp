#pragma once
#include "Registry.hpp"

#include <gtkmm/widget.h>
#include <string>
#include <string_view>
#include <utility>

// ─────────────────────────────────────────────────────────────────────────────
// Named<W> -- the mandatory-name widget wrapper (CANON: "discipline through
// inheritance"). A GTK widget's name is optional and easy to skip, so over
// hundreds of sessions the Inspector tree becomes a forest of anonymous nodes
// and a gdb backtrace frame is a bare 0x55f... . Named<W> makes the name
// MANDATORY in its only constructor and registers the widget by construction --
// the wrong thing simply isn't expressible in app code.
//
// Written on day one, per CANON: waiting until the codebase feels the pain
// turns this into a multi-session migration.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::widgets {

// Opt-out tag for transient per-row content: named for the Inspector, but not
// entered in the diagnosis registry (CANON: the unregistered_t primitive).
struct unregistered_t { explicit unregistered_t() = default; };
inline constexpr unregistered_t unregistered{};

template <class W>
class Named : public W {
public:
    template <class... Args>
    explicit Named(std::string_view name, Args&&... args)
        : W(std::forward<Args>(args)...) {
        this->set_name(std::string(name));
        registry::add(name, this);
        m_registered = true;
    }

    template <class... Args>
    explicit Named(unregistered_t, std::string_view name, Args&&... args)
        : W(std::forward<Args>(args)...) {
        this->set_name(std::string(name));
    }

    ~Named() override { if (m_registered) registry::remove(this); }

private:
    bool m_registered = false;
};

}  // namespace slate::widgets
