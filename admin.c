/*
 * File: admin.c
 * Purpose: Admin console application. Connects to the auction server as a TCP client.
 */

#include "net_client.h"
#include "common.h"
#include <stdio.h>
#include <ctype.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <stdint.h>
#include <inttypes.h>
#include <errno.h>
#include <limits.h>
#include <poll.h>

static int ask(int fd, const char *cmd)
{
    char r[MAX_LINE];
    if (send_command(fd, cmd) < 0 || read_response_line(fd, r, sizeof(r)) < 0)
    {
        puts("Server connection lost.");
        return -1;
    }
    print_response_stream(fd, r);
    return 0;
}


/* Strictly parse YYYY-MM-DD and HH:MM AM/PM as local time. */
static int parse_local_datetime(const char *date_text,
                                const char *time_text,
                                int64_t *timestamp)
{
    int year, month, day, hour, minute;
    char ampm[3];
    struct tm value;
    struct tm check;
    time_t converted;

    if (date_text == NULL || time_text == NULL || timestamp == NULL ||
        strlen(date_text) != 10 ||
        date_text[4] != '-' || date_text[7] != '-' ||
        time_text[2] != ':' || time_text[5] != ' ' || strlen(time_text) != 8)
        return 0;

    for (size_t i = 0; i < 10; ++i)
        if (i != 4 && i != 7 && (date_text[i] < '0' || date_text[i] > '9'))
            return 0;
    if (time_text[0] < '0' || time_text[0] > '9' ||
        time_text[1] < '0' || time_text[1] > '9' ||
        time_text[3] < '0' || time_text[3] > '9' ||
        time_text[4] < '0' || time_text[4] > '9' ||
        (toupper((unsigned char)time_text[6]) != 'A' &&
         toupper((unsigned char)time_text[6]) != 'P') ||
        toupper((unsigned char)time_text[7]) != 'M')
        return 0;

    if (sscanf(date_text, "%4d-%2d-%2d", &year, &month, &day) != 3 ||
        sscanf(time_text, "%2d:%2d %2c", &hour, &minute, ampm) != 3)
        return 0;

    if (year < 1970 || month < 1 || month > 12 || day < 1 || day > 31 ||
        hour < 1 || hour > 12 || minute < 0 || minute > 59)
        return 0;
    if (hour == 12) hour = 0;
    if (toupper((unsigned char)time_text[6]) == 'P') hour += 12;

    memset(&value, 0, sizeof(value));
    value.tm_year = year - 1900;
    value.tm_mon = month - 1;
    value.tm_mday = day;
    value.tm_hour = hour;
    value.tm_min = minute;
    value.tm_isdst = -1;
    converted = mktime(&value);
    if (converted == (time_t)-1 || localtime_r(&converted, &check) == NULL ||
        check.tm_year != year - 1900 || check.tm_mon != month - 1 ||
        check.tm_mday != day || check.tm_hour != hour || check.tm_min != minute)
        return 0;

    *timestamp = (int64_t)converted;
    return 1;
}

static int validate_schedule_values(int64_t start_timestamp,
                                    int64_t end_timestamp,
                                    int grace_minutes,
                                    int64_t now,
                                    const char **error_message)
{
    if (start_timestamp <= now)
        *error_message = "Start date/time is in the past. Enter a future date and time.";
    else if (end_timestamp <= start_timestamp)
        *error_message = "End date/time must be later than the start date/time.";
    else if (end_timestamp - start_timestamp > 86400)
        *error_message = "Auction duration cannot exceed 24 hours.";
    else if (grace_minutes < 1 || grace_minutes > 60)
        *error_message = "Grace period must be a whole number from 1 to 60 minutes.";
    else
        return 1;
    return 0;
}

