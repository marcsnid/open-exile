/*
 *  restypes.h
 *  BoE
 *
 *  Created by Celtic Minstrel on 10-08-25.
 *
 */

#include "res_font.hpp"

class FontLoader : public ResMgr::cLoader<ui::Font> {
	/// Load a font from a TTF or BDF file.
	ui::Font* operator() (const fs::path& fpath) const override {
		ui::Font* theFont = new ui::Font;
		if(theFont->loadFromFile(fpath.string())) return theFont;
		delete theFont;
		throw ResMgr::xError(ResMgr::ERR_LOAD, "Failed to find font: " + fpath.string());
	}

	ResourceList expand(const std::string& name) const override {
		return {name + ".ttf", name + ".bdf"};
	}

	std::string typeName() const override {
		return "font";
	}
};

// We'll allow all fonts to be loaded simultaneously (and leave some leeway in case a few more fonts are added)
static FontLoader loader;
ResMgr::cPool<ui::Font> ResMgr::fonts(loader, 10);
