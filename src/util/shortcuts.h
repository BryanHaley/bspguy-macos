#pragma once
#include <string>

// Menu shortcuts are written windows-style at the call site. Mac swaps the
// modifiers so only Cmd works there, never Ctrl.
std::string platformShortcut(const std::string& shortcut);
