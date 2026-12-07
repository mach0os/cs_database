#include "protocol.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "db.h"

int extract_line(char *stream_buf, size_t *buf_len, char *out_line, size_t max_line_size) {
    char *nl = memchr(stream_buf, '\n', *buf_len);
    if (nl == NULL) {
        return 0;
    }
    size_t line_len = nl - stream_buf;
    size_t copy_len = line_len;

    if (copy_len > 0 && stream_buf[copy_len - 1] == '\r') {
        copy_len--;
    }
    if (copy_len >= max_line_size) {
        copy_len = max_line_size - 1;
    }

    memcpy(out_line, stream_buf, copy_len);
    out_line[copy_len] = '\0';
    size_t rem = *buf_len - (line_len + 1);
    memmove(stream_buf, nl + 1, rem);
    *buf_len = rem;
    return 1;
}

void handle_command(int client_fd, Database *db, const char *line) {
    char filename[256];
    int index;
    int offset = 0;
    char record_buf[1024];
    char resp[1100];

    if (sscanf(line, "OPEN %255s", filename) == 1) {
        if (db->fd != -1) {
            db_close(db);
        }
        if (db_open(db, filename) == 0) {
            printf("Opened file %s\n", filename);
            write(client_fd, "OK OPENED\n", 10);
        } else {
            write(client_fd, "ERR cannot open db\n", 19);
        }
    } else if (sscanf(line, "READ %d", &index) == 1) {
        if (db->fd == -1) {
            write(client_fd, "ERR db not opened\n", 18);
            return;
        }
        if (db_get(db, index, record_buf, sizeof(record_buf)) != 0) {
            write(client_fd, "ERR record not found\n", 21);
        } else {
            snprintf(resp, sizeof(resp), "OK %s\n", record_buf);
            write(client_fd, resp, strlen(resp));
        }
    } else if (strcmp(line, CMD_LIST) == 0) {
        if (db->fd == -1) {
            write(client_fd, "ERR db not opened\n", 18);
            return;
        }
        size_t active_count = 0;
        for (size_t i = 0; i < db->count; i++) {
            if (db->index[i].is_active == 1) {
                active_count++;
            }
        }

        snprintf(resp, sizeof(resp), "OK %zu\n", active_count);
        write(client_fd, resp, strlen(resp));

        for (size_t i = 0; i < db->count; i++) {
            if (db->index[i].is_active == 1) {
                if (db_get(db, db->index[i].id, record_buf, sizeof(record_buf)) == 0) {
                    snprintf(resp, sizeof(resp), "%d %s\n", db->index[i].id, record_buf);
                    write(client_fd, resp, strlen(resp));
                }
            }
        }
        write(client_fd, "END\n", 4);
    } else if (sscanf(line, "DELETE %d", &index) == 1) {
        if (db->fd == -1) {
            write(client_fd, "ERR db not opened\n", 18);
            return;
        }
        if (db_delete(db, index) == 0) {
            write(client_fd, "OK deleted\n", 11);
        } else {
            write(client_fd, "ERR delete failed\n", 18);
        }
    } else if (strncmp(line, "APPEND ", 7) == 0 && line[7] != '\0') {
        if (db->fd == -1) {
            write(client_fd, "ERR db not opened\n", 18);
            return;
        }
        int new_id = db_add(db, line + 7);
        if (new_id != -1) {
            snprintf(resp, sizeof(resp), "OK %d\n", new_id);
            write(client_fd, resp, strlen(resp));
        } else {
            write(client_fd, "ERR append failed\n", 18);
        }
    } else if (sscanf(line, "WRITE %d %n", &index, &offset) == 1 && line[offset] != '\0') {
        if (db->fd == -1) {
            write(client_fd, "ERR db not opened\n", 18);
            return;
        }
        const char *data = line + offset;
        if (db_update(db, index, data) == 0) {
            write(client_fd, "OK updated\n", 11);
        } else {
            write(client_fd, "ERR update failed\n", 18);
        }
    } else {
        printf("ERR\n");
        write(client_fd, "ERR unknown command\n", 20);
    }
}

int main(void) {
    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd == -1) {
        perror("socket");
        return 1;
    }

    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(DEFAULT_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(server_fd, (struct sockaddr *)&addr, sizeof(addr)) == -1) {
        perror("bind");
        close(server_fd);
        return 1;
    }
    if (listen(server_fd, 5) == -1) {
        perror("listen");
        close(server_fd);
        return 1;
    }

    printf("Server listening on port %d...\n", DEFAULT_PORT);

    while (1) {
        int client_fd = accept(server_fd, NULL, NULL);
        if (client_fd == -1) {
            perror("accept");
            continue;
        }
        printf("Client connected\n");

        char stream_buf[STREAM_BUF_SIZE];
        size_t buf_len = 0;
        char line[MAX_LINE_LEN];
        Database db;
        memset(&db, 0, sizeof(db));
        db.fd = -1;

        while (1) {
            if (buf_len >= sizeof(stream_buf)) {
                buf_len = 0;
                break;
            }
            ssize_t bytes_read = read(client_fd, stream_buf + buf_len, sizeof(stream_buf) - buf_len);
            if (bytes_read < 0) {
                perror("read");
                break;
            } else if (bytes_read == 0) {
                printf("Client disconnected\n");
                break;
            } else {
                buf_len += bytes_read;
                while (extract_line(stream_buf, &buf_len, line, sizeof(line))) {
                    handle_command(client_fd, &db, line);
                }
            }
        }

        if (db.fd != -1) {
            db_close(&db);
        }
        close(client_fd);
    }

    close(server_fd);
    return 0;
}