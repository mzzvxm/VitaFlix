// ui.cpp
#include "ui.hpp"
#include "bgdl.hpp"
#include "app_config.hpp"

#include <vita2d.h>
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/io/stat.h>

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#include "tmdb.hpp"
#include "provider.hpp"
#include "player.hpp"
#include "util.hpp"
#include "net.hpp"
#include "osk.hpp"

// ---- UI Config & Layout (544p) ----
// Layout replicando o anexo "Interface Arrumada".
#define SCREEN_W 960
#define SCREEN_H 544

#define ROW_COUNT 2

// Margens/Constantes visuais
#define UI_MARGIN_X 20.0f
#define UI_HEADER_H 40.0f

// Tamanhos de capa
#define POSTER_W 120
#define POSTER_H 180
#define POSTER_SPACING 142

// Linha divisória entre filas (3px), com margem lateral
#define DIVIDER_Y 308.0f
#define DIVIDER_H 3.0f

// Posições (pixel-perfect) de cada fila
#define MOVIES_LABEL_Y 78.0f
#define MOVIES_ROW_Y   98.0f

#define SERIES_LABEL_Y 338.0f
#define SERIES_ROW_Y   358.0f

// Posição focal (X) — selecionado ancorado na margem esquerda
#define FOCUS_X (UI_MARGIN_X + (POSTER_W / 2.0f))

// Auto-repeat LEFT/RIGHT: delay antes de começar a repetir
#define REPEAT_START_DELAY_FRAMES 60  // ~1s em 60fps
#define REPEAT_INTERVAL_FRAMES    6   // velocidade depois que começa a repetir

#define CACHE_DIR   "ux0:data/vitaflix"
#define POSTER_DIR  "ux0:data/vitaflix/posters"

typedef enum {
    VIEW_HOME = 0,
    VIEW_DETAILS = 1,
    VIEW_SETTINGS = 2,
} UiView;

typedef struct {
    char label[64];
    TmdbType type;
    TmdbList list;
    int page;
    int sel;
    float scroll;
    vita2d_texture **poster_tex;

    // Estado de busca
    int is_search;
    char search_query[128];
} UiRow;

struct Ui {
    vita2d_pgf *font;
    UiView view;

    UiRow rows[ROW_COUNT];
    int row_focus;

    int quit;

    // Detalhes
    TmdbItem *focused_item;
    TmdbType focused_type;

    // Toast
    char toast[128];
    int toast_frames;

    // Timers de input
    int rep_frames_lr;
    int rep_frames_ud;
    int rep_frames_page;

    // Controle de hold LEFT/RIGHT com delay de início
    int lr_hold_dir;     // -1 = left, +1 = right, 0 = none
    int lr_hold_frames;  // frames segurando a direção atual

    // Loading interno
    int loading;
    char loading_msg[64];

    // Progresso do Loading
    int load_cur;
    int load_max;

    // Configurações
    int setting_sel;
    int setting_edit_mode;
};

// ---- Helpers ----

static void draw_loading_screen(Ui *ui) {
    if (!ui) return;

    vita2d_start_drawing();
    vita2d_clear_screen();
    vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, 0xFF0C0C0E);

    if (ui->font) {
        float w = vita2d_pgf_text_width(ui->font, 1.0f, ui->loading_msg);
        vita2d_pgf_draw_text(ui->font, (SCREEN_W - w) / 2, SCREEN_H / 2, 0xFFFFFFFF, 1.0f, ui->loading_msg);

        if (ui->load_max > 0) {
            char prog_buf[64];
            snprintf(prog_buf, sizeof(prog_buf), "Baixando capas: %d / %d", ui->load_cur, ui->load_max);

            float wp = vita2d_pgf_text_width(ui->font, 0.8f, prog_buf);
            vita2d_pgf_draw_text(ui->font, (SCREEN_W - wp) / 2, (SCREEN_H / 2) + 40, 0xFFAAAAAA, 0.8f, prog_buf);

            float bar_w = 300.0f;
            float bar_h = 4.0f;
            float bar_x = (SCREEN_W - bar_w) / 2.0f;
            float bar_y = (SCREEN_H / 2) + 60;

            vita2d_draw_rectangle(bar_x, bar_y, bar_w, bar_h, 0xFF333333);

            float pct = (float)ui->load_cur / (float)ui->load_max;
            if (pct > 1.0f) pct = 1.0f;
            vita2d_draw_rectangle(bar_x, bar_y, bar_w * pct, bar_h, 0xFF00FF00);
        }
    }

    vita2d_end_drawing();
    vita2d_common_dialog_update();
    vita2d_swap_buffers();
}

