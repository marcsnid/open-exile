//
//  modern.cpp
//  BoE
//
//  The modern dialog engine, rendered with Dear ImGui.
//
//  The data model (cSpec), the replay bridge and the placement rules are the
//  same as the earlier hand-drawn engine. What changed is the presentation:
//  every widget is a real ImGui widget (windows, buttons, selectables, image
//  buttons, scrolling children) so frames are straight, text is crisp and
//  keyboard navigation/focus comes for free.
//
//  Dialog layout rules:
//   - green confirm bottom-right, red cancel bottom-left, neutral beside cancel
//   - vertical scrolling only; the favourites strip is pinned at the top
//   - target/caster selection uses character portrait tiles
//   - every window is closable (title-bar X and Escape)
//   - the dialog centres in the largest rectangle the HUD leaves free and
//     always draws above the HUD (ImGui is the final overlay)
//
//  Replay compatibility: clicks are recorded/replayed as click_control keyed
//  by control id, exactly like the legacy framework. List rows can translate
//  legacy ids through on_alias.
//

#include "dialogxml/modern/modern.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>

#include "client/display.hpp"
#include "dialogxml/dialogs/dialog.hpp"
#include "dialogxml/widgets/button.hpp"
#include "dialogxml/widgets/line.hpp"
#include "dialogxml/widgets/message.hpp"
#include "dialogxml/widgets/pict.hpp"
#include "fileio/resmgr/res_image.hpp"
#include "gamedef/ruleset.hpp"
#include "gfx/gfxsheets.hpp"
#include "gfx/imgui_layer.hpp"
#include "gfx/render_image.hpp"
#include "gfx/render_shapes.hpp"
#include "gfx/render_text.hpp"
#include "mathutil.hpp"
#include "tools/cursors.hpp"
#include "tools/framerate_limiter.hpp"
#include "tools/replay.hpp"
#include "tools/stringutil.hpp"
#include "tools/winutil.hpp"
#include "tools/xml.hpp"

#include "imgui.h"
#include "imgui_internal.h"

extern cCustomGraphics spec_scen_g;
extern bool check_for_interrupt(std::string);

namespace {

// ------------------------------------------------------------------ palette
// One dark slate palette shared with the HUD, with warm amber accents and
// role-coloured action buttons. Contrast ratios are kept above WCAG AA for
// body text on the content background.

constexpr ImU32 TEXT_MAIN   = IM_COL32(226, 229, 237, 255);
constexpr ImU32 TEXT_DIM    = IM_COL32(152, 159, 176, 255);
constexpr ImU32 TEXT_OFF    = IM_COL32(104, 110, 125, 255);
constexpr ImU32 ACCENT      = IM_COL32(228, 182, 92, 255);
constexpr ImU32 DANGER      = IM_COL32(240, 126, 126, 255);
constexpr ImU32 GOOD        = IM_COL32(104, 210, 128, 255);
constexpr ImU32 DIVIDER     = IM_COL32(52, 57, 70, 255);

const ImVec4 CONTENT_BG   = ImVec4(15 / 255.0f, 17 / 255.0f, 23 / 255.0f, 1.0f);
const ImVec4 CHIP_BG      = ImVec4(43 / 255.0f, 48 / 255.0f, 60 / 255.0f, 1.0f);
const ImVec4 CHIP_HOVER   = ImVec4(58 / 255.0f, 65 / 255.0f, 82 / 255.0f, 1.0f);
const ImVec4 CHIP_ACTIVE  = ImVec4(52 / 255.0f, 59 / 255.0f, 76 / 255.0f, 1.0f);
const ImVec4 CHIP_OFF     = ImVec4(24 / 255.0f, 26 / 255.0f, 33 / 255.0f, 1.0f);

// Metrics in logical units. The ImGui style already scales padding/spacing
// from the accessibility font-scale pref, so these are only content sizes.
constexpr int MIN_W = 420;
constexpr int MIN_H = 160;
constexpr int ROW_H = 34;
constexpr int ROW_DETAIL_H = 50;
constexpr int CHIP_H = 32;
constexpr int CHIP_GAP_X = 8;
constexpr int CHIP_GAP_Y = 8;
constexpr int FAV_H = 44;
constexpr int SHADOW_MARGIN = 0;

// --------------------------------------------------------------- utilities

ImTextureID tex_id(const ui::Texture* texture) {
	if(!texture) return 0;
	SDL_Texture* sdl = texture->getNativeTexture(boe::gfx::imgui_layer::renderer());
	return static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(sdl));
}

std::shared_ptr<const ui::Texture> sheet_named(const std::string& name) {
	try {
		return &ResMgr::graphics.get(name);
	} catch(ResMgr::xError& e) {
		std::cerr << "Modern dialog: missing graphics resource " << name << ": " << e.what() << std::endl;
		return nullptr;
	}
}

ImTextureID star_texture(bool filled) {
	auto tex = sheet_named(filled ? "action/star-filled" : "action/star-empty");
	return tex_id(tex.get());
}

std::string lower_copy(std::string s) {
	for(char& c : s) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
	return s;
}

/// Dialog text uses '|' as a line break (the old renderer did the same).
std::string normalize_text(std::string s) {
	for(char& c : s) {
		if(c == '|') c = '\n';
	}
	return s;
}

float text_width(const std::string& text, bool large = false) {
	float w = boe::gfx::imgui_layer::measure_text(text, large);
	if(w <= 0.0f)
		w = static_cast<float>(text.size()) * (large ? 12.0f : 9.0f);
	return w;
}

std::string ellipsize(ImFont* font, float size, const std::string& text, float max_w) {
	if(!font || max_w <= 0.0f) return {};
	if(font->CalcTextSizeA(size, FLT_MAX, 0.0f, text.c_str()).x <= max_w)
		return text;
	static const std::string dots = "...";
	std::string out = text;
	while(!out.empty() && font->CalcTextSizeA(size, FLT_MAX, 0.0f, (out + dots).c_str()).x > max_w)
		out.pop_back();
	return out + dots;
}

float button_height() {
	return std::round(boe::gfx::imgui_layer::font_size() + 20.0f);
}

float scale_factor() {
	return boe::gfx::imgui_layer::font_size() / 16.0f;
}

// ------------------------------------------------------------------ picts

int pict_size(short type) {
	switch(static_cast<ePicType>(type)) {
		case PIC_DLOG_LG: return 72;
		case PIC_SCEN_LG: return 64;
		case PIC_DLOG: case PIC_MONST: case PIC_ITEM: case PIC_TER:
		case PIC_TER_ANIM: case PIC_FIELD: case PIC_BOOM:
		case PIC_CUSTOM_DLOG: case PIC_CUSTOM_DLOG_LG:
			return 36;
		case PIC_PC: return 28;
		case PIC_CUSTOM_ITEM: return 36;
		case PIC_TALK: case PIC_SCEN: case PIC_CUSTOM_TALK: case PIC_CUSTOM_SCEN:
			return 32;
		case PIC_TINY_ITEM: return 18;
		default: return 36;
	}
}

struct PictPiece {
	const ui::Texture* tex = nullptr;
	rectangle src;
	rectangle dst;
};

