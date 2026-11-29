/*
 * File: validation.c
 * Purpose: Validation helpers for usernames, email, phone, passwords, and numeric
 * fields.
 */

#include "common.h"
#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

int valid_username(const char *s)
{
    size_t i;
    size_t n;
    if (!s)
    {
        return 0;
    }
    n = strlen(s);
    if (n < 3 || n >= MAX_NAME)
    {
        return 0;
    }
    for (i = 0; i < n; i++)
    {
        if (!(isalnum((unsigned char)s[i]) || s[i] == '_' || s[i] == '-'))
        {
            return 0;
        }
    }
    return 1;
}

int valid_email(const char *s)
{
    const char *at;
    const char *dot;
    size_t i;
    size_t n;
    if (!s)
    {
        return 0;
    }
    n = strlen(s);
    if (n < 6 || n >= MAX_EMAIL || strchr(s, ' '))
    {
        return 0;
    }
    at = strchr(s, '@');
    if (!at || at == s || strchr(at + 1, '@'))
    {
        return 0;
    }
    dot = strrchr(at + 1, '.');
    if (!dot || dot == at + 1 || !dot[1])
    {
        return 0;
    }
    for (i = 0; i < n; i++)
    {
        if (!(isalnum((unsigned char)s[i]) || strchr("._-%+@", s[i])))
        {
            return 0;
        }
    }
    return 1;
}

int valid_phone(const char *s)
{
    size_t i;
    if (!s || strlen(s) != 10)
    {
        return 0;
    }
    for (i = 0; i < 10; i++)
    {
        if (!isdigit((unsigned char)s[i]))
        {
            return 0;
        }
    }
    return 1;
}

int valid_password(const char *s)
{
    size_t i;
    int a = 0;
    int d = 0;
    if (!s || strlen(s) < 8 || strlen(s) >= 64 || strchr(s, '|'))
    {
        return 0;
    }
    for (i = 0; s[i]; i++)
    {
        a |= isalpha((unsigned char)s[i]) != 0;
        d |= isdigit((unsigned char)s[i]) != 0;
    }
    return a && d;
}

int parse_positive_i64(const char *s, int64_t *out)
{
    char *e;
    long long v;
    if (!s || !*s || !out)
    {
        return 0;
    }
    errno = 0;
    v = strtoll(s, &e, 10);
    if (errno || e == s || *e || v <= 0)
    {
        return 0;
    }
    *out = (int64_t)v;
    return 1;
}

int parse_positive_int(const char *s, int *out)
{
    int64_t v;
    if (!parse_positive_i64(s, &v) || v > 2147483647)
    {
        return 0;
    }
    *out = (int)v;
    return 1;
}

int valid_field(const char *s, size_t cap)
{
    size_t n;
    size_t i;
    if (!s)
    {
        return 0;
    }
    n = strlen(s);
    if (!n || n >= cap)
    {
        return 0;
    }
    for (i = 0; i < n; i++)
    {
        if (s[i] == '|' || s[i] == '\n' || s[i] == '\r')
        {
            return 0;
        }
    }
    return 1;
}

/* Item names must be descriptive text, not numbers or punctuation alone. */
int valid_item_name(const char *s)
{
    size_t i;
    size_t length;
    int has_letter = 0;

    if (!s)
    {
        return 0;
    }
    length = strlen(s);
    if (length < 3U || length >= MAX_NAME ||
        !isalnum((unsigned char)s[0]) ||
        !(isalnum((unsigned char)s[length - 1U]) || s[length - 1U] == ')' ||
          s[length - 1U] == '.'))
    {
        return 0;
    }
    for (i = 0; i < length; ++i)
    {
        unsigned char ch = (unsigned char)s[i];
        if (isalpha(ch))
        {
            has_letter = 1;
        }
        else if (!(isdigit(ch) || ch == ' ' || ch == '-' || ch == '\'' ||
                   ch == '(' || ch == ')' || ch == '&' || ch == '.'))
        {
            return 0;
        }
    }
    return has_letter && valid_field(s, MAX_NAME);
}

int valid_item_category(const char *s)
{
    static const char *const categories[] = {
        "Sports", "Clothing", "War Artifacts", "Electronics",
        "Collectibles", "Home & Living", "Books", "Other"
    };
    size_t i;

    if (!s)
    {
        return 0;
    }
    for (i = 0; i < sizeof(categories) / sizeof(categories[0]); ++i)
    {
        if (strcmp(s, categories[i]) == 0)
        {
            return 1;
        }
    }
    return 0;
}

int valid_item_description(const char *s)
{
    size_t i;
    size_t length;
    int has_alphanumeric = 0;

    if (!s)
    {
        return 0;
    }
    length = strlen(s);
    if (length < 20U || length >= MAX_DESC || !valid_field(s, MAX_DESC))
    {
        return 0;
    }
    for (i = 0; i < length; ++i)
    {
        if (isalnum((unsigned char)s[i]))
        {
            has_alphanumeric = 1;
            break;
        }
    }
    return has_alphanumeric;
}

/* Whole-rupee values: ASCII digits only, strictly positive, overflow-safe. */
int parse_positive_amount(const char *s, int64_t *out)
{
    size_t i;
    if (!s || !*s || !out)
    {
        return 0;
    }
    for (i = 0; s[i] != '\0'; ++i)
    {
        if (!isdigit((unsigned char)s[i]))
        {
            return 0;
        }
    }
    return parse_positive_i64(s, out);
}

const char *status_name(AuctionStatus s)
{
    switch (s)
    {
    case AUCTION_SCHEDULED:
        return "SCHEDULED";
    case AUCTION_LIVE:
        return "LIVE";
    case AUCTION_GRACE:
        return "GRACE_PERIOD";
    case AUCTION_SOLD:
        return "SOLD";
    case AUCTION_UNSOLD:
        return "UNSOLD";
    case AUCTION_CANCELLED:
        return "CANCELLED";
    case AUCTION_ARCHIVED:
        return "ARCHIVED";
    case AUCTION_DRAFT:
        return "NOT_SCHEDULED";
    default:
        return "UNKNOWN";
    }
}
