//
//  shop.hpp
//  BoE
//
//  Created by Celtic Minstrel on 14-12-26.
//
//

#ifndef BoE_DATA_SHOP_HPP
#define BoE_DATA_SHOP_HPP

#include <array>
#include <string>
#include <iosfwd>
#include "item.hpp"
#include "dialogxml/widgets/pictypes.hpp" // for pic_num_t

enum class eShopType {NORMAL, ALLOW_DEAD, RANDOM};

enum class eShopPrompt {SHOPPING, HEALING, MAGE, PRIEST, SPELLS, ALCHEMY, TRAINING};

enum class eShopItemType {
	EMPTY,
	// These ones must have these numbers in order for old scenarios to be ported correctly
	ITEM = 1,
	MAGE_SPELL = 2,
	PRIEST_SPELL = 3,
	ALCHEMY = 4,
	SKILL,
	TREASURE,
	CLASS,
	OPT_ITEM,
	CALL_SPECIAL,
	// All non-healing types must be above here and all healing types below, with HEAL_WOUNDS kept first
	HEAL_WOUNDS,
	CURE_POISON,
	CURE_DISEASE,
	CURE_ACID,
	CURE_PARALYSIS,
	REMOVE_CURSE,
	DESTONE,
	RAISE_DEAD,
	RESURRECT,
	CURE_DUMBFOUNDING,
};

struct cShopItem {
	eShopItemType type = eShopItemType::EMPTY;
	size_t quantity, index;
	cItem item{ITEM_SHOP};
	int getCost(int adj) const;

	// For detecting actual changes to shops in the scenario editor
	bool operator==(const cShopItem& other);
	bool operator!=(const cShopItem& other) { return !(*this == other); }
};

enum eShopPreset {SHOP_HEALING, SHOP_JUNK};

/// Skill-level and shop-cost tables in effect. Level-indexed rather than
/// per-item, so they are plain lists rebuilt from the active ruleset.
extern std::vector<short> skill_bonus;
extern std::vector<short> shop_cost_mult;

/// The engine's built-in versions of those tables (BoE's), for defaults/oracle.
const std::vector<short>& builtin_skill_bonus();
const std::vector<short>& builtin_shop_cost_mult();

/// Rebuild the level-indexed tables from a ruleset.
void rebuild_level_tables(const class cRuleset& ruleset);

/// Skill advancement values in effect, from the active ruleset. The first lookup
/// loads games/boe/ruleset.xml; there are no code copies of these numbers.
short skill_point_cost(eSkill skill);
short skill_gold_cost(eSkill skill);
short skill_max_level(eSkill skill);

/// Replace the advancement tables from a ruleset (called when it changes).
void rebuild_skill_tables(const class cRuleset& ruleset);

class cShop {
	std::vector<cShopItem> items;
	int cost_adj;
	std::string name;
	eShopType type;
	eShopPrompt prompt;
	pic_num_t face;
	size_t firstEmpty() const;
public:
	static const size_t INFINITE_AMOUNT = 0;
	cShop();
	cShop(eShopType type, eShopPrompt prompt, pic_num_t pic, int adj, std::string name);
	explicit cShop(std::string name);
	explicit cShop(eShopPreset preset);
	void addItem(size_t i, cItem item, size_t quantity, int chance = 100);
	void addSpecial(std::string name, std::string descr, pic_num_t pic, int node, int cost, int quantity);
	void addSpecial(eShopItemType type, int n = 0);
	template<typename Iter> void addItems(size_t start, Iter begin, Iter end, size_t quantity) {
		while(begin != end) addItem(start++, *begin++, quantity);
	}
	void replaceItem(size_t i, cShopItem newItem);
	void replaceSpecial(size_t i, eShopItemType type, int n = 0);
	void refreshItems(std::vector<cItem>& fromList);
	size_t size() const;
	size_t num_items() const;
	cShopItem getItem(size_t i) const;
	eShopType getType() const;
	int getCostAdjust() const;
	std::string getName() const;
	pic_num_t getFace() const;
	eShopPrompt getPrompt() const;
	void setCostAdjust(int adj);
	void setName(std::string name);
	void setType(eShopType t);
	void setFace(pic_num_t pic);
	void setPrompt(eShopPrompt p);
	void takeOne(size_t i);
	void clearItem(size_t i);
	void clear();

	// For detecting actual changes to shops in the scenario editor
	bool operator==(const cShop& other);
	bool operator!=(const cShop& other) { return !(*this == other); }
};

std::istream& operator>>(std::istream& in, eShopType& type);
std::ostream& operator<<(std::ostream& out, eShopType type);
std::istream& operator>>(std::istream& in, eShopPrompt& type);
std::ostream& operator<<(std::ostream& out, eShopPrompt type);

#endif
