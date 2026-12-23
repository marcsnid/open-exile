// Author: xq, Saturday 2020-01-25

#include "boe.menu.hpp"
#include "boe.menus.hpp"

#include <stdexcept>

OpenBoEMenu::OpenBoEMenu(cUniverse& universe) : univ(universe) {}

bool OpenBoEMenu::handle_event(const ui::Event& event) {
	if(event.type == ui::Event::KeyPressed && handle_keypressed_event(event))
		return true;
	return false;
}

bool OpenBoEMenu::handle_keypressed_event(const ui::Event& event) const {
	bool consumed = false;
	if(is_control_key_pressed()) {
		if(is_shift_key_pressed())
			consumed = handle_ctrl_shift_keypress(event);
		else
			consumed = handle_ctrl_keypress(event);
	}

	switch(event.key.code) {
		case ui::Keyboard::F1:
			handle_menu_choice(eMenu::HELP_TOC);
			consumed = true;
			break;
		default: break;
	}
	return consumed;
}

bool OpenBoEMenu::handle_ctrl_keypress(const ui::Event& event) const {
	bool consumed = false;
	switch(event.key.code) {
		case ui::Keyboard::S:
			handle_menu_choice(eMenu::FILE_SAVE);
			consumed = true;
			break;
		case ui::Keyboard::A:
			handle_menu_choice(eMenu::ACTIONS_ALCHEMY);
			consumed = true;
			break;
		case ui::Keyboard::W:
			handle_menu_choice(eMenu::ACTIONS_WAIT);
			consumed = true;
			break;
		case ui::Keyboard::N:
			handle_menu_choice(eMenu::FILE_NEW);
			consumed = true;
			break;
		case ui::Keyboard::O:
			handle_menu_choice(eMenu::FILE_OPEN);
			consumed = true;
			break;
		case ui::Keyboard::Q:
			handle_menu_choice(eMenu::QUIT);
			consumed = true;
			break;
		default: break;
	}
	return consumed;
}

bool OpenBoEMenu::handle_ctrl_shift_keypress(const ui::Event& event) const {
	bool consumed = false;
	switch(event.key.code) {
		case ui::Keyboard::S:
			handle_menu_choice(eMenu::FILE_SAVE_AS);
			consumed = true;
			break;
		default: break;
	}
	return consumed;
}

bool OpenBoEMenu::is_control_key_pressed() const {
	return ui::Keyboard::isKeyPressed(ui::Keyboard::LControl)
		|| ui::Keyboard::isKeyPressed(ui::Keyboard::RControl);
}

bool OpenBoEMenu::is_shift_key_pressed() const {
	return ui::Keyboard::isKeyPressed(ui::Keyboard::LShift)
		|| ui::Keyboard::isKeyPressed(ui::Keyboard::RShift);
}

void OpenBoEMenu::draw() {}

void OpenBoEMenu::update_for_game_state(eGameMode, bool) {}

void OpenBoEMenu::update_spell_menus() {}

void OpenBoEMenu::update_monsters_menu() {}
