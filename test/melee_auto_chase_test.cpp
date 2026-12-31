#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <iterator>

#include "controls/control_mode.hpp"
#include "controls/controller_motion.h"
#include "controls/plrctrls.h"
#include "cursor.h"
#include "diablo.h"
#include "engine/assets.hpp"
#include "free_movement.h"
#include "game_mode.hpp"
#include "items.h"
#include "levels/gendung.h"
#include "lighting.h"
#include "monster.h"
#include "msg.h"
#include "multi.h"
#include "options.h"
#include "player.h"
#include "storm/storm_net.hpp"
#include "tables/playerdat.hpp"
#include "track.h"
#include "utils/utf8.hpp"

namespace devilution {
namespace {

constexpr Point PlayerPosition { 50, 50 };

class MeleeAutoChaseTest : public ::testing::Test {
protected:
	static void SetUpTestSuite()
	{
		LoadCoreArchives();
		LoadPlayerDataFiles();
	}

	void SetUp() override
	{
		std::copy(std::begin(SOLData), std::end(SOLData), savedTileProperties_.begin());
		std::fill(std::begin(SOLData), std::end(SOLData), TileProperties::None);
		savedLevelType_ = leveltype;
		savedCurrLevel_ = currlevel;
		savedControlMode_ = ControlMode;
		savedCursor_ = pcurs;

		SNetInitializeProvider(SELCONN_LOOPBACK, &sgGameInitInfo);
		gbIsMultiplayer = false;
		gbBufferMsgs = 0;
		leveltype = DTYPE_CATHEDRAL;
		currlevel = 1;
		ControlMode = ControlTypes::Gamepad;
		pcurs = CURSOR_HAND;
		GetOptions().Hacks.noMeleeAutoChase.SetValue(true);

		Players.clear();
		Players.resize(1);
		MyPlayerId = 0;
		MyPlayer = &Players[0];
		CopyUtf8(MyPlayer->_pName, "Test", sizeof(MyPlayer->_pName));
		MyPlayer->plractive = true;
		MyPlayer->setLevel(currlevel);
		MyPlayer->_pmode = PM_STAND;
		MyPlayer->_pHitPoints = Fixed26_6::fromInt(10);
		MyPlayer->_pdir = Direction::North;
		MyPlayer->lightId = NO_LIGHT;
		MyPlayer->_pRSpell = SpellID::Invalid;
		MyPlayer->position.tile = MyPlayer->position.future = MyPlayer->position.old = PlayerPosition;
		MyPlayer->occupyTile(PlayerPosition, false);
		ClrPlrPath(*MyPlayer);
		MyPlayer->destAction = ACTION_NONE;

		ActiveMonsterCount = 1;
		ActiveMonsters[0] = 0;
		Monsters[0] = {};
		Monsters[0].hitPoints = Fixed26_6::fromInt(10);
		Monsters[0].goal = MonsterGoal::Normal;
	}

	void TearDown() override
	{
		RemoveMonster();
		Monsters[0] = {};
		ActiveMonsterCount = 0;
		dPlayer[PlayerPosition.x][PlayerPosition.y] = 0;
		dItem[Items[0].position.x][Items[0].position.y] = 0;
		Items[0] = {};
		pcursitem = -1;
		pcursmonst = -1;
		cursPosition = { -1, -1 };
		ControllerActionHeld = GameActionType_NONE;
		LastPlayerAction = PlayerActionType::None;
		StandToggle = false;
		leftStickX = leftStickY = 0;
		GetOptions().Hacks.noMeleeAutoChase.SetValue(false);
		GetOptions().Hacks.freeMovement.SetValue(false);
		ResetFreeMovement();
		pcurs = savedCursor_;
		ControlMode = savedControlMode_;
		currlevel = savedCurrLevel_;
		leveltype = savedLevelType_;
		std::copy(savedTileProperties_.begin(), savedTileProperties_.end(), std::begin(SOLData));
	}

	static void RemoveMonster()
	{
		const Point position = Monsters[0].position.tile;
		dMonster[position.x][position.y] = 0;
		dFlags[position.x][position.y] &= ~DungeonFlag::Lit;
	}

	static void PlaceMonster(Point position)
	{
		RemoveMonster();
		Monsters[0].position.tile = Monsters[0].position.future = Monsters[0].position.old = position;
		dMonster[position.x][position.y] = 1;
		dFlags[position.x][position.y] |= DungeonFlag::Lit;
	}

	static void Press()
	{
		ClearLastSentPlayerCmd();
		plrctrls_after_check_curs_move();
		ControllerActionHeld = GameActionType_PRIMARY_ACTION;
		LastPlayerAction = PlayerActionType::None;
		PerformPrimaryAction();
		ProcessGameMessagePackets();
	}

	static void PressSecondary()
	{
		MyPlayer->destAction = ACTION_NONE;
		ClearLastSentPlayerCmd();
		ControllerActionHeld = GameActionType_SECONDARY_ACTION;
		LastPlayerAction = PlayerActionType::None;
		PerformSecondaryAction();
		ProcessGameMessagePackets();
	}

