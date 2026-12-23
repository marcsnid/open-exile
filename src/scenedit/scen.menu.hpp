// Author: xq, Tuesday 2020-01-28

#ifndef SCEN_MENU_HPP
#define SCEN_MENU_HPP

#include <vector>
#include "tools/undo.hpp"
#include "tools/event_listener.hpp"
#include "tools/drawable.hpp"

// Linux currently uses a keyboard-shortcut-only menu implementation.
class OpenBoESceneditMenu : public iEventListener, public iDrawable {
public:
	OpenBoESceneditMenu();

	bool handle_event(const ui::Event&) override;
	void draw() override;
	void update_for_mode(short mode);
	void update_edit_menu(cUndoList const&);

private:
	bool handle_keypressed_event(const ui::Event&) const;
	bool handle_ctrl_keypress(const ui::Event&) const;
	bool handle_ctrl_shift_keypress(const ui::Event&) const;
	bool is_control_key_pressed() const;
	bool is_shift_key_pressed() const;
};

#endif