static int collect_schedule_details(const char *item_id, char *command,
                                    size_t command_capacity)
{
    char start_date[32], start_time[32], end_date[32], end_time[32];
    char grace_text[32];
    int64_t start_timestamp, end_timestamp, duration;
    int grace_seconds;
    const char *error_message = NULL;

    for (;;)
    {
        input_line("Start date (YYYY-MM-DD): ", start_date, sizeof(start_date));
        if (start_date[0] == '\0') { puts("Input cannot be empty."); continue; }
        input_line("Start time (HH:MM AM/PM, e.g. 11:34 AM): ", start_time, sizeof(start_time));
        if (!parse_local_datetime(start_date, start_time, &start_timestamp))
        {
            puts("Invalid start date/time. Use a real date (YYYY-MM-DD) and time exactly as HH:MM AM/PM, e.g. 11:34 AM. Please try again.");
            continue;
        }
        if (start_timestamp <= (int64_t)time(NULL))
        {
            puts("ERROR: Start date/time is in the past. Choose today at a future time or a future date.");
            continue;
        }
        break;
    }

    for (;;)
    {
        input_line("End date (YYYY-MM-DD): ", end_date, sizeof(end_date));
        input_line("End time (HH:MM AM/PM, e.g. 12:34 PM): ", end_time, sizeof(end_time));
        if (!parse_local_datetime(end_date, end_time, &end_timestamp))
        {
            puts("Invalid end date/time. Use a real date (YYYY-MM-DD) and time exactly as HH:MM AM/PM, e.g. 11:34 AM. Please try again.");
            continue;
        }
        if (end_timestamp <= start_timestamp)
        {
            puts("ERROR: End date/time must be later than the start date/time. Please enter it again.");
            continue;
        }
        if (end_timestamp - start_timestamp > 86400)
        {
            puts("ERROR: Auction duration cannot exceed 24 hours. Please enter an earlier end time.");
            continue;
        }
        break;
    }

    for (;;)
    {
        char *end_pointer = NULL;
        long parsed_grace;
        input_line("Grace period in minutes (1-60): ", grace_text, sizeof(grace_text));
        errno = 0;
        parsed_grace = strtol(grace_text, &end_pointer, 10);
        if (errno == 0 && end_pointer != grace_text && *end_pointer == '\0' &&
            parsed_grace >= 1 && parsed_grace <= 60)
        {
            grace_seconds = (int)(parsed_grace * 60);
            break;
        }
        puts("ERROR: Grace period must be a whole number from 1 to 60. Try again.");
    }

    duration = end_timestamp - start_timestamp;
    if (!validate_schedule_values(start_timestamp, end_timestamp,
                                  grace_seconds / 60, (int64_t)time(NULL),
                                  &error_message))
    {
        printf("ERROR: %s\n", error_message);
        return 0;
    }

    if (snprintf(command, command_capacity,
                 "SCHEDULE|%s|%" PRId64 "|%" PRId64 "|%d",
                 item_id, start_timestamp, duration, grace_seconds) >= (int)command_capacity)
    {
        puts("Schedule command is too long.");
        return 0;
    }

    {
        struct tm start_local, end_local;
        time_t start_value = (time_t)start_timestamp;
        time_t end_value = (time_t)end_timestamp;
        char start_display[64], end_display[64];
        if (localtime_r(&start_value, &start_local) == NULL ||
            localtime_r(&end_value, &end_local) == NULL)
        {
            puts("Unable to display the selected schedule time.");
            return 0;
        }
        (void)strftime(start_display, sizeof(start_display), "%Y-%m-%d %I:%M %p", &start_local);
        (void)strftime(end_display, sizeof(end_display), "%Y-%m-%d %I:%M %p", &end_local);
        printf("\nSchedule details accepted.\nStart: %s (local time)\nEnd:   %s (local time)\n",
               start_display, end_display);
        printf("Auction duration calculated automatically: %" PRId64 " seconds (%" PRId64 " minutes).\n",
               duration, duration / 60);
        {
            char confirmation[16];
            input_line("Confirm this schedule? (Y/N): ", confirmation, sizeof(confirmation));
            if (strcasecmp(confirmation, "Y") != 0 && strcasecmp(confirmation, "YES") != 0)
            {
                puts("Scheduling cancelled. No server changes were made.");
                return 0;
            }
        }
    }
    return 1;
}

