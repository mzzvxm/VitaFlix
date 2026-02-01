#include "osk.hpp"

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdarg.h>

#include <psp2/ime_dialog.h>
#include <psp2/common_dialog.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>

#ifndef OSK_MAX_CHARS
#define OSK_MAX_CHARS 256
#endif

static volatile OskStatus g_status = OSK_STATUS_NONE;
static char g_text_utf8[512];

static SceWChar16 g_title_u16[OSK_MAX_CHARS];
static SceWChar16 g_init_u16[OSK_MAX_CHARS];
static SceWChar16 g_out_u16[OSK_MAX_CHARS];

// ==================== DEBUG LOGGING ====================
static SceUID g_osk_log_fd = -1;

static void osk_log_init(void) {
    if (g_osk_log_fd < 0) {
        sceIoMkdir("ux0:data/vitaflix", 0777);
        g_osk_log_fd = sceIoOpen("ux0:data/vitaflix/osk_debug.log", 
                                  SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0777);
    }
}

static void osk_log(const char *fmt, ...) {
    osk_log_init();
    if (g_osk_log_fd < 0) return;
    
    char buf[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    
    char line[300];
    snprintf(line, sizeof(line), "[OSK] %s\n", buf);
    sceIoWrite(g_osk_log_fd, line, strlen(line));
}

// ==================== UTF-8 <-> UTF-16 ====================

static void to_utf16(SceWChar16 *dst, const char *src, size_t max_chars) {
    if (!dst || max_chars == 0) return;
    dst[0] = 0;
    if (!src) return;
    
    size_t i = 0;
    const uint8_t *p = (const uint8_t*)src;
    while (*p && i < max_chars - 1) {
        uint16_t ch = 0;
        if (*p < 0x80) { 
            ch = *p++; 
        }
        else if ((*p & 0xE0) == 0xC0) { 
            ch = ((*p & 0x1F) << 6) | (*(p+1) & 0x3F); 
            p+=2; 
        }
        else if ((*p & 0xF0) == 0xE0) { 
            ch = ((*p & 0x0F) << 12) | ((*(p+1) & 0x3F) << 6) | (*(p+2) & 0x3F); 
            p+=3; 
        }
        else { 
            p++; 
            continue; 
        }
        dst[i++] = (SceWChar16)ch;
    }
    dst[i] = 0;
}

static void to_utf8(char *dst, const SceWChar16 *src, size_t max_bytes) {
    if (!dst || max_bytes == 0) return;
    dst[0] = 0;
    if (!src) return;
    
    size_t d = 0;
    for (size_t i = 0; src[i] && d < max_bytes - 1; i++) {
        uint16_t c = src[i];
        if (c < 0x80) {
            dst[d++] = (char)c;
        } else if (c < 0x800) {
            if (d + 2 >= max_bytes) break;
            dst[d++] = (char)(0xC0 | (c >> 6));
            dst[d++] = (char)(0x80 | (c & 0x3F));
        } else {
            if (d + 3 >= max_bytes) break;
            dst[d++] = (char)(0xE0 | (c >> 12));
            dst[d++] = (char)(0x80 | ((c >> 6) & 0x3F));
            dst[d++] = (char)(0x80 | (c & 0x3F));
        }
    }
    dst[d] = 0;
}

// ==================== FUNÇÕES PÚBLICAS ====================

int osk_init_ime(const char *title, const char *initial_text) {
    osk_log("=== osk_init_ime CHAMADO ===");
    osk_log("  Title: %s", title ? title : "(null)");
    osk_log("  Initial: %s", initial_text ? initial_text : "(null)");
    osk_log("  Status atual: %d", (int)g_status);
    
    // Se já está rodando, cancela primeiro
    if (g_status == OSK_STATUS_RUNNING) {
        osk_log("  OSK já estava RUNNING, terminando primeiro...");
        sceImeDialogTerm();
        g_status = OSK_STATUS_NONE;
    }

    to_utf16(g_title_u16, title ? title : "Input", OSK_MAX_CHARS);
    to_utf16(g_init_u16, initial_text ? initial_text : "", OSK_MAX_CHARS);
    memset(g_out_u16, 0, sizeof(g_out_u16));
    memset(g_text_utf8, 0, sizeof(g_text_utf8));

    SceImeDialogParam param;
    sceImeDialogParamInit(&param);
    osk_log("  sceImeDialogParamInit OK");

    param.supportedLanguages = SCE_IME_LANGUAGE_ENGLISH | 
                               SCE_IME_LANGUAGE_PORTUGUESE | 
                               SCE_IME_LANGUAGE_SPANISH |
                               SCE_IME_LANGUAGE_FRENCH |
                               SCE_IME_LANGUAGE_GERMAN;
    param.languagesForced = SCE_FALSE;
    param.type = SCE_IME_TYPE_DEFAULT;
    param.option = 0;
    param.dialogMode = SCE_IME_DIALOG_DIALOG_MODE_WITH_CANCEL;
    param.textBoxMode = SCE_IME_DIALOG_TEXTBOX_MODE_DEFAULT;
    
    param.title = g_title_u16;
    param.maxTextLength = OSK_MAX_CHARS - 1;
    param.initialText = g_init_u16;
    param.inputTextBuffer = g_out_u16;

    osk_log("  Chamando sceImeDialogInit...");
    int rc = sceImeDialogInit(&param);
    osk_log("  sceImeDialogInit retornou: 0x%08X", rc);
    
    if (rc < 0) {
        osk_log("  ERRO ao inicializar IME Dialog!");
        g_status = OSK_STATUS_CANCELED;
        return rc;
    }
    
    g_status = OSK_STATUS_RUNNING;
    osk_log("  Status agora: RUNNING");
    osk_log("=== osk_init_ime CONCLUÍDO ===");
    return 0;
}

void osk_update_ime(void) {
    static int update_count = 0;
    update_count++;
    
    // Log detalhado apenas em algumas chamadas para não sobrecarregar
    if (update_count % 60 == 1) {
        osk_log("osk_update_ime #%d - Status: %d", update_count, (int)g_status);
    }
    
    if (g_status != OSK_STATUS_RUNNING) return;

    SceCommonDialogStatus st = sceImeDialogGetStatus();
    
    // Log mudanças de status
    static int last_st = -1;
    if ((int)st != last_st) {
        osk_log("  Status mudou: %d -> %d", last_st, (int)st);
        last_st = (int)st;
    }

    if (st == SCE_COMMON_DIALOG_STATUS_FINISHED) {
        osk_log("  Dialog FINISHED!");
        
        SceImeDialogResult res;
        memset(&res, 0, sizeof(res));
        sceImeDialogGetResult(&res);
        
        osk_log("  Button: %d", res.button);
        
        if (res.button == SCE_IME_DIALOG_BUTTON_ENTER) {
            to_utf8(g_text_utf8, g_out_u16, sizeof(g_text_utf8));
            osk_log("  ENTER pressionado - Texto: '%s'", g_text_utf8);
            g_status = OSK_STATUS_FINISHED;
        } else {
            osk_log("  CANCELED pelo usuário");
            g_status = OSK_STATUS_CANCELED;
        }
        
        sceImeDialogTerm();
        osk_log("  sceImeDialogTerm chamado");
    }
}

const char *osk_get_text(void) { 
    osk_log("osk_get_text chamado - Retornando: '%s'", g_text_utf8);
    return g_text_utf8; 
}

int osk_get_status(void) { 
    return (int)g_status; 
}

void osk_reset(void) {
    osk_log("osk_reset - Status %d -> NONE", (int)g_status);
    g_status = OSK_STATUS_NONE;
    g_text_utf8[0] = '\0';
}