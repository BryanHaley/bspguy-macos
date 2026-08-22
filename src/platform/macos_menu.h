#pragma once
#include <string>
#include <vector>

// A menu recorded from the imgui menu code, mirrored into the macOS menu bar.
struct MacMenuItem {
	std::string label;
	std::string tooltip;
	std::string shortcut;  // imgui style, e.g. "Ctrl+Alt+S"
	std::string path;    // full path, e.g. "File/Export/Entities (.ent)"
	bool separator = false;
	bool submenu = false;
	bool enabled = true;
	bool checked = false;
	std::vector<MacMenuItem> children;
};

// Replaces the app menus, but only if anything actually changed.
void mac_set_menu(const std::vector<MacMenuItem>& menus);

// Path of the item the user picked since the last call, if any.
bool mac_pop_menu_click(std::string& path);

// Path of the item the mouse is over, or empty.
std::string mac_hovered_menu_path();
