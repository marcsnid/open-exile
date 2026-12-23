
#include "cursors.hpp"
// #include "restypes.hpp" // Include before X11 to avoid macro conflicts in SDL3
#include "fileio/resmgr/res_cursor.hpp"
#include <ui/Graphics.hpp>

namespace x11 {

    #include <X11/Xlib.h>
    #include <X11/cursorfont.h>

}

x11::Cursor ibeam; // = XCreateFontCursor(NULL, XC_xterm);

// extern cursor_type current_cursor;

Cursor::Cursor(fs::path imgPath, float hotSpotX, float hotSpotY)
    : ptr(nullptr) {
    
}

Cursor::~Cursor() {
    if (ptr != nullptr) {
	    x11::Cursor* realPtr = reinterpret_cast<x11::Cursor*>(ptr);
	    x11::XFreeCursor(NULL, *realPtr);
	    delete realPtr;
	}
}

void Cursor::apply() {
	// XDefineCursor(NULL, current_window, *reinterpret_cast<Cursor*>(ptr));
}

void obscureCursor() {
	// Cursor changing is disabled for the modern HUD; leave the system cursor alone.
}

void set_cursor(cursor_type which_c) {
	// Linux backend does not install custom cursors; track the requested type
	// so the standard system pointer remains in use.
	Cursor::current = which_c;
}

void restore_cursor() {
	set_cursor(Cursor::current);
}
