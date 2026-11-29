/*
 * File: shutdown.c
 * Purpose: Graceful server shutdown and final persistence of application state.
 */

#include "server.h"
#include <stdio.h>
#include <unistd.h>

void shutdown_server(void)
{
    int i;
    app_log("GRACEFUL_SHUTDOWN_BEGIN");
    for (i = 0; i < MAX_CLIENTS; i++)
    {
        if (g_server.clients[i].active)
        {
            sendf(&g_server.clients[i],
                  "EVENT|SERVER_SHUTTING_DOWN|Reconnect after restart");
        }
    }
    if (storage_save_all() < 0)
    {
        app_log("FATAL|FINAL_PERSISTENCE_FAILURE");
        fprintf(stderr, "Warning: final persistence failed; inspect data directory.\n");
    }
    else
    {
        app_log("GRACEFUL_SHUTDOWN_DATA_SAVED");
    }
    for (i = 0; i < MAX_CLIENTS; i++)
    {
        if (g_server.clients[i].active)
        {
            close(g_server.clients[i].fd);
            g_server.clients[i].active = 0;
            g_server.clients[i].fd = -1;
        }
    }
    app_log("GRACEFUL_SHUTDOWN_COMPLETE");
}
