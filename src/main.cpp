#include <psp2/kernel/processmgr.h>
#include <psp2/ctrl.h>
#include <psp2/sysmodule.h>
#include <psp2/power.h>
#include <psp2/common_dialog.h>
#include <psp2/apputil.h>
#include <psp2/rtc.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>

#include <vita2d.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#include "net.hpp"
#include "ui.hpp"
#include "util.hpp"
#include "app_config.hpp"

// ==================== SISTEMA DE DEBUG/LOGGING ====================

#define DEBUG_LOG_FILE "ux0:data/vitaflix/debug.log"
#define MAX_LOG_LINES 100

static SceUID g_log_fd = -1;
static char g_log_buffer[MAX_LOG_LINES][256];
static int g_log_count = 0;
static int g_log_enabled = 1;

// Inicializa o sistema de log
static void debug_init(void) {
    // Garante que o diretório existe
    sceIoMkdir("ux0:data/vitaflix", 0777);
    
    // Abre/cria arquivo de log
    g_log_fd = sceIoOpen(DEBUG_LOG_FILE, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    
    if (g_log_fd >= 0) {
        const char *header = "=== VitaFlix Debug Log ===\n";
        sceIoWrite(g_log_fd, header, strlen(header));
    }
    
    g_log_count = 0;
}

// Fecha o sistema de log
static void debug_close(void) {
    if (g_log_fd >= 0) {
        sceIoClose(g_log_fd);
        g_log_fd = -1;
    }
}

// Função principal de log (com timestamp)
static void debug_log(const char *fmt, ...) {
    if (!g_log_enabled) return;
    
    char msg[256];
    char full_msg[300];
    
    // Formata a mensagem
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);
    
    // Pega timestamp
    SceDateTime time;
    sceRtcGetCurrentClockLocalTime(&time);
    
    // Formata com timestamp
    snprintf(full_msg, sizeof(full_msg), "[%02d:%02d:%02d.%03d] %s\n",
             time.hour, time.minute, time.second, time.microsecond / 1000, msg);
    
    // Escreve no arquivo
    if (g_log_fd >= 0) {
        sceIoWrite(g_log_fd, full_msg, strlen(full_msg));
    }
    
    // Guarda no buffer circular para exibição na tela
    if (g_log_count < MAX_LOG_LINES) {
        snprintf(g_log_buffer[g_log_count], sizeof(g_log_buffer[0]), "%s", msg);
        g_log_count++;
    } else {
        // Shift todas as linhas para cima
        for (int i = 0; i < MAX_LOG_LINES - 1; i++) {
            strcpy(g_log_buffer[i], g_log_buffer[i + 1]);
        }
        snprintf(g_log_buffer[MAX_LOG_LINES - 1], sizeof(g_log_buffer[0]), "%s", msg);
    }
}

// Desenha overlay de debug (ativado com SELECT)
static int g_show_debug = 0;
static void debug_draw_overlay(vita2d_pgf *font) {
    if (!g_show_debug || !font) return;
    
    // Fundo semi-transparente
    vita2d_draw_rectangle(0, 0, 960, 544, 0xDD000000);
    
    // Título
    vita2d_pgf_draw_text(font, 10, 30, 0xFF00FF00, 1.0f, "=== DEBUG LOG (SELECT para fechar) ===");
    
    // Mostra as últimas linhas
    int start = (g_log_count > 25) ? (g_log_count - 25) : 0;
    int y = 60;
    
    for (int i = start; i < g_log_count && y < 520; i++) {
        vita2d_pgf_draw_text(font, 10, y, 0xFFFFFFFF, 0.7f, g_log_buffer[i]);
        y += 18;
    }
}

// ==================== CÓDIGO PRINCIPAL ====================

void init_common_dialog() {
    SceAppUtilInitParam appParam;
    SceAppUtilBootParam bootParam;
    memset(&appParam, 0, sizeof(appParam));
    memset(&bootParam, 0, sizeof(bootParam));

    int ret = sceAppUtilInit(&appParam, &bootParam);
    debug_log("sceAppUtilInit: 0x%08X", ret);

    SceCommonDialogConfigParam config;
    sceCommonDialogConfigParamInit(&config);

    ret = sceCommonDialogSetConfigParam(&config);
    debug_log("sceCommonDialogSetConfigParam: 0x%08X", ret);
}


