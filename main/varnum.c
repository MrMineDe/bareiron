#include <stdint.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <stdlib.h>

#include "varnum.h"
#include "globals.h"
#include "tools.h"

int32_t readVarInt(const uint8_t pi)
{
	int32_t value	 = 0;
	int	position = 0;

	while (true) {
		const uint8_t byte = readByte(pi);
		if (recv_count != 1)
			return VARNUM_ERROR;

		value |= (byte & SEGMENT_BITS) << position;

		if ((byte & CONTINUE_BIT) == 0)
			break;

		position += 7;
		if (position >= 32)
			return VARNUM_ERROR;
	}

	return value;
}

uint8_t sizeVarInt(uint32_t value)
{
	uint8_t size = 1;
	while ((value & ~SEGMENT_BITS) != 0) {
		value >>= 7;
		size++;
	}
	return size;
}

void writeVarInt(const uint8_t pi, uint32_t value)
{
	while (true) {
		if ((value & ~SEGMENT_BITS) == 0) {
			writeByte(pi, value);
			return;
		}

		writeByte(pi, (value & SEGMENT_BITS) | CONTINUE_BIT);

		value >>= 7;
	}
}
