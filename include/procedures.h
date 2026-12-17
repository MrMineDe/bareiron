#ifndef H_PROCEDURES
#define H_PROCEDURES

#include <unistd.h>

#include "globals.h"

constexpr uint8_t FD_NOT_IN_USE = UINT8_MAX;
constexpr uint8_t PI_NOT_IN_USE = UINT8_MAX;

void setClientState(int client_fd, enum CLIENT_STATE new_state);
enum CLIENT_STATE getClientState(int client_fd);
int  getClientIndex(int client_fd);

void	    resetPlayerData(uint8_t pi);
uint8_t reservePlayerData(uint8_t pi, const uint8_t *uuid, const char *name);
bool getPlayerData(int client_fd, PlayerData **output);
uint8_t getPlayerByName(int start_offset, int end_offset, uint8_t *buffer);
void	    handlePlayerDisconnect(uint8_t pi);
void	    handlePlayerJoin(uint8_t pi);
void	    disconnectClient(uint8_t pi, int cause);
int	    givePlayerItem(uint8_t pi, uint16_t item, uint8_t count);
void	    spawnPlayer(uint8_t pi);

void broadcastPlayerMetadata(uint8_t pi);
void broadcastMobMetadata(uint8_t pi, int entity_id);

uint8_t serverSlotToClientSlot(int window_id, uint8_t slot);
uint8_t clientSlotToServerSlot(int window_id, uint8_t slot);

enum Block getBlockChange(short x, uint8_t y, short z);
uint8_t makeBlockChange(short x, uint8_t y, short z, enum Block block);

bool	 isInstantlyMined(uint8_t pi, uint8_t block);
bool	 isColumnBlock(uint8_t block);
bool	 isPassableBlock(uint8_t block);
bool	 isPassableSpawnBlock(uint8_t block);
bool isReplaceableBlock(uint8_t block);
uint8_t	 getItemStackSize(uint16_t item);

uint16_t getMiningResult(uint16_t held_item, uint8_t block);
void	 bumpToolDurability(uint8_t pi);
bool handlePlayerEating(const uint8_t pi, const uint8_t just_check);
void	 handlePlayerAction(uint8_t pi, int action, short x, short y, short z);
void	 handlePlayerUseItem(uint8_t pi, short x, short y, short z, uint8_t face);

void checkFluidUpdate(short x, uint8_t y, short z, uint8_t block);

void spawnMob(const enum Entity type, const short x, const uint8_t y, const short z, const uint8_t health);
void interactEntity(int entity_id, uint8_t pi);
void hurtEntity(int entity_id, int attacker_id, uint8_t damage_type, uint8_t damage);

void broadcastChestUpdate(uint8_t orig_pi, const uint8_t *storage_ptr, uint16_t item, uint8_t count,
			  uint8_t slot);

void writeEntityData(uint8_t pi, const EntityData *data);

uint8_t sizeEntityData(const EntityData *data);
uint32_t sizeEntityMetadata(const EntityData *metadata, size_t length);

#endif
