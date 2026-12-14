#include <stdio.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#else
#include <arpa/inet.h>
#include <time.h>
#include <unistd.h>
#endif

#include "globals.h"
#include "tools.h"
#include "varnum.h"
#include "registries.h"
#include "worldgen.h"
#include "crafting.h"
#include "procedures.h"
#include "packets.h"

// We are batch check if sending with send_all worked. This is a small but effective improvement. All send_all will fail savely and fast if one fails
// TODO look at disassembly, is it even more efficient?

// S->C Status Response (server list ping)
bool sc_statusResponse(const uint8_t pi)
{
	constexpr char header[] = "{"
			"\"version\":{\"name\":\"1.21.8\",\"protocol\":772},"
			"\"description\":{\"text\":\"";
	constexpr char footer[] = "\"}}";

	constexpr uint16_t string_len = sizeof(header) + sizeof(footer) + motd_len - 2;

	writeVarInt(pi, 1 + string_len + sizeVarInt(string_len));
	writeByte(pi, 0x00);

	writeVarInt(pi, string_len);
	send_all(pi, header, sizeof(header) - 1);
	send_all(pi, motd, motd_len);
	return send_all(pi, footer, sizeof(footer) - 1) == -1;
}

// C->S Handshake
bool cs_handshake(const uint8_t pi)
{
	printf("Received Handshake:\n");

	printf("  Protocol version: %d\n", (int)readVarInt(pi));
	readString(pi);
	if (recv_count == -1) return EXIT_FAILURE;
	printf("  Server address: %s\n", recv_buffer);
	printf("  Server port: %u\n", readUint16(pi));
	const int intent = readVarInt(pi);
	if (intent == VARNUM_ERROR) return EXIT_FAILURE;
	printf("  Intent: %d\n\n", intent);
	players[pi].state = intent;

	return EXIT_SUCCESS;
}

// C->S Login Start
bool cs_loginStart(const uint8_t pi, uint8_t *const uuid, char *const name)
{
	printf("Received Login Start:\n");

	readString(pi);
	if (recv_count == -1)
		return EXIT_FAILURE;
	strncpy(name, (char *)recv_buffer, 16 - 1);
	name[16 - 1] = '\0';
	printf("  Player name: %s\n", name);
	recv_count = recv_all(pi, recv_buffer, 16, false);
	if (recv_count == -1)
		return EXIT_FAILURE;
	memcpy(uuid, recv_buffer, 16);
	printf("  Player UUID: ");
	for (int i = 0; i < 16; i++)
		printf("%x", uuid[i]);
	printf("\n\n");

	return EXIT_SUCCESS;
}

// S->C Login Success
bool sc_loginSuccess(int client_fd, const uint8_t *const uuid, const char *const name)
{
	printf("Sending Login Success...\n\n");

	const uint8_t name_length = strlen(name);
	writeVarInt(client_fd, 1 + 16 + sizeVarInt(name_length) + name_length + 1);
	writeVarInt(client_fd, 0x02);
	send_all(&client_fd, uuid, 16);
	writeVarInt(client_fd, name_length);
	send_all(&client_fd, name, name_length);
	if (writeVarInt(client_fd, 0))
		return EXIT_FAILURE;

	return EXIT_SUCCESS;
}

bool cs_clientInformation(const uint8_t pi)
{
	int tmp;
	printf("Received Client Information:\n");
	readString(pi);
	if (recv_count == -1)
		return 1;
	printf("  Locale: %s\n", recv_buffer);
	tmp = readByte(pi);
	if (recv_count == -1)
		return 1;
	printf("  View distance: %d\n", tmp);
	tmp = readVarInt(pi);
	if (recv_count == -1)
		return 1;
	printf("  Chat mode: %d\n", tmp);
	tmp = readByte(pi);
	if (recv_count == -1)
		return 1;
	if (tmp)
		printf("  Chat colors: on\n");
	else
		printf("  Chat colors: off\n");
	tmp = readByte(pi);
	if (recv_count == -1)
		return 1;
	printf("  Skin parts: %d\n", tmp);
	tmp = readVarInt(pi);
	if (recv_count == -1)
		return 1;
	if (tmp)
		printf("  Main hand: right\n");
	else
		printf("  Main hand: left\n");
	tmp = readByte(pi);
	if (recv_count == -1)
		return 1;
	if (tmp)
		printf("  Text filtering: on\n");
	else
		printf("  Text filtering: off\n");
	tmp = readByte(pi);
	if (recv_count == -1)
		return 1;
	if (tmp)
		printf("  Allow listing: on\n");
	else
		printf("  Allow listing: off\n");
	tmp = readVarInt(pi);
	if (recv_count == -1)
		return 1;
	printf("  Particles: %d\n\n", tmp);
	return 0;
}

// S->C Clientbound Known Packs
// TODO needed?
bool sc_knownPacks(uint8_t pi)
{
	printf("Sending Server's Known Packs\n\n");
	constexpr char known_packs[] = { 0x0e, 0x01, 0x09, 0x6d, 0x69, 0x6e, 0x65, 0x63,
			       0x72, 0x61, 0x66, 0x74, 0x04, 0x63, 0x6f, 0x72,
			       0x65, 0x06, 0x31, 0x2e, 0x32, 0x31, 0x2e, 0x38 };
	writeVarInt(pi, 24);
	return send_all(pi, &known_packs, 24) == -1;
}

// C->S Serverbound Plugin Message
bool cs_pluginMessage(const uint8_t pi)
{
	printf("Received Plugin Message:\n");
	readString(pi);
	if (recv_count == -1)
		return EXIT_FAILURE;
	printf("  Channel: \"%s\"\n", recv_buffer);
	if (strcmp((char *)recv_buffer, "minecraft:brand") == 0) {
		readString(pi);
		if (recv_count == -1)
			return EXIT_FAILURE;
		printf("  Brand: \"%s\"\n", recv_buffer);
	}
	printf("\n");
	return EXIT_SUCCESS;
}

