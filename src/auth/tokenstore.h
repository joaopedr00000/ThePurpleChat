#ifndef CORDLESS_AUTH_TOKENSTORE_H
#define CORDLESS_AUTH_TOKENSTORE_H

#include <stddef.h>
#include <stdbool.h>

// Password-derived authenticated vault. Without explicit unlock, no credential
// is persisted or loaded. Canceling the startup prompt is a temporary session.
bool tokenstore_exists(void);
bool tokenstore_open(const char *password, bool create);
bool tokenstore_unlocked(void);
void tokenstore_lock(void);
// Derive an account/purpose-specific 256-bit key; caller must wipe it.
bool tokenstore_account_key(const char *id,const char *purpose,unsigned char key[32]);

bool tokenstore_save(const char *token);

// Load the token into out (NUL-terminated). False if none stored.
bool tokenstore_load(char *out, size_t out_cap);

// Delete the stored token (logout).
void tokenstore_clear(void);

// Roster of known accounts (token + display info) for account switching.
// Encrypted inside the authenticated vault.
#define ACCOUNTS_MAX 8
typedef struct {
    char token[128];
    char name[64];
    char id[24];
    char avatar[40];
} account_t;

int  accounts_load(account_t *out, int max);
// Add or update (by id) an account.
bool accounts_add(const char *token, const char *name, const char *id, const char *avatar);
bool accounts_remove(const char *id);

#endif  // CORDLESS_AUTH_TOKENSTORE_H
