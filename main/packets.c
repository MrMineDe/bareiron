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

bool cs_clientInformation(const int client_fd)
{
	int tmp;
	printf("Received Client Information:\n");
	readString(client_fd);
	if (recv_count == -1)
		return 1;
	printf("  Locale: %s\n", recv_buffer);
	tmp = readByte(client_fd);
	if (recv_count == -1)
		return 1;
	printf("  View distance: %d\n", tmp);
	tmp = readVarInt(client_fd);
	if (recv_count == -1)
		return 1;
	printf("  Chat mode: %d\n", tmp);
	tmp = readByte(client_fd);
	if (recv_count == -1)
		return 1;
	if (tmp)
		printf("  Chat colors: on\n");
	else
		printf("  Chat colors: off\n");
	tmp = readByte(client_fd);
	if (recv_count == -1)
		return 1;
	printf("  Skin parts: %d\n", tmp);
	tmp = readVarInt(client_fd);
	if (recv_count == -1)
		return 1;
	if (tmp)
		printf("  Main hand: right\n");
	else
		printf("  Main hand: left\n");
	tmp = readByte(client_fd);
	if (recv_count == -1)
		return 1;
	if (tmp)
		printf("  Text filtering: on\n");
	else
		printf("  Text filtering: off\n");
	tmp = readByte(client_fd);
	if (recv_count == -1)
		return 1;
	if (tmp)
		printf("  Allow listing: on\n");
	else
		printf("  Allow listing: off\n");
	tmp = readVarInt(client_fd);
	if (recv_count == -1)
		return 1;
	printf("  Particles: %d\n\n", tmp);
	return 0;
}

// S->C Clientbound Known Packs
// TODO needed?
bool sc_knownPacks(int client_fd)
{
	printf("Sending Server's Known Packs\n\n");
	constexpr char known_packs[] = { 0x0e, 0x01, 0x09, 0x6d, 0x69, 0x6e, 0x65, 0x63,
			       0x72, 0x61, 0x66, 0x74, 0x04, 0x63, 0x6f, 0x72,
			       0x65, 0x06, 0x31, 0x2e, 0x32, 0x31, 0x2e, 0x38 };
	writeVarInt(client_fd, 24);
	return send_all(&client_fd, &known_packs, 24) == -1;
}

// C->S Serverbound Plugin Message
bool cs_pluginMessage(const int client_fd)
{
	printf("Received Plugin Message:\n");
	readString(client_fd);
	if (recv_count == -1)
		return EXIT_FAILURE;
	printf("  Channel: \"%s\"\n", recv_buffer);
	if (strcmp((char *)recv_buffer, "minecraft:brand") == 0) {
		readString(client_fd);
		if (recv_count == -1)
			return EXIT_FAILURE;
		printf("  Brand: \"%s\"\n", recv_buffer);
	}
	printf("\n");
	return EXIT_SUCCESS;
}