static void show_loading(Ui *ui, const char *msg) {
    if (!ui) return;
    ui->loading = 1;
    ui->load_cur = 0;
    ui->load_max = 0;
    snprintf(ui->loading_msg, sizeof(ui->loading_msg), "%s", msg);
    draw_loading_screen(ui);
}

static void hide_loading(Ui *ui) {
    if (!ui) return;
    ui->loading = 0;
    ui->load_cur = 0;
    ui->load_max = 0;
}

static void toast(Ui *ui, const char *msg) {
    if (!ui) return;
    snprintf(ui->toast, sizeof(ui->toast), "%.*s", (int)sizeof(ui->toast) - 1, msg ? msg : "");
    ui->toast_frames = 180;
}

static void truncate_ellipsis(const char *in, char *out, size_t out_sz, int max_chars) {
    if (!in || !out || out_sz == 0) return;
    size_t len = strlen(in);
    if ((int)len <= max_chars) {
        snprintf(out, out_sz, "%s", in);
    } else {
        int cut = max_chars - 3;
        if (cut < 0) cut = 0;
        snprintf(out, out_sz, "%.*s...", cut, in);
    }
}

// ---- Gerenciamento de Texturas ----

static void poster_local_path(const char *poster_path, char *out, size_t out_sz) {
    const char *name = poster_path;
    if (name[0] == '/') name++;
    snprintf(out, out_sz, "%s/%s", POSTER_DIR, name);
}

static vita2d_texture *get_poster_tex(const TmdbItem *it) {
    if (!it || !it->poster_path[0]) return NULL;

    char local[256];
    poster_local_path(it->poster_path, local, sizeof(local));

    FILE *f = fopen(local, "rb");
    if (!f) {
        char url[512];
        tmdb_build_poster_url(it->poster_path, url, sizeof(url), "w185");

        char err[128];
        DownloadProgress p = {0};
        http_download_file_monitor(url, local, &p, err, sizeof(err));
    } else {
        fclose(f);
    }

    return vita2d_load_JPEG_file(local);
}

static void free_row_textures(UiRow *row) {
    if (!row || !row->poster_tex) return;
    for (int i = 0; i < row->list.count; i++) {
        if (row->poster_tex[i]) {
            vita2d_free_texture(row->poster_tex[i]);
            row->poster_tex[i] = NULL;
        }
    }
}

static void ui_flush_textures(Ui *ui) {
    for (int i = 0; i < ROW_COUNT; i++) {
        free_row_textures(&ui->rows[i]);
    }
}

static void manage_row_textures(UiRow *row) {
    if (!row || !row->poster_tex || row->list.count == 0) return;

    int keep_radius = 6;
    int start = row->sel - keep_radius;
    int end = row->sel + keep_radius;

    for (int i = 0; i < row->list.count; i++) {
        if ((i < start || i > end) && row->poster_tex[i]) {
            vita2d_wait_rendering_done();
            vita2d_free_texture(row->poster_tex[i]);
            row->poster_tex[i] = NULL;
        }
    }

    int loaded_this_frame = 0;
    int max_load_frame = 3;

    for (int i = start; i <= end; i++) {
        if (i >= 0 && i < row->list.count) {
            if (row->poster_tex[i] == NULL && loaded_this_frame < max_load_frame) {
                row->poster_tex[i] = get_poster_tex(&row->list.items[i]);
                loaded_this_frame++;
            }
        }
    }
}

