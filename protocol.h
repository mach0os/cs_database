// протокол обмена
#ifndef PROTOCOL_H
#define PROTOCOL_H

#define DEFAULT_PORT 8080
#define MAX_LINE_LEN 1024
#define STREAM_BUF_SIZE 4096

#define CMD_OPEN "OPEN"
#define CMD_READ "READ"
#define CMD_WRITE "WRITE"
#define CMD_APPEND "APPEND"
#define CMD_DELETE "DELETE"
#define CMD_LIST "LIST"
#define RESP_OK "OK"
#define RESP_ERR "ERR"
#define RESP_END "END"

#endif