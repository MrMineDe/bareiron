#include <stdlib.h>
#include <stdio.h>

#include "globals.h"
#include "procedures.h"
#include "worldgen.h"
#include "packets.h"
#include "tools.h"
#include "serialize.h"

static void playerTick(const uint8_t pi);
static inline bool playerClientLoading(const uint8_t pi);
static inline void playerAttackCooldown(const uint8_t pi);
static inline void playerEating(const uint8_t pi);
static inline void playerLavaDamage(const uint8_t pi, const uint8_t block);
static inline void playerCactusDamage(const uint8_t pi, const uint8_t block);
static inline void playerSaturation(const uint8_t pi);
static void mobTick(const uint8_t mi);
static inline void mobDeath(const uint8_t mi);
static inline bool mobIsPassive(const uint8_t mi);
static inline void mobBurnDaylight(const uint8_t mi);

// Simulates events scheduled for regular intervals
// Takes the time since the last tick in microseconds as the only arguemnt
void serverTick(const int64_t time_since_last_tick)
{
	printf("server tick\n");
	// Update world time
	world_time = (world_time + time_since_last_tick / 50000) % 24000;
	// Increment server tick counter
	server_ticks++;

	// Update player events
	for (int i = 0; i < MAX_PLAYERS; i++) {
		if (players[i].fd == FD_NOT_IN_USE) continue;
		playerTick(i);
		if (players[i].fd == FD_NOT_IN_USE) disconnectClient(i, 4); // TODO NOW figure numbers out
	}

	// Perform regular checks for if it's time to write to disk
	if (SYNC_WORLD_TO_DISK) writeDataToDiskOnInterval();

	// Tick mob behavior
	for (int i = 0; i < MAX_MOBS; i++) {
		if (mob_data[i].type == 0) continue;
		mobTick(i);
	}

	// If the RNG seed ever hits 0, it'll never generate anything
   	// else. This is because the fast_rand function uses a simple
   	// XORshift. This isn't a common concern, so we only check for
   	// this periodically. If it does become zero, we reset it to
   	// the world seed as a good-enough fallback.
	if (rng_seed == 0)
		rng_seed = world_seed;
}

static inline bool playerClientLoading(const uint8_t pi) {
	if (players[pi].client_loading) {
		// If 3 seconds (60 vanilla ticks) have passed, assume player has loaded
		players[pi].flagval_16++;
		if (players[pi].flagval_16 > (uint16_t)(10 * TICKS_PER_SECOND))
			handlePlayerJoin(pi);
		else
			return true;
	}
	return false;
}

static inline void playerAttackCooldown(const uint8_t pi) {
	// Reset player attack cooldown
	if (players[pi].attack_cooldown) {
		if (players[pi].flagval_8 >= (uint8_t)(0.6f * TICKS_PER_SECOND)) {
			players[pi].attack_cooldown = false;
			players[pi].flagval_8 = 0;
		} else
			players[pi].flagval_8++;
	}
}

static inline void playerEating(const uint8_t pi) {
	// Handle eating animation
	if (players[pi].eating) {
		if (players[pi].flagval_16 >= (uint16_t)(1.6f * TICKS_PER_SECOND)) {
			handlePlayerEating(pi, false);
			players[pi].eating = false;
			players[pi].flagval_16 = 0;
		} else
			players[pi].flagval_16++;
	}
}

static inline void playerLavaDamage(const uint8_t pi, const uint8_t block) {
	// Tick damage from lava
	if (block >= B_lava && block < B_lava + 4) {
		hurtEntity(pi, -1, D_lava, 8);
	}
}