std::vector<PictPiece> pict_pieces(short num, short type, int box_w, int box_h) {
	std::vector<PictPiece> out;
	if(box_w <= 0 || box_h <= 0) return out;

	auto add = [&](const std::shared_ptr<const ui::Texture>& sheet, rectangle src,
		float x, float y, float w, float h) {
		if(!sheet || w <= 0 || h <= 0) return;
		out.push_back({sheet.get(), src,
			rectangle(static_cast<int>(y), static_cast<int>(x),
				static_cast<int>(y + h), static_cast<int>(x + w))});
	};
	auto fit = [&](float native_w, float native_h, float& dw, float& dh, float& ox, float& oy) {
		float sc = std::min(box_w / native_w, box_h / native_h);
		dw = native_w * sc;
		dh = native_h * sc;
		ox = (box_w - dw) * 0.5f;
		oy = (box_h - dh) * 0.5f;
	};

	ePicType pic_type = static_cast<ePicType>(type);
	switch(pic_type) {
		case PIC_DLOG: {
			float dw, dh, ox, oy;
			fit(36, 36, dw, dh, ox, oy);
			rectangle src(0, 0, 36, 36);
			src.offset(36 * (num % 4), 36 * (num / 4));
			add(sheet_named("dlogpics"), src, ox, oy, dw, dh);
			break;
		}
		case PIC_DLOG_LG: {
			float dw, dh, ox, oy;
			fit(72, 72, dw, dh, ox, oy);
			rectangle src(0, 0, 72, 72);
			src.offset(36 * (num % 4), 36 * (num / 4));
			add(sheet_named("dlogpics"), src, ox, oy, dw, dh);
			break;
		}
		case PIC_TALK: {
			float dw, dh, ox, oy;
			fit(32, 32, dw, dh, ox, oy);
			rectangle src(0, 0, 32, 32);
			src.offset(32 * (num % 10), 32 * (num / 10));
			add(sheet_named("talkportraits"), src, ox, oy, dw, dh);
			break;
		}
		case PIC_SCEN: {
			float dw, dh, ox, oy;
			fit(32, 32, dw, dh, ox, oy);
			rectangle src(0, 0, 32, 32);
			src.offset(32 * (num % 5), 32 * (num / 5));
			add(sheet_named("scenpics"), src, ox, oy, dw, dh);
			break;
		}
		case PIC_SCEN_LG: {
			float dw, dh, ox, oy;
			fit(64, 64, dw, dh, ox, oy);
			rectangle src(0, 0, 64, 64);
			src.offset(num * 64, 0);
			add(sheet_named("bigscenpics"), src, ox, oy, dw, dh);
			break;
		}
		case PIC_ITEM: {
			if(num < 55) {
				float dw, dh, ox, oy;
				fit(28, 36, dw, dh, ox, oy);
				add(sheet_named("objects"), calc_rect(num % 5, num / 5), ox, oy, dw, dh);
			} else {
				float dw, dh, ox, oy;
				fit(18, 18, dw, dh, ox, oy);
				rectangle src(0, 0, 18, 18);
				src.offset(18 * (num % 10), 18 * (num / 10));
				add(sheet_named("tinyobj"), src, ox, oy, dw, dh);
			}
			break;
		}
		case PIC_TINY_ITEM: {
			float dw, dh, ox, oy;
			fit(18, 18, dw, dh, ox, oy);
			rectangle src(0, 0, 18, 18);
			src.offset(18 * (num % 10), 18 * (num / 10));
			add(sheet_named("tinyobj"), src, ox, oy, dw, dh);
			break;
		}
		case PIC_TER: {
			float dw, dh, ox, oy;
			fit(28, 36, dw, dh, ox, oy);
			add(sheet_named("ter" + std::to_string(num / 50 + 1)),
				calc_rect(num % 10, (num / 10) % 5), ox, oy, dw, dh);
			break;
		}
		case PIC_TER_ANIM: {
			float dw, dh, ox, oy;
			fit(28, 36, dw, dh, ox, oy);
			add(sheet_named("teranim"), calc_rect(4 * (num / 5), num % 5), ox, oy, dw, dh);
			break;
		}
		case PIC_MONST: {
			if(num >= static_cast<short>(m_pic_index.size())) break;
			short m_start_pic = m_pic_index[num].i;
			float dw, dh, ox, oy;
			fit(28, 36, dw, dh, ox, oy);
			add(sheet_named("monst" + std::to_string(m_start_pic / 20 + 1)),
				calc_rect(2 * ((m_start_pic % 20) / 10), (m_start_pic % 20) % 10),
				ox, oy, dw, dh);
			break;
		}
		case PIC_PC: {
			if(num >= 1000) {
				auto g = spec_scen_g.find_graphic(num % 1000, num >= 10000);
				if(!g.first) break;
				int nw = static_cast<int>(g.second.width());
				int nh = static_cast<int>(g.second.height());
				float dw, dh, ox, oy;
				fit(nw, nh, dw, dh, ox, oy);
				add(g.first, g.second, ox, oy, dw, dh);
			} else if(num >= 100) {
				pic_num_t need_pic = num - 100;
				if(need_pic < 0 || need_pic >= static_cast<pic_num_t>(m_pic_index.size())) break;
				pic_num_t frame = m_pic_index[need_pic].i % 20;
				float dw, dh, ox, oy;
				fit(28, 36, dw, dh, ox, oy);
				add(sheet_named("monst" + std::to_string(1 + m_pic_index[need_pic].i / 20)),
					calc_rect(2 * (frame / 10) + 1, frame % 10), ox, oy, dw, dh);
			} else {
				float dw, dh, ox, oy;
				fit(28, 36, dw, dh, ox, oy);
				add(sheet_named(current_ruleset().icon_sheet),
					calc_rect(2 * (num / 8), num % 8), ox, oy, dw, dh);
			}
			break;
		}
		case PIC_CUSTOM_DLOG: {
			auto a = spec_scen_g.find_graphic(num);
			auto b = spec_scen_g.find_graphic(num + 1);
			if(!a.first || !b.first) break;
			float dw, dh, ox, oy;
			fit(36, 36, dw, dh, ox, oy);
			rectangle sa = a.second;
			sa.right = sa.left + 18;
			sa.bottom = sa.top + 36;
			rectangle sb = b.second;
			sb.right = sb.left + 18;
			sb.bottom = sb.top + 36;
			add(a.first, sa, ox, oy, dw * 0.5f, dh);
			add(b.first, sb, ox + dw * 0.5f, oy, dw * 0.5f, dh);
			break;
		}
		case PIC_CUSTOM_DLOG_LG: {
			float dw, dh, ox, oy;
			fit(72, 72, dw, dh, ox, oy);
			for(int q = 0; q < 4; q++) {
				auto a = spec_scen_g.find_graphic(num + 2 * q);
				auto b = spec_scen_g.find_graphic(num + 2 * q + 1);
				if(!a.first || !b.first) continue;
				rectangle sa = a.second;
				sa.right = sa.left + 18;
				sa.bottom = sa.top + 36;
				rectangle sb = b.second;
				sb.right = sb.left + 18;
				sb.bottom = sb.top + 36;
				float qx = ox + 36 * (q % 2) * (dw / 72.0f);
				float qy = oy + 36 * (q / 2) * (dh / 72.0f);
				add(a.first, sa, qx, qy, 18 * (dw / 72.0f), dh * 0.5f);
				add(b.first, sb, qx + 18 * (dw / 72.0f), qy, 18 * (dw / 72.0f), dh * 0.5f);
			}
			break;
		}
		case PIC_CUSTOM_ITEM: {
			auto g = spec_scen_g.find_graphic(num);
			if(!g.first) break;
			float dw, dh, ox, oy;
			fit(static_cast<float>(g.second.width()), static_cast<float>(g.second.height()),
				dw, dh, ox, oy);
			add(g.first, g.second, ox, oy, dw, dh);
			break;
		}
		case PIC_CUSTOM_FULL: {
			auto g = spec_scen_g.find_graphic(num);
			if(!g.first) break;
			float dw, dh, ox, oy;
			fit(static_cast<float>(g.second.width()), static_cast<float>(g.second.height()),
				dw, dh, ox, oy);
			add(g.first, g.second, ox, oy, dw, dh);
			break;
		}
		case PIC_CUSTOM_TALK:
		case PIC_CUSTOM_SCEN: {
			auto a = spec_scen_g.find_graphic(num);
			auto b = spec_scen_g.find_graphic(num + 1);
			if(!a.first || !b.first) break;
			float dw, dh, ox, oy;
			fit(32, 32, dw, dh, ox, oy);
			rectangle sa = a.second;
			sa.right = sa.left + 16;
			sa.bottom = sa.top + 32;
			rectangle sb = b.second;
			sb.right = sb.left + 16;
			sb.bottom = sb.top + 32;
			add(a.first, sa, ox, oy, dw * 0.5f, dh);
			add(b.first, sb, ox + dw * 0.5f, oy, dw * 0.5f, dh);
			break;
		}
		default:
			break;
	}
	return out;
}

void draw_pict(ImDrawList* dl, short num, short type, ImVec2 pos, float box_w, float box_h,
	ImU32 tint = IM_COL32_WHITE) {
	if(!dl) return;
	for(const PictPiece& piece : pict_pieces(num, type,
		static_cast<int>(std::round(box_w)), static_cast<int>(std::round(box_h)))) {
		if(!piece.tex) continue;
		auto size = piece.tex->getSize();
		if(size.x == 0 || size.y == 0) continue;
		ImVec2 a(pos.x + piece.dst.left, pos.y + piece.dst.top);
		ImVec2 b(pos.x + piece.dst.right, pos.y + piece.dst.bottom);
		ImVec2 uv0(piece.src.left / static_cast<float>(size.x),
			piece.src.top / static_cast<float>(size.y));
		ImVec2 uv1(piece.src.right / static_cast<float>(size.x),
			piece.src.bottom / static_cast<float>(size.y));
		dl->AddImage(tex_id(piece.tex), a, b, uv0, uv1, tint);
	}
}

// ---------------------------------------------------------------- sizing

float chip_width(const moddlg::cChip& chip, float row_h) {
	const float pad = 14.0f;
	float icon_w = chip.pic >= 0 ? (row_h - 8.0f) * 28.0f / 36.0f : 0.0f;
	float label_w = chip.pic >= 0 ? 0.0f : text_width(chip.label);
	float value_w = chip.value.empty() ? 0.0f : text_width(chip.value);
	return pad * 2 + icon_w + (icon_w > 0 && value_w > 0 ? 8.0f : 0)
		+ label_w + (label_w > 0 && value_w > 0 ? 10.0f : 0) + value_w;
}

std::function<std::vector<rectangle>()>& free_space_provider() {
	static std::function<std::vector<rectangle>()> fn;
	return fn;
}

rectangle window_area() {
	auto sz = display().size();
	return rectangle(0, 0, static_cast<int>(sz.y), static_cast<int>(sz.x));
}

std::vector<rectangle> occupied_window_px() {
	std::vector<rectangle> occupied;
	if(!free_space_provider()) return occupied;
	for(const rectangle& r : free_space_provider()()) {
		if(r.width() <= 0 || r.height() <= 0) continue;
		occupied.push_back(r);
	}
	return occupied;
}

