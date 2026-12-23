
#include <ui/Graphics.hpp>
#include "dialogxml/keycodes.hpp"

#ifdef __APPLE__
extern eMenuChoice menuChoice;
extern short menuChoiceId;
#endif
int main(int argc, char* argv[]);
void update_everything();
void redraw_everything();
eKeyMod current_key_mod();
void Mouse_Pressed(const ui::Event&, cFramerateLimiter& fps_limiter);
void close_program();
void change_cursor();
void set_up_apple_events();
void move_sound(ter_num_t ter,short step);
void incidental_noises(bool on_surface);
void pause(short length);
/// Wait `duration` while keeping the client responsive (events are queued for
/// the main loop). Use instead of ui::sleep() for deliberate game pauses.
void wait_frames(ui::Time duration);
bool startup_menu_is_modern();
void draw_modern_startup();
void draw_modern_startup_background();
void end_modern_startup();
void perform_startup_action(eStartButton btn, eKeyMod mods);
void handle_splash_events();
void show_logo(cFramerateLimiter& fps_limiter);
void plop_fancy_startup(cFramerateLimiter& fps_limiter);
void update_terrain_animation();
void update_startup_animation();
void handle_events();
void handle_one_event(const ui::Event&, cFramerateLimiter& fps_limiter);
void queue_fake_event(const ui::Event&);
void handle_one_minimap_event(const ui::Event &);
void handle_quit_event();

