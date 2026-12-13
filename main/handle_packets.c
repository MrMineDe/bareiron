#include "procedures.h"
#include <stdio.h>
#include <stddef.h>

#include "globals.h"
#include "packets.h"
#include "tools.h"
#include <string.h>

/**
 * Routes an incoming packet to its packet handler or procedure.
 *
 * Full disclosure, I think this whole thing is a bit of a mess.
 * The packet handlers started out as having proper error checks and
 * handling, but that turned out to be very tedious and space/time
 * consuming, and didn't really help with resolving errors. Not to mention
 * that all those checks likely compound into a non-negligible performance
 * hit on embedded systems.
 *
 * I think the way forward would be to gut the return values of the packet
 * handlers, as most of them only ever return 0, and others aren't checked
 * here. The length discrepancy checks at the bottom already do a good job
 * at preventing this from derailing completely in case of a bad packet,
 * and I think leaning into those is fine.
 *
 * In other words, I think the sc_/cs_ handlers should be of type `void`,
 * and should simply return early when there's a failure that prevents the
 * server from handling a packet. Any data that's left unhandled/unread
 * will be caught by the length discrepancy checks. That's more or less
 * how it already works, just not explicitly.
 *
 * Why have I not done this yet? Well, I'm close to uploading the video,
 * and I don't want to risk refactoring anything this close to release.
 */
// TODO move enums to PascalCase
static void handlePacketHandshake(const uint8_t pi, const int length, const enum PacketIdHandshake id);
static void handlePacketStatus(const uint8_t pi, const int length, const enum PacketIdStatus id);
static void handlePacketLogin(const uint8_t pi, const int length, const enum PacketIdLogin id);
static void handlePacketConfiguration(const uint8_t pi, const int length, const enum PacketIdConfiguration id);
static void handlePacketPlay(const uint8_t pi, const int length, const enum PacketIdPlay id);
static void handlePacketBroken(const uint8_t pi, const int length, const uint8_t id, const enum CLIENT_STATE state);

// This function returns the new pi. handlePacketStatus can change pi
uint8_t handlePacket(const uint8_t pi, const int length, const uint8_t packet_id, const enum CLIENT_STATE state) 
{
	const uint64_t bytes_received_start = total_bytes_received;
	switch (state) {
	case CSTATE_NONE: {
		const enum PacketIdHandshake id = packet_id;
		handlePacketHandshake(client_fd, length, id);
		break;
	} case CSTATE_STATUS: {
		const enum PacketIdStatus id = packet_id;
		handlePacketStatus(client_fd, length, id);
		break;
	} case CSTATE_LOGIN: {
		const enum PacketIdLogin id = packet_id;
		handlePacketLogin(client_fd, length, id);
		break;
	} case CSTATE_TRANSFER: {
	 	break;
	} case CSTATE_CONFIGURATION: {
		const enum PacketIdConfiguration id = packet_id;
		handlePacketConfiguration(client_fd, length, id);
	 	break;
	} case CSTATE_PLAY: {
		const enum PacketIdPlay id = packet_id;
		handlePacketPlay(client_fd, length, id);
	 	break;
	} case CSTATE_NOT_ALLOCATED: [[fallthrough]];
	default: {
		unreachable();
	}}

	// Detect and fix incorrectly parsed packets
	const int processed_length = total_bytes_received - bytes_received_start;
	if (processed_length == length)
		return;

	if (length > processed_length) {
		discard_all(client_fd, length - processed_length, false);
	}

	if (DEV_LOG_LENGTH_DISCREPANCY && processed_length != 0) {
		printf("WARNING: Packet 0x");
		if (packet_id < 16)
			printf("0");
		printf("%X parsed incorrectly!\n  Expected: %d, parsed: %d\n\n", packet_id, length,
		       processed_length);
	}
	// I think this is redundant
	// if (DEV_LOG_UNKNOWN_PACKETS && processed_length == 0) {
	// 	printf("Unknown packet: 0x");
	// 	if (packet_id < 16)
	// 		printf("0");
	// 	printf("%X, length: %d, state: %d\n\n", packet_id, length, state);
	// }
	
	return pi;
}

static void handlePacketHandshake(const uint8_t pi, const int length, const enum PacketIdHandshake id) {
	switch (id) {
	case PH_intention: {
		cs_handshake(pi);
		break;
	} default: {
		handlePacketBroken(pi, length, id, CSTATE_NONE);
		break;
	}}
}

