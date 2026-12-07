#include "db.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static unsigned int calc_checksum(const char *data) {
    unsigned int sum = 0;
    while (*data) {
        sum = (sum + (unsigned char)(*data)) % 65536;
        data++;
    }
    return sum;
}

static int ensure_capacity(Database *db, size_t min_cap) {
    if (min_cap <= db->capacity) {
        return 0;
    }
    size_t new_cap = db->capacity;
    while (new_cap < min_cap) {
        new_cap *= 2;
    }
    IndexEntry *tmp = realloc(db->index, new_cap * sizeof(IndexEntry));
    if (tmp == NULL) {
        perror("realloc");
        return -1;
    }
    for (size_t i = db->capacity; i < new_cap; i++) {
        tmp[i].id = 0;
        tmp[i].is_active = 0;
        tmp[i].offset = 0;
    }
    db->index = tmp;
    db->capacity = new_cap;
    return 0;
}

static int rebuild_index(Database *db) {
    off_t cur_offset = 0;
    char file_buf[4096];
    char line_buf[1024];
    size_t line_pos = 0;
    ssize_t n;

    while ((n = read(db->fd, file_buf, sizeof(file_buf))) > 0) {
        for (ssize_t i = 0; i < n; i++) {
            if (file_buf[i] == '\n') {
                line_buf[line_pos] = '\0';
                int rec_id = 0, rec_active = 0;
                unsigned int rec_cs = 0;
                if (sscanf(line_buf, "%d|%d|%u|", &rec_id, &rec_active, &rec_cs) == 3 && rec_id >= 1) {
                    if (ensure_capacity(db, (size_t)rec_id) != 0) {
                        return -1;
                    }
                    if ((size_t)rec_id > db->count) {
                        for (size_t k = db->count; k < (size_t)rec_id - 1; k++) {
                            db->index[k].id = (int)(k + 1);
                            db->index[k].is_active = 0;
                            db->index[k].offset = 0;
                        }
                        db->count = (size_t)rec_id;
                    }
                    db->index[rec_id - 1].id = rec_id;
                    db->index[rec_id - 1].is_active = rec_active;
                    db->index[rec_id - 1].offset = cur_offset;
                }
                cur_offset += (off_t)(line_pos + 1);
                line_pos = 0;
            } else if (line_pos < sizeof(line_buf) - 1) {
                line_buf[line_pos++] = file_buf[i];
            }
        }
    }
    if (n < 0) {
        perror("read");
        return -1;
    }
    return 0;
}

int db_open(Database *db, const char *filename) {
    if (db == NULL || filename == NULL) {
        return -1;
    }
    db->fd = open(filename, O_RDWR | O_CREAT, 0644);
    if (db->fd == -1) {
        perror("open");
        return -1;
    }
    db->count = 0;
    db->capacity = 16;
    db->index = calloc(db->capacity, sizeof(IndexEntry));
    if (db->index == NULL) {
        perror("calloc");
        close(db->fd);
        db->fd = -1;
        return -1;
    }
    if (rebuild_index(db) != 0) {
        free(db->index);
        db->index = NULL;
        close(db->fd);
        db->fd = -1;
        return -1;
    }
    return 0;
}

int db_close(Database *db) {
    if (db == NULL) {
        return -1;
    }
    free(db->index);
    db->index = NULL;
    db->count = 0;
    db->capacity = 0;

    if (db->fd != -1 && close(db->fd) == -1) {
        perror("close");
        db->fd = -1;
        return -1;
    }
    db->fd = -1;
    return 0;
}

int db_add(Database *db, const char *data) {
    if (db == NULL || data == NULL) {
        return -1;
    }
    int new_id = (int)(db->count + 1);
    if (ensure_capacity(db, (size_t)new_id) != 0) {
        return -1;
    }
    off_t offset = lseek(db->fd, 0, SEEK_END);
    if (offset == -1) {
        perror("lseek");
        return -1;
    }
    unsigned int cs = calc_checksum(data);
    char line[1024];
    int len = snprintf(line, sizeof(line), "%d|1|%u|%s\n", new_id, cs, data);
    if (len < 0 || (size_t)len >= sizeof(line)) {
        fprintf(stderr, "Record is too long\n");
        return -1;
    }
    if (write(db->fd, line, len) != len) {
        perror("write");
        return -1;
    }
    db->index[db->count].id = new_id;
    db->index[db->count].is_active = 1;
    db->index[db->count].offset = offset;
    db->count++;

    return new_id;
}

