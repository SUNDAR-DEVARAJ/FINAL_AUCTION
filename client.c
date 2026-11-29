/*
 * File: client.c
 * Purpose: Interactive bidder console with registration, profile management,
 *          auction browsing, live countdowns and TCP-pushed auction events.
 */
#include "net_client.h"
#include "common.h"
#include <inttypes.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define ANSI_RESET "\033[0m"
#define ANSI_CYAN  "\033[1;36m"
#define ANSI_GREEN "\033[1;32m"
#define ANSI_RED   "\033[1;31m"
#define ANSI_YELLOW "\033[1;33m"

static void clear_screen(void)
{
    if (isatty(STDOUT_FILENO))
    {
        printf("\033[2J\033[H");
    }
}

static void banner(const char *title)
{
    printf(ANSI_CYAN "\n+==============================================================+\n");
    printf("| %-60.60s |\n", title);
    printf("+==============================================================+\n" ANSI_RESET);
}

static int receive_response(int fd, char *response, size_t capacity)
{
    for (;;)
    {
        if (read_line(fd, response, capacity) < 0)
        {
            return -1;
        }
        if (strncmp(response, "EVENT|", 6) == 0)
        {
            display_server_event(response);
            continue;
        }
        return 0;
    }
}

static int ask(int fd, const char *command)
{
    char response[MAX_LINE];
    if (send_command(fd, command) < 0 || receive_response(fd, response, sizeof(response)) < 0)
    {
        printf(ANSI_RED "Server connection lost.\n" ANSI_RESET);
        return -1;
    }
    print_response_stream(fd, response);
    return 0;
}

static int valid_item_id(const char *text)
{
    char *end = NULL;
    long value = strtol(text, &end, 10);
    return end != text && *end == '\0' && value > 0 && value <= 2147483647L;
}

static void show_welcome(void)
{
    clear_screen();
    banner("E-AUCTION | BIDDER PORTAL");
    printf("  1. Create bidder account\n");
    printf("  2. Login to existing account\n");
    printf("  0. Exit\n\n");
}

static int registration(int fd)
{
    char username[64];
    char password[128];
    char confirm[128];
    char email[128];
    char phone[32];
    char command[MAX_LINE];
    char response[MAX_LINE];

    banner("NEW BIDDER REGISTRATION");
    input_line("Username: ", username, sizeof(username));
    input_secret("Password: ", password, sizeof(password));
    input_secret("Confirm password: ", confirm, sizeof(confirm));
    if (strcmp(password, confirm) != 0)
    {
        printf(ANSI_RED "Passwords do not match. Account was not created.\n" ANSI_RESET);
        return 0;
    }
    input_line("Email address: ", email, sizeof(email));
    input_line("10-digit phone: ", phone, sizeof(phone));
    if (strchr(username, '|') || strchr(password, '|') || strchr(email, '|') ||
        strchr(phone, '|'))
    {
        puts("The | character is not allowed in registration fields.");
        return 0;
    }
    snprintf(command, sizeof(command), "REGISTER|%s|%s|%s|%s",
             username, password, email, phone);
    memset(password, 0, sizeof(password));
    memset(confirm, 0, sizeof(confirm));
    if (send_command(fd, command) < 0 || receive_response(fd, response, sizeof(response)) < 0)
    {
        return -1;
    }
    if (strncmp(response, "OK|REGISTERED|", 14) == 0)
    {
        printf(ANSI_GREEN "\nRegistration successful. Please log in to continue.\n" ANSI_RESET);
    }
    else
    {
        printf(ANSI_RED "%s\n" ANSI_RESET, response);
    }
    return 0;
}

static int login(int fd)
{
    char username[64];
    char password[128];
    char command[MAX_LINE];
    char response[MAX_LINE];

    banner("BIDDER LOGIN");
    input_line("Username: ", username, sizeof(username));
    input_secret("Password: ", password, sizeof(password));
    if (strchr(username, '|') || strchr(password, '|'))
    {
        puts("Invalid input.");
        return 0;
    }
    snprintf(command, sizeof(command), "LOGIN|BIDDER|%s|%s", username, password);
    memset(password, 0, sizeof(password));
    if (send_command(fd, command) < 0 || receive_response(fd, response, sizeof(response)) < 0)
    {
        return -1;
    }
    if (strncmp(response, "OK|BIDDER|", 10) == 0)
    {
        printf(ANSI_GREEN "Login successful. Welcome, %s.\n" ANSI_RESET, username);
        return 1;
    }
    printf(ANSI_RED "%s\n" ANSI_RESET, response);
    return 0;
}

