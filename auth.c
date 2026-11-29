#define _POSIX_C_SOURCE 200809L

/*
 * File: auth.c
 * Purpose: Admin and bidder authentication, registration, and password hashing.
 */
#include "server.h"
#include <openssl/evp.h>
#include <openssl/crypto.h>
#include <openssl/rand.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static int make_hash(const char *pw, char *out, size_t cap)
{
    unsigned char salt[16];
    unsigned char hash[32];
    char sh[33];
    char hh[65];
    int i;
    if (RAND_bytes(salt, sizeof(salt)) != 1 || PKCS5_PBKDF2_HMAC(pw,
                                                                 (int)strlen(pw),
                                                                 salt,
                                                                 sizeof(salt),
                                                                 210000,
                                                                 EVP_sha256(),
                                                                 sizeof(hash),
                                                                 hash) != 1)
    {
        return -1;
    }
    for (i = 0; i < 16; i++)
    {
        snprintf(sh + i * 2, 3, "%02x", salt[i]);
    }
    for (i = 0; i < 32; i++)
    {
        snprintf(hh + i * 2, 3, "%02x", hash[i]);
    }
    return snprintf(out, cap, "pbkdf2-sha256$210000$%s$%s", sh, hh) >= (int)cap ? -1
                                                                                : 0;
}

static int verify_hash(const char *pw, const char *stored)
{
    char salt_hex[33];
    char hash_hex[65];
    char alg[32];
    int iter;
    int i;
    unsigned char salt[16];
    unsigned char hash[32];
    unsigned char expected[32];
    if (sscanf(stored, "%31[^$]$%d$%32[^$]$%64s", alg, &iter, salt_hex, hash_hex) !=
            4 ||
        strcmp(alg, "pbkdf2-sha256") || iter < 100000 || iter > 1000000)
    {
        return 0;
    }
    for (i = 0; i < 16; i++)
    {
        unsigned int v;
        if (sscanf(salt_hex + i * 2, "%2x", &v) != 1)
        {
            return 0;
        }
        salt[i] = (unsigned char)v;
    }
    for (i = 0; i < 32; i++)
    {
        unsigned int v;
        if (sscanf(hash_hex + i * 2, "%2x", &v) != 1)
        {
            return 0;
        }
        expected[i] = (unsigned char)v;
    }
    if (PKCS5_PBKDF2_HMAC(pw,
                          (int)strlen(pw),
                          salt,
                          sizeof(salt),
                          iter,
                          EVP_sha256(),
                          sizeof(hash),
                          hash) != 1)
    {
        return 0;
    }
    return CRYPTO_memcmp(hash, expected, sizeof(hash)) == 0;
}


int auth_admin_initialize(void)
{
    const char *username;
    const char *password;

    if (g_server.admin_username[0] != '\0' &&
        g_server.admin_password_hash[0] != '\0')
    {
        return 0;
    }

    username = getenv("AUCTION_ADMIN_USER");
    password = getenv("AUCTION_ADMIN_PASSWORD");

    if (username == NULL || *username == '\0')
    {
        username = "admin";
    }
    if (password == NULL || *password == '\0')
    {
        password = "ChangeMe123!";
    }

    if (!valid_username(username) || !valid_password(password))
    {
        return -1;
    }

    snprintf(g_server.admin_username,
             sizeof(g_server.admin_username),
             "%s",
             username);

    if (make_hash(password,
                  g_server.admin_password_hash,
                  sizeof(g_server.admin_password_hash)) < 0)
    {
        g_server.admin_username[0] = '\0';
        return -1;
    }

    if (storage_save_all() < 0)
    {
        g_server.admin_username[0] = '\0';
        g_server.admin_password_hash[0] = '\0';
        return -1;
    }

    app_log("ADMIN_CREDENTIALS_INITIALIZED");
    return 0;
}

int auth_admin_profile(Client *c)
{
    if (c == NULL || c->role != 1)
    {
        sendf(c, "ERR|ADMIN_REQUIRED");
        return 1;
    }

    sendf(c, "ADMIN_PROFILE|%s", g_server.admin_username);
    return 1;
}