// TODO can this function even fail?
bool cs_movePlayerStatusOnly(const uint8_t pi, const enum PacketIdPlay id) {
	double	x, y, z;
	float	yaw, pitch;
	uint8_t on_ground;

	// Read player position (and rotation)
	if (id == PP_move_player_pos)
		cs_setPlayerPosition(pi, &x, &y, &z, &on_ground);
	else if (id == PP_move_player_rot)
		cs_setPlayerRotation(pi, &yaw, &pitch, &on_ground);
	else if (id == PP_move_player_status_only)
		cs_setPlayerMovementFlags(pi, &on_ground);
	else // PP_move_player_pos_rot
		cs_setPlayerPositionAndRotation(pi, &x, &y, &z, &yaw, &pitch, &on_ground);

	const uint8_t block_feet = getBlockAt(players[pi].x, players[pi].y, players[pi].z);
	const uint8_t swimming   = block_feet >= B_water && block_feet < B_water + 8;

	// Handle fall damage
	if (on_ground) {
		const int16_t damage = players[pi].grounded_y - players[pi].y - 3;
		if (damage > 0 && (GAMEMODE == GAMEMODE_SURVIVAL || GAMEMODE == GAMEMODE_ADVENTURE) && !swimming) {
			hurtEntity(pi, -1, D_fall, damage);
		}
		players[pi].grounded_y = players[pi].y;
	} else if (swimming) {
		players[pi].grounded_y = players[pi].y;
	}

	// Don't continue if all we got were flags
	if (id == PP_move_player_status_only)
		return EXIT_SUCCESS;

	// Update rotation in player data (if applicable)
	if (id != PP_move_player_pos) {
		players[pi].yaw   = ((short)(yaw + 540) % 360 - 180) * 127 / 180;
		players[pi].pitch = pitch / 90.0f * 127.0f;
	}

	// Whether to broadcast player position to other players
	bool should_broadcast = true;

	// If applicable, tie movement updates to the tickrate by using
	// a flag that gets reset on every tick. It might sound better
	// to just make the tick handler broadcast position updates, but
	// then we lose precision. While position is stored using integers,
	// here the client gives us doubles and floats directly.
	if (!BROADCAST_ALL_MOVEMENT) {
		should_broadcast = !(players[pi].movement_update_cooldown);
		if (should_broadcast)
			players[pi].movement_update_cooldown = true;
	}

	// If applicable, broadcast only every client_count-th movement update
	if (SCALE_MOVEMENT_UPDATES_TO_PLAYER_COUNT) {
		if (++players[pi].packets_since_update[0] < client_count) {
			should_broadcast = false;
		} else {
			// Note that this does not explicitly set should_broadcast to true
			// This allows the above BROADCAST_ALL_MOVEMENT check to compound
			// Whether that's ever favorable is up for debate
			players[pi].packets_since_update[0] = 0;
		}
	}

	if (should_broadcast) {
		// If the packet had no rotation data, calculate it from player data
		if (id == 0x1D) {
			yaw   = players[pi].yaw * 180 / 127;
			pitch = players[pi].pitch * 90 / 127;
		}
		// Send current position data to all connected players
		for (int i = 0; i < MAX_PLAYERS; i++) {
			if (i == pi)
				continue;
			if (players[i].fd == -1)
				continue;
			if (players[i].client_loading)
				continue;
			if (id == 0x1F) {
				sc_updateEntityRotation(i, pi, players[pi].yaw, players[pi].pitch);
			} else {
				sc_teleportEntity(i, pi, x, y, z, yaw, pitch);
			}
			sc_setHeadRotation(i, pi, players[pi].yaw);
		}
	}

	// Don't continue if all we got was rotation data
	if (id == PP_move_player_rot)
		return EXIT_SUCCESS;

	// Players send movement packets roughly 20 times per second when
	// moving, and much less frequently when standing still. We can
	// use this correlation between actions and packet count to cheaply
	// simulate hunger with a timer-based system, where the timer ticks
	// down with each position packet. The timer value itself then
	// naturally works as a substitute for saturation.
	if (players[pi].saturation == 0) {
		if (players[pi].hunger > 0)
			players[pi].hunger--;
		players[pi].saturation = 200;
		sc_setHealth(pi, players[pi].health, players[pi].hunger, players[pi].saturation);
	} else if (players[pi].sprinting) {
		players[pi].saturation -= 1;
	}

	// Cast the values to short to get integer position
	short cx = x, cy = y, cz = z;
	if (x < 0)
		cx -= 1;
	if (z < 0)
		cz -= 1;
	// Determine the player's chunk coordinates
	const short _x = (cx < 0 ? cx - 16 : cx) / 16, _z = (cz < 0 ? cz - 16 : cz) / 16;
	// Calculate distance between previous and current chunk coordinates
	short dx = _x - (players[pi].x < 0 ? players[pi].x - 16 : players[pi].x) / 16;
	short dz = _z - (players[pi].z < 0 ? players[pi].z - 16 : players[pi].z) / 16;

	// Prevent players from leaving the world
	if (cy < 0) {
		cy		   = 0;
		players[pi].grounded_y = 0;
		sc_synchronizePlayerPosition(pi, cx, 0, cz,
					     players[pi].yaw * 180 / 127,
					     players[pi].pitch * 90 / 127);
	} else if (cy > 255) {
		cy = 255;
		sc_synchronizePlayerPosition(pi, cx, 255, cz,
					     players[pi].yaw * 180 / 127,
					     players[pi].pitch * 90 / 127);
	}

	// Update position in player data
	players[pi].x = cx;
	players[pi].y = cy;
	players[pi].z = cz;

	// Exit early if no chunk borders were crossed
	if (dx == 0 && dz == 0)
		return EXIT_SUCCESS;

	// Check if the player has recently been in this chunk
	bool found = false;
	for (int i = 0; i < VISITED_HISTORY; i++) {
		if (players[pi].visited_x[i] == _x && players[pi].visited_z[i] == _z) {
			found = true;
			break;
		}
	}
	if (found)
		return EXIT_SUCCESS;

	// Update player's recently visited chunks
	for (int i = 0; i < VISITED_HISTORY - 1; i++) {
		players[pi].visited_x[i] = players[pi].visited_x[i + 1];
		players[pi].visited_z[i] = players[pi].visited_z[i + 1];
	}
	players[pi].visited_x[VISITED_HISTORY - 1] = _x;
	players[pi].visited_z[VISITED_HISTORY - 1] = _z;

	const uint32_t r = fast_rand();
	// One in every 4 new chunks spawns a mob
	if ((r & 3) == 0) {
		// The mob is placed in the middle of the new chunk row,
		// at a random position within the chunk
		const short mob_x = (_x + dx * VIEW_DISTANCE) * 16 + ((r >> 4) & 15);
		const short mob_z = (_z + dz * VIEW_DISTANCE) * 16 + ((r >> 8) & 15);
		// Start at the Y coordinate of the spawning player and move upward
		// until a valid space is found
		uint8_t mob_y = cy - 8;
		uint8_t b_low = getBlockAt(mob_x, mob_y - 1, mob_z);
		uint8_t b_mid = getBlockAt(mob_x, mob_y, mob_z);
		uint8_t b_top = getBlockAt(mob_x, mob_y + 1, mob_z);
		while (mob_y < 255) {
			if ( // Solid block below, non-solid(spawnable) at feet and above
				!isPassableBlock(b_low) &&
				isPassableSpawnBlock(b_mid) &&
				isPassableSpawnBlock(b_top))
				break;
			b_low = b_mid;
			b_mid = b_top;
			b_top = getBlockAt(mob_x, mob_y + 2, mob_z);
			mob_y++;
		}
		if (mob_y != 255) {
			// Spawn passive mobs above ground during the day,
			// or hostiles underground and during the night
			if ((world_time < 13000 || world_time > 23460) &&
			    mob_y > 48) {
				const uint32_t mob_choice = (r >> 12) & 3;
				if (mob_choice == 0)
					spawnMob(E_chicken, mob_x, mob_y, mob_z,
						 4);
				else if (mob_choice == 1)
					spawnMob(E_cow, mob_x, mob_y, mob_z,
						 10);
				else if (mob_choice == 2)
					spawnMob(E_pig, mob_x, mob_y, mob_z,
						 10);
				else if (mob_choice == 3)
					spawnMob(E_sheep, mob_x, mob_y, mob_z,
						 8);
			} else {
				spawnMob(145, mob_x, mob_y, mob_z, 20); // Zombie
			}
		}
	}

	clock_t start, end;
	if (DEV_LOG_CHUNK_GENERATION) {
		printf("Sending new chunks (%d, %d)\n", _x, _z);
		start = clock();
	}

	sc_setCenterChunk(pi, _x, _z);

	int count = 0;
	while (dx != 0) {
		sc_chunkDataAndUpdateLight(pi, _x + dx * VIEW_DISTANCE, _z);
		count++;
		for (int i = 1; i <= VIEW_DISTANCE; i++) {
			sc_chunkDataAndUpdateLight(pi, _x + dx * VIEW_DISTANCE, _z - i);
			sc_chunkDataAndUpdateLight(pi, _x + dx * VIEW_DISTANCE, _z + i);
			count += 2;
		}
		dx += dx > 0 ? -1 : 1;
	}
	while (dz != 0) {
		sc_chunkDataAndUpdateLight(pi, _x, _z + dz * VIEW_DISTANCE);
		count++;
		for (int i = 1; i <= VIEW_DISTANCE; i++) {
			sc_chunkDataAndUpdateLight(pi, _x - i, _z + dz * VIEW_DISTANCE);
			sc_chunkDataAndUpdateLight(pi, _x + i, _z + dz * VIEW_DISTANCE);
			count += 2;
		}
		dz += dz > 0 ? -1 : 1;
	}

	if (DEV_LOG_CHUNK_GENERATION) {
		end		= clock();
		double total_ms = (double)(end - start) / CLOCKS_PER_SEC * 1000;
		printf("Generated %d chunks in %.0f ms (%.2f ms per chunk)\n", count,
		       total_ms, total_ms / (double)count);
	}
	return EXIT_SUCCESS;
}

