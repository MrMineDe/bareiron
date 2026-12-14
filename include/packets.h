#ifndef H_PACKETS
#define H_PACKETS

// Serverbound packets
bool cs_handshake(uint8_t pi);
bool cs_loginStart(uint8_t pi, uint8_t *uuid, char *name);
bool cs_clientInformation(uint8_t pi);
bool cs_pluginMessage(uint8_t pi);
bool cs_playerAction(uint8_t pi);
bool cs_useItemOn(int client_fd);
int cs_useItem(int client_fd);
int cs_setPlayerPositionAndRotation(uint8_t pi, double *x, double *y, double *z, float *yaw,
				    float *pitch, uint8_t *on_ground);
int cs_setPlayerPosition(uint8_t pi, double *x, double *y, double *z, uint8_t *on_ground);
int cs_setPlayerRotation(uint8_t pi, float *yaw, float *pitch, uint8_t *on_ground);
int cs_setPlayerMovementFlags(uint8_t pi, uint8_t *on_ground);
int cs_setHeldItem(int client_fd);
int cs_swingArm(int client_fd);
int cs_clickContainer(uint8_t pi);
int cs_closeContainer(uint8_t pi);
int cs_clientStatus(uint8_t pi);
int cs_chat(uint8_t pi);
int cs_interact(uint8_t pi);
int cs_playerInput(uint8_t pi);
int cs_playerCommand(uint8_t pi);
int cs_playerLoaded(uint8_t pi);
bool cs_movePlayerStatusOnly(uint8_t pi, const enum PacketIdPlay id);

// Clientbound packets
bool sc_statusResponse(uint8_t pi);
bool sc_loginSuccess(int client_fd, const uint8_t *uuid, const char *name);
bool sc_knownPacks(uint8_t pi);
bool sc_sendPluginMessage(uint8_t pi, const char *channel, const uint8_t *data, size_t data_len);
bool sc_finishConfiguration(uint8_t pi);
bool sc_loginPlay(uint8_t pi);
bool sc_synchronizePlayerPosition(uint8_t pi, double x, double y, double z, float yaw,
				 float pitch);
bool sc_setDefaultSpawnPosition(uint8_t pi, int64_t x, int64_t y, int64_t z);
bool sc_startWaitingForChunks(uint8_t pi);
bool sc_playerAbilities(uint8_t pi, uint8_t flags);
bool sc_updateTime(uint8_t pi, uint64_t ticks);
bool sc_setCenterChunk(uint8_t pi, int x, int y);
bool sc_chunkDataAndUpdateLight(uint8_t pi, int _x, int _z);
bool sc_keepAlive(int client_fd);
bool sc_setContainerSlot(uint8_t pi, int window_id, uint16_t slot, uint8_t count, uint16_t item);
int sc_setCursorItem(uint8_t pi, uint16_t item, uint8_t count);
int sc_setHeldItem(uint8_t pi, uint8_t slot);
bool sc_blockUpdate(uint8_t pi, int64_t x, int64_t y, int64_t z, uint8_t block);
bool sc_openScreen(int client_fd, uint8_t window, const char *title, uint16_t length);
bool sc_acknowledgeBlockChange(uint8_t pi, int sequence);
int sc_playerInfoUpdateAddPlayer(uint8_t pi);
int sc_spawnEntity(uint8_t pi, int id, const uint8_t *uuid, enum Entity type, double x, double y, double z,
		   uint8_t yaw, uint8_t pitch);
int sc_spawnEntityPlayer(uint8_t pi, uint8_t spawn_pi);
bool sc_setEntityMetadata(uint8_t pi, int id, const EntityData *metadata, size_t length);
int sc_entityAnimation(uint8_t pi, int id, uint8_t animation);
int sc_teleportEntity(uint8_t pi, int id, double x, double y, double z, float yaw, float pitch);
int sc_setHeadRotation(uint8_t pi, int id, uint8_t yaw);
int sc_updateEntityRotation(uint8_t pi, int id, uint8_t yaw, uint8_t pitch);
int sc_damageEvent(int client_fd, int id, enum Entity type);
int sc_setHealth(uint8_t pi, uint8_t health, uint8_t food, uint16_t saturation);
int sc_respawn(int client_fd);
int sc_systemChat(uint8_t pi, const char *message, uint16_t len);
int sc_entityEvent(uint8_t pi, int entity_id, uint8_t status);
int sc_removeEntity(uint8_t pi, int entity_id);
int sc_pickupItem(uint8_t pi, int collected, int collector, uint8_t count);
int sc_registries(uint8_t pi);

#endif
