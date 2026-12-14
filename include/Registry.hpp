#pragma once
#include <cstddef>
#include <string>
#include <string_view>

namespace Gtk { class Widget; }

// ─────────────────────────────────────────────────────────────────────────────
// Registry -- the live address book (CANON: "the substrate registry is a live
// address book"). name -> widget*, filled by Named<W> at construction, cleared
// at destruction. Mirrors what exists RIGHT NOW.
//
// Slate is Pole A of the widget-naming fork (Cairn docs/widget-naming.md): the
// only reader of a name is a human at a debugger, so names are dotted-readable
// and there is no invoke/query/emit machinery. Nothing addresses widgets by
// name programmatically. If a script layer ever arrives, re-read that page
// before growing this one.
// ─────────────────────────────────────────────────────────────────────────────
namespace slate::registry {

void add(std::string_view name, Gtk::Widget* w);
void remove(Gtk::Widget* w);
Gtk::Widget* find(std::string_view name);
void dump();
std::size_t size();

}  // namespace slate::registry
