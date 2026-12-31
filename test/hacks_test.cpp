#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <iterator>

#include "engine/assets.hpp"
#include "engine/random.hpp"
#include "game_mode.hpp"
#include "hack_options.hpp"
#include "items.h"
#include "levels/gendung.h"
#include "lighting.h"
#include "missiles.h"
#include "monster.h"
#include "player.h"
#include "stores.h"
#include "tables/itemdat.h"
#include "tables/misdat.h"
#include "tables/monstdat.h"
#include "tables/playerdat.hpp"
#include "tables/spelldat.h"

namespace devilution {
namespace {

constexpr Point PlayerPosition { 50, 50 };

class HacksTest : public ::testing::Test {
protected:
	static void SetUpTestSuite()
	{
		LoadCoreArchives();
		LoadGameArchives();
		missingMpqAssets_ = !HaveMainData();
		if (missingMpqAssets_)
			return;
		LoadPlayerDataFiles();
		LoadMonsterData();
		LoadMissileData();
		LoadItemData();
		LoadSpellData();
	}

	void SetUp() override
	{
		if (missingMpqAssets_)
			GTEST_SKIP() << "MPQ assets (spawn.mpq or DIABDAT.MPQ) not found - skipping test suite";

		std::copy(std::begin(SOLData), std::end(SOLData), savedTileProperties_.begin());
		std::fill(std::begin(SOLData), std::end(SOLData), TileProperties::None);
		FillMap(dFlags, DungeonFlag::Visible);
		FillMap(dTransVal, 1);

		gbIsMultiplayer = false;
		gbIsHellfire = false;
		leveltype = DTYPE_CATHEDRAL;
		currlevel = 5;

		Players.clear();
		Players.resize(1);
		MyPlayerId = 0;
		MyPlayer = &Players[0];
		CreatePlayer(*MyPlayer, HeroClass::Warrior);
		MyPlayer->plractive = true;
		MyPlayer->setLevel(currlevel);
		MyPlayer->_pmode = PM_STAND;
		MyPlayer->lightId = NO_LIGHT;
		MyPlayer->position.tile = MyPlayer->position.future = MyPlayer->position.old = MyPlayer->position.last = PlayerPosition;
		MyPlayer->occupyTile(PlayerPosition, false);

		PremiumItems.clear();
		PremiumItemLevel = 1;
		SetRndSeed(75357);
	}

	void TearDown() override
	{
		if (missingMpqAssets_)
			return;

		UseVanillaHackOptions();
		Missiles.clear();
		ActiveMonsterCount = 0;
		Monsters[0] = {};
		InitLevelMonsters();
		PremiumItems.clear();
		FillMap(dMonster, 0);
		FillMap(dPlayer, 0);
		FillMap(dFlags, DungeonFlag::None);
		FillMap(dTransVal, 0);
		gbIsHellfire = false;
		leveltype = DTYPE_TOWN;
		currlevel = 0;
		std::copy(savedTileProperties_.begin(), savedTileProperties_.end(), std::begin(SOLData));
	}

	template <typename Map, typename T>
	static void FillMap(Map &map, T value)
	{
		for (auto &column : map)
			std::fill(std::begin(column), std::end(column), value);
	}

