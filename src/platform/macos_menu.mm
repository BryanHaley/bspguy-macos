#include "macos_menu.h"

#import <Cocoa/Cocoa.h>

static std::vector<std::string> g_clicks;
static std::string g_hoveredPath;
static std::string g_menuSignature;

@interface BspguyMenuTarget : NSObject <NSMenuDelegate>
@end

@implementation BspguyMenuTarget

- (void)itemPicked:(NSMenuItem*)sender {
	g_clicks.push_back([[sender representedObject] UTF8String]);
}

- (void)menu:(NSMenu*)menu willHighlightItem:(NSMenuItem*)item {
	g_hoveredPath = item && [item representedObject] ? [[item representedObject] UTF8String] : "";
}

@end

static BspguyMenuTarget* g_menuTarget = nil;

// Shortcut strings arrive already translated for the platform, so this only has
// to turn "Cmd+Opt+S" into the AppKit equivalent.
static bool keyEquivalent(const std::string& shortcut, NSString** key, NSEventModifierFlags* mods) {
	*mods = 0;

	std::string token, last;
	for (char c : shortcut + "+") {
		if (c != '+') {
			token += c;
			continue;
		}
		if (token == "Cmd")        *mods |= NSEventModifierFlagCommand;
		else if (token == "Opt")   *mods |= NSEventModifierFlagOption;
		else if (token == "Shift") *mods |= NSEventModifierFlagShift;
		else                       last = token;
		token.clear();
	}

	if (last == "Enter")
		*key = @"\r";
	else if (last.size() == 1)
		*key = [[NSString stringWithUTF8String:last.c_str()] lowercaseString];
	else
		return false;

	return *mods != 0;
}

// Everything imgui drew is a plain command or submenu, so the tree maps
// directly onto NSMenuItems.
static void buildMenu(NSMenu* menu, const std::vector<MacMenuItem>& items) {
	for (const MacMenuItem& item : items) {
		if (item.separator) {
			[menu addItem:[NSMenuItem separatorItem]];
			continue;
		}

		NSString* label = [NSString stringWithUTF8String:item.label.c_str()];
		NSMenuItem* nsItem = [[NSMenuItem alloc] initWithTitle:label action:nil keyEquivalent:@""];
		[nsItem setRepresentedObject:[NSString stringWithUTF8String:item.path.c_str()]];

		if (!item.tooltip.empty())
			[nsItem setToolTip:[NSString stringWithUTF8String:item.tooltip.c_str()]];

		if (item.submenu) {
			NSMenu* sub = [[NSMenu alloc] initWithTitle:label];
			[sub setAutoenablesItems:NO];
			[sub setDelegate:g_menuTarget];
			buildMenu(sub, item.children);
			[nsItem setSubmenu:sub];
		}
		else {
			[nsItem setTarget:g_menuTarget];
			[nsItem setAction:@selector(itemPicked:)];
			[nsItem setState:item.checked ? NSControlStateValueOn : NSControlStateValueOff];

			NSString* key = nil;
			NSEventModifierFlags mods = 0;
			if (!item.shortcut.empty() && keyEquivalent(item.shortcut, &key, &mods)) {
				[nsItem setKeyEquivalent:key];
				[nsItem setKeyEquivalentModifierMask:mods];
			}
		}

		[nsItem setEnabled:item.enabled];
		[menu addItem:nsItem];
	}
}

// Rebuilding while a menu is open would close it, so only rebuild on a real change.
static std::string signature(const std::vector<MacMenuItem>& items) {
	std::string sig;
	for (const MacMenuItem& item : items) {
		sig += item.separator ? "-" : item.label;
		sig += item.shortcut;
		sig += item.enabled ? "1" : "0";
		sig += item.checked ? "1" : "0";
		sig += "(" + signature(item.children) + ")";
	}
	return sig;
}

void mac_set_menu(const std::vector<MacMenuItem>& menus) {
	std::string sig = signature(menus);
	if (sig == g_menuSignature)
		return;
	g_menuSignature = sig;

	if (!g_menuTarget)
		g_menuTarget = [[BspguyMenuTarget alloc] init];

	NSMenu* bar = [NSApp mainMenu];
	if (!bar) {
		bar = [[NSMenu alloc] init];
		[NSApp setMainMenu:bar];
	}

	// glfw builds the apple and window menus; keep both and replace the rest
	NSMenuItem* windowMenu = nil;
	for (NSMenuItem* item in [bar itemArray]) {
		if ([item submenu] == [NSApp windowsMenu])
			windowMenu = item;
	}

	while ([bar numberOfItems] > 1)
		[bar removeItemAtIndex:1];

	buildMenu(bar, menus);

	// convention puts Window just before Help
	if (windowMenu) {
		NSInteger at = [bar numberOfItems];
		if (at > 1 && [[[bar itemAtIndex:at - 1] title] isEqualToString:@"Help"])
			at--;
		[bar insertItem:windowMenu atIndex:at];
	}
}

bool mac_pop_menu_click(std::string& path) {
	if (g_clicks.empty())
		return false;

	path = g_clicks.front();
	g_clicks.erase(g_clicks.begin());
	return true;
}

std::string mac_hovered_menu_path() {
	return g_hoveredPath;
}
