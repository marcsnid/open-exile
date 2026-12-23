// Author: xq, Sunday 2020-02-02

#include "pc.menu.hpp"
#include "pc.menus.hpp"

OpenBoEPCEditMenu::OpenBoEPCEditMenu() = default;

bool OpenBoEPCEditMenu::handle_event(const ui::Event& event) {
	if(event.type == ui::Event::KeyPressed && handle_keypressed_event(event))
		return true;
	return false;
}

bool OpenBoEPCEditMenu::handle_keypressed_event(const ui::Event& event) const {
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

bool OpenBoEPCEditMenu::handle_ctrl_keypress(const ui::Event& event) const {
	bool consumed = false;
	switch(event.key.code) {
		case ui::Keyboard::S:
			handle_menu_choice(eMenu::FILE_SAVE);
			consumed = true;
			break;
		case ui::Keyboard::W:
			handle_menu_choice(eMenu::FILE_CLOSE);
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

bool OpenBoEPCEditMenu::handle_ctrl_shift_keypress(const ui::Event& event) const {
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

bool OpenBoEPCEditMenu::is_control_key_pressed() const {
	return ui::Keyboard::isKeyPressed(ui::Keyboard::LControl)
		|| ui::Keyboard::isKeyPressed(ui::Keyboard::RControl);
}

bool OpenBoEPCEditMenu::is_shift_key_pressed() const {
	return ui::Keyboard::isKeyPressed(ui::Keyboard::LShift)
		|| ui::Keyboard::isKeyPressed(ui::Keyboard::RShift);
}

void OpenBoEPCEditMenu::draw() {}

void OpenBoEPCEditMenu::update_for_editor_state(bool, bool) {}
