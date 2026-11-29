#define _POSIX_C_SOURCE 200809L

/*
 * File: net_client.c
 * Purpose: Reusable TCP client connection, send, receive, and event-display functions.
 */
#include "net_client.h"
#include "common.h"
#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <poll.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/socket.h>
#include <termios.h>
#include <unistd.h>

int connect_to_server(int argc, char **argv)
{
    const char *host = argc > 1 ? argv[1] : getenv("AUCTION_SERVER_HOST");
    const char *port_env = getenv("AUCTION_SERVER_PORT");
    int port = SERVER_PORT;
    int fd;
    struct sockaddr_in a;
    if (!host)
    {
        host = "127.0.0.1";
    }
    if (port_env && *port_env)
    {
        char *end = NULL;
        long parsed = strtol(port_env, &end, 10);
        if (!end || *end || parsed < 1 || parsed > 65535)
        {
            return -1;
        }
        port = (int)parsed;
    }
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
    {
        return -1;
    }
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)port);
    if (inet_pton(AF_INET, host, &a.sin_addr) != 1 ||
        connect(fd, (struct sockaddr *)&a, sizeof(a)) < 0)
    {
        close(fd);
        return -1;
    }
    return fd;
}

int send_command(int fd, const char *s)
{
    size_t n = strlen(s);
    size_t p = 0;
    while (p < n)
    {
        ssize_t k = send(fd, s + p, n - p, 0);
        if (k <= 0)
        {
            return -1;
        }
        p += (size_t)k;
    }
    return send(fd, "\n", 1, 0) == 1 ? 0 : -1;
}

int read_line(int fd, char *b, size_t cap)
{
    size_t n = 0;
    while (n < cap - 1)
    {
        char ch;
        ssize_t k = recv(fd, &ch, 1, 0);
        if (k <= 0)
        {
            return -1;
        }
        if (ch == '\n')
        {
            break;
        }
        if (ch != '\r')
        {
            b[n++] = ch;
        }
    }
    b[n] = '\0';
    return 0;
}

void display_server_event(const char *line)
{
    char copy[MAX_LINE];
    char *fields[12] = {0};
    char *save = NULL;
    char *token;
    int count = 0;
    if (!line || strncmp(line, "EVENT|", 6) != 0)
    {
        return;
    }
    snprintf(copy, sizeof(copy), "%s", line);
    for (token = strtok_r(copy, "|", &save); token && count < 12;
         token = strtok_r(NULL, "|", &save))
    {
        fields[count++] = token;
    }
    /* Presence events update the monitoring data model; do not print a second
       standalone live-status message outside the monitoring table. */
    if (count >= 6 && strcmp(fields[1], "BIDDER_CONNECTION") == 0)
    {
        return;
    }
    else if (count >= 4 && strcmp(fields[1], "ADMIN_SNAPSHOT") == 0)
    {
        return;
    }
    else if (count >= 9 && strcmp(fields[1], "BID_UPDATE") == 0)
    {
        printf("\n[REAL-TIME AUCTION UPDATE] %s (Item #%s): highest bid Rs.%s by %s; "
               "%s bids.\n",
               fields[3],
               fields[2],
               fields[4],
               fields[6],
               fields[7]);
    }
    else if (count >= 6 && strcmp(fields[1], "OUTBID") == 0)
    {
        printf("\n[OUTBID ALERT] You have been outbid on %s (Item #%s). New highest "
               "bid: Rs.%s by %s.\n",
               fields[3],
               fields[2],
               fields[4],
               fields[5]);
    }
    else if (count >= 8 && strcmp(fields[1], "AUCTION_STATUS") == 0)
    {
        printf(
            "\n[AUCTION STATUS] %s (Item #%s) is now %s. Current highest bid: Rs.%s.\n",
            fields[3],
            fields[2],
            fields[4],
            fields[5]);
    }
    else if (count >= 8 && strcmp(fields[1], "AUCTION_STATE") == 0)
    {
        printf("\n[WATCHING AUCTION] %s (Item #%s): %s; highest bid Rs.%s; %s bids.\n",
               fields[3],
               fields[2],
               fields[4],
               fields[5],
               fields[7]);
    }
    else
    {
        printf("\n[AUCTION EVENT] %s\n", line);
    }
    fflush(stdout);
}

int read_response_line(int fd, char *buffer, size_t capacity)
{
    for (;;)
    {
        if (read_line(fd, buffer, capacity) < 0)
        {
            return -1;
        }
        if (strncmp(buffer, "EVENT|", 6) == 0)
        {
            display_server_event(buffer);
            continue;
        }
        return 0;
    }
}

