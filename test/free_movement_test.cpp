#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <iterator>
#include <vector>

#include "engine/displacement.hpp"
#include "free_movement.h"
#include "game_mode.hpp"
#include "headless_mode.hpp"
#include "levels/gendung.h"
#include "lighting.h"
#include "monster.h"
#include "multi.h"
#include "options.h"
#include "player.h"

namespace devilution {
namespace {

constexpr float Step = 0.125F;

auto Blocked(std::initializer_list<Displacement> tiles)
{
	return [tiles = std::vector<Displacement>(tiles)](Displacement tile) {
		return std::find(tiles.begin(), tiles.end(), tile) == tiles.end();
	};
}

TEST(FreeMovement, StickMatchesTileDirections)
{
	struct Case {
		float x;
		float y;
		Direction direction;
	};
	const std::array<Case, 8> cases { {
		{ 1, 0, Direction::East },
		{ 1, 1, Direction::NorthEast },
		{ 0, 1, Direction::North },
		{ -1, 1, Direction::NorthWest },
		{ -1, 0, Direction::West },
		{ -1, -1, Direction::SouthWest },
		{ 0, -1, Direction::South },
		{ 1, -1, Direction::SouthEast },
	} };
	for (const Case &testCase : cases) {
		const GroundVector ground = StickToGroundDirection(testCase.x, testCase.y);
		const Displacement expected { testCase.direction };
		EXPECT_FLOAT_EQ(ground.x, static_cast<float>(expected.deltaX));
		EXPECT_FLOAT_EQ(ground.y, static_cast<float>(expected.deltaY));
		EXPECT_EQ(GetFacing(ground, Opposite(testCase.direction)), testCase.direction);
	}
}

TEST(FreeMovement, FacingDoesNotFlickerBetweenDirections)
{
	// Slightly past the middle between SouthEast (1, 0) and South (1, 1)
	const GroundVector direction { 1, std::tan(24.F * 3.14159F / 180.F) };
	EXPECT_EQ(GetFacing(direction, Direction::SouthEast), Direction::SouthEast);
	EXPECT_EQ(GetFacing(direction, Direction::South), Direction::South);
	EXPECT_EQ(GetFacing(direction, Direction::North), Direction::South);
}

TEST(FreeMovement, SlidesAlongWall)
{
	const auto isPassable = Blocked({ { 1, -1 }, { 1, 0 }, { 1, 1 } });
	GroundVector offset {};
	for (int i = 0; i < 3; i++)
		offset = MoveWithCollision(offset, { Step, Step }, isPassable);
	EXPECT_FLOAT_EQ(offset.x, 0.25F);
	EXPECT_FLOAT_EQ(offset.y, 3 * Step);
}

TEST(FreeMovement, DoesNotCutCorner)
{
	const auto isPassable = Blocked({ { 1, 1 } });
	GroundVector offset {};
	for (int i = 0; i < 4; i++)
		offset = MoveWithCollision(offset, { Step, Step }, isPassable);
	EXPECT_FALSE(offset.x > 0.25F && offset.y > 0.25F);
}

TEST(FreeMovement, FindsDoorwayWhenNotAligned)
{
	const auto isPassable = Blocked({ { 1, -1 }, { 1, 1 } });
	for (const float side : { -0.5F, -0.26F, 0.26F, 0.5F }) {
		GroundVector offset { 0, side };
		int steps = 0;
		while (offset.x <= 0.5F && steps < 10) {
			offset = MoveWithCollision(offset, { Step, 0 }, isPassable);
			steps++;
		}
		EXPECT_GT(offset.x, 0.5F) << "side " << side;
		EXPECT_LE(std::fabs(offset.y), 0.25F) << "side " << side;
	}
}

TEST(FreeMovement, CanLeaveOverlappedTile)
{
	// A monster stepped onto the tile the player is leaning into
	const auto isPassable = Blocked({ { 1, 0 } });
	const GroundVector start { 0.4F, 0 };
	EXPECT_FLOAT_EQ(MoveWithCollision(start, { Step, 0 }, isPassable).x, 0.4F);
	EXPECT_FLOAT_EQ(MoveWithCollision(start, { -Step, 0 }, isPassable).x, 0.4F - Step);
	EXPECT_FLOAT_EQ(MoveWithCollision(start, { 0, Step }, isPassable).y, Step);
}

class FreeMovementPlayerTest : public ::testing::Test {
protected:
	void SetUp() override
	{
		savedHeadlessMode_ = HeadlessMode;
		savedLevelType_ = leveltype;
		savedProcessPlayers_ = gbProcessPlayers;
		savedIsMultiplayer_ = gbIsMultiplayer;
		savedRunInTown_ = sgGameInitInfo.bRunInTown;
		std::copy(std::begin(SOLData), std::end(SOLData), savedTileProperties_.begin());
		HeadlessMode = true;
		gbIsMultiplayer = false;
		gbProcessPlayers = true;
		leveltype = DTYPE_TOWN;
		sgGameInitInfo.bRunInTown = 0;
		std::fill(std::begin(SOLData), std::end(SOLData), TileProperties::None);
		GetOptions().Hacks.freeMovement.SetValue(true);

		Players.resize(1);
		MyPlayer = &Players[0];
		*MyPlayer = {};
		MyPlayer->_pmode = PM_STAND;
		MyPlayer->_pHitPoints = Fixed26_6::fromInt(10);
		MyPlayer->_pNFrames = 10;
		MyPlayer->_pWFrames = 8;
		MyPlayer->lightId = NO_LIGHT;
		MyPlayer->position.tile = MyPlayer->position.future = MyPlayer->position.old = { 50, 50 };
		MyPlayer->occupyTile(MyPlayer->position.tile, false);
		ResetFreeMovement();
	}