static inline void playerCactusDamage(const uint8_t pi, const uint8_t block) {
	// Tick damage from a cactus block if one is under/inside or around the player.
	if (ENABLE_CACTUS_DAMAGE && (block == B_cactus ||
	    getBlockAt(players[pi].x + 1, players[pi].y, players[pi].z) == B_cactus ||
	    getBlockAt(players[pi].x - 1, players[pi].y, players[pi].z) == B_cactus ||
	    getBlockAt(players[pi].x, players[pi].y, players[pi].z + 1) == B_cactus ||
	    getBlockAt(players[pi].x, players[pi].y, players[pi].z - 1) == B_cactus))
		hurtEntity(pi, -1, D_cactus, 4);
}
static inline void playerSaturation(const uint8_t pi) {
	// Heal from saturation if player is able and has enough food
	if (players[pi].health >= 20 || players[pi].health == 0)
		return;
	if (players[pi].hunger < 18)
		return;
	if (players[pi].saturation >= 600) {
		players[pi].saturation -= 600;
		players[pi].health++;
	} else {
		players[pi].hunger--;
		players[pi].health++;
	}
	sc_setHealth(pi, players[pi].health, players[pi].hunger, players[pi].saturation);
}

static void playerTick(const uint8_t pi) {
	printf("player tick\n"); // TODO NOW remove
	if (playerClientLoading(pi)) return;
	playerAttackCooldown(pi);
	playerEating(pi);

	printf("player loaded\n");
	// Resett update cooldown if not broadcasting every update
	// Effecies player movement updates to the tickrate
	if (!BROADCAST_ALL_MOVEMENT)
		players[pi].movement_update_cooldown = false;

	// Below this, process events that happen once per second
	if (server_ticks % (uint32_t)TICKS_PER_SECOND != 0)
		return;

	// Send Keep Alive and Update Time packets
	sc_keepAlive(pi);
	sc_updateTime(pi, world_time);

	const uint8_t block = getBlockAt(players[pi].x, players[pi].y, players[pi].z);
	playerLavaDamage(pi, block);
	playerCactusDamage(pi, block);

	playerSaturation(pi);
}

static inline void mobDeath(const uint8_t mi) {
	const int entity_id = -2 - mi;

	if (mob_data[mi].y < (unsigned int)TICKS_PER_SECOND) {
		mob_data[mi].y++;
		return;
	}
	mob_data[mi].type = 0;
	for (int j = 0; j < MAX_PLAYERS; j++) {
		if (players[j].fd == FD_NOT_IN_USE)
			continue;
		// Spawn death smoke particles
		sc_entityEvent(j, entity_id, 60);
		// Remove the entity from the client
		sc_removeEntity(j, entity_id);
		if (players[j].fd == FD_NOT_IN_USE)
			disconnectClient(j, 4); // TODO NOW figure numbers out
	}
	return;
}
static inline bool mobIsPassive(const uint8_t mi) {
	return mob_data[mi].type == E_chicken ||
	       mob_data[mi].type == E_cow ||
	       mob_data[mi].type == E_pig ||
	       mob_data[mi].type == E_sheep;
}
static inline void mobBurnDaylight(const uint8_t mi) {
	const int entity_id = -2 - mi;

	// Burn hostile mobs if above ground during sunlight
	if (!mobIsPassive(mi) && (world_time < 13000 || world_time > 23460) && mob_data[mi].y > 48) {
		hurtEntity(entity_id, -1, D_on_fire, 2);
	}
}

// on no players connected returns MAX_PLAYERS
static inline uint8_t mobPlayerClosest(const uint8_t mi) {
	uint8_t closest_pi = MAX_PLAYERS;
	uint32_t    closest_dist   = INT32_MAX;
	for (int j = 0; j < MAX_PLAYERS; j++) {
		if (players[j].fd == FD_NOT_IN_USE) continue;
		if (players[j].client_loading) continue;

		const uint16_t curr_dist = (abs(mob_data[mi].x - players[j].x) +
				      abs(mob_data[mi].z - players[j].z));
		if (curr_dist < closest_dist) {
			closest_dist   = curr_dist;
			closest_pi = j;
		}
	}
	return closest_pi;
}

