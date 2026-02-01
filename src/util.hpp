#pragma once
#include <stddef.h>
#include <stdint.h>

#include <vita2d.h>

#ifdef __cplusplus
extern "C" {
#endif

int util_file_exists(const char *path);

// Cria diretório (um nível). Retorna 0 se ok/existe.
int util_mkdir(const char *path);

// Cria diretórios recursivamente (ex: "ux0:data/vitaflix/posters/movies").
int util_mkdirs(const char *path);

// Fonte padrão (cache)
vita2d_pgf *util_get_font(void);

// Draw com printf
void util_font_draw(int x, int y, float scale, uint32_t color, const char *fmt, ...);

// Carrega PNG/JPG automaticamente (pela extensão). Retorna NULL em erro.
vita2d_texture *util_load_texture_auto(const char *path);

#ifdef __cplusplus
}
#endif