// S->C Clientbound Plugin Message
bool sc_sendPluginMessage(uint8_t pi, const char *const channel, const uint8_t *const data, const size_t data_len)
{
	printf("Sending Plugin Message\n\n");
	const int channel_len = (int)strlen(channel);

	writeVarInt(pi, 1 + sizeVarInt(channel_len) + channel_len + sizeVarInt(data_len) + data_len);
	writeByte(pi, 0x01);

	writeVarInt(pi, channel_len);
	send_all(pi, channel, channel_len);

	writeVarInt(pi, data_len);
	return send_all(pi, data, data_len) == -1; 
}

// S->C Finish Configuration
bool sc_finishConfiguration(const uint8_t pi)
{
	writeVarInt(pi, 1);
	return writeVarInt(pi, 0x03);
}

// S->C Login (play)
bool sc_loginPlay(uint8_t pi)
{
	writeVarInt(pi, 47 + sizeVarInt(MAX_PLAYERS) + sizeVarInt(VIEW_DISTANCE) * 2);
	writeByte(pi, 0x2B);
	// entity id
	writeUint32(pi, players[pi].fd);
	// hardcore
	writeByte(pi, false);
	// dimensions
	writeVarInt(pi, 1);
	writeVarInt(pi, 9);
	constexpr char dimension[] = "overworld";
	send_all(pi, dimension, 9);
	// maxplayers
	writeVarInt(pi, MAX_PLAYERS);
	// view distance
	writeVarInt(pi, VIEW_DISTANCE);
	// sim distance
	writeVarInt(pi, VIEW_DISTANCE);
	// reduced debug info
	writeByte(pi, 0);
	// respawn screen
	writeByte(pi, true);
	// limited crafting
	writeByte(pi, false);
	// dimension id (from server-sent registries)
	// the server only sends "overworld"
	writeVarInt(pi, 0);
	// dimension name
	writeVarInt(pi, 9);
	send_all(pi, dimension, 9);
	// hashed seed
	writeUint64(pi, 0x0123456789ABCDEF);
	// gamemode
	writeByte(pi, GAMEMODE);
	// previous gamemode
	writeByte(pi, 0xFF);
	// is debug
	writeByte(pi, 0);
	// is flat
	writeByte(pi, 0);
	// has death location
	writeByte(pi, 0);
	// portal cooldown
	writeVarInt(pi, 0);
	// sea level
	writeVarInt(pi, 63);
	// secure chat
	return writeByte(pi, 0) == -1;
}

// S->C Synchronize Player Position
bool sc_synchronizePlayerPosition(const uint8_t pi, const double x, const double y, const double z, const float yaw,
				 const float pitch)
{
	writeVarInt(pi, 61 + sizeVarInt(-1));
	writeByte(pi, 0x41);

	// Teleport ID
	writeVarInt(pi, -1);

	// Position
	writeDouble(pi, x);
	writeDouble(pi, y);
	writeDouble(pi, z);

	// Velocity
	writeDouble(pi, 0);
	writeDouble(pi, 0);
	writeDouble(pi, 0);

	// Angles (Yaw/Pitch)
	writeFloat(pi, yaw);
	writeFloat(pi, pitch);

	// Flags
	return writeUint32(pi, 0) == -1;
}

// S->C Set Default Spawn Position
bool sc_setDefaultSpawnPosition(const uint8_t pi, const int64_t x, const int64_t y, const int64_t z)
{
	writeVarInt(pi, sizeVarInt(0x5A) + 12);
	writeVarInt(pi, 0x5A);

	writeUint64(pi, ((x & 0x3FFFFFF) << 38) | ((z & 0x3FFFFFF) << 12) | (y & 0xFFF));
	return writeFloat(pi, 0) == -1;
}

