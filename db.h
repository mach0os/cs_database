#ifndef DB_H
#define DB_H

#include <stddef.h>
#include <sys/types.h>

typedef struct {
    int id;
    int is_active;
    off_t offset;
} IndexEntry;

typedef struct {
    int fd;
    IndexEntry *index;
    size_t count;
    size_t capacity;
} Database;

int db_open(Database *db, const char *filename);
int db_close(Database *db);
int db_add(Database *db, const char *data);
int db_get(Database *db, int id, char *out_buf, size_t buf_size);
int db_delete(Database *db, int id);
int db_update(Database *db, int id, const char *new_data);

#endif
