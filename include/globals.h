#ifndef H_GLOBALS
#define H_GLOBALS

#include "registries.h"
#include <stdint.h>
#include <unistd.h>

#ifdef ESP_PLATFORM
	constexpr bool PLATFORM_ESP = true;
#else
	constexpr bool PLATFORM_ESP = false;
#endif

enum GAMEMODE : uint8_t {
	GAMEMODE_SURVIVAL,
	GAMEMODE_CREATIVE,
	GAMEMODE_ADVENTURE,
	GAMEMODE_SPECTATOR
};

#ifdef ESP_PLATFORM
#define WIFI_SSID "your-ssid"
#define WIFI_PASS "your-password"
void task_yield();
#else
#define task_yield() ;
#endif

// TODO test
// #define true  1
// #define false 0

// TCP port, Minecraft's default is 25565
constexpr uint16_t PORT = 25565;

// How many players to keep in memory, NOT the amount of concurrent players
// Even when offline, players who have logged on before take up a slot
constexpr uint8_t MAX_PLAYERS = 16;

// How many mobs to allocate memory for
constexpr uint8_t MAX_MOBS = MAX_PLAYERS;

// Manhattan distance at which mobs despawn
constexpr uint16_t MOB_DESPAWN_DISTANCE = 256;

// Server game mode: 0 - survival; 1 - creative; 2 - adventure; 3 - spectator
constexpr enum GAMEMODE GAMEMODE = GAMEMODE_SURVIVAL;

// Max render distance, determines how many chunks to send
constexpr uint8_t VIEW_DISTANCE = 2;

// Time between server ticks in microseconds (default = 1s)
constexpr uint32_t TIME_BETWEEN_TICKS = 1'000'000;

// Calculated from TIME_BETWEEN_TICKS
constexpr float TICKS_PER_SECOND = 1000000.0f / TIME_BETWEEN_TICKS;

// Initial world generation seed, will be hashed on startup
// Used in generating terrain and biomes
constexpr uint32_t INITIAL_WORLD_SEED = 0xA103DE6C;

// Initial general RNG seed, will be hashed on startup
// Used in random game events like item drops and mob behavior
constexpr uint32_t INITIAL_RNG_SEED = 0xE2B9419;

// Size of each bilinearly interpolated area ("minichunk")
// For best performance, CHUNK_SIZE should be a power of 2
constexpr uint8_t CHUNK_SIZE = 8;

// Terrain low point - should start a bit below sea level for rivers/lakes
constexpr uint8_t TERRAIN_BASE_HEIGHT = 60;

// Cave generation Y level
constexpr uint8_t CAVE_BASE_DEPTH = 24;

// Size of every major biome in multiples of CHUNK_SIZE
// For best performance, should also be a power of 2
constexpr uint8_t BIOME_SIZE = CHUNK_SIZE * 8;

// Calculated from BIOME_SIZE
constexpr uint8_t BIOME_RADIUS = BIOME_SIZE / 2;

// How many visited chunk coordinates to "remember"
// The server will not re-send chunks that the player has recently been in
// Must be at least 1, otherwise chunks will be sent on each position update
constexpr uint8_t VISITED_HISTORY = 4;

// How many player-made block changes to allow
// Determines the fixed amount of memory allocated to blocks
constexpr uint16_t MAX_BLOCK_CHANGES = 20000;

// If defined, writes and reads world data to/from disk (or flash).
// This is a synchronous operation, and can cause performance issues if
// frequent random disk access is slow. Data is still stored in and
// accessed from memory - reading from disk is only done on startup.
// When targeting ESP-IDF, LittleFS is used to manage flash reads and
// writes. Flash is typically *very* slow and unreliable, which is why
// this option is disabled by default when targeting ESP-IDF.
// constexpr bool SYNC_WORLD_TO_DISK = !PLATFORM_ESP;
constexpr bool SYNC_WORLD_TO_DISK = false;