// S->C Player Abilities (clientbound)
bool sc_playerAbilities(const uint8_t pi, const uint8_t flags)
{
	writeVarInt(pi, 10);
	writeByte(pi, 0x39);

	writeByte(pi, flags);
	writeFloat(pi, 0.05f);
	return writeFloat(pi, 0.1f) == -1;
}

// S->C Update Time
bool sc_updateTime(const uint8_t pi, const uint64_t ticks)
{
	writeVarInt(pi, 18);
	writeVarInt(pi, 0x6A);

	const uint64_t world_age = get_program_time() / 50000;
	writeUint64(pi, world_age);
	writeUint64(pi, ticks);
	return writeByte(pi, true) == -1;
}

// S->C Game Event 13 (Start waiting for level chunks)
bool sc_startWaitingForChunks(const uint8_t pi)
{
	writeVarInt(pi, 6);
	writeByte(pi, 0x22);
	writeByte(pi, 13);
	return writeUint32(pi, 0) == -1;
}

// S->C Set Center Chunk
bool sc_setCenterChunk(const uint8_t pi, const int x, const int y)
{
	writeVarInt(pi, 1 + sizeVarInt(x) + sizeVarInt(y));
	writeByte(pi, 0x57);
	writeVarInt(pi, x);
	return writeVarInt(pi, y);
}

// S->C Chunk Data and Update Light
bool sc_chunkDataAndUpdateLight(const uint8_t pi, const int _x, const int _z)
{
	const int chunk_data_size =
		(4101 + sizeVarInt(256) + sizeof(network_block_palette)) * 20 + 6 * 12;
	const int light_data_size = 14 + (sizeVarInt(2048) + 2048) * 26;

	writeVarInt(pi, 11 + sizeVarInt(chunk_data_size) + chunk_data_size + light_data_size);
	writeByte(pi, 0x27);

	writeUint32(pi, _x);
	writeUint32(pi, _z);

	writeVarInt(pi, 0); // omit heightmaps

	writeVarInt(pi, chunk_data_size);

	const int x = _x * 16, z = _z * 16;
	int y;

	// send 4 chunk sections (up to Y=0) with no blocks
	for (int i = 0; i < 4; i++) {
		writeUint16(pi, 4096); // block count
		writeByte(pi, 0); // block bits
		writeVarInt(pi, 85); // block palette (bedrock)
		writeByte(pi, 0); // biome bits
		writeByte(pi, 0); // biome palette
	}
	// yield to idle task
	task_yield();

	// send chunk sections
	for (int i = 0; i < 20; i++) {
		y = i * 16;
		writeUint16(pi, 4096); // block count
		writeByte(pi, 8); // bits per entry
		writeVarInt(pi, 256); // block palette length
		// block palette as varint buffer
		send_all(pi, network_block_palette, sizeof(network_block_palette));
		// chunk section buffer
		const uint8_t biome = buildChunkSection(x, y, z);
		send_all(pi, chunk_section, 4096);
		// biome data
		writeByte(pi, 0); // bits per entry
		writeByte(pi, biome); // biome palette
		// yield to idle task
		task_yield();
	}

	// send 8 chunk sections (up to Y=192) with no blocks
	for (int i = 0; i < 8; i++) {
		writeUint16(pi, 4096); // block count
		writeByte(pi, 0); // block bits
		writeVarInt(pi, 0); // block palette (air)
		writeByte(pi, 0); // biome bits
		writeByte(pi, 0); // biome palette
	}
	// yield to idle task
	task_yield();

	writeVarInt(pi, 0); // omit block entities

	// light data
	writeVarInt(pi, 1);
	writeUint64(pi, 0b11111111111111111111111111);
	writeVarInt(pi, 0);
	writeVarInt(pi, 0);
	writeVarInt(pi, 0);

	// sky light array
	writeVarInt(pi, 26);
	for (int i = 0; i < 2048; i++)
		chunk_section[i] = 0xFF;
	for (int i = 2048; i < 4096; i++)
		chunk_section[i] = 0;
	for (int i = 0; i < 8; i++) {
		writeVarInt(pi, 2048);
		send_all(pi, chunk_section + 2048, 2048);
	}
	for (int i = 0; i < 18; i++) {
		writeVarInt(pi, 2048);
		send_all(pi, chunk_section, 2048);
	}
	// don't send block light
	if (writeVarInt(pi, 0)) return EXIT_FAILURE;

	// Sending block updates changes light prediciton on the client.
	// Light-emitting blocks are omitted from chunk data so that they can
	// be overlayed here. This seems to be cheaper than sending actual
	// block light data.
	for (int i = 0; i < block_changes_count; i++) {
		if (block_changes[i].block != B_torch && (!ALLOW_CHESTS || block_changes[i].block != B_chest))
			continue;
		if (block_changes[i].x < x || block_changes[i].x >= x + 16)
			continue;
		if (block_changes[i].z < z || block_changes[i].z >= z + 16)
			continue;
		if(sc_blockUpdate(pi, block_changes[i].x, block_changes[i].y,
			       block_changes[i].z, block_changes[i].block))
			return EXIT_FAILURE;
	}

	return EXIT_SUCCESS;
}

// S->C Clientbound Keep Alive (play)
bool sc_keepAlive(const int client_fd)
{
	writeVarInt(client_fd, 9);
	writeByte(client_fd, 0x26);

	return writeUint64(client_fd, 0) == -1;

}

// S->C Set Container Slot
bool sc_setContainerSlot(const uint8_t pi, const int window_id, const uint16_t slot, const uint8_t count, const uint16_t item)
{
	writeVarInt(pi, 1 + sizeVarInt(window_id) + 1 + 2 + sizeVarInt(count) +
				       (count > 0 ? sizeVarInt(item) + 2 : 0));
	writeByte(pi, 0x14);

	writeVarInt(pi, window_id);
	writeVarInt(pi, 0);
	writeUint16(pi, slot);

	if (writeVarInt(pi, count)) return EXIT_FAILURE;

	if (count > 0) {
		writeVarInt(pi, item);
		writeVarInt(pi, 0);
		return writeVarInt(pi, 0);
	}
	return EXIT_SUCCESS;
}

// S->C Block Update
bool sc_blockUpdate(const uint8_t pi, const int64_t x, const int64_t y, const int64_t z, const uint8_t block)
{
	writeVarInt(pi, 9 + sizeVarInt(block_palette[block]));
	writeByte(pi, 0x08);
	writeUint64(pi, ((x & 0x3FFFFFF) << 38) | ((z & 0x3FFFFFF) << 12) | (y & 0xFFF));
	return writeVarInt(pi, block_palette[block]);
}

