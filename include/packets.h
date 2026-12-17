#ifndef H_PACKETS
#define H_PACKETS

// Serverbound packets
bool cs_handshake(uint8_t pi);
bool cs_loginStart(uint8_t pi, uint8_t *uuid, char *name);
bool cs_clientInformation(uint8_t pi);
bool cs_pluginMessage(uint8_t pi);
bool cs_playerAction(uint8_t pi);
bool cs_useItemOn(uint8_t pi);
bool cs_useItem(uint8_t pi);
int cs_setPlayerPositionAndRotation(uint8_t pi, double *x, double *y, double *z, float *yaw,
				    float *pitch, uint8_t *on_ground);
int cs_setPlayerPosition(uint8_t pi, double *x, double *y, double *z, uint8_t *on_ground);
int cs_setPlayerRotation(uint8_t pi, float *yaw, float *pitch, uint8_t *on_ground);
int cs_setPlayerMovementFlags(uint8_t pi, uint8_t *on_ground);
int cs_setHeldItem(uint8_t pi);
int cs_swingArm(uint8_t pi);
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
void sc_statusResponse(uint8_t pi);
void sc_loginSuccess(uint8_t pi, const uint8_t *uuid, const char *name);
void sc_knownPacks(uint8_t pi);
void sc_sendPluginMessage(uint8_t pi, const char *channel, const uint8_t *data, size_t data_len);
void sc_finishConfiguration(uint8_t pi);
void sc_loginPlay(uint8_t pi);
void sc_synchronizePlayerPosition(uint8_t pi, double x, double y, double z, float yaw,
				 float pitch);
void sc_setDefaultSpawnPosition(uint8_t pi, int64_t x, int64_t y, int64_t z);
void sc_startWaitingForChunks(uint8_t pi);
void sc_playerAbilities(uint8_t pi, uint8_t flags);
void sc_updateTime(uint8_t pi, uint64_t ticks);
void sc_setCenterChunk(uint8_t pi, int x, int y);
void sc_chunkDataAndUpdateLight(uint8_t pi, int _x, int _z);
void sc_keepAlive(uint8_t pi);
void sc_setContainerSlot(uint8_t pi, int window_id, uint16_t slot, uint8_t count, uint16_t item);
void sc_setCursorItem(uint8_t pi, uint16_t item, uint8_t count);
void sc_setHeldItem(uint8_t pi, uint8_t slot);
void sc_blockUpdate(uint8_t pi, int64_t x, int64_t y, int64_t z, uint8_t block);
void sc_openScreen(uint8_t pi, uint8_t window, const char *title, uint16_t length);
void sc_acknowledgeBlockChange(uint8_t pi, int sequence);
void sc_playerInfoUpdateAddPlayer(uint8_t pi, uint8_t add_pi);
void sc_spawnEntity(uint8_t pi, int id, const uint8_t *uuid, enum Entity type, double x, double y, double z,
		   uint8_t yaw, uint8_t pitch);
void sc_spawnEntityPlayer(uint8_t pi, uint8_t spawn_pi);
void sc_setEntityMetadata(uint8_t pi, int id, const EntityData *metadata, size_t length);
void sc_entityAnimation(uint8_t pi, int id, uint8_t animation);
void sc_teleportEntity(uint8_t pi, int id, double x, double y, double z, float yaw, float pitch);
void sc_setHeadRotation(uint8_t pi, int id, uint8_t yaw);
void sc_updateEntityRotation(uint8_t pi, int id, uint8_t yaw, uint8_t pitch);
void sc_damageEvent(uint8_t pi, int id, enum Entity type);
void sc_setHealth(uint8_t pi, uint8_t health, uint8_t food, uint16_t saturation);
void sc_respawn(uint8_t pi);
void sc_systemChat(uint8_t pi, const char *message, uint16_t len);
void sc_entityEvent(uint8_t pi, int entity_id, uint8_t status);
void sc_removeEntity(uint8_t pi, int entity_id);
void sc_pickupItem(uint8_t pi, int collected, int collector, uint8_t count);
void sc_registries(uint8_t pi);

#endif
