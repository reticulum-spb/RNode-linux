#include <stdint.h>
#include <stddef.h>

void dump(char *label, const uint8_t *buf, size_t len);
void log_debug_buffer(const char *label, const uint8_t *buf, size_t len);
uint64_t get_time();
