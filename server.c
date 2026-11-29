#define _POSIX_C_SOURCE 200809L

/*
 * File: server.c
 * Purpose: Server entry point, startup configuration, signal handling, and shutdown
 * orchestration.
 */
#include "server.h"
#include "socket_manager.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static int signal_pipe[2] =
{
    -1,
    -1
};
static void request_shutdown(int sig)
{
    char b = (char)sig;
    if (signal_pipe[1] >= 0)
    {
        (void)write(signal_pipe[1], &b, 1);
    }
}

int main(void)
{
    int listener;
    int opt = 1;
    int port = SERVER_PORT;
    const char *port_env = getenv("AUCTION_PORT");
    struct sockaddr_in addr;
    struct sigaction sa;
    umask(0077);
    if (port_env && *port_env)
    {
        char *end = NULL;
        long parsed = strtol(port_env, &end, 10);
        if (!end || *end || parsed < 1 || parsed > 65535)
        {
            fprintf(stderr, "Invalid AUCTION_PORT\n");
            return EXIT_FAILURE;
        }
        port = (int)parsed;
    }
    memset(&g_server, 0, sizeof(g_server));
    if (storage_load() < 0 || auth_admin_initialize() < 0)
    {
        fprintf(stderr, "Unable to load/persist database files or initialize admin credentials in ./data\n");
        return EXIT_FAILURE;
    }
    if (pipe(signal_pipe) < 0)
    {
        perror("pipe");
        return EXIT_FAILURE;
    }
    fcntl(signal_pipe[1], F_SETFL, fcntl(signal_pipe[1], F_GETFL, 0) | O_NONBLOCK);
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = request_shutdown;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGTSTP, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    listener = socket(AF_INET, SOCK_STREAM, 0);
    if (listener < 0)
    {
        perror("socket");
        return EXIT_FAILURE;
    }
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    fcntl(listener, F_SETFL, fcntl(listener, F_GETFL, 0) | O_NONBLOCK);
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((unsigned short)port);
    if (bind(listener, (struct sockaddr *)&addr, sizeof(addr)) < 0 ||
        listen(listener, 64) < 0)
    {
        perror("bind/listen");
        close(listener);
        return EXIT_FAILURE;
    }
    printf("E-Auction server listening on TCP port %d\n", port);
    printf("Administrator credentials are stored securely in data/state.db.\n");
    printf("Use Admin Profile to change the administrator username or password.\n");
    printf("Ctrl+C, Ctrl+Z or SIGTERM initiates graceful shutdown.\n");
    app_log("SERVER_STARTED port=%d", port);
    (void)socket_manager_run(listener, signal_pipe[0]);
    close(listener);
    shutdown_server();
    close(signal_pipe[0]);
    close(signal_pipe[1]);
    puts("Server stopped cleanly.");
    return EXIT_SUCCESS;
}
