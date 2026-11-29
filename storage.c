#define _POSIX_C_SOURCE 200809L

/*
 * File: storage.c
 * Purpose: Persistent storage, database loading, saving, and restart reconciliation.
 */
#include "server.h"
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

ServerState g_server;
static int atomic_open(const char *path, char *tmp, size_t cap, FILE **fp)
{
    snprintf(tmp, cap, "%s.tmp", path);
    *fp = fopen(tmp, "w");
    return *fp ? 0 : -1;
}

static int finish_atomic(FILE *fp, const char *tmp, const char *path)
{
    int fd;
    int dirfd;
    int ok = 0;
    if (fflush(fp) == 0)
    {
        fd = fileno(fp);
        if (fd >= 0 && fsync(fd) == 0)
        {
            ok = 1;
        }
    }
    if (fclose(fp) != 0)
    {
        ok = 0;
    }
    if (!ok || rename(tmp, path) != 0)
    {
        unlink(tmp);
        return -1;
    }
    dirfd = open(DATA_DIR, O_RDONLY | O_DIRECTORY);
    if (dirfd >= 0)
    {
        if (fsync(dirfd) != 0)
        {
            ok = 0;
        }
        close(dirfd);
    }
    return ok ? 0 : -1;
}

void app_log(const char *fmt, ...)
{
    FILE *f;
    va_list ap;
    mkdir(DATA_DIR, 0750);
    f = fopen(DATA_DIR "/server.log", "a");
    if (!f)
    {
        return;
    }
    fprintf(f, "%lld ", (long long)time(NULL));
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fflush(f);
    (void)fsync(fileno(f));
    fclose(f);
}

int storage_record_result(const AuctionItem *a, int64_t completed_at)
{
    int i;
    AuctionResult *r;
    if (!a || (a->status != AUCTION_SOLD && a->status != AUCTION_UNSOLD))
    {
        return -1;
    }
    for (i = 0; i < g_server.result_count; ++i)
    {
        if (g_server.results[i].item_id == a->id &&
            g_server.results[i].completed_at == completed_at)
        {
            return 0;
        }
    }
    if (g_server.result_count >= MAX_RESULTS)
    {
        return -1;
    }
    r = &g_server.results[g_server.result_count++];
    memset(r, 0, sizeof(*r));
    r->item_id = a->id;
    snprintf(r->item_name, sizeof(r->item_name), "%s", a->name);
    r->status = a->status;
    r->final_bid = a->highest_bid;
    r->winner_id = a->highest_bidder_id;
    r->total_bids = a->total_bids;
    r->completed_at = completed_at;
    return 0;
}

int storage_save_all(void)
{
    char tmp[256];
    FILE *f;
    int i;
    mkdir(DATA_DIR, 0750);
    if (atomic_open(DATA_DIR "/state.db", tmp, sizeof(tmp), &f) < 0)
    {
        return -1;
    }
    if (g_server.admin_username[0] != '\0' && g_server.admin_password_hash[0] != '\0')
    {
        fprintf(f, "A|%s|%s\n", g_server.admin_username, g_server.admin_password_hash);
    }
    for (i = 0; i < g_server.item_count; i++)
    {
        AuctionItem *a = &g_server.items[i];
        fprintf(f,
                "I|%d|%s|%s|%s|%" PRId64 "|%" PRId64 "|%" PRId64 "|%d|%d|%" PRId64
                "|%" PRId64 "|%" PRId64 "|%" PRId64 "|%d|%" PRId64 "\n",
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
                a->grace_seconds,
                a->grace_end,
                (int)a->status,
                a->completed_at);
    }
    for (i = 0; i < g_server.user_count; i++)
    {
        Bidder *u = &g_server.users[i];
        fprintf(f,
                "U|%d|%s|%s|%s|%s\n",
                u->id,
                u->username,
                u->password_hash,
                u->email,
                u->phone);
    }
    for (i = 0; i < g_server.bid_count; i++)
    {
        BidRecord *b = &g_server.bids[i];
        fprintf(f,
                "B|%d|%d|%" PRId64 "|%" PRId64 "\n",
                b->item_id,
                b->bidder_id,
                b->amount,
                b->timestamp);
    }
    for (i = 0; i < g_server.result_count; i++)
    {
        AuctionResult *r = &g_server.results[i];
        fprintf(f,
                "R|%d|%s|%d|%" PRId64 "|%d|%d|%" PRId64 "\n",
                r->item_id,
                r->item_name,
                (int)r->status,
                r->final_bid,
                r->winner_id,
                r->total_bids,
                r->completed_at);
    }
    if (ferror(f))
    {
        fclose(f);
        unlink(tmp);
        return -1;
    }
    return finish_atomic(f, tmp, DATA_DIR "/state.db");
}

