/*
 * File: server.h
 * Purpose: Server state, client connection state, and cross-module server interfaces.
 */

#ifndef SERVER_H
#define SERVER_H

#include "common.h"
#include <signal.h>

typedef struct
{
    int fd;
    int role;
    int user_id;
    char input[MAX_LINE];
    size_t used;
    int active;
    int watched_item_ids[MAX_WATCHES];
    int watched_count;
} Client;

typedef struct
{
    AuctionItem items[MAX_ITEMS];
    int item_count;
    int next_item_id;
    Bidder users[MAX_USERS];
    int user_count;
    int next_user_id;
    BidRecord bids[MAX_BIDS];
    int bid_count;
    AuctionResult results[MAX_RESULTS];
    int result_count;
    char admin_username[MAX_NAME];
    char admin_password_hash[HASH_SIZE];
    Client clients[MAX_CLIENTS];
    int shutting_down;
} ServerState;

extern ServerState g_server;
int storage_load(void);
int storage_save_all(void);
void app_log(const char *fmt, ...);
int storage_record_result(const AuctionItem *, int64_t);
void notify_bid_update(const AuctionItem *, int previous_bidder_id);
void notify_auction_status(const AuctionItem *);
void notify_bidder_connection(int bidder_id, int connected);
void notify_admin_snapshot(void);
int auth_register(Client *, char **);
int auth_login(Client *, char **);
int auth_change_password(Client *, char **);
int auth_profile(Client *);
int auth_admin_initialize(void);
int auth_admin_profile(Client *);
int auth_admin_change_username(Client *, char **);
int inventory_command(Client *, char **);
int auction_command(Client *, char **);
int bidding_command(Client *, char **);
void auction_tick(void);
void dispatch_command(Client *, char *);
int send_text(int fd, const char *text);
void sendf(Client *, const char *fmt, ...);
void remove_client(Client *);
void shutdown_server(void);

#endif
