//
//  dialog_host.hpp
//  BoE
//
//  The display side of a dialog: everything cDialog needs from "somewhere to
//  put a dialog and get input from".
//
//  Today every dialog gets its own OS window (cWindowDialogHost). Nothing in
//  cDialog or in the widget code assumes that: a dialog draws through
//  ui::RenderTarget and talks to input through this interface. A host that
//  composites dialogs as layers inside the main window can therefore be added
//  without touching dialog, widget or game code.
//

#ifndef BOE_DIALOG_HOST_HPP
#define BOE_DIALOG_HOST_HPP

#include <functional>
#include <memory>
#include <string>

#include <ui/Graphics/RenderTarget.hpp>
#include <ui/Window/Event.hpp>

class cDialogHost;

/// Creates the host used for new dialogs. One place to switch the whole
/// application over to a different display model.
std::unique_ptr<cDialogHost> make_dialog_host();

/// Select the composited host (dialogs are layers in the main window) instead
/// of the legacy per-dialog OS window host. The game enables this; the editors
/// keep the per-window host until they provide a redraw callback.
void set_composited_dialogs(bool enabled);
bool composited_dialogs();

/// A place to show a dialog and a source of its input.
///
/// Coordinates: sizes and positions are host units (the same units the window
/// would report). Drawing is in design units — cDialog passes the UI scale to
/// beginFrame() and the host decides how to turn that into its own transform.
class cDialogHost {
public:
	virtual ~cDialogHost() = default;

	/// The surface the dialog's controls draw into.
	virtual ui::RenderTarget& target() = 0;

	/// Create the display for a dialog `size` units large at `position`.
	virtual void open(ui::Vector2u size, ui::Vector2i position) = 0;
	/// Tear the display down.
	virtual void close() = 0;
	virtual void setVisible(bool visible) = 0;

	virtual ui::Vector2u getSize() const = 0;
	virtual ui::Vector2i getPosition() const = 0;

	/// Begin drawing a frame: everything drawn until endFrame() goes to this
	/// dialog. The design-unit scale is applied separately by setDrawScale(),
	/// because the background is tiled in window units before scaling.
	virtual void beginFrame() = 0;
	/// Apply `ui_scale` as the design-unit scale for the rest of the frame.
	virtual void setDrawScale(float ui_scale) = 0;
	/// Finish the frame and put it on screen.
	virtual void endFrame() = 0;

	/// Next event addressed to this dialog. False when none is pending.
	virtual bool pollEvent(ui::Event& event) = 0;
	/// Pointer position in host units.
	virtual ui::Vector2i getMousePosition() const = 0;
	/// True if the dialog moved since `last_x`/`last_y` were set; updates them.
	virtual bool checkMoved(int& last_x, int& last_y) = 0;

	virtual void beginTextInput() = 0;
	virtual void endTextInput() = 0;

	/// The dialog is now modal: create the loose modal session, which keeps it
	/// above its parent without making the rest of the app unclickable.
	virtual void enterModal(const cDialogHost* parent) = 0;
	/// The dialog is closing: end the modal session and release modality.
	virtual void leaveModal() = 0;
	/// Drop input queued for other windows; it is stale while a dialog is modal.
	virtual void discardForeignInput() = 0;

	/// Bring this dialog to the front, keeping keyboard focus on it.
	virtual void raise() = 0;

	/// The OS window backing this dialog, if it has one. Null for a host that
	/// composites dialogs into a shared window; callers must handle null. This
	/// exists for OS-level concerns (window focus, stacking), not for drawing.
	virtual ui::RenderWindow* nativeWindow() const = 0;

	/// Ask the host to redraw its dialog (used when a composited dialog above
	/// this one closes). Default implementation does nothing.
	virtual void setRedraw(std::function<void()> fn) {}
	virtual void redraw() {}

	/// True if the host wants the dialog to close (for example, the main window
	/// was closed while this dialog was composited inside it).
	virtual bool shouldClose() const { return false; }

	/// Diagnostic aid for BOE_DEBUG_BLACK: report what this dialog rendered.
	/// Default implementation does nothing.
	virtual void debugDumpFrame(const std::string& tag) {}
};

#endif