	void TearDown() override
	{
		dPlayer[MyPlayer->position.tile.x][MyPlayer->position.tile.y] = 0;
		dPiece[51][50] = 0;
		ResetFreeMovement();
		GetOptions().Hacks.freeMovement.SetValue(false);
		GetOptions().Gameplay.runOutsideCombat.SetValue(false);
		std::copy(savedTileProperties_.begin(), savedTileProperties_.end(), std::begin(SOLData));
		sgGameInitInfo.bRunInTown = savedRunInTown_;
		gbIsMultiplayer = savedIsMultiplayer_;
		gbProcessPlayers = savedProcessPlayers_;
		leveltype = savedLevelType_;
		HeadlessMode = savedHeadlessMode_;
	}

	static void Tick(bool stickRight)
	{
		MyPlayer->AnimInfo.processAnimation();
		if (stickRight)
			RequestFreeMovement(1, -1);
		ProcessFreeMovement(*MyPlayer);
	}

	static void EnterDungeon()
	{
		leveltype = DTYPE_CATHEDRAL;
		InitLighting();
		MyPlayer->lightId = AddLight(MyPlayer->position.tile, 10);
		ASSERT_NE(MyPlayer->lightId, NO_LIGHT);
	}

private:
	bool savedHeadlessMode_ = false;
	bool savedIsMultiplayer_ = false;
	uint8_t savedRunInTown_ = 0;
	std::array<TileProperties, MAXTILES> savedTileProperties_ {};
	bool savedProcessPlayers_ = false;
	dungeon_type savedLevelType_ = DTYPE_TOWN;
};

TEST_F(FreeMovementPlayerTest, WalksAtTileSpeedAndStopsAnywhere)
{
	// 1.25 tiles to the south east
	for (int i = 0; i < 10; i++)
		Tick(true);
	EXPECT_TRUE(IsFreeWalking(*MyPlayer));
	EXPECT_EQ(MyPlayer->getGraphic(), player_graphic::Walk);
	Tick(false);

	EXPECT_FALSE(IsFreeWalking(*MyPlayer));
	EXPECT_EQ(MyPlayer->getGraphic(), player_graphic::Stand);
	EXPECT_EQ(MyPlayer->_pdir, Direction::SouthEast);
	EXPECT_EQ(MyPlayer->position.tile, WorldTilePosition(51, 50));
	EXPECT_EQ(MyPlayer->position.future, WorldTilePosition(51, 50));
	EXPECT_EQ(dPlayer[50][50], 0);
	EXPECT_EQ(dPlayer[51][50], 1);
	EXPECT_EQ(GetFreeMovementOffset(*MyPlayer), Displacement(8, 4));
}

TEST_F(FreeMovementPlayerTest, OffsetIsDroppedWhenPlayerIsMovedElsewhere)
{
	Tick(true);
	Tick(true);
	Tick(false);
	EXPECT_NE(GetFreeMovementOffset(*MyPlayer), Displacement(0, 0));

	dPlayer[50][50] = 0;
	MyPlayer->position.tile = MyPlayer->position.future = { 60, 60 };
	EXPECT_EQ(GetFreeMovementOffset(*MyPlayer), Displacement(0, 0));
	Tick(false);
	EXPECT_EQ(GetFreeMovementOffset(*MyPlayer), Displacement(0, 0));
}

TEST_F(FreeMovementPlayerTest, RunsInTown)
{
	sgGameInitInfo.bRunInTown = 1;
	for (int i = 0; i < 8; i++)
		Tick(true);
	Tick(false);
	EXPECT_EQ(MyPlayer->position.tile, WorldTilePosition(52, 50));
	EXPECT_EQ(GetFreeMovementOffset(*MyPlayer), Displacement(0, 0));
}

TEST_F(FreeMovementPlayerTest, RunsOutsideCombat)
{
	EnterDungeon();
	ActiveMonsterCount = 0;
	GetOptions().Gameplay.runOutsideCombat.SetValue(true);

	for (int i = 0; i < 12; i++)
		Tick(true);
	EXPECT_EQ(MyPlayer->position.tile, WorldTilePosition(52, 50));
	EXPECT_EQ(GetFreeMovementLightOffset(*MyPlayer), WorldTileDisplacement(0, 0));

	NotifyPlayerMonsterCombat(*MyPlayer);
	for (int i = 0; i < 16; i++)
		Tick(true);
	EXPECT_EQ(MyPlayer->position.tile, WorldTilePosition(54, 50));
	EXPECT_EQ(GetFreeMovementLightOffset(*MyPlayer), WorldTileDisplacement(0, 0));

	// The walk animation must not keep the timing of the run
	for (int i = 0; i < 8; i++) {
		Tick(true);
		EXPECT_EQ(MyPlayer->AnimInfo.getFrameToUseForRendering(), MyPlayer->AnimInfo.currentFrame);
	}
}

TEST_F(FreeMovementPlayerTest, StopsAtWall)
{
	SOLData[1] = TileProperties::Solid;
	dPiece[51][50] = 1;
	for (int i = 0; i < 6; i++)
		Tick(true);
	EXPECT_FALSE(IsFreeWalking(*MyPlayer));
	EXPECT_EQ(MyPlayer->getGraphic(), player_graphic::Stand);
	EXPECT_EQ(MyPlayer->_pdir, Direction::SouthEast);
	EXPECT_EQ(MyPlayer->position.tile, WorldTilePosition(50, 50));
	EXPECT_EQ(GetFreeMovementOffset(*MyPlayer), Displacement(8, 4));
}

TEST_F(FreeMovementPlayerTest, IsDrawnWithOverlappedTile)
{
	for (int i = 0; i < 3; i++)
		Tick(true);
	Tick(false);
	EXPECT_EQ(GetFreeMovementDrawShift(*MyPlayer), Displacement(1, 0));

	MyPlayer->_pmode = PM_WALK_SOUTHWARDS;
	EXPECT_EQ(GetFreeMovementDrawShift(*MyPlayer), Displacement(0, 0));
}

TEST_F(FreeMovementPlayerTest, LightFollowsPlayerAndStaysAfterAction)
{
	EnterDungeon();
	for (int i = 0; i < 3; i++)
		Tick(true);
	Tick(false);
	const DisplacementOf<int8_t> expected { 3, 0 };
	EXPECT_EQ(Lights[MyPlayer->lightId].position.offset, expected);

	StartStand(*MyPlayer, Direction::North);
	EXPECT_EQ(Lights[MyPlayer->lightId].position.offset, expected);
}

TEST_F(FreeMovementPlayerTest, TileBasedWalkEndsAtCentreOfTile)
{
	for (int i = 0; i < 3; i++)
		Tick(true);
	Tick(false);

	NewPlrAnim(*MyPlayer, player_graphic::Walk, Direction::SouthEast);
	MyPlayer->_pmode = PM_WALK_SOUTHWARDS;
	int lastOffset = 3;
	while (!MyPlayer->AnimInfo.isLastFrame()) {
		Tick(false);
		const int offset = GetFreeMovementLightOffset(*MyPlayer).deltaX;
		EXPECT_LE(offset, lastOffset);
		lastOffset = offset;
	}
	EXPECT_EQ(lastOffset, 0);
}

TEST_F(FreeMovementPlayerTest, DisablingOptionRestoresTileBasedPosition)
{
	EnterDungeon();
	for (int i = 0; i < 3; i++)
		Tick(true);
	EXPECT_TRUE(IsFreeWalking(*MyPlayer));

	GetOptions().Hacks.freeMovement.SetValue(false);
	Tick(true);
	EXPECT_FALSE(IsFreeWalking(*MyPlayer));
	EXPECT_EQ(MyPlayer->getGraphic(), player_graphic::Stand);
	EXPECT_EQ(GetFreeMovementOffset(*MyPlayer), Displacement(0, 0));
	EXPECT_EQ(Lights[MyPlayer->lightId].position.offset, DisplacementOf<int8_t>(0, 0));

	Tick(true);
	EXPECT_FALSE(IsFreeWalking(*MyPlayer));
	EXPECT_EQ(GetFreeMovementOffset(*MyPlayer), Displacement(0, 0));
}

} // namespace
} // namespace devilution
