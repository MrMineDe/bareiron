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
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#endif
#include <unistd.h>
#endif

#include "globals.h"
#include "varnum.h"
#include "registries.h"
#include "procedures.h"
#include "serialize.h"
#include "tools.h"
#include "handle_packets.h"

int main()
{
#ifdef _WIN32 //initialize windows socket
	WSADATA wsa;
	if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
		fprintf(stderr, "WSAStartup failed\n");
		exit(EXIT_FAILURE);
	}
#endif

	// Hash the seeds to ensure they're random enough
	world_seed = splitmix64(world_seed);
	printf("World seed (hashed): ");
	for (int i = 3; i >= 0; i--)
		printf("%X", (unsigned int)((world_seed >> (8 * i)) & 255));

	rng_seed = splitmix64(rng_seed);
	printf("\nRNG seed (hashed): ");
	for (int i = 3; i >= 0; i--)
		printf("%X", (unsigned int)((rng_seed >> (8 * i)) & 255));
	printf("\n\n");

	// Initialize block changes entries as unallocated
	for (int i = 0; i < MAX_BLOCK_CHANGES; i++) {
		block_changes[i].block = B_unallocated;
	}

	// Start the disk/flash serializer (if applicable)
	if (SYNC_WORLD_TO_DISK)
		if (initSerializer())
			exit(EXIT_FAILURE);

	// Initialize all file descriptor references to -1 (unallocated)
	int clients[MAX_PLAYERS], client_index = 0;
	for (int i = 0; i < MAX_PLAYERS; i++) {
		clients[i]		 = -1;
		cstates_fd[i]		 = -1;
		player_data[i].client_fd = -1;
	}

	// Create server TCP socket
	int		   server_fd;
	constexpr int opt = 1;
	struct sockaddr_in server_addr, client_addr;
	socklen_t	   addr_len = sizeof(client_addr);

	server_fd = socket(AF_INET, SOCK_STREAM, 0);
	if (server_fd == -1) {
		perror("socket failed");
		exit(EXIT_FAILURE);
	}
