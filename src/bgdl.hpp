#pragma once

#include <string>

// Enum simplificado (apenas para manter compatibilidade de estilo, se quiser expandir depois)
enum BgdlType {
    BgdlTypeFile = 0
};

/**
 * Inicia o download de um arquivo em segundo plano (LiveArea).
 * * @param title O título que aparecerá na notificação.
 * @param url   A URL direta do arquivo (http/https).
 * @param dest  O caminho completo onde salvar (ex: ux0:download/video.mp4).
 * @return      0 em sucesso, <0 em erro.
 */
int bgdl_start(const std::string& title, const std::string& url, const std::string& dest_filename);