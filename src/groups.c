#include "groups.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "aid.h"
#include "util.h"

void gid_list_init(gid_list_t *list) {
    list->items = NULL;
    list->count = 0;
    list->cap = 0;
}

void gid_list_free(gid_list_t *list) {
    free(list->items);
    gid_list_init(list);
}

static void gid_list_reserve(gid_list_t *list, size_t need) {
    if (need <= list->cap) {
        return;
    }
    size_t cap = list->cap ? list->cap : 8;
    while (cap < need) {
        cap *= 2;
    }
    list->items = xrealloc(list->items, cap * sizeof(*list->items));
    list->cap = cap;
}

int gid_list_push(gid_list_t *list, gid_t gid) {
    gid_list_reserve(list, list->count + 1);
    list->items[list->count++] = gid;
    return 0;
}

int gid_list_contains(const gid_list_t *list, gid_t gid) {
    for (size_t i = 0; i < list->count; i++) {
        if (list->items[i] == gid) {
            return 1;
        }
    }
    return 0;
}

int gid_list_push_unique(gid_list_t *list, gid_t gid) {
    if (gid_list_contains(list, gid)) {
        return 0;
    }
    return gid_list_push(list, gid);
}

static int is_group_name(const char *s, size_t len) {
    if (len == 0) {
        return 0;
    }
    unsigned char c = (unsigned char)s[0];
    if (!(isalpha(c) || c == '_')) {
        return 0;
    }
    for (size_t i = 1; i < len; i++) {
        c = (unsigned char)s[i];
        if (!(isalnum(c) || c == '_')) {
            return 0;
        }
    }
    return 1;
}

static int is_all_digits(const char *s, size_t len) {
    if (len == 0) {
        return 0;
    }
    for (size_t i = 0; i < len; i++) {
        if (s[i] < '0' || s[i] > '9') {
            return 0;
        }
    }
    return 1;
}

/* Iterates comma-separated tokens, rejecting empty tokens. */
static int next_token(const char **cursor, const char **tok, size_t *len) {
    const char *p = *cursor;
    if (!p || *p == '\0') {
        return 0;
    }
    if (*p == ',') {
        return -1;
    }
    const char *comma = strchr(p, ',');
    size_t n = comma ? (size_t)(comma - p) : strlen(p);
    if (n == 0) {
        return -1;
    }
    *tok = p;
    *len = n;
    if (!comma) {
        *cursor = p + n;
        return 1;
    }
    *cursor = comma + 1;
    if (**cursor == '\0') {
        return -1; /* trailing comma */
    }
    return 1;
}

int groups_spec_validate(const char *spec, char **err) {
    if (spec == NULL) {
        return GROUPS_OK;
    }
    if (spec[0] == '\0') {
        set_error(err, "--groups requires a non-empty value");
        return GROUPS_ERR_SYNTAX;
    }
    const char *cursor = spec;
    const char *tok = NULL;
    size_t len = 0;
    int r;
    while ((r = next_token(&cursor, &tok, &len)) == 1) {
        if (is_all_digits(tok, len)) {
            char *tmp = xmalloc(len + 1);
            memcpy(tmp, tok, len);
            tmp[len] = '\0';
            uint32_t gid = 0;
            if (parse_decimal_u32(tmp, &gid) != 0) {
                set_error(err, "GID out of range: %s", tmp);
                free(tmp);
                return GROUPS_ERR_SYNTAX;
            }
            free(tmp);
            continue;
        }
        if (!is_group_name(tok, len)) {
            char *tmp = xmalloc(len + 1);
            memcpy(tmp, tok, len);
            tmp[len] = '\0';
            set_error(err, "invalid --groups token: %s", tmp);
            free(tmp);
            return GROUPS_ERR_SYNTAX;
        }
    }
    if (r < 0) {
        set_error(err, "invalid --groups list: empty element or trailing comma");
        return GROUPS_ERR_SYNTAX;
    }
    return GROUPS_OK;
}

int groups_spec_resolve(const char *spec, gid_list_t *out, char **err) {
    gid_list_init(out);
    if (spec == NULL) {
        return GROUPS_OK;
    }
    int vr = groups_spec_validate(spec, err);
    if (vr != GROUPS_OK) {
        return vr;
    }
    const char *cursor = spec;
    const char *tok = NULL;
    size_t len = 0;
    int r;
    while ((r = next_token(&cursor, &tok, &len)) == 1) {
        char *tmp = xmalloc(len + 1);
        memcpy(tmp, tok, len);
        tmp[len] = '\0';
        if (is_all_digits(tok, len)) {
            uint32_t gid = 0;
            if (parse_decimal_u32(tmp, &gid) != 0) {
                set_error(err, "GID out of range: %s", tmp);
                free(tmp);
                gid_list_free(out);
                return GROUPS_ERR_SYNTAX;
            }
            gid_list_push(out, (gid_t)gid);
        } else {
            uint32_t gid = 0;
            if (aid_lookup_gid(tmp, &gid) != 0) {
                set_error(err, "unknown group name: %s", tmp);
                free(tmp);
                gid_list_free(out);
                return GROUPS_ERR_UNKNOWN;
            }
            gid_list_push(out, (gid_t)gid);
        }
        free(tmp);
    }
    if (r < 0) {
        set_error(err, "invalid --groups list: empty element or trailing comma");
        gid_list_free(out);
        return GROUPS_ERR_SYNTAX;
    }
    return GROUPS_OK;
}