	static Monster &SpawnMonster(_monster_id type, Point position)
	{
		InitLevelMonsters();
		const size_t typeIndex = *AddMonsterType(type, PLACE_SCATTER);
		ActiveMonsterCount = 0;
		for (unsigned i = 0; i < MaxMonsters; i++)
			ActiveMonsters[i] = i;
		return *AddMonster(position, Direction::South, typeIndex, true);
	}

private:
	static inline bool missingMpqAssets_ = false;
	std::array<TileProperties, MAXTILES> savedTileProperties_ {};
};

TEST_F(HacksTest, VisibleStealthMonsterApproachesWhenEscapeIsPrevented)
{
	GetOptions().Hacks.preventMonsterEscape.SetValue(true);
	Monster &monster = SpawnMonster(MT_SNEAK, PlayerPosition + Displacement { 8, 0 });
	monster.flags &= ~MFLAG_HIDDEN;

	for (int tick = 0; tick < 1200 && monster.position.tile.WalkingDistance(PlayerPosition) > 1; tick++) {
		ProcessMonsters();
		ASSERT_EQ(monster.flags & MFLAG_HIDDEN, 0);
	}

	EXPECT_EQ(monster.position.tile.WalkingDistance(PlayerPosition), 1);
}

TEST_F(HacksTest, WoundedCounselorKeepsAttackingWhenEscapeIsPrevented)
{
	GetOptions().Hacks.preventMonsterEscape.SetValue(true);
	const Point position = PlayerPosition + Displacement { 1, 0 };
	Monster &monster = SpawnMonster(MT_COUNSLR, position);

	bool attacked = false;
	for (int tick = 0; tick < 1200 && !attacked; tick++) {
		monster.hitPoints = monster.maxHitPoints / 4;
		ProcessMonsters();
		ASSERT_NE(monster.mode, MonsterMode::FadeIn);
		attacked = monster.mode == MonsterMode::RangedAttack;
	}

	EXPECT_TRUE(attacked);
	EXPECT_EQ(monster.position.tile, position);
}

TEST_F(HacksTest, OilsKeepNegativeBonuses)
{
	Item weapon {};
	weapon._iClass = ICLASS_WEAPON;
	weapon._itype = ItemType::Sword;
	weapon._iPLToHit = -30;
	MyPlayer->_pOilType = IMISC_OILACC;
	ASSERT_TRUE(ApplyOilToItem(weapon, *MyPlayer));
	EXPECT_GT(weapon._iPLToHit, -30);
	EXPECT_LE(weapon._iPLToHit, -28);

	weapon._iPLToHit = 99;
	MyPlayer->_pOilType = IMISC_OILMAST;
	ASSERT_TRUE(ApplyOilToItem(weapon, *MyPlayer));
	EXPECT_EQ(weapon._iPLToHit, 100);

	Item armor {};
	armor._iClass = ICLASS_ARMOR;
	armor._itype = ItemType::LightArmor;
	armor._iAC = -10;
	MyPlayer->_pOilType = IMISC_OILHARD;
	ASSERT_TRUE(ApplyOilToItem(armor, *MyPlayer));
	EXPECT_GT(armor._iAC, -10);
	EXPECT_LE(armor._iAC, -8);
}

TEST_F(HacksTest, ImpossibleGriswoldFiltersStillGenerateItems)
{
	MyPlayer->setCharacterLevel(5);
	for (const bool hellfire : { false, true }) {
		gbIsHellfire = hellfire;
		PremiumItems.clear();
		PremiumItemLevel = 1;
		GetOptions().Hacks.griswoldItemValueMin.SetValue(100000);
		SpawnPremium(*MyPlayer);
		ASSERT_EQ(PremiumItems.size(), 6);
		for (const Item &item : PremiumItems)
			EXPECT_FALSE(item.isEmpty());
	}
}

TEST_F(HacksTest, GriswoldItemTypeFilter)
{
	MyPlayer->setCharacterLevel(25);
	GetOptions().Hacks.griswoldItemType.SetValue(ItemType::Shield);
	SpawnPremium(*MyPlayer);
	ASSERT_EQ(PremiumItems.size(), 6);
	for (const Item &item : PremiumItems)
		EXPECT_EQ(item._itype, ItemType::Shield);
}

TEST_F(HacksTest, GoldMultiplierAppliesToBeltItems)
{
	GetOptions().Hacks.goldMultiplier.SetValue(5);
	for (Item &item : MyPlayer->InvList)
		item.clear();
	MyPlayer->_pNumInv = 0;
	for (Item &item : MyPlayer->SpdList)
		item.clear();
	InitializeItem(MyPlayer->SpdList[0], IDI_FULLMANA);
	const int value = MyPlayer->SpdList[0]._ivalue;
	ASSERT_GE(value, 4);

	StartStore(TalkID::WitchSell);

	ASSERT_EQ(CurrentItemIndex, 1);
	EXPECT_EQ(PlayerItems[0]._ivalue, value / 4 * 5);
	ActiveStore = TalkID::None;
}

} // namespace
} // namespace devilution