void choose_size(moddlg::cSpec& spec, int& w, int& h) {
	const int min_w = static_cast<int>(std::round(MIN_W * scale_factor()));
	const int min_h = static_cast<int>(std::round(MIN_H * scale_factor()));
	rectangle area = window_area();
	if(spec.fullscreen) {
		w = std::max(min_w, area.width() - 48);
		h = std::max(min_h, area.height() - 48);
		return;
	}
	rectangle free = moddlg::cModernDialog::largest_free_rect(area, occupied_window_px());
	int avail_w = std::max(min_w, free.width() - 24);
	int avail_h = std::max(min_h, free.height() - 24);
	if(free.width() < min_w + 24 || free.height() < min_h + 24) {
		avail_w = std::max(min_w, area.width() - 24);
		avail_h = std::max(min_h, area.height() - 24);
	}

	const float pad = 40.0f;
	if(spec.list) {
		float need = 560.0f;
		for(const auto& row : spec.chip_rows) {
			if(row.chips.empty()) continue;
			float rh = row.height > 0 ? static_cast<float>(row.height) : static_cast<float>(CHIP_H);
			float row_w = row.label.empty() ? 0.0f : text_width(row.label) + 12.0f;
			for(const auto& chip : row.chips)
				row_w += chip_width(chip, rh) + CHIP_GAP_X;
			need = std::max(need, row_w + pad);
		}
		w = static_cast<int>(std::clamp(need, static_cast<float>(min_w), static_cast<float>(avail_w)));
	} else {
		float longest = 0.0f;
		for(const auto& p : spec.paragraphs)
			longest = std::max(longest, text_width(p));
		float need = std::min(longest + pad + 20.0f, 720.0f);
		if(spec.pic.valid) need = std::max(need, pict_size(spec.pic.type) + 240.0f);
		need = std::max(need, text_width(spec.title, true) + pad + 40.0f);
		need = std::max(need, static_cast<float>(MIN_W));
		// Form-like dialogs (character sheet, preferences, item info) need room
		// for their label/value table or controls, not just the headline text.
		if(!spec.stats.empty() || !spec.toggles.empty() || !spec.inputs.empty())
			need = std::max(need, 680.0f * scale_factor());
		for(const auto& row : spec.chip_rows) {
			if(row.chips.empty()) continue;
			float rh = row.height > 0 ? static_cast<float>(row.height) : static_cast<float>(CHIP_H);
			float row_w = row.label.empty() ? 0.0f : text_width(row.label) + 12.0f;
			for(const auto& chip : row.chips)
				row_w += chip_width(chip, rh) + CHIP_GAP_X;
			need = std::max(need, row_w + pad);
		}
		w = static_cast<int>(std::clamp(need, static_cast<float>(min_w), static_cast<float>(avail_w)));
	}

	// The footer is left/right aligned, so the window must be wide enough for
	// all buttons in one row; otherwise the groups overlap each other.
	if(!spec.buttons.empty()) {
		float button_min = 96.0f * scale_factor();
		float button_pad = 44.0f * scale_factor();
		float spacing = 9.0f * scale_factor();
		float footer_need = 48.0f * scale_factor();
		for(size_t i = 0; i < spec.buttons.size(); i++) {
			footer_need += std::max(button_min, text_width(spec.buttons[i].label) + button_pad);
			if(i > 0) footer_need += spacing;
		}
		w = static_cast<int>(std::clamp(std::max(static_cast<float>(w), footer_need),
			static_cast<float>(min_w), static_cast<float>(avail_w)));
	}

	int chrome = static_cast<int>(56.0f * scale_factor()); // title bar + window padding
	for(const auto& row : spec.chip_rows) {
		if(row.chips.empty()) continue;
		float rh = row.height > 0 ? static_cast<float>(row.height) : static_cast<float>(CHIP_H);
		chrome += static_cast<int>(rh + CHIP_GAP_Y);
	}
	if(spec.favourites) {
		float fav_total = 0.0f;
		int fav_count = 0;
		for(const auto& e : spec.entries) {
			if(!e.favorite) continue;
			fav_total += 20.0f + text_width(e.label) + 28.0f + CHIP_GAP_X;
			fav_count++;
		}
		if(fav_count > 0) {
			float fav_avail = std::max(120.0f, static_cast<float>(w) - 40.0f);
			int rows = std::max(1, static_cast<int>(std::ceil(fav_total / fav_avail)));
			chrome += static_cast<int>(rows * (button_height() + CHIP_GAP_Y) + 12.0f);
		}
	}
	if(!spec.feedback.empty())
		chrome += static_cast<int>(boe::gfx::imgui_layer::font_size() + 20.0f);
	if(!spec.buttons.empty())
		chrome += static_cast<int>(button_height() + 28.0f);

	if(spec.list) {
		int rows_h = 0;
		for(const auto& e : spec.entries)
			rows_h += e.detail.empty() ? ROW_H : ROW_DETAIL_H;
		h = chrome + std::min(rows_h, 460) + 16;
	} else {
		float wrap = static_cast<float>(w) - pad;
		if(spec.pic.valid) wrap -= pict_size(spec.pic.type) + 16.0f;
		int text_h = 0;
		for(const auto& p : spec.paragraphs) {
			float mh = boe::gfx::imgui_layer::measure_wrapped_height(normalize_text(p), wrap);
			if(mh <= 0.0f) mh = 20.0f + (p.size() / 50) * 20.0f;
			text_h += static_cast<int>(mh) + 12;
		}
		float row_h = boe::gfx::imgui_layer::font_size() + 8.0f * scale_factor();
		text_h += static_cast<int>(spec.stats.size() * row_h);
		text_h += static_cast<int>(spec.toggles.size() * (row_h + 4));
		for(const auto& input : spec.inputs)
			text_h += static_cast<int>(input.multiline ? 220.0f : row_h * 2.2f);
		h = chrome + text_h + 24;
	}
	h = std::clamp(h, min_h, avail_h);
	if(spec.large) {
		w = std::clamp(std::max(w, area.width() / 2), min_w, avail_w);
		h = std::clamp(std::max(h, area.height() / 2), min_h, avail_h);
	}
}

// ------------------------------------------------------------- ImGui host

class cImGuiDialogHost : public cDialogHost {
	static int open_count;
	static bool minimap_was_visible;
	ui::Vector2u size_{0, 0};
	ui::Vector2i pos_{0, 0};
	bool open_ = false;

public:
	ui::RenderTarget& target() override { return display().target(); }

	void open(ui::Vector2u size, ui::Vector2i position) override {
		size_ = size;
		pos_ = position;
		open_ = true;
		// The minimap is a separate OS window.  If it is left floating it
		// covers parts of the dialog and steals clicks from its buttons.
		if(open_count++ == 0) {
			minimap_was_visible = display().minimap().is_visible();
			display().minimap().show(false);
		}
		display().minimap().set_floating(false);
		display().raise_above_minimap();
		boe::gfx::imgui_layer::set_active(true);
	}

	void close() override {
		if(!open_) return;
		open_ = false;
		boe::gfx::imgui_layer::set_active(false);
		if(open_count > 0 && --open_count == 0) {
			display().minimap().set_floating(true);
			display().minimap().show(minimap_was_visible);
		}
	}

	void setVisible(bool) override {}

	ui::Vector2u getSize() const override { return size_; }
	ui::Vector2i getPosition() const override { return pos_; }

	void beginFrame() override {
		// Repaint the game/HUD underneath the dialog every frame. ImGui draws
		// over whatever is currently in the window, and the game loop is paused
		// while a modal dialog is open; without this, dragging the dialog leaves
		// its old pixels behind and a newly opened dialog composites on top of
		// the previous one instead of replacing it.
		if(cDialog::redraw_everything) {
			display().set_suppress_present(true);
			cDialog::redraw_everything();
			display().set_suppress_present(false);
		}
		boe::gfx::imgui_layer::new_frame();
	}
	void setDrawScale(float) override {}
	void endFrame() override {
		boe::gfx::imgui_layer::end_frame();
		display().present();
	}

	bool pollEvent(ui::Event& event) override { return display().poll_event(event); }
	ui::Vector2i getMousePosition() const override { return display().mouse_position(); }
	bool checkMoved(int&, int&) override { return false; }

	void beginTextInput() override {}
	void endTextInput() override {}

	void enterModal(const cDialogHost*) override {}
	void leaveModal() override {}
	void discardForeignInput() override { ui::priv::discardAllInputEvents(); }

	void raise() override { display().raise(); }
	ui::RenderWindow* nativeWindow() const override { return nullptr; }

	bool shouldClose() const override { return false; }
};

int cImGuiDialogHost::open_count = 0;
bool cImGuiDialogHost::minimap_was_visible = false;

// ---------------------------------------------------------------- key map

ImGuiKey imgui_key(eSpecKey k) {
	switch(k) {
		case key_left: return ImGuiKey_LeftArrow;
		case key_right: return ImGuiKey_RightArrow;
		case key_up: return ImGuiKey_UpArrow;
		case key_down: return ImGuiKey_DownArrow;
		case key_esc: return ImGuiKey_Escape;
		case key_enter: return ImGuiKey_Enter;
		case key_tab: return ImGuiKey_Tab;
		case key_help: return ImGuiKey_F1;
		case key_bsp: return ImGuiKey_Backspace;
		case key_del: return ImGuiKey_Delete;
		case key_home: return ImGuiKey_Home;
		case key_end: return ImGuiKey_End;
		case key_pgup: return ImGuiKey_PageUp;
		case key_pgdn: return ImGuiKey_PageDown;
		case key_insert: return ImGuiKey_Insert;
		default: return ImGuiKey_None;
	}
}

bool key_pressed(const cKey& key) {
	if(!key.spec) {
		if(key.c >= L'a' && key.c <= L'z')
			return ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_A + (key.c - L'a')), false);
		if(key.c >= L'A' && key.c <= L'Z')
			return ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_A + (key.c - L'A')), false);
		if(key.c >= L'0' && key.c <= L'9')
			return ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_0 + (key.c - L'0')), false);
		return false;
	}
	ImGuiKey ik = imgui_key(key.k);
	if(ik == ImGuiKey_None) return false;
	return ImGui::IsKeyPressed(ik, false);
}

} // namespace

namespace moddlg {

static int modern_dialog_depth = 0;
bool dialogs_open() {
	return modern_dialog_depth > 0;
}

void draw_pict_at(short num, short type, float x, float y, float w, float h) {
	ImDrawList* dl = ImGui::GetWindowDrawList();
	if(!dl) return;
	ImDrawCallback nearest = ImGui::GetPlatformIO().DrawCallback_SetSamplerNearest;
	ImDrawCallback linear = ImGui::GetPlatformIO().DrawCallback_SetSamplerLinear;
	if(nearest) dl->AddCallback(nearest, nullptr);
	for(const PictPiece& piece : pict_pieces(num, type,
		static_cast<int>(std::round(w)), static_cast<int>(std::round(h)))) {
		if(!piece.tex) continue;
		SDL_Texture* tex = piece.tex->getNativeTexture(boe::gfx::imgui_layer::renderer());
		if(!tex) continue;
		// Portraits are pixel art; force nearest-neighbour even if this sheet
		// was previously used with smoothing.
		SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);
		auto size = piece.tex->getSize();
		if(size.x == 0 || size.y == 0) continue;
		ImVec2 a(x + piece.dst.left, y + piece.dst.top);
		ImVec2 b(x + piece.dst.right, y + piece.dst.bottom);
		ImVec2 uv0(piece.src.left / static_cast<float>(size.x),
			piece.src.top / static_cast<float>(size.y));
		ImVec2 uv1(piece.src.right / static_cast<float>(size.x),
			piece.src.bottom / static_cast<float>(size.y));
		dl->AddImage(static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(tex)), a, b, uv0, uv1);
	}
	if(linear) dl->AddCallback(linear, nullptr);
}

