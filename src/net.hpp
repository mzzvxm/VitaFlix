#pragma once
#include <stddef.h>
#include <stdint.h>

// Inicializa rede
int net_init(void);
// Finaliza rede
void net_term(void);

// Download simples para memória (para JSON e Imagens)
int http_get_to_mem(const char *url, char **out_buf, size_t *out_size, char *err, size_t err_sz);

// ---------------------------------------------------------
// CORREÇÃO: Definição da struct necessária para o player.c
// ---------------------------------------------------------
typedef struct {
    double dlnow;
    double dltotal;
    int done;     // 0 = rodando, 1 = sucesso, -1 = erro
    int cancel;   // setar 1 para cancelar
} DownloadProgress;

// Download para arquivo com progresso
int http_download_file_monitor(const char *url, const char *dst_path, DownloadProgress *prog, char *err, size_t err_sz);

// Helper simples de download (wrapper do monitor, sem progresso visual)
static inline int http_download_file(const char *url, const char *dst_path, char *err, size_t err_sz) {
    return http_download_file_monitor(url, dst_path, NULL, err, err_sz);
}