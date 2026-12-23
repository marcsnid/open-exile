#include <ui/Graphics.hpp>
#include "location.hpp"

void init_main_buttons();
void Set_up_win ();
void redraw_screen();
void do_button_action(short which_pc,short which_button);
ui::Vector2f translate_mouse_coordinates(ui::Vector2i const point);
extern short pc_edit_page; ///< Which group of six PCs the party list shows
bool handle_pc_edit_page_click(location where); ///< Handle a click on the party-list pager arrows