// ---------------------------------------------------------------- placement

const int cModernDialog::SHADOW = SHADOW_MARGIN;

void cModernDialog::set_free_space_provider(std::function<std::vector<rectangle>()> fn) {
	free_space_provider() = std::move(fn);
}

rectangle cModernDialog::largest_free_rect(const rectangle& area, const std::vector<rectangle>& occupied, int cell) {
	if(cell < 1) cell = 1;
	int gw = area.width() / cell;
	int gh = area.height() / cell;
	if(gw < 1 || gh < 1) return area;
	std::vector<char> occ(gw * gh, 0);
	for(const rectangle& r : occupied) {
		if(r.width() <= 0 || r.height() <= 0) continue;
		int cx0 = std::max(0, (r.left - area.left) / cell);
		int cx1 = std::min(gw, (r.right - area.left + cell - 1) / cell);
		int cy0 = std::max(0, (r.top - area.top) / cell);
		int cy1 = std::min(gh, (r.bottom - area.top + cell - 1) / cell);
		for(int cy = cy0; cy < cy1; cy++)
			for(int cx = cx0; cx < cx1; cx++)
				occ[cy * gw + cx] = 1;
	}
	int best = 0;
	rectangle best_r = area;
	bool any = false;
	std::vector<int> heights(gw + 1, 0);
	for(int cy = 0; cy < gh; cy++) {
		for(int cx = 0; cx < gw; cx++)
			heights[cx] = occ[cy * gw + cx] ? 0 : heights[cx] + 1;
		std::vector<std::pair<int, int>> stack;
		for(int cx = 0; cx <= gw; cx++) {
			int h = cx < gw ? heights[cx] : 0;
			int start = cx;
			while(!stack.empty() && stack.back().second > h) {
				int sy = stack.back().second;
				int sx = stack.back().first;
				stack.pop_back();
				int cells = sy * (cx - sx);
				if(cells > best) {
					best = cells;
					int l = area.left + sx * cell;
					int r = area.left + cx * cell;
					int b = area.top + (cy + 1) * cell;
					int t = b - sy * cell;
					best_r = {t, l, b, r};
					any = true;
				}
				start = sx;
			}
			if(stack.empty() || stack.back().second < h)
				stack.push_back({start, h});
		}
	}
	return any ? best_r : area;
}

rectangle cModernDialog::place_in_free_space(int w, int h, double sc) const {
	int sw = static_cast<int>(w * sc), sh = static_cast<int>(h * sc);
	rectangle area = window_area();
	rectangle free = largest_free_rect(area, occupied_window_px());
	rectangle out;
	if(free.width() >= sw && free.height() >= sh) {
		out.top = free.top + (free.height() - sh) / 2;
		out.left = free.left + (free.width() - sw) / 2;
	} else {
		out.top = area.top + std::max(0, (area.height() - sh) / 2);
		out.left = area.left + std::max(0, (area.width() - sw) / 2);
	}
	out.bottom = out.top + sh;
	out.right = out.left + sw;
	if(out.left < 8) out.offset(8 - out.left, 0);
	if(out.top < 8) out.offset(0, 8 - out.top);
	if(out.right > area.right - 8) out.offset(area.right - 8 - out.right, 0);
	if(out.bottom > area.bottom - 8) out.offset(0, area.bottom - 8 - out.bottom);
	return out;
}

// ------------------------------------------------------ XML -> spec bridge

eBtnRole role_for_label(const std::string& label) {
	std::string l = lower_copy(label);
	if(l == "help" || l == "record" || l == "copy" || l == "?" || l.empty())
		return BTN_NEUTRAL;
	if(l == "cancel" || l == "no" || l == "back" || l == "leave" || l == "stop")
		return BTN_CANCEL;
	return BTN_OK;
}

cSpec spec_from_dialog(cDialog& dlg, std::string id) {
	cSpec spec;
	spec.id = std::move(id);

	std::vector<std::pair<rectangle, std::string>> texts;
	for(auto iter = dlg.begin(); iter != dlg.end(); ++iter) {
		const std::string& name = iter->first;
		cControl& ctrl = *iter->second;
		if(!ctrl.getVisible()) continue;
		if(auto* msg = dynamic_cast<cTextMsg*>(&ctrl)) {
			std::string text = msg->getText();
			if(text.empty()) continue;
			if(name == "title") {
				spec.title = text;
				continue;
			}
			texts.push_back({msg->getBounds(), std::move(text)});
		}
	}
	std::sort(texts.begin(), texts.end(),
		[](const std::pair<rectangle, std::string>& a, const std::pair<rectangle, std::string>& b) {
			if(std::abs(a.first.top - b.first.top) > 6) return a.first.top < b.first.top;
			return a.first.left < b.first.left;
		});
	for(auto& t : texts)
		spec.paragraphs.push_back(std::move(t.second));

	if(dlg.hasControl("pict")) {
		const cPict& p = dynamic_cast<const cPict&>(dlg["pict"]);
		if(p.getPicType() != PIC_NONE) {
			spec.pic.valid = true;
			spec.pic.num = p.getPicNum();
			spec.pic.type = static_cast<short>(p.getPicType());
		}
	}

	for(auto iter = dlg.begin(); iter != dlg.end(); ++iter) {
		::cButton* btn = dynamic_cast<::cButton*>(iter->second);
		if(!btn || !btn->getVisible()) continue;
		cBtn b;
		b.id = iter->first;
		b.label = btn->getText();
		if(b.label.empty() && btn->getBtnType() == BTN_DONE)
			b.label = "Done";
		if(b.label.empty() && btn->getBtnType() == BTN_HELP)
			b.label = "Help";
		if(b.label.empty())
			b.label = btn->getAttachedKeyDescription();
		b.key = btn->getAttachedKey();
		if(btn->isDefault()) {
			b.role = BTN_OK;
			spec.default_btn = b.id;
		} else if(btn->isEscape()) {
			b.role = BTN_CANCEL;
			spec.escape_btn = b.id;
		} else {
			b.role = role_for_label(b.label);
		}
		spec.buttons.push_back(std::move(b));
	}
	return spec;
}

std::string show(cSpec& spec) {
	cModernDialog dlg(spec);
	return dlg.run();
}

bool dialog_supported(cDialog& dlg) {
	for(auto iter = dlg.begin(); iter != dlg.end(); ++iter) {
		cControl& ctrl = *iter->second;
		if(dynamic_cast<cTextMsg*>(&ctrl) || dynamic_cast<cPict*>(&ctrl)
			|| dynamic_cast<cConnector*>(&ctrl) || dynamic_cast<::cButton*>(&ctrl))
			continue;
		return false;
	}
	return true;
}

// ---------------------------------------------------------------- lifecycle

cModernDialog::cModernDialog(cSpec& s, cModernDialog* p)
	: host(std::make_unique<cImGuiDialogHost>()), spec(s), parent(p) {
	static std::uintptr_t counter = 0;
	window_id = "##" + spec.id + "###moddlg" + std::to_string(++counter);
	host->setRedraw([this] { draw(); });
}

cModernDialog::~cModernDialog() {
	if(host) host->close();
}

// ------------------------------------------------------------------- run

std::string cModernDialog::run() {
	++modern_dialog_depth;
	const bool dbg = std::getenv("BOE_DEBUG_MODDLG") != nullptr;
	int w = 0, h = 0;
	choose_size(spec, w, h);
	if(spec.fullscreen) {
		rectangle area = window_area();
		initial_rect = {24, 24, std::max(24 + MIN_H, area.bottom - 24),
			std::max(24 + MIN_W, area.right - 24)};
	} else {
		initial_rect = place_in_free_space(w, h, 1.0);
	}
	if(dbg) {
		std::cerr << "MODDLG run: '" << spec.id << "' title='" << spec.title
			<< "' paras=" << spec.paragraphs.size() << " buttons=" << spec.buttons.size()
			<< " list=" << spec.list << " sel=" << spec.sel
			<< " size=" << w << "x" << h
			<< " at " << initial_rect.left << "," << initial_rect.top << std::endl;
	}
	// The click/keypress that opened this dialog belongs to the game, not to
	// the new dialog. Discard anything still queued so it cannot land on a
	// freshly drawn button (especially for nested talk -> shop dialogs). Do
	// this before open(), which seeds the current cursor position again.
	boe::gfx::imgui_layer::discard_pending_input();
	host->open(ui::Vector2u(static_cast<unsigned>(w), static_cast<unsigned>(h)),
		{initial_rect.left, initial_rect.top});

	cFramerateLimiter fps_limiter;
	running = true;
	result.clear();
	try {
		while(running) {
			if(!step(fps_limiter)) break;
		}
	} catch(...) {
		host->leaveModal();
		ui::priv::discardAllInputEvents();
		boe::gfx::imgui_layer::discard_pending_input();
		host->setVisible(false);
		--modern_dialog_depth;
		throw;
	}
	host->leaveModal();
	ui::priv::discardAllInputEvents();
	// That final pump feeds the closing click into ImGui's queue. Clear it
	// before returning to the game or to a parent dialog.
	boe::gfx::imgui_layer::discard_pending_input();
	host->setVisible(false);
	if(dbg) std::cerr << "MODDLG closed: '" << spec.id << "' result='" << result << "'" << std::endl;
	--modern_dialog_depth;
	return result;
}

