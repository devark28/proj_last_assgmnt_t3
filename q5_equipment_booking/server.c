#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <pthread.h>
#include <arpa/inet.h>
#include <sys/socket.h>

#define PORT 9090
#define BUFFER_SIZE 1024
#define USERS_FILE "users.txt"
#define MAX_REGISTERED_USERS 32
#define MAX_CONNECTED_USERS 32
#define MAX_EQUIPMENT 5

typedef struct {
    char id[32];
    char password[32];
} registered_user_t;

typedef struct {
    char name[64];
    char reserved_by[32]; /* empty string means available */
} equipment_t;

typedef struct {
    int fd;
    struct sockaddr_in addr;
} client_info_t;

static registered_user_t registered_users[MAX_REGISTERED_USERS];
static int registered_user_count = 0;

static equipment_t equipment[MAX_EQUIPMENT] = {
    {"Oscilloscope", ""},
    {"3D Printer", ""},
    {"Soldering Station", ""},
    {"Spectrometer", ""},
    {"VR Headset", ""}
};
static pthread_mutex_t equipment_lock = PTHREAD_MUTEX_INITIALIZER;

static char connected_users[MAX_CONNECTED_USERS][32];
static int connected_count = 0;
static pthread_mutex_t clients_lock = PTHREAD_MUTEX_INITIALIZER;

/* A single printf() call is atomic with respect to other threads (glibc
   locks the stream for its duration), but print_status() below makes
   several separate calls to lay out one status block -- without this lock,
   two threads' blocks can interleave line by line on the console. */
static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;

/* Loads "id:password" lines from USERS_FILE into registered_users. This file
   lives next to the binary, not inside it, so credentials can be edited or
   rotated without recompiling the server. */
static void load_registered_users(void) {
    FILE *fp = fopen(USERS_FILE, "r");
    if (!fp) {
        perror("could not open " USERS_FILE);
        exit(EXIT_FAILURE);
    }

    char line[128];
    while (registered_user_count < MAX_REGISTERED_USERS && fgets(line, sizeof(line), fp)) {
        char id[32], password[32];
        if (sscanf(line, "%31[^:]:%31s", id, password) == 2) {
            strcpy(registered_users[registered_user_count].id, id);
            strcpy(registered_users[registered_user_count].password, password);
            registered_user_count++;
        }
    }
    fclose(fp);
    printf("[server] loaded %d registered user(s) from %s\n", registered_user_count, USERS_FILE);
}

static int authenticate(const char *id, const char *password) {
    for (int i = 0; i < registered_user_count; i++) {
        if (strcmp(registered_users[i].id, id) == 0 && strcmp(registered_users[i].password, password) == 0) {
            return 1;
        }
    }
    return 0;
}

static void add_connected_user(const char *id) {
    pthread_mutex_lock(&clients_lock);
    if (connected_count < MAX_CONNECTED_USERS) {
        strcpy(connected_users[connected_count], id);
        connected_count++;
    }
    pthread_mutex_unlock(&clients_lock);
}

static void remove_connected_user(const char *id) {
    pthread_mutex_lock(&clients_lock);
    for (int i = 0; i < connected_count; i++) {
        if (strcmp(connected_users[i], id) == 0) {
            /* swap-remove: overwrite this slot with the last one and shrink */
            strcpy(connected_users[i], connected_users[connected_count - 1]);
            connected_count--;
            break;
        }
    }
    pthread_mutex_unlock(&clients_lock);
}

/* Reads one '\n'-terminated line, stripping a trailing '\r' if present.
   TCP is a byte stream, not a message stream, so a single recv() is not
   guaranteed to return a whole line -- this reassembles one byte at a time
   until the delimiter arrives, a short read, a closed connection, or an
   error. Returns the line length, 0 on a clean disconnect, -1 on error. */
static ssize_t read_line(int fd, char *buf, size_t max_len) {
    size_t i = 0;
    while (i < max_len - 1) {
        char c;
        ssize_t n = recv(fd, &c, 1, 0);
        if (n <= 0) {
            return n;
        }
        if (c == '\n') {
            break;
        }
        if (c != '\r') {
            buf[i++] = c;
        }
    }
    buf[i] = '\0';
    return (ssize_t)i;
}

static void send_line(int fd, const char *text) {
    char line[BUFFER_SIZE];
    snprintf(line, sizeof(line), "%s\n", text);
    send(fd, line, strlen(line), 0);
}

/* Prints connected users and equipment status. Each shared table is locked,
   copied locally, and unlocked before anything is printed, so this never
   holds two locks at once and never blocks a reservation just to log. */
static void print_status(void) {
    char users_copy[MAX_CONNECTED_USERS][32];
    int users_count;
    pthread_mutex_lock(&clients_lock);
    users_count = connected_count;
    memcpy(users_copy, connected_users, sizeof(char) * 32 * connected_count);
    pthread_mutex_unlock(&clients_lock);

    equipment_t equipment_copy[MAX_EQUIPMENT];
    pthread_mutex_lock(&equipment_lock);
    memcpy(equipment_copy, equipment, sizeof(equipment));
    pthread_mutex_unlock(&equipment_lock);

    pthread_mutex_lock(&log_lock);
    printf("[server] --- status ---\n");
    printf("[server] connected users (%d): ", users_count);
    for (int i = 0; i < users_count; i++) {
        printf("%s%s", users_copy[i], i + 1 < users_count ? ", " : "");
    }
    printf("\n");
    printf("[server] equipment:\n");
    for (int i = 0; i < MAX_EQUIPMENT; i++) {
        if (equipment_copy[i].reserved_by[0]) {
            printf("[server]   %d) %-20s reserved by %s\n", i + 1, equipment_copy[i].name, equipment_copy[i].reserved_by);
        } else {
            printf("[server]   %d) %-20s available\n", i + 1, equipment_copy[i].name);
        }
    }
    printf("[server] --------------\n");
    pthread_mutex_unlock(&log_lock);
}