static int fetch_row_data(Ui *ui, UiRow *row) {
    char err[256];

    show_loading(ui, "Obtendo lista...");

    free_row_textures(row);
    if (row->poster_tex) free(row->poster_tex);
    tmdb_list_free(&row->list);

    int r;
    if (row->is_search) {
        snprintf(row->label, sizeof(row->label), "Busca: %s (Pg %d)", row->search_query, row->page);
        r = tmdb_search(row->type, row->search_query, row->page, &row->list, err, sizeof(err));
    } else {
        const char *base_label = (row->type == TMDB_TYPE_MOVIE) ? "Filmes em alta" : "Séries em alta";
        snprintf(row->label, sizeof(row->label), "%s (Pg %d)", base_label, row->page);
        r = tmdb_fetch_popular(row->type, row->page, &row->list, err, sizeof(err));
    }

    if (r < 0) {
        hide_loading(ui);
        toast(ui, err);
        row->list.count = 0;
        return 0;
    }

    if (row->list.count > 0) {
        row->poster_tex = (vita2d_texture**)calloc(row->list.count, sizeof(vita2d_texture*));

        int pre_load_count = 6;
        if (pre_load_count > row->list.count) pre_load_count = row->list.count;

        ui->load_max = pre_load_count;

        for (int i = 0; i < pre_load_count; i++) {
            ui->load_cur = i + 1;
            draw_loading_screen(ui);
            row->poster_tex[i] = get_poster_tex(&row->list.items[i]);
        }
    }

    hide_loading(ui);

    row->sel = 0;
    row->scroll = 0.0f;
    return 0;
}

// ---- Lifecycle ----

int ui_init(Ui **out_ui, char *err, size_t err_sz) {
    if (!out_ui) return -1;

    sceIoMkdir(CACHE_DIR, 0777);
    sceIoMkdir(POSTER_DIR, 0777);

    Ui *ui = (Ui*)calloc(1, sizeof(Ui));
    if (!ui) {
        snprintf(err, err_sz, "Falha malloc UI");
        return -1;
    }

    ui->font = vita2d_load_default_pgf();
    if (!ui->font) {
        free(ui);
        snprintf(err, err_sz, "Falha carregar fonte PGF");
        return -1;
    }

    ui->view = VIEW_HOME;
    ui->row_focus = 0;
    ui->setting_edit_mode = -1;

    ui->rows[0].type = TMDB_TYPE_MOVIE;
    ui->rows[0].page = 1;
    ui->rows[0].is_search = 0;

    ui->rows[1].type = TMDB_TYPE_TV;
    ui->rows[1].page = 1;
    ui->rows[1].is_search = 0;

    if (fetch_row_data(ui, &ui->rows[0]) < 0) {}
    fetch_row_data(ui, &ui->rows[1]);

    *out_ui = ui;
    return 0;
}

void ui_shutdown(Ui *ui) {
    if (!ui) return;
    for (int i = 0; i < ROW_COUNT; i++) {
        free_row_textures(&ui->rows[i]);
        if (ui->rows[i].poster_tex) free(ui->rows[i].poster_tex);
        tmdb_list_free(&ui->rows[i].list);
    }
    if (ui->font) vita2d_free_pgf(ui->font);
    free(ui);
}

static void play_current_selection(Ui *ui) {
    if (!ui->focused_item) return;

    char url[1024];
    char err[256];

    show_loading(ui, "Obtendo link...");
    int r = provider_get_stream_url(ui->focused_type, ui->focused_item->id, url, sizeof(url), err, sizeof(err));
    ui_flush_textures(ui);
    vita2d_wait_rendering_done();
    hide_loading(ui);

    if (r < 0) {
        toast(ui, err[0] ? err : "Erro no provedor");
        return;
    }

    r = player_play_embedded(url, err, sizeof(err));
    if (r < 0) {
        toast(ui, err);
    }
}

