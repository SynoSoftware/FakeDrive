// The help of the command line.
#pragma once

#include <string>

enum class Help {
    // The examples, which fit one screen.
    Quick,
    // Every setting, command and exit code.
    Full,
};

// The text of `screen`. With `color` it holds the color codes of a console.
std::wstring help(Help screen, bool color);