// The minimum interval (in microseconds) at which certain data is written
// to disk/flash. Bounded on the low end by TIME_BETWEEN_TICKS. By default,
// applies only to player data. Block changes are written as soon as they
// are made, but in much smaller portions. Set DISK_SYNC_BLOCKS_ON_INTERVAL
// to make this apply to block changes as well.
constexpr int32_t DISK_SYNC_INTERVAL = 15000000;

// Whether to sync block changes to disk on an interval, instead of syncing
// on each change. On systems with fast random disk access, this shouldn't
// be necessary.
constexpr bool DISK_SYNC_BLOCKS_ON_INTERVAL = false;

// Time in microseconds to spend waiting for data transmission before
// timing out. Default is 15s, which leaves 5s to prevent starving other
// clients from Keep Alive packets.
constexpr int32_t NETWORK_TIMEOUT_TIME = 15000000;

// Size of the receive buffer for incoming string data
constexpr int16_t MAX_RECV_BUF_LEN = 256;

// If defined, sends the server brand to clients. Doesn't do much, but will
// show up in the top-left of the F3/debug menu, in the Minecraft client.
// You can change the brand string in the "brand" variable in src/globals.c
constexpr bool SEND_BRAND = true;

// If defined, rebroadcasts ALL incoming movement updates, disconnecting
// movement from the server's tickrate. This makes movement much smoother
// on very low tickrates, at the cost of potential network instability when
// hosting more than just a couple of players. When disabling this on low
// tickrates, consider disabling SCALE_MOVEMENT_UPDATES_TO_PLAYER_COUNT too.
constexpr bool BROADCAST_ALL_MOVEMENT = true;

// If defined, scales the frequency at which player movement updates are
// broadcast based on the amount of players, reducing overhead for higher
// player counts. For very many players, makes movement look jittery.
// It is not recommended to use this if BROADCAST_ALL_MOVEMENT is disabled
// on low tickrates, as that might drastically decrease the update rate.
constexpr bool SCALE_MOVEMENT_UPDATES_TO_PLAYER_COUNT = true;

// If defined, calculates fluid flow when blocks are updated near fluids
// Somewhat computationally expensive and potentially unstable
constexpr bool DO_FLUID_FLOW = true;

// If defined, allows players to craft and use chests.
// Chests take up 15 block change slots each, require additional checks,
// and use some terrible memory hacks to function. On some platforms, this
// could cause bad performance or even crashes during gameplay.
constexpr bool ALLOW_CHESTS = true;

// If defined, enables flight for all players. As a side-effect, allows
// players to sprint when starving.
constexpr bool ENABLE_PLAYER_FLIGHT = false;

// If defined, enables the item pickup animation when mining a block/
// Does not affect how item pickups work! Items from broken blocks still
// get placed directly in the inventory, this is just an animation.
// Relatively inexpensive, though requires sending a few more packets
// every time a block is broken.
constexpr bool ENABLE_PICKUP_ANIMATION = true;

// If defined, players are able to receive damage from nearby cacti.
constexpr bool ENABLE_CACTUS_DAMAGE = true;

// If defined, logs unrecognized packet IDs
constexpr bool DEV_LOG_UNKNOWN_PACKETS = false;

// If defined, logs cases when packet length doesn't match parsed byte count
constexpr bool DEV_LOG_LENGTH_DISCREPANCY = true;

// If defined, log chunk generation events
constexpr bool DEV_LOG_CHUNK_GENERATION = false;

// If defined, allows dumping world data by sending 0xBEEF (big-endian),
// and uploading world data by sending 0xFEED, followed by the data buffer.
// Doesn't implement authentication, hence disabled by default.
constexpr bool DEV_ENABLE_BEEF_DUMPS = false;

enum CLIENT_STATE : uint8_t {
	CSTATE_NONE = 0,
        CSTATE_STATUS = 1,
        CSTATE_LOGIN = 2,
        CSTATE_TRANSFER = 3,
        CSTATE_CONFIGURATION = 4,
        CSTATE_PLAY = 5,
        CSTATE_DISCONNECTING, // This gets activated when a network issue happens to invalidate fd
	CSTATE_NOT_ALLOCATED,
};