// ---- Update & Draw ----

void ui_update(Ui *ui, UiInput in) {
    if (!ui) return;

    osk_update_ime();
    if (ui->loading) return;

    if (ui->rep_frames_lr > 0) ui->rep_frames_lr--;
    if (ui->rep_frames_ud > 0) ui->rep_frames_ud--;
    if (ui->rep_frames_page > 0) ui->rep_frames_page--;
    if (ui->toast_frames > 0) ui->toast_frames--;

    int osk_status = osk_get_status();
    if (osk_status == 2) {
        if (ui->setting_edit_mode >= 0) {
            const char *text = osk_get_text();
            if (text) {
                if (ui->setting_edit_mode == 0) strncpy(g_config.tmdb_key, text, sizeof(g_config.tmdb_key) - 1);
                else if (ui->setting_edit_mode == 1) strncpy(g_config.tmdb_lang, text, sizeof(g_config.tmdb_lang) - 1);
                else if (ui->setting_edit_mode == 2) strncpy(g_config.backend_url, text, sizeof(g_config.backend_url) - 1);

                config_save();
                toast(ui, "Salvo!");
            }
            ui->setting_edit_mode = -1;
        } else {
            UiRow *row = &ui->rows[ui->row_focus];
            const char *text = osk_get_text();
            if (text && text[0]) {
                row->is_search = 1;
                strncpy(row->search_query, text, sizeof(row->search_query) - 1);
                row->page = 1;
                fetch_row_data(ui, row);
                ui_flush_textures(ui);
            }
        }
        osk_reset();
    } else if (osk_status == 3) {
        osk_reset();
        ui->setting_edit_mode = -1;
    }

    if (ui->view == VIEW_HOME) {
        UiRow *row = &ui->rows[ui->row_focus];

        if ((in.held & SCE_CTRL_LTRIGGER) && (in.pressed & SCE_CTRL_RTRIGGER)) {
            ui->quit = 1;
        }
        if (in.pressed & SCE_CTRL_START) {
            ui->view = VIEW_SETTINGS;
            ui->setting_sel = 0;
            ui->setting_edit_mode = -1;
        }
        if (in.pressed & SCE_CTRL_CIRCLE) {
            ui->quit = 1;
        }
        if (in.pressed & SCE_CTRL_SQUARE) {
            osk_reset();
            int ret = osk_init_ime("Buscar", "");
            if (ret < 0) toast(ui, "Falha IME");
        }

        // --- LEFT/RIGHT com delay de 1s antes do auto-repeat ---
        if (row->list.count > 0) {
            const int left_pressed  = (in.pressed & SCE_CTRL_LEFT)  != 0;
            const int right_pressed = (in.pressed & SCE_CTRL_RIGHT) != 0;
            const int left_held     = (in.held    & SCE_CTRL_LEFT)  != 0;
            const int right_held    = (in.held    & SCE_CTRL_RIGHT) != 0;

            // Press -> move 1 vez imediatamente e arma o estado de hold (sem repetir ainda)
            if (left_pressed && !right_pressed) {
                row->sel--;
                if (row->sel < 0) row->sel = 0;

                ui->lr_hold_dir = -1;
                ui->lr_hold_frames = 0;
                ui->rep_frames_lr = 0;
            } else if (right_pressed && !left_pressed) {
                row->sel++;
                if (row->sel >= row->list.count) row->sel = row->list.count - 1;

                ui->lr_hold_dir = +1;
                ui->lr_hold_frames = 0;
                ui->rep_frames_lr = 0;
            }

            // Hold -> só começa a repetir após REPEAT_START_DELAY_FRAMES
            if (left_held && !right_held) {
                if (ui->lr_hold_dir != -1) {
                    ui->lr_hold_dir = -1;
                    ui->lr_hold_frames = 0;
                    ui->rep_frames_lr = 0;
                }

                ui->lr_hold_frames++;

                if (ui->lr_hold_frames >= REPEAT_START_DELAY_FRAMES) {
                    if (ui->rep_frames_lr == 0) {
                        row->sel--;
                        if (row->sel < 0) row->sel = 0;
                        ui->rep_frames_lr = REPEAT_INTERVAL_FRAMES;
                    }
                }
            } else if (right_held && !left_held) {
                if (ui->lr_hold_dir != +1) {
                    ui->lr_hold_dir = +1;
                    ui->lr_hold_frames = 0;
                    ui->rep_frames_lr = 0;
                }

                ui->lr_hold_frames++;

                if (ui->lr_hold_frames >= REPEAT_START_DELAY_FRAMES) {
                    if (ui->rep_frames_lr == 0) {
                        row->sel++;
                        if (row->sel >= row->list.count) row->sel = row->list.count - 1;
                        ui->rep_frames_lr = REPEAT_INTERVAL_FRAMES;
                    }
                }
            } else {
                // soltou (ou apertou ambos) -> reseta estado de hold
                ui->lr_hold_dir = 0;
                ui->lr_hold_frames = 0;
                ui->rep_frames_lr = 0;
            }
        } else {
            ui->lr_hold_dir = 0;
            ui->lr_hold_frames = 0;
            ui->rep_frames_lr = 0;
        }

        if ((in.pressed & SCE_CTRL_UP) || ((in.held & SCE_CTRL_UP) && ui->rep_frames_ud == 0)) {
            if (in.held & SCE_CTRL_UP) ui->rep_frames_ud = 10;
            ui->row_focus--;
            if (ui->row_focus < 0) ui->row_focus = 0;
        }
        if ((in.pressed & SCE_CTRL_DOWN) || ((in.held & SCE_CTRL_DOWN) && ui->rep_frames_ud == 0)) {
            if (in.held & SCE_CTRL_DOWN) ui->rep_frames_ud = 10;
            ui->row_focus++;
            if (ui->row_focus >= ROW_COUNT) ui->row_focus = ROW_COUNT - 1;
        }

        if ((in.pressed & SCE_CTRL_LTRIGGER) || ((in.held & SCE_CTRL_LTRIGGER) && ui->rep_frames_page == 0)) {
            if (in.held & SCE_CTRL_LTRIGGER) ui->rep_frames_page = 15;
            row->page--;
            if (row->page < 1) row->page = 1;
            fetch_row_data(ui, row);
            ui_flush_textures(ui);

            ui->lr_hold_dir = 0;
            ui->lr_hold_frames = 0;
            ui->rep_frames_lr = 0;
        }
        if ((in.pressed & SCE_CTRL_RTRIGGER) || ((in.held & SCE_CTRL_RTRIGGER) && ui->rep_frames_page == 0)) {
            if (in.held & SCE_CTRL_RTRIGGER) ui->rep_frames_page = 15;
            row->page++;
            fetch_row_data(ui, row);
            ui_flush_textures(ui);

            ui->lr_hold_dir = 0;
            ui->lr_hold_frames = 0;
            ui->rep_frames_lr = 0;
        }

        float target_scroll = row->sel * POSTER_SPACING;
        row->scroll += (target_scroll - row->scroll) * 0.20f;

        manage_row_textures(row);

        if (in.pressed & SCE_CTRL_CROSS) {
            if (row->list.count > 0) {
                ui->focused_item = &row->list.items[row->sel];
                ui->focused_type = row->type;
                ui->view = VIEW_DETAILS;
            }
        }
    } else if (ui->view == VIEW_DETAILS) {
        if (in.pressed & SCE_CTRL_CIRCLE) {
            ui->view = VIEW_HOME;
            ui->focused_item = NULL;
        }
        if (in.pressed & SCE_CTRL_CROSS) {
            play_current_selection(ui);
        }

        if (in.pressed & SCE_CTRL_SQUARE) {
            char url[1024];
            char err[256];
            show_loading(ui, "Gerando link...");
            int r = provider_get_stream_url(ui->focused_type, ui->focused_item->id, url, sizeof(url), err, sizeof(err));
            hide_loading(ui);

            if (r == 0) {
                char safe_filename[128];
                snprintf(safe_filename, sizeof(safe_filename), "%s.mp4", ui->focused_item->title);
                int res = bgdl_start(ui->focused_item->title, url, safe_filename);
                if (res >= 0) {
                    toast(ui, "Download Iniciado!");
                } else {
                    toast(ui, "Erro DL");
                }
            } else {
                toast(ui, err);
            }
        }
    } else if (ui->view == VIEW_SETTINGS) {
        if (in.pressed & SCE_CTRL_CIRCLE) {
            ui->view = VIEW_HOME;
            UiRow *row = &ui->rows[ui->row_focus];
            fetch_row_data(ui, row);

            ui->lr_hold_dir = 0;
            ui->lr_hold_frames = 0;
            ui->rep_frames_lr = 0;
        }
        if (in.pressed & SCE_CTRL_UP) {
            ui->setting_sel--;
            if (ui->setting_sel < 0) ui->setting_sel = 0;
        }
        if (in.pressed & SCE_CTRL_DOWN) {
            ui->setting_sel++;
            if (ui->setting_sel > 2) ui->setting_sel = 2;
        }
        if (in.pressed & SCE_CTRL_CROSS) {
            osk_reset();
            ui->setting_edit_mode = ui->setting_sel;
            int ret = -1;
            if (ui->setting_sel == 0) ret = osk_init_ime("API KEY", g_config.tmdb_key);
            else if (ui->setting_sel == 1) ret = osk_init_ime("Lang", g_config.tmdb_lang);
            else if (ui->setting_sel == 2) ret = osk_init_ime("URL", g_config.backend_url);
            if (ret < 0) {
                toast(ui, "Erro Teclado");
                ui->setting_edit_mode = -1;
            }
        }
    }
}

