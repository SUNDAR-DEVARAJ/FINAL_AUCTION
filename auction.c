/*
 * File: auction.c
 * Purpose: Auction lifecycle, scheduling, cancellation, reporting, and timer
 * transitions.
 */

#include "server.h"
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static AuctionItem *lookup(int id)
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
/* Convert a validated local calendar date into local midnight epoch seconds. */
static int parse_date_local(const char *text, int64_t *epoch)
{
    int year;
    int month;
    int day;
    char extra;
    struct tm value;
    struct tm check;
    time_t converted;

    if (text == NULL || strlen(text) != 10U ||
        sscanf(text, "%4d-%2d-%2d%c", &year, &month, &day, &extra) != 3)
    {
        return 0;
    }

    if (year < 1970 || year > 9999 ||
        month < 1 || month > 12 ||
        day < 1 || day > 31)
    {
        return 0;
    }

    memset(&value, 0, sizeof(value));
    value.tm_year = year - 1900;
    value.tm_mon = month - 1;
    value.tm_mday = day;
    value.tm_isdst = -1;

    converted = mktime(&value);
    if (converted == (time_t)-1 || localtime_r(&converted, &check) == NULL)
    {
        return 0;
    }

    if (check.tm_year != year - 1900 ||
        check.tm_mon != month - 1 ||
        check.tm_mday != day)
    {
        return 0;
    }

    *epoch = (int64_t)converted;
    return 1;
}

static const char *winner_name(int id)
{
    int i;
    for (i = 0; i < g_server.user_count; ++i)
    {
        if (g_server.users[i].id == id)
        {
            return g_server.users[i].username;
        }
    }
    return "-";
}

static int result_in_range(const AuctionResult *r, int64_t from, int64_t until)
{
    return r->completed_at >= from && r->completed_at < until;
}

