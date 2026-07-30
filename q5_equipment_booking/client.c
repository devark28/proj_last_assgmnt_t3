#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>

#define PORT 9090
#define BUFFER_SIZE 1024

/* Mirrors server.c's read_line: TCP delivers a byte stream, not messages,
   so responses are reassembled one line at a time regardless of how the
   server's writes happened to be chunked on the wire. */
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

static void strip_newline(char *text) {
    size_t len = strlen(text);
    if (len > 0 && text[len - 1] == '\n') {
        text[len - 1] = '\0';
    }
}

int main(void) {
    int sock_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (sock_fd < 0) {
        perror("socket creation failed");
        exit(EXIT_FAILURE);
    }

    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(PORT);
    if (inet_pton(AF_INET, "127.0.0.1", &server_addr.sin_addr) <= 0) {
        perror("invalid server address");
        exit(EXIT_FAILURE);
    }

    if (connect(sock_fd, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        perror("connection to server failed");
        exit(EXIT_FAILURE);
    }

    char user_id[32], password[32], line[BUFFER_SIZE];

    printf("User ID: ");
    if (!fgets(user_id, sizeof(user_id), stdin)) {
        printf("No input received, closing connection.\n");
        close(sock_fd);
        return 1;
    }
    strip_newline(user_id);

    printf("Password: ");
    if (!fgets(password, sizeof(password), stdin)) {
        printf("No input received, closing connection.\n");
        close(sock_fd);
        return 1;
    }
    strip_newline(password);

    snprintf(line, sizeof(line), "AUTH %s %s", user_id, password);
    send_line(sock_fd, line);

    if (read_line(sock_fd, line, sizeof(line)) <= 0) {
        printf("Server closed the connection unexpectedly.\n");
        close(sock_fd);
        return 1;
    }

    if (strcmp(line, "AUTH_OK") != 0) {
        printf("Authentication failed. Invalid user ID or password.\n");
        close(sock_fd);
        return 1;
    }
    printf("Authentication successful. Welcome, %s.\n", user_id);

    /* Read the equipment list block up to the END marker. */
    printf("\nAvailable equipment:\n");
    while (1) {
        if (read_line(sock_fd, line, sizeof(line)) <= 0) {
            printf("Server closed the connection unexpectedly.\n");
            close(sock_fd);
            return 1;
        }
        if (strcmp(line, "END") == 0) {
            break;
        }
        if (strcmp(line, "EQUIPMENT_LIST") == 0) {
            continue;
        }
        printf("  %s\n", line);
    }

    printf("\nSelect equipment number to reserve (0 to skip): ");
    int selection = 0;
    if (fgets(line, sizeof(line), stdin)) {
        selection = atoi(line);
    }

    if (selection == 0) {
        send_line(sock_fd, "QUIT");
    } else {
        snprintf(line, sizeof(line), "RESERVE %d", selection);
        send_line(sock_fd, line);

        if (read_line(sock_fd, line, sizeof(line)) <= 0) {
            printf("Server closed the connection unexpectedly.\n");
            close(sock_fd);
            return 1;
        }

        if (strncmp(line, "RESERVED", 8) == 0) {
            printf("Reservation successful: %s\n", line + 9);
        } else if (strncmp(line, "DENIED", 6) == 0) {
            printf("Reservation denied: %s\n", line + 7);
        } else {
            printf("Reservation request rejected: %s\n", line);
        }
    }

    printf("Session closed. Goodbye, %s\n", user_id);
    close(sock_fd);
    return 0;
}