int auth_admin_change_username(Client *c, char **t)
{
    char old_username[MAX_NAME];

    if (c == NULL || c->role != 1 || t[1] == NULL || t[2] == NULL)
    {
        sendf(c, "ERR|ADMIN_REQUIRED");
        return 1;
    }

    if (!verify_hash(t[1], g_server.admin_password_hash))
    {
        sendf(c, "ERR|CURRENT_PASSWORD_INCORRECT");
        return 1;
    }

    if (!valid_username(t[2]) ||
        strcmp(t[2], g_server.admin_username) == 0)
    {
        sendf(c, "ERR|NEW_USERNAME_INVALID_OR_UNCHANGED");
        return 1;
    }

    snprintf(old_username, sizeof(old_username), "%s", g_server.admin_username);
    snprintf(g_server.admin_username,
             sizeof(g_server.admin_username),
             "%s",
             t[2]);

    if (storage_save_all() < 0)
    {
        snprintf(g_server.admin_username,
                 sizeof(g_server.admin_username),
                 "%s",
                 old_username);
        sendf(c, "ERR|PERSISTENCE_FAILURE");
        return 1;
    }

    app_log("ADMIN_USERNAME_CHANGED");
    sendf(c, "OK|ADMIN_USERNAME_CHANGED|%s", g_server.admin_username);
    return 1;
}

int auth_register(Client *c, char **t)
{
    char *u = t[1];
    char *p = t[2];
    char *e = t[3];
    char *ph = t[4];
    int i;
    Bidder *b;
    if (!u || !p || !e || !ph || !valid_username(u) || !valid_password(p) ||
        !valid_email(e) || !valid_phone(ph))
    {
        sendf(c, "ERR|INVALID_REGISTRATION");
        return 1;
    }
    if (g_server.user_count >= MAX_USERS)
    {
        sendf(c, "ERR|USER_CAPACITY");
        return 1;
    }
    for (i = 0; i < g_server.user_count; i++)
    {
        if (!strcmp(g_server.users[i].username, u) ||
            !strcmp(g_server.users[i].email, e) || !strcmp(g_server.users[i].phone, ph))
        {
            sendf(c, "ERR|USERNAME_EMAIL_OR_PHONE_EXISTS");
            return 1;
        }
    }
    b = &g_server.users[g_server.user_count];
    memset(b, 0, sizeof(*b));
    b->id = g_server.next_user_id++;
    snprintf(b->username, sizeof(b->username), "%s", u);
    snprintf(b->email, sizeof(b->email), "%s", e);
    snprintf(b->phone, sizeof(b->phone), "%s", ph);
    if (make_hash(p, b->password_hash, sizeof(b->password_hash)) < 0)
    {
        sendf(c, "ERR|PASSWORD_HASH_FAILURE");
        return 1;
    }
    g_server.user_count++;
    if (storage_save_all() < 0)
    {
        g_server.user_count--;
        sendf(c, "ERR|PERSISTENCE_FAILURE");
        return 1;
    }
    /* Registration creates the account but does not authenticate the connection.
     * The bidder must return to the welcome screen and log in explicitly. */
    app_log("BIDDER_REGISTERED id=%d", b->id);
    sendf(c, "OK|REGISTERED|%d", b->id);
    return 1;
}

int auth_login(Client *c, char **t)
{
    char *role = t[1];
    char *u = t[2];
    char *p = t[3];
    int i;
    if (!role || !u || !p)
    {
        sendf(c, "ERR|LOGIN_FIELDS_REQUIRED");
        return 1;
    }
    if (!strcmp(role, "ADMIN"))
    {
        if (!strcmp(u, g_server.admin_username) &&
            verify_hash(p, g_server.admin_password_hash))
        {
            c->role = 1;
            c->user_id = 1;
            app_log("ADMIN_LOGIN");
            sendf(c, "OK|ADMIN");
        }
        else
        {
            sendf(c, "ERR|INVALID_CREDENTIALS");
        }
        return 1;
    }
    if (strcmp(role, "BIDDER"))
    {
        sendf(c, "ERR|INVALID_ROLE");
        return 1;
    }
    for (i = 0; i < g_server.user_count; i++)
    {
        if (!strcmp(g_server.users[i].username, u))
        {
            if (verify_hash(p, g_server.users[i].password_hash))
            {
                c->role = 2;
                c->user_id = g_server.users[i].id;
                app_log("BIDDER_LOGIN id=%d", c->user_id);
                sendf(c, "OK|BIDDER|%d", c->user_id);
                notify_bidder_connection(c->user_id, 1);
            }
            else
            {
                sendf(c, "ERR|INVALID_CREDENTIALS");
            }
            return 1;
        }
    }
    sendf(c, "ERR|INVALID_CREDENTIALS");
    return 1;
}