static void draw_row(Ui *ui, UiRow *row, int row_idx, int focused) {
    const float base_y  = (row_idx == 0) ? MOVIES_ROW_Y  : SERIES_ROW_Y;
    const float label_y = (row_idx == 0) ? MOVIES_LABEL_Y : SERIES_LABEL_Y;
    const unsigned int label_col = focused ? 0xFFFFFFFF : 0xFFAAAAAA;

    // Label
    vita2d_pgf_draw_text(ui->font, UI_MARGIN_X, label_y, label_col, 1.0f, row->label);

    if (row->list.count == 0) {
        vita2d_pgf_draw_text(ui->font, UI_MARGIN_X + 20, base_y + 80, 0xFF666666, 1.0f, "Sem resultados...");
        return;
    }

    float center_x = FOCUS_X;
    float scroll = row->scroll;

    int visible_items = (SCREEN_W / POSTER_SPACING) + 2;
    int start_idx = row->sel - (visible_items / 2) - 1;
    int end_idx = row->sel + (visible_items / 2) + 1;

    if (start_idx < 0) start_idx = 0;
    if (end_idx >= row->list.count) end_idx = row->list.count - 1;

    for (int i = start_idx; i <= end_idx; i++) {
        float offset_x = (i * POSTER_SPACING) - scroll;
        float x = center_x + offset_x - (POSTER_W / 2.0f);
        float y = base_y;

        const float w = (float)POSTER_W;
        const float h = (float)POSTER_H;
        const float draw_x = x;
        const float draw_y = y;

        if (draw_x + w > 0 && draw_x < SCREEN_W) {
            vita2d_texture *tex = row->poster_tex[i];

            if (tex) {
                vita2d_draw_texture_scale(
                    tex,
                    draw_x,
                    draw_y,
                    w / vita2d_texture_get_width(tex),
                    h / vita2d_texture_get_height(tex)
                );
            } else {
                vita2d_draw_rectangle(draw_x, draw_y, w, h, 0xFF333333);
            }

            if (focused && i == row->sel) {
                // Borda branca com leve sombra (igual ao mock)
                const float pad = 4.0f;
                const float t = 3.0f;
                const unsigned int shadow = 0x66000000;
                const unsigned int border = 0xFFFFFFFF;

                // Sombra
                vita2d_draw_rectangle(draw_x - pad + 1, draw_y - pad + 1, w + pad * 2, t, shadow);
                vita2d_draw_rectangle(draw_x - pad + 1, draw_y + h + pad + 1, w + pad * 2, t, shadow);
                vita2d_draw_rectangle(draw_x - pad + 1, draw_y - pad + 1, t, h + pad * 2, shadow);
                vita2d_draw_rectangle(draw_x + w + pad + 1, draw_y - pad + 1, t, h + pad * 2, shadow);

                // Borda
                vita2d_draw_rectangle(draw_x - pad, draw_y - pad, w + pad * 2, t, border);
                vita2d_draw_rectangle(draw_x - pad, draw_y + h + pad, w + pad * 2, t, border);
                vita2d_draw_rectangle(draw_x - pad, draw_y - pad, t, h + pad * 2, border);
                vita2d_draw_rectangle(draw_x + w + pad, draw_y - pad, t, h + pad * 2, border);

                // Título da seleção — alinhado à margem esquerda
                char tbuf[64];
                truncate_ellipsis(row->list.items[i].title, tbuf, sizeof(tbuf), 40);

                float ty = draw_y + h + 18.0f;
                if (row_idx == 0) ty = DIVIDER_Y - 12.0f;
                if (ty > SCREEN_H - 12.0f) ty = SCREEN_H - 12.0f;

                vita2d_pgf_draw_text(ui->font, UI_MARGIN_X, ty, 0xFFFFFFFF, 0.9f, tbuf);
            }
        }
    }
}