int main(int argc, char *argv[]) {
    (void)argc; (void)argv;

    // ===== INICIA SISTEMA DE DEBUG PRIMEIRO =====
    debug_init();
    debug_log("=== VitaFlix Iniciado ===");
    
    debug_log("Configurando clock CPU para 444MHz...");
    scePowerSetArmClockFrequency(444);

    debug_log("Carregando módulos do sistema...");
    int ret = sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
    debug_log("SCE_SYSMODULE_NET: 0x%08X", ret);
    
    ret = sceSysmoduleLoadModule(SCE_SYSMODULE_PGF);
    debug_log("SCE_SYSMODULE_PGF: 0x%08X", ret);
    
    ret = sceSysmoduleLoadModule(SCE_SYSMODULE_IME);
    debug_log("SCE_SYSMODULE_IME: 0x%08X", ret);

    init_common_dialog();

    debug_log("Carregando config...");
    config_load();
    debug_log("TMDB Key: %s", g_config.tmdb_key);
    debug_log("TMDB Lang: %s", g_config.tmdb_lang);
    debug_log("Backend URL: %s", g_config.backend_url);
    
    debug_log("Inicializando rede...");
    net_init();
    
    debug_log("Inicializando vita2d...");
    vita2d_init();
    vita2d_set_clear_color(0xFF0C0C0E);

    char err[256] = {0};
    Ui *ui = NULL;

    vita2d_start_drawing();
    vita2d_clear_screen();
    vita2d_end_drawing();
    vita2d_swap_buffers();

    debug_log("Inicializando UI...");
    if (ui_init(&ui, err, sizeof(err)) < 0) {
        debug_log("ERRO FATAL ao inicializar UI: %s", err);
        
        for (int i = 0; i < 300; i++) {
            vita2d_start_drawing();
            vita2d_clear_screen();
            vita2d_pgf *pgf = vita2d_load_default_pgf();
            if (pgf) {
                vita2d_pgf_draw_text(pgf, 50, 100, 0xFF0000FF, 1.2f, "Erro fatal de init:");
                vita2d_pgf_draw_text(pgf, 50, 140, 0xFFFFFFFF, 1.0f, err);
                vita2d_pgf_draw_text(pgf, 50, 180, 0xFFFFFF00, 0.9f, "Veja debug.log em ux0:data/vitaflix/");
                vita2d_free_pgf(pgf);
            }
            vita2d_end_drawing();
            vita2d_swap_buffers();
        }
        
        debug_close();
        sceKernelExitProcess(0);
    }

    debug_log("UI inicializada com sucesso!");
    debug_log("Entrando no loop principal...");

    SceCtrlData pad, prev_pad;
    memset(&pad, 0, sizeof(pad));
    memset(&prev_pad, 0, sizeof(prev_pad));
    
    vita2d_pgf *debug_font = vita2d_load_default_pgf();
    int frame_count = 0;

    while (!ui_should_quit(ui)) {
        memcpy(&prev_pad, &pad, sizeof(pad));
        sceCtrlPeekBufferPositive(0, &pad, 1);

        UiInput in;
        in.pressed = pad.buttons & ~prev_pad.buttons;
        in.held = pad.buttons;

        // Toggle debug overlay com SELECT
        if (in.pressed & SCE_CTRL_SELECT) {
            g_show_debug = !g_show_debug;
            debug_log("Debug overlay: %s", g_show_debug ? "ATIVADO" : "DESATIVADO");
        }

        // Log periódico (a cada 300 frames = ~5 segundos)
        if (frame_count % 300 == 0) {
            debug_log("Frame %d - App rodando normalmente", frame_count);
        }
        
        // Log de eventos importantes
        if (in.pressed & SCE_CTRL_SQUARE) {
            debug_log("Botão SQUARE pressionado");
        }
        if (in.pressed & SCE_CTRL_CROSS) {
            debug_log("Botão CROSS pressionado");
        }
        if (in.pressed & SCE_CTRL_CIRCLE) {
            debug_log("Botão CIRCLE pressionado");
        }
        if (in.pressed & SCE_CTRL_START) {
            debug_log("Botão START pressionado");
        }

        ui_update(ui, in);
        ui_draw(ui);
        
        // Desenha overlay de debug por cima de tudo
        if (g_show_debug) {
            vita2d_start_drawing();
            debug_draw_overlay(debug_font);
            vita2d_end_drawing();
            vita2d_swap_buffers();
        }
        
        frame_count++;
    }

    debug_log("Saindo do loop principal...");
    debug_log("=== VitaFlix Encerrado ===");
    
    if (debug_font) vita2d_free_pgf(debug_font);
    debug_close();
    
    // Encerramento limpo pelo OS
    sceKernelExitProcess(0);
    return 0;
}