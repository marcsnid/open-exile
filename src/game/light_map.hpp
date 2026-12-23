#ifndef BOE_GAME_LIGHT_MAP_HPP
#define BOE_GAME_LIGHT_MAP_HPP

#include <cstddef>
#include <cstdint>
#include <vector>

// Builds a row-major RGBA32 black overlay from a row-major lit grid.
// The grid must contain exactly cols * rows entries; nonzero means lit.
inline std::vector<uint8_t> make_light_map_rgba(
	const std::vector<uint8_t>& lit, int cols, int rows,
	uint8_t lit_alpha = 128, uint8_t unlit_alpha = 255) {
	const std::size_t cell_count = static_cast<std::size_t>(cols) * static_cast<std::size_t>(rows);
	std::vector<uint8_t> rgba(cell_count * 4, 0);
	for(std::size_t i = 0; i < cell_count; ++i)
		rgba[i * 4 + 3] = lit[i] ? lit_alpha : unlit_alpha;
	return rgba;
}

#endif