bool cModernDialog::step(cFramerateLimiter& fps_limiter) {
	if(!running) return false;
	if(spec.close_now) {
		spec.close_now = false;
		running = false;
		return false;
	}
	if(host->shouldClose()) {
		running = false;
		return false;
	}
	if(replaying && !has_next_action()) {
		if(spec.allow_replay_end) {
			running = false;
			return false;
		}
		throw std::string("Replay ended with a dialog still open: ") + spec.id;
	}
	if(replaying && spec.id != "confirm-interrupt-replay" && check_for_interrupt("confirm-interrupt-replay")) {
		replaying = false;
		running = false;
		return false;
	} else if(replaying && has_next_action("click_control")) {
		Element& next_action = pop_next_action();
		auto info = info_from_action(next_action);
		if(info["id"].empty()) return running;
		long mods = 0;
		try {
			mods = std::stol(info["mods"]);
		} catch(std::invalid_argument&) {}
		if(!activate_by_id(info["id"], mods))
			throw std::string("Replay clicked unknown control '") + info["id"] + "' in dialog " + spec.id;
	} else if(replaying && has_next_action("field_focus")) {
		Element& next_action = pop_next_action();
		focused_input = next_action.GetText();
	} else if(replaying && has_next_action("field_input")) {
		Element& next_action = pop_next_action();
		cKey key = key_from_action(next_action);
		for(auto& input : spec.inputs) {
			if(input.id != focused_input) continue;
			if(key.spec) {
				if(key.k == key_bsp && !input.value.empty()) input.value.pop_back();
			} else if(input.value.size() < input.max_length) {
				wchar_t wc = key.c;
				if(wc < 0x80) input.value.push_back(static_cast<char>(wc));
				else if(wc < 0x800) {
					input.value.push_back(static_cast<char>(0xC0 | (wc >> 6)));
					input.value.push_back(static_cast<char>(0x80 | (wc & 0x3F)));
				} else {
					input.value.push_back(static_cast<char>(0xE0 | (wc >> 12)));
					input.value.push_back(static_cast<char>(0x80 | ((wc >> 6) & 0x3F)));
					input.value.push_back(static_cast<char>(0x80 | (wc & 0x3F)));
				}
			}
			if(spec.on_input) spec.on_input(spec, input.id, input.value);
			break;
		}
	} else if(replaying && has_next_action("field_selection")) {
		pop_next_action();
	} else if(replaying && has_next_action()) {
		if(spec.on_replay_action) {
			Element& next = pop_next_action();
			std::string type = next.Value();
			if(spec.on_replay_action(spec, type, next)) return running;
		}
		std::string type = next_action_type();
		std::string line = std::to_string(next_action_line());
		throw std::string("Replaying a dialog, wrong replay action: ") + type + " on line " + line;
	} else {
		host->discardForeignInput();
		ui::Event evt;
		while(host->pollEvent(evt))
			handle_event(evt);
	}
	draw();
	fps_limiter.frame_finished();
	return running;
}

bool cModernDialog::activate_by_id(const std::string& id, long mods) {
	for(size_t i = 0; i < spec.buttons.size(); i++) {
		if(spec.buttons[i].id != id) continue;
		do_button(i, mods);
		return true;
	}
	for(auto& toggle : spec.toggles) {
		if(toggle.id != id) continue;
		toggle.value = !toggle.value;
		if(spec.on_toggle) spec.on_toggle(spec, toggle.id, toggle.value);
		return true;
	}
	if(spec.on_alias && spec.on_alias(spec, id, mods)) {
		if(spec.select_closes) {
			result = spec.selected_id;
			running = false;
		}
		return true;
	}
	return false;
}

void cModernDialog::do_button(size_t idx, long mods) {
	if(recording) {
		std::map<std::string, std::string> action_info = {
			{"id", spec.buttons[idx].id},
			{"mods", util::lexical_cast<std::string>(mods)},
		};
		record_action("click_control", action_info);
	}
	if(spec.on_button && spec.on_button(spec, spec.buttons[idx].id, mods))
		return;
	result = spec.buttons[idx].id;
	running = false;
}

// ----------------------------------------------------------------- events

void cModernDialog::handle_event(const ui::Event& event) {
	if(event.type == ui::Event::Closed && !spec.ignore_close)
		running = false;
}

void cModernDialog::queue(std::function<void()> fn) {
	if(!deferred.empty()) return;
	deferred.push_back(std::move(fn));
}

void cModernDialog::flush_deferred() {
	if(deferred.empty()) return;
	auto actions = std::move(deferred);
	deferred.clear();
	for(auto& fn : actions)
		fn();
}

void cModernDialog::trigger_escape(long mods) {
	if(!spec.escape_btn.empty()) {
		for(size_t i = 0; i < spec.buttons.size(); i++) {
			if(spec.buttons[i].id != spec.escape_btn) continue;
			queue([this, i, mods] { do_button(i, mods); });
			return;
		}
	}
	if(recording)
		record_action("click_control", {{"id", "esc"}, {"mods", util::lexical_cast<std::string>(mods)}});
	queue([this] { running = false; });
}

void cModernDialog::trigger_default(long mods) {
	if(spec.default_btn.empty()) return;
	for(size_t i = 0; i < spec.buttons.size(); i++) {
		if(spec.buttons[i].id != spec.default_btn) continue;
		queue([this, i, mods] { do_button(i, mods); });
		return;
	}
}

// ------------------------------------------------------------ interactions

void cModernDialog::click_entry(int idx, long mods, bool menu) {
	if(recording) {
		std::map<std::string, std::string> action_info = {
			{"id", spec.entries[idx].id},
			{"mods", util::lexical_cast<std::string>(mods)},
		};
		record_action("click_control", action_info);
	}
	if(menu) {
		if(spec.on_entry_menu)
			spec.on_entry_menu(spec, idx, mod_contains(static_cast<eKeyMod>(mods), mod_alt));
		return;
	}
	if(!spec.entries[idx].enabled) {
		spec.feedback = "Not available now.";
		return;
	}
	if(spec.sel == idx && !spec.default_btn.empty()) {
		for(size_t i = 0; i < spec.buttons.size(); i++) {
			if(spec.buttons[i].id != spec.default_btn) continue;
			do_button(i, mods);
			return;
		}
	}
	spec.sel = idx;
	ensure_visible(idx);
	if(spec.on_select) spec.on_select(spec);
	if(spec.select_closes) {
		result = spec.selected_id;
		running = false;
	}
}

void cModernDialog::click_chip(int row, int idx, long mods) {
	if(row < 0 || row >= static_cast<int>(spec.chip_rows.size())) return;
	if(idx < 0 || idx >= static_cast<int>(spec.chip_rows[row].chips.size())) return;
	const cChip& chip = spec.chip_rows[row].chips[idx];
	if(recording) {
		std::map<std::string, std::string> action_info = {
			{"id", chip.id},
			{"mods", util::lexical_cast<std::string>(mods)},
		};
		record_action("click_control", action_info);
	}
	if(spec.on_chip) spec.on_chip(spec, chip.id);
}

void cModernDialog::click_fav_chip(int idx, long mods) {
	int entry = fav_entry_index(idx);
	if(entry >= 0) click_entry(entry, mods, false);
}

void cModernDialog::record_input_diff(const std::string& before, const std::string& after) {
	if(!recording || before == after) return;
	size_t prefix = 0;
	while(prefix < before.size() && prefix < after.size() && before[prefix] == after[prefix])
		prefix++;
	for(size_t i = before.size(); i > prefix; i--) {
		cKey key;
		key.spec = true;
		key.k = key_bsp;
		key.mod = mod_none;
		record_field_input(key);
	}
	for(size_t i = prefix; i < after.size(); i++) {
		cKey key;
		key.spec = false;
		key.c = static_cast<wchar_t>(static_cast<unsigned char>(after[i]));
		key.mod = mod_none;
		record_field_input(key);
	}
}

void cModernDialog::toggle_favorite(int idx) {
	if(idx < 0 || idx >= static_cast<int>(spec.entries.size())) return;
	spec.entries[idx].favorite = !spec.entries[idx].favorite;
	if(spec.on_favourite) spec.on_favourite(spec);
}

int cModernDialog::fav_entry_index(int fav_idx) const {
	int seen = 0;
	for(size_t i = 0; i < spec.entries.size(); i++) {
		if(!spec.entries[i].favorite) continue;
		if(seen == fav_idx) return static_cast<int>(i);
		seen++;
	}
	return -1;
}

void cModernDialog::ensure_visible(int) {
	scroll_to_sel = true;
}

// ------------------------------------------------------------------ draw

