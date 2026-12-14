#ifndef H_TOOLS
#define H_TOOLS

#include <unistd.h>

#include "globals.h"

static inline int mod_abs(int a, int b)
{
	return ((a % b) + b) % b;
}
static inline int div_floor(int a, int b)
{
	return a % b < 0 ? (a - b) / b : a / b;
}

extern uint64_t total_bytes_received;
ssize_t		recv_all(uint8_t pi, void *buf, size_t n, bool require_first);
ssize_t		send_all(uint8_t pi, const void *buf, ssize_t len);
void		discard_all(uint8_t pi, size_t remaining, uint8_t require_first);

ssize_t writeByte(uint8_t pi, uint8_t byte);
ssize_t writeUint16(uint8_t pi, uint16_t num);
ssize_t writeUint32(uint8_t pi, uint32_t num);
ssize_t writeUint64(uint8_t pi, uint64_t num);
ssize_t writeFloat(uint8_t pi, float num);
ssize_t writeDouble(uint8_t pi, double num);

uint8_t	 readByte(uint8_t pi);
uint16_t readUint16(uint8_t pi);
int16_t	 readInt16(uint8_t pi);
uint32_t readUint32(uint8_t pi);
uint64_t readUint64(uint8_t pi);
int64_t	 readInt64(uint8_t pi);
float	 readFloat(uint8_t pi);
double	 readDouble(uint8_t pi);

ssize_t readLengthPrefixedData(uint8_t pi);
void	readString(uint8_t pi);
void	readStringN(uint8_t pi, uint32_t max_length);

uint32_t fast_rand();
uint64_t splitmix64(uint64_t state);

#ifdef ESP_PLATFORM
#include "esp_timer.h"
#define get_program_time esp_timer_get_time
#else
int64_t get_program_time();
#endif

#endif