#ifdef _WIN32
	if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof(opt)) < 0) {
#else
	if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
#endif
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
#ifdef _WIN32
	u_long mode = 1; // 1 = non-blocking
	if (ioctlsocket(server_fd, FIONBIO, &mode) != 0) {
		fprintf(stderr, "Failed to set non-blocking mode\n");
		exit(EXIT_FAILURE);
	}
#else
	const int flags = fcntl(server_fd, F_GETFL, 0);
	fcntl(server_fd, F_SETFL, flags | O_NONBLOCK);
#endif

	// Track time of last server tick (in microseconds)
	int64_t last_tick_time = get_program_time();

	/**
   * Cycles through all connected clients, handling one packet at a time
   * from each player. With every iteration, attempts to accept a new
   * client connection.
   */
	while (true) {
		// Check if it's time to yield to the idle task
		task_yield();

		// Attempt to accept a new connection
		for (int i = 0; i < MAX_PLAYERS; i++) {
			if (clients[i] != -1)
				continue;
			clients[i] = accept(server_fd, (struct sockaddr *)&client_addr, &addr_len);
			// If the accept was successful, make the client non-blocking too
			if (clients[i] != -1) {
				printf("New client, fd: %d\n", clients[i]);
#ifdef _WIN32
				u_long mode = 1;
				ioctlsocket(clients[i], FIONBIO, &mode);
#else
				const int flags = fcntl(clients[i], F_GETFL, 0);
				fcntl(clients[i], F_SETFL, flags | O_NONBLOCK);
#endif
				client_count++;
			}
			break;
		}

		// Look for valid connected clients
		client_index++;
		if (client_index == MAX_PLAYERS)
			client_index = 0;
		if (clients[client_index] == -1)
			continue;

		// Handle periodic events (server ticks)
		const int64_t time_since_last_tick = get_program_time() - last_tick_time;
		if (time_since_last_tick > TIME_BETWEEN_TICKS) {
			handleServerTick(time_since_last_tick);
			last_tick_time = get_program_time();
		}

		// Handle this individual client
		const int client_fd = clients[client_index];

// Check if at least 2 bytes are available for reading
#ifdef _WIN32
		recv_count = recv(client_fd, recv_buffer, 2, MSG_PEEK);
		if (recv_count == 0) {
			disconnectClient(&clients[client_index], 1);
			continue;
		}
		if (recv_count == SOCKET_ERROR) {
			const int err = WSAGetLastError();
			if (err == WSAEWOULDBLOCK) {
				continue; // no data yet, keep client alive
			} else {
				disconnectClient(&clients[client_index], 1);
				continue;
			}
		}
#else
		recv_count = recv(client_fd, &recv_buffer, 2, MSG_PEEK);
		if (recv_count < 2) {
			if (recv_count == 0 ||
			    (recv_count < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
				disconnectClient(&clients[client_index], 1);
			}
			continue;
		}
#endif
		// Handle 0xBEEF and 0xFEED packets for dumping/uploading world data
		if (DEV_ENABLE_BEEF_DUMPS) {
			// Received BEEF packet, dump world data and disconnect
			if (recv_buffer[0] == 0xBE && recv_buffer[1] == 0xEF &&
					getClientState(client_fd) == CSTATE_NONE) {
				// Send block changes and player data back to back
				// The client is expected to know (or calculate) the size of these buffers
				send_all(client_fd, block_changes, sizeof(block_changes));
				send_all(client_fd, player_data, sizeof(player_data));
				// Flush the socket and receive everything left on the wire
				shutdown(client_fd, SHUT_WR);
				recv_all(client_fd, recv_buffer, sizeof(recv_buffer), false);
				// Kick the client
				disconnectClient(&clients[client_index], 6);
				continue;
			}
			// Received FEED packet, load world data from socket and disconnect
			if (recv_buffer[0] == 0xFE && recv_buffer[1] == 0xED &&
					getClientState(client_fd) == CSTATE_NONE) {
				// Consume 0xFEED bytes (previous read was just a peek)
				recv_all(client_fd, recv_buffer, 2, false);
				// Write full buffers straight into memory
				recv_all(client_fd, block_changes, sizeof(block_changes), false);
				recv_all(client_fd, player_data, sizeof(player_data), false);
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
				disconnectClient(&clients[client_index], 7);
				continue;
			}
		}

		// Read packet length
		const int length = readVarInt(client_fd);
		if (length == VARNUM_ERROR) {
			disconnectClient(&clients[client_index], 2);
			continue;
		}
		// Read packet ID
		const int packet_id = readVarInt(client_fd);
		if (packet_id == VARNUM_ERROR) {
			disconnectClient(&clients[client_index], 3);
			continue;
		}
		// Get client connection state
		const enum CLIENT_STATE state = getClientState(client_fd);
		// Disconnect on legacy server list ping
		if (state == CSTATE_NONE && length == 254 && packet_id == 122) {
			disconnectClient(&clients[client_index], 5);
			continue;
		}
		// Handle packet data
		handlePacket(client_fd, length - sizeVarInt(packet_id), packet_id, state);
		if (recv_count == 0 ||
		    (recv_count == -1 && errno != EAGAIN && errno != EWOULDBLOCK)) {
			disconnectClient(&clients[client_index], 4);
			continue;
		}
	}

	close(server_fd);

#ifdef _WIN32 //cleanup windows socket
	WSACleanup();
#endif

	printf("Server closed.\n");
}

#ifdef ESP_PLATFORM

void bareiron_main(void *pvParameters)
{
	main();
	vTaskDelete(NULL);
}

static void wifi_event_handler(const void *const arg, const esp_event_base_t event_base, const int32_t event_id,
			       const void *const event_data)
{
	if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
		esp_wifi_connect();
	} else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
		esp_wifi_connect();
	} else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
		printf("Got IP, starting server...\n\n");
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
	constexpr wifi_config_t wifi_config = { .sta = { .ssid		   = WIFI_SSID,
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