void cModernDialog::draw() {
	if(!host) return;
	host->beginFrame();
	if(!boe::gfx::imgui_layer::active()) {
		host->endFrame();
		return;
	}

	ImGui::SetNextWindowPos(ImVec2(static_cast<float>(initial_rect.left),
		static_cast<float>(initial_rect.top)), ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSize(ImVec2(static_cast<float>(initial_rect.width()),
		static_cast<float>(initial_rect.height())), ImGuiCond_FirstUseEver);
	float min_w = MIN_W * scale_factor();
	float min_h = MIN_H * scale_factor();
	ImGui::SetNextWindowSizeConstraints(ImVec2(min_w, min_h), ImVec2(FLT_MAX, FLT_MAX));

	bool open = true;
	ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings
		| ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
	if(ImGui::Begin(window_id.c_str(), &open, flags)) {
		draw_title_bar();
		draw_chip_rows();
		draw_favourites();
		draw_content();
		draw_footer();
		if(!replaying) handle_imkeys();
	}
	ImGui::End();

	if(!open)
		trigger_escape(static_cast<long>(current_key_mod()));

	host->endFrame();
	flush_deferred();
	if(spec.post_frame) {
		auto fn = std::move(spec.post_frame);
		spec.post_frame = nullptr;
		fn();
	}
}

void cModernDialog::draw_title_bar() {
	ImGuiWindow* win = ImGui::GetCurrentWindow();
	if(!win) return;
	ImDrawList* dl = win->DrawList;
	const ImGuiStyle& st = ImGui::GetStyle();
	float title_h = win->TitleBarHeight;
	float x = win->Pos.x + st.WindowPadding.x;
	float cy = win->Pos.y + title_h * 0.5f;
	float right = win->Pos.x + win->Size.x - st.WindowPadding.x - ImGui::GetFrameHeight();

	// The native title text is hidden (the window id starts with ##), so the
	// title and pict are drawn here while ImGui still owns dragging and the
	// close button. ImGui::Begin leaves the content clip rect active (it
	// starts below the title bar), so push a clip over the whole band; use
	// intersect=false because the active clip does not overlap the band.
	dl->PushClipRect(ImVec2(win->Pos.x, win->Pos.y),
		ImVec2(win->Pos.x + win->Size.x, win->Pos.y + title_h), false);
	if(spec.pic.valid && spec.list) {
		float sz = std::min(title_h - 10.0f, 22.0f * scale_factor());
		draw_pict(dl, spec.pic.num, spec.pic.type,
			ImVec2(x, cy - sz * 0.5f), sz, sz);
		x += sz + 8.0f;
	}
	if(!spec.title.empty()) {
		float size = boe::gfx::imgui_layer::font_size() + 2.0f * scale_factor();
		std::string title = ellipsize(ImGui::GetFont(), size, spec.title, right - x);
		dl->AddText(ImGui::GetFont(), size, ImVec2(x, cy - size * 0.5f), TEXT_MAIN, title.c_str());
	}
	dl->PopClipRect();
}

void cModernDialog::draw_chip_rows() {
	if(spec.chip_rows.empty()) return;
	const ImGuiStyle& st = ImGui::GetStyle();
	float content_left = ImGui::GetCursorScreenPos().x;
	float content_right = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
	float y = ImGui::GetCursorScreenPos().y;

	for(size_t r = 0; r < spec.chip_rows.size(); r++) {
		const cChipRow& row = spec.chip_rows[r];
		if(row.chips.empty()) continue;
		float row_h = row.height > 0 ? static_cast<float>(row.height) : static_cast<float>(CHIP_H);
		float x = content_left;
		y = ImGui::GetCursorScreenPos().y;

		if(!row.label.empty()) {
			ImGui::SetCursorScreenPos(ImVec2(x, y));
			ImGui::AlignTextToFramePadding();
			ImGui::TextDisabled("%s", row.label.c_str());
			x = ImGui::GetItemRectMax().x + 12.0f;
		}

		for(size_t i = 0; i < row.chips.size(); i++) {
			float cw = chip_width(row.chips[i], row_h);
			if(x + cw > content_right && x > content_left) {
				x = content_left;
				y += row_h + CHIP_GAP_Y;
			}
			ImGui::SetCursorScreenPos(ImVec2(x, y));
			chip_button(static_cast<int>(r), static_cast<int>(i), row_h);
			x += cw + CHIP_GAP_X;
		}
		ImGui::SetCursorScreenPos(ImVec2(content_left, y + row_h + CHIP_GAP_Y));
		// Keep ImGui's content bounds in sync with the cursor move (1.92+
		// asserts when a SetCursorPos is the last thing in a window).
		ImGui::Dummy(ImVec2(0, 0));
	}
}

bool cModernDialog::chip_button(int row, int idx, float row_h) {
	const cChip& chip = spec.chip_rows[row].chips[idx];
	float cw = chip_width(chip, row_h);
	ImGui::PushID(row * 1000 + idx);

	ImVec4 bg = chip.active ? CHIP_ACTIVE : (chip.enabled ? CHIP_BG : CHIP_OFF);
	ImVec4 hover = chip.enabled ? CHIP_HOVER : CHIP_OFF;
	ImVec4 active = CHIP_ACTIVE;
	ImVec4 border = chip.active ? ImVec4(228 / 255.0f, 182 / 255.0f, 92 / 255.0f, 1.0f)
		: ImVec4(72 / 255.0f, 78 / 255.0f, 94 / 255.0f, 1.0f);
	ImGui::PushStyleColor(ImGuiCol_Button, bg);
	ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hover);
	ImGui::PushStyleColor(ImGuiCol_ButtonActive, active);
	ImGui::PushStyleColor(ImGuiCol_Border, border);
	ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
	bool pressed = ImGui::Button("##chip", ImVec2(cw, row_h));
	ImGui::PopStyleVar(2);
	ImGui::PopStyleColor(4);

	ImDrawList* dl = ImGui::GetWindowDrawList();
	ImVec2 a = ImGui::GetItemRectMin();
	ImVec2 b = ImGui::GetItemRectMax();
	const float pad = 14.0f;
	float x = a.x + pad;
	float font = ImGui::GetFontSize();

	ImU32 tint = chip.enabled ? IM_COL32_WHITE : IM_COL32(255, 255, 255, 90);
	if(chip.pic >= 0) {
		float box_h = row_h - 8.0f;
		float box_w = box_h * 28.0f / 36.0f;
		draw_pict(dl, static_cast<short>(chip.pic), PIC_PC,
			ImVec2(x, a.y + 4.0f), box_w, box_h, tint);
		x += box_w + 8.0f;
	}
	if(chip.pic < 0 && !chip.label.empty()) {
		ImU32 col = !chip.enabled ? TEXT_OFF : (chip.active ? ACCENT : TEXT_MAIN);
		dl->AddText(ImGui::GetFont(), font, ImVec2(x, a.y + (row_h - font) * 0.5f), col,
			chip.label.c_str());
	}
	if(!chip.value.empty()) {
		float vw = text_width(chip.value);
		ImU32 col = !chip.enabled ? TEXT_OFF : (chip.danger ? DANGER : (chip.active ? TEXT_MAIN : TEXT_DIM));
		dl->AddText(ImGui::GetFont(), font,
			ImVec2(b.x - pad - vw, a.y + (row_h - font) * 0.5f), col, chip.value.c_str());
	}

	if(pressed && !replaying) {
		long mods = static_cast<long>(current_key_mod());
		queue([this, row, idx, mods] { click_chip(row, idx, mods); });
	}
	ImGui::PopID();
	return pressed;
}

void cModernDialog::draw_favourites() {
	if(!spec.favourites) return;
	bool any = false;
	for(const auto& e : spec.entries) {
		if(e.favorite) {
			any = true;
			break;
		}
	}
	if(!any) return;

	const ImGuiStyle& st = ImGui::GetStyle();
	ImDrawList* dl = ImGui::GetWindowDrawList();
	ImFont* font = ImGui::GetFont();
	float font_size = ImGui::GetFontSize();
	float spacing = st.ItemSpacing.x;
	float row_h = ImGui::GetFrameHeight();
	float avail = ImGui::GetContentRegionAvail().x;
	const float star_area = 24.0f;

	auto card_width = [&](const std::string& label) {
		return st.FramePadding.x * 2.0f + star_area + ImGui::CalcTextSize(label.c_str()).x;
	};

	// Lay the favourites out in rows so the strip never scrolls horizontally.
	float x = 0.0f;
	int rows = 1;
	for(const auto& e : spec.entries) {
		if(!e.favorite) continue;
		float w = card_width(e.label);
		if(x > 0.0f && x + w > avail) {
			rows++;
			x = 0.0f;
		}
		x += w + spacing;
	}
	float strip_h = rows * row_h + (rows - 1) * spacing + st.WindowPadding.y * 2.0f;

	ImGui::PushStyleColor(ImGuiCol_ChildBg, CONTENT_BG);
	ImGui::BeginChild("##favourites", ImVec2(0, strip_h), ImGuiChildFlags_Borders);
	float start_x = ImGui::GetCursorScreenPos().x;
	float right = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
	float y = ImGui::GetCursorScreenPos().y;
	x = start_x;
	for(size_t i = 0; i < spec.entries.size(); i++) {
		if(!spec.entries[i].favorite) continue;
		float w = card_width(spec.entries[i].label);
		if(x > start_x && x + w > right) {
			x = start_x;
			y += row_h + spacing;
		}
		ImGui::PushID(static_cast<int>(i));
		bool selected = spec.sel == static_cast<int>(i);
		ImVec2 card_min(x, y);
		ImVec2 card_max(x + w, y + row_h);

		// Card body (selects the spell): the right portion of the card.
		ImGui::SetCursorScreenPos(ImVec2(card_min.x + star_area, card_min.y));
		ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0, 0, 0, 0));
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0, 0, 0, 0));
		ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
		ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.0f);
		bool card_pressed = ImGui::Button("##fav", ImVec2(w - star_area, row_h));
		ImGui::PopStyleVar(2);
		ImGui::PopStyleColor(4);
		bool hovered = ImGui::IsItemHovered();

		ImU32 card_bg = selected ? IM_COL32(60, 70, 92, 255)
			: (hovered ? IM_COL32(50, 57, 72, 255) : IM_COL32(43, 48, 60, 255));
		dl->AddRectFilled(card_min, card_max, card_bg, 6.0f);
		dl->AddRect(card_min, card_max,
			selected ? ACCENT : IM_COL32(72, 78, 94, 255), 6.0f, 0,
			selected ? 2.0f : 1.0f);

		// Star button: the whole left edge of the card is the hit area; the
		// star image is drawn inside it.
		ImGui::SetCursorScreenPos(card_min);
		ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1, 1, 1, 0.12f));
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(1, 1, 1, 0.18f));
		ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
		ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f);
		bool star_pressed = ImGui::Button("##unfav", ImVec2(star_area, row_h));
		ImGui::PopStyleVar(2);
		ImGui::PopStyleColor(4);
		if(ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
		if(ImTextureID star = star_texture(true)) {
			ImVec2 s0(card_min.x + (star_area - 14.0f) * 0.5f,
				card_min.y + (row_h - 14.0f) * 0.5f);
			dl->AddImage(star, s0, ImVec2(s0.x + 14.0f, s0.y + 14.0f));
		}

		ImU32 label_col = !spec.entries[i].enabled ? TEXT_OFF
			: (selected ? ACCENT : TEXT_MAIN);
		dl->AddText(font, font_size, ImVec2(card_min.x + star_area,
			card_min.y + (row_h - font_size) * 0.5f),
			label_col, spec.entries[i].label.c_str());

		if(star_pressed && !replaying) {
			long mods = static_cast<long>(current_key_mod());
			queue([this, i, mods] { toggle_favorite(static_cast<int>(i)); });
		} else if(card_pressed && !replaying) {
			long mods = static_cast<long>(current_key_mod());
			queue([this, i, mods] { click_entry(static_cast<int>(i), mods, false); });
		}
		ImGui::PopID();
		x += w + spacing;
	}
	ImGui::EndChild();
	ImGui::PopStyleColor();
	ImGui::Spacing();
}

