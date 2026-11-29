/*
 * File: bidding.c
 * Purpose: Bidder watch subscriptions, bid validation, bid history, and winner
 * tracking.
 */

#include "server.h"
#include <inttypes.h>
#include <limits.h>
#include <string.h>
#include <time.h>

static AuctionItem *lookup_item(int id)
{
    int i;
    for (i = 0; i < g_server.item_count; ++i)
    {
        if (g_server.items[i].id == id)
        {
            return &g_server.items[i];
        }
    }
    return NULL;
}

static int add_watch(Client *c, int id)
{
    int i;
    for (i = 0; i < c->watched_count; ++i)
    {
        if (c->watched_item_ids[i] == id)
        {
            return 1;
        }
    }
    if (c->watched_count >= MAX_WATCHES)
    {
        return 0;
    }
    c->watched_item_ids[c->watched_count++] = id;
    return 1;
}

int bidding_command(Client *c, char **t)
{
    int id;
    int i;
    int64_t amount;
    int64_t minimum;
    AuctionItem *a;
    if (!strcmp(t[0], "WATCH"))
    {
        if (c->role != 2)
        {
            sendf(c, "ERR|BIDDER_LOGIN_REQUIRED");
            return 1;
        }
        if (!t[1] || !parse_positive_int(t[1], &id))
        {
            sendf(c, "ERR|INVALID_ITEM_ID");
            return 1;
        }
        a = lookup_item(id);
        if (!a)
        {
            sendf(c, "ERR|ITEM_NOT_FOUND");
            return 1;
        }
        if (!add_watch(c, id))
        {
            sendf(c, "ERR|WATCH_LIMIT_REACHED");
            return 1;
        }
        sendf(c, "OK|WATCHING|%d", id);
        notify_admin_snapshot();
        sendf(c,
              "EVENT|AUCTION_STATE|%d|%s|%s|%" PRId64 "|%d|%d|%" PRId64,
              a->id,
              a->name,
              status_name(a->status),
              a->highest_bid,
              a->highest_bidder_id,
              a->total_bids,
              a->status == AUCTION_GRACE ? a->grace_end : a->end_at);
        return 1;
    }
    if (!strcmp(t[0], "UNWATCH"))
    {
        if (c->role != 2)
        {
            sendf(c, "ERR|BIDDER_LOGIN_REQUIRED");
            return 1;
        }
        if (!t[1] || !parse_positive_int(t[1], &id))
        {
            sendf(c, "ERR|INVALID_ITEM_ID");
            return 1;
        }
        for (i = 0; i < c->watched_count; ++i)
        {
            if (c->watched_item_ids[i] == id)
            {
                c->watched_item_ids[i] = c->watched_item_ids[--c->watched_count];
                sendf(c, "OK|UNWATCHED|%d", id);
                notify_admin_snapshot();
                return 1;
            }
        }
        sendf(c, "ERR|NOT_WATCHING_ITEM");
        return 1;
    }
    if (!strcmp(t[0], "BID"))
    {
        int previous_bidder;
        if (c->role != 2)
        {
            sendf(c, "ERR|BIDDER_LOGIN_REQUIRED");
            return 1;
        }
        if (!t[1] || !t[2] || !parse_positive_int(t[1], &id) ||
            !parse_positive_i64(t[2], &amount))
        {
            sendf(c, "ERR|INVALID_BID_WHOLE_RUPEES_REQUIRED");
            return 1;
        }
        a = lookup_item(id);
        if (!a)
        {
            sendf(c, "ERR|ITEM_NOT_FOUND");
            return 1;
        }
        if (a->status != AUCTION_LIVE && a->status != AUCTION_GRACE)
        {
            sendf(c, "ERR|AUCTION_NOT_OPEN");
            return 1;
        }
        if ((a->status == AUCTION_LIVE && time(NULL) >= a->end_at) ||
            (a->status == AUCTION_GRACE && time(NULL) >= a->grace_end))
        {
            sendf(c, "ERR|AUCTION_DEADLINE_PASSED");
            return 1;
        }
        if (g_server.bid_count >= MAX_BIDS)
        {
            sendf(c, "ERR|BID_HISTORY_CAPACITY");
            return 1;
        }
        if (a->highest_bid == 0)
        {
            if (a->start_price > INT64_MAX - a->min_increment)
            {
                sendf(c, "ERR|BID_LIMIT");
                return 1;
            }
            minimum = a->start_price + a->min_increment;
        }
        else
        {
            if (a->highest_bid > INT64_MAX - a->min_increment)
            {
                sendf(c, "ERR|BID_LIMIT");
                return 1;
            }
            minimum = a->highest_bid + a->min_increment;
        }
        if (amount < minimum)
        {
            sendf(c, "ERR|BID_TOO_LOW|%" PRId64, minimum);
            return 1;
        }
        previous_bidder = a->highest_bidder_id;
        {
            int64_t old_highest = a->highest_bid;
            int old_bidder = a->highest_bidder_id;
            int old_count = a->total_bids;
            g_server.bids[g_server.bid_count++] =
                (BidRecord)
                {
                    id,
                    c->user_id,
                    amount,
                    (int64_t)time(NULL)
                };
            a->highest_bid = amount;
            a->highest_bidder_id = c->user_id;
            a->total_bids++;
            if (storage_save_all() < 0)
            {
                g_server.bid_count--;
                a->highest_bid = old_highest;
                a->highest_bidder_id = old_bidder;
                a->total_bids = old_count;
                sendf(c, "ERR|PERSISTENCE_FAILURE_BID_NOT_ACCEPTED");
                return 1;
            }
        }
        /* A bidder is automatically subscribed to every auction they bid in.
         * This guarantees they receive subsequent outbid and price updates
         * without requiring a separate WATCH command. */
        (void)add_watch(c, id);
        app_log(
            "BID_ACCEPTED item=%d bidder=%d amount=%" PRId64, id, c->user_id, amount);
        sendf(c, "OK|BID_ACCEPTED|%" PRId64, amount);
        notify_bid_update(a, previous_bidder);
        return 1;
    }
    if (!strcmp(t[0], "HISTORY"))
    {
        if (!t[1] || !parse_positive_int(t[1], &id))
        {
            sendf(c, "ERR|INVALID_ITEM_ID");
            return 1;
        }
        for (i = 0; i < g_server.bid_count; ++i)
        {
            if (g_server.bids[i].item_id == id)
            {
                sendf(c,
                      "BID_HISTORY|%d|%d|%" PRId64 "|%" PRId64,
                      g_server.bids[i].item_id,
                      g_server.bids[i].bidder_id,
                      g_server.bids[i].amount,
                      g_server.bids[i].timestamp);
            }
        }
        sendf(c, "END|HISTORY");
        return 1;
    }
    if (!strcmp(t[0], "MYBIDS"))
    {
        if (c->role != 2)
        {
            sendf(c, "ERR|BIDDER_LOGIN_REQUIRED");
            return 1;
        }
        for (i = 0; i < g_server.bid_count; ++i)
        {
            if (g_server.bids[i].bidder_id == c->user_id)
            {
                int j;
                const char *name = "(unknown)";
                for (j = 0; j < g_server.item_count; ++j)
                {
                    if (g_server.items[j].id == g_server.bids[i].item_id)
                    {
                        name = g_server.items[j].name;
                        break;
                    }
                }
                sendf(c,
                      "MY_BID|%d|%s|%" PRId64 "|%" PRId64,
                      g_server.bids[i].item_id,
                      name,
                      g_server.bids[i].amount,
                      g_server.bids[i].timestamp);
            }
        }
        sendf(c, "END|MYBIDS");
        return 1;
    }
    if (!strcmp(t[0], "MYWINS"))
    {
        if (c->role != 2)
        {
            sendf(c, "ERR|BIDDER_LOGIN_REQUIRED");
            return 1;
        }
        for (i = 0; i < g_server.item_count; ++i)
        {
            AuctionItem *won = &g_server.items[i];
            if (won->status == AUCTION_SOLD && won->highest_bidder_id == c->user_id)
            {
                sendf(c, "MY_WIN|%d|%s|%" PRId64, won->id, won->name, won->highest_bid);
            }
        }
        sendf(c, "END|MYWINS");
        return 1;
    }
    return 0;
}
