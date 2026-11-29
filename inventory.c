#define _GNU_SOURCE
/*
 * File: inventory.c
 * Purpose: Admin inventory operations for auction items.
 */

#include "server.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

static AuctionItem *item_by_id(int id)
{
    int i;
    for (i = 0; i < g_server.item_count; i++)
    {
        if (g_server.items[i].id == id)
        {
            return &g_server.items[i];
        }
    }
    return NULL;
}

int inventory_command(Client *c, char **t)
{
    char *cmd = t[0];
    int id;
    int64_t price;
    int64_t inc;
    AuctionItem *a;
    int i;
    if (!strcmp(cmd, "ADD"))
    {
        if (c->role != 1)
        {
            sendf(c, "ERR|ADMIN_REQUIRED");
            return 1;
        }
        if (!t[1] || !valid_item_name(t[1]))
        {
            sendf(c, "ERR|INVALID_ITEM_NAME|Use 3-63 characters; include letters; use only letters, digits, spaces, hyphens, apostrophes, parentheses, ampersands or periods.");
            return 1;
        }
        if (!t[2] || !valid_item_category(t[2]))
        {
            sendf(c, "ERR|INVALID_CATEGORY|Choose one of the supported categories.");
            return 1;
        }
        if (!t[3] || !valid_item_description(t[3]))
        {
            sendf(c, "ERR|INVALID_DESCRIPTION|Description must contain 20-255 characters and meaningful text.");
            return 1;
        }
        if (!t[4] || !parse_positive_amount(t[4], &price))
        {
            sendf(c, "ERR|INVALID_STARTING_PRICE|Enter a positive whole-rupee amount using digits only.");
            return 1;
        }
        if (!t[5] || !parse_positive_amount(t[5], &inc) || inc > price)
        {
            sendf(c, "ERR|INVALID_MINIMUM_INCREMENT|Enter a positive whole-rupee increment no greater than the starting price.");
            return 1;
        }
        if (g_server.item_count >= MAX_ITEMS)
        {
            sendf(c, "ERR|ITEM_CAPACITY");
            return 1;
        }
        a = &g_server.items[g_server.item_count++];
        memset(a, 0, sizeof(*a));
        a->id = g_server.next_item_id++;
        strcpy(a->name, t[1]);
        strcpy(a->category, t[2]);
        strcpy(a->description, t[3]);
        a->start_price = price;
        a->min_increment = inc;
        a->status = AUCTION_DRAFT;
        if (storage_save_all() < 0)
        {
            g_server.item_count--;
            sendf(c, "ERR|PERSISTENCE_FAILURE");
            return 1;
        }
        app_log("ITEM_ADDED id=%d", a->id);
        sendf(c, "OK|ITEM_ADDED|%d", a->id);
        return 1;
    }
    if (!strcmp(cmd, "UPDATE"))
    {
        if (c->role != 1)
        {
            sendf(c, "ERR|ADMIN_REQUIRED");
            return 1;
        }
        if (!t[1] || !parse_positive_int(t[1], &id))
        {
            sendf(c, "ERR|INVALID_ITEM_ID");
            return 1;
        }
        if (!t[2] || !valid_item_name(t[2]))
        {
            sendf(c, "ERR|INVALID_ITEM_NAME|Use 3-63 characters and include letters.");
            return 1;
        }
        if (!t[3] || !valid_item_category(t[3]))
        {
            sendf(c, "ERR|INVALID_CATEGORY|Choose one of the supported categories.");
            return 1;
        }
        if (!t[4] || !valid_item_description(t[4]))
        {
            sendf(c, "ERR|INVALID_DESCRIPTION|Description must contain 20-255 characters.");
            return 1;
        }
        if (!t[5] || !parse_positive_amount(t[5], &price))
        {
            sendf(c, "ERR|INVALID_STARTING_PRICE");
            return 1;
        }
        if (!t[6] || !parse_positive_amount(t[6], &inc) || inc > price)
        {
            sendf(c, "ERR|INVALID_MINIMUM_INCREMENT");
            return 1;
        }
        a = item_by_id(id);
        if (!a || (a->status != AUCTION_DRAFT && a->status != AUCTION_SCHEDULED &&
                   a->status != AUCTION_UNSOLD && a->status != AUCTION_CANCELLED))
        {
            sendf(c, "ERR|ITEM_NOT_EDITABLE");
            return 1;
        }
        strcpy(a->name, t[2]);
        strcpy(a->category, t[3]);
        strcpy(a->description, t[4]);
        a->start_price = price;
        a->min_increment = inc;
        if (storage_save_all() < 0)
        {
            sendf(c, "ERR|PERSISTENCE_FAILURE");
        }
        else
        {
            sendf(c, "OK|UPDATED|%d", id);
        }
        return 1;
    }
    if (!strcmp(cmd, "ARCHIVE"))
    {
        if (c->role != 1)
        {
            sendf(c, "ERR|ADMIN_REQUIRED");
            return 1;
        }
        if (!t[1] || !parse_positive_int(t[1], &id))
        {
            sendf(c, "ERR|INVALID_ITEM_ID");
            return 1;
        }
        a = item_by_id(id);
        if (!a || a->status == AUCTION_LIVE || a->status == AUCTION_GRACE ||
            a->status == AUCTION_SOLD)
        {
            sendf(c, "ERR|ITEM_CANNOT_BE_ARCHIVED");
            return 1;
        }
        a->status = AUCTION_ARCHIVED;
        if (storage_save_all() < 0)
        {
            sendf(c, "ERR|PERSISTENCE_FAILURE");
        }
        else
        {
            sendf(c, "OK|ARCHIVED|%d", id);
        }
        return 1;
    }
    if (!strcmp(cmd, "LIST"))
    {
        for (i = 0; i < g_server.item_count; i++)
        {
            a = &g_server.items[i];

            /*
             * Bidder browsing is intentionally limited to scheduled and
             * currently running auctions. Administrators retain full access.
             */
            if (c->role != 1 &&
                a->status != AUCTION_SCHEDULED &&
                a->status != AUCTION_LIVE &&
                a->status != AUCTION_GRACE)
            {
                continue;
            }

            if (t[1] && strcmp(t[1], "ALL") && strcmp(t[1], a->category))
            {
                continue;
            }
            if (t[2] && *t[2] && strcasestr(a->name, t[2]) == NULL &&
                strcasestr(a->description, t[2]) == NULL)
            {
                continue;
            }
            sendf(c,
                  "ITEM|%d|%s|%s|%" PRId64 "|%" PRId64 "|%s|%" PRId64 "|%" PRId64,
                  a->id,
                  a->name,
                  a->category,
                  a->start_price,
                  a->highest_bid,
                  status_name(a->status),
                  a->start_at,
                  a->end_at);
        }
        sendf(c, "END|LIST");
        return 1;
    }
    if (!strcmp(cmd, "DETAIL"))
    {
        if (!t[1] || !parse_positive_int(t[1], &id))
        {
            sendf(c, "ERR|INVALID_ITEM_ID");
            return 1;
        }
        a = item_by_id(id);
        if (!a)
        {
            sendf(c, "ERR|ITEM_NOT_FOUND");
            return 1;
        }
        sendf(c,
              "DETAIL|%d|%s|%s|%s|%" PRId64 "|%" PRId64 "|%" PRId64 "|%d|%d|%" PRId64
              "|%" PRId64 "|%s|%" PRId64,
              a->id,
              a->name,
              a->category,
              a->description,
              a->start_price,
              a->min_increment,
              a->highest_bid,
              a->highest_bidder_id,
              a->total_bids,
              a->start_at,
              a->end_at,
              status_name(a->status),
              a->grace_end);
        return 1;
    }
    return 0;
}
