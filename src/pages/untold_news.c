#include "pages/untold_news.h"

#include <string.h>

#include "spisor/allocation.h"

void untold_news_free(untold_news *news) {
    if (news != NULL) {
        spisor_memory_release(news->text);
        spisor_memory_release(news->plugin);
        cJSON_Delete(news->run);
        cJSON_Delete(news->kept);
        spisor_memory_release(news);
    }
}

untold_news *untold_news_new(char *text, sheet_role role, const char *plugin) {
    untold_news *news = text == NULL ? NULL : spisor_memory_allocate(sizeof *news);
    if (news == NULL) {
        spisor_memory_release(text);
        return NULL;
    }
    *news = (untold_news){.text = text, .role = role};
    news->plugin = plugin == NULL ? NULL : spisor_memory_duplicate_text(plugin);
    if (plugin != NULL && news->plugin == NULL) {
        untold_news_free(news);
        return NULL;
    }
    return news;
}

static int is_same(const untold_news *one, const untold_news *other) {
    return one->plugin != NULL && other->plugin != NULL && strcmp(one->plugin, other->plugin) == 0 &&
           strcmp(one->text, other->text) == 0;
}

static void take_out(untold_news **at) {
    untold_news *news = *at;
    *at = news->next;
    untold_news_free(news);
}

void untold_news_add(untold_news **first, untold_news *news) {
    untold_news **at = first;
    while (*at != NULL) {
        if (is_same(*at, news)) {
            take_out(at);
        } else {
            at = &(*at)->next;
        }
    }
    *at = news;
}

void untold_news_drop_told(untold_news **first) {
    untold_news **at = first;
    while (*at != NULL) {
        if ((*at)->is_told) {
            take_out(at);
        } else {
            at = &(*at)->next;
        }
    }
}