#define ANSI_RESET "\033[0m"
#define ANSI_CYAN "\033[1;36m"
#define ANSI_GREEN "\033[1;32m"
#define ANSI_YELLOW "\033[1;33m"
#define ANSI_RED "\033[1;31m"

static void clear_console(void)
{
    if (isatty(STDOUT_FILENO))
    {
        printf("\033[2J\033[H");
    }
}

static void show_admin_dashboard(void)
{
    clear_console();
    printf(ANSI_CYAN);
    puts("+====================================================================+");
    puts("|                    E-AUCTION ADMIN CONTROL PANEL                   |");
    puts("+====================================================================+");
    printf(ANSI_RESET);
    puts("|  1. Inventory Management                                           |");
    puts("|  2. Auction Scheduling                                              |");
    puts("|  3. View Item Details                                               |");
    puts("|  4. Live Auction Monitoring                                         |");
    puts("|  5. Auction Results                                                 |");
    puts("|  6. Sales Reports                                                   |");
    puts("|  7. Admin Profile & Security                                        |");
    puts("|  0. Logout                                                          |");
    puts("+====================================================================+");
    printf(ANSI_GREEN "Server connection: ACTIVE\n" ANSI_RESET);
}

static int admin_profile_menu(int fd)
{
    char response[MAX_LINE];
    char choice[16];
    char current[128];
    char next[128];
    char confirm[128];
    char username[MAX_NAME];
    char command[MAX_LINE];

    if (send_command(fd, "ADMIN_PROFILE") < 0 ||
        read_response_line(fd, response, sizeof(response)) < 0)
    {
        return -1;
    }

    clear_console();
    printf(ANSI_CYAN "+==============================================================+\n");
    printf("|                 ADMIN PROFILE & SECURITY                     |\n");
    printf("+==============================================================+\n" ANSI_RESET);
    if (strncmp(response, "ADMIN_PROFILE|", 14) == 0)
    {
        printf("Administrator username : %s\n", response + 14);
    }
    else
    {
        puts(response);
        return 0;
    }

    puts("\n1. Change administrator username");
    puts("2. Change administrator password");
    puts("0. Back");
    input_line("Select an option: ", choice, sizeof(choice));

    if (strcmp(choice, "1") == 0)
    {
        input_secret("Current password: ", current, sizeof(current));
        input_line("New username: ", username, sizeof(username));
        if (strchr(current, '|') || strchr(username, '|'))
        {
            puts("Invalid characters.");
            return 0;
        }
        snprintf(command, sizeof(command), "ADMIN_CHANGE_USERNAME|%s|%s",
                 current, username);
        memset(current, 0, sizeof(current));
        return ask(fd, command);
    }

    if (strcmp(choice, "2") == 0)
    {
        input_secret("Current password: ", current, sizeof(current));
        input_secret("New password: ", next, sizeof(next));
        input_secret("Confirm new password: ", confirm, sizeof(confirm));
        if (strcmp(next, confirm) != 0)
        {
            puts(ANSI_RED "New passwords do not match." ANSI_RESET);
            memset(current, 0, sizeof(current));
            memset(next, 0, sizeof(next));
            memset(confirm, 0, sizeof(confirm));
            return 0;
        }
        if (strchr(current, '|') || strchr(next, '|'))
        {
            puts("Invalid password characters.");
            return 0;
        }
        snprintf(command, sizeof(command), "ADMIN_CHANGE_PASSWORD|%s|%s",
                 current, next);
        memset(current, 0, sizeof(current));
        memset(next, 0, sizeof(next));
        memset(confirm, 0, sizeof(confirm));
        return ask(fd, command);
    }

    return 0;
}

