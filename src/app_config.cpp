#include "app_config.hpp"
#include <stdio.h>
#include <string.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>

AppConfig g_config;

void config_load(void) {
    // 1. Aplica padrões primeiro
    strncpy(g_config.tmdb_key, DEFAULT_TMDB_KEY, sizeof(g_config.tmdb_key));
    strncpy(g_config.tmdb_lang, DEFAULT_TMDB_LANG, sizeof(g_config.tmdb_lang));
    strncpy(g_config.backend_url, DEFAULT_BACKEND_URL, sizeof(g_config.backend_url));

    // 2. Tenta ler do arquivo
    SceUID fd = sceIoOpen(CONFIG_FILE, SCE_O_RDONLY, 0);
    if (fd >= 0) {
        sceIoRead(fd, &g_config, sizeof(AppConfig));
        sceIoClose(fd);
    }
}

void config_save(void) {
    // Garante que a pasta existe
    sceIoMkdir(APP_DATA_DIR, 0777);

    SceUID fd = sceIoOpen(CONFIG_FILE, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd >= 0) {
        sceIoWrite(fd, &g_config, sizeof(AppConfig));
        sceIoClose(fd);
    }
}