// S->C Acknowledge Block Change
bool sc_acknowledgeBlockChange(const uint8_t pi, const int sequence)
{
	writeVarInt(pi, 1 + sizeVarInt(sequence));
	writeByte(pi, 0x04);
	return writeVarInt(pi, sequence);
}

// C->S Player Action
bool cs_playerAction(const uint8_t pi)
{
	const uint8_t action = readByte(pi);

	const int64_t pos = readInt64(pi);
	const int	x   = pos >> 38;
	const int	y   = pos << 52 >> 52;
	const int	z   = pos << 26 >> 38;

	readByte(pi); // ignore face

	const int sequence = readVarInt(pi);
	sc_acknowledgeBlockChange(pi, sequence);

	handlePlayerAction(pi, action, x, y, z);

	return EXIT_SUCCESS;
}

// S->C Open Screen
bool sc_openScreen(int client_fd, const uint8_t window, const char *const title, const uint16_t length)
{
	writeVarInt(client_fd, 1 + 2 * sizeVarInt(window) + 1 + 2 + length);
	writeByte(client_fd, 0x34);

	writeVarInt(client_fd, window);
	writeVarInt(client_fd, window);

	writeByte(client_fd, 8); // string nbt tag
	writeUint16(client_fd, length); // string length
	return send_all(&client_fd, title, length);
}

// C->S Use Item
bool cs_useItem(const int client_fd)
{
	const uint8_t hand	 = readByte(client_fd);
	const int	sequence = readVarInt(client_fd);

	// Ignore yaw/pitch
	recv_all(client_fd, recv_buffer, 8, false);

	PlayerData *player;
	if (getPlayerData(client_fd, &player))
		return EXIT_FAILURE;

	// TODO cant this fail? Shouldnt we handle it here?
	handlePlayerUseItem(player, 0, 0, 0, 255);

	return EXIT_SUCCESS;
}

// C->S Use Item On
bool cs_useItemOn(const int client_fd)
{
	// TODO investiage
	const uint8_t hand = readByte(client_fd);

	const int64_t pos = readInt64(client_fd);
	const int	x   = pos >> 38;
	const int	y   = pos << 52 >> 52;
	const int	z   = pos << 26 >> 38;

	const uint8_t face = readByte(client_fd);

	// ignore cursor position
	readUint32(client_fd);
	readUint32(client_fd);
	readUint32(client_fd);

	// ignore "inside block" and "world border hit"
	readByte(client_fd);
	readByte(client_fd);

	const int sequence = readVarInt(client_fd);
	if (sc_acknowledgeBlockChange(client_fd, sequence))
		return EXIT_FAILURE;

	PlayerData *player;
	if (getPlayerData(client_fd, &player))
		return EXIT_FAILURE;

	handlePlayerUseItem(player, x, y, z, face);

	return EXIT_SUCCESS;
}

// C->S Click Container
int cs_clickContainer(const uint8_t pi)
{
	const int window_id = readVarInt(pi);

	readVarInt(pi); // ignore state id

	const int16_t clicked_slot = readInt16(pi);
	const uint8_t button	     = readByte(pi);
	const uint8_t mode	     = readVarInt(pi);

	const int changes_count = readVarInt(pi);

	bool apply_changes = true;
	// prevent dropping items
	if (mode == 4 && clicked_slot != -999) {
		// when using drop button, re-sync the respective slot
		uint8_t slot = clientSlotToServerSlot(window_id, clicked_slot);
		sc_setContainerSlot(pi, window_id, clicked_slot,
				    players[pi].inventory_count[slot], players[pi].inventory_items[slot]);
		apply_changes = false;
	} else if (mode == 0 && clicked_slot == -999) {
		// when clicking outside inventory, return the dropped item to the player
		if (button == 0) {
			givePlayerItem(pi, players[pi].flagval_16, players[pi].flagval_8);
			players[pi].flagval_16 = 0;
			players[pi].flagval_8  = 0;
		} else {
			givePlayerItem(pi, players[pi].flagval_16, 1);
			players[pi].flagval_8 -= 1;
			if (players[pi].flagval_8 == 0)
				players[pi].flagval_16 = 0;
		}
		apply_changes = false;
	}

	uint8_t	 slot, count, craft = false;
	uint16_t item;

	uint16_t *p_item;
	uint8_t	 *p_count;

	// See the handlePlayerUseItem function for more info on this hack
	uint8_t *storage_ptr; // Only used when ALLOW_CHESTS == true
	if (ALLOW_CHESTS)
		memcpy(&storage_ptr, players[pi].craft_items, sizeof(storage_ptr));

	for (int i = 0; i < changes_count; i++) {
		slot = clientSlotToServerSlot(window_id, readUint16(pi));
		// slots outside of the inventory overflow into the crafting buffer
		if (slot > 40 && apply_changes)
			craft = true;

		if (ALLOW_CHESTS && window_id == 2 && slot > 40) {
			// Get item pointers from the player's storage pointer
			// See the handlePlayerUseItem function for more info on this hack
			p_item	= (uint16_t *)(storage_ptr + (slot - 41) * 3);
			p_count = storage_ptr + (slot - 41) * 3 + 2;
		} else {
			// Prevent accessing crafting-related slots when craft_items is locked
			if (slot > 40 && players[pi].craft_items_lock)
				return 1;
			p_item	= &players[pi].inventory_items[slot];
			p_count = &players[pi].inventory_count[slot];
		}

		if (!readByte(pi)) { // no item?
			if (slot != 255 && apply_changes) {
				*p_item	 = 0;
				*p_count = 0;
				if (ALLOW_CHESTS && window_id == 2 && slot > 40)
					broadcastChestUpdate(pi, storage_ptr, 0, 0,
							     slot - 41);
			}
			continue;
		}

		item  = readVarInt(pi);
		count = (uint8_t)readVarInt(pi);

		// ignore components
		readLengthPrefixedData(pi);
		readLengthPrefixedData(pi);

		if (count > 0 && apply_changes) {
			*p_item	 = item;
			*p_count = count;
			if (ALLOW_CHESTS && window_id == 2 && slot > 40) {
				broadcastChestUpdate(pi, storage_ptr, item, count,
						     slot - 41);
			}
		}
	}

	// window 0 is player inventory, window 12 is crafting table
	if (craft && (window_id == 0 || window_id == 12)) {
		getCraftingOutput(pi, &count, &item);
		sc_setContainerSlot(pi, window_id, 0, count, item);
	} else if (window_id == 14) { // furnace
		getSmeltingOutput(pi);
		for (int i = 0; i < 3; i++) {
			sc_setContainerSlot(pi, window_id, i, players[pi].craft_count[i],
					    players[pi].craft_items[i]);
		}
	}

	// assign cursor-carried item slot
	if (readByte(pi)) {
		players[pi].flagval_16 = readVarInt(pi);
		players[pi].flagval_8  = readVarInt(pi);
		// ignore components
		readLengthPrefixedData(pi);
		readLengthPrefixedData(pi);
	} else {
		players[pi].flagval_16 = 0;
		players[pi].flagval_8  = 0;
	}

	return 0;
}