static int prompt_item_category(char *category, size_t capacity)
{
    static const char *const categories[] = {
        "Sports", "Clothing", "War Artifacts", "Electronics",
        "Collectibles", "Home & Living", "Books", "Other"
    };
    char choice[16];
    size_t i;

    for (;;)
    {
        puts("\nSelect a standard category:");
        for (i = 0; i < sizeof(categories) / sizeof(categories[0]); ++i)
        {
            printf("%zu. %s\n", i + 1U, categories[i]);
        }
        input_line("Category number: ", choice, sizeof(choice));
        if (choice[0] >= '1' && choice[0] <= '8' && choice[1] == '\0')
        {
            (void)snprintf(category, capacity, "%s", categories[(size_t)(choice[0] - '1')]);
            return 1;
        }
        puts("ERROR: Select a category number from 1 to 8.");
    }
}

static int prompt_item_name(char *name, size_t capacity)
{
    for (;;)
    {
        input_line("Item name (3-63 characters): ", name, capacity);
        if (valid_item_name(name))
        {
            return 1;
        }
        puts("ERROR: Item name must be 3-63 characters, contain at least one letter, and use only letters, digits, spaces, hyphens, apostrophes, parentheses, ampersands or periods.");
    }
}

static int prompt_item_description(char *description, size_t capacity)
{
    for (;;)
    {
        input_line("Description (20-255 characters): ", description, capacity);
        if (valid_item_description(description))
        {
            return 1;
        }
        puts("ERROR: Provide a meaningful product description containing at least 20 characters (maximum 255).");
    }
}

static int prompt_item_amount(const char *prompt, int64_t *amount)
{
    char value[64];
    for (;;)
    {
        input_line(prompt, value, sizeof(value));
        if (parse_positive_amount(value, amount))
        {
            return 1;
        }
        puts("ERROR: Enter a positive whole-rupee amount using digits only (no minus sign, decimal point or letters).");
    }
}

static int prompt_item_details(char *name, size_t name_capacity,
                               char *category, size_t category_capacity,
                               char *description, size_t description_capacity,
                               int64_t *price, int64_t *increment)
{
    for (;;)
    {
        if (!prompt_item_name(name, name_capacity) ||
            !prompt_item_category(category, category_capacity) ||
            !prompt_item_description(description, description_capacity) ||
            !prompt_item_amount("Starting price (whole rupees): ", price) ||
            !prompt_item_amount("Minimum increment (whole rupees): ", increment))
        {
            return 0;
        }
        if (*increment <= *price)
        {
            return 1;
        }
        puts("ERROR: Minimum increment cannot be greater than the starting price.");
        puts("Please enter the starting price and minimum increment again.");
    }
}

