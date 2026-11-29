/*
 * File: common.h
 * Purpose: Shared constants, data types, status definitions, and validation
 * declarations.
 */

#ifndef COMMON_H
#define COMMON_H

#include <stddef.h>
#include <stdint.h>

#define SERVER_PORT 8080
#define MAX_LINE 2048
#define MAX_NAME 64
#define MAX_EMAIL 128
#define MAX_PHONE 16
#define MAX_DESC 256
#define MAX_ITEMS 500
#define MAX_USERS 1000
#define MAX_BIDS 20000
#define MAX_CLIENTS 128
#define MAX_WATCHES MAX_ITEMS
#define MAX_RESULTS 5000
#define DATA_DIR "data"
#define HASH_SIZE 256

typedef enum
{
    AUCTION_SCHEDULED,
    AUCTION_LIVE,
    AUCTION_GRACE,
    AUCTION_SOLD,
    AUCTION_UNSOLD,
    AUCTION_CANCELLED,
    AUCTION_ARCHIVED,
    AUCTION_DRAFT
} AuctionStatus;

typedef struct
{
    int id;
    char name[MAX_NAME];
    char category[MAX_NAME];
    char description[MAX_DESC];
    int64_t start_price;
    int64_t min_increment;
    int64_t highest_bid;
    int highest_bidder_id;
    int total_bids;
    int64_t start_at;
    int64_t end_at;
    int64_t grace_seconds;
    int64_t grace_end;
    int64_t completed_at;
    AuctionStatus status;
} AuctionItem;

typedef struct
{
    int id;
    char username[MAX_NAME];
    char password_hash[HASH_SIZE];
    char email[MAX_EMAIL];
    char phone[MAX_PHONE];
} Bidder;

typedef struct
{
    int item_id;
    int bidder_id;
    int64_t amount;
    int64_t timestamp;
} BidRecord;

typedef struct
{
    int item_id;
    char item_name[MAX_NAME];
    AuctionStatus status;
    int64_t final_bid;
    int64_t completed_at;
    int winner_id;
    int total_bids;
} AuctionResult;

int valid_username(const char *);
int valid_email(const char *);
int valid_phone(const char *);
int valid_password(const char *);
int parse_positive_i64(const char *, int64_t *);
int parse_positive_int(const char *, int *);
int valid_field(const char *, size_t);
int valid_item_name(const char *);
int valid_item_category(const char *);
int valid_item_description(const char *);
int parse_positive_amount(const char *, int64_t *);
const char *status_name(AuctionStatus);
#endif
