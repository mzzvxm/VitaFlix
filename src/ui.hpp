// ui.hpp
#pragma once
#include <stdint.h>
#include <stddef.h>

typedef struct Ui Ui;

// Tamanho fixo da UI do PS Vita (padrão 960x544).
// Mantido aqui para outros módulos que precisem alinhar overlays/diálogos.
#define UI_SCREEN_W 960
#define UI_SCREEN_H 544

typedef struct {
    uint32_t pressed;
    uint32_t held;
} UiInput;

// Inicializa UI, baixa catálogos iniciais.
// Retorna 0 sucesso, <0 erro.
int  ui_init(Ui **out_ui, char *err, size_t err_sz);
void ui_shutdown(Ui *ui);

// Atualiza lógica (inputs, animações)
void ui_update(Ui *ui, UiInput in);

// Desenha a tela
void ui_draw(Ui *ui);

// Retorna 1 se o usuário pediu pra sair (Start+Select ou erro fatal)
int ui_should_quit(const Ui *ui);