static void format_timestamp_local(const char *raw, char *output, size_t capacity)
{
    char *end = NULL;
    long long parsed;
    time_t value;
    struct tm tm_value;

    if (raw == NULL || *raw == '\0')
    {
        snprintf(output, capacity, "Not scheduled");
        return;
    }

    parsed = strtoll(raw, &end, 10);
    if (end == raw || *end != '\0' || parsed <= 0)
    {
        snprintf(output, capacity, "Not scheduled");
        return;
    }

    value = (time_t)parsed;
    if (localtime_r(&value, &tm_value) == NULL)
    {
        snprintf(output, capacity, "Unavailable");
        return;
    }

    (void)strftime(output, capacity, "%d-%m-%Y %I:%M:%S %p", &tm_value);
}

static int split_fields(const char *line, char fields[][MAX_LINE], int maximum)
{
    char copy[MAX_LINE];
    char *save = NULL;
    char *token;
    int count = 0;

    snprintf(copy, sizeof(copy), "%s", line);
    for (token = strtok_r(copy, "|", &save);
         token != NULL && count < maximum;
         token = strtok_r(NULL, "|", &save))
    {
        snprintf(fields[count], MAX_LINE, "%s", token);
        ++count;
    }
    return count;
}

static void print_protocol_line(const char *line)
{
    char fields[16][MAX_LINE] = {{0}};
    char start_text[64];
    char end_text[64];
    int count;

    if (line == NULL)
    {
        return;
    }

    count = split_fields(line, fields, 16);

    if (count == 9 && strcmp(fields[0], "ITEM") == 0)
    {
        format_timestamp_local(fields[7], start_text, sizeof(start_text));
        format_timestamp_local(fields[8], end_text, sizeof(end_text));
        printf("%-6s %-22.22s %-16.16s Rs.%-10s Rs.%-10s %-13s %-24.24s %-24.24s\n",
               fields[1], fields[2], fields[3], fields[4], fields[5], fields[6],
               start_text, end_text);
        return;
    }

    if (count >= 14 && strcmp(fields[0], "DETAIL") == 0)
    {
        format_timestamp_local(fields[10], start_text, sizeof(start_text));
        format_timestamp_local(fields[11], end_text, sizeof(end_text));
        puts("\n+--------------------------+------------------------------------------------+");
        puts("| ITEM PROPERTY            | VALUE                                          |");
        puts("+--------------------------+------------------------------------------------+");
        printf("| %-24s | %-46.46s |\n", "Item ID", fields[1]);
        printf("| %-24s | %-46.46s |\n", "Item name", fields[2]);
        printf("| %-24s | %-46.46s |\n", "Category", fields[3]);
        printf("| %-24s | %-46.46s |\n", "Description", fields[4]);
        printf("| %-24s | Rs.%-43.43s |\n", "Starting price", fields[5]);
        printf("| %-24s | Rs.%-43.43s |\n", "Minimum increment", fields[6]);
        printf("| %-24s | Rs.%-43.43s |\n", "Highest bid", fields[7]);
        printf("| %-24s | %-46.46s |\n", "Highest bidder ID", fields[8]);
        printf("| %-24s | %-46.46s |\n", "Total bids", fields[9]);
        printf("| %-24s | %-46.46s |\n", "Start time (local)", start_text);
        printf("| %-24s | %-46.46s |\n", "End time (local)", end_text);
        printf("| %-24s | %-46.46s |\n", "Auction status", fields[12]);
        puts("+--------------------------+------------------------------------------------+");
        return;
    }

    if (count == 9 && strcmp(fields[0], "SUMMARY") == 0)
    {
        puts("\n+--------------------------+--------------------------------+");
        puts("| SALES REPORT             | VALUE                          |");
        puts("+--------------------------+--------------------------------+");
        printf("| %-24s | %-30.30s |\n", "Period start", fields[1]);
        printf("| %-24s | %-30.30s |\n", "Period end", fields[2]);
        printf("| %-24s | %-30.30s |\n", "Completed auctions", fields[3]);
        printf("| %-24s | %-30.30s |\n", "Sold auctions", fields[4]);
        printf("| %-24s | %-30.30s |\n", "Unsold auctions", fields[5]);
        printf("| %-24s | Rs.%-27.27s |\n", "Total sales", fields[6]);
        printf("| %-24s | Rs.%-27.27s |\n", "Highest sale", fields[7]);
        printf("| %-24s | Rs.%-27.27s |\n", "Average winning bid", fields[8]);
        puts("+--------------------------+--------------------------------+");
        return;
    }

    if (count == 9 && strcmp(fields[0], "REPORT_ITEM") == 0)
    {
        char completed[64];
        format_timestamp_local(fields[8], completed, sizeof(completed));
        printf("| %-6s | %-20.20s | %-8.8s | Rs.%-10.10s | %-8s | %-20.20s |\n",
               fields[1], fields[2], fields[3], fields[4], fields[5], fields[6]);
        puts("+--------+----------------------+----------+---------------+----------+----------------------+");
        printf("Bid count: %s | Completed (local): %s\n", fields[7], completed);
        return;
    }

    if (count >= 10 && strcmp(fields[0], "RESULT") == 0)
    {
        char completed[64];
        format_timestamp_local(fields[9], completed, sizeof(completed));
        printf("| %-6s | %-20.20s | %-8.8s | Rs.%-10.10s | %-8s | %-20.20s |\n",
               fields[1], fields[2], fields[3], fields[4], fields[5], fields[6]);
        puts("+--------+----------------------+----------+---------------+----------+----------------------+");
        printf("Winner email: %s | Phone: %s | Completed (local): %s\n",
               fields[7], fields[8], completed);
        return;
    }


    if (count == 5 && strcmp(fields[0], "BID_HISTORY") == 0)
    {
        char placed[64];
        format_timestamp_local(fields[4], placed, sizeof(placed));
        printf("%-8s | %-10s | Rs.%-12s | %s\n",
               fields[1], fields[2], fields[3], placed);
        return;
    }

    if (count == 5 && strcmp(fields[0], "MY_BID") == 0)
    {
        char placed[64];
        format_timestamp_local(fields[4], placed, sizeof(placed));
        printf("%-8s | %-22.22s | Rs.%-12s | %s\n",
               fields[1], fields[2], fields[3], placed);
        return;
    }

    if (count == 4 && strcmp(fields[0], "MY_WIN") == 0)
    {
        printf("%-8s | %-24.24s | Rs.%-12s\n",
               fields[1], fields[2], fields[3]);
        return;
    }

    if (count >= 2 && strcmp(fields[0], "MONITOR") == 0)
    {
        puts("\n+--------------------------+----------+");
        puts("| SERVER / AUCTION METRIC  | COUNT    |");
        puts("+--------------------------+----------+");
        for (int i = 1; i + 1 < count; i += 2)
        {
            printf("| %-24.24s | %-8.8s |\n", fields[i], fields[i + 1]);
        }
        puts("+--------------------------+----------+");
        return;
    }

    if (count >= 7 && strcmp(fields[0], "ACTIVE") == 0)
    {
        printf("| Item %-5s | %-20.20s | %-12s | Highest: Rs.%-12s | Bids: %-4s |\n",
               fields[1], fields[2], fields[3], fields[5], fields[6]);
        return;
    }

    if (count >= 3 && strcmp(fields[0], "REMAINING") == 0)
    {
        long long remaining = strtoll(fields[2], NULL, 10);
        printf("  Item %s remaining: %02lld:%02lld:%02lld\n",
               fields[1], remaining / 3600, (remaining / 60) % 60, remaining % 60);
        return;
    }

    puts(line);
}

