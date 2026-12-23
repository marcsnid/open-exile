#ifndef BOE_MENU_HPP
#define BOE_MENU_HPP

// Author: xq, Saturday 2020-01-25

#include <vector>
#include "universe/universe.hpp"
#include "boe.consts.hpp"
#include "spell.hpp"
#include "skills_traits.hpp"
#include "tools/event_listener.hpp"
#include "tools/drawable.hpp"

// Linux currently uses a keyboard-shortcut-only menu implementation.
// The SDL3 menu bar is the next UI step; the public interface is kept
// compatible with the native menu implementations.
class OpenBoEMenu : public iEventListener, public iDrawable {
public:
	explicit OpenBoEMenu(cUniverse&);

	bool handle_event(const ui::Event&) override;
	void draw() override;
	void update_for_game_state(eGameMode overall_mode, bool party_in_memory);
	void update_spell_menus();
	void update_monsters_menu();

private:
	cUniverse& univ;
	bool handle_keypressed_event(const ui::Event&) const;
	bool handle_ctrl_keypress(const ui::Event&) const;
	bool handle_ctrl_shift_keypress(const ui::Event&) const;
	bool is_control_key_pressed() const;
	bool is_shift_key_pressed() const;
};

#endif
