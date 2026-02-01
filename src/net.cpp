#include "net.hpp"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <psp2/sysmodule.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>

#include <curl/curl.h>

typedef struct {
    char *data;
    size_t size;
} Memory;

static void *g_net_mem = NULL;
static int g_net_inited = 0;

static size_t write_mem_cb(void *contents, size_t size, size_t nmemb, void *userp) {
    size_t realsize = size * nmemb;
    Memory *mem = (Memory *)userp;
    if (!mem) return 0;

    char *ptr = (char *)realloc(mem->data, mem->size + realsize + 1);
    if (!ptr) return 0;

    mem->data = ptr;
    memcpy(&(mem->data[mem->size]), contents, realsize);
    mem->size += realsize;
    mem->data[mem->size] = 0;

    return realsize;
}

int net_init(void) {
    if (g_net_inited) return 0;

    sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
    sceSysmoduleLoadModule(SCE_SYSMODULE_HTTP);
    sceSysmoduleLoadModule(SCE_SYSMODULE_SSL);

    SceNetInitParam initparam;
    memset(&initparam, 0, sizeof(initparam));

    const int net_size = 1024 * 1024;
    g_net_mem = malloc(net_size);
    if (!g_net_mem) return -1;

    initparam.memory = g_net_mem;
    initparam.size = net_size;
    initparam.flags = 0;

    int rc = sceNetInit(&initparam);
    if (rc < 0) return rc;

    rc = sceNetCtlInit();
    if (rc < 0) return rc;

    curl_global_init(CURL_GLOBAL_DEFAULT);

    g_net_inited = 1;
    return 0;
}

void net_term(void) {
    if (!g_net_inited) return;

    curl_global_cleanup();
    sceNetCtlTerm();
    sceNetTerm();
    free(g_net_mem);
    g_net_mem = NULL;
    sceSysmoduleUnloadModule(SCE_SYSMODULE_SSL);
    sceSysmoduleUnloadModule(SCE_SYSMODULE_HTTP);
    sceSysmoduleUnloadModule(SCE_SYSMODULE_NET);

    g_net_inited = 0;
}

int http_get_to_mem(const char *url, char **out_buf, size_t *out_size, char *err, size_t err_sz) {
    if (!url || !out_buf || !out_size) return -1;

    CURL *curl = curl_easy_init();
    if (!curl) return -1;

    Memory chunk;
    chunk.data = (char *)malloc(1);
    chunk.size = 0;

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_mem_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, (void *)&chunk);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "VitaFlix/1.0");

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK) {
        if (err && err_sz) snprintf(err, err_sz, "CURL error: %s", curl_easy_strerror(res));
        curl_easy_cleanup(curl);
        free(chunk.data);
        return -1;
    }

    curl_easy_cleanup(curl);
    *out_buf = chunk.data;
    *out_size = chunk.size;
    return 0;
}

// ---------------------------------------------------------
// MONITOR DE DOWNLOAD
// ---------------------------------------------------------
static int progress_callback(void *clientp, double dltotal, double dlnow, double ultotal, double ulnow) {
    (void)ultotal; (void)ulnow;
    DownloadProgress *p = (DownloadProgress *)clientp;
    if (p) {
        p->dlnow = dlnow;
        p->dltotal = dltotal;
        if (p->cancel) return 1;
    }
    return 0;
}

static size_t file_write_cb(void *ptr, size_t size, size_t nmemb, void *stream) {
    return fwrite(ptr, size, nmemb, (FILE *)stream);
}

int http_download_file_monitor(const char *url, const char *dst_path, DownloadProgress *prog, char *err, size_t err_sz) {
    if (!url || !dst_path) return -1;

    CURL *curl = curl_easy_init();
    if (!curl) {
        if (err && err_sz) snprintf(err, err_sz, "Falha init Curl");
        return -1;
    }

    FILE *fp = fopen(dst_path, "wb");
    if (!fp) {
        if (err && err_sz) snprintf(err, err_sz, "Falha ao abrir: %s", dst_path);
        curl_easy_cleanup(curl);
        return -1;
    }

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, file_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, fp);
    
    // Configura Progresso
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_PROGRESSFUNCTION, progress_callback);
    curl_easy_setopt(curl, CURLOPT_PROGRESSDATA, prog);

    curl_easy_setopt(curl, CURLOPT_USERAGENT, "VitaFlix/1.0");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 10L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 60L);

    CURLcode res = curl_easy_perform(curl);
    fclose(fp);

    if (res != CURLE_OK) {
        remove(dst_path);
        if (err && err_sz) snprintf(err, err_sz, "CURL error: %s", curl_easy_strerror(res));
        curl_easy_cleanup(curl);
        return -1;
    }

    curl_easy_cleanup(curl);
    return 0;
}