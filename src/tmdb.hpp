#pragma once
#include <stddef.h>

typedef enum {
    TMDB_TYPE_MOVIE = 0,
    TMDB_TYPE_TV    = 1,
} TmdbType;

typedef struct {
    int id;
    float vote;
    char title[128];
    char date[16];
    char poster_path[128];
    char overview[512];
} TmdbItem;

typedef struct {
    TmdbItem *items;
    int count;
    int page;
    int total_pages;
} TmdbList;

int tmdb_fetch_popular(TmdbType type, int page, TmdbList *out, char *err, size_t err_sz);
int tmdb_search(TmdbType type, const char *query_urlencoded, int page, TmdbList *out, char *err, size_t err_sz);

void tmdb_list_free(TmdbList *list);

void tmdb_build_poster_url(const char *poster_path, char *out, size_t out_sz, const char *size);
