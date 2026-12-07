#ifndef SERIALIZE_H
#define SERIALIZE_H

int  initSerializer();
void writeBlockChangesToDisk(const int from, const int to);
void writeChestChangesToDisk(const uint8_t *const storage_ptr, const uint8_t slot);
void writePlayerDataToDisk();
void writeDataToDiskOnInterval();

#endif
