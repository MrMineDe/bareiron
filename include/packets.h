#ifndef H_PACKETS
#define H_PACKETS

// Serverbound packets
bool cs_handshake(uint8_t pi);
bool cs_loginStart(uint8_t pi, uint8_t *uuid, char *name);
bool cs_clientInformation(int client_fd);
bool cs_pluginMessage(int client_fd);
bool cs_playerAction(int client_fd);
bool cs_useItemOn(int client_fd);
int cs_useItem(int client_fd);
int cs_setPlayerPositionAndRotation(int client_fd, double *x, double *y, double *z, float *yaw,
				    float *pitch, uint8_t *on_ground);
int cs_setPlayerPosition(int client_fd, double *x, double *y, double *z, uint8_t *on_ground);
int cs_setPlayerRotation(int client_fd, float *yaw, float *pitch, uint8_t *on_ground);
int cs_setPlayerMovementFlags(int client_fd, uint8_t *on_ground);
int cs_setHeldItem(int client_fd);
int cs_swingArm(int client_fd);
int cs_clickContainer(int client_fd);
int cs_closeContainer(int client_fd);
int cs_clientStatus(int client_fd);
int cs_chat(int client_fd);
int cs_interact(int client_fd);
int cs_playerInput(int client_fd);
int cs_playerCommand(int client_fd);
int cs_playerLoaded(int client_fd);
bool cs_movePlayerStatusOnly(const int client_fd, const enum PacketIdPlay id);

// Clientbound packets
bool sc_statusResponse(uint8_t pi);
bool sc_loginSuccess(int client_fd, const uint8_t *uuid, const char *name);
bool sc_knownPacks(int client_fd);
bool sc_sendPluginMessage(int client_fd, const char *channel, const uint8_t *data, size_t data_len);
bool sc_finishConfiguration(int client_fd);
bool sc_loginPlay(int client_fd);
bool sc_synchronizePlayerPosition(int client_fd, double x, double y, double z, float yaw,
				 float pitch);
bool sc_setDefaultSpawnPosition(int client_fd, int64_t x, int64_t y, int64_t z);
bool sc_startWaitingForChunks(int client_fd);
bool sc_playerAbilities(int client_fd, uint8_t flags);
bool sc_updateTime(int client_fd, uint64_t ticks);
bool sc_setCenterChunk(int client_fd, int x, int y);
bool sc_chunkDataAndUpdateLight(int client_fd, int _x, int _z);
bool sc_keepAlive(int client_fd);
bool sc_setContainerSlot(int client_fd, int window_id, uint16_t slot, uint8_t count, uint16_t item);
int sc_setCursorItem(int client_fd, uint16_t item, uint8_t count);
int sc_setHeldItem(int client_fd, uint8_t slot);
bool sc_blockUpdate(int client_fd, int64_t x, int64_t y, int64_t z, uint8_t block);
bool sc_openScreen(int client_fd, uint8_t window, const char *title, uint16_t length);
bool sc_acknowledgeBlockChange(int client_fd, int sequence);
int sc_playerInfoUpdateAddPlayer(int client_fd, PlayerData player);
int sc_spawnEntity(int client_fd, int id, const uint8_t *uuid, enum Entity type, double x, double y, double z,
		   uint8_t yaw, uint8_t pitch);
int sc_spawnEntityPlayer(int client_fd, PlayerData player);
int sc_setEntityMetadata(int client_fd, int id, const EntityData *metadata, size_t length);
int sc_entityAnimation(int client_fd, int id, uint8_t animation);
int sc_teleportEntity(int client_fd, int id, double x, double y, double z, float yaw, float pitch);
int sc_setHeadRotation(int client_fd, int id, uint8_t yaw);
int sc_updateEntityRotation(int client_fd, int id, uint8_t yaw, uint8_t pitch);
int sc_damageEvent(int client_fd, int id, enum Entity type);
int sc_setHealth(int client_fd, uint8_t health, uint8_t food, uint16_t saturation);
int sc_respawn(int client_fd);
int sc_systemChat(int client_fd, const char *message, uint16_t len);
int sc_entityEvent(int client_fd, int entity_id, uint8_t status);
int sc_removeEntity(int client_fd, int entity_id);
int sc_pickupItem(int client_fd, int collected, int collector, uint8_t count);
int sc_registries(int client_fd);

#endif