int auth_change_password(Client *c, char **t)
{
    int i;
    char new_hash[HASH_SIZE];
    if (!c || (c->role != 1 && c->role != 2) || !t[1] || !t[2])
    {
        sendf(c, "ERR|AUTHENTICATION_REQUIRED");
        return 1;
    }
    if (c->role == 1)
    {
        if (!verify_hash(t[1], g_server.admin_password_hash))
        {
            sendf(c, "ERR|CURRENT_PASSWORD_INCORRECT");
            return 1;
        }
        if (!valid_password(t[2]) || strcmp(t[1], t[2]) == 0)
        {
            sendf(c, "ERR|NEW_PASSWORD_INVALID_OR_UNCHANGED");
            return 1;
        }
        if (make_hash(t[2], new_hash, sizeof(new_hash)) < 0)
        {
            sendf(c, "ERR|PASSWORD_HASH_FAILURE");
            return 1;
        }
        {
            char old_hash[HASH_SIZE];
            memcpy(old_hash, g_server.admin_password_hash, sizeof(old_hash));
            memcpy(g_server.admin_password_hash, new_hash, sizeof(new_hash));
            if (storage_save_all() < 0)
            {
                memcpy(g_server.admin_password_hash, old_hash, sizeof(old_hash));
                sendf(c, "ERR|PERSISTENCE_FAILURE");
                return 1;
            }
        }
        app_log("ADMIN_PASSWORD_CHANGED");
        sendf(c, "OK|PASSWORD_CHANGED");
        return 1;
    }
    for (i = 0; i < g_server.user_count; ++i)
    {
        Bidder *b = &g_server.users[i];
        if (b->id == c->user_id)
        {
            if (!verify_hash(t[1], b->password_hash))
            {
                sendf(c, "ERR|CURRENT_PASSWORD_INCORRECT");
                return 1;
            }
            if (!valid_password(t[2]) || strcmp(t[1], t[2]) == 0)
            {
                sendf(c, "ERR|NEW_PASSWORD_INVALID_OR_UNCHANGED");
                return 1;
            }
            if (make_hash(t[2], new_hash, sizeof(new_hash)) < 0)
            {
                sendf(c, "ERR|PASSWORD_HASH_FAILURE");
                return 1;
            }
            {
                char old_hash[HASH_SIZE];
                memcpy(old_hash, b->password_hash, sizeof(old_hash));
                memcpy(b->password_hash, new_hash, sizeof(b->password_hash));
                if (storage_save_all() < 0)
                {
                    memcpy(b->password_hash, old_hash, sizeof(old_hash));
                    sendf(c, "ERR|PERSISTENCE_FAILURE");
                    return 1;
                }
            }
            app_log("BIDDER_PASSWORD_CHANGED id=%d", c->user_id);
            sendf(c, "OK|PASSWORD_CHANGED");
            return 1;
        }
    }
    sendf(c, "ERR|USER_NOT_FOUND");
    return 1;
}

int auth_profile(Client *c)
{
    int i;
    if (!c || c->role != 2)
    {
        sendf(c, "ERR|AUTHENTICATION_REQUIRED");
        return 1;
    }
    for (i = 0; i < g_server.user_count; ++i)
    {
        const Bidder *b = &g_server.users[i];
        if (b->id == c->user_id)
        {
            sendf(c, "PROFILE|%d|%s|%s|%s", b->id, b->username, b->email, b->phone);
            return 1;
        }
    }
    sendf(c, "ERR|USER_NOT_FOUND");
    return 1;
}