static void draw_details(Ui *ui) {
    vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, 0xDD000000);

    if (!ui->focused_item) return;
    TmdbItem *it = ui->focused_item;

    float poster_x = 50;
    float poster_y = 80;
    float poster_w = 220;
    float poster_h = 330;

    vita2d_texture *tex = NULL;
    UiRow *row = NULL;
    for (int r = 0; r < ROW_COUNT; r++) if (ui->rows[r].type == ui->focused_type) row = &ui->rows[r];

    if (row && row->poster_tex) {
        for (int i = 0; i < row->list.count; i++) {
            if (row->list.items[i].id == it->id) {
                tex = row->poster_tex[i];
                break;
            }
        }
    }

    if (tex) {
        vita2d_draw_texture_scale(
            tex,
            poster_x,
            poster_y,
            poster_w / vita2d_texture_get_width(tex),
            poster_h / vita2d_texture_get_height(tex)
        );
    } else {
        vita2d_draw_rectangle(poster_x, poster_y, poster_w, poster_h, 0xFF444444);
    }

    float text_x = poster_x + poster_w + 40;
    float text_y = poster_y + 20;

    vita2d_pgf_draw_text(ui->font, text_x, text_y, 0xFFFFFFFF, 1.4f, it->title);
    text_y += 40;

    char meta[128];
    snprintf(meta, sizeof(meta), "Nota: %.1f  |  Data: %.4s", it->vote, it->date);
    vita2d_pgf_draw_text(ui->font, text_x, text_y, 0xFF00FFFF, 1.0f, meta);
    text_y += 40;

    vita2d_pgf_draw_text(ui->font, text_x, text_y, 0xFFAAAAAA, 1.0f, "Sinopse:");
    text_y += 25;

    char line[100];
    const char *p = it->overview[0] ? it->overview : "Sem descricao disponivel.";
    int max_chars = 60;

    while (*p && text_y < 450) {
        strncpy(line, p, max_chars);
        line[max_chars] = 0;
        char *end = strrchr(line, ' ');
        if (end && (end - line) > 40) *end = 0;

        vita2d_pgf_draw_text(ui->font, text_x, text_y, 0xFFDDDDDD, 0.9f, line);
        text_y += 22;
        p += strlen(line);
        while (*p == ' ') p++;
    }

    vita2d_draw_rectangle(0, 480, SCREEN_W, 64, 0xFF101010);
    vita2d_pgf_draw_text(ui->font, 50, 520, 0xFF0000FF, 1.1f, "X Assistir");
    vita2d_pgf_draw_text(ui->font, 220, 520, 0xFF00FF00, 1.1f, "[] Baixar");
    vita2d_pgf_draw_text(ui->font, 390, 520, 0xFFAAAAAA, 1.1f, "O Voltar");
}