static int inventory_menu(int fd)
{
    char choice[16];
    char command[MAX_LINE];

    clear_console();
    printf(ANSI_CYAN "+==============================================================+\n");
    printf("|                    INVENTORY MANAGEMENT                      |\n");
    printf("+==============================================================+\n" ANSI_RESET);
    puts("1. Add new item");
    puts("2. View inventory");
    puts("3. Update item details");
    puts("4. Archive item");
    puts("0. Back");
    input_line("Select an option: ", choice, sizeof(choice));

    if (strcmp(choice, "1") == 0)
    {
        char name[MAX_NAME];
        char category[MAX_NAME];
        char description[MAX_DESC];
        int64_t price;
        int64_t increment;

        if (!prompt_item_details(name, sizeof(name), category, sizeof(category),
                                 description, sizeof(description), &price, &increment))
        {
            return 0;
        }
        if (snprintf(command, sizeof(command), "ADD|%s|%s|%s|%" PRId64 "|%" PRId64,
                     name, category, description, price, increment) >= (int)sizeof(command))
        {
            puts("ERROR: Item details exceed the supported command size.");
            return 0;
        }
        return ask(fd, command);
    }
    if (strcmp(choice, "2") == 0)
    {
        return ask(fd, "LIST");
    }
    if (strcmp(choice, "3") == 0)
    {
        char id[32];
        char name[MAX_NAME];
        char category[MAX_NAME];
        char description[MAX_DESC];
        int64_t price;
        int64_t increment;

        input_line("Item ID: ", id, sizeof(id));
        if (!parse_positive_int(id, &(int){0}))
        {
            puts("ERROR: Item ID must be a positive whole number.");
            return 0;
        }
        if (!prompt_item_details(name, sizeof(name), category, sizeof(category),
                                 description, sizeof(description), &price, &increment))
        {
            return 0;
        }
        if (snprintf(command, sizeof(command), "UPDATE|%s|%s|%s|%s|%" PRId64 "|%" PRId64,
                     id, name, category, description, price, increment) >= (int)sizeof(command))
        {
            puts("ERROR: Updated item details exceed the supported command size.");
            return 0;
        }
        return ask(fd, command);
    }
    if (strcmp(choice, "4") == 0)
    {
        char id[32];
        int parsed_id;
        input_line("Item ID to archive: ", id, sizeof(id));
        if (!parse_positive_int(id, &parsed_id))
        {
            puts("ERROR: Item ID must be a positive whole number.");
            return 0;
        }
        snprintf(command, sizeof(command), "ARCHIVE|%d", parsed_id);
        return ask(fd, command);
    }
    if (strcmp(choice, "0") != 0)
    {
        puts("ERROR: Select 0, 1, 2, 3 or 4.");
    }
    return 0;
}

static int scheduling_menu(int fd)
{
    char choice[16];
    char id[32];
    char command[MAX_LINE];

    clear_console();
    printf(ANSI_CYAN "+==============================================================+\n");
    printf("|                     AUCTION SCHEDULING                        |\n");
    printf("+==============================================================+\n" ANSI_RESET);
    puts("1. Schedule an inventory item");
    puts("2. Change a scheduled auction time");
    puts("3. Cancel a scheduled auction");
    puts("0. Back");
    input_line("Select an option: ", choice, sizeof(choice));

    if (strcmp(choice, "1") == 0 || strcmp(choice, "2") == 0)
    {
        input_line("Inventory item ID: ", id, sizeof(id));
        if (!collect_schedule_details(id, command, sizeof(command)))
        {
            return 0;
        }
        return ask(fd, command);
    }
    if (strcmp(choice, "3") == 0)
    {
        input_line("Scheduled item ID to cancel: ", id, sizeof(id));
        snprintf(command, sizeof(command), "CANCEL|%s", id);
        return ask(fd, command);
    }
    return 0;
}

static int reports_menu(int fd)
{
    char choice[16];
    char command[MAX_LINE];

    clear_console();
    printf(ANSI_CYAN "+==============================================================+\n");
    printf("|                        SALES REPORTS                          |\n");
    printf("+==============================================================+\n" ANSI_RESET);
    puts("1. Daily report");
    puts("2. Date-range report");
    puts("3. All-time summary");
    puts("0. Back");
    input_line("Select an option: ", choice, sizeof(choice));

    if (strcmp(choice, "1") == 0)
    {
        char date[16];
        input_line("Report date (YYYY-MM-DD): ", date, sizeof(date));
        snprintf(command, sizeof(command), "SUMMARY|%s", date);
        return ask(fd, command);
    }
    if (strcmp(choice, "2") == 0)
    {
        char from[16], to[16];
        input_line("From date (YYYY-MM-DD): ", from, sizeof(from));
        input_line("To date (YYYY-MM-DD): ", to, sizeof(to));
        snprintf(command, sizeof(command), "SUMMARY|%s|%s", from, to);
        return ask(fd, command);
    }
    if (strcmp(choice, "3") == 0)
    {
        return ask(fd, "SUMMARY");
    }
    return 0;
}

