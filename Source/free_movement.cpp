/**
 * @file free_movement.cpp
 *
 * Implementation of movement that isn't bound to the centre of tiles.
 */
#include "free_movement.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>

#include "engine/animationinfo.h"
#include "engine/point.hpp"
#include "engine/render/scrollrt.h"
#include "game_mode.hpp"
#include "levels/gendung.h"
#include "lighting.h"
#include "nthread.h"
#include "options.h"
#include "player.h"
#include "qol/autopickup.h"

namespace devilution {

namespace {

/** Half the size of the area on the ground that is occupied by the player. */
constexpr float PlayerHalfSize = 0.25F;
/** The player overlaps the neighbouring tile if the offset is larger than this. */
constexpr float OverlapLimit = 0.5F - PlayerHalfSize;
/** Movement below this fraction of a full step is treated as being blocked. */
constexpr float MinimumStepFraction = 0.15F;
/** Speed limit for modified walk animations, the collision check and the margin of the view need steps well below a full tile. */
constexpr int MinimumTicksPerTile = 4;

struct FreeMovementState {
	/** The tile the offsets are relative to. They are void if the player was moved elsewhere by other means. */
	WorldTilePosition tile {};
	/** Offset at the last game tick. */
	GroundVector previous {};
	/** Offset at the next game tick. */
	GroundVector current {};
	bool isWalking = false;
	/** Frames that are skipped in the current walk animation, more if the player is running. */
	int8_t skippedFrames = 0;
	std::optional<GroundVector> request;
};

FreeMovementState State;

float LongerAxis(GroundVector vector)
{
	return std::max(std::fabs(vector.x), std::fabs(vector.y));
}

float DotProduct(GroundVector a, GroundVector b)
{
	return (a.x * b.x) + (a.y * b.y);
}

/**
 * @brief Moves along one axis
 * @param position Offset on the axis to move along
 * @param side Offset on the other axis
 * @param step Movement along the axis
 * @param sideStep Wanted movement along the other axis
 * @param isPassable Checks a tile, given by the distance along the axis and along the other axis
 */
void MoveAlongAxis(float &position, float &side, float step, float sideStep, tl::function_ref<bool(int, int)> isPassable)
{
	if (step == 0)
		return;

	const int direction = step > 0 ? 1 : -1;
	const float target = position + step;
	if (target * direction <= OverlapLimit) {
		position = target;
		return;
	}

	int overlappedSide = 0;
	if (std::fabs(side) > OverlapLimit)
		overlappedSide = side > 0 ? 1 : -1;

	const bool isAheadPassable = isPassable(direction, 0);
	if (isAheadPassable && (overlappedSide == 0 || isPassable(direction, overlappedSide))) {
		position = target;
		return;
	}

	// A monster can step next to the player, so the player might already be beyond the limit. Never push the player back.
	const float limit = std::max(OverlapLimit, position * direction);
	float unusedStep = std::min((target * direction) - limit, std::fabs(step));
	position = limit * direction;

	// Only a corner is in the way: go around it, otherwise it's hard to get through doors.
	const bool wantsOtherWay = sideStep * overlappedSide >= std::fabs(step) / 2;
	if (!isAheadPassable || wantsOtherWay)
		return;
	const float distanceToClear = std::fabs(side) - OverlapLimit;
	if (unusedStep < distanceToClear) {
		side -= unusedStep * overlappedSide;
		return;
	}
	side = OverlapLimit * overlappedSide;
	unusedStep -= distanceToClear;
	position += unusedStep * direction;
}

bool IsLocalPlayer(const Player &player)
{
	return &player == MyPlayer;
}

bool HasValidOffset(const Player &player)
{
	return IsLocalPlayer(player) && State.tile == player.position.tile;
}

/** @brief Offset for the current frame, between the ones of the last and the next game tick. */
GroundVector GetInterpolatedOffset(const Player &player)
{
	if (!HasValidOffset(player))
		return {};
	const float progress = static_cast<float>(ProgressToNextGameTick) / AnimationInfo::baseValueFraction;
	return {
		State.previous.x + ((State.current.x - State.previous.x) * progress),
		State.previous.y + ((State.current.y - State.previous.y) * progress),
	};
}

void UpdateLightOffset(const Player &player)
{
	if (leveltype != DTYPE_TOWN)
		ChangeLightOffset(player.lightId, GetFreeMovementLightOffset(player));
}

void MoveToCentreOfTile(Player &player)
{
	StopFreeWalking(player);
	State.tile = player.position.tile;
	State.previous = {};
	State.current = {};
	UpdateLightOffset(player);
}

int GetNeighbour(float offset)
{
	if (offset > 0.5F)
		return 1;
	if (offset < -0.5F)
		return -1;
	return 0;
}

/** @brief Moves the player to the neighbouring tile if the offset crossed the edge of the current one. */
void EnterNeighbouringTile(Player &player)
{
	const Displacement neighbour { GetNeighbour(State.current.x), GetNeighbour(State.current.y) };
	if (neighbour == Displacement { 0, 0 })
		return;

	dPlayer[player.position.tile.x][player.position.tile.y] = 0;
	player.position.tile += neighbour;
	player.position.future = player.position.tile;
	player.occupyTile(player.position.tile, false);
	SetPlayerOld(player);
	ViewPosition = player.position.tile;
	if (leveltype != DTYPE_TOWN) {
		ChangeLightXY(player.lightId, player.position.tile);
		ChangeVisionXY(player.getId(), player.position.tile);
	}

	State.tile = player.position.tile;
	for (GroundVector *offset : { &State.previous, &State.current }) {
		offset->x -= static_cast<float>(neighbour.deltaX);
		offset->y -= static_cast<float>(neighbour.deltaY);
	}

	AutoPickup(player);
}

void ContinueWalkAnimation(Player &player, Direction facing, int8_t skippedFrames)
{
	// The timing of the animation depends on the skipped frames, so start a new one if the speed changed
	const bool hasSpeedChanged = player.AnimInfo.currentFrame == 0 && State.skippedFrames != skippedFrames;
	if (!State.isWalking || player.AnimInfo.currentFrame < skippedFrames || hasSpeedChanged) {
		State.isWalking = true;
		State.skippedFrames = skippedFrames;
		player._pdir = facing;
		NewPlrAnim(player, player_graphic::Walk, facing, AnimationDistributionFlags::None, skippedFrames);
	} else if (player._pdir != facing) {
		player._pdir = facing;
		SyncPlrAnim(player);
	}
	PlayWalkingSound(player);
}

} // namespace

GroundVector StickToGroundDirection(float stickX, float stickY)
{
	const GroundVector direction { stickX - stickY, -stickX - stickY };
	const float length = LongerAxis(direction);
	if (length == 0)
		return {};
	return { direction.x / length, direction.y / length };
}

Direction GetFacing(GroundVector groundDirection, Direction current)
{
	constexpr float Hysteresis = 0.05F;

	const float length = std::sqrt(DotProduct(groundDirection, groundDirection));
	if (length == 0)
		return current;

	const auto similarity = [&](Direction direction) {
		const Displacement tile { direction };
		const GroundVector vector { static_cast<float>(tile.deltaX), static_cast<float>(tile.deltaY) };
		return DotProduct(groundDirection, vector) / (length * std::sqrt(DotProduct(vector, vector)));
	};

	Direction best = Direction::South;
	for (const Direction direction : { Direction::SouthWest, Direction::West, Direction::NorthWest, Direction::North, Direction::NorthEast, Direction::East, Direction::SouthEast }) {
		if (similarity(direction) > similarity(best))
			best = direction;
	}
	if (current != Direction::NoDirection && similarity(best) - similarity(current) < Hysteresis)
		return current;
	return best;
}

GroundVector MoveWithCollision(GroundVector offset, GroundVector step, tl::function_ref<bool(Displacement)> isPassable)
{
	MoveAlongAxis(offset.x, offset.y, step.x, step.y, [&](int x, int y) { return isPassable({ x, y }); });
	MoveAlongAxis(offset.y, offset.x, step.y, step.x, [&](int y, int x) { return isPassable({ x, y }); });
	return offset;
}

bool IsFreeMovementEnabled()
{
	return !gbIsMultiplayer && *GetOptions().Hacks.freeMovement;
}

bool IsFreeWalking(const Player &player)
{
	return State.isWalking && IsLocalPlayer(player) && player._pmode == PM_STAND;
}

void RequestFreeMovement(float stickX, float stickY)
{
	State.request = StickToGroundDirection(stickX, stickY);
}

void ProcessFreeMovement(Player &player)
{
	const std::optional<GroundVector> request = std::exchange(State.request, std::nullopt);

	if (!IsFreeMovementEnabled()) {
		if (State.isWalking || LongerAxis(State.previous) != 0 || LongerAxis(State.current) != 0)
			MoveToCentreOfTile(player);
		return;
	}

	if (!HasValidOffset(player))
		MoveToCentreOfTile(player);

	State.previous = State.current;

	if (player.isWalking()) {
		// Blend into the tile based movement, so that the player ends up at the centre of the next tile
		State.isWalking = false;
		const int remainingTicks = std::max(player.AnimInfo.numberOfFrames - 1 - player.AnimInfo.currentFrame, 0);
		const float remaining = static_cast<float>(remainingTicks) / static_cast<float>(remainingTicks + 1);
		State.current = { State.current.x * remaining, State.current.y * remaining };
		return;
	}

	if (!request || player._pmode != PM_STAND || player._pLvlChanging || player.hasNoLife() || !gbProcessPlayers) {
		StopFreeWalking(player);
		return;
	}

	const int8_t skippedFrames = GetSkippedWalkFrames(player, GetFacing(*request, player._pdir));
	const float stepLength = 1.F / static_cast<float>(std::max(player._pWFrames - skippedFrames, MinimumTicksPerTile));
	const GroundVector step { request->x * stepLength, request->y * stepLength };
	const Point tile = player.position.tile;
	const GroundVector target = MoveWithCollision(State.current, step, [&](Displacement distance) {
		return PosOkPlayer(player, tile + distance);
	});
	const GroundVector movement { target.x - State.current.x, target.y - State.current.y };

	if (LongerAxis(movement) < stepLength * MinimumStepFraction) {
		player._pdir = GetFacing(*request, player._pdir);
		StopFreeWalking(player);
		SyncPlrAnim(player);
		return;
	}

	// Look along the wall when sliding, but don't turn sideways just to get around a corner
	const float lengths = std::sqrt(DotProduct(movement, movement) * DotProduct(step, step));
	const bool isSliding = DotProduct(movement, step) >= lengths / 2;
	const Direction facing = GetFacing(isSliding ? movement : step, player._pdir);

	State.current = target;
	EnterNeighbouringTile(player);
	UpdateLightOffset(player);
	ContinueWalkAnimation(player, facing, skippedFrames);
}

void StopFreeWalking(Player &player)
{
	if (!IsLocalPlayer(player))
		return;
	const bool wasWalking = IsFreeWalking(player);
	State.isWalking = false;
	if (wasWalking)
		NewPlrAnim(player, player_graphic::Stand, player._pdir);
}

void ResetFreeMovement()
{
	State = {};
}

Displacement GetFreeMovementOffset(const Player &player)
{
	const GroundVector offset = GetInterpolatedOffset(player);
	return {
		static_cast<int>(std::lround((offset.x - offset.y) * (TILE_WIDTH / 2))),
		static_cast<int>(std::lround((offset.x + offset.y) * (TILE_HEIGHT / 2))),
	};
}

Displacement GetPlayerMovementOffset(const Player &player)
{
	Displacement offset = GetFreeMovementOffset(player);
	if (player.isWalking())
		offset += GetOffsetForWalking(player.AnimInfo, player._pdir);
	return offset;
}

WorldTileDisplacement GetFreeMovementLightOffset(const Player &player)
{
	if (!HasValidOffset(player))
		return { 0, 0 };
	return {
		static_cast<int8_t>(std::lround(State.current.x * 8)),
		static_cast<int8_t>(std::lround(State.current.y * 8)),
	};
}

Displacement GetFreeMovementDrawShift(const Player &player)
{
	if (player.isWalking() || player.hasNoLife())
		return { 0, 0 };
	const GroundVector offset = GetInterpolatedOffset(player);
	return { offset.x > OverlapLimit ? 1 : 0, offset.y > OverlapLimit ? 1 : 0 };
}

} // namespace devilution
