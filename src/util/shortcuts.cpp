#include "shortcuts.h"
#include <map>

std::string platformShortcut(const std::string& shortcut) {
#ifdef __APPLE__
	// combos a plain modifier swap would get wrong
	static const std::map<std::string, std::string> overrides = {
		{"Ctrl+M", "Cmd+Opt+M"}, // plain Cmd+M is the system Minimize
	};

	std::map<std::string, std::string>::const_iterator it = overrides.find(shortcut);
	if (it != overrides.end())
		return it->second;

	std::string out = shortcut;
	size_t pos = out.find("Ctrl+");
	if (pos != std::string::npos)
		out.replace(pos, 5, "Cmd+");

	pos = out.find("Alt+");
	if (pos != std::string::npos)
		out.replace(pos, 4, "Opt+");

	return out;
#else
	return shortcut;
#endif
}