// TODO refactor this a bit...
static inline void mobMovement(const uint8_t mi, const bool passive, const uint32_t r) {
	const int entity_id = -2 - mi;

	// Find the player closest to this mob
	// TODO refactor this whole logic (Mob AI) and seperate it into a function
	const uint8_t closest_pi = mobPlayerClosest(mi);
	if (closest_pi == MAX_PLAYERS) return;
	const uint16_t closest_dist = (abs(mob_data[mi].x - players[closest_pi].x) +
				      abs(mob_data[mi].z - players[closest_pi].z));

	// Despawn mobs past a certain distance from nearest player
	if (closest_dist > MOB_DESPAWN_DISTANCE) {
		mob_data[mi].type = 0;
		return;
	}

	const short	old_x = mob_data[mi].x, old_z = mob_data[mi].z;
	const uint8_t old_y = mob_data[mi].y;

	short	new_x = old_x, new_z = old_z;
	uint8_t new_y = old_y, yaw = 0;

	if (passive) { // Passive mob movement handling

		// Move by one block on the X or Z axis
		// Yaw is set to face in the direction of motion
		if ((r >> 2) & 1) {
			if ((r >> 1) & 1) {
				new_x += 1;
				yaw = 192;
			} else {
				new_x -= 1;
				yaw = 64;
			}
		} else {
			if ((r >> 1) & 1) {
				new_z += 1;
				yaw = 0;
			} else {
				new_z -= 1;
				yaw = 128;
			}
		}

	} else { // Hostile mob movement handling

		// If we're already next to the player, hurt them and skip movement
		if (closest_dist < 3 && abs(old_y - players[closest_pi].y) < 2) {
			hurtEntity(closest_pi, entity_id, D_generic, 6);
			return;
		}

		// Move towards the closest player on 8 axis
		// The condition nesting ensures a correct yaw at 45 degree turns
		if (players[closest_pi].x < old_x) {
			new_x -= 1;
			yaw = 64;
			if (players[closest_pi].z < old_z) {
				new_z -= 1;
				yaw += 32;
			} else if (players[closest_pi].z > old_z) {
				new_z += 1;
				yaw -= 32;
			}
		} else if (players[closest_pi].x > old_x) {
			new_x += 1;
			yaw = 192;
			if (players[closest_pi].z < old_z) {
				new_z -= 1;
				yaw -= 32;
			} else if (players[closest_pi].z > old_z) {
				new_z += 1;
				yaw += 32;
			}
		} else {
			if (players[closest_pi].z < old_z) {
				new_z -= 1;
				yaw = 128;
			} else if (players[closest_pi].z > old_z) {
				new_z += 1;
				yaw = 0;
			}
		}
	}

	// Holds the block that the mob is moving into
	uint8_t block = getBlockAt(new_x, new_y, new_z);
	// Holds the block above the target block, i.e. the "head" block
	uint8_t block_above = getBlockAt(new_x, new_y + 1, new_z);

	// Validate movement on X axis
	if (new_x != old_x && (!isPassableBlock(getBlockAt(new_x, new_y + 1, old_z)) ||
			       (!isPassableBlock(getBlockAt(new_x, new_y, old_z)) &&
				!isPassableBlock(getBlockAt(new_x, new_y + 2, old_z))))) {
		new_x	    = old_x;
		block	    = getBlockAt(old_x, new_y, new_z);
		block_above = getBlockAt(old_x, new_y + 1, new_z);
	}
	// Validate movement on Z axis
	if (new_z != old_z && (!isPassableBlock(getBlockAt(old_x, new_y + 1, new_z)) ||
			       (!isPassableBlock(getBlockAt(old_x, new_y, new_z)) &&
				!isPassableBlock(getBlockAt(old_x, new_y + 2, new_z))))) {
		new_z	    = old_z;
		block	    = getBlockAt(new_x, new_y, old_z);
		block_above = getBlockAt(new_x, new_y + 1, old_z);
	}
	// Validate diagonal movement
	if (new_x != old_x && new_z != old_z &&
	    (!isPassableBlock(block_above) ||
	     (!isPassableBlock(block) &&
	      !isPassableBlock(getBlockAt(new_x, new_y + 2, new_z))))) {
		// We know that movement along just one axis is fine thanks to the
		// checks above, pick one based on proximity.
		const int dist_x = abs(old_x - players[closest_pi].x);
		const int dist_z = abs(old_z - players[closest_pi].z);
		if (dist_x < dist_z)
			new_z = old_z;
		else
			new_x = old_x;
		block = getBlockAt(new_x, new_y, new_z);
	}

	// Check if we're supposed to climb/drop one block
	// The checks above already ensure that there's enough space to climb
	if (!isPassableBlock(block))
		new_y += 1;
	else if (isPassableBlock(getBlockAt(new_x, new_y - 1, new_z)))
		new_y -= 1;

	// Exit early if all movement was cancelled
	if (new_x == mob_data[mi].x && new_z == old_z && new_y == old_y)
		return;

	// Prevent collisions with other mobs
	bool colliding = false;
	for (int j = 0; j < MAX_MOBS; j++) {
		if (j == mi)
			continue;
		if (mob_data[j].type == 0)
			continue;
		if (mob_data[j].x == new_x && mob_data[j].z == new_z &&
		    abs((int)mob_data[j].y - (int)new_y) < 2) {
			colliding = true;
			break;
		}
	}
	if (colliding)
		return;

	if ( // Hurt mobs that stumble into lava
		(block >= B_lava && block < B_lava + 4) ||
		(block_above >= B_lava && block_above < B_lava + 4))
		hurtEntity(entity_id, -1, D_lava, 8);

	// Store new mob position
	mob_data[mi].x = new_x;
	mob_data[mi].y = new_y;
	mob_data[mi].z = new_z;

	// Vary the yaw angle to look just a little less robotic
	yaw += ((r >> 7) & 31) - 16;

	// Broadcast relevant entity movement packets
	for (int j = 0; j < MAX_PLAYERS; j++) {
		if (players[j].fd == FD_NOT_IN_USE)
			continue;
		sc_teleportEntity(j, entity_id, (double)new_x + 0.5, new_y, (double)new_z + 0.5, yaw * 360 / 256, 0);
		sc_setHeadRotation(j, entity_id, yaw);
		if (players[j].fd == FD_NOT_IN_USE)
			disconnectClient(j, 4); // TODO NOW figure numbers out
	}
}