static int change_password(int fd)
{
    char current[128];
    char next[128];
    char confirm[128];
    char command[MAX_LINE];
    banner("CHANGE PASSWORD");
    input_secret("Current password: ", current, sizeof(current));
    input_secret("New password: ", next, sizeof(next));
    input_secret("Confirm new password: ", confirm, sizeof(confirm));
    if (strcmp(next, confirm) != 0)
    {
        puts(ANSI_RED "New passwords do not match." ANSI_RESET);
        return 0;
    }
    if (strchr(current, '|') || strchr(next, '|'))
    {
        puts("Invalid password characters.");
        return 0;
    }
    snprintf(command, sizeof(command), "CHANGE_PASSWORD|%s|%s", current, next);
    memset(current, 0, sizeof(current));
    memset(next, 0, sizeof(next));
    memset(confirm, 0, sizeof(confirm));
    return ask(fd, command);
}

static int parse_detail_deadlines(int fd, const char *id, int64_t *start, int64_t *end,
                                  int64_t *grace_end, char *status, size_t status_cap)
{
    char command[64];
    char response[MAX_LINE];
    char copy[MAX_LINE];
    char *fields[16] = {0};
    char *save = NULL;
    char *token;
    int count = 0;
    snprintf(command, sizeof(command), "DETAIL|%s", id);
    if (send_command(fd, command) < 0 || receive_response(fd, response, sizeof(response)) < 0)
    {
        return -1;
    }
    if (strncmp(response, "DETAIL|", 7) != 0)
    {
        puts(response);
        return 0;
    }
    snprintf(copy, sizeof(copy), "%s", response);
    for (token = strtok_r(copy, "|", &save); token && count < 16;
         token = strtok_r(NULL, "|", &save))
    {
        fields[count++] = token;
    }
    if (count < 14)
    {
        puts("Server returned incomplete item details.");
        return 0;
    }
    *start = strtoll(fields[10], NULL, 10);
    *end = strtoll(fields[11], NULL, 10);
    snprintf(status, status_cap, "%s", fields[12]);
    *grace_end = strtoll(fields[13], NULL, 10);
    return 1;
}

static void format_local_time(int64_t stamp, char *buffer, size_t capacity)
{
    time_t value = (time_t)stamp;
    struct tm tm_value;
    if (stamp <= 0 || !localtime_r(&value, &tm_value))
    {
        snprintf(buffer, capacity, "Not scheduled");
        return;
    }
    (void)strftime(buffer, capacity, "%d-%m-%Y %I:%M:%S %p", &tm_value);
}