extern ssize_t recv_count;
extern uint8_t recv_buffer[MAX_RECV_BUF_LEN];

extern uint32_t world_seed;
extern uint32_t rng_seed;

extern uint16_t world_time;
extern uint32_t server_ticks;

constexpr char	motd[]	 = { "A bareiron server" };
constexpr uint8_t motd_len = sizeof(motd) - 1;

constexpr char	brand[]	  = { "bareiron" };
constexpr uint8_t brand_len = sizeof(brand) - 1;

extern uint16_t client_count;

typedef struct {
	short	x;
	short	z;
	uint8_t y;
	enum Block block;
} BlockChange;

#pragma pack(push, 1)

// TODO optimize struct
typedef struct {
	uint8_t uuid[16];
	char	name[16];
	uint8_t fd; // 127 means no fd
	enum CLIENT_STATE state; // TODO combine with fd?
	short	x;
	uint8_t y;
	short	z;
	short	visited_x[VISITED_HISTORY];
	short	visited_z[VISITED_HISTORY];
	uint16_t packets_since_update[SCALE_MOVEMENT_UPDATES_TO_PLAYER_COUNT ? 1 : 0]; // This is an gcc extension, that allows this to be a "conditional member"
	int8_t	 yaw;
	int8_t	 pitch;
	uint8_t	 grounded_y;
	uint8_t	 health; // TODO this can be 5 bits
	uint8_t	 hunger; // TODO this can be 5 bits
	uint16_t saturation; // TODO this can be smaller
	uint8_t	 hotbar;
	uint16_t inventory_items[41]; // TODO how does inv work
	uint16_t craft_items[9];
	uint8_t	 inventory_count[41];
	uint8_t	 craft_count[9];
	// Usage depends on player's flags, see below
	// When no flags are set, acts as cursor item ID
	uint16_t flagval_16;
	// Usage depends on player's flags, see below
	// When no flags are set, acts as cursor item count
	uint8_t flagval_8;
	// 0x01 - attack cooldown, uses flagval_8 as the timer
	// 0x02 - has not spawned yet
	// 0x04 - sneaking
	// 0x08 - sprinting
	// 0x10 - eating, makes flagval_16 act as eating timer
	// 0x20 - client loading, uses flagval_16 as fallback timer
	// 0x40 - movement update cooldown
	// 0x80 - craft_items lock (for storing pointers)
	// uint8_t flags;
	struct {
		uint8_t attack_cooldown : 1; // uses flagval_8 as timer
		uint8_t not_spawned: 1;
		uint8_t sneaking : 1;
		uint8_t sprinting : 1;
		uint8_t eating : 1; // flagval_16 as eating timer
		uint8_t client_loading : 1; // flagval_16 as fallback timer TODO can this be merged with CLIENT_STATE?
		uint8_t movement_update_cooldown: 1;
		uint8_t craft_items_lock: 1; // (for storing poiners)
	};
} PlayerData; // TODO static assert struct sizes

typedef struct {
	enum Entity type;
	short	x;
	// When the mob is dead (health is 0), the Y coordinate acts
	// as a timer for deleting and deallocating the mob
	uint8_t y;
	short	z;
	struct {
		uint8_t health : 5;
		uint8_t sheep_sheard : 1; // unused in non-sheep
		uint8_t panic_timer : 2;
	};
} MobData;

#pragma pack(pop)

union EntityDataValue {
	uint8_t byte;
	int	pose;
};

typedef struct {
	uint8_t index;
	// 0 - Byte
	// 21 - Pose
	int		      type;
	union EntityDataValue value;
} EntityData;

extern BlockChange block_changes[MAX_BLOCK_CHANGES];
extern int	   block_changes_count;

extern PlayerData players[MAX_PLAYERS];
extern int	  player_data_count;

extern MobData mob_data[MAX_MOBS];

#endif