static void handlePacketStatus(const uint8_t pi, const int length, const enum PacketIdStatus id) {
	switch (id) {
	case PS_status_request: {
		sc_statusResponse(pi);
		break;
	} case PS_ping_request: {
		// No need for a packet handler, just echo back the long verbatim
		writeByte(pi, 9); // TODO magic numbers
		writeByte(pi, 0x01); // TODO as well
		writeUint64(pi, readUint64(pi));
		// Close connection after this
		recv_count = 0;
		return; // TODO
		break;
	} default: {
		handlePacketBroken(pi, length, id, CSTATE_STATUS);
		break;
	}}
}

// when knowing the uuid we can assign the connection to the right pi, if the player is not new
static uint8_t handlePacketLogin(uint8_t pi, const int length, const enum PacketIdLogin id) {
	switch(id) {
	case PL_hello: {
		uint8_t uuid[UUID_LEN];
		char	name[NAME_LEN];
		if(cs_loginStart(pi, uuid, name)) return; // TODO add error handling back
		pi = reservePlayerData(pi, uuid, name)) return;
		if(sc_loginSuccess(client_fd, uuid, name)) return;
		return pi;
		break;
	} case PL_key: {
		break;
	} case PL_custom_query_answer: {
		break;
	} case PL_login_acknowledged: {
		printf("Client Acknowledged Login\n\n");
		setClientState(client_fd, CSTATE_CONFIGURATION);
		break;
	} case PL_cookie_response: {
		break;
	} default: {
		handlePacketBroken(client_fd, length, id, CSTATE_LOGIN);
		break;
	}}
}

static void handlePacketConfiguration(const int client_fd, const int length, const enum PacketIdConfiguration id) {
	switch(id) {
	case PC_client_information: {
		if(cs_clientInformation(client_fd)) return; // TODO error handling
		if(sc_knownPacks(client_fd)) return;
		if(sc_registries(client_fd)) return;

		if (SEND_BRAND)
		        if(sc_sendPluginMessage(client_fd, "minecraft:brand", (uint8_t *)brand, brand_len)) return;

		break;
	} case PC_cookie_response: {
		break;
	} case PC_custom_payload: {
		cs_pluginMessage(client_fd);
		break;
	} case PC_finish_configuration: {
		printf("Client Acknowledged Configuration\n\n");

		// Enter client into "play" state
		setClientState(client_fd, CSTATE_PLAY);
		sc_loginPlay(client_fd);

		PlayerData *player;
		if (getPlayerData(client_fd, &player))
			break;

		// Send full client spawn sequence
		spawnPlayer(player);

		// Register all existing players and spawn their entities
		for (int i = 0; i < MAX_PLAYERS; i++) {
			if (players[i].client_fd == -1)
				continue;
			// Note that this will also filter out the joining player
			if (players[i].client_loading)
				continue;
			sc_playerInfoUpdateAddPlayer(client_fd, players[i]);
			sc_spawnEntityPlayer(client_fd, players[i]);
		}

		// Send information about all other entities (mobs):
		// Use a random number for the first half of the UUID
		uint8_t	 uuid[UUID_LEN];
		const uint32_t r = fast_rand();
		memcpy(uuid, &r, 4);
		// Send allocated living mobs, use ID for second half of UUID
		for (int i = 0; i < MAX_MOBS; i++) {
			if (mob_data[i].type == 0)
				continue;
			if (mob_data[i].health == 0)
				continue;
			memcpy(uuid + 4, &i, 4);
			// For more info on the arguments here, see the spawnMob function
			sc_spawnEntity(client_fd, -2 - i, uuid, mob_data[i].type,
				       mob_data[i].x, mob_data[i].y, mob_data[i].z, 0, 0);
			broadcastMobMetadata(client_fd, -2 - i);
		}
		break;
	} case PC_keep_alive: {
		break;
	} case PC_pong: {
		break;
	} case PC_resource_pack: {
		break;
	} case PC_select_known_packs: {
		printf("Received Client's Known Packs\n");
		printf("  Finishing configuration\n\n");
		sc_finishConfiguration(client_fd);
		break;
	} case PC_custom_click_action: {
		break;
	} default: {
		handlePacketBroken(client_fd, length, id, CSTATE_CONFIGURATION);
		break;
	}}
}

