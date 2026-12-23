
#include <cstring>
#include <cstdio>
#include <vector>
#include <iostream>

#include "client/display.hpp"
#include "boe.global.hpp"

#include "universe/universe.hpp"
#include "boe.graphics.hpp"
#include "boe.graphutil.hpp"
#include "boe.monster.hpp"
#include "boe.newgraph.hpp"
#include "hud/mapview.hpp"
#include "light_map.hpp"
#include "hud/hud_manager.hpp"
#include "boe.fileio.hpp"
#include "boe.locutils.hpp"
#include "boe.text.hpp"
#include "boe.consts.hpp"
#include "boe.main.hpp"
#include "boe.ui.hpp"
#include "sounds.hpp"
#include "mathutil.hpp"
#include "gfx/render_image.hpp"
#include "gfx/render_shapes.hpp"
#include "gfx/render_text.hpp"
#include "gfx/tiling.hpp"
#include "utility.hpp"
#include "dialogxml/widgets/scrollbar.hpp"
#include <memory>
#include "location.hpp"
#include "scenario/shop.hpp"
#include "spell.hpp"
#include "dialogxml/widgets/button.hpp"
#include "fileio/resmgr/res_image.hpp"
#include "tools/prefs.hpp"
#include "tools/enum_map.hpp"
#include "replay.hpp"
#include "tools/stringutil.hpp"
#include <fmt/format.h>

short monsters_faces[190] = {
	0,1,2,3,4,5,6,7,8,9,
	10,0,12,11,11,12,13,13,2,11,
	11,14,15,14,59,59,59,14,17,16,
	18,27,20,30,31,32,19,19,25,25,
	45,45,45,45,45, 24,24,53,53,53,
	53,53,53,53,24, 24,24,24,22,22, // 50
	22,22,22,22,22,22,22,22,22,21,
	0,0,0,0,0, 0,0,0,0,0,
	0,0,0,23,0, 0,0,0,0,0,
	47,47,47,47,47, 49,49,49,49,0,
	0,0,0,0,0, 0,0,26,0,0, // 100
	0,0,0,0,0, 0,0,0,46,46,
	0,0,0,0,0, 0,0,0,0,0,
	0,0,0,0,0, 0,0,0,0,0,
	0,0,0,48,48,48,48,48,48,51,
	51,51,52,52,52,54,54,54,54,0, // 150
	0,0,0,0,26,26,0,0,0,50,
	23,0,0,0,0,0,0,0,23,23,
	0,0,0,55,23,36,31,0,0,0};
extern rectangle	windRect;
extern tessel_ref_t bg[];
extern short which_combat_type;
extern eGameMode overall_mode;
extern bool boom_anim_active;
extern rectangle sbar_rect,item_sbar_rect,shop_sbar_rect;
extern std::shared_ptr<cScrollbar> text_sbar,item_sbar,shop_sbar;
extern std::shared_ptr<cButton> done_btn, help_btn;
extern location center;
extern location store_anim_ul;
extern char light_area[MAP_VIEW_MAX][MAP_VIEW_MAX];
extern tessel_ref_t bw_pats[6];
extern short combat_posing_monster , current_working_monster ; // 0-5 PC 100 + x - monster x
extern short store_talk_face_pic;
extern cUniverse univ;
extern cCustomGraphics spec_scen_g;
extern bool fog_lifted;
extern enum_map(eGuiArea, rectangle) win_to_rects;

// Talk vars
extern eGameMode store_pre_talk_mode;
extern short store_personality,store_personality_graphic;
extern bool talk_end_forced;
extern std::string old_str1,old_str2,one_back1,one_back2;
extern rectangle talk_area_rect, word_place_rect;
extern std::string title_string;
extern mon_num_t store_monst_type;

// Shop vars
extern cShop active_shop;
extern eGameMode store_pre_shop_mode;
extern enum_map(eShopArea, rectangle) shopping_rects[8];
extern rectangle bottom_help_rects[4];
extern rectangle shop_name_str;
extern rectangle shop_frame ;
extern rectangle shop_done_rect;
extern char *heal_types[];
extern short heal_costs[8];
extern std::vector<int> shop_array;