static void draw_settings(Ui *ui) {
    vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, 0xFF151515);

    vita2d_pgf_draw_text(ui->font, 40, 60, 0xFFFFFFFF, 1.4f, "Configuracoes");
    vita2d_pgf_draw_text(ui->font, SCREEN_W - 150, 60, 0xFFAAAAAA, 0.8f, "O Voltar");

    const char *labels[] = { "TMDB API Key", "Idioma (Language)", "Backend URL" };
    const char *values[] = { g_config.tmdb_key, g_config.tmdb_lang, g_config.backend_url };

    float start_y = 150;
    for (int i = 0; i < 3; i++) {
        float y = start_y + (i * 100);
        unsigned int color = (ui->setting_sel == i) ? 0xFF00FF00 : 0xFFAAAAAA;

        vita2d_pgf_draw_text(ui->font, 60, y, color, 1.1f, labels[i]);

        vita2d_draw_rectangle(60, y + 15, 840, 40, 0xFF333333);
        vita2d_pgf_draw_text(ui->font, 70, y + 45, 0xFFFFFFFF, 1.0f, values[i]);

        if (ui->setting_sel == i) {
            vita2d_pgf_draw_text(ui->font, 800, y, 0xFF00FFFF, 0.8f, "[X] Editar");
        }
    }
}