// S->C Set Cursor Item
int sc_setCursorItem(const uint8_t pi, const uint16_t item, const uint8_t count)
{
	writeVarInt(pi, 1 + sizeVarInt(count) + (count != 0 ? sizeVarInt(item) + 2 : 0));
	writeByte(pi, 0x59);

	writeVarInt(pi, count);
	if (count == 0)
		return 0;

	writeVarInt(pi, item);

	// Skip components
	writeByte(pi, 0);
	writeByte(pi, 0);

	return 0;
}

// C->S Set Player Position And Rotation
int cs_setPlayerPositionAndRotation(const uint8_t pi, double *const x, double *const y, double *const z, float *const yaw,
				    float *const pitch, uint8_t *const on_ground)
{
	*x = readDouble(pi);
	*y = readDouble(pi);
	*z = readDouble(pi);

	*yaw   = readFloat(pi);
	*pitch = readFloat(pi);

	*on_ground = readByte(pi) & 0x01;

	return 0;
}

// C->S Set Player Position
int cs_setPlayerPosition(const uint8_t pi, double *const x, double *const y, double *const z, uint8_t *const on_ground)
{
	*x = readDouble(pi);
	*y = readDouble(pi);
	*z = readDouble(pi);

	*on_ground = readByte(pi) & 0x01;

	return 0;
}

// C->S Set Player Rotation
int cs_setPlayerRotation(const uint8_t pi, float *const yaw, float *const pitch, uint8_t *const on_ground)
{
	*yaw   = readFloat(pi);
	*pitch = readFloat(pi);

	*on_ground = readByte(pi) & 0x01;

	return 0;
}

int cs_setPlayerMovementFlags(const uint8_t pi, uint8_t *const on_ground)
{
	*on_ground = readByte(pi) & 0x01;

	broadcastPlayerMetadata(pi);

	return 0;
}

// C->S Swing Arm (serverbound)
int cs_swingArm(const int client_fd)
{
	PlayerData *player;
	if (getPlayerData(client_fd, &player))
		return 1;

	const uint8_t hand = readVarInt(client_fd);

	uint8_t animation = 255;
	switch (hand) {
	case 0: {
		animation = 0;
		break;
	}
	case 1: {
		animation = 2;
		break;
	}
	}

	if (animation == 255)
		return 1;

	// Forward animation to all connected players
	for (int i = 0; i < MAX_PLAYERS; i++) {
		const PlayerData *const other_player = &players[i];

		if (other_player->client_fd == -1)
			continue;
		if (other_player->client_fd == player->client_fd)
			continue;
		if (other_player->client_loading)
			continue;

		sc_entityAnimation(other_player->client_fd, player->client_fd, animation);
	}

	return 0;
}

// C->S Set Held Item (serverbound)
int cs_setHeldItem(const int client_fd)
{
	// TODO consider refactor how we get getPlayerData. Makes player pointer not const sooo many times...
	PlayerData *player;
	if (getPlayerData(client_fd, &player))
		return 1;

	const uint8_t slot = readUint16(client_fd);
	if (slot >= 9)
		return 1;

	player->hotbar = slot;

	return 0;
}

// S->C Set Held Item (clientbound)
int sc_setHeldItem(const uint8_t pi, const uint8_t slot)
{
	writeVarInt(pi, sizeVarInt(0x62) + 1);
	writeVarInt(pi, 0x62);

	writeByte(pi, slot);

	return 0;
}

// C->S Close Container (serverbound)
int cs_closeContainer(const uint8_t pi)
{
	const uint8_t window_id = readVarInt(pi);

	// return all items in crafting slots to the player
	// or, in the case of chests, simply clear the storage pointer
	for (uint8_t i = 0; i < 9; i++) {
		if (window_id != 2) {
			givePlayerItem(pi, players[pi].craft_items[i], players[pi].craft_count[i]);
			const uint8_t client_slot = serverSlotToClientSlot(window_id, 41 + i);
			if (client_slot != 255)
				sc_setContainerSlot(pi, window_id, client_slot, 0, 0);
		}
		players[pi].craft_items[i] = 0;
		players[pi].craft_count[i] = 0;
		// Unlock craft_items
		players[pi].craft_items_lock = false;
	}

	givePlayerItem(pi, players[pi].flagval_16, players[pi].flagval_8);
	sc_setCursorItem(pi, 0, 0);
	players[pi].flagval_16 = 0;
	players[pi].flagval_8  = 0;

	return 0;
}

// S->C Player Info Update, "Add Player" action
int sc_playerInfoUpdateAddPlayer(const uint8_t pi)
{
	writeVarInt(pi, 21 + strlen(players[pi].name)); // Packet length
	writeByte(pi, 0x3F); // Packet ID

	writeByte(pi, 0x01); // EnumSet: Add Player
	writeByte(pi, 1); // Player count (1 per packet)

	// Player UUID
	send_all(pi, players[pi].uuid, 16);
	// Player name
	writeByte(pi, strlen(players[pi].name));
	send_all(pi, players[pi].name, strlen(players[pi].name));
	// Properties (don't send any)
	writeByte(pi, 0);

	return 0;
}

// S->C Spawn Entity
int sc_spawnEntity(const uint8_t pi, const int id, const uint8_t *const uuid, const enum Entity type, const double x, const double y, const double z,
		   const uint8_t yaw, const uint8_t pitch)
{
	writeVarInt(pi, 51 + sizeVarInt(id) + sizeVarInt(type));
	writeByte(pi, 0x01);

	writeVarInt(pi, id); // Entity ID
	send_all(pi, uuid, 16); // Entity UUID
	writeVarInt(pi, type);

	// Position
	writeDouble(pi, x);
	writeDouble(pi, y);
	writeDouble(pi, z);

	// Angles
	writeByte(pi, pitch);
	writeByte(pi, yaw);
	writeByte(pi, yaw);

	// Data - mostly unused
	writeByte(pi, 0);

	// Velocity
	writeUint16(pi, 0);
	writeUint16(pi, 0);
	writeUint16(pi, 0);

	return 0;
}