struct FooterItem {
	size_t idx;
	float x;
	float y;
	float w;
};

struct FooterLayout {
	std::vector<FooterItem> items;
	float height = 0.0f;
};

/// Lay footer buttons out left-to-right, wrapping when the window is too
/// narrow. Left-side actions (cancel/neutral) fill rows from the left; the
/// right-side actions stay right-aligned, moving to their own row if needed.
static FooterLayout footer_layout(const cSpec& spec, float avail_w) {
	FooterLayout out;
	if(spec.buttons.empty()) return out;
	const ImGuiStyle& st = ImGui::GetStyle();
	float h = button_height();
	float spacing = st.ItemSpacing.x;
	float min_w = 96.0f * scale_factor();
	auto width_of = [&](size_t i) {
		float label_w = ImGui::CalcTextSize(spec.buttons[i].label.c_str()).x;
		return std::max(min_w, label_w + st.FramePadding.x * 2.0f + 20.0f);
	};
	std::vector<size_t> left, right;
	for(size_t i = 0; i < spec.buttons.size(); i++) {
		if(spec.buttons[i].role == BTN_OK) right.push_back(i);
		else left.push_back(i);
	}
	std::stable_sort(left.begin(), left.end(), [&spec](size_t a, size_t b) {
		return spec.buttons[a].role == BTN_CANCEL && spec.buttons[b].role != BTN_CANCEL;
	});

	float row_y = 0.0f;
	float x = 0.0f;
	bool row_has_item = false;
	for(size_t idx : left) {
		float w = width_of(idx);
		if(row_has_item && x + w > avail_w) {
			row_y += h + spacing;
			x = 0.0f;
			row_has_item = false;
		}
		out.items.push_back({idx, x, row_y, w});
		x += w + spacing;
		row_has_item = true;
	}

	if(!right.empty()) {
		float right_total = 0.0f;
		for(size_t idx : right) right_total += width_of(idx) + spacing;
		if(!right.empty()) right_total -= spacing;
		if(row_has_item && avail_w - x < right_total) {
			row_y += h + spacing;
			x = 0.0f;
		}
		float rx = std::max(0.0f, avail_w - right_total);
		float cx = rx;
		for(size_t idx : right) {
			float w = width_of(idx);
			out.items.push_back({idx, cx, row_y, w});
			cx += w + spacing;
		}
	}
	out.height = row_y + h;
	return out;
}

void cModernDialog::draw_content() {
	const ImGuiStyle& st = ImGui::GetStyle();
	float footer_h = 0.0f;
	if(!spec.buttons.empty()) {
		float footer_avail = ImGui::GetContentRegionAvail().x;
		footer_h = footer_layout(spec, footer_avail).height + st.ItemSpacing.y * 2.0f + 8.0f;
	}
	float feedback_h = spec.feedback.empty() ? 0.0f : ImGui::GetTextLineHeightWithSpacing();
	float avail = ImGui::GetContentRegionAvail().y;
	float body_h = std::max(60.0f, avail - footer_h - feedback_h);

	ImGui::PushStyleColor(ImGuiCol_ChildBg, CONTENT_BG);
	ImGui::BeginChild("##content", ImVec2(0, body_h), ImGuiChildFlags_Borders);
	ImDrawList* dl = ImGui::GetWindowDrawList();


	// Non-list dialogs show their heading/picture before any form controls.
	if(!spec.list) {
		bool first_para = true;
		if(spec.full_pic.valid) {
			float avail_w = ImGui::GetContentRegionAvail().x;
			float full_h = 0.0f;
			auto pieces = pict_pieces(spec.full_pic.num, spec.full_pic.type,
				static_cast<int>(std::round(avail_w)), static_cast<int>(std::round(avail_w)));
			for(const auto& piece : pieces)
				full_h = std::max(full_h, static_cast<float>(piece.dst.bottom));
			if(full_h <= 0.0f) full_h = avail_w * 0.75f;
			ImVec2 start = ImGui::GetCursorScreenPos();
			draw_pict(dl, spec.full_pic.num, spec.full_pic.type, start, avail_w, full_h);
			ImGui::Dummy(ImVec2(avail_w, full_h + 8.0f));
			first_para = false;
		}
		if(spec.pic.valid) {
			float sz = static_cast<float>(pict_size(spec.pic.type));
			ImVec2 body_start = ImGui::GetCursorScreenPos();
			draw_pict(dl, spec.pic.num, spec.pic.type, body_start, sz, sz);
			ImGui::Dummy(ImVec2(sz, sz));
			ImGui::SameLine();
			if(!spec.paragraphs.empty()) {
				float wrap_end = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
				ImGui::PushTextWrapPos(wrap_end);
				ImGui::TextWrapped("%s", normalize_text(spec.paragraphs[0]).c_str());
				ImGui::PopTextWrapPos();
				first_para = false;
			}
			// Subsequent paragraphs start at the left margin, below the taller
			// of the pict and the first paragraph.
			float text_bottom = ImGui::GetCursorScreenPos().y;
			float pict_bottom = body_start.y + sz;
			ImGui::SetCursorScreenPos(ImVec2(body_start.x, std::max(text_bottom, pict_bottom) + 6.0f));
			ImGui::Dummy(ImVec2(0, 0));
		}
		for(size_t i = first_para ? 0 : 1; i < spec.paragraphs.size(); i++) {
			if(i > 0) ImGui::Spacing();
			ImGui::PushTextWrapPos(0.0f);
			ImGui::TextWrapped("%s", normalize_text(spec.paragraphs[i]).c_str());
			ImGui::PopTextWrapPos();
		}
	
	}

	for(auto& input : spec.inputs) {
		if(!input.label.empty()) ImGui::TextUnformatted(input.label.c_str());
		std::string before = input.value;
		std::string hidden_id = "##" + input.id;
		ImGuiInputTextFlags flags = ImGuiInputTextFlags_None;
		if(input.numeric) flags |= ImGuiInputTextFlags_CharsDecimal;
		if(spec.request_input_focus && input.auto_focus) {
			ImGui::SetKeyboardFocusHere();
			spec.request_input_focus = false;
		}
		// Use an owned NUL-terminated buffer; writing through std::string's
		// capacity directly is not guaranteed to stay inside its allocation.
		std::vector<char> buf(input.value.begin(), input.value.end());
		buf.push_back('\0');
		buf.resize(std::max<size_t>(buf.size(), input.max_length + 1), '\0');
		bool changed;
		if(input.multiline) {
			float h = std::max(160.0f, ImGui::GetContentRegionAvail().y - 8.0f);
			changed = ImGui::InputTextMultiline(hidden_id.c_str(), buf.data(), buf.size(),
				ImVec2(-FLT_MIN, h), flags);
		} else {
			ImGui::SetNextItemWidth(-1);
			changed = ImGui::InputText(hidden_id.c_str(), buf.data(), buf.size(), flags);
		}
		if(changed) input.value.assign(buf.data());
		if(ImGui::IsItemActive()) {
			if(focused_input != input.id) {
				focused_input = input.id;
				if(recording) record_action("field_focus", input.id);
			}
		} else if(focused_input == input.id) {
			focused_input.clear();
		}
		if(changed) {
			if(spec.on_input) spec.on_input(spec, input.id, input.value);
			record_input_diff(before, input.value);
		}
		ImGui::Spacing();
	}

	if(!spec.stats.empty()) {
		float label_w = std::round(150.0f * scale_factor());
		if(ImGui::BeginTable("##stats", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_PadOuterX)) {
			ImGui::TableSetupColumn("##label", ImGuiTableColumnFlags_WidthFixed, label_w);
			ImGui::TableSetupColumn("##value", ImGuiTableColumnFlags_WidthStretch);
			for(const auto& stat : spec.stats) {
				ImGui::TableNextRow();
				ImGui::TableSetColumnIndex(0);
				ImGui::AlignTextToFramePadding();
				ImGui::TextDisabled("%s", stat.label.c_str());
				ImGui::TableSetColumnIndex(1);
				float wrap = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
				ImGui::PushTextWrapPos(wrap);
				ImGui::TextUnformatted(stat.value.c_str());
				ImGui::PopTextWrapPos();
			}
			ImGui::EndTable();
		}
		ImGui::Spacing();
	}
	if(!spec.toggles.empty()) {
		for(auto& toggle : spec.toggles) {
			bool value = toggle.value;
			if(!toggle.enabled) ImGui::BeginDisabled();
			if(ImGui::Checkbox(toggle.label.c_str(), &value)) {
				toggle.value = value;
				if(recording)
					record_action("click_control", {{"id", toggle.id},
						{"mods", util::lexical_cast<std::string>(static_cast<long>(mod_none))}});
				if(spec.on_toggle) spec.on_toggle(spec, toggle.id, value);
			}
			if(!toggle.enabled) ImGui::EndDisabled();
		}
		ImGui::Spacing();
	}

	if(spec.list) {
		if(!spec.paragraphs.empty()) {
			for(size_t i = 0; i < spec.paragraphs.size(); i++) {
				if(i > 0) ImGui::Spacing();
				ImGui::PushTextWrapPos(0.0f);
				ImGui::TextWrapped("%s", normalize_text(spec.paragraphs[i]).c_str());
				ImGui::PopTextWrapPos();
			}
			ImGui::Spacing();
		}
		if(spec.on_draw) spec.on_draw(spec);
		ImFont* font = ImGui::GetFont();
		float font_size = ImGui::GetFontSize();
		float small_size = std::max(10.0f, font_size - 3.0f);
		bool did_scroll = false;

		for(size_t i = 0; i < spec.entries.size(); i++) {
			const cEntry& e = spec.entries[i];
			float row_h = e.detail.empty() ? static_cast<float>(ROW_H) : static_cast<float>(ROW_DETAIL_H);
			ImGui::PushID(static_cast<int>(i));
			bool selected = spec.sel == static_cast<int>(i);

			// One card = two real buttons side by side: the body (selects) and
			// the star (favourite). The card background is drawn once behind
			// both, so the star reads as part of the card, not a control beside
			// it. Splitting the hit areas avoids overlap/first-frame click loss.
			ImVec2 card_min = ImGui::GetCursorScreenPos();
			float card_w = ImGui::GetContentRegionAvail().x;
			const bool has_favourite_button = spec.favourites;
			const float star_area = has_favourite_button ? 30.0f : 0.0f;

			ImGui::SetCursorScreenPos(card_min);
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
			ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0, 0, 0, 0));
			ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0, 0, 0, 0));
			ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
			ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
			ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.0f);
			bool card_pressed = ImGui::Button("##card", ImVec2(card_w - star_area, row_h));
			ImGui::PopStyleVar(2);
			ImGui::PopStyleColor(4);
			bool hovered = ImGui::IsItemHovered();
			bool focused = ImGui::IsItemFocused();
			bool right = ImGui::IsItemClicked(ImGuiMouseButton_Right);

			if(selected && scroll_to_sel && !did_scroll) {
				ImGui::SetScrollHereY(0.5f);
				did_scroll = true;
			}

			ImVec2 card_max(card_min.x + card_w, card_min.y + row_h);
			ImU32 card_bg = selected ? IM_COL32(52, 60, 78, 255)
				: (hovered ? IM_COL32(34, 38, 48, 255) : IM_COL32(28, 31, 39, 255));
			dl->AddRectFilled(card_min, card_max, card_bg, 8.0f);
			dl->AddRect(card_min, card_max,
				selected ? ACCENT : (e.highlight ? GOOD : IM_COL32(56, 62, 76, 255)),
				8.0f, 0, (selected || e.highlight) ? 2.0f : 1.0f);
			if(selected)
				dl->AddRectFilled(ImVec2(card_min.x + 4.0f, card_min.y + 6.0f),
					ImVec2(card_min.x + 7.0f, card_max.y - 6.0f), ACCENT, 2.0f);

			// Secondary favourite button: the whole right edge of the card is
			// the hit area; the star image is drawn inside it. Lists without
			// favourites (items, etc.) use the full card width instead.
			bool star_pressed = false;
			if(has_favourite_button) {
				ImGui::SetCursorScreenPos(ImVec2(card_max.x - star_area, card_min.y));
				ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
				ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1, 1, 1, 0.10f));
				ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(1, 1, 1, 0.16f));
				ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
				ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
				ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f);
				star_pressed = ImGui::Button("##star", ImVec2(star_area, row_h));
				ImGui::PopStyleVar(2);
				ImGui::PopStyleColor(4);
				if(ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
				if(ImTextureID star = star_texture(e.favorite)) {
					ImVec2 s0(card_max.x - star_area + (star_area - 16.0f) * 0.5f,
						card_min.y + (row_h - 16.0f) * 0.5f);
					dl->AddImage(star, s0, ImVec2(s0.x + 16.0f, s0.y + 16.0f));
				}
			}

			// Reset the cursor for the next card. Dummy() keeps ImGui's content
			// bounds in sync after the manual cursor move.
			ImGui::SetCursorScreenPos(ImVec2(card_min.x, card_max.y));
			ImGui::Dummy(ImVec2(0, 0));

			float glyph_y = card_min.y + (e.detail.empty() ? (row_h - font_size) * 0.5f : 5.0f);
			float x = card_min.x + 14.0f;
			if(e.pic >= 0) {
				float icon_h = row_h - 8.0f;
				float icon_w = icon_h * 28.0f / 36.0f;
				draw_pict(dl, static_cast<short>(e.pic), e.pic_type,
					ImVec2(x, card_min.y + 4.0f), icon_w, icon_h,
					e.enabled ? IM_COL32_WHITE : IM_COL32(255, 255, 255, 110));
				x += icon_w + 8.0f;
			}
			if(!e.level.empty()) {
				ImU32 lvl_col = selected ? ACCENT : (e.highlight ? GOOD : TEXT_DIM);
				dl->AddText(font, font_size, ImVec2(x, glyph_y), lvl_col, e.level.c_str());
				x += 30.0f;
			}

			float tag_w = e.tag.empty() ? 0.0f : text_width(e.tag);
			float tag_right = card_max.x - star_area - 8.0f;
			float right_limit = tag_right - (e.tag.empty() ? 0.0f : tag_w + 10.0f);
			ImU32 name_col = !e.enabled ? TEXT_OFF : (e.highlight ? GOOD : TEXT_MAIN);
			std::string name = ellipsize(font, font_size, e.label, right_limit - x);
			dl->AddText(font, font_size, ImVec2(x, glyph_y), name_col, name.c_str());

			if(!e.detail.empty()) {
				std::string detail = ellipsize(font, small_size, e.detail, right_limit - x);
				dl->AddText(font, small_size, ImVec2(x, glyph_y + font_size + 1.0f),
					e.enabled ? TEXT_DIM : TEXT_OFF, detail.c_str());
			}
			if(!e.tag.empty()) {
				dl->AddText(font, font_size, ImVec2(tag_right - tag_w, glyph_y),
					!e.enabled ? TEXT_OFF : (e.highlight ? GOOD : TEXT_DIM), e.tag.c_str());
			}

			// Keyboard focus is a distinct outline, and only while keyboard
			// navigation is actually visible. A mouse click on an invalid card
			// focuses it but must not look like a second selection.
			if(focused && ImGui::GetIO().NavVisible)
				dl->AddRect(card_min, card_max, IM_COL32(226, 229, 237, 220), 8.0f, 0, 1.5f);

			if(star_pressed && !replaying) {
				long mods = static_cast<long>(current_key_mod());
				queue([this, i, mods] { toggle_favorite(static_cast<int>(i)); });
			} else if(card_pressed && !right && !replaying) {
				long mods = static_cast<long>(current_key_mod());
				queue([this, i, mods] { click_entry(static_cast<int>(i), mods, false); });
			} else if(right && !replaying) {
				long mods = static_cast<long>(current_key_mod());
				queue([this, i, mods] { click_entry(static_cast<int>(i), mods, true); });
			}
			ImGui::PopID();
		}
		scroll_to_sel = false;
	}

	ImGui::EndChild();
	ImGui::PopStyleColor();

	if(!spec.feedback.empty()) {
		ImGui::TextColored(ImVec4(228 / 255.0f, 182 / 255.0f, 92 / 255.0f, 1.0f), "%s",
			spec.feedback.c_str());
	}
}