// Missile anim vars
struct store_missile_type {
	location dest;
	miss_num_t missile_type; // -1 no miss
	short path_type,x_adj,y_adj;
};
struct store_boom_type {
	location dest;
	short val_to_place,offset;
	short place_type; // 0 - on spot, 1 - random area near spot
	short boom_type;  // -1 no miss
	short x_adj,y_adj;
};
store_missile_type store_missiles[30];
store_boom_type store_booms[30];
bool have_missile,have_boom;
rectangle explode_place_rect[30];

namespace {
struct LightOverlayCache {
	ui::Texture texture;
	std::vector<uint8_t> lit;
	uint8_t lit_alpha = 128;
	int cols = -1;
	int rows = -1;
	int window_w = -1;
	int window_h = -1;
};
LightOverlayCache light_overlay_cache;
}

terrain_screen_rects_t terrain_screen_rects() {
	// The map texture is blitted at exactly 2x, full-bleed, in native view.
	rectangle from = map_view().visible_tex_rect();
	rectangle to = {0, 0, map_view().window_h, map_view().window_w};
	rectangle in_frame = to;
	return {from, to, in_frame};
}

void apply_light_mask(bool onWindow) {
	const map_view_t& mv = map_view();
	if(fog_lifted)
		return;
	if(is_out() || overall_mode == MODE_RESTING)
		return;
	if(univ.town->lighting_type == LIGHT_NORMAL)
		return;
	if(mv.cols <= 0 || mv.rows <= 0)
		return;

	const uint8_t lit_alpha = univ.party.light_level > 0 ? 0 : 128;
	auto& cache = light_overlay_cache;
	if(onWindow) {
		display().begin_frame();
		display().use_native_view();
		if(cache.cols != mv.cols || cache.rows != mv.rows ||
			cache.window_w != mv.window_w || cache.window_h != mv.window_h)
			return;

		const int tile_w = MAP_TILE_PX_W * 2;
		const int tile_h = MAP_TILE_PX_H * 2;
		const int left = mv.window_w / 2 - mv.center_col * tile_w - tile_w / 2;
		const int top = mv.window_h / 2 - mv.center_row * tile_h - tile_h / 2;
		ui::Sprite overlay(cache.texture);
		overlay.setTextureRect({0, 0, mv.cols, mv.rows});
		overlay.setPosition(static_cast<float>(left), static_cast<float>(top));
		overlay.setScale(static_cast<float>(tile_w), static_cast<float>(tile_h));
		mainPtr().draw(overlay, ui::RenderStates(ui::BlendMode::BlendAlpha));
		return;
	}

	const std::size_t cell_count = static_cast<std::size_t>(mv.cols) * static_cast<std::size_t>(mv.rows);
	bool grid_changed = cache.cols != mv.cols || cache.rows != mv.rows || cache.lit.size() != cell_count;
	if(!grid_changed) {
		for(int row = 0; row < mv.rows && !grid_changed; ++row)
			for(int col = 0; col < mv.cols; ++col) {
				const uint8_t is_lit = light_area[col][row] != 0;
				const std::size_t index = static_cast<std::size_t>(row) * mv.cols + col;
				if(cache.lit[index] != is_lit) {
					grid_changed = true;
					break;
				}
			}
	}
	const bool view_changed = cache.window_w != mv.window_w || cache.window_h != mv.window_h;
	const bool alpha_changed = cache.lit_alpha != lit_alpha;
	if(!grid_changed && !view_changed && !alpha_changed)
		return;

	std::vector<uint8_t> lit(cell_count);
	for(int row = 0; row < mv.rows; ++row)
		for(int col = 0; col < mv.cols; ++col) {
			const std::size_t index = static_cast<std::size_t>(row) * mv.cols + col;
			lit[index] = light_area[col][row] != 0;
		}
	const auto rgba = make_light_map_rgba(lit, mv.cols, mv.rows, lit_alpha, 255);
	const auto texture_size = cache.texture.getSize();
	if(texture_size.x != static_cast<unsigned>(mv.cols) || texture_size.y != static_cast<unsigned>(mv.rows)) {
		if(!cache.texture.create(mv.cols, mv.rows))
			return;
	}
	cache.texture.setSmooth(true);
	if(!cache.texture.update(rgba.data(), mv.cols, mv.rows, 0, 0))
		return;

	cache.lit.swap(lit);
	cache.lit_alpha = lit_alpha;
	cache.cols = mv.cols;
	cache.rows = mv.rows;
	cache.window_w = mv.window_w;
	cache.window_h = mv.window_h;
}

