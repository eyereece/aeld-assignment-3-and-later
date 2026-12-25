#include <signal.h>
#include <string.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <syslog.h>

#define BUFFER_SIZE 4096
#define DATA_FILE "/var/tmp/aesdsocketdata"
#define PORT 9000
#define BACKLOG 10

static volatile sig_atomic_t stop_requested = 0;
static volatile sig_atomic_t listening_fd = -1;
static volatile sig_atomic_t connected_fd = -1;

static int append_packet(const char *packet, size_t length)
{
    FILE *file = fopen(DATA_FILE, "ab");

    if (file == NULL) {
        syslog(LOG_ERR, "Failed to open data file: %m");
        return -1;
    }

    if (fwrite(packet, 1, length, file) != length) {
        syslog(LOG_ERR, "Failed to write packet: %m");
        fclose(file);
        return -1;
    }

    if (fclose(file) == EOF) {
        syslog(LOG_ERR, "Failed to close data file: %m");
        return -1;
    }

    return 0;
}

static int send_all(int client_fd,
                    const char *buffer,
                    size_t length)
{
    size_t total_sent = 0;

    while (total_sent < length) {
        ssize_t sent = send(
            client_fd,
            buffer + total_sent,
            length - total_sent,
            MSG_NOSIGNAL
        );

        if (sent < 0) {
            if (stop_requested)
                return -1;

            if (errno == EINTR)
                continue;

            syslog(LOG_ERR, "send failed: %m");
            return -1;
        }

        if (sent == 0) {
            syslog(LOG_ERR, "send made no progress");
            return -1;
        }

        total_sent += (size_t)sent;
    }

    return 0;
}

static int send_file(int client_fd)
{
    FILE *file = fopen(DATA_FILE, "rb");

    if (file == NULL) {
        syslog(LOG_ERR, "Failed to open data file: %m");
        return -1;
    }

    char buffer[BUFFER_SIZE];
    size_t bytes_read;

    while ((bytes_read = fread(buffer, 1,
                               sizeof(buffer), file)) > 0) {

        if (send_all(client_fd, buffer, bytes_read) == -1) {
            fclose(file);
            return -1;
        }
    }

    if (ferror(file)) {
        syslog(LOG_ERR, "Failed to read data file: %m");
        fclose(file);
        return -1;
    }

    if (fclose(file) == EOF) {
        syslog(LOG_ERR, "Failed to close data file: %m");
        return -1;
    }

    return 0;
}

static void handle_client(int client_fd)
{
    char recv_buffer[BUFFER_SIZE];

    char *packet = NULL;
    size_t length = 0;
    size_t capacity = 0;

    while (!stop_requested) {
        ssize_t received = recv(
            client_fd,
            recv_buffer,
            sizeof(recv_buffer),
            0
        );

        // Client disconnected
        if (received == 0)
            break;

        // Receive error
        if (received < 0) {
            if (stop_requested)
                break;

            if (errno == EINTR)
                continue;

            syslog(LOG_ERR, "recv failed: %m");
            break;
        }

        // Process each received byte
        for (ssize_t i = 0; i < received; i++) {

            // Grow packet buffer when full
            if (length == capacity) {
                if (capacity > SIZE_MAX / 2) {
                    syslog(LOG_ERR, "Packet too large");
                    goto cleanup;
                }

                size_t new_capacity =
                    capacity == 0 ? BUFFER_SIZE : capacity * 2;

                char *new_packet = realloc(packet, new_capacity);

                if (new_packet == NULL) {
                    syslog(LOG_ERR, "Memory allocation failed");
                    goto cleanup;
                }

                packet = new_packet;
                capacity = new_capacity;
            }

            // Append received byte
            packet[length++] = recv_buffer[i];

            // Newline marks a complete packet
            if (recv_buffer[i] == '\n') {

                if (append_packet(packet, length) == -1)
                    goto cleanup;

                if (send_file(client_fd) == -1)
                    goto cleanup;

                // Reuse allocated memory for the next packet
                length = 0;
            }
        }
    }

cleanup:
    free(packet);
}

static void signal_handler(int signo)
{
    (void)signo;

    int saved_errno = errno;

    stop_requested = 1;

    if (listening_fd != -1)
        shutdown(listening_fd, SHUT_RDWR);

    if (connected_fd != -1)
        shutdown(connected_fd, SHUT_RDWR);

    errno = saved_errno;
}