static void handlePacketPlay(const int client_fd, const int length, const enum PacketIdPlay id) {
	switch(id) {
	case PP_accept_teleportation: {
		break;
	} case PP_block_entity_tag_query: {
		break;
	} case PP_bundle_item_selected: {
		break;
	} case PP_change_difficulty: {
		break;
	} case PP_change_game_mode: {
		break;
	} case PP_chat: {
		cs_chat(client_fd);
		break;
	} case PP_chat_ack: {
		break;
	} case PP_chat_command: {
		break;
	} case PP_chat_command_signed: {
		break;
	} case PP_chat_session_update: {
		break;
	} case PP_chunk_batch_received: {
		break;
	} case PP_client_command: {
		cs_clientStatus(client_fd);
		break;
	} case PP_client_information: {
		break;
	} case PP_client_tick_end: {
		break;
	} case PP_command_suggestion: {
		break;
	} case PP_configuration_acknowledged: {
		break;
	} case PP_container_button_click: {
		break;
	} case PP_container_click: {
		cs_clickContainer(client_fd);
		break;
	} case PP_container_close: {
		cs_closeContainer(client_fd);
		break;
	} case PP_container_slot_state_changed: {
		break;
	} case PP_cookie_response: {
		break;
	} case PP_custom_click_action: {
		break;
	} case PP_custom_payload: {
		break;
	} case PP_debug_sample_subscription: {
		break;
	} case PP_edit_book: {
		break;
	} case PP_entity_tag_query: {
		break;
	} case PP_interact: {
		cs_interact(client_fd);
		break;
	} case PP_jigsaw_generate: {
		break;
	} case PP_keep_alive: {
		// Serverbound keep-alive (ignored)
		discard_all(client_fd, length, false);
		break;
	} case PP_lock_difficulty: {
		break;
	} case PP_move_player_pos: [[fallthrough]];
	case PP_move_player_pos_rot: [[fallthrough]];
	case PP_move_player_rot: [[fallthrough]];
	case PP_move_player_status_only: {
		cs_movePlayerStatusOnly(client_fd, id);
		break;
	} case PP_move_vehicle: {
		break;
	} case PP_paddle_boat: {
		break;
	} case PP_pick_item_from_block: {
		break;
	} case PP_pick_item_from_entity: {
		break;
	} case PP_ping_request: {
		break;
	} case PP_place_recipe: {
		break;
	} case PP_player_abilities: {
		break;
	} case PP_player_action: {
		cs_playerAction(client_fd);
		break;
	} case PP_player_command: {
		cs_playerCommand(client_fd);
		break;
	} case PP_player_input: {
		cs_playerInput(client_fd);
		break;
	} case PP_player_loaded: {
		cs_playerLoaded(client_fd);
		break;
	} case PP_pong: {
		break;
	} case PP_recipe_book_change_settings: {
		break;
	} case PP_recipe_book_seen_recipe: {
		break;
	} case PP_rename_item: {
		break;
	} case PP_resource_pack: {
		break;
	} case PP_seen_advancements: {
		break;
	} case PP_select_trade: {
		break;
	} case PP_set_beacon: {
		break;
	} case PP_set_carried_item: {
		cs_setHeldItem(client_fd);
		break;
	} case PP_set_command_block: {
		break;
	} case PP_set_command_minecart: {
		break;
	} case PP_set_creative_mode_slot: {
		break;
	} case PP_set_jigsaw_block: {
		break;
	} case PP_set_structure_block: {
		break;
	} case PP_set_test_block: {
		break;
	} case PP_sign_update: {
		break;
	} case PP_swing: {
		cs_swingArm(client_fd);
		break;
	} case PP_teleport_to_entity: {
		break;
	} case PP_test_instance_block_action: {
		break;
	} case PP_use_item: {
		cs_useItem(client_fd);
		break;
	} case PP_use_item_on: {
		cs_useItemOn(client_fd);
		break;
	} default: { 
		handlePacketBroken(client_fd, length, id, CSTATE_PLAY);
		break;
	}}
}

static void handlePacketBroken(const uint8_t pi, const int length, const uint8_t id, const enum CLIENT_STATE state) {
	if (DEV_LOG_UNKNOWN_PACKETS) {
		fputs("Unknown packet: 0x", stdout);
		if (id < 16)
			fputs("0", stdout);
		printf("%X, length: %d, state: %d\n\n", id, length, state);
	}
	discard_all(players[pi].fd, length, false);
}