static void mobTick(uint8_t mi) {
	// Handle deallocation on mob death
	if (mob_data[mi].health == 0) {
		mobDeath(mi);
		return;
	}

	const bool passive = mobIsPassive(mi);

	// Mob "panic" timer, set to 3 after being hit
	// Currently has no effect on hostile mobs
	const uint8_t panic = mob_data[mi].panic_timer;

	mobBurnDaylight(mi);

	const uint32_t r = fast_rand();

	if (passive && panic) {
		// If panicking, move randomly at up to 4 times per second
		constexpr uint32_t ticks_per_panic = 1'000'000 / TIME_BETWEEN_TICKS / 4;
		if (server_ticks % (ticks_per_panic ? ticks_per_panic : 1) != 0)
			return;
		// Reset panic state after timer runs out
		// Each panic timer tick takes one second
		if (server_ticks % (uint32_t)TICKS_PER_SECOND == 0)
			mob_data[mi].panic_timer--;
	}
	if (passive && !panic) {
		// When not panicking, move idly once per 4 seconds on average
		if (r % (4 * (unsigned int)TICKS_PER_SECOND) != 0)
			return;
		
	}

	if (!passive && server_ticks % (uint32_t)TICKS_PER_SECOND != 0)
		return;

	mobMovement(mi, passive, r);
}
