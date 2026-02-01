#include "tmdb.hpp"
#include "net.hpp"
#include "app_config.hpp"
#include <cjson/cJSON.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <curl/curl.h> // Para curl_easy_escape

static const char *type_query(TmdbType type) { return (type == TMDB_TYPE_TV) ? "serie" : "movie"; }

static int parse_list(const char *json, TmdbList *out, char *err, size_t err_sz) {
    memset(out, 0, sizeof(*out));
    cJSON *root = cJSON_Parse(json);
    if (!root) { snprintf(err, err_sz, "JSON inválido"); return -1; }

    cJSON *results = cJSON_GetObjectItem(root, "results");
    if (!cJSON_IsArray(results)) {
        cJSON_Delete(root);
        return 0;
    }

    int n = cJSON_GetArraySize(results);
    out->items = (TmdbItem*)calloc((size_t)n, sizeof(TmdbItem));
    out->count = 0;
    out->page = 1;
    out->total_pages = 50; 

    for (int i = 0; i < n; i++) {
        cJSON *it = cJSON_GetArrayItem(results, i);
        if (!cJSON_IsObject(it)) continue;

        TmdbItem *dst = &out->items[out->count];
        
        cJSON *id = cJSON_GetObjectItem(it, "id");
        if (cJSON_IsNumber(id)) dst->id = id->valueint;

        cJSON *title = cJSON_GetObjectItem(it, "title"); // Filmes usam 'title', series 'name', backend padroniza?
        if (!cJSON_IsString(title)) title = cJSON_GetObjectItem(it, "name"); // Fallback
        
        if (cJSON_IsString(title)) strncpy(dst->title, title->valuestring, sizeof(dst->title)-1);
        else strcpy(dst->title, "Sem Título");

        cJSON *poster = cJSON_GetObjectItem(it, "poster_path");
        if (cJSON_IsString(poster)) strncpy(dst->poster_path, poster->valuestring, sizeof(dst->poster_path)-1);

        cJSON *vote = cJSON_GetObjectItem(it, "vote_average");
        if (cJSON_IsNumber(vote)) dst->vote = (float)vote->valuedouble;

        cJSON *date = cJSON_GetObjectItem(it, "date"); // Backend deve retornar date ou first_air_date
        if (!cJSON_IsString(date)) date = cJSON_GetObjectItem(it, "first_air_date");
        if (!cJSON_IsString(date)) date = cJSON_GetObjectItem(it, "release_date");

        if (cJSON_IsString(date)) strncpy(dst->date, date->valuestring, sizeof(dst->date)-1);

        cJSON *ov = cJSON_GetObjectItem(it, "overview");
        if (cJSON_IsString(ov)) strncpy(dst->overview, ov->valuestring, sizeof(dst->overview)-1);

        out->count++;
    }

    cJSON_Delete(root);
    return 0;
}

int tmdb_fetch_popular(TmdbType type, int page, TmdbList *out, char *err, size_t err_sz) {
    char url[512];
    snprintf(url, sizeof(url), "%s/api/content?type=%s&page=%d&language=%s&api_key=%s", 
             g_config.backend_url, type_query(type), page, g_config.tmdb_lang, g_config.tmdb_key);

    printf("[VitaFlix] GET %s\n", url);

    uint8_t *buf = NULL;
    size_t sz = 0;
    if (http_get_to_mem(url, (char**)&buf, &sz, err, err_sz) < 0) return -1;

    int r = parse_list((const char*)buf, out, err, err_sz);
    free(buf);
    
    out->page = page;
    return r;
}

// Implementação da busca
int tmdb_search(TmdbType type, const char *query, int page, TmdbList *out, char *err, size_t err_sz) {
    char url[512];
    
    // Precisamos de um objeto CURL temporário apenas para escapar a string da busca
    CURL *curl = curl_easy_init();
    char *escaped = curl_easy_escape(curl, query, 0);
    
    // Backend endpoint de busca: /api/search?query=Batman&type=movie&page=1
    snprintf(url, sizeof(url), "%s/api/search?query=%s&type=%s&page=%d&language=%s&api_key=%s", 
            g_config.backend_url, escaped, type_query(type), page, g_config.tmdb_lang, g_config.tmdb_key);
    
    curl_free(escaped);
    curl_easy_cleanup(curl);

    printf("[VitaFlix] SEARCH %s\n", url);

    uint8_t *buf = NULL;
    size_t sz = 0;
    if (http_get_to_mem(url, (char**)&buf, &sz, err, err_sz) < 0) return -1;

    int r = parse_list((const char*)buf, out, err, err_sz);
    free(buf);
    
    out->page = page;
    return r;
}

void tmdb_list_free(TmdbList *list) {
    if (list->items) free(list->items);
    memset(list, 0, sizeof(*list));
}

void tmdb_build_poster_url(const char *poster_path, char *out, size_t out_sz, const char *size) {
    if (!poster_path || !poster_path[0]) { out[0] = '\0'; return; }
    
    if (strncmp(poster_path, "http", 4) == 0) {
        strncpy(out, poster_path, out_sz - 1);
    } else {
        if (!size || !size[0]) size = "w342";
        snprintf(out, out_sz, "https://image.tmdb.org/t/p/%s%s", size, poster_path);
    }
}