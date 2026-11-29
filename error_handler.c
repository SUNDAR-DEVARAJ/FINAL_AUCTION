/*
 * File: error_handler.c
 * Purpose: Centralized application error and event logging helpers.
 */

#include "server.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

int send_text(int fd, const char *s)
{
    size_t n = strlen(s);
    size_t p = 0;
    while (p < n)
    {
        ssize_t k = send(fd, s + p, n - p, MSG_NOSIGNAL);
        if (k <= 0)
        {
            return -1;
        }
        p += (size_t)k;
    }
    return 0;
}

void sendf(Client *c, const char *fmt, ...)
{
    char b[MAX_LINE + 2];
    va_list ap;
    int n;
    if (!c || !c->active)
    {
        return;
    }
    va_start(ap, fmt);
    n = vsnprintf(b, sizeof(b) - 1, fmt, ap);
    va_end(ap);
    if (n < 0)
    {
        return;
    }
    if ((size_t)n >= sizeof(b) - 1)
    {
        n = (int)sizeof(b) - 2;
    }
    b[n++] = '\n';
    b[n] = '\0';
    (void)send_text(c->fd, b);
}
