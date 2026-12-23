// Author: xq, Sunday 2020-02-02

#ifndef PC_MENU_HPP
#define PC_MENU_HPP

#include <vector>
#include "ui/Window/Event.hpp"

// Linux currently uses a keyboard-shortcut-only menu implementation.
class OpenBoEPCEditMenu {
public:
	OpenBoEPCEditMenu();
	bool handle_event(const ui::Event&);
	void draw();
	void update_for_editor_state(bool party_in_memory, bool party_in_scenario);

private:
	bool handle_keypressed_event(const ui::Event&) const;
	bool handle_ctrl_keypress(const ui::Event&) const;
	bool handle_ctrl_shift_keypress(const ui::Event&) const;
	bool is_control_key_pressed() const;
	bool is_shift_key_pressed() const;
};

#endif