void ui_draw(Ui *ui) {
    if (!ui) return;

    vita2d_start_drawing();
    vita2d_clear_screen();

    // Fundo base (igual ao mock)
    vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, 0xFF0C0C0E);

    // Header
    vita2d_pgf_draw_text(ui->font, UI_MARGIN_X, 30, 0xFF0000FF, 1.35f, "VitaFlix");

    const char *menu = "Start: Config | [] Buscar | O Sair";
    float mw = vita2d_pgf_text_width(ui->font, 0.95f, menu);
    float mx = (float)SCREEN_W - UI_MARGIN_X - mw;
    if (mx < UI_MARGIN_X + 260.0f) mx = UI_MARGIN_X + 260.0f;
    vita2d_pgf_draw_text(ui->font, mx, 30, 0xFFAAAAAA, 0.95f, menu);

    // Divisória
    vita2d_draw_rectangle(UI_MARGIN_X, DIVIDER_Y, (float)SCREEN_W - (UI_MARGIN_X * 2.0f), DIVIDER_H, 0xFFFFFFFF);

    for (int i = 0; i < ROW_COUNT; i++) {
        draw_row(ui, &ui->rows[i], i, (ui->view == VIEW_HOME && ui->row_focus == i));
    }

    if (ui->view == VIEW_DETAILS) draw_details(ui);
    else if (ui->view == VIEW_SETTINGS) draw_settings(ui);

    if (ui->toast_frames > 0) {
        vita2d_draw_rectangle(0, SCREEN_H - 50, SCREEN_W, 50, 0xFFD84E1D);
        float w = vita2d_pgf_text_width(ui->font, 1.2f, ui->toast);
        vita2d_pgf_draw_text(ui->font, (SCREEN_W - w) / 2, SCREEN_H - 15, 0xFFFFFFFF, 1.2f, ui->toast);
    }

    vita2d_end_drawing();
    vita2d_common_dialog_update();
    vita2d_swap_buffers();
}

int ui_should_quit(const Ui *ui) { return ui ? ui->quit : 1; }