// TODO can this function even fail?
bool cs_movePlayerStatusOnly(const int client_fd, const enum PacketIdPlay id) {
	double	x, y, z;
	float	yaw, pitch;
	uint8_t on_ground;

	// Read player position (and rotation)
	if (id == PP_move_player_pos)
		cs_setPlayerPosition(client_fd, &x, &y, &z, &on_ground);
	else if (id == PP_move_player_rot)
		cs_setPlayerRotation(client_fd, &yaw, &pitch, &on_ground);
	else if (id == PP_move_player_status_only)
		cs_setPlayerMovementFlags(client_fd, &on_ground);
	else // PP_move_player_pos_rot
		cs_setPlayerPositionAndRotation(client_fd, &x, &y, &z, &yaw, &pitch,
						&on_ground);

	PlayerData *player;
	if (getPlayerData(client_fd, &player))
		return EXIT_FAILURE; // TODO proper error handling here

	const uint8_t block_feet = getBlockAt(player->x, player->y, player->z);
	const uint8_t swimming   = block_feet >= B_water && block_feet < B_water + 8;

	// Handle fall damage
	if (on_ground) {
		const int16_t damage = player->grounded_y - player->y - 3;
		if (damage > 0 && (GAMEMODE == GAMEMODE_SURVIVAL || GAMEMODE == GAMEMODE_ADVENTURE) && !swimming) {
			hurtEntity(client_fd, -1, D_fall, damage);
		}
		player->grounded_y = player->y;
	} else if (swimming) {
		player->grounded_y = player->y;
	}

	// Don't continue if all we got were flags
	if (id == PP_move_player_status_only)
		return EXIT_SUCCESS;

	// Update rotation in player data (if applicable)
	if (id != PP_move_player_pos) {
		player->yaw   = ((short)(yaw + 540) % 360 - 180) * 127 / 180;
		player->pitch = pitch / 90.0f * 127.0f;
	}

	// Whether to broadcast player position to other players
	bool should_broadcast = true;

	// If applicable, tie movement updates to the tickrate by using
	// a flag that gets reset on every tick. It might sound better
	// to just make the tick handler broadcast position updates, but
	// then we lose precision. While position is stored using integers,
	// here the client gives us doubles and floats directly.
	if (!BROADCAST_ALL_MOVEMENT) {
		should_broadcast = !(player->movement_update_cooldown);
		if (should_broadcast)
			player->movement_update_cooldown = true;
	}

	// If applicable, broadcast only every client_count-th movement update
	if (SCALE_MOVEMENT_UPDATES_TO_PLAYER_COUNT) {
		if (++player->packets_since_update[0] < client_count) {
			should_broadcast = false;
		} else {
			// Note that this does not explicitly set should_broadcast to true
			// This allows the above BROADCAST_ALL_MOVEMENT check to compound
			// Whether that's ever favorable is up for debate
			player->packets_since_update[0] = 0;
		}
	}

	if (should_broadcast) {
		// If the packet had no rotation data, calculate it from player data
		if (id == 0x1D) {
			yaw   = player->yaw * 180 / 127;
			pitch = player->pitch * 90 / 127;
		}
		// Send current position data to all connected players
		for (int i = 0; i < MAX_PLAYERS; i++) {
			if (players[i].client_fd == -1)
				continue;
			if (players[i].client_loading)
				continue;
			if (players[i].client_fd == client_fd)
				continue;
			if (id == 0x1F) {
				sc_updateEntityRotation(players[i].client_fd,
							client_fd, player->yaw,
							player->pitch);
			} else {
				sc_teleportEntity(players[i].client_fd,
						  client_fd, x, y, z, yaw, pitch);
			}
			sc_setHeadRotation(players[i].client_fd, client_fd,
					   player->yaw);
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
	if (player->saturation == 0) {
		if (player->hunger > 0)
			player->hunger--;
		player->saturation = 200;
		sc_setHealth(client_fd, player->health, player->hunger,
			     player->saturation);
	} else if (player->sprinting) {
		player->saturation -= 1;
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
	short dx = _x - (player->x < 0 ? player->x - 16 : player->x) / 16;
	short dz = _z - (player->z < 0 ? player->z - 16 : player->z) / 16;

	// Prevent players from leaving the world
	if (cy < 0) {
		cy		   = 0;
		player->grounded_y = 0;
		sc_synchronizePlayerPosition(client_fd, cx, 0, cz,
					     player->yaw * 180 / 127,
					     player->pitch * 90 / 127);
	} else if (cy > 255) {
		cy = 255;
		sc_synchronizePlayerPosition(client_fd, cx, 255, cz,
					     player->yaw * 180 / 127,
					     player->pitch * 90 / 127);
	}

	// Update position in player data
	player->x = cx;
	player->y = cy;
	player->z = cz;

	// Exit early if no chunk borders were crossed
	if (dx == 0 && dz == 0)
		return EXIT_SUCCESS;

	// Check if the player has recently been in this chunk
	bool found = false;
	for (int i = 0; i < VISITED_HISTORY; i++) {
		if (player->visited_x[i] == _x && player->visited_z[i] == _z) {
			found = true;
			break;
		}
	}
	if (found)
		return EXIT_SUCCESS;

	// Update player's recently visited chunks
	for (int i = 0; i < VISITED_HISTORY - 1; i++) {
		player->visited_x[i] = player->visited_x[i + 1];
		player->visited_z[i] = player->visited_z[i + 1];
	}
	player->visited_x[VISITED_HISTORY - 1] = _x;
	player->visited_z[VISITED_HISTORY - 1] = _z;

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

	sc_setCenterChunk(client_fd, _x, _z);

	int count = 0;
	while (dx != 0) {
		sc_chunkDataAndUpdateLight(client_fd, _x + dx * VIEW_DISTANCE, _z);
		count++;
		for (int i = 1; i <= VIEW_DISTANCE; i++) {
			sc_chunkDataAndUpdateLight(client_fd,
						   _x + dx * VIEW_DISTANCE, _z - i);
			sc_chunkDataAndUpdateLight(client_fd,
						   _x + dx * VIEW_DISTANCE, _z + i);
			count += 2;
		}
		dx += dx > 0 ? -1 : 1;
	}
	while (dz != 0) {
		sc_chunkDataAndUpdateLight(client_fd, _x, _z + dz * VIEW_DISTANCE);
		count++;
		for (int i = 1; i <= VIEW_DISTANCE; i++) {
			sc_chunkDataAndUpdateLight(client_fd, _x - i,
						   _z + dz * VIEW_DISTANCE);
			sc_chunkDataAndUpdateLight(client_fd, _x + i,
						   _z + dz * VIEW_DISTANCE);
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
bool sc_sendPluginMessage(int client_fd, const char *const channel, const uint8_t *const data, const size_t data_len)
{
	printf("Sending Plugin Message\n\n");
	const int channel_len = (int)strlen(channel);

	writeVarInt(client_fd,
		    1 + sizeVarInt(channel_len) + channel_len + sizeVarInt(data_len) + data_len);
	writeByte(client_fd, 0x01);

	writeVarInt(client_fd, channel_len);
	send_all(&client_fd, channel, channel_len);

	writeVarInt(client_fd, data_len);
	return send_all(&client_fd, data, data_len) == -1; 
}

// S->C Finish Configuration
bool sc_finishConfiguration(const int client_fd)
{
	writeVarInt(client_fd, 1);
	return writeVarInt(client_fd, 0x03);
}

// S->C Login (play)
bool sc_loginPlay(int client_fd)
{
	writeVarInt(client_fd, 47 + sizeVarInt(MAX_PLAYERS) + sizeVarInt(VIEW_DISTANCE) * 2);
	writeByte(client_fd, 0x2B);
	// entity id
	writeUint32(client_fd, client_fd);
	// hardcore
	writeByte(client_fd, false);
	// dimensions
	writeVarInt(client_fd, 1);
	writeVarInt(client_fd, 9);
	constexpr char dimension[] = "overworld";
	send_all(&client_fd, dimension, 9);
	// maxplayers
	writeVarInt(client_fd, MAX_PLAYERS);
	// view distance
	writeVarInt(client_fd, VIEW_DISTANCE);
	// sim distance
	writeVarInt(client_fd, VIEW_DISTANCE);
	// reduced debug info
	writeByte(client_fd, 0);
	// respawn screen
	writeByte(client_fd, true);
	// limited crafting
	writeByte(client_fd, false);
	// dimension id (from server-sent registries)
	// the server only sends "overworld"
	writeVarInt(client_fd, 0);
	// dimension name
	writeVarInt(client_fd, 9);
	send_all(&client_fd, dimension, 9);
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
	// secure chat
	return writeByte(client_fd, 0) == -1;
}

// S->C Synchronize Player Position
bool sc_synchronizePlayerPosition(const int client_fd, const double x, const double y, const double z, const float yaw,
				 const float pitch)
{
	writeVarInt(client_fd, 61 + sizeVarInt(-1));
	writeByte(client_fd, 0x41);

	// Teleport ID
	writeVarInt(client_fd, -1);

	// Position
	writeDouble(client_fd, x);
	writeDouble(client_fd, y);
	writeDouble(client_fd, z);

	// Velocity
	writeDouble(client_fd, 0);
	writeDouble(client_fd, 0);
	writeDouble(client_fd, 0);

	// Angles (Yaw/Pitch)
	writeFloat(client_fd, yaw);
	writeFloat(client_fd, pitch);

	// Flags
	return writeUint32(client_fd, 0) == -1;
}

// S->C Set Default Spawn Position
bool sc_setDefaultSpawnPosition(const int client_fd, const int64_t x, const int64_t y, const int64_t z)
{
	writeVarInt(client_fd, sizeVarInt(0x5A) + 12);
	writeVarInt(client_fd, 0x5A);

	writeUint64(client_fd, ((x & 0x3FFFFFF) << 38) | ((z & 0x3FFFFFF) << 12) | (y & 0xFFF));
	return writeFloat(client_fd, 0) == -1;
}

// S->C Player Abilities (clientbound)
bool sc_playerAbilities(const int client_fd, const uint8_t flags)
{
	writeVarInt(client_fd, 10);
	writeByte(client_fd, 0x39);

	writeByte(client_fd, flags);
	writeFloat(client_fd, 0.05f);
	return writeFloat(client_fd, 0.1f) == -1;
}

// S->C Update Time
bool sc_updateTime(const int client_fd, const uint64_t ticks)
{
	writeVarInt(client_fd, 18);
	writeVarInt(client_fd, 0x6A);

	const uint64_t world_age = get_program_time() / 50000;
	writeUint64(client_fd, world_age);
	writeUint64(client_fd, ticks);
	return writeByte(client_fd, true) == -1;
}

// S->C Game Event 13 (Start waiting for level chunks)
bool sc_startWaitingForChunks(const int client_fd)
{
	writeVarInt(client_fd, 6);
	writeByte(client_fd, 0x22);
	writeByte(client_fd, 13);
	return writeUint32(client_fd, 0) == -1;
}

// S->C Set Center Chunk
bool sc_setCenterChunk(const int client_fd, const int x, const int y)
{
	writeVarInt(client_fd, 1 + sizeVarInt(x) + sizeVarInt(y));
	writeByte(client_fd, 0x57);
	writeVarInt(client_fd, x);
	return writeVarInt(client_fd, y);
}

// S->C Chunk Data and Update Light
bool sc_chunkDataAndUpdateLight(int client_fd, const int _x, const int _z)
{
	const int chunk_data_size =
		(4101 + sizeVarInt(256) + sizeof(network_block_palette)) * 20 + 6 * 12;
	const int light_data_size = 14 + (sizeVarInt(2048) + 2048) * 26;

	writeVarInt(client_fd,
		    11 + sizeVarInt(chunk_data_size) + chunk_data_size + light_data_size);
	writeByte(client_fd, 0x27);

	writeUint32(client_fd, _x);
	writeUint32(client_fd, _z);

	writeVarInt(client_fd, 0); // omit heightmaps

	writeVarInt(client_fd, chunk_data_size);

	const int x = _x * 16, z = _z * 16;
	int y;

	// send 4 chunk sections (up to Y=0) with no blocks
	for (int i = 0; i < 4; i++) {
		writeUint16(client_fd, 4096); // block count
		writeByte(client_fd, 0); // block bits
		writeVarInt(client_fd, 85); // block palette (bedrock)
		writeByte(client_fd, 0); // biome bits
		writeByte(client_fd, 0); // biome palette
	}
	// yield to idle task
	task_yield();

	// send chunk sections
	for (int i = 0; i < 20; i++) {
		y = i * 16;
		writeUint16(client_fd, 4096); // block count
		writeByte(client_fd, 8); // bits per entry
		writeVarInt(client_fd, 256); // block palette length
		// block palette as varint buffer
		send_all(&client_fd, network_block_palette, sizeof(network_block_palette));
		// chunk section buffer
		const uint8_t biome = buildChunkSection(x, y, z);
		send_all(&client_fd, chunk_section, 4096);
		// biome data
		writeByte(client_fd, 0); // bits per entry
		writeByte(client_fd, biome); // biome palette
		// yield to idle task
		task_yield();
	}

	// send 8 chunk sections (up to Y=192) with no blocks
	for (int i = 0; i < 8; i++) {
		writeUint16(client_fd, 4096); // block count
		writeByte(client_fd, 0); // block bits
		writeVarInt(client_fd, 0); // block palette (air)
		writeByte(client_fd, 0); // biome bits
		writeByte(client_fd, 0); // biome palette
	}
	// yield to idle task
	task_yield();

	writeVarInt(client_fd, 0); // omit block entities

	// light data
	writeVarInt(client_fd, 1);
	writeUint64(client_fd, 0b11111111111111111111111111);
	writeVarInt(client_fd, 0);
	writeVarInt(client_fd, 0);
	writeVarInt(client_fd, 0);

	// sky light array
	writeVarInt(client_fd, 26);
	for (int i = 0; i < 2048; i++)
		chunk_section[i] = 0xFF;
	for (int i = 2048; i < 4096; i++)
		chunk_section[i] = 0;
	for (int i = 0; i < 8; i++) {
		writeVarInt(client_fd, 2048);
		send_all(&client_fd, chunk_section + 2048, 2048);
	}
	for (int i = 0; i < 18; i++) {
		writeVarInt(client_fd, 2048);
		send_all(&client_fd, chunk_section, 2048);
	}
	// don't send block light
	if (writeVarInt(client_fd, 0)) return EXIT_FAILURE;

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
		if(sc_blockUpdate(client_fd, block_changes[i].x, block_changes[i].y,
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
bool sc_setContainerSlot(const int client_fd, const int window_id, const uint16_t slot, const uint8_t count, const uint16_t item)
{
	writeVarInt(client_fd, 1 + sizeVarInt(window_id) + 1 + 2 + sizeVarInt(count) +
				       (count > 0 ? sizeVarInt(item) + 2 : 0));
	writeByte(client_fd, 0x14);

	writeVarInt(client_fd, window_id);
	writeVarInt(client_fd, 0);
	writeUint16(client_fd, slot);

	if (writeVarInt(client_fd, count)) return EXIT_FAILURE;

	if (count > 0) {
		writeVarInt(client_fd, item);
		writeVarInt(client_fd, 0);
		return writeVarInt(client_fd, 0);
	}
	return EXIT_SUCCESS;
}

// S->C Block Update
bool sc_blockUpdate(const int client_fd, const int64_t x, const int64_t y, const int64_t z, const uint8_t block)
{
	writeVarInt(client_fd, 9 + sizeVarInt(block_palette[block]));
	writeByte(client_fd, 0x08);
	writeUint64(client_fd, ((x & 0x3FFFFFF) << 38) | ((z & 0x3FFFFFF) << 12) | (y & 0xFFF));
	return writeVarInt(client_fd, block_palette[block]);
}

// S->C Acknowledge Block Change
bool sc_acknowledgeBlockChange(const int client_fd, const int sequence)
{
	writeVarInt(client_fd, 1 + sizeVarInt(sequence));
	writeByte(client_fd, 0x04);
	return writeVarInt(client_fd, sequence);
}

// C->S Player Action
bool cs_playerAction(const int client_fd)
{
	const uint8_t action = readByte(client_fd);

	const int64_t pos = readInt64(client_fd);
	const int	x   = pos >> 38;
	const int	y   = pos << 52 >> 52;
	const int	z   = pos << 26 >> 38;

	readByte(client_fd); // ignore face

	const int sequence = readVarInt(client_fd);
	sc_acknowledgeBlockChange(client_fd, sequence);

	PlayerData *player;
	if (getPlayerData(client_fd, &player))
		return EXIT_FAILURE;

	handlePlayerAction(player, action, x, y, z);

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
int cs_clickContainer(const int client_fd)
{
	const int window_id = readVarInt(client_fd);

	readVarInt(client_fd); // ignore state id

	const int16_t clicked_slot = readInt16(client_fd);
	const uint8_t button	     = readByte(client_fd);
	const uint8_t mode	     = readVarInt(client_fd);

	const int changes_count = readVarInt(client_fd);

	PlayerData *player;
	if (getPlayerData(client_fd, &player))
		return 1;

	bool apply_changes = true;
	// prevent dropping items
	if (mode == 4 && clicked_slot != -999) {
		// when using drop button, re-sync the respective slot
		uint8_t slot = clientSlotToServerSlot(window_id, clicked_slot);
		sc_setContainerSlot(client_fd, window_id, clicked_slot,
				    player->inventory_count[slot], player->inventory_items[slot]);
		apply_changes = false;
	} else if (mode == 0 && clicked_slot == -999) {
		// when clicking outside inventory, return the dropped item to the player
		if (button == 0) {
			givePlayerItem(player, player->flagval_16, player->flagval_8);
			player->flagval_16 = 0;
			player->flagval_8  = 0;
		} else {
			givePlayerItem(player, player->flagval_16, 1);
			player->flagval_8 -= 1;
			if (player->flagval_8 == 0)
				player->flagval_16 = 0;
		}
		apply_changes = false;
	}

	uint8_t	 slot, count, craft = false;
	uint16_t item;
	int	 tmp;

	uint16_t *p_item;
	uint8_t	 *p_count;

	// See the handlePlayerUseItem function for more info on this hack
	uint8_t *storage_ptr; // Only used when ALLOW_CHESTS == true
	if (ALLOW_CHESTS)
		memcpy(&storage_ptr, player->craft_items, sizeof(storage_ptr));

	for (int i = 0; i < changes_count; i++) {
		slot = clientSlotToServerSlot(window_id, readUint16(client_fd));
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
			if (slot > 40 && player->craft_items_lock)
				return 1;
			p_item	= &player->inventory_items[slot];
			p_count = &player->inventory_count[slot];
		}

		if (!readByte(client_fd)) { // no item?
			if (slot != 255 && apply_changes) {
				*p_item	 = 0;
				*p_count = 0;
				if (ALLOW_CHESTS && window_id == 2 && slot > 40)
					broadcastChestUpdate(client_fd, storage_ptr, 0, 0,
							     slot - 41);
			}
			continue;
		}

		item  = readVarInt(client_fd);
		count = (uint8_t)readVarInt(client_fd);

		// ignore components
		readLengthPrefixedData(client_fd);
		readLengthPrefixedData(client_fd);

		if (count > 0 && apply_changes) {
			*p_item	 = item;
			*p_count = count;
			if (ALLOW_CHESTS && window_id == 2 && slot > 40) {
				broadcastChestUpdate(client_fd, storage_ptr, item, count,
						     slot - 41);
			}
		}
	}

	// window 0 is player inventory, window 12 is crafting table
	if (craft && (window_id == 0 || window_id == 12)) {
		getCraftingOutput(player, &count, &item);
		sc_setContainerSlot(client_fd, window_id, 0, count, item);
	} else if (window_id == 14) { // furnace
		getSmeltingOutput(player);
		for (int i = 0; i < 3; i++) {
			sc_setContainerSlot(client_fd, window_id, i, player->craft_count[i],
					    player->craft_items[i]);
		}
	}

	// assign cursor-carried item slot
	if (readByte(client_fd)) {
		player->flagval_16 = readVarInt(client_fd);
		player->flagval_8  = readVarInt(client_fd);
		// ignore components
		readLengthPrefixedData(client_fd);
		readLengthPrefixedData(client_fd);
	} else {
		player->flagval_16 = 0;
		player->flagval_8  = 0;
	}

	return 0;
}

// S->C Set Cursor Item
int sc_setCursorItem(const int client_fd, const uint16_t item, const uint8_t count)
{
	writeVarInt(client_fd, 1 + sizeVarInt(count) + (count != 0 ? sizeVarInt(item) + 2 : 0));
	writeByte(client_fd, 0x59);

	writeVarInt(client_fd, count);
	if (count == 0)
		return 0;

	writeVarInt(client_fd, item);

	// Skip components
	writeByte(client_fd, 0);
	writeByte(client_fd, 0);

	return 0;
}

// C->S Set Player Position And Rotation
int cs_setPlayerPositionAndRotation(const int client_fd, double *const x, double *const y, double *const z, float *const yaw,
				    float *const pitch, uint8_t *const on_ground)
{
	*x = readDouble(client_fd);
	*y = readDouble(client_fd);
	*z = readDouble(client_fd);

	*yaw   = readFloat(client_fd);
	*pitch = readFloat(client_fd);

	*on_ground = readByte(client_fd) & 0x01;

	return 0;
}

// C->S Set Player Position
int cs_setPlayerPosition(const int client_fd, double *const x, double *const y, double *const z, uint8_t *const on_ground)
{
	*x = readDouble(client_fd);
	*y = readDouble(client_fd);
	*z = readDouble(client_fd);

	*on_ground = readByte(client_fd) & 0x01;

	return 0;
}

// C->S Set Player Rotation
int cs_setPlayerRotation(const int client_fd, float *const yaw, float *const pitch, uint8_t *const on_ground)
{
	*yaw   = readFloat(client_fd);
	*pitch = readFloat(client_fd);

	*on_ground = readByte(client_fd) & 0x01;

	return 0;
}

int cs_setPlayerMovementFlags(const int client_fd, uint8_t *const on_ground)
{
	*on_ground = readByte(client_fd) & 0x01;

	PlayerData *player;
	if (!getPlayerData(client_fd, &player))
		broadcastPlayerMetadata(player);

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
int sc_setHeldItem(const int client_fd, const uint8_t slot)
{
	writeVarInt(client_fd, sizeVarInt(0x62) + 1);
	writeVarInt(client_fd, 0x62);

	writeByte(client_fd, slot);

	return 0;
}

// C->S Close Container (serverbound)
int cs_closeContainer(const int client_fd)
{
	const uint8_t window_id = readVarInt(client_fd);

	PlayerData *player;
	if (getPlayerData(client_fd, &player))
		return 1;

	// return all items in crafting slots to the player
	// or, in the case of chests, simply clear the storage pointer
	for (uint8_t i = 0; i < 9; i++) {
		if (window_id != 2) {
			givePlayerItem(player, player->craft_items[i], player->craft_count[i]);
			const uint8_t client_slot = serverSlotToClientSlot(window_id, 41 + i);
			if (client_slot != 255)
				sc_setContainerSlot(player->client_fd, window_id, client_slot, 0,
						    0);
		}
		player->craft_items[i] = 0;
		player->craft_count[i] = 0;
		// Unlock craft_items
		player->craft_items_lock = false;
	}

	givePlayerItem(player, player->flagval_16, player->flagval_8);
	sc_setCursorItem(client_fd, 0, 0);
	player->flagval_16 = 0;
	player->flagval_8  = 0;

	return 0;
}

// S->C Player Info Update, "Add Player" action
int sc_playerInfoUpdateAddPlayer(const int client_fd, const PlayerData player)
{
	writeVarInt(client_fd, 21 + strlen(player.name)); // Packet length
	writeByte(client_fd, 0x3F); // Packet ID

	writeByte(client_fd, 0x01); // EnumSet: Add Player
	writeByte(client_fd, 1); // Player count (1 per packet)

	// Player UUID
	send_all(client_fd, player.uuid, 16);
	// Player name
	writeByte(client_fd, strlen(player.name));
	send_all(client_fd, player.name, strlen(player.name));
	// Properties (don't send any)
	writeByte(client_fd, 0);

	return 0;
}

// S->C Spawn Entity
int sc_spawnEntity(const int client_fd, const int id, const uint8_t *const uuid, const enum Entity type, const double x, const double y, const double z,
		   const uint8_t yaw, const uint8_t pitch)
{
	writeVarInt(client_fd, 51 + sizeVarInt(id) + sizeVarInt(type));
	writeByte(client_fd, 0x01);

	writeVarInt(client_fd, id); // Entity ID
	send_all(client_fd, uuid, 16); // Entity UUID
	writeVarInt(client_fd, type);

	// Position
	writeDouble(client_fd, x);
	writeDouble(client_fd, y);
	writeDouble(client_fd, z);

	// Angles
	writeByte(client_fd, pitch);
	writeByte(client_fd, yaw);
	writeByte(client_fd, yaw);

	// Data - mostly unused
	writeByte(client_fd, 0);

	// Velocity
	writeUint16(client_fd, 0);
	writeUint16(client_fd, 0);
	writeUint16(client_fd, 0);

	return 0;
}

// S->C Set Entity Metadata
int sc_setEntityMetadata(const int client_fd, const int id, const EntityData *const metadata, const size_t length)
{
	const int entity_metadata_size = sizeEntityMetadata(metadata, length);
	if (entity_metadata_size == -1)
		return 1;

	writeVarInt(client_fd, 2 + sizeVarInt(id) + entity_metadata_size);
	writeByte(client_fd, 0x5C);

	writeVarInt(client_fd, id); // Entity ID

	for (size_t i = 0; i < length; i++) {
		const EntityData *const data = &metadata[i];
		writeEntityData(client_fd, data);
	}

	writeByte(client_fd, 0xFF); // End

	return 0;
}

// S->C Spawn Entity (from PlayerData)
int sc_spawnEntityPlayer(const int client_fd, const PlayerData player)
{
	return sc_spawnEntity(client_fd, player.client_fd, player.uuid, E_player,
			      player.x > 0 ? (double)player.x + 0.5 : (double)player.x - 0.5,
			      player.y,
			      player.z > 0 ? (double)player.z + 0.5 : (float)player.z - 0.5,
			      player.yaw, player.pitch);
}

// S->C Entity Animation
int sc_entityAnimation(const int client_fd, const int id, const uint8_t animation)
{
	writeVarInt(client_fd, 2 + sizeVarInt(id));
	writeByte(client_fd, 0x02);

	writeVarInt(client_fd, id); // Entity ID
	writeByte(client_fd, animation); // Animation

	return 0;
}

// S->C Teleport Entity
int sc_teleportEntity(const int client_fd, const int id, const double x, const double y, const double z, const float yaw, const float pitch)
{
	// Packet length and ID
	writeVarInt(client_fd, 58 + sizeVarInt(id));
	writeByte(client_fd, 0x1F);

	// Entity ID
	writeVarInt(client_fd, id);
	// Position
	writeDouble(client_fd, x);
	writeDouble(client_fd, y);
	writeDouble(client_fd, z);
	// Velocity
	writeUint64(client_fd, 0);
	writeUint64(client_fd, 0);
	writeUint64(client_fd, 0);
	// Angles
	writeFloat(client_fd, yaw);
	writeFloat(client_fd, pitch);
	// On ground flag
	writeByte(client_fd, 1);

	return 0;
}

// S->C Set Head Rotation
int sc_setHeadRotation(const int client_fd, const int id, const uint8_t yaw)
{
	// Packet length and ID
	writeByte(client_fd, 2 + sizeVarInt(id));
	writeByte(client_fd, 0x4C);
	// Entity ID
	writeVarInt(client_fd, id);
	// Head yaw
	writeByte(client_fd, yaw);

	return 0;
}

// S->C Set Head Rotation
int sc_updateEntityRotation(const int client_fd, const int id, const uint8_t yaw, const uint8_t pitch)
{
	// Packet length and ID
	writeByte(client_fd, 4 + sizeVarInt(id));
	writeByte(client_fd, 0x31);
	// Entity ID
	writeVarInt(client_fd, id);
	// Angles
	writeByte(client_fd, yaw);
	writeByte(client_fd, pitch);
	// "On ground" flag
	writeByte(client_fd, 1);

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
int sc_setHealth(const int client_fd, const uint8_t health, const uint8_t food, const uint16_t saturation)
{
	writeVarInt(client_fd, 9 + sizeVarInt(food));
	writeByte(client_fd, 0x61);

	writeFloat(client_fd, (float)health);
	writeVarInt(client_fd, food);
	writeFloat(client_fd, (float)(saturation - 200) / 500.0f);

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
int cs_clientStatus(const int client_fd)
{
	const uint8_t id = readByte(client_fd);

	PlayerData *player;
	if (getPlayerData(client_fd, &player))
		return 1;

	if (id == 0) {
		sc_respawn(client_fd);
		resetPlayerData(player);
		spawnPlayer(player);
	}

	return 0;
}

// S->C System Chat
int sc_systemChat(const int client_fd, const char *const message, const uint16_t len)
{
	writeVarInt(client_fd, 5 + len);
	writeByte(client_fd, 0x72);

	// String NBT tag
	writeByte(client_fd, 8);
	writeUint16(client_fd, len);
	send_all(client_fd, message, len);

	// Is action bar message?
	writeByte(client_fd, false);

	return 0;
}

// C->S Chat Message
int cs_chat(const int client_fd)
{
	// To be safe, cap messages to 32 bytes before the buffer length
	readStringN(client_fd, 224);

	PlayerData *player;
	if (getPlayerData(client_fd, &player))
		return 1;

	const size_t	message_len = strlen((char *)recv_buffer);
	const uint8_t name_len    = strlen(player->name);

	if (recv_buffer[0] != '!') { // Standard chat message

		// Shift message contents forward to make space for player name tag
		memmove(recv_buffer + name_len + 3, recv_buffer, message_len + 1);
		// Copy player name to index 1
		memcpy(recv_buffer + 1, player->name, name_len);
		// Surround player name with brackets and a space
		recv_buffer[0]		  = '<';
		recv_buffer[name_len + 1] = '>';
		recv_buffer[name_len + 2] = ' ';

		// Forward message to all connected players
		for (int i = 0; i < MAX_PLAYERS; i++) {
			if (players[i].client_fd == -1)
				continue;
			if (players[i].client_loading)
				continue;
			sc_systemChat(players[i].client_fd, (char *)recv_buffer,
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
			sc_systemChat(client_fd, "§7Usage: !msg <player> <message>", 33);
			goto cleanup;
		}

		// Query the target player
		const PlayerData *const target = getPlayerByName(target_offset, target_end_offset, recv_buffer);
		if (target == NULL) {
			sc_systemChat(client_fd, "Player not found", 16);
			goto cleanup;
		}

		// Format output as a vanilla whisper
		const int name_len = strlen(player->name);
		const int text_len = message_len - text_offset;
		memmove(recv_buffer + name_len + 24, recv_buffer + text_offset, text_len);
		snprintf((char *)recv_buffer, sizeof(recv_buffer),
			 "§7§o%s whispers to you:", player->name);
		recv_buffer[name_len + 23] = ' ';
		// Send message to target player
		sc_systemChat(target->client_fd, (char *)recv_buffer,
			      (uint16_t)(name_len + 24 + text_len));

		// Format output for sending player
		const int target_len = target_end_offset - target_offset;
		memmove(recv_buffer + target_len + 23, recv_buffer + name_len + 24, text_len);
		snprintf((char *)recv_buffer, sizeof(recv_buffer),
			 "§7§oYou whisper to %s:", target->name);
		recv_buffer[target_len + 22] = ' ';
		// Report back to sending player
		sc_systemChat(client_fd, (char *)recv_buffer,
			      (uint16_t)(target_len + 23 + text_len));

		goto cleanup;
	}

	if (!strncmp((char *)recv_buffer, "!help", 5)) {
		// Send command guide
		constexpr char help_msg[] = "§7Commands:\n"
					"  !msg <player> <message> - Send a private message\n"
					"  !help - Show this help message";
		sc_systemChat(client_fd, (char *)help_msg, (uint16_t)sizeof(help_msg) - 1);
		goto cleanup;
	}

	// Handle fall-through case
	sc_systemChat(client_fd, "§7Unknown command", 18);

cleanup:
	readUint64(client_fd); // Ignore timestamp
	readUint64(client_fd); // Ignore salt
	// Ignore signature (if any)
	const uint8_t has_signature = readByte(client_fd);
	if (has_signature)
		recv_all(client_fd, recv_buffer, 256, false);
	readVarInt(client_fd); // Ignore message count
	// Ignore acknowledgement bitmask and checksum
	recv_all(client_fd, recv_buffer, 4, false);

	return 0;
}

// C->S Interact
// TODO create enum for this 'type'
int cs_interact(const int client_fd)
{
	const int	entity_id = readVarInt(client_fd);
	const uint8_t type	  = readByte(client_fd);

	if (type == 2) {
		// Ignore target coordinates
		recv_all(client_fd, recv_buffer, 12, false);
	}
	if (type != 1) {
		// Ignore hand
		recv_all(client_fd, recv_buffer, 1, false);
	}

	// Ignore sneaking flag
	recv_all(client_fd, recv_buffer, 1, false);

	if (type == 0) { // Interact
		interactEntity(entity_id, client_fd);
	} else if (type == 1) { // Attack
		hurtEntity(entity_id, client_fd, D_generic, 1);
	}

	return 0;
}

// S->C Entity Event
int sc_entityEvent(const int client_fd, const int entity_id, const uint8_t status)
{
	writeVarInt(client_fd, 6);
	writeByte(client_fd, 0x1E);

	writeUint32(client_fd, entity_id);
	writeByte(client_fd, status);

	return 0;
}

// S->C Remove Entities, but for only one entity per packet
int sc_removeEntity(const int client_fd, const int entity_id)
{
	writeVarInt(client_fd, 2 + sizeVarInt(entity_id));
	writeByte(client_fd, 0x46);

	writeByte(client_fd, 1);
	writeVarInt(client_fd, entity_id);

	return 0;
}

// C->S Player Input
int cs_playerInput(const int client_fd)
{
	constexpr uint8_t SNEAKING_BIT = 0x20;
	const uint8_t flags = readByte(client_fd);

	PlayerData *player;
	if (getPlayerData(client_fd, &player))
		return 1;

	// Set or clear sneaking flag
	player->sneaking = (flags & SNEAKING_BIT) != 0;

	broadcastPlayerMetadata(player);

	return 0;
}

// C->S Player Command
int cs_playerCommand(const int client_fd)
{
	readVarInt(client_fd); // Ignore entity ID
	const uint8_t action = readByte(client_fd);
	readVarInt(client_fd); // Ignore "Jump Boost" value

	PlayerData *player;
	if (getPlayerData(client_fd, &player))
		return 1;

	// Handle sprinting
	if (action == 1)
		player->sprinting = true;
	else if (action == 2)
		player->sprinting = false;

	broadcastPlayerMetadata(player);

	return 0;
}

// S->C Pickup Item (take_item_entity)
int sc_pickupItem(const int client_fd, const int collected, const int collector, const uint8_t count)
{
	writeVarInt(client_fd,
		    1 + sizeVarInt(collected) + sizeVarInt(collector) + sizeVarInt(count));
	writeByte(client_fd, 0x75);

	writeVarInt(client_fd, collected);
	writeVarInt(client_fd, collector);
	writeVarInt(client_fd, count);

	return 0;
}

// C->S Player Loaded
int cs_playerLoaded(const int client_fd)
{
	PlayerData *player;
	if (getPlayerData(client_fd, &player))
		return 1;

	// Redirect handling to player join procedure
	handlePlayerJoin(player);

	return 0;
}

// S->C Registry Data (multiple packets) and Update Tags (configuration, multiple packets)
int sc_registries(const int client_fd)
{
	printf("Sending Registries\n\n");
	send_all(client_fd, registries_bin, sizeof(registries_bin));

	printf("Sending Tags\n\n");
	send_all(client_fd, tags_bin, sizeof(tags_bin));

	return 0;
}
