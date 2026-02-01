#pragma once
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Abre um vídeo em modo "player embutido" (modal), no estilo NetStream:
 * - Usa SceAvPlayer
 * - Renderiza frames via vita2d
 * - Áudio via SceAudioOut
 * - Fonte pode ser URL HTTP/HTTPS (streaming) ou path local.
 *
 * Retorna 0 em sucesso, <0 em erro (err recebe mensagem).
 */
int player_play_embedded(const char *source_url_or_path, char *err, size_t err_sz);

/**
 * Baixa o arquivo e abre no player nativo do Vita (SceAppMgrLoadExec).
 */
int player_download_and_play_external(const char *url, const char *dst_path, char *err, size_t err_sz);

/**
 * Abre um arquivo local no player nativo do Vita (para quando você quiser manter o fluxo antigo).
 */
int player_play_external(const char *local_path, char *err, size_t err_sz);

#ifdef __cplusplus
}
#endif
