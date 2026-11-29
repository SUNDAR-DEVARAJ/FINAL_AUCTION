/*
 * File: notifications.c
 * Purpose: Server-side real-time event notifications for subscribed bidders.
 */

#include "server.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static const char *bidder_name(int id)
{
    int i;
    for (i = 0; i < g_server.user_count; ++i)
    {
        if (g_server.users[i].id == id)
        {
            return g_server.users[i].username;
        }
    }
    return "unknown";
}

static int watches(const Client *c, int item_id)
{
    int i;
    for (i = 0; i < c->watched_count; ++i)
    {
        if (c->watched_item_ids[i] == item_id)
        {
            return 1;
        }
    }
    return 0;
}

void notify_bid_update(const AuctionItem *item, int previous_bidder_id)
{
    int i;
    const char *name = bidder_name(item->highest_bidder_id);
    int64_t now = (int64_t)time(NULL);
    for (i = 0; i < MAX_CLIENTS; ++i)
    {
        Client *c = &g_server.clients[i];
        if (!c->active)
        {
            continue;
        }
        if (c->role == 1)
        {
            sendf(c,
                  "EVENT|BID_UPDATE|%d|%s|%" PRId64 "|%d|%s|%d|%" PRId64,
                  item->id, item->name, item->highest_bid,
                  item->highest_bidder_id, name, item->total_bids, now);
            continue;
        }
        if (c->role != 2 || !watches(c, item->id))
        {
            continue;
        }
        if (previous_bidder_id > 0 && c->user_id == previous_bidder_id &&
            previous_bidder_id != item->highest_bidder_id)
        {
            sendf(c,
                  "EVENT|OUTBID|%d|%s|%" PRId64 "|%s",
                  item->id,
                  item->name,
                  item->highest_bid,
                  name);
        }
        sendf(c,
              "EVENT|BID_UPDATE|%d|%s|%" PRId64 "|%d|%s|%d|%" PRId64,
              item->id,
              item->name,
              item->highest_bid,
              item->highest_bidder_id,
              name,
              item->total_bids,
              now);
    }
}

void notify_auction_status(const AuctionItem *item)
{
    int i;
    for (i = 0; i < MAX_CLIENTS; ++i)
    {
        Client *c = &g_server.clients[i];
        if (c->active && (c->role == 1 ||
                          (c->role == 2 && watches(c, item->id))))
        {
            sendf(c,
                  "EVENT|AUCTION_STATUS|%d|%s|%s|%" PRId64 "|%d|%" PRId64 "|%" PRId64,
                  item->id,
                  item->name,
                  status_name(item->status),
                  item->highest_bid,
                  item->highest_bidder_id,
                  item->completed_at,
                  item->status == AUCTION_GRACE ? item->grace_end : item->end_at);
        }
    }
}


static void bidder_counts(int *connected, int *participating)
{
    int i;
    *connected = 0;
    *participating = 0;

    for (i = 0; i < MAX_CLIENTS; ++i)
    {
        const Client *client = &g_server.clients[i];
        if (client->active && client->role == 2)
        {
            ++(*connected);
            if (client->watched_count > 0)
            {
                ++(*participating);
            }
        }
    }
}

void notify_admin_snapshot(void)
{
    int connected;
    int participating;
    int i;

    bidder_counts(&connected, &participating);

    for (i = 0; i < MAX_CLIENTS; ++i)
    {
        Client *client = &g_server.clients[i];
        if (client->active && client->role == 1)
        {
            sendf(client,
                  "EVENT|ADMIN_SNAPSHOT|%d|%d",
                  connected,
                  participating);
        }
    }
}

void notify_bidder_connection(int bidder_id, int connected)
{
    int online;
    int participating;
    int i;
    const char *username = bidder_name(bidder_id);

    bidder_counts(&online, &participating);

    for (i = 0; i < MAX_CLIENTS; ++i)
    {
        Client *client = &g_server.clients[i];
        if (client->active && client->role == 1)
        {
            sendf(client,
                  "EVENT|BIDDER_CONNECTION|%s|%d|%d|%d",
                  username,
                  connected,
                  online,
                  participating);
        }
    }
}