void print_response_stream(int fd, const char *first)
{
    char b[MAX_LINE];
    int stream = 0;
    if (!first || !*first)
    {
        return;
    }
    if (!strncmp(first, "ITEM|", 5))
    {
        puts("\n+------+------------------------+------------------+-------------+-------------+-------------+--------------------------+--------------------------+");
        puts("| ID   | ITEM                   | CATEGORY         | START PRICE | HIGH BID    | STATUS      | START (LOCAL)            | END (LOCAL)              |");
        puts("+------+------------------------+------------------+-------------+-------------+-------------+--------------------------+--------------------------+");
    }
    else if (!strncmp(first, "RESULT|", 7))
    {
        puts("\n+--------+----------------------+----------+---------------+----------+----------------------+");
        puts("| ITEM   | NAME                 | STATUS   | FINAL BID     | WINNER ID| WINNER USERNAME      |");
        puts("+--------+----------------------+----------+---------------+----------+----------------------+");
    }
    else if (!strncmp(first, "REPORT_ITEM|", 12))
    {
        puts("\n+--------+----------------------+----------+---------------+----------+----------------------+");
        puts("| ITEM   | NAME                 | STATUS   | FINAL BID     | WINNER ID| WINNER               |");
        puts("+--------+----------------------+----------+---------------+----------+----------------------+");
    }
    else if (!strncmp(first, "BID_HISTORY|", 12))
    {
        puts("\nITEM ID  | BIDDER ID  | AMOUNT         | PLACED (LOCAL)");
        puts("---------------------------------------------------------------");
    }
    else if (!strncmp(first, "MY_BID|", 7))
    {
        puts("\nITEM ID  | ITEM NAME              | AMOUNT         | PLACED (LOCAL)");
        puts("---------------------------------------------------------------------");
    }
    else if (!strncmp(first, "MY_WIN|", 7))
    {
        puts("\nITEM ID  | ITEM NAME                | WINNING AMOUNT");
        puts("--------------------------------------------------------");
    }
    print_protocol_line(first);
    if (!strncmp(first, "END|", 4))
    {
        return;
    }
    if (!strncmp(first, "ITEM|", 5) || !strncmp(first, "BID_HISTORY|", 12) ||
        !strncmp(first, "MY_BID|", 7) || !strncmp(first, "MY_WIN|", 7) ||
        !strncmp(first, "SUMMARY|", 8) || !strncmp(first, "MONITOR|", 8) ||
        !strncmp(first, "ACTIVE|", 7) || !strncmp(first, "REMAINING|", 10) ||
        !strncmp(first, "RESULT|", 7) || !strncmp(first, "REPORT_ITEM|", 12))
    {
        stream = 1;
    }
    if (!stream)
    {
        return;
    }
    while (read_line(fd, b, sizeof(b)) == 0)
    {
        if (!strncmp(b, "EVENT|", 6))
        {
            display_server_event(b);
            continue;
        }
        if (!strncmp(b, "END|", 4))
        {
            puts(b);
            break;
        }
        print_protocol_line(b);
    }
}

