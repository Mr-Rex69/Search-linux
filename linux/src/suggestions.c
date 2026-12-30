#include "suggestions.h"
#include "address.h"
#include <string.h>

static void pick_free(gpointer data) {
    SearchPick *pick = data;
    g_free(pick->uri);
    g_free(pick->title);
    g_free(pick->group);
    g_free(pick);
}

Suggestions *suggestions_new(const char *text, gboolean private_tab, gboolean tabs_only) {
    Suggestions *matches = g_new0(Suggestions, 1);
    matches->items = g_ptr_array_new_with_free_func(pick_free);
    g_autofree char *folded = g_utf8_casefold(text ? text : "", -1);
    matches->words = g_strsplit_set(g_strstrip(folded), " \t", -1);
    matches->private_tab = private_tab;
    matches->tabs_only = tabs_only;
    return matches;
}

void suggestions_free(Suggestions *matches) {
    if (!matches) return;
    g_ptr_array_unref(matches->items);
    g_strfreev(matches->words);
    g_free(matches);
}

static void add_pick(Suggestions *matches, PickSource source, const char *title,
                     const char *uri, const char *group, int id, guint64 recency) {
    if (!uri || !*uri) return;
    guint score = 0;
    if (matches->words[0]) {
        g_autofree char *text = g_strconcat(title ? title : "", " ", uri, " ",
                                           group ? group : "", NULL);
        g_autofree char *folded = g_utf8_casefold(text, -1);
        for (int i = 0; matches->words[i]; i++)
            if (!strstr(folded, matches->words[i])) return;
        const char *word = matches->words[0];
        g_autofree char *site = address_site(uri);
        if (site && !g_ascii_strncasecmp(site, word, strlen(word))) score = 2;
        else if (g_str_has_prefix(folded, word)) score = 1;
    }
    SearchPick *pick = g_new0(SearchPick, 1);
    pick->source = source;
    pick->uri = g_strdup(uri);
    pick->title = g_strdup(title && *title ? title : uri);
    pick->group = g_strdup(group);
    pick->tab_id = id;
    pick->recency = recency;
    pick->score = score;
    g_ptr_array_add(matches->items, pick);
}

void suggestions_add_tab(Suggestions *matches, int id, const char *title,
                         const char *uri, const char *group, gboolean private_tab,
                         guint64 recency) {
    if (matches->private_tab != private_tab) return;
    if (!matches->tabs_only && (!matches->words[0] || g_strcmp0(uri, "about:blank") == 0)) return;
    add_pick(matches, PICK_TAB, title, uri, group, id, recency);
}

void suggestions_add_engine(Suggestions *matches, const char *query, const char *engine) {
    if (matches->private_tab || matches->tabs_only || !query || !*query) return;
    /* An answer is always a search term, even if the provider sends a URL. */
    g_autofree char *url = address_search(query, engine);
    if (!url) return;
    for (guint i = 0; i < matches->items->len; i++) {
        SearchPick *other = g_ptr_array_index(matches->items, i);
        if (g_strcmp0(other->uri, url) == 0) return;
    }
    SearchPick *pick = g_new0(SearchPick, 1);
    pick->source = PICK_ENGINE;
    pick->uri = g_steal_pointer(&url);
    pick->title = g_strdup(query);
    g_ptr_array_add(matches->items, pick);
}

static void add_saved(Suggestions *matches, GKeyFile *state, const char *group,
                      PickSource source) {
    gsize n = 0, m = 0;
    g_auto(GStrv) urls = g_key_file_get_string_list(state, group, "items", &n, NULL);
    g_auto(GStrv) titles = g_key_file_get_string_list(state, group, "titles", &m, NULL);
    for (gsize i = 0; i < n; i++) {
        if (address_is_web(urls[i]))
            add_pick(matches, source, i < m ? titles[i] : NULL, urls[i], NULL, 0, n - i);
    }
}

static gint compare_picks(gconstpointer a, gconstpointer b) {
    const SearchPick *x = *(SearchPick *const *)a, *y = *(SearchPick *const *)b;
    if (x->score != y->score) return x->score > y->score ? -1 : 1;
    if (x->source != y->source) return x->source < y->source ? -1 : 1;
    if (x->recency != y->recency) return x->recency > y->recency ? -1 : 1;
    return 0;
}

void suggestions_finish(Suggestions *matches, GKeyFile *state) {
    if (!matches->tabs_only && !matches->private_tab && matches->words[0] &&
        !g_key_file_get_boolean(state, "settings", "hide-saved", NULL)) {
        g_auto(GStrv) groups = g_key_file_get_groups(state, NULL);
        for (int i = 0; groups[i]; i++)
            if (g_str_has_prefix(groups[i], "bookmark-folder-") || g_str_equal(groups[i], "bookmarks"))
                add_saved(matches, state, groups[i], PICK_BOOKMARK);
        add_saved(matches, state, "history", PICK_HISTORY);
    }
    g_ptr_array_sort(matches->items, compare_picks);
    if (matches->tabs_only) return; /* Two tabs with the same address remain selectable. */
    g_autoptr(GHashTable) seen = g_hash_table_new(g_str_hash, g_str_equal);
    for (guint i = 0; i < matches->items->len; ) {
        SearchPick *pick = g_ptr_array_index(matches->items, i);
        if (i == 8) {
            g_ptr_array_set_size(matches->items, i);
            break;
        }
        if (g_hash_table_contains(seen, pick->uri))
            g_ptr_array_remove_index(matches->items, i);
        else {
            g_hash_table_add(seen, pick->uri);
            i++;
        }
    }
}

/* Keep old title-less history readable. Updating a title never recreates a
 * visit that was deleted while the page was still loading. */
static void change_history(GKeyFile *state, const char *uri, const char *title) {
    if (!address_is_web(uri)) return;
    g_autoptr(GUri) parsed = g_uri_parse(uri, G_URI_FLAGS_ENCODED, NULL);
    if (!parsed || g_uri_get_userinfo(parsed)) return;
    gsize n = 0, m = 0;
    g_auto(GStrv) urls = g_key_file_get_string_list(state, "history", "items", &n, NULL);
    g_auto(GStrv) titles = g_key_file_get_string_list(state, "history", "titles", &m, NULL);
    const char *new_urls[200] = {0}, *new_titles[200] = {0};
    guint count = 0;
    gboolean found = FALSE;
    if (!title) {
        new_urls[0] = uri;
        new_titles[0] = "";
        count = 1;
    }
    for (gsize i = 0; i < n; i++) {
        const char *label = i < m ? titles[i] : "";
        if (g_str_equal(urls[i], uri)) {
            found = TRUE;
            if (!title) {
                new_titles[0] = label;
                continue;
            }
            label = title;
        }
        if (count < G_N_ELEMENTS(new_urls)) {
            new_urls[count] = urls[i];
            new_titles[count++] = label;
        }
    }
    if (title && !found) return;
    g_key_file_set_string_list(state, "history", "items", new_urls, count);
    g_key_file_set_string_list(state, "history", "titles", new_titles, count);
}

void history_visit(GKeyFile *state, const char *uri) {
    change_history(state, uri, NULL);
}

void history_set_title(GKeyFile *state, const char *uri, const char *title) {
    if (title && *title) change_history(state, uri, title);
}