static void recover_auctions(void)
{
    int i;
    int64_t now = (int64_t)time(NULL);
    for (i = 0; i < g_server.item_count; ++i)
    {
        AuctionItem *a = &g_server.items[i];
        if (a->status == AUCTION_SCHEDULED && a->start_at > 0 && now >= a->start_at)
        {
            if (now < a->end_at)
            {
                a->status = AUCTION_LIVE;
            }
            else if (a->total_bids > 0)
            {
                a->status = AUCTION_SOLD;
                a->completed_at = a->end_at;
            }
            else
            {
                if (a->grace_end == 0)
                {
                    a->grace_end = a->end_at + a->grace_seconds;
                }
                if (now < a->grace_end)
                {
                    a->status = AUCTION_GRACE;
                }
                else
                {
                    a->status = AUCTION_UNSOLD;
                    a->completed_at = a->grace_end;
                }
            }
        }
        else if (a->status == AUCTION_LIVE && now >= a->end_at)
        {
            if (a->total_bids > 0)
            {
                a->status = AUCTION_SOLD;
                a->completed_at = a->end_at;
            }
            else
            {
                if (a->grace_end == 0)
                {
                    a->grace_end = a->end_at + a->grace_seconds;
                }
                if (now < a->grace_end)
                {
                    a->status = AUCTION_GRACE;
                }
                else
                {
                    a->status = AUCTION_UNSOLD;
                    a->completed_at = a->grace_end;
                }
            }
        }
        else if (a->status == AUCTION_GRACE && now >= a->grace_end)
        {
            a->status = a->total_bids ? AUCTION_SOLD : AUCTION_UNSOLD;
            a->completed_at = a->grace_end;
        }
        if (a->status == AUCTION_SOLD || a->status == AUCTION_UNSOLD)
        {
            if (a->completed_at == 0)
            {
                a->completed_at =
                    (a->status == AUCTION_SOLD ? a->end_at : a->grace_end);
            }
            (void)storage_record_result(a, a->completed_at);
        }
    }
}

int storage_load(void)
{
    FILE *f;
    char line[1024];
    int i;
    int j;
    mkdir(DATA_DIR, 0750);
    g_server.next_item_id = 1001;
    g_server.next_user_id = 1;
    f = fopen(DATA_DIR "/state.db", "r");
    if (f)
    {
        while (fgets(line, sizeof(line), f))
        {
            if (line[0] == 'A' && line[1] == '|')
            {
                (void)sscanf(line, "A|%63[^|]|%255s", g_server.admin_username,
                             g_server.admin_password_hash);
            }
            else if (line[0] == 'I' && line[1] == '|')
            {
                AuctionItem a;
                int st;
                int fields;
                memset(&a, 0, sizeof(a));
                if (g_server.item_count >= MAX_ITEMS)
                {
                    continue;
                }
                fields = sscanf(line,
                                "I|%d|%63[^|]|%63[^|]|%255[^|]|%" SCNd64 "|%" SCNd64
                                "|%" SCNd64 "|%d|%d|%" SCNd64 "|%" SCNd64 "|%" SCNd64
                                "|%" SCNd64 "|%d|%" SCNd64,
                                &a.id,
                                a.name,
                                a.category,
                                a.description,
                                &a.start_price,
                                &a.min_increment,
                                &a.highest_bid,
                                &a.highest_bidder_id,
                                &a.total_bids,
                                &a.start_at,
                                &a.end_at,
                                &a.grace_seconds,
                                &a.grace_end,
                                &st,
                                &a.completed_at);
                if ((fields == 14 || fields == 15) && st >= 0 && st <= AUCTION_DRAFT)
                {
                    a.status = (AuctionStatus)st;
                    g_server.items[g_server.item_count++] = a;
                    if (a.id >= g_server.next_item_id)
                    {
                        g_server.next_item_id = a.id + 1;
                    }
                }
            }
            else if (line[0] == 'U' && line[1] == '|')
            {
                Bidder u;
                if (g_server.user_count >= MAX_USERS)
                {
                    continue;
                }
                if (sscanf(line,
                           "U|%d|%63[^|]|%255[^|]|%127[^|]|%15s",
                           &u.id,
                           u.username,
                           u.password_hash,
                           u.email,
                           u.phone) == 5)
                {
                    g_server.users[g_server.user_count++] = u;
                    if (u.id >= g_server.next_user_id)
                    {
                        g_server.next_user_id = u.id + 1;
                    }
                }
            }
            else if (line[0] == 'B' && line[1] == '|')
            {
                BidRecord b;
                if (g_server.bid_count >= MAX_BIDS)
                {
                    continue;
                }
                if (sscanf(line,
                           "B|%d|%d|%" SCNd64 "|%" SCNd64,
                           &b.item_id,
                           &b.bidder_id,
                           &b.amount,
                           &b.timestamp) == 4)
                {
                    g_server.bids[g_server.bid_count++] = b;
                }
            }
            else if (line[0] == 'R' && line[1] == '|')
            {
                AuctionResult r;
                int st;
                if (g_server.result_count >= MAX_RESULTS)
                {
                    continue;
                }
                memset(&r, 0, sizeof(r));
                if (sscanf(line,
                           "R|%d|%63[^|]|%d|%" SCNd64 "|%d|%d|%" SCNd64,
                           &r.item_id,
                           r.item_name,
                           &st,
                           &r.final_bid,
                           &r.winner_id,
                           &r.total_bids,
                           &r.completed_at) == 7 &&
                    (st == AUCTION_SOLD || st == AUCTION_UNSOLD))
                {
                    r.status = (AuctionStatus)st;
                    g_server.results[g_server.result_count++] = r;
                }
            }
        }
        fclose(f);
    }
    /* Rebuild current-auction bid summaries from the same atomic state snapshot. */
    for (i = 0; i < g_server.item_count; i++)
    {
        AuctionItem *a = &g_server.items[i];
        a->total_bids = 0;
        a->highest_bid = 0;
        a->highest_bidder_id = 0;
        for (j = 0; j < g_server.bid_count; j++)
        {
            BidRecord *b = &g_server.bids[j];
            if (b->item_id == a->id && b->timestamp >= a->start_at)
            {
                a->total_bids++;
                a->highest_bid = b->amount;
                a->highest_bidder_id = b->bidder_id;
            }
        }
    }
    recover_auctions();
    return storage_save_all();
}
