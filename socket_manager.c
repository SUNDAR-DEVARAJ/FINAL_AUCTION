#define _POSIX_C_SOURCE 200809L

/*
 * File: socket_manager.c
 * Purpose: Non-blocking TCP listener, poll loop, client lifecycle, and input framing.
 */
#include "server.h"
#include "socket_manager.h"
#include <errno.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static void close_client(Client *c)
{
    if (c->active)
    {
        int was_bidder = (c->role == 2);
        int bidder_id = c->user_id;
        app_log("CLIENT_DISCONNECTED fd=%d", c->fd);
        close(c->fd);
        memset(c, 0, sizeof(*c));
        c->fd = -1;
        if (was_bidder)
        {
            notify_bidder_connection(bidder_id, 0);
        }
    }
}

void remove_client(Client *c)
{
    close_client(c);
}

static void accept_clients(int listener)
{
    for (;;)
    {
        int fd = accept(listener, NULL, NULL);
        int i;
        if (fd < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK)
            {
                return;
            }
            app_log("ACCEPT_ERROR errno=%d", errno);
            return;
        }
        for (i = 0; i < MAX_CLIENTS; ++i)
        {
            if (!g_server.clients[i].active)
            {
                break;
            }
        }
        if (i == MAX_CLIENTS)
        {
            (void)send_text(fd, "ERR|SERVER_BUSY\n");
            close(fd);
            continue;
        }
        memset(&g_server.clients[i], 0, sizeof(Client));
        g_server.clients[i].fd = fd;
        g_server.clients[i].active = 1;
        app_log("CLIENT_CONNECTED fd=%d", fd);
    }
}

int socket_manager_run(int listener, int signal_fd)
{
    struct pollfd pfds[2 + MAX_CLIENTS];
    Client *map[2 + MAX_CLIENTS];
    char signal_byte[32];
    while (!g_server.shutting_down)
    {
        int i;
        int n = 2;
        int ready;
        pfds[0] = (struct pollfd)
        {
            listener,
            POLLIN,
            0
        };
        pfds[1] = (struct pollfd)
        {
            signal_fd,
            POLLIN,
            0
        };
        map[0] = NULL;
        map[1] = NULL;
        for (i = 0; i < MAX_CLIENTS; ++i)
        {
            if (g_server.clients[i].active)
            {
                pfds[n] = (struct pollfd)
                {
                    g_server.clients[i].fd,
                    POLLIN,
                    0
                };
                map[n] = &g_server.clients[i];
                ++n;
            }
        }
        ready = poll(pfds, (nfds_t)n, 500);
        if (ready < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            app_log("POLL_ERROR errno=%d", errno);
            break;
        }
        if (pfds[1].revents & POLLIN)
        {
            (void)read(signal_fd, signal_byte, sizeof(signal_byte));
            g_server.shutting_down = 1;
            break;
        }
        if (pfds[0].revents & POLLIN)
        {
            accept_clients(listener);
        }
        for (i = 2; i < n; ++i)
        {
            Client *c = map[i];
            if (!c || !c->active)
            {
                continue;
            }
            if (pfds[i].revents & (POLLERR | POLLHUP | POLLNVAL))
            {
                close_client(c);
                continue;
            }
            if (pfds[i].revents & POLLIN)
            {
                char chunk[512];
                ssize_t got = recv(c->fd, chunk, sizeof(chunk), 0);
                ssize_t k;
                if (got <= 0)
                {
                    close_client(c);
                    continue;
                }
                for (k = 0; k < got && c->active; ++k)
                {
                    char ch = chunk[k];
                    if (ch == '\r')
                    {
                        continue;
                    }
                    if (ch == '\n')
                    {
                        c->input[c->used] = '\0';
                        dispatch_command(c, c->input);
                        c->used = 0;
                    }
                    else if (c->used < sizeof(c->input) - 1)
                    {
                        c->input[c->used++] = ch;
                    }
                    else
                    {
                        sendf(c, "ERR|COMMAND_TOO_LONG");
                        close_client(c);
                    }
                }
            }
        }
        auction_tick();
    }
    return 0;
}