void cModernDialog::draw_footer() {
	if(spec.buttons.empty()) return;
	ImGui::Separator();
	const ImGuiStyle& st = ImGui::GetStyle();
	float h = button_height();
	FooterLayout layout = footer_layout(spec, ImGui::GetContentRegionAvail().x);

	float start_x = ImGui::GetCursorPosX();
	float start_y = ImGui::GetCursorPosY();

	auto draw_role_button = [&](size_t i, float x, float y, float w) {
		const cBtn& b = spec.buttons[i];
		ImVec4 bg, hover, active, text, border;
		if(b.role == BTN_OK) {
			bg = ImVec4(44 / 255.0f, 118 / 255.0f, 66 / 255.0f, 1.0f);
			hover = ImVec4(56 / 255.0f, 142 / 255.0f, 80 / 255.0f, 1.0f);
			active = ImVec4(36 / 255.0f, 98 / 255.0f, 54 / 255.0f, 1.0f);
			text = ImVec4(224 / 255.0f, 246 / 255.0f, 230 / 255.0f, 1.0f);
			border = ImVec4(78 / 255.0f, 170 / 255.0f, 104 / 255.0f, 1.0f);
		} else if(b.role == BTN_CANCEL) {
			bg = ImVec4(146 / 255.0f, 52 / 255.0f, 58 / 255.0f, 1.0f);
			hover = ImVec4(172 / 255.0f, 66 / 255.0f, 72 / 255.0f, 1.0f);
			active = ImVec4(120 / 255.0f, 42 / 255.0f, 48 / 255.0f, 1.0f);
			text = ImVec4(252 / 255.0f, 228 / 255.0f, 228 / 255.0f, 1.0f);
			border = ImVec4(206 / 255.0f, 96 / 255.0f, 102 / 255.0f, 1.0f);
		} else {
			bg = ImVec4(43 / 255.0f, 48 / 255.0f, 60 / 255.0f, 1.0f);
			hover = ImVec4(58 / 255.0f, 65 / 255.0f, 82 / 255.0f, 1.0f);
			active = ImVec4(72 / 255.0f, 80 / 255.0f, 100 / 255.0f, 1.0f);
			text = ImVec4(226 / 255.0f, 229 / 255.0f, 237 / 255.0f, 1.0f);
			border = ImVec4(92 / 255.0f, 100 / 255.0f, 120 / 255.0f, 1.0f);
		}
		ImGui::SetCursorPos(ImVec2(start_x + x, start_y + y));
		ImGui::PushStyleColor(ImGuiCol_Button, bg);
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hover);
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, active);
		ImGui::PushStyleColor(ImGuiCol_Text, text);
		ImGui::PushStyleColor(ImGuiCol_Border, border);
		ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
		if(ImGui::Button(b.label.c_str(), ImVec2(w, h)) && !replaying) {
			long mods = static_cast<long>(current_key_mod());
			queue([this, i, mods] { do_button(i, mods); });
		}
		ImGui::PopStyleVar(2);
		ImGui::PopStyleColor(5);
	};

	for(const FooterItem& item : layout.items)
		draw_role_button(item.idx, item.x, item.y, item.w);
}

void cModernDialog::handle_imkeys() {
	if(!deferred.empty()) return;
	long mods = static_cast<long>(current_key_mod());

	if(ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
		trigger_escape(mods);
		return;
	}
	for(size_t i = 0; i < spec.buttons.size(); i++) {
		if(!spec.buttons[i].key.spec && spec.buttons[i].key.c == 0) continue;
		if(key_pressed(spec.buttons[i].key)) {
			queue([this, i, mods] { do_button(i, mods); });
			return;
		}
	}
	if(!ImGui::IsAnyItemActive()
		&& (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)))
		trigger_default(mods);
}

} // namespace moddlg
