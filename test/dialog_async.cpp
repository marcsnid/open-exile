//
//  dialog_async.cpp
//  BoE
//
//  Regression tests for the non-blocking dialog stack (cDialog::openAsync /
//  pumpAsync / pumpAsyncChild).
//
//  The tricky part is nesting: a dialog must drive the dialogs *it* opened, and
//  must never step a dialog that was opened before it — those are ancestors and
//  have to stay frozen (and unfocused) while the newer dialog is on top.
//  Getting this wrong silently desynchronizes replays, because the ancestor
//  consumes the actions meant for the dialog in front of it.
//

#include "catch.hpp"
#include <filesystem>
#include "fileio/resmgr/res_dialog.hpp"
#include "fileio/resmgr/res_font.hpp"
#include "fileio/resmgr/res_cursor.hpp"
#include "fileio/resmgr/res_image.hpp"
#include "dialogxml/dialogs/dialog.hpp"

namespace {
// RAII wrapper around the resource paths the dialog code needs.
struct DialogResources {
	DialogResources() {
		auto root = fs::current_path()/"..";
		ResMgr::fonts.pushPath(root/"rsrc"/"fonts");
		ResMgr::graphics.pushPath(root/"rsrc"/"graphics");
		ResMgr::dialogs.pushPath(root/"rsrc"/"dialogs");
		ResMgr::cursors.pushPath(root/"rsrc"/"cursors");
		if(!cDialog::wasInitCalled()) cDialog::init();
	}
	~DialogResources() {
		ResMgr::cursors.popPath();
		ResMgr::dialogs.popPath();
		ResMgr::graphics.popPath();
		ResMgr::fonts.popPath();
	}
};

// A dialog needs a real (if headless) SDL window to exist at all. Without video
// we can't drive the stack, so skip instead of failing.
bool video_available() {
	static int available = -1;
	if(available < 0) {
		ui::RenderWindow probe(ui::VideoMode(64, 64), "async-probe", ui::Style::Hidden);
		available = probe.getSdlWindow() ? 1 : 0;
	}
	return available == 1;
}
} // namespace

TEST_CASE("Only dialogs opened after a dialog began are pumped as its children") {
	cDialog ancestor, reopened, self;

	// Nothing on the stack: nothing to pump.
	CHECK_FALSE(cDialog::hasAsyncChildToPump(0, 0, nullptr, &self));

	// This dialog is the only async dialog on the stack: the host loop owns it,
	// so it must not pump itself (that would recurse).
	CHECK_FALSE(cDialog::hasAsyncChildToPump(1, 0, &self, &self));

	// A blocking dialog that began while `ancestor` was already open: the stack
	// is unchanged from its point of view, so it has no child to pump. This is
	// the case that used to walk into, and pump, the ancestor behind it.
	CHECK_FALSE(cDialog::hasAsyncChildToPump(1, 1, &ancestor, &self));

	// A dialog opened after this one began is a genuine child and is pumped.
	CHECK(cDialog::hasAsyncChildToPump(2, 0, &reopened, &self));

	// Deeper nesting: the top of the stack is the only one that gets pumped,
	// whichever level we ask from.
	CHECK(cDialog::hasAsyncChildToPump(3, 0, &reopened, &self));
}

TEST_CASE("Nested async dialogs are pumped youngest-first") {
	if(!video_available()) {
		WARN("SDL window creation unavailable; skipping async dialog test");
		return;
	}
	DialogResources res;

	cDialog parent(*ResMgr::dialogs.get("quit-confirm-nosave"));
	bool parent_done = false;
	parent.openAsync([&parent_done](cDialog&) { parent_done = true; });
	REQUIRE(cDialog::asyncOpen());

	// The parent's child is opened on top of it.
	cDialog* child = new cDialog(*ResMgr::dialogs.get("quit-confirm-nosave"));
	bool child_done = false;
	child->openAsync([&child, &child_done](cDialog&) {
		child_done = true;
		delete child;
		child = nullptr;
	});

	// The parent drives its own child, and the child does not pump itself.
	CHECK(cDialog::pumpAsyncChild(&parent));
	CHECK_FALSE(child_done);
	CHECK_FALSE(cDialog::pumpAsyncChild(child));

	// Closing the child runs its callback exactly once, and ownership is
	// released by that callback (the child deletes itself).
	REQUIRE(child != nullptr);
	child->setResult(std::string("cancel"));
	child->toast(true);
	CHECK(cDialog::pumpAsync());
	CHECK(child_done);
	CHECK(child == nullptr);
	CHECK_FALSE(parent_done);
	CHECK_FALSE(cDialog::pumpAsyncChild(&parent));

	// The parent is still the host loop's to pump, and closing it is final.
	parent.setResult(std::string("cancel"));
	parent.toast(true);
	CHECK(cDialog::pumpAsync());
	CHECK(parent_done);
	CHECK_FALSE(cDialog::asyncOpen());
	CHECK_FALSE(cDialog::pumpAsync());
}
