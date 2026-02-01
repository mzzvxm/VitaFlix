#pragma once

// Valores padrão (caso não exista arquivo de config)
#define DEFAULT_TMDB_KEY     "DEFAULT_TMDB_KEY HERE"
#define DEFAULT_TMDB_LANG    "pt-BR"
#define DEFAULT_BACKEND_URL  "https://link-to-our-backend.com"

#define APP_DATA_DIR   "ux0:data/vitaflix"
#define CONFIG_FILE    "ux0:data/vitaflix/config.bin"
#define CACHE_DIR      "ux0:data/vitaflix/cache"
#define POSTER_DIR     "ux0:data/vitaflix/cache/posters"

typedef struct {
    char tmdb_key[64];
    char tmdb_lang[16];
    char backend_url[128];
} AppConfig;

// Instância global acessível por todo o app
extern AppConfig g_config;

// Funções para carregar/salvar
void config_load(void);
void config_save(void);
