/**
 * @file free_movement.h
 *
 * Lets the local player stop anywhere and walk at any angle (single player, controller only).
 *
 * The game logic keeps working on whole tiles. This module adds an offset from the centre of the
 * player's tile and hands the player over to the neighbouring tile when the offset crosses its edge.
 */
#pragma once

#include <function_ref.hpp>

#include "engine/direction.hpp"
#include "engine/displacement.hpp"
#include "engine/world_tile.hpp"

namespace devilution {

struct Player;

/** @brief A vector on the ground, in tiles, using the same axes as tile coordinates. */
struct GroundVector {
	float x;
	float y;
};

/**
 * @brief Converts a stick position to a ground direction, matching the 8 directions of tile based movement.
 * @param stickX Positive to the right
 * @param stickY Positive upwards
 * @return Direction scaled so that the longer axis is 1. Moving one tile takes the same time as with tile based movement.
 */
GroundVector StickToGroundDirection(float stickX, float stickY);

/** @brief Returns the closest of the 8 directions. Prefers the current one near the limit between two directions. */
Direction GetFacing(GroundVector groundDirection, Direction current);

/**
 * @brief Moves an offset within a tile, sliding along everything that is in the way.
 * @param offset Offset from the centre of the tile
 * @param step The wanted movement, less than half a tile on each axis
 * @param isPassable Whether the tile at the given distance from the current one can be entered
 * @return The new offset. Beyond +/-0.5 it belongs to the neighbouring tile, which is passable in that case.
 */
GroundVector MoveWithCollision(GroundVector offset, GroundVector step, tl::function_ref<bool(Displacement)> isPassable);

[[nodiscard]] bool IsFreeMovementEnabled();

/** @brief Is the player walking freely? The player's mode stays PM_STAND in this case. */
[[nodiscard]] bool IsFreeWalking(const Player &player);

/** @brief Asks for the local player to be moved in the current game tick. */
void RequestFreeMovement(float stickX, float stickY);

/** @brief Runs the free movement of the local player, needs to be called once per game tick. */
void ProcessFreeMovement(Player &player);

/** @brief Switches from the walking to the standing animation without changing the position. */
void StopFreeWalking(Player &player);

/** @brief Moves the local player back to the centre of the tile, used when a level is loaded. */
void ResetFreeMovement();

/** @brief Offset from the centre of the player's tile in pixels, for the current frame. */
[[nodiscard]] Displacement GetFreeMovementOffset(const Player &player);

/** @brief Offset from the centre of the player's tile in pixels, for the current frame, from both tile based and free movement. */
[[nodiscard]] Displacement GetPlayerMovementOffset(const Player &player);

/** @brief Offset from the centre of the player's tile in light units (1/8 tile). */
[[nodiscard]] WorldTileDisplacement GetFreeMovementLightOffset(const Player &player);

/** @brief Distance in tiles from the player's tile to the one it has to be drawn with to not be covered by the ground objects behind it. */
[[nodiscard]] Displacement GetFreeMovementDrawShift(const Player &player);

} // namespace devilution
