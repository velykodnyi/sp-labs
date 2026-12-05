#include <stddef.h>

enum { NONE, GLOBAL, STRIPED };

void kv_init(int mode);
int kv_put(const char *key, const char *val);
int kv_get(const char *key, char *buf, size_t cap);
int kv_add(const char *key, long delta);
int kv_swap(const char *a, const char *b);
int kv_save(const char *path);