	static void PlaceItem(Point position)
	{
		Items[0] = {};
		Items[0]._itype = ItemType::Misc;
		Items[0].position = position;
		Items[0].selectionRegion = SelectionRegion::Bottom;
		dItem[position.x][position.y] = 1;
	}

	/** Completes the current action and runs another game tick with the button held. */
	static void Hold()
	{
		MyPlayer->destAction = ACTION_NONE;
		ClearLastSentPlayerCmd();
		plrctrls_after_check_curs_move();
		RepeatPlayerAction();
		ProcessGameMessagePackets();
	}

	static void ExpectAttackWithoutWalking(Point target)
	{
		EXPECT_EQ(MyPlayer->destAction, ACTION_ATTACK);
		EXPECT_EQ(Point(MyPlayer->destParam1, MyPlayer->destParam2), target);
		EXPECT_EQ(MyPlayer->walkpath[0], WALK_NONE);
	}

private:
	std::array<TileProperties, MAXTILES> savedTileProperties_ {};
	dungeon_type savedLevelType_ = DTYPE_TOWN;
	uint8_t savedCurrLevel_ = 0;
	ControlTypes savedControlMode_ = ControlTypes::None;
	int savedCursor_ = CURSOR_NONE;
};

TEST_F(MeleeAutoChaseTest, WalksToDistantMonsterWhenDisabled)
{
	GetOptions().Hacks.noMeleeAutoChase.SetValue(false);
	PlaceMonster(PlayerPosition + Displacement { 3, 0 });
	Press();
	EXPECT_EQ(MyPlayer->destAction, ACTION_ATTACKMON);
	EXPECT_NE(MyPlayer->walkpath[0], WALK_NONE);
}

TEST_F(MeleeAutoChaseTest, HoldingAttackOnlyHitsMonstersInReach)
{
	PlaceMonster(PlayerPosition + Displacement { 2, 0 });
	Press();
	ASSERT_EQ(pcursmonst, 0);
	ExpectAttackWithoutWalking(PlayerPosition + Direction::North);

	PlaceMonster(PlayerPosition + Displacement { 1, 0 });
	Hold();
	ExpectAttackWithoutWalking(PlayerPosition + Displacement { 1, 0 });

	PlaceMonster(PlayerPosition + Displacement { 2, 0 });
	Hold();
	ExpectAttackWithoutWalking(PlayerPosition + Direction::North);
}

TEST_F(MeleeAutoChaseTest, CanWalkToNextMonsterWhileHoldingAttack)
{
	PlaceMonster(PlayerPosition + Displacement { 3, 0 });
	Press();
	leftStickX = 1;
	Hold();
	EXPECT_EQ(MyPlayer->destAction, ACTION_NONE);

	PlaceMonster(PlayerPosition + Displacement { 1, 0 });
	Hold();
	ExpectAttackWithoutWalking(PlayerPosition + Displacement { 1, 0 });
}

TEST_F(MeleeAutoChaseTest, StandGroundDoesNotTurnToDistantMonster)
{
	StandToggle = true;
	PlaceMonster(PlayerPosition + Displacement { 3, 0 });
	Press();
	ExpectAttackWithoutWalking(PlayerPosition + Direction::North);
	Hold();
	ExpectAttackWithoutWalking(PlayerPosition + Direction::North);

	GetOptions().Hacks.noMeleeAutoChase.SetValue(false);
	Hold();
	ExpectAttackWithoutWalking(PlayerPosition + Displacement { 3, 0 });
}

TEST_F(MeleeAutoChaseTest, RangedWeaponStillAttacksDistantMonster)
{
	MyPlayer->_pgfxnum = static_cast<uint8_t>(PlayerWeaponGraphic::Bow);
	PlaceMonster(PlayerPosition + Displacement { 3, 0 });
	Press();
	EXPECT_EQ(MyPlayer->destAction, ACTION_RATTACKMON);
}

TEST_F(MeleeAutoChaseTest, PicksUpItemWhileHoldingAttack)
{
	PlaceItem(PlayerPosition + Displacement { 1, 0 });
	Press();
	leftStickX = 1;
	Hold();
	PressSecondary();
	EXPECT_EQ(MyPlayer->destAction, ACTION_PICKUPAITEM);
}

TEST_F(MeleeAutoChaseTest, WalkingDoesNotCancelPickupDuringSwing)
{
	for (const bool freeMovement : { false, true }) {
		GetOptions().Hacks.freeMovement.SetValue(freeMovement);
		PlaceItem(PlayerPosition + Displacement { 1, 0 });
		Press();
		MyPlayer->_pmode = PM_ATTACK;
		leftStickX = 1;
		PressSecondary();
		plrctrls_after_game_logic();
		ProcessGameMessagePackets();
		EXPECT_EQ(MyPlayer->destAction, ACTION_PICKUPAITEM) << "free movement " << freeMovement;
		MyPlayer->_pmode = PM_STAND;
		leftStickX = 0;
	}
}

} // namespace
} // namespace devilution
