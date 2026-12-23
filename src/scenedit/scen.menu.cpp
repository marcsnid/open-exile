// Author: xq, Tuesday 2020-01-28

#include "scen.menu.hpp"
#include "scen.menus.hpp"

OpenBoESceneditMenu::OpenBoESceneditMenu() = default;

bool OpenBoESceneditMenu::handle_event(const ui::Event& event) {
	if(event.type == ui::Event::KeyPressed && handle_keypressed_event(event))
		return true;
	return false;
}

bool OpenBoESceneditMenu::handle_keypressed_event(const ui::Event& event) const {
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

bool OpenBoESceneditMenu::handle_ctrl_keypress(const ui::Event& event) const {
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
		case ui::Keyboard::Z:
			handle_menu_choice(eMenu::EDIT_UNDO);
			consumed = true;
			break;
		case ui::Keyboard::Y:
			handle_menu_choice(eMenu::EDIT_REDO);
			consumed = true;
			break;
		case ui::Keyboard::X:
			handle_menu_choice(eMenu::EDIT_CUT);
			consumed = true;
			break;
		case ui::Keyboard::C:
			handle_menu_choice(eMenu::EDIT_COPY);
			consumed = true;
			break;
		case ui::Keyboard::V:
			handle_menu_choice(eMenu::EDIT_PASTE);
			consumed = true;
			break;
		case ui::Keyboard::A:
			handle_menu_choice(eMenu::EDIT_SELECT_ALL);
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
		case ui::Keyboard::N:
			handle_menu_choice(eMenu::FILE_NEW);
			consumed = true;
			break;
		default: break;
	}
	return consumed;
}

bool OpenBoESceneditMenu::handle_ctrl_shift_keypress(const ui::Event& event) const {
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

bool OpenBoESceneditMenu::is_control_key_pressed() const {
	return ui::Keyboard::isKeyPressed(ui::Keyboard::LControl)
		|| ui::Keyboard::isKeyPressed(ui::Keyboard::RControl);
}

bool OpenBoESceneditMenu::is_shift_key_pressed() const {
	return ui::Keyboard::isKeyPressed(ui::Keyboard::LShift)
		|| ui::Keyboard::isKeyPressed(ui::Keyboard::RShift);
}

void OpenBoESceneditMenu::draw() {}

void OpenBoESceneditMenu::update_for_mode(short) {}

void OpenBoESceneditMenu::update_edit_menu(cUndoList const&) {}
