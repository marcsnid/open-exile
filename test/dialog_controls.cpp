//
//  dialog_controls.cpp
//  BoE
//
//  Regression tests for the dialog control press/release model. Simple
//  controls (buttons, LEDs) defer the click until mouse-up so the dialog's
//  event loop stays in control; complex controls keep their own handling.
//

#include "catch.hpp"
#include "gfx/compat/ui.hpp"
#include "dialogxml/dialogs/dlogevt.hpp"
#include "dialogxml/widgets/button.hpp"
#include "dialogxml/widgets/field.hpp"
#include "dialogxml/widgets/scrollbar.hpp"
#include "tools/prefs.hpp"

TEST_CASE("Dialog controls use a non-blocking press cycle") {
	bool was_playing_sounds = get_bool_pref("PlaySounds", true);
	set_pref("PlaySounds", false); // avoid loading sound resources in tests

	ui::RenderWindow win(ui::VideoMode(200, 100), "controls-test", ui::Style::Hidden);
	if(!win.getSdlWindow()) {
		set_pref("PlaySounds", was_playing_sounds);
		WARN("SDL window creation unavailable; skipping dialog control test");
		return;
	}
	cParentless parent(win);

	cButton button(parent);
	button.setBounds(rectangle{10, 10, 30, 60});
	CHECK_FALSE(button.isDepressed());

	REQUIRE(button.beginPress(location{20, 20}));
	CHECK(button.isDepressed());

	// Dragging outside the button releases the visual pressed state.
	button.dragPress(location{150, 80});
	CHECK_FALSE(button.isDepressed());
	CHECK_FALSE(button.endPress(location{150, 80}));
	CHECK_FALSE(button.isDepressed());

	// A normal press/release inside the frame counts as a click.
	REQUIRE(button.beginPress(location{20, 20}));
	CHECK(button.endPress(location{25, 25}));
	CHECK_FALSE(button.isDepressed());

	// Losing focus mid-press cancels it.
	REQUIRE(button.beginPress(location{20, 20}));
	button.cancelPress();
	CHECK_FALSE(button.isDepressed());

	// Text fields own the press too (drag selection), and a field with no
	// maximum cannot start a scrollbar press.
	cTextField field(parent);
	field.setBounds(rectangle{0, 0, 20, 120});
	CHECK(field.beginPress(location{5, 5}));
	field.cancelPress();

	cScrollbar scrollbar(parent);
	scrollbar.setBounds(rectangle{150, 0, 160, 100});
	CHECK_FALSE(scrollbar.beginPress(location{155, 5})); // max == 0

	set_pref("PlaySounds", was_playing_sounds);
}
