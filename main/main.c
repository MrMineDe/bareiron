#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <errno.h>

#ifndef CLOCK_REALTIME
#define CLOCK_REALTIME 0
#endif

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_timer.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#endif

#include "globals.h"
#include "varnum.h"
#include "registries.h"
#include "procedures.h"
#include "serialize.h"
#include "tools.h"
#include "handle_packets.h"
#include "tick.h"

int start_server()
{
	// Create server TCP socket
	int		   server_fd;
	constexpr int opt = 1;
	struct sockaddr_in server_addr;

	server_fd = socket(AF_INET, SOCK_STREAM, 0);
	if (server_fd == FD_NOT_IN_USE) {
		perror("socket failed");
		exit(EXIT_FAILURE);
	}
	if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
		perror("socket options failed");
		exit(EXIT_FAILURE);
	}

	// Bind socket to IP/port
	server_addr.sin_family	    = AF_INET;
	server_addr.sin_addr.s_addr = INADDR_ANY;
	server_addr.sin_port	    = htons(PORT);

	if (bind(server_fd, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
		perror("bind failed");
		close(server_fd);
		exit(EXIT_FAILURE);
	}

	// Listen for incoming connections
	if (listen(server_fd, 5) < 0) {
		perror("listen failed");
		close(server_fd);
		exit(EXIT_FAILURE);
	}
	printf("Server listening on port %d...\n", PORT);

	// Make the socket non-blocking
	// This is necessary to not starve the idle task during slow connections
	const int flags = fcntl(server_fd, F_GETFL, 0);
	fcntl(server_fd, F_SETFL, flags | O_NONBLOCK);
	return server_fd;
}

void world_init()
{
	// Hash the seeds to ensure they're random enough
	world_seed = splitmix64(world_seed);
	printf("World seed (hashed): ");
	for (int i = 3; i >= 0; i--)
		printf("%X", (unsigned int)((world_seed >> (8 * i)) & 255));

	rng_seed = splitmix64(rng_seed);
	printf("\nRNG seed (hashed): ");
	for (int i = 3; i >= 0; i--)
		printf("%X", (unsigned int)((rng_seed >> (8 * i)) & 255));
	printf("\n");

	// Initialize block changes entries as unallocated
	for (int i = 0; i < MAX_BLOCK_CHANGES; i++) {
		block_changes[i].block = B_unallocated;
	}

	// Start the disk/flash serializer (if applicable)
	if (SYNC_WORLD_TO_DISK && initSerializer())
		exit(EXIT_FAILURE);
}

void handle_beeffeed(const uint8_t pi) {
	// Received BEEF packet, dump world data and disconnect
	if (recv_buffer[0] == 0xBE && recv_buffer[1] == 0xEF &&
			players[pi].state == CSTATE_NONE) {
		// Send block changes and player data back to back
		// The client is expected to know (or calculate) the size of these buffers
		send_all(pi, block_changes, sizeof(block_changes));
		send_all(pi, players, sizeof(players));
		// Flush the socket and receive everything left on the wire
		shutdown(pi, SHUT_WR);
		recv_all(pi, recv_buffer, sizeof(recv_buffer), false);
		// Kick the client
		disconnectClient(pi, 6);
		return;
	}
	// Received FEED packet, load world data from socket and disconnect
	if (recv_buffer[0] == 0xFE && recv_buffer[1] == 0xED &&
			players[pi].state == CSTATE_NONE) {
		// Consume 0xFEED bytes (previous read was just a peek)
		recv_all(pi, recv_buffer, 2, false);
		// Write full buffers straight into memory
		recv_all(pi, block_changes, sizeof(block_changes), false);
		recv_all(pi, players, sizeof(players), false);
		// Recover block_changes_count
		for (int i = 0; i < MAX_BLOCK_CHANGES; i++) {
			if (block_changes[i].block == B_unallocated)
				continue;
			if (block_changes[i].block == B_chest)
				i += 14;
			if (i >= block_changes_count)
				block_changes_count = i + 1;
		}
		// Update data on disk
		if (SYNC_WORLD_TO_DISK) writeBlockChangesToDisk(0, block_changes_count);
		if (SYNC_WORLD_TO_DISK) writePlayerDataToDisk();
		// Kick the client
		disconnectClient(pi, 7);
		return;
	}
}