static int live_auction_view(int fd, const char *id)
{
    int64_t start = 0;
    int64_t end = 0;
    int64_t grace_end = 0;
    int64_t deadline = 0;
    char status[32] = "UNKNOWN";
    char command[64];
    char response[MAX_LINE];
    struct pollfd fds[2];
    int rc;

    rc = parse_detail_deadlines(fd, id, &start, &end, &grace_end, status, sizeof(status));
    if (rc <= 0)
    {
        return rc;
    }
    if (strcmp(status, "LIVE") != 0 && strcmp(status, "GRACE_PERIOD") != 0 &&
        strcmp(status, "SCHEDULED") != 0)
    {
        printf("Auction is %s. Bidding is not available.\n", status);
        return 0;
    }
    snprintf(command, sizeof(command), "WATCH|%s", id);
    if (send_command(fd, command) < 0 || read_line(fd, response, sizeof(response)) < 0)
    {
        return -1;
    }
    puts(response);
    if (read_line(fd, response, sizeof(response)) < 0)
    {
        return -1;
    }
    display_server_event(response);
    if (strncmp(response, "EVENT|AUCTION_STATE|", 20) == 0)
    {
        char copy[MAX_LINE];
        char *fields[12] = {0};
        char *save = NULL;
        char *token;
        int count = 0;
        snprintf(copy, sizeof(copy), "%s", response);
        for (token = strtok_r(copy, "|", &save); token && count < 12;
             token = strtok_r(NULL, "|", &save))
        {
            fields[count++] = token;
        }
        if (count >= 9)
        {
            snprintf(status, sizeof(status), "%s", fields[4]);
            deadline = strtoll(fields[8], NULL, 10);
        }
    }
    if (strcmp(status, "SCHEDULED") == 0)
    {
        deadline = start;
    }
    else if (strcmp(status, "GRACE_PERIOD") == 0 && grace_end > 0)
    {
        deadline = grace_end;
    }
    else if (deadline <= 0)
    {
        deadline = end;
    }

    banner("LIVE AUCTION | REAL-TIME VIEW");
    printf("Item ID: %s\n", id);
    printf("Start:   ");
    {
        char text[64];
        format_local_time(start, text, sizeof(text));
        puts(text);
        printf("End:     ");
        format_local_time(end, text, sizeof(text));
        puts(text);
    }
    puts("\nLIVE ROOM CONTROLS");
    puts("  B + Enter : Place a bid while staying in the live room");
    puts("  Q + Enter : Leave the live room");
    puts("All accepted bids and outbid alerts are streamed to every connected watcher.\n");
    fds[0].fd = STDIN_FILENO;
    fds[0].events = POLLIN;
    fds[1].fd = fd;
    fds[1].events = POLLIN;
    for (;;)
    {
        int64_t remaining = deadline > (int64_t)time(NULL) ? deadline - (int64_t)time(NULL) : 0;
        printf("\rSTATUS: %-13s | TIME REMAINING: %02" PRId64 ":%02" PRId64 ":%02" PRId64 "   ",
               status, remaining / 3600, (remaining / 60) % 60, remaining % 60);
        fflush(stdout);
        rc = poll(fds, 2, 1000);
        if (rc < 0)
        {
            continue;
        }
        if (fds[1].revents & (POLLERR | POLLHUP | POLLNVAL))
        {
            puts("\nServer connection closed.");
            return -1;
        }
        if (fds[1].revents & POLLIN)
        {
            if (read_line(fd, response, sizeof(response)) < 0)
            {
                return -1;
            }
            if (strncmp(response, "EVENT|", 6) == 0)
            {
                display_server_event(response);
                if (strstr(response, "AUCTION_STATUS") != NULL)
                {
                    char copy[MAX_LINE];
                    char *fields[12] = {0};
                    char *save = NULL;
                    char *token;
                    int count = 0;
                    snprintf(copy, sizeof(copy), "%s", response);
                    for (token = strtok_r(copy, "|", &save); token && count < 12;
                         token = strtok_r(NULL, "|", &save))
                    {
                        fields[count++] = token;
                    }
                    if (count >= 9)
                    {
                        snprintf(status, sizeof(status), "%s", fields[4]);
                        deadline = strtoll(fields[8], NULL, 10);
                    }
                }
            }
        }
        if (fds[0].revents & POLLIN)
        {
            char key[32];

            if (!fgets(key, sizeof(key), stdin))
            {
                break;
            }

            if (key[0] == 'q' || key[0] == 'Q')
            {
                break;
            }

            if (key[0] == 'b' || key[0] == 'B')
            {
                char amount[64];
                char bid_command[128];

                if (strcmp(status, "LIVE") != 0 &&
                    strcmp(status, "GRACE_PERIOD") != 0)
                {
                    puts("\nBidding is not open yet. Wait for the auction to start.");
                }
                else
                {
                    input_line("Enter bid amount (whole rupees): ",
                               amount,
                               sizeof(amount));
                    snprintf(bid_command,
                             sizeof(bid_command),
                             "BID|%s|%s",
                             id,
                             amount);
                    if (ask(fd, bid_command) < 0)
                    {
                        return -1;
                    }
                    puts("\nYou remain in the live auction room.");
                }
            }
        }
        if (strcmp(status, "SOLD") == 0 || strcmp(status, "UNSOLD") == 0 ||
            strcmp(status, "CANCELLED") == 0)
        {
            printf("\nAuction finished with status %s.\n", status);
            break;
        }
    }
    snprintf(command, sizeof(command), "UNWATCH|%s", id);
    if (send_command(fd, command) == 0 && read_line(fd, response, sizeof(response)) == 0)
    {
        puts(response);
    }
    return 0;
}