static int live_monitor_dashboard(int fd)
{
    struct pollfd input_fd;
    char key[32];
    input_fd.fd = STDIN_FILENO;
    input_fd.events = POLLIN;
    for (;;)
    {
        clear_console();
        printf(ANSI_CYAN "+====================================================================+\n");
        printf("|                    LIVE AUCTION MONITORING                         |\n");
        printf("+====================================================================+\n" ANSI_RESET);
        puts("Connected bidder count and all active auctions are refreshed every 2 seconds.");
        puts("Press Q then Enter to return to the admin dashboard.\n");
        if (ask(fd, "MONITOR") < 0)
        {
            return -1;
        }
        printf("\n" ANSI_YELLOW "Next refresh in 2 seconds..." ANSI_RESET "\n");
        if (poll(&input_fd, 1, 2000) > 0 && (input_fd.revents & POLLIN))
        {
            if (fgets(key, sizeof(key), stdin) && (key[0] == 'q' || key[0] == 'Q'))
            {
                return 0;
            }
        }
    }
}

int main(int argc, char **argv)
{
    int fd = connect_to_server(argc, argv);
    int logged = 0;
    char user[64];
    char pass[128];
    char command[MAX_LINE];
    char response[MAX_LINE];
    char choice[32];

    if (fd < 0)
    {
        fprintf(stderr, "Cannot connect. Usage: %s [server-ip]\n", argv[0]);
        return 1;
    }

    clear_console();
    printf(ANSI_CYAN "+==============================================================+\n");
    printf("|                 E-AUCTION ADMIN LOGIN                         |\n");
    printf("+==============================================================+\n" ANSI_RESET);
    input_line("Admin username: ", user, sizeof(user));
    input_secret("Admin password: ", pass, sizeof(pass));
    snprintf(command, sizeof(command), "LOGIN|ADMIN|%s|%s", user, pass);
    memset(pass, 0, sizeof(pass));

    if (send_command(fd, command) < 0 ||
        read_response_line(fd, response, sizeof(response)) < 0)
    {
        close(fd);
        return 1;
    }
    puts(response);
    if (strncmp(response, "OK|ADMIN", 8) != 0)
    {
        close(fd);
        return 1;
    }
    logged = 1;

    while (logged)
    {
        show_admin_dashboard();
        if (ask(fd, "MONITOR") < 0)
        {
            break;
        }
        if (wait_for_input_or_event(fd,
                                    "\nMain menu choice: ",
                                    choice,
                                    sizeof(choice)) < 0)
        {
            break;
        }

        if (strcmp(choice, "1") == 0)
        {
            if (inventory_menu(fd) < 0) break;
        }
        else if (strcmp(choice, "2") == 0)
        {
            if (scheduling_menu(fd) < 0) break;
        }
        else if (strcmp(choice, "3") == 0)
        {
            char id[32];
            input_line("Item ID: ", id, sizeof(id));
            snprintf(command, sizeof(command), "DETAIL|%s", id);
            if (ask(fd, command) < 0) break;
        }
        else if (strcmp(choice, "4") == 0)
        {
            if (live_monitor_dashboard(fd) < 0) break;
        }
        else if (strcmp(choice, "5") == 0)
        {
            if (ask(fd, "RESULTS") < 0) break;
        }
        else if (strcmp(choice, "6") == 0)
        {
            if (reports_menu(fd) < 0) break;
        }
        else if (strcmp(choice, "7") == 0)
        {
            if (admin_profile_menu(fd) < 0) break;
        }
        else if (strcmp(choice, "0") == 0)
        {
            (void)ask(fd, "LOGOUT");
            logged = 0;
        }
        else
        {
            puts("Invalid menu choice.");
        }

        if (logged)
        {
            puts("\nPress Enter to continue.");
            (void)getchar();
        }
    }

    close(fd);
    return 0;
}