int main()
{
	const int server_fd = start_server();
	struct sockaddr_in server_addr, client_addr;
	socklen_t	   addr_len = sizeof(client_addr);

	// Track time of last server tick (in microseconds)
	int64_t last_tick_time = get_program_time();

	// TODO can player data even get loaded?
	for(int i=0; i < MAX_PLAYERS; i++) {
		resetPlayerData(i);
		players[i].state = CSTATE_NONE;
		players[i].fd = FD_NOT_IN_USE;
		players[i].client_loading = true;
	}

	/**
	* Cycles through all connected clients, handling one packet at a time
   	* from each player. With every iteration, attempts to accept a new
   	* client connection.
   	*/
	uint8_t pi = 0;
	while (true) {
		// Check if it's time to yield to the idle task
		task_yield();

		// Attempt to accept a new connection
		for (int i = 0; i < MAX_PLAYERS; i++) {
			for (uint8_t j = 0; j < 16; j++) {
				if (players[i].uuid[j] != 0) {
					continue;
					break;
				}
			}
			if (players[i].fd != FD_NOT_IN_USE)
				continue;
			players[i].fd = accept(server_fd, (struct sockaddr *)&client_addr, &addr_len);
			// If the accept was successful, make the client non-blocking too
			if (players[i].fd != FD_NOT_IN_USE) {
				printf("New client, fd: %d, pi: %d\n", players[i].fd, i);
				const int flags = fcntl(players[i].fd, F_GETFL, 0);
				fcntl(players[i].fd, F_SETFL, flags | O_NONBLOCK);
				players[i].client_loading = true;
				players[i].flagval_16 = 0;
			}
			break;
		}

		// Look for valid connected clients
		pi++;
		if (pi == MAX_PLAYERS)
			pi = 0;
		if (players[pi].fd == FD_NOT_IN_USE)
			continue;

		// Handle periodic events (server ticks)
		const int64_t time_since_last_tick = get_program_time() - last_tick_time;
		if (time_since_last_tick > TIME_BETWEEN_TICKS) {
			serverTick(time_since_last_tick);
			last_tick_time = get_program_time();
		}

		if (players[pi].fd == FD_NOT_IN_USE)
			continue;

		// Check if at least 2 bytes are available for reading
		recv_count = recv(players[pi].fd, &recv_buffer, 2, MSG_PEEK);
		if (recv_count < 2) {
			if (recv_count == 0 ||
			    (recv_count < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
				disconnectClient(pi, 1);
			}
			continue;
		}
		// Handle 0xBEEF and 0xFEED packets for dumping/uploading world data
		if (DEV_ENABLE_BEEF_DUMPS) handle_beeffeed(pi);

		// Read packet length
		const int length = readVarInt(pi);
		if (length == VARNUM_ERROR) {
			disconnectClient(pi, 2);
			continue;
		}
		// Read packet ID
		const int packet_id = readVarInt(pi);
		if (packet_id == VARNUM_ERROR) {
			disconnectClient(pi, 3);
			continue;
		}
		// Get client connection state
		const enum CLIENT_STATE state = players[pi].state;
		// Disconnect on legacy server list ping
		if (state == CSTATE_NONE && length == 254 && packet_id == 122) {
			disconnectClient(pi, 5);
			continue;
		}
		// Handle packet data
		pi = handlePacket(pi, length - sizeVarInt(packet_id), packet_id, state);
		if (players[pi].fd == FD_NOT_IN_USE)
			disconnectClient(pi, 4);
		if (recv_count == 0 ||
		    (recv_count == -1 && errno != EAGAIN && errno != EWOULDBLOCK)) {
			disconnectClient(pi, 4);
			continue;
		}
	}

	close(server_fd);
	printf("Server closed.\n");
}

#ifdef ESP_PLATFORM

void bareiron_main(void *pvParameters)
{
	main();
	vTaskDelete(NULL);
}

static void wifi_event_handler(void *const arg, const esp_event_base_t event_base, const int32_t event_id,
			       void *const event_data)
{
	if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
		esp_wifi_connect();
	} else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
		esp_wifi_connect();
	} else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
		printf("Got IP, starting server...\n");
		xTaskCreate(bareiron_main, "bareiron", 4096, NULL, 5, NULL);
	}
}

void wifi_init()
{
	nvs_flash_init();
	esp_netif_init();
	esp_event_loop_create_default();
	esp_netif_create_default_wifi_sta();

	wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
	esp_wifi_init(&cfg);

	esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL,
					    NULL);
	esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler,
					    NULL, NULL);

	// TODO test constexpr here
	wifi_config_t wifi_config = { .sta = { .ssid		   = WIFI_SSID,
					       .password	   = WIFI_PASS,
					       .threshold.authmode = WIFI_AUTH_WPA2_PSK } };

	esp_wifi_set_mode(WIFI_MODE_STA);
	esp_wifi_set_config(WIFI_IF_STA, &wifi_config);
	esp_wifi_set_ps(WIFI_PS_NONE);
	esp_wifi_start();
}

void app_main()
{
	esp_timer_early_init();
	wifi_init();
}

#endif
