#include "util.hpp"

// Alguns ambientes do VitaSDK não expõem SCE_ERROR_ERRNO_EEXIST.
// Valor conhecido para "já existe" (EEXIST) em muitas libs homebrew.
#ifndef SCE_ERROR_ERRNO_EEXIST
#define SCE_ERROR_ERRNO_EEXIST 0x80010011
#endif

#include <stdio.h>
#include <string.h>
#include <stdarg.h>

#include <psp2/io/stat.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>

static vita2d_pgf *g_font = NULL;

int util_file_exists(const char *path) {
    if (!path) return 0;
    SceIoStat st;
    memset(&st, 0, sizeof(st));
    return (sceIoGetstat(path, &st) >= 0);
}

int util_mkdir(const char *path) {
    if (!path || !path[0]) return -1;
    int rc = sceIoMkdir(path, 0777);
    if (rc == SCE_ERROR_ERRNO_EEXIST) return 0;
    return (rc < 0) ? rc : 0;
}

int util_mkdirs(const char *path) {
    if (!path || !path[0]) return -1;

    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s", path);

    // remove trailing slash
    size_t n = strlen(tmp);
    while (n > 0 && (tmp[n-1] == '/' || tmp[n-1] == '\\')) {
        tmp[n-1] = 0; n--;
    }

    // cria progressivamente
    for (size_t i = 1; tmp[i]; i++) {
        if (tmp[i] == '/' || tmp[i] == '\\') {
            char c = tmp[i];
            tmp[i] = 0;
            util_mkdir(tmp);
            tmp[i] = c;
        }
    }

    return util_mkdir(tmp);
}

vita2d_pgf *util_get_font(void) {
    if (!g_font) g_font = vita2d_load_default_pgf();
    return g_font;
}

void util_font_draw(int x, int y, float scale, uint32_t color, const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    vita2d_pgf *f = util_get_font();
    if (!f) return;

    vita2d_pgf_draw_text(f, x, y, color, scale, buf);
}

static int ends_with(const char *s, const char *suffix) {
    if (!s || !suffix) return 0;
    size_t sl = strlen(s), su = strlen(suffix);
    if (su > sl) return 0;
    return (strcasecmp(s + sl - su, suffix) == 0);
}

vita2d_texture *util_load_texture_auto(const char *path) {
    if (!path) return NULL;

    if (ends_with(path, ".png")) {
        return vita2d_load_PNG_file(path);
    }
    if (ends_with(path, ".jpg") || ends_with(path, ".jpeg")) {
        return vita2d_load_JPEG_file(path);
    }

    // tenta PNG por padrão
    return vita2d_load_PNG_file(path);
}