void start_missile_anim() {
	if(boom_anim_active)
		return;
	boom_anim_active = true;
	for(short i = 0; i < 30; i++) {
		store_missiles[i].missile_type = -1;
		store_booms[i].boom_type = -1;
	}
	for(auto& pc : univ.party)
		pc.marked_damage = 0;
	for(short i = 0; i < univ.town.monst.size(); i++)
		univ.town.monst[i].marked_damage = 0;
	have_missile = false;
	have_boom = false;
}

void end_missile_anim() {
	boom_anim_active = false;
}

void add_missile(location dest,miss_num_t missile_type,short path_type,short x_adj,short y_adj) {
	if(!boom_anim_active)
		return;
	// lose redundant missiles
	for(short i = 0; i < 30; i++)
		if((store_missiles[i].missile_type >= 0) && (dest == store_missiles[i].dest))
			return;
	for(short i = 0; i < 30; i++)
		if(store_missiles[i].missile_type < 0) {
			have_missile = true;
			store_missiles[i].dest = dest;
			store_missiles[i].missile_type =missile_type;
			store_missiles[i].path_type =path_type;
			store_missiles[i].x_adj =x_adj;
			store_missiles[i].y_adj =y_adj;
			return;
		}
}

void run_a_missile(location from,location fire_to,miss_num_t miss_type,short path,short sound_num,short x_adj,short y_adj,short len) {
	// `len` is the animation's step count, not a distance: every caller that
	// uses this helper passes a flat 100 (or 80), so a shot across two tiles
	// used to take exactly as long as one across the whole view - about 0.85s,
	// which reads as the projectile crawling. Scale the step count to the
	// distance travelled so the projectile moves at a steady speed, never more
	// steps than the caller asked for. Projectiles animated through
	// do_missile_anim() directly keep their authored step counts.
	constexpr short steps_per_tile = 8;
	short distance = std::max<short>(std::abs(fire_to.x - from.x), std::abs(fire_to.y - from.y));
	short steps = std::min<short>(len, std::max<short>(16, distance * steps_per_tile));
	start_missile_anim();
	add_missile(fire_to,miss_type,path, x_adj, y_adj);
	do_missile_anim(steps,from, sound_num);
	end_missile_anim();
}

void run_a_boom(location boom_where,short type,short x_adj,short y_adj,short snd) {
	start_missile_anim();
	add_explosion(boom_where,-1,0,type, x_adj, y_adj);
	do_explosion_anim(5,0,snd);
	end_missile_anim();
}

void mondo_boom(location l,short type,short snd) {
	start_missile_anim();
	for(short i = 0; i < 12; i++)
		add_explosion(l,-1,1,type,0,0);
	do_explosion_anim(5,0,snd);
	
	end_missile_anim();
}

void add_explosion(location dest,short val_to_place,short place_type,short boom_type,short x_adj,short y_adj, bool use_unique_ran) {
	if(!get_bool_pref("DrawTerrainFrills", true))
		return;
	if(!boom_anim_active)
		return;
	// lose redundant explosions
	for(short i = 0; i < 30; i++)
		if((store_booms[i].boom_type >= 0) && (dest == store_booms[i].dest)
			&& (place_type == 0)) {
			if(val_to_place > 0)
				store_booms[i].val_to_place = val_to_place;
			return;
		}
	for(short i = 0; i < 30; i++)
		if(store_booms[i].boom_type < 0) {
			have_boom = true;
			store_booms[i].offset = (i == 0) ? 0 : -1 * get_ran(1,0,2,use_unique_ran);
			store_booms[i].dest = dest;
			store_booms[i].val_to_place = val_to_place;
			store_booms[i].place_type = place_type;
			store_booms[i].boom_type =  boom_type;
			store_booms[i].x_adj =x_adj;
			store_booms[i].y_adj =y_adj;
			return;
		}
}

