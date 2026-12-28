// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Tree.h"

#include <tactility/std/string.hpp>
#include <tactility/std/vector.hpp>

#include <cstddef>
#include <cstdint>

enum class Combinator { Descendant, Child };
enum class Root { Any, Screen, Top };
enum class FilterKind { Checked, Disabled, Focused, Clickable, Visible, TextEquals, TextContains, OwnTextEquals };

struct Filter {
    FilterKind kind = FilterKind::Checked;
    bool negate = false;
    tt::std::string text;
};

struct Step {
    Combinator combinator = Combinator::Descendant;
    /** Empty matches any type */
    tt::std::string type;
    tt::std::vector<Filter> filters;
    int32_t nth = -1;
    int32_t index = -1;
    bool any = false;
};

struct Path {
    Root root = Root::Any;
    tt::std::vector<Step> steps;
};

struct Selector {
    tt::std::vector<Path> paths;
};

/**
 * Parses @a text (see README.md for the syntax).
 * @param error filled with "column N: message" on failure
 */
bool selectorParse(const char* text, Selector& selector, char* error, size_t errorSize);

/** All matching objects in tree order. Requires the LVGL lock. */
void selectorMatch(const Selector& selector, ObjectList& results);