// S->C Set Entity Metadata
bool sc_setEntityMetadata(const uint8_t pi, const int id, const EntityData *const metadata, const size_t length)
{
	const int entity_metadata_size = sizeEntityMetadata(metadata, length);
	if (entity_metadata_size == -1)
		return EXIT_FAILURE;

	writeVarInt(pi, 2 + sizeVarInt(id) + entity_metadata_size);
	writeByte(pi, 0x5C);

	writeVarInt(pi, id); // Entity ID

	for (size_t i = 0; i < length; i++) {
		const EntityData *const data = &metadata[i];
		writeEntityData(pi, data);
	}

	writeByte(pi, 0xFF); // End

	return EXIT_SUCCESS;
}

// S->C Spawn Entity (from PlayerData)
int sc_spawnEntityPlayer(const uint8_t pi, const uint8_t spawn_pi)
{
	// TODO investigate why fd is EntityID
	return sc_spawnEntity(pi, players[spawn_pi].fd, players[spawn_pi].uuid, E_player,
			      players[spawn_pi].x > 0 ? (double)players[spawn_pi].x + 0.5 : (double)players[spawn_pi].x - 0.5,
			      players[spawn_pi].y,
			      players[spawn_pi].z > 0 ? (double)players[spawn_pi].z + 0.5 : (float)players[spawn_pi].z - 0.5,
			      players[spawn_pi].yaw, players[spawn_pi].pitch);
}

// S->C Entity Animation
int sc_entityAnimation(const uint8_t pi, const int id, const uint8_t animation)
{
	writeVarInt(pi, 2 + sizeVarInt(id));
	writeByte(pi, 0x02);

	writeVarInt(pi, id); // Entity ID
	writeByte(pi, animation); // Animation

	return 0;
}

// S->C Teleport Entity
int sc_teleportEntity(const uint8_t pi, const int id, const double x, const double y, const double z, const float yaw, const float pitch)
{
	// Packet length and ID
	writeVarInt(pi, 58 + sizeVarInt(id));
	writeByte(pi, 0x1F);

	// Entity ID
	writeVarInt(pi, id);
	// Position
	writeDouble(pi, x);
	writeDouble(pi, y);
	writeDouble(pi, z);
	// Velocity
	writeUint64(pi, 0);
	writeUint64(pi, 0);
	writeUint64(pi, 0);
	// Angles
	writeFloat(pi, yaw);
	writeFloat(pi, pitch);
	// On ground flag
	writeByte(pi, 1);

	return 0;
}

// S->C Set Head Rotation
int sc_setHeadRotation(const uint8_t pi, const int id, const uint8_t yaw)
{
	// Packet length and ID
	writeByte(pi, 2 + sizeVarInt(id));
	writeByte(pi, 0x4C);
	// Entity ID
	writeVarInt(pi, id);
	// Head yaw
	writeByte(pi, yaw);

	return 0;
}

// S->C Set Head Rotation
int sc_updateEntityRotation(const uint8_t pi, const int id, const uint8_t yaw, const uint8_t pitch)
{
	// Packet length and ID
	writeByte(pi, 4 + sizeVarInt(id));
	writeByte(pi, 0x31);
	// Entity ID
	writeVarInt(pi, id);
	// Angles
	writeByte(pi, yaw);
	writeByte(pi, pitch);
	// "On ground" flag
	writeByte(pi, 1);

	return 0;
}

// S->C Damage Event
int sc_damageEvent(const int client_fd, const int entity_id, const enum Entity type)
{
	writeVarInt(client_fd, 4 + sizeVarInt(entity_id) + sizeVarInt(type));
	writeByte(client_fd, 0x19);

	writeVarInt(client_fd, entity_id);
	writeVarInt(client_fd, type);
	writeByte(client_fd, 0);
	writeByte(client_fd, 0);
	writeByte(client_fd, false);

	return 0;
}

// S->C Set Health
int sc_setHealth(const uint8_t pi, const uint8_t health, const uint8_t food, const uint16_t saturation)
{
	writeVarInt(pi, 9 + sizeVarInt(food));
	writeByte(pi, 0x61);

	writeFloat(pi, (float)health);
	writeVarInt(pi, food);
	writeFloat(pi, (float)(saturation - 200) / 500.0f);

	return 0;
}

// S->C Respawn
int sc_respawn(const int client_fd)
{
	writeVarInt(client_fd, 28);
	writeByte(client_fd, 0x4B);

	// dimension id (from server-sent registries)
	writeVarInt(client_fd, 0);
	// dimension name
	const char *const dimension = "overworld";
	writeVarInt(client_fd, 9);
	send_all(client_fd, dimension, 9);
	// hashed seed
	writeUint64(client_fd, 0x0123456789ABCDEF);
	// gamemode
	writeByte(client_fd, GAMEMODE);
	// previous gamemode
	writeByte(client_fd, 0xFF);
	// is debug
	writeByte(client_fd, 0);
	// is flat
	writeByte(client_fd, 0);
	// has death location
	writeByte(client_fd, 0);
	// portal cooldown
	writeVarInt(client_fd, 0);
	// sea level
	writeVarInt(client_fd, 63);
	// data kept
	writeByte(client_fd, 0);

	return 0;
}

// C->S Client Status
int cs_clientStatus(const uint8_t pi)
{
	const uint8_t id = readByte(pi);

	if (id == 0) {
		sc_respawn(pi);
		resetPlayerData(pi);
		spawnPlayer(pi);
	}

	return 0;
}

// S->C System Chat
int sc_systemChat(const uint8_t pi, const char *const message, const uint16_t len)
{
	writeVarInt(pi, 5 + len);
	writeByte(pi, 0x72);

	// String NBT tag
	writeByte(pi, 8);
	writeUint16(pi, len);
	send_all(pi, message, len);

	// Is action bar message?
	writeByte(pi, false);

	return 0;
}