void do_missile_anim(short num_steps,location missile_origin,short sound_num) {
	// TODO: Get rid of temp_rect, at least
	rectangle temp_rect, missile_origin_base = {1,1,17,17},to_rect,from_rect;
	short store_missile_dir;
	location start_point,finish_point[30];
	location screen_ul;
	
	short x1[30],x2[30],y1[30],y2[30]; // for path paramaterization
	rectangle missile_place_rect[30],missile_origin_rect[30];
	
	if(!have_missile || !boom_anim_active) {
		boom_anim_active = false;
		return;
	}
	
	bool can_see_origin = party_can_see(missile_origin) < univ.party.size();
	bool missile_flying = false;
	for(short i = 0; i < 30; i++) {
		if((store_missiles[i].missile_type >= 0)){
			// Eliminate missiles traveling 0 distance
			if(missile_origin == store_missiles[i].dest){
				store_missiles[i].missile_type = -1;
			}
			// Eliminate missiles whose whole arc is out of view
			if(!can_see_origin && party_can_see(store_missiles[i].dest) == univ.party.size()){
				store_missiles[i].missile_type = -1;
				missile_flying = true;
			}
		}
	}

	std::vector<location> missile_targets;
	std::vector<int> missile_indices;
	int tracking_missile = -1;
	location camera_dest;
	for(short i = 0; i < 30; i++)
		if(store_missiles[i].missile_type >= 0){
			missile_indices.push_back(i);
			missile_targets.push_back(store_missiles[i].dest);
		}

	if(missile_targets.empty()){
		if(missile_flying)
			play_sound(-1 * sound_num);
		return;
	}

	if(missile_targets.size() == 1){
		tracking_missile = missile_indices[0];
		camera_dest = between_anchor_points(missile_targets[0], missile_origin);
	}else{
		std::vector<location> dest_candidates = points_containing_most(missile_targets);
		camera_dest = closest_point(dest_candidates, missile_origin);
		tracking_missile = missile_indices[closest_point_idx(missile_targets, camera_dest)];
	}

	if(can_see_origin){
		// Start the camera as close as possible to containing the origin and the camera destination
		// on the same screen
		center = between_anchor_points(missile_origin, camera_dest);
	}else{
		// Can't see the origin, so showing the whole flight path when we don't have to is kind of a spoiler.
		center = camera_dest;
	}

	// make terrain_template contain current terrain all nicely
	draw_terrain(1);
	display().use_native_view();
	auto ter_rects = terrain_screen_rects();
	rect_draw_some_item(terrain_screen_gworld().getTexture(),ter_rects.from,mainPtr(),ter_rects.to);
	
	display().begin_frame();
	
	// init missile paths (texture px; transformed to window px below)
	screen_ul.x = center.x - map_view().center_col; screen_ul.y = center.y - map_view().center_row;
	start_point.x = 13 + 14 + 28 * (short) (missile_origin.x - screen_ul.x);
	start_point.y = 13 + 18 + 36 * (short) (missile_origin.y - screen_ul.y);
	for(short i = 0; i < 30; i++)
		if(store_missiles[i].missile_type >= 0) {
			finish_point[i].x = 1 + 13 + 14 + store_missiles[i].x_adj + 28 * (short) (store_missiles[i].dest.x - screen_ul.x);
			finish_point[i].y = 1 + 13 + 18 + store_missiles[i].y_adj + 36 * (short) (store_missiles[i].dest.y - screen_ul.y);
			// note ... +1 at beginning is put in to prevent infinite slope
			
			if(store_missiles[i].missile_type < 7) {
				store_missile_dir = get_missile_direction(start_point,finish_point[i]);
				missile_origin_rect[i] = missile_origin_base;
				missile_origin_rect[i].offset(18 * store_missile_dir,18 * store_missiles[i].missile_type);
			}
			else {
				missile_origin_rect[i] = missile_origin_base;
				missile_origin_rect[i].offset(0,18 * store_missiles[i].missile_type);
			}
			
			// x1 slope x2 start pt
			x1[i] = finish_point[i].x - start_point.x;
			x2[i] = start_point.x;
			y1[i] = finish_point[i].y - start_point.y;
			y2[i] = start_point.y;
		}
		else missile_place_rect[i] = rectangle();
	
	play_sound(-1 * sound_num);
	
	ui::Texture& missiles_gworld = *ResMgr::graphics.get("missiles");
	bool recentered = false;
	int offset_x = 0;
	int offset_y = 0;
	// Now, at last, launch missile
	for(short t = 0; t < num_steps; t++) {
		// The map is full-bleed in native view now
		display().use_native_view();
		put_background();
		draw_terrain();
		for(short i = 0; i < 30; i++)
			if(store_missiles[i].missile_type >= 0) {
				// Where place? (texture px, transformed to window px)
				temp_rect = missile_origin_base;
				temp_rect.offset(-8 + x2[i] + (x1[i] * t) / num_steps,
								 -8 + y2[i] + (y1[i] * t) / num_steps);
				temp_rect = map_view().tex_to_screen(temp_rect);
				temp_rect.offset(offset_x, offset_y);
				
				// now adjust for different paths
				if(store_missiles[i].path_type == 1)
					temp_rect.offset(0, -2 * (t * (num_steps - t)) / 100);
				
				missile_place_rect[i] = temp_rect;
				
				// Halfway through the missile's arc, or when the missile we're tracking leaves the
				// action area (the old 9x9 view - camera behaviour is unchanged), re-position the camera
				if(((t == num_steps / 2) || (tracking_missile == i && (missile_place_rect[i] & map_view().action_screen_rect()) != missile_place_rect[i])) && !recentered){
					location old_center = center;

					center = camera_dest;

					// Offset the missile trajectory for the new camera position
					int dx = center.x - old_center.x;
					int dy = center.y - old_center.y;
					offset_x = -dx * 56;
					offset_y = -dy * 72;
					draw_terrain();

					recentered = true;

					// Redo this frame
					i--;
					continue;
				}

				// Now put in missile
				if(store_missiles[i].missile_type < 1000) {
					from_rect = missile_origin_rect[i];
					if(store_missiles[i].missile_type >= 7)
						from_rect.offset(18 * (t % 8),0);
					rect_draw_some_item(missiles_gworld,from_rect, mainPtr(),temp_rect,ter_rects.in_frame,ui::BlendAlpha);
				} else {
					// Custom missile graphics
					// TODO: Test this!
					int step = missile_origin_rect[i].left / 18;
					miss_num_t base = store_missiles[i].missile_type;
					bool isParty = false;
					if(base >= 10000) {
						isParty = true;
						base -= 10000;
					} else base -= 1000;
					base += step % 4;
					std::shared_ptr<const ui::Texture> from_gw = nullptr;
					graf_pos_ref(from_gw, from_rect) = spec_scen_g.find_graphic(base, isParty);
					if(from_gw == nullptr) continue;
					from_rect.width() = 18;
					from_rect.height() = 18;
					if(step >= 4)
						from_rect.offset(0,18);
					rect_draw_some_item(*from_gw,from_rect, mainPtr(),temp_rect,ter_rects.in_frame,ui::BlendAlpha);
				}
			}
		hud().set_game_mode(overall_mode);
	hud().draw(mainPtr());
		display().present();
		wait_frames(ui::milliseconds(2 + 5 * get_int_pref("GameSpeed")));
	}

	// Exit gracefully, and clean up screen
	for(short i = 0; i < 30; i++)
		store_missiles[i].missile_type = -1;
	
	rect_draw_some_item(terrain_screen_gworld().getTexture(),ter_rects.from,mainPtr(),ter_rects.to);
}