int auction_command(Client *c, char **t)
{
    int id;
    int duration;
    int grace;
    int i;
    int64_t start;
    AuctionItem *a;
    if (!strcmp(t[0], "SCHEDULE"))
    {
        if (c->role != 1)
        {
            sendf(c, "ERR|ADMIN_REQUIRED");
            return 1;
        }
        if (!t[1] || !t[2] || !t[3] || !t[4] || !parse_positive_int(t[1], &id) ||
            !parse_positive_i64(t[2], &start) || !parse_positive_int(t[3], &duration) ||
            !parse_positive_int(t[4], &grace))
        {
            sendf(c, "ERR|INVALID_SCHEDULE");
            return 1;
        }
        if (duration > 86400 || grace > 3600 || start <= (int64_t)time(NULL) ||
            start > INT64_MAX - duration)
        {
            sendf(c, "ERR|INVALID_SCHEDULE_RANGE");
            return 1;
        }
        a = lookup(id);
        if (!a || (a->status != AUCTION_DRAFT && a->status != AUCTION_SCHEDULED &&
                   a->status != AUCTION_UNSOLD && a->status != AUCTION_CANCELLED))
        {
            sendf(c, "ERR|ITEM_NOT_SCHEDULABLE");
            return 1;
        }
        a->start_at = start;
        a->end_at = start + duration;
        a->grace_seconds = grace;
        a->grace_end = 0;
        a->completed_at = 0;
        a->highest_bid = 0;
        a->highest_bidder_id = 0;
        a->total_bids = 0;
        a->status = AUCTION_SCHEDULED;
        if (storage_save_all() < 0)
        {
            sendf(c, "ERR|PERSISTENCE_FAILURE");
        }
        else
        {
            app_log("AUCTION_SCHEDULED item=%d", id);
            sendf(c, "OK|SCHEDULED|%d", id);
        }
        return 1;
    }
    if (!strcmp(t[0], "CANCEL"))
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
        a = lookup(id);
        if (!a || a->status != AUCTION_SCHEDULED ||
            a->start_at <= (int64_t)time(NULL) || a->total_bids)
        {
            sendf(c, "ERR|CANNOT_CANCEL");
            return 1;
        }
        a->status = AUCTION_CANCELLED;
        if (storage_save_all() < 0)
        {
            sendf(c, "ERR|PERSISTENCE_FAILURE");
        }
        else
        {
            sendf(c, "OK|CANCELLED|%d", id);
        }
        return 1;
    }
    if (!strcmp(t[0], "MONITOR"))
    {
        int connected = 0;
        if (c->role != 1)
        {
            sendf(c, "ERR|ADMIN_REQUIRED");
            return 1;
        }
        for (i = 0; i < MAX_CLIENTS; ++i)
        {
            if (g_server.clients[i].active && g_server.clients[i].role == 2)
            {
                ++connected;
            }
        }
        {
            int scheduled = 0;
            int live = 0;
            int sold = 0;
            int unsold = 0;
            int cancelled = 0;
            int participating = 0;
            for (i = 0; i < g_server.item_count; ++i)
            {
                if (g_server.items[i].status == AUCTION_SCHEDULED) ++scheduled;
                else if (g_server.items[i].status == AUCTION_LIVE ||
                         g_server.items[i].status == AUCTION_GRACE) ++live;
                else if (g_server.items[i].status == AUCTION_SOLD) ++sold;
                else if (g_server.items[i].status == AUCTION_UNSOLD) ++unsold;
                else if (g_server.items[i].status == AUCTION_CANCELLED) ++cancelled;
            }
            for (i = 0; i < MAX_CLIENTS; ++i)
            {
                const Client *bidder = &g_server.clients[i];
                if (bidder->active && bidder->role == 2 && bidder->watched_count > 0)
                {
                    ++participating;
                }
            }
            sendf(c,
                  "MONITOR|CONNECTED_BIDDERS|%d|PARTICIPATING_BIDDERS|%d|TOTAL_ITEMS|%d|SCHEDULED|%d|LIVE|%d|SOLD|%d|UNSOLD|%d|CANCELLED|%d|TOTAL_BIDS|%d",
                  connected, participating, g_server.item_count, scheduled, live,
                  sold, unsold, cancelled, g_server.bid_count);
        }
        for (i = 0; i < g_server.item_count; ++i)
        {
            a = &g_server.items[i];
            if (a->status == AUCTION_LIVE || a->status == AUCTION_GRACE)
            {
                int64_t deadline =
                    a->status == AUCTION_GRACE ? a->grace_end : a->end_at;
                sendf(c,
                      "ACTIVE|%d|%s|%s|%d|%" PRId64 "|%d",
                      a->id,
                      a->name,
                      status_name(a->status),
                      a->highest_bidder_id,
                      a->highest_bid,
                      a->total_bids);
                sendf(c,
                      "REMAINING|%d|%" PRId64,
                      a->id,
                      deadline > (int64_t)time(NULL) ? deadline - (int64_t)time(NULL)
                                                     : 0);
            }
        }
        sendf(c, "END|MONITOR");
        return 1;
    }
    if (!strcmp(t[0], "SUMMARY"))
    {
        int64_t from = 0;
        int64_t until = INT64_MAX;
        int64_t sales = 0;
        int64_t highest = 0;
        int64_t average = 0;
        int sold = 0;
        int unsold = 0;
        int completed = 0;
        int filtered = (t[1] != NULL || t[2] != NULL);
        if (c->role != 1)
        {
            sendf(c, "ERR|ADMIN_REQUIRED");
            return 1;
        }
        if (filtered)
        {
            if (!t[1] || !parse_date_local(t[1], &from))
            {
                sendf(c, "ERR|INVALID_DATE_USE_YYYY_MM_DD");
                return 1;
            }
            if (t[2])
            {
                if (!parse_date_local(t[2], &until))
                {
                    sendf(c, "ERR|INVALID_DATE_USE_YYYY_MM_DD");
                    return 1;
                }
                if (until < from)
                {
                    sendf(c, "ERR|DATE_RANGE_START_AFTER_END");
                    return 1;
                }
            }
            else
            {
                until = from;
                /* one date means a daily report */
            }
            if (until > INT64_MAX - INT64_C(86400))
            {
                sendf(c, "ERR|DATE_RANGE_OUT_OF_RANGE");
                return 1;
            }
            until += INT64_C(86400);
            /* inclusive end date */
        }
        for (i = 0; i < g_server.result_count; ++i)
        {
            AuctionResult *r = &g_server.results[i];
            if (filtered && !result_in_range(r, from, until))
            {
                continue;
            }
            ++completed;
            if (r->status == AUCTION_SOLD)
            {
                ++sold;
                if (r->final_bid > INT64_MAX - sales)
                {
                    sendf(c, "ERR|SALES_TOTAL_OVERFLOW");
                    return 1;
                }
                sales += r->final_bid;
                if (r->final_bid > highest)
                {
                    highest = r->final_bid;
                }
            }
            else if (r->status == AUCTION_UNSOLD)
            {
                ++unsold;
            }
        }
        if (sold > 0)
        {
            average = sales / sold;
        }
        sendf(c,
              "SUMMARY|%s|%s|%d|%d|%d|%" PRId64 "|%" PRId64 "|%" PRId64,
              filtered ? t[1] : "ALL",
              filtered ? (t[2] ? t[2] : t[1]) : "ALL",
              completed,
              sold,
              unsold,
              sales,
              highest,
              average);
        for (i = 0; i < g_server.result_count; ++i)
        {
            AuctionResult *r = &g_server.results[i];
            if (filtered && !result_in_range(r, from, until))
            {
                continue;
            }
            sendf(c,
                  "REPORT_ITEM|%d|%s|%s|%" PRId64 "|%d|%s|%d|%" PRId64,
                  r->item_id,
                  r->item_name,
                  status_name(r->status),
                  r->final_bid,
                  r->winner_id,
                  winner_name(r->winner_id),
                  r->total_bids,
                  r->completed_at);
        }
        sendf(c, "END|SUMMARY");
        return 1;
    }
    if (!strcmp(t[0], "RESULTS"))
    {
        if (c->role != 1)
        {
            sendf(c, "ERR|ADMIN_REQUIRED");
            return 1;
        }
        for (i = 0; i < g_server.result_count; ++i)
        {
            AuctionResult *r = &g_server.results[i];
            int j;
            const char *email = "-";
            const char *phone = "-";
            for (j = 0; j < g_server.user_count; ++j)
            {
                if (g_server.users[j].id == r->winner_id)
                {
                    email = g_server.users[j].email;
                    phone = g_server.users[j].phone;
                    break;
                }
            }
            sendf(c,
                  "RESULT|%d|%s|%s|%" PRId64 "|%d|%s|%s|%s|%" PRId64,
                  r->item_id,
                  r->item_name,
                  status_name(r->status),
                  r->final_bid,
                  r->winner_id,
                  winner_name(r->winner_id),
                  email,
                  phone,
                  r->completed_at);
        }
        sendf(c, "END|RESULTS");
        return 1;
    }
    return 0;
}

