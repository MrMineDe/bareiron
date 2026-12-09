#ifndef H_HANDLE_PACKETS
#define H_HANDLE_PACKETS

void handlePacket(const int client_fd, const int length, const int packet_id, const enum CLIENT_STATE state);

#endif