int db_get(Database *db, int id, char *out_buf, size_t buf_size) {
    if (db == NULL || out_buf == NULL || buf_size == 0) {
        return -1;
    }
    if (id < 1 || (size_t)id > db->count) {
        return -1;
    }
    IndexEntry entry = db->index[id - 1];
    if (entry.is_active == 0) {
        return -1;
    }
    if (lseek(db->fd, entry.offset, SEEK_SET) == -1) {
        perror("lseek");
        return -1;
    }
    char raw_line[1024];
    ssize_t bytes_read = read(db->fd, raw_line, sizeof(raw_line) - 1);
    if (bytes_read <= 0) {
        perror("read");
        return -1;
    }
    raw_line[bytes_read] = '\0';

    char *newline = strchr(raw_line, '\n');
    if (newline != NULL) {
        *newline = '\0';
    }
    char *p1 = strchr(raw_line, '|');
    if (p1 == NULL) {
        return -1;
    }
    char *p2 = strchr(p1 + 1, '|');
    if (p2 == NULL) {
        return -1;
    }
    char *p3 = strchr(p2 + 1, '|');
    if (p3 == NULL) {
        return -1;
    }
    unsigned int stored_cs = (unsigned int)atoi(p2 + 1);
    const char *text_start = p3 + 1;
    if (calc_checksum(text_start) != stored_cs) {
        fprintf(stderr, "Checksum mismatch for record %d\n", id);
        return -1;
    }
    strncpy(out_buf, text_start, buf_size - 1);
    out_buf[buf_size - 1] = '\0';

    return 0;
}

static int mark_inactive_on_disk(int fd, off_t offset) {
    if (lseek(fd, offset, SEEK_SET) == -1) {
        return -1;
    }

    char header[32];
    ssize_t n = read(fd, header, sizeof(header) - 1);
    if (n <= 0) {
        return -1;
    }
    header[n] = '\0';

    char *p = strchr(header, '|');
    if (p == NULL) {
        return -1;
    }
    off_t flag_pos = offset + (p - header) + 1;
    if (lseek(fd, flag_pos, SEEK_SET) == -1) {
        return -1;
    }
    if (write(fd, "0", 1) != 1) {
        return -1;
    }
    return 0;
}

int db_delete(Database *db, int id) {
    if (db == NULL || id < 1 || (size_t)id > db->count) {
        return -1;
    }
    if (db->index[id - 1].is_active == 0) {
        return -1;
    }
    if (mark_inactive_on_disk(db->fd, db->index[id - 1].offset) != 0) {
        return -1;
    }
    db->index[id - 1].is_active = 0;
    return 0;
}

int db_update(Database *db, int id, const char *new_data) {
    if (db == NULL || new_data == NULL || id < 1) {
        return -1;
    }
    if ((size_t)id > db->count) {
        if (ensure_capacity(db, (size_t)id) != 0) {
            return -1;
        }
        for (size_t k = db->count + 1; k < (size_t)id; k++) {
            off_t empty_off = lseek(db->fd, 0, SEEK_END);
            if (empty_off == -1) {
                return -1;
            }
            char empty_line[64];
            int empty_len = snprintf(empty_line, sizeof(empty_line), "%zu|0|0|\n", k);
            if (write(db->fd, empty_line, empty_len) != empty_len) {
                return -1;
            }
            db->index[k - 1].id = (int)k;
            db->index[k - 1].is_active = 0;
            db->index[k - 1].offset = empty_off;
        }
        db->count = (size_t)id;
    } else if (db->index[id - 1].is_active == 1) {
        if (mark_inactive_on_disk(db->fd, db->index[id - 1].offset) != 0) {
            return -1;
        }
    }

    unsigned int cs = calc_checksum(new_data);
    char line[1024];
    int len = snprintf(line, sizeof(line), "%d|1|%u|%s\n", id, cs, new_data);
    if (len < 0 || (size_t)len >= sizeof(line)) {
        return -1;
    }
    off_t new_offset = lseek(db->fd, 0, SEEK_END);
    if (new_offset == -1) {
        return -1;
    }
    if (write(db->fd, line, len) != len) {
        return -1;
    }
    db->index[id - 1].id = id;
    db->index[id - 1].is_active = 1;
    db->index[id - 1].offset = new_offset;
    return 0;
}