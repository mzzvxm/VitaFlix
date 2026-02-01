#include "provider.hpp"
#include "app_config.hpp"
#include "net.hpp"
#include <cjson/cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Função auxiliar de demonstração (caso falhe ou sem backend)
static const char *demo_url(void) {
    return "http://clips.vorwaerts-gmbh.de/big_buck_bunny.mp4";
}

int provider_get_stream_url(TmdbType type, int tmdb_id, char *out, size_t out_sz, char *err, size_t err_sz) {
    if (!out || out_sz == 0) return -1;
    out[0] = '\0';

    // Se não tiver backend configurado, usa demo
    if (g_config.backend_url[0] == '\0') {
        strncpy(out, demo_url(), out_sz - 1);
        return 0;
    }

    // CORREÇÃO: Definindo a variável 't' que estava faltando
    const char *t = (type == TMDB_TYPE_TV) ? "serie" : "movie";

    char url[512];
    snprintf(url, sizeof(url), "%s/api/play?type=%s&id=%d", 
             g_config.backend_url, t, tmdb_id);

    // Faz o GET no seu servidor
    uint8_t *buf = NULL;
    size_t sz = 0;
    
    if (http_get_to_mem(url, (char**)&buf, &sz, err, err_sz) < 0) {
        return -1;
    }

    // Processa o JSON retornado { "url": "https://superflix..." }
    cJSON *root = cJSON_Parse((const char*)buf);
    free(buf); // Libera memória do download

    if (!root) { 
        if (err && err_sz) snprintf(err, err_sz, "JSON invalido do backend"); 
        return -1; 
    }

    cJSON *u = cJSON_GetObjectItem(root, "url");
    if (!cJSON_IsString(u) || !u->valuestring || !u->valuestring[0]) {
        cJSON_Delete(root);
        if (err && err_sz) snprintf(err, err_sz, "Backend nao retornou URL valida");
        return -1;
    }

    // Copia a URL final para a saída
    strncpy(out, u->valuestring, out_sz - 1);
    
    cJSON_Delete(root);
    return 0;
}