// C->S Chat Message
int cs_chat(const uint8_t pi)
{
	// To be safe, cap messages to 32 bytes before the buffer length
	readStringN(pi, 224);

	const size_t	message_len = strlen((char *)recv_buffer);
	const uint8_t name_len    = strlen(players[pi].name);

	if (recv_buffer[0] != '!') { // Standard chat message

		// Shift message contents forward to make space for player name tag
		memmove(recv_buffer + name_len + 3, recv_buffer, message_len + 1);
		// Copy player name to index 1
		memcpy(recv_buffer + 1, players[pi].name, name_len);
		// Surround player name with brackets and a space
		recv_buffer[0]		  = '<';
		recv_buffer[name_len + 1] = '>';
		recv_buffer[name_len + 2] = ' ';

		// Forward message to all connected players
		for (int i = 0; i < MAX_PLAYERS; i++) {
			if (players[i].fd == FD_NOT_IN_USE)
				continue;
			if (players[i].client_loading)
				continue;
			sc_systemChat(i, (char *)recv_buffer,
				      message_len + name_len + 3);
		}

		goto cleanup;
	}

	// Handle chat commands

	if (!strncmp((char *)recv_buffer, "!msg", 4)) {
		int target_offset     = 5;
		int target_end_offset = 0;
		int text_offset	      = 0;

		// Skip spaces after "!msg"
		while (recv_buffer[target_offset] == ' ')
			target_offset++;
		target_end_offset = target_offset;
		// Extract target name
		while (recv_buffer[target_end_offset] != ' ' &&
		       recv_buffer[target_end_offset] != '\0' && target_end_offset < 21)
			target_end_offset++;
		text_offset = target_end_offset;
		// Skip spaces before message
		while (recv_buffer[text_offset] == ' ')
			text_offset++;

		// Send usage guide if arguments are missing
		if (target_offset == target_end_offset || target_end_offset == text_offset) {
			sc_systemChat(pi, "§7Usage: !msg <player> <message>", 33);
			goto cleanup;
		}

		// Query the target player
		uint8_t pi_target = getPlayerByName(target_offset, target_end_offset, recv_buffer);
		if (pi_target == PI_NOT_IN_USE) {
			sc_systemChat(pi, "Player not found", 16);
			goto cleanup;
		}

		// Format output as a vanilla whisper
		const int name_len = strlen(players[pi].name);
		const int text_len = message_len - text_offset;
		memmove(recv_buffer + name_len + 24, recv_buffer + text_offset, text_len);
		snprintf((char *)recv_buffer, sizeof(recv_buffer),
			 "§7§o%s whispers to you:", players[pi].name);
		recv_buffer[name_len + 23] = ' ';
		// Send message to target player
		sc_systemChat(pi_target, (char *)recv_buffer,
			      (uint16_t)(name_len + 24 + text_len));

		// Format output for sending player
		const int target_len = target_end_offset - target_offset;
		memmove(recv_buffer + target_len + 23, recv_buffer + name_len + 24, text_len);
		snprintf((char *)recv_buffer, sizeof(recv_buffer),
			 "§7§oYou whisper to %s:", players[pi_target].name);
		recv_buffer[target_len + 22] = ' ';
		// Report back to sending player
		sc_systemChat(pi, (char *)recv_buffer,
			      (uint16_t)(target_len + 23 + text_len));

		goto cleanup;
	}

	if (!strncmp((char *)recv_buffer, "!help", 5)) {
		// Send command guide
		constexpr char help_msg[] = "§7Commands:\n"
					"  !msg <player> <message> - Send a private message\n"
					"  !help - Show this help message";
		sc_systemChat(pi, (char *)help_msg, (uint16_t)sizeof(help_msg) - 1);
		goto cleanup;
	}

	// Handle fall-through case
	sc_systemChat(pi, "§7Unknown command", 18);

cleanup:
	readUint64(pi); // Ignore timestamp
	readUint64(pi); // Ignore salt
	// Ignore signature (if any)
	const uint8_t has_signature = readByte(pi);
	if (has_signature)
		recv_all(pi, recv_buffer, 256, false);
	readVarInt(pi); // Ignore message count
	// Ignore acknowledgement bitmask and checksum
	recv_all(pi, recv_buffer, 4, false);

	return 0;
}

// C->S Interact
// TODO create enum for this 'type'
int cs_interact(const uint8_t pi)
{
	const int	entity_id = readVarInt(pi);
	const uint8_t type	  = readByte(pi);

	if (type == 2) {
		// Ignore target coordinates
		recv_all(pi, recv_buffer, 12, false);
	}
	if (type != 1) {
		// Ignore hand
		recv_all(pi, recv_buffer, 1, false);
	}

	// Ignore sneaking flag
	recv_all(pi, recv_buffer, 1, false);

	if (type == 0) { // Interact
		interactEntity(entity_id, pi);
	} else if (type == 1) { // Attack
		hurtEntity(entity_id, pi, D_generic, 1);
	}

	return 0;
}

// S->C Entity Event
int sc_entityEvent(const uint8_t pi, const int entity_id, const uint8_t status)
{
	writeVarInt(pi, 6);
	writeByte(pi, 0x1E);

	writeUint32(pi, entity_id);
	writeByte(pi, status);

	return 0;
}

// S->C Remove Entities, but for only one entity per packet
int sc_removeEntity(const uint8_t pi, const int entity_id)
{
	writeVarInt(pi, 2 + sizeVarInt(entity_id));
	writeByte(pi, 0x46);

	writeByte(pi, 1);
	writeVarInt(pi, entity_id);

	return 0;
}

// C->S Player Input
int cs_playerInput(const uint8_t pi)
{
	constexpr uint8_t SNEAKING_BIT = 0x20;
	const uint8_t flags = readByte(pi);

	// Set or clear sneaking flag
	players[pi].sneaking = (flags & SNEAKING_BIT) != 0;

	broadcastPlayerMetadata(pi);

	return 0;
}

// C->S Player Command
int cs_playerCommand(const uint8_t pi)
{
	readVarInt(pi); // Ignore entity ID
	const uint8_t action = readByte(pi);
	readVarInt(pi); // Ignore "Jump Boost" value

	// Handle sprinting
	if (action == 1)
		players[pi].sprinting = true;
	else if (action == 2)
		players[pi].sprinting = false;

	broadcastPlayerMetadata(pi);

	return 0;
}

// S->C Pickup Item (take_item_entity)
int sc_pickupItem(const uint8_t pi, const int collected, const int collector, const uint8_t count)
{
	writeVarInt(pi, 1 + sizeVarInt(collected) + sizeVarInt(collector) + sizeVarInt(count));
	writeByte(pi, 0x75);

	writeVarInt(pi, collected);
	writeVarInt(pi, collector);
	writeVarInt(pi, count);

	return 0;
}

// C->S Player Loaded
int cs_playerLoaded(const uint8_t pi)
{
	// Redirect handling to player join procedure
	handlePlayerJoin(pi);

	return 0;
}

// S->C Registry Data (multiple packets) and Update Tags (configuration, multiple packets)
int sc_registries(const uint8_t pi)
{
	printf("Sending Registries\n\n");
	send_all(pi, registries_bin, sizeof(registries_bin));

	printf("Sending Tags\n\n");
	send_all(pi, tags_bin, sizeof(tags_bin));

	return 0;
}