short get_missile_direction(location origin_point,location the_point) {
	location store_dir;
	short dir = 0;
	// To reuse legacy code, will renormalize the_point, which is missile destination,
	// so that origin_point is moved to (149,185) and the_point is moved in proportion
	the_point.x +=  149 - origin_point.x;
	the_point.y +=  185 - origin_point.y;
	
	if((the_point.x < 135) & (the_point.y >= ((the_point.x * 34) / 10) - 293)
		& (the_point.y <= (-1 * ((the_point.x * 34) / 10) + 663)))
		store_dir.x--;
	if((the_point.x > 163) & (the_point.y <= ((the_point.x * 34) / 10) - 350)
		& (the_point.y >= (-1 * ((the_point.x * 34) / 10) + 721)))
		store_dir.x++;
	
	if((the_point.y < 167) & (the_point.y <= (the_point.x / 2) + 102)
		& (the_point.y <= (-1 * (the_point.x / 2) + 249)))
		store_dir.y--;
	if((the_point.y > 203) & (the_point.y >= (the_point.x / 2) + 123)
		& (the_point.y >= (-1 * (the_point.x / 2) + 268)))
		store_dir.y++;
	
	switch(store_dir.y) {
		case 0:
			dir = 4 - 2 * (store_dir.x); break;
		case -1:
			dir = (store_dir.x == -1) ? 7 : store_dir.x; break;
		case 1:
			dir = 4 - store_dir.x; break;
	}
	return dir;
}