int wait_for_input_or_event(int fd, const char *prompt, char *buffer, size_t capacity)
{
    struct pollfd fds[2];
    if (!buffer || capacity < 2U)
    {
        return -1;
    }
    printf("%s", prompt);
    fflush(stdout);
    fds[0].fd = STDIN_FILENO;
    fds[0].events = POLLIN;
    fds[0].revents = 0;
    fds[1].fd = fd;
    fds[1].events = POLLIN;
    fds[1].revents = 0;
    for (;;)
    {
        int ready = poll(fds, 2, -1);
        if (ready < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            return -1;
        }
        if (fds[1].revents & (POLLERR | POLLHUP | POLLNVAL))
        {
            return -1;
        }
        if (fds[1].revents & POLLIN)
        {
            char event_line[MAX_LINE];
            if (read_line(fd, event_line, sizeof(event_line)) < 0)
            {
                return -1;
            }
            display_server_event(event_line);
            printf("%s", prompt);
            fflush(stdout);
        }
        if (fds[0].revents & (POLLERR | POLLHUP | POLLNVAL))
        {
            return -1;
        }
        if (fds[0].revents & POLLIN)
        {
            if (!fgets(buffer, (int)capacity, stdin))
            {
                return -1;
            }
            buffer[strcspn(buffer, "\r\n")] = '\0';
            return 0;
        }
    }
}

void input_line(const char *p, char *b, size_t cap)
{
    size_t length;
    int ch;

    if (b == NULL || cap < 2U)
    {
        return;
    }
    printf("%s", p);
    fflush(stdout);
    if (!fgets(b, (int)cap, stdin))
    {
        b[0] = '\0';
        return;
    }

    length = strcspn(b, "\r\n");
    if (b[length] == '\0' && !feof(stdin))
    {
        /* A full buffer without a line ending means the input was truncated. */
        while ((ch = getchar()) != '\n' && ch != EOF)
        {
            /* Drain the rest of the rejected line to keep the next prompt clean. */
        }
        b[0] = '\0';
        puts("ERROR: Input is too long. Please try again.");
        return;
    }
    b[length] = '\0';
}

void input_secret(const char *prompt, char *buffer, size_t capacity)
{
    struct termios old_state;
    struct termios new_state;
    int changed = 0;
    printf("%s", prompt);
    fflush(stdout);
    if (isatty(STDIN_FILENO) && tcgetattr(STDIN_FILENO, &old_state) == 0)
    {
        new_state = old_state;
        new_state.c_lflag &= (tcflag_t)~ECHO;
        if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &new_state) == 0)
        {
            changed = 1;
        }
    }
    if (!fgets(buffer, (int)capacity, stdin))
    {
        buffer[0] = '\0';
    }
    buffer[strcspn(buffer, "\r\n")] = '\0';
    if (changed)
    {
        (void)tcsetattr(STDIN_FILENO, TCSAFLUSH, &old_state);
        putchar('\n');
    }
}
