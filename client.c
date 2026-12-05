#include "protocol.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

int extract_line(char *stream_buf, size_t *buf_len, char *out_line, size_t max_line_size) {
    char *nl = memchr(stream_buf, '\n', *buf_len);
    if (nl == NULL) {
        return 0;
    }

    size_t line_len = nl - stream_buf;
    size_t copy_len = line_len;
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

int main(void) {
    int sock_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (sock_fd == -1) {
        perror("socket");
        return 1;
    }

    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(DEFAULT_PORT);

    if (inet_pton(AF_INET, "127.0.0.1", &server_addr.sin_addr) <= 0) {
        perror("inet_pton");
        close(sock_fd);
        return 1;
    }

    if (connect(sock_fd, (struct sockaddr *)&server_addr, sizeof(server_addr)) == -1) {
        perror("connect");
        close(sock_fd);
        return 1;
    }
    printf("Connected to server\n");

    char input[MAX_LINE_LEN];
    char stream_buf[STREAM_BUF_SIZE];
    size_t buf_len = 0;
    char response[MAX_LINE_LEN];

    while (1) {
        printf("> ");
        fflush(stdout);

        if (fgets(input, sizeof(input), stdin) == NULL) {
            printf("\n");
            break;
        }
        if (strcmp(input, "\n") == 0) {
            continue;
        }
        if (strcmp(input, "EXIT\n") == 0 || strcmp(input, "QUIT\n") == 0) {
            break;
        }
        size_t len = strlen(input);
        int is_list = (strcmp(input, "LIST\n") == 0);

        if (write(sock_fd, input, len) != (ssize_t)len) {
            perror("write");
            break;
        }

        int done = 0;
        while (!done) {
            while (extract_line(stream_buf, &buf_len, response, sizeof(response))) {
                printf("%s\n", response);

                if (!is_list) {
                    done = 1;
                    break;
                }
                if (strcmp(response, "END") == 0 || strncmp(response, "ERR", 3) == 0) {
                    done = 1;
                    break;
                }
            }
            if (done) {
                break;
            }
            if (buf_len >= sizeof(stream_buf)) {
                fprintf(stderr, "Server response too long\n");
                done = 1;
                break;
            }
            ssize_t bytes_read = read(sock_fd, stream_buf + buf_len, sizeof(stream_buf) - buf_len);
            if (bytes_read < 0) {
                perror("read");
                close(sock_fd);
                return 1;
            }
            if (bytes_read == 0) {
                printf("Server closed connection\n");
                close(sock_fd);
                return 0;
            }
            buf_len += bytes_read;
        }
    }
    close(sock_fd);
    return 0;
}