void auction_tick(void)
{
    int i;
    int changed = 0;
    int64_t now = (int64_t)time(NULL);
    for (i = 0; i < g_server.item_count; ++i)
    {
        AuctionItem *a = &g_server.items[i];
        if (a->status == AUCTION_SCHEDULED && a->start_at > 0 && now >= a->start_at)
        {
            a->status = AUCTION_LIVE;
            app_log("AUCTION_STARTED item=%d", a->id);
            notify_auction_status(a);
            changed = 1;
        }
        if (a->status == AUCTION_LIVE && now >= a->end_at)
        {
            if (a->total_bids)
            {
                a->status = AUCTION_SOLD;
                a->completed_at = a->end_at;
                if (storage_record_result(a, a->completed_at) < 0)
                {
                    app_log("ERROR|result ledger full item=%d", a->id);
                }
                app_log("AUCTION_SOLD item=%d bidder=%d amount=%" PRId64,
                        a->id,
                        a->highest_bidder_id,
                        a->highest_bid);
            }
            else
            {
                a->status = AUCTION_GRACE;
                a->grace_end = a->end_at + a->grace_seconds;
                app_log("GRACE_STARTED item=%d deadline=%" PRId64, a->id, a->grace_end);
            }
            notify_auction_status(a);
            changed = 1;
        }
        if (a->status == AUCTION_GRACE && now >= a->grace_end)
        {
            if (a->total_bids)
            {
                a->status = AUCTION_SOLD;
                app_log("AUCTION_SOLD_AFTER_GRACE item=%d bidder=%d",
                        a->id,
                        a->highest_bidder_id);
            }
            else
            {
                a->status = AUCTION_UNSOLD;
                app_log("AUCTION_UNSOLD item=%d", a->id);
            }
            a->completed_at = a->grace_end;
            if (storage_record_result(a, a->completed_at) < 0)
            {
                app_log("ERROR|result ledger full item=%d", a->id);
            }
            notify_auction_status(a);
            changed = 1;
        }
    }
    if (changed && storage_save_all() < 0)
    {
        app_log("ERROR|auction state persistence failed");
    }
}