int main(int argc, char **argv)
{
    int fd = connect_to_server(argc, argv);
    int logged = 0;
    char choice[64];
    char command[MAX_LINE];
    if (fd < 0)
    {
        fprintf(stderr, "Cannot connect. Usage: %s [server-ip]\n", argv[0]);
        return EXIT_FAILURE;
    }
    while (!logged)
    {
        show_welcome();
        input_line("Select an option: ", choice, sizeof(choice));
        if (strcmp(choice, "1") == 0)
        {
            if (registration(fd) < 0) break;
            puts("\nReturn to the welcome screen and choose Login when ready.");
            (void)getchar();
        }
        else if (strcmp(choice, "2") == 0)
        {
            int result = login(fd);
            if (result < 0) break;
            logged = result;
        }
        else if (strcmp(choice, "0") == 0)
        {
            close(fd);
            return EXIT_SUCCESS;
        }
        else
        {
            puts("Invalid choice.");
            (void)getchar();
        }
    }

    while (logged)
    {
        clear_screen();
        banner("E-AUCTION | BIDDER DASHBOARD");
        puts("  1. Browse auction items");
        puts("  2. View item details");
        puts("  3. Join live bidding room (place bids + live stream)");
        puts("  4. Watch live auction (countdown + live events)");
        puts("  5. View bid history");
        puts("  6. My bidding history");
        puts("  7. My wins");
        puts("  8. Search items by keyword");
        puts("  9. Profile / Change password");
        puts(" 10. Watch auction notifications");
        puts(" 11. Stop watching an auction");
        puts("  0. Logout\n");
        input_line("Select an option: ", choice, sizeof(choice));
        command[0] = '\0';
        if (strcmp(choice, "1") == 0)
        {
            strcpy(command, "LIST");
        }
        else if (strcmp(choice, "8") == 0)
        {
            char keyword[64];
            input_line("Search keyword: ", keyword, sizeof(keyword));
            snprintf(command, sizeof(command), "LIST|ALL|%s", keyword);
        }
        else if (strcmp(choice, "9") == 0)
        {
            char profile_response[MAX_LINE];
            if (send_command(fd, "PROFILE") < 0 ||
                receive_response(fd, profile_response, sizeof(profile_response)) < 0)
                break;
            banner("MY BIDDER PROFILE");
            if (strncmp(profile_response, "PROFILE|", 8) == 0)
            {
                char copy[MAX_LINE];
                char *fields[8] = {0};
                char *save = NULL;
                char *token;
                int field_count = 0;
                snprintf(copy, sizeof(copy), "%s", profile_response);
                for (token = strtok_r(copy, "|", &save); token && field_count < 8;
                     token = strtok_r(NULL, "|", &save))
                    fields[field_count++] = token;
                if (field_count == 5)
                {
                    printf("Bidder ID : %s\nUsername  : %s\nEmail     : %s\nPhone     : %s\n",
                           fields[1], fields[2], fields[3], fields[4]);
                }
            }
            else
            {
                puts(profile_response);
            }
            puts("\n1. Change password\n0. Back");
            input_line("Choice: ", choice, sizeof(choice));
            if (strcmp(choice, "1") == 0 && change_password(fd) < 0) break;
            continue;
        }
        else if (strcmp(choice, "0") == 0)
        {
            (void)ask(fd, "LOGOUT");
            logged = 0;
            continue;
        }
        else if (strcmp(choice, "2") == 0 || strcmp(choice, "3") == 0 ||
                 strcmp(choice, "4") == 0 || strcmp(choice, "5") == 0 ||
                 strcmp(choice, "10") == 0 || strcmp(choice, "11") == 0)
        {
            char id[32];
            input_line("Item ID: ", id, sizeof(id));
            if (!valid_item_id(id))
            {
                puts("Invalid item ID.");
                (void)getchar();
                continue;
            }
            if (strcmp(choice, "2") == 0)
                snprintf(command, sizeof(command), "DETAIL|%s", id);
            else if (strcmp(choice, "5") == 0)
                snprintf(command, sizeof(command), "HISTORY|%s", id);
            else if (strcmp(choice, "10") == 0)
                snprintf(command, sizeof(command), "WATCH|%s", id);
            else if (strcmp(choice, "11") == 0)
                snprintf(command, sizeof(command), "UNWATCH|%s", id);
            else if (strcmp(choice, "3") == 0 || strcmp(choice, "4") == 0)
            {
                if (live_auction_view(fd, id) < 0) break;
                puts("\nPress Enter to return to the dashboard.");
                (void)getchar();
                continue;
            }
            else
            {
                snprintf(command, sizeof(command), "HISTORY|%s", id);
            }
        }
        else if (strcmp(choice, "6") == 0)
            strcpy(command, "MYBIDS");
        else if (strcmp(choice, "7") == 0)
            strcpy(command, "MYWINS");
        else
        {
            puts("Invalid menu choice.");
            (void)getchar();
            continue;
        }
        if (strcmp(choice, "10") == 0)
        {
            char event_line[MAX_LINE];
            char watch_response[MAX_LINE];
            if (send_command(fd, command) < 0 ||
                read_line(fd, watch_response, sizeof(watch_response)) < 0)
                break;
            puts(watch_response);
            if (read_line(fd, event_line, sizeof(event_line)) < 0)
                break;
            display_server_event(event_line);
        }
        else if (ask(fd, command) < 0)
        {
            break;
        }
        puts("\nPress Enter to continue.");
        (void)getchar();
    }
    close(fd);
    return EXIT_SUCCESS;
}
