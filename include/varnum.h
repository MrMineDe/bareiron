#ifndef H_VARNUM
#define H_VARNUM

#include <stdint.h>

#define SEGMENT_BITS 0x7F
#define CONTINUE_BIT 0x80
#define VARNUM_ERROR 0xFFFFFFFF

int32_t readVarInt(uint8_t pi);
int	sizeVarInt(uint32_t value);
bool    writeVarInt(uint8_t pi, uint32_t value);

#endif