static int daemonize(void)
{
    pid_t pid = fork();

    if (pid < 0) {
        syslog(LOG_ERR, "fork failed: %m");
        return -1;
    }

    // Parent process
    if (pid > 0)
        return 1;

    // Child process becomes a new session leader
    if (setsid() == -1) {
        syslog(LOG_ERR, "setsid failed: %m");
        return -1;
    }

    // Avoid holding the original working directory
    if (chdir("/") == -1) {
        syslog(LOG_ERR, "chdir failed: %m");
        return -1;
    }

    // Redirect standard file descriptors to /dev/null
    int null_fd = open("/dev/null", O_RDWR);

    if (null_fd == -1) {
        syslog(LOG_ERR, "Failed to open /dev/null: %m");
        return -1;
    }

    if (dup2(null_fd, STDIN_FILENO) == -1 ||
        dup2(null_fd, STDOUT_FILENO) == -1 ||
        dup2(null_fd, STDERR_FILENO) == -1) {

        syslog(LOG_ERR, "dup2 failed: %m");

        if (null_fd > STDERR_FILENO)
            close(null_fd);

        return -1;
    }

    if (null_fd > STDERR_FILENO)
        close(null_fd);

    return 0;
}

int main(int argc, char *argv[])
{
    int daemon_mode = 0;

    if (argc == 2 && strcmp(argv[1], "-d") == 0) {
        daemon_mode = 1;
    } else if (argc != 1) {
        fprintf(stderr, "Usage: %s [-d]\n", argv[0]);
        return -1;
    }

    int server_fd;
    int client_fd;
    int reuse = 1;
    int exit_status = 0;

    struct sockaddr_in server_addr = {0};
    struct sockaddr_in client_addr;
    socklen_t client_len;

    openlog("aesdsocket", LOG_PID, LOG_USER);

    // Create TCP socket
    server_fd = socket(AF_INET, SOCK_STREAM, 0);

    if (server_fd == -1) {
        perror("socket");
        closelog();
        return -1;
    }

    // Allow the server to restart and reuse the port
    if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR,
                   &reuse, sizeof(reuse)) == -1) {
        perror("setsockopt");
        close(server_fd);
        closelog();
        return -1;
    }

    // Configure server address
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(PORT);
    server_addr.sin_addr.s_addr = htonl(INADDR_ANY);

    // Bind socket to port 9000
    if (bind(server_fd,
             (struct sockaddr *)&server_addr,
             sizeof(server_addr)) == -1) {
        perror("bind");
        close(server_fd);
        closelog();
        return -1;
    }

    // Start listening for connections
    if (listen(server_fd, BACKLOG) == -1) {
        perror("listen");
        close(server_fd);
        closelog();
        return -1;
    }

    listening_fd = server_fd;

    // Register signal handlers
    struct sigaction sa = {0};

    sa.sa_handler = signal_handler;
    sa.sa_flags = 0;

    sigemptyset(&sa.sa_mask);
    sigaddset(&sa.sa_mask, SIGINT);
    sigaddset(&sa.sa_mask, SIGTERM);

    if (sigaction(SIGINT, &sa, NULL) == -1 ||
        sigaction(SIGTERM, &sa, NULL) == -1) {

        perror("sigaction");
        listening_fd = -1;
        close(server_fd);
        closelog();
        return -1;
    }

    // Enter daemon mode after binding and listening
    if (daemon_mode) {
        int result = daemonize();

        if (result != 0) {
            listening_fd = -1;
            close(server_fd);
            closelog();

            return result < 0 ? -1 : 0;
        }
    }

    // Accept client connections
    while (!stop_requested) {
        client_len = sizeof(client_addr);

        client_fd = accept(
            server_fd,
            (struct sockaddr *)&client_addr,
            &client_len
        );

        if (client_fd == -1) {
            if (stop_requested)
                break;

            if (errno == EINTR)
                continue;

            perror("accept");
            exit_status = -1;
            break;
        }

        connected_fd = client_fd;

        syslog(LOG_INFO, "Accepted connection from %s",
               inet_ntoa(client_addr.sin_addr));

        if (!stop_requested)
            handle_client(client_fd);

        connected_fd = -1;
        close(client_fd);

        syslog(LOG_INFO, "Closed connection from %s",
               inet_ntoa(client_addr.sin_addr));
    }

    // Graceful shutdown
    if (stop_requested)
        syslog(LOG_INFO, "Caught signal, exiting");

    listening_fd = -1;
    close(server_fd);

    // Delete the accumulated data file
    if (unlink(DATA_FILE) == -1 && errno != ENOENT) {
        syslog(LOG_ERR, "Failed to delete data file: %m");
        exit_status = -1;
    }

    closelog();

    return exit_status;
}