static void send_equipment_list(int fd) {
    char body[BUFFER_SIZE];
    int offset = 0;

    pthread_mutex_lock(&equipment_lock);
    offset += snprintf(body + offset, sizeof(body) - offset, "EQUIPMENT_LIST\n");
    for (int i = 0; i < MAX_EQUIPMENT; i++) {
        offset += snprintf(body + offset, sizeof(body) - offset, "%d) %s [%s]\n",
                            i + 1, equipment[i].name, equipment[i].reserved_by[0] ? "reserved" : "available");
    }
    pthread_mutex_unlock(&equipment_lock);

    offset += snprintf(body + offset, sizeof(body) - offset, "END\n");
    send(fd, body, strlen(body), 0);
}

/* Handles a single reservation request. The lock is held for the entire
   check-then-set decision, so two clients requesting the same item at the
   same time cannot both see it as available -- one is serialized behind
   the other and gets DENIED once it takes the lock. */
static void handle_reserve(int fd, const char *user_id, int index) {
    char msg[128];

    pthread_mutex_lock(&equipment_lock);
    if (index < 1 || index > MAX_EQUIPMENT) {
        pthread_mutex_unlock(&equipment_lock);
        send_line(fd, "INVALID selection out of range");
        return;
    }

    equipment_t *item = &equipment[index - 1];
    if (item->reserved_by[0] != '\0') {
        snprintf(msg, sizeof(msg), "DENIED %s is already reserved by %s", item->name, item->reserved_by);
        pthread_mutex_unlock(&equipment_lock);
        send_line(fd, msg);
        printf("[server] %s's request for '%s' was denied (already reserved)\n", user_id, item->name);
    } else {
        strncpy(item->reserved_by, user_id, sizeof(item->reserved_by) - 1);
        snprintf(msg, sizeof(msg), "RESERVED %s", item->name);
        pthread_mutex_unlock(&equipment_lock);
        send_line(fd, msg);
        printf("[server] %s reserved '%s'\n", user_id, item->name);
    }
    print_status();
}

static void* client_thread(void *arg) {
    client_info_t *info = arg;
    int fd = info->fd;
    char ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &info->addr.sin_addr, ip, sizeof(ip));
    int port = ntohs(info->addr.sin_port);
    free(info);

    char line[BUFFER_SIZE];
    char user_id[32] = "";

    if (read_line(fd, line, sizeof(line)) <= 0) {
        close(fd);
        return NULL;
    }

    char cmd[16] = "", id[32] = "", password[32] = "";
    int fields = sscanf(line, "%15s %31s %31s", cmd, id, password);
    if (fields != 3 || strcmp(cmd, "AUTH") != 0 || !authenticate(id, password)) {
        send_line(fd, "AUTH_FAIL");
        printf("[server] authentication failed for '%s' from %s:%d\n", id, ip, port);
        close(fd);
        return NULL;
    }
    strcpy(user_id, id);

    send_line(fd, "AUTH_OK");
    add_connected_user(user_id);
    printf("[server] %s authenticated from %s:%d\n", user_id, ip, port);
    print_status();

    send_equipment_list(fd);

    while (1) {
        ssize_t n = read_line(fd, line, sizeof(line));
        if (n <= 0) {
            break; /* client disconnected, expectedly or not -- either way just stop */
        }
        if (strcmp(line, "QUIT") == 0) {
            break;
        }

        int index;
        if (sscanf(line, "RESERVE %d", &index) == 1) {
            handle_reserve(fd, user_id, index);
        } else {
            send_line(fd, "ERROR unknown command");
        }
    }

    remove_connected_user(user_id);
    printf("[server] %s disconnected\n", user_id);
    print_status();
    close(fd);
    return NULL;
}

int main(void) {
    /* stdout is fully buffered (not line-buffered) whenever it isn't a
       terminal -- e.g. redirected to a log file -- so without this, every
       status line above would sit in libc's buffer instead of reaching the
       log until the process exits. This is a long-running server whose
       console output is the whole point, so force line buffering. */
    setvbuf(stdout, NULL, _IOLBF, 0);

    /* Without this, writing to a socket the peer already closed raises
       SIGPIPE, whose default action kills the whole server process -- one
       client disconnecting mid-write would take every other client down. */
    signal(SIGPIPE, SIG_IGN);

    load_registered_users();

    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) {
        perror("socket creation failed");
        exit(EXIT_FAILURE);
    }

    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY;
    server_addr.sin_port = htons(PORT);

    if (bind(server_fd, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        perror("bind failed");
        close(server_fd);
        exit(EXIT_FAILURE);
    }

    if (listen(server_fd, 16) < 0) {
        perror("listen failed");
        close(server_fd);
        exit(EXIT_FAILURE);
    }

    printf("[server] equipment booking server listening on port %d\n", PORT);

    while (1) {
        struct sockaddr_in client_addr;
        socklen_t addr_len = sizeof(client_addr);
        int client_fd = accept(server_fd, (struct sockaddr *)&client_addr, &addr_len);
        if (client_fd < 0) {
            perror("accept failed");
            continue;
        }

        client_info_t *info = malloc(sizeof(client_info_t));
        info->fd = client_fd;
        info->addr = client_addr;

        pthread_t tid;
        pthread_create(&tid, NULL, client_thread, info);
        pthread_detach(tid);
    }

    close(server_fd);
    return 0;
}