// sound_num currently ignored
// special_draw - 0 normal 1 - first half 2 - second half
void do_explosion_anim(short /*sound_num*/,short special_draw, short snd) {
	rectangle active_area_rect,to_rect,from_rect;
	rectangle base_rect = {0,0,36,28},text_rect;
	short temp_val,temp_val2;
	location screen_ul;
	
	short cur_boom_type = 0;
	short boom_type_sound[6] = {5,10,53,53,53,75};
	
	if(!have_boom || !boom_anim_active) {
		boom_anim_active = false;
		return;
	}
	
	if(std::all_of(store_booms, store_booms + 30, [](const store_boom_type& b) {
		return b.boom_type == 0;
	})){
		return;
	}
	
	// make terrain_template contain current terrain all nicely
	draw_terrain(1);
	display().use_native_view();
	if(special_draw != 2) {
		auto ter_rects = terrain_screen_rects();
		rect_draw_some_item(terrain_screen_gworld().getTexture(),ter_rects.from,mainPtr(),ter_rects.to, ter_rects.in_frame);
	}
	
	TextStyle style;
	style.font = FONT_BOLD;
	style.pointSize = 20;
	style.lineHeight = 20;
	display().begin_frame();
	
	// init missile paths (texture px; transformed to window px below)
	screen_ul.x = center.x - map_view().center_col; screen_ul.y = center.y - map_view().center_row;
	for(short i = 0; i < 30; i++)
		if((store_booms[i].boom_type >= 0)  && (special_draw < 2)) {
			cur_boom_type = store_booms[i].boom_type;
			explode_place_rect[i] = base_rect;
			explode_place_rect[i].offset(13 + 28 * (store_booms[i].dest.x - screen_ul.x) + store_booms[i].x_adj,
										 13 + 36 * (store_booms[i].dest.y - screen_ul.y) + store_booms[i].y_adj);
			
			if((store_booms[i].place_type == 1) && (special_draw < 2)) {
				temp_val = get_ran(1,0,50) - 25;
				temp_val2 = get_ran(1,0,50) - 25;
				explode_place_rect[i].offset(temp_val,temp_val2);
			}
			explode_place_rect[i] = map_view().tex_to_screen(explode_place_rect[i]);
		}
		else if(special_draw < 2)
			explode_place_rect[i] = rectangle();
	
	if(special_draw < 2) {
		snd_num_t snd_num = snd;
		if(snd == -1 && cur_boom_type < 6)
			snd_num = boom_type_sound[cur_boom_type];
		play_sound(-1 * snd_num);
	}
	
	ui::Texture& boom_gworld = *ResMgr::graphics.get("booms");
	auto ter_rects = terrain_screen_rects();
	// Now, at last, do explosion
	for(short t = (special_draw == 2) ? 6 : 0; t < ((special_draw == 1) ? 6 : 11); t++) { // t goes up to 10 to make sure screen gets cleaned up
		// The map is full-bleed in native view now
		display().use_native_view();
		put_background();
		draw_terrain();
		
		// Now put in explosions
		for(short i = 0; i < 30; i++){
			if(store_booms[i].boom_type >= 0) {
				if((t + store_booms[i].offset >= 0) && (t + store_booms[i].offset <= 7)) {
					if(cur_boom_type >= 1000) {
						std::shared_ptr<const ui::Texture> src_gworld;
						graf_pos_ref(src_gworld, from_rect) = spec_scen_g.find_graphic(cur_boom_type - 1000 + t);
						rect_draw_some_item(*src_gworld, from_rect, mainPtr(), explode_place_rect[i], ter_rects.in_frame, ui::BlendAlpha);
					} else {
						from_rect = base_rect;
						from_rect.offset(28 * (t + store_booms[i].offset),36 * (1 + store_booms[i].boom_type));
						rect_draw_some_item(boom_gworld,from_rect,mainPtr(),explode_place_rect[i], ter_rects.in_frame, ui::BlendAlpha);
					}
					
					if(store_booms[i].val_to_place > 0 && (explode_place_rect[i] & map_view().action_screen_rect()) == explode_place_rect[i]) {
						text_rect = explode_place_rect[i];
						text_rect.top += 26;
						text_rect.height() = 20;
						std::string dam_str = std::to_string(store_booms[i].val_to_place);
						style.colour = Colours::WHITE; 
						text_rect.offset(-1,-1);
						win_draw_string(mainPtr(),text_rect,dam_str,eTextMode::CENTRE,style);
						text_rect.offset(2,2);
						win_draw_string(mainPtr(),text_rect,dam_str,eTextMode::CENTRE,style);
						style.colour = Colours::BLACK; 
						text_rect.offset(-1,-1);
						win_draw_string(mainPtr(),text_rect,dam_str,eTextMode::CENTRE,style);
					}
				}
			}
		}
		//if(((PSD[SDF_GAME_SPEED] == 1) && (t % 3 == 0)) || ((PSD[SDF_GAME_SPEED] == 2) && (t % 2 == 0)))
		hud().set_game_mode(overall_mode);
	hud().draw(mainPtr());
		display().present();
		wait_frames(time_in_ticks(2 * (1 + get_int_pref("GameSpeed"))));
	}
	
	// Exit gracefully, and clean up screen
	for(short i = 0; i < 30; i++)
		if(special_draw != 1)
			store_booms[i].boom_type = -1;
}

graf_pos calc_item_rect(int num,rectangle& to_rect) {
	if(num >= 1000) return spec_scen_g.find_graphic(num - 1000);
	rectangle from_rect = {0,0,18,18};
	std::shared_ptr<const ui::Texture> from_gw;
	if(num < 55) {
		from_gw = &ResMgr::graphics.get("objects");
		from_rect = calc_rect(num % 5, num / 5);
	}else{
		from_gw = &ResMgr::graphics.get("tinyobj");
		to_rect.inset(5,9);
		from_rect.offset(18 * (num % 10), 18 * (num / 10));
	}
	return std::make_pair(from_gw, from_rect);
}


short scan_for_response(const char *str) {
	if(strnicmp(str, "    ", 4) == 0) return -1;
	cSpeech talk = univ.town.cur_talk();
	for(short i = 0; i < talk.talk_nodes.size(); i++) {
		cSpeech::cNode node = talk.talk_nodes[i];
		short personality = node.personality;
		if(personality == -1) continue;
		if(personality != store_personality && personality != -2)
			continue;
		if(strnicmp(str, node.link1, 4) == 0) return i;
		if(strnicmp(str, node.link2, 4) == 0) return i;
	}
	return -1;
}

bool targeting_line_visible = false;

void handle_target_mode(eGameMode target_mode, int range, eSpell spell) {
	overall_mode = target_mode;
	targeting_line_visible = true;
	// Lock on to enemies in range: 
	if(has_feature_flag("target-lock", "V1") && get_bool_pref("TargetLock", true)){
		// Skip this for spells that don't target enemies
		if(spell != eSpell::NONE){
			cSpell spell_info = *spell;
			if(!spell_info.target_lock) return;
		}

		location loc = univ.current_pc().combat_pos;

		std::vector<location> enemy_locs_in_range;
		std::vector<location> enemy_locs_already_seen;
		for(short i = 0; i < univ.town.monst.size(); i++){
			auto& monst = univ.town.monst[i];
			if(monst.is_alive() && party_can_see_monst(i) && !monst.invisible) {
				eAttitude att = monst.attitude;
				if((att == eAttitude::HOSTILE_A || att == eAttitude::HOSTILE_B)
					&& dist(loc, monst.cur_loc) <= range){
					// Target lock V2: Don't move the screen if it hides an enemy the player can already see
					if(has_feature_flag("target-lock", "V2") && is_on_screen(monst.cur_loc))
						enemy_locs_already_seen.push_back(monst.cur_loc);

					enemy_locs_in_range.push_back(monst.cur_loc);
				}
			}
		}
		if(!enemy_locs_in_range.empty()){
			std::vector<location> dest_candidates = points_containing_most(enemy_locs_in_range, enemy_locs_already_seen);
			// Center can stay the same if all points with the most monsters exclude any required (already seen) monsters
			if(!dest_candidates.empty()){
				center = closest_point(dest_candidates, loc);
			}
			draw_terrain();
		}
	}
}
