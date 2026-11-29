/*
 * File: command.c
 * Purpose: Parses incoming protocol commands and dispatches them to server modules.
 */

#include "server.h"
#include <string.h>

void dispatch_command(Client *c, char *line)
{
    char *tokens[8] = {0};
    char *save = NULL;
    char *p;
    int n = 0;
    if (!line || !*line)
    {
        sendf(c, "ERR|EMPTY_COMMAND");
        return;
    }
    for (p = strtok_r(line, "|", &save); p && n < 8; p = strtok_r(NULL, "|", &save))
    {
        tokens[n++] = p;
    }
    if (n == 0)
    {
        sendf(c, "ERR|EMPTY_COMMAND");
        return;
    }
    if (!strcmp(tokens[0], "MONITOR") && c->role == 1)
    {
        notify_admin_snapshot();
    }
    if (!strcmp(tokens[0], "REGISTER"))
    {
        (void)auth_register(c, tokens);
        return;
    }
    if (!strcmp(tokens[0], "LOGIN"))
    {
        (void)auth_login(c, tokens);
        return;
    }
    if (!strcmp(tokens[0], "PROFILE"))
    {
        (void)auth_profile(c);
        return;
    }
    if (!strcmp(tokens[0], "CHANGE_PASSWORD") ||
        !strcmp(tokens[0], "ADMIN_CHANGE_PASSWORD"))
    {
        (void)auth_change_password(c, tokens);
        return;
    }
    if (!strcmp(tokens[0], "ADMIN_PROFILE"))
    {
        (void)auth_admin_profile(c);
        return;
    }
    if (!strcmp(tokens[0], "ADMIN_CHANGE_USERNAME"))
    {
        (void)auth_admin_change_username(c, tokens);
        return;
    }
    if (!strcmp(tokens[0], "LOGOUT"))
    {
        if (c->role == 2)
        {
            notify_bidder_connection(c->user_id, 0);
        }
        c->role = 0;
        c->user_id = 0;
        c->watched_count = 0;
        sendf(c, "OK|LOGGED_OUT");
        return;
    }
    if (strcmp(tokens[0], "LIST") && strcmp(tokens[0], "DETAIL") && c->role == 0)
    {
        sendf(c, "ERR|AUTHENTICATION_REQUIRED");
        return;
    }
    if (inventory_command(c, tokens))
    {
        return;
    }
    if (auction_command(c, tokens))
    {
        return;
    }
    if (bidding_command(c, tokens))
    {
        return;
    }
    sendf(c, "ERR|UNKNOWN_COMMAND");
}
