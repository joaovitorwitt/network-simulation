#pragma once

// The Help menu (#113, #136): the user guide, from the copy that ships next to the editor and from
// the project's page on the web, and the feedback page.

namespace netsim::designer {

struct App;

// Draws the Help menu's items inside the main menu bar's "Help" menu.
void draw_help_menu_items(App& app);

} // namespace netsim::designer
