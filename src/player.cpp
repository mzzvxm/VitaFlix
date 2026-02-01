#include "player.hpp"

#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <math.h>
#include <malloc.h>

#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/sysmodule.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/avplayer.h>
#include <psp2/audioout.h>
#include <psp2/appmgr.h>
#include <psp2/io/stat.h>
#include <psp2/io/fcntl.h>
#include <psp2/power.h>

#include <vita2d.h>
#include <curl/curl.h>

#include "net.hpp"
#include "util.hpp"

// ============================================================================
// CONFIGURAÇÕES
// ============================================================================

#define PLAYER_AUDIO_SAMPLES        1024
#define PLAYER_USER_AGENT           "VitaFlix/1.0"
#define STREAM_BUFFER_SIZE          (2 * 1024 * 1024)
#define TEXTURE_MEMORY_ALIGNMENT    (256 * 1024)

#ifndef SCE_KERNEL_DEFAULT_PRIORITY_USER
#define SCE_KERNEL_DEFAULT_PRIORITY_USER 0x10000100
#endif

// ============================================================================
// UTILIDADES
// ============================================================================

static void set_err(char *err, size_t err_sz, const char *fmt, ...) {
    if (!err || err_sz == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, err_sz, fmt, ap);
    va_end(ap);
}

// ============================================================================
// STREAM READER
// ============================================================================

class StreamReader {
public:
    StreamReader() 
        : curl(NULL)
        , buffer(NULL)
        , total_size(0)
        , buf_start_pos(0)
        , buf_valid_len(0)
        , eof_reached(false)
        , last_error(200)
        , mtx(-1)
        , is_local_file(false)
        , local_fd(-1)
    {
        mtx = sceKernelCreateMutex("StreamReader", 0, 0, NULL);
    }

    ~StreamReader() {
        Close();
        if (mtx >= 0) {
            sceKernelDeleteMutex(mtx);
            mtx = -1;
        }
    }

    int32_t Open(const char *url);
    int32_t Close();
    int64_t ReadOffset(uint8_t *dst, uint64_t pos, uint32_t len);
    uint64_t GetSize();

private:
    void Lock() { sceKernelLockMutex(mtx, 1, NULL); }
    void Unlock() { sceKernelUnlockMutex(mtx, 1); }
    
    int32_t FillBuffer(uint64_t pos, uint32_t len);
    int32_t FillBufferLocal(uint64_t pos, uint32_t len);
    static size_t CurlWriteCallback(void *ptr, size_t size, size_t nmemb, void *userdata);
    static size_t CurlHeaderCallback(char *buffer, size_t size, size_t nitems, void *userdata);

    char url[1024];
    CURL *curl;
    uint8_t *buffer;
    uint64_t total_size;
    uint64_t buf_start_pos;
    uint32_t buf_valid_len;
    bool eof_reached;
    int32_t last_error;
    SceUID mtx;
    
    bool is_local_file;
    SceUID local_fd;
};

struct CurlReadContext {
    uint8_t *dest;
    size_t max_len;
    size_t written;
};

size_t StreamReader::CurlWriteCallback(void *ptr, size_t size, size_t nmemb, void *userdata) {
    size_t bytes = size * nmemb;
    CurlReadContext *ctx = (CurlReadContext *)userdata;
    
    if (ctx->written + bytes > ctx->max_len) {
        bytes = ctx->max_len - ctx->written;
    }
    
    if (bytes > 0) {
        memcpy(ctx->dest + ctx->written, ptr, bytes);
        ctx->written += bytes;
    }
    return size * nmemb;
}

size_t StreamReader::CurlHeaderCallback(char *buffer, size_t size, size_t nitems, void *userdata) {
    StreamReader *sr = (StreamReader *)userdata;
    size_t len = size * nitems;
    
    if (strncasecmp(buffer, "Content-Length:", 15) == 0) {
        char *p = buffer + 15;
        while (*p == ' ') p++;
        sr->total_size = strtoull(p, NULL, 10);
    }
    else if (strncasecmp(buffer, "Content-Range:", 14) == 0) {
        char *slash = strchr(buffer, '/');
        if (slash) {
            sr->total_size = strtoull(slash + 1, NULL, 10);
        }
    }
    
    return len;
}

int32_t StreamReader::Open(const char *url_str) {
    strncpy(url, url_str, sizeof(url) - 1);
    url[sizeof(url) - 1] = '\0';
    
    // Verifica se é arquivo local
    if (strncmp(url, "file://", 7) == 0 || url[0] == '/' || 
        strncmp(url, "ux0:", 4) == 0 || strncmp(url, "uma0:", 5) == 0) {
        
        is_local_file = true;
        const char *path = url;
        if (strncmp(url, "file://", 7) == 0) {
            path = url + 7;
        }
        
        local_fd = sceIoOpen(path, SCE_O_RDONLY, 0);
        if (local_fd < 0) {
            last_error = 404;
            return -1;
        }
        
        SceIoStat stat;
        if (sceIoGetstatByFd(local_fd, &stat) >= 0) {
            total_size = stat.st_size;
        }
        
        buffer = (uint8_t *)malloc(STREAM_BUFFER_SIZE);
        if (!buffer) {
            sceIoClose(local_fd);
            local_fd = -1;
            return -1;
        }
        
        buf_start_pos = 0;
        buf_valid_len = 0;
        last_error = 200;
        return 0;
    }
    
    // Stream HTTP/HTTPS
    curl = curl_easy_init();
    if (!curl) return -1;

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, PLAYER_USER_AGENT);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(curl, CURLOPT_TCP_KEEPALIVE, 1L);
    curl_easy_setopt(curl, CURLOPT_BUFFERSIZE, 64 * 1024);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, CurlHeaderCallback);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, this);
    
    CURLcode res = curl_easy_perform(curl);
    
    if (res != CURLE_OK || total_size == 0) {
        curl_easy_reset(curl);
        curl_easy_setopt(curl, CURLOPT_URL, url);
        curl_easy_setopt(curl, CURLOPT_RANGE, "0-0");
        curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, CurlHeaderCallback);
        curl_easy_setopt(curl, CURLOPT_HEADERDATA, this);
        CurlReadContext dummy_ctx = {NULL, 0, 0};
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, CurlWriteCallback);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &dummy_ctx);
        curl_easy_setopt(curl, CURLOPT_USERAGENT, PLAYER_USER_AGENT);
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
        curl_easy_perform(curl);
    }

    buffer = (uint8_t *)malloc(STREAM_BUFFER_SIZE);
    if (!buffer) {
        curl_easy_cleanup(curl);
        curl = NULL;
        return -1;
    }
    
    buf_start_pos = 0;
    buf_valid_len = 0;
    eof_reached = false;
    last_error = 200;

    return 0;
}

int32_t StreamReader::Close() {
    Lock();
    
    if (buffer) {
        free(buffer);
        buffer = NULL;
    }
    
    if (curl) {
        curl_easy_cleanup(curl);
        curl = NULL;
    }
    
    if (local_fd >= 0) {
        sceIoClose(local_fd);
        local_fd = -1;
    }
    
    Unlock();
    return 0;
}

int32_t StreamReader::FillBufferLocal(uint64_t pos, uint32_t len) {
    if (len > STREAM_BUFFER_SIZE) {
        len = STREAM_BUFFER_SIZE;
    }
    
    sceIoLseek(local_fd, pos, SCE_SEEK_SET);
    int32_t read_bytes = sceIoRead(local_fd, buffer, len);
    
    if (read_bytes > 0) {
        buf_start_pos = pos;
        buf_valid_len = read_bytes;
        if ((uint32_t)read_bytes < len) {
            eof_reached = true;
        }
        return read_bytes;
    }
    
    return -1;
}

int32_t StreamReader::FillBuffer(uint64_t pos, uint32_t len) {
    if (is_local_file) {
        return FillBufferLocal(pos, len);
    }
    
    if (len > STREAM_BUFFER_SIZE) {
        len = STREAM_BUFFER_SIZE;
    }

    char range[64];
    snprintf(range, sizeof(range), "%llu-%llu", pos, pos + len - 1);

    curl_easy_reset(curl);
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_RANGE, range);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, PLAYER_USER_AGENT);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(curl, CURLOPT_TCP_KEEPALIVE, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);

    CurlReadContext ctx;
    ctx.dest = buffer;
    ctx.max_len = len;
    ctx.written = 0;

    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, CurlWriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ctx);

    CURLcode res = curl_easy_perform(curl);
    
    if (res == CURLE_OK || res == CURLE_PARTIAL_FILE) {
        buf_start_pos = pos;
        buf_valid_len = (uint32_t)ctx.written;
        if (ctx.written < len) {
            eof_reached = true;
        }
        last_error = 200;
        return ctx.written;
    }
    
    last_error = 500;
    return -1;
}

int64_t StreamReader::ReadOffset(uint8_t *dst, uint64_t pos, uint32_t len) {
    if (!dst || len == 0) return 0;

    Lock();

    if (pos >= buf_start_pos && pos < (buf_start_pos + buf_valid_len)) {
        uint64_t offset = pos - buf_start_pos;
        uint32_t available = buf_valid_len - (uint32_t)offset;
        uint32_t to_copy = (len < available) ? len : available;
        
        memcpy(dst, buffer + offset, to_copy);
        
        if (to_copy == len) {
            Unlock();
            return len;
        }
        
        dst += to_copy;
        pos += to_copy;
        len -= to_copy;
    }

    if (total_size > 0 && pos >= total_size) {
        Unlock();
        return 0;
    }

    int32_t filled = FillBuffer(pos, STREAM_BUFFER_SIZE);
    if (filled <= 0) {
        Unlock();
        return 0;
    }

    uint32_t to_copy = (len < buf_valid_len) ? len : buf_valid_len;
    memcpy(dst, buffer, to_copy);

    Unlock();
    return to_copy;
}

uint64_t StreamReader::GetSize() {
    return total_size;
}

// ============================================================================
// CALLBACKS PARA SCEAVPLAYER
// ============================================================================

static StreamReader *g_stream_reader = NULL;

static int32_t av_file_open(void *obj_ptr, const char *filename) {
    printf("[FILE] av_file_open: %s\n", filename);
    
    if (!obj_ptr) {
        printf("[ERROR] av_file_open: obj_ptr é NULL!\n");
        return -1;
    }
    
    StreamReader **sr_ptr = (StreamReader **)obj_ptr;
    
    StreamReader *sr = new StreamReader();
    if (!sr) {
        printf("[ERROR] av_file_open: falha ao criar StreamReader\n");
        return -1;
    }
    
    if (sr->Open(filename) < 0) {
        printf("[ERROR] av_file_open: falha em Open()\n");
        delete sr;
        return -1;
    }
    
    *sr_ptr = sr;
    g_stream_reader = sr;
    
    printf("[FILE] av_file_open OK\n");
    return 0;
}

static int32_t av_file_close(void *obj_ptr) {
    printf("[FILE] av_file_close\n");
    
    if (!obj_ptr) return -1;
    
    StreamReader **sr_ptr = (StreamReader **)obj_ptr;
    if (!*sr_ptr) return -1;
    
    StreamReader *sr = *sr_ptr;
    sr->Close();
    delete sr;
    *sr_ptr = NULL;
    g_stream_reader = NULL;
    
    printf("[FILE] av_file_close OK\n");
    return 0;
}

static int32_t av_file_read_offset(void *obj_ptr, uint8_t *buffer, 
                                    uint64_t position, uint32_t length) {
    if (!obj_ptr || !buffer) return -1;
    
    StreamReader **sr_ptr = (StreamReader **)obj_ptr;
    if (!*sr_ptr) return -1;
    
    StreamReader *sr = *sr_ptr;
    return sr->ReadOffset(buffer, position, length);
}

static uint64_t av_file_size(void *obj_ptr) {
    if (!obj_ptr) return 0;
    
    StreamReader **sr_ptr = (StreamReader **)obj_ptr;
    if (!*sr_ptr) return 0;
    
    StreamReader *sr = *sr_ptr;
    uint64_t size = sr->GetSize();
    
    printf("[FILE] av_file_size: %llu bytes (%.1f MB)\n", 
           size, size / (1024.0 * 1024.0));
    
    return size;
}

// ============================================================================
// ALOCADORES DE MEMÓRIA (CORRIGIDOS)
// ============================================================================

static void *av_alloc(void *jumpback, uint32_t alignment, uint32_t size) {
    // CORREÇÃO: alignment pode ser 0
    if (alignment == 0) {
        alignment = 16;
    }
    
    void *ptr = memalign(alignment, size);
    
    if (!ptr) {
        printf("[ERROR] av_alloc falhou: size=%u, alignment=%u\n", size, alignment);
        return NULL;
    }
    
    // IMPORTANTE: Zera a memória
    memset(ptr, 0, size);
    
    printf("[DEBUG] av_alloc: %u bytes @ 0x%08X (align=%u)\n", size, ptr, alignment);
    return ptr;
}

static void av_free(void *jumpback, void *ptr) {
    if (!ptr) return;
    
    printf("[DEBUG] av_free: 0x%08X\n", ptr);
    free(ptr);
}

static void *av_alloc_texture(void *jumpback, uint32_t alignment, uint32_t size) {
    printf("[DEBUG] av_alloc_texture pedido: %u KB (align=%u)\n", 
           size / 1024, alignment);
    
    // CORREÇÃO: alignment mínimo
    if (alignment == 0) {
        alignment = TEXTURE_MEMORY_ALIGNMENT;
    } else if (alignment < TEXTURE_MEMORY_ALIGNMENT) {
        alignment = TEXTURE_MEMORY_ALIGNMENT;
    }
    
    // Arredonda size
    size = (size + alignment - 1) & ~(alignment - 1);
    
    // Verifica memória CDRAM disponível
    SceKernelFreeMemorySizeInfo mem_info;
    mem_info.size = sizeof(mem_info);
    sceKernelGetFreeMemorySize(&mem_info);
    
    printf("[DEBUG] CDRAM livre: %u KB, pedido: %u KB\n",
           mem_info.size_cdram / 1024, size / 1024);
    
    if (mem_info.size_cdram < size) {
        printf("[ERROR] CDRAM insuficiente!\n");
        return NULL;
    }
    
    SceKernelAllocMemBlockOpt opt;
    memset(&opt, 0, sizeof(opt));
    opt.size = sizeof(opt);
    opt.attr = SCE_KERNEL_ALLOC_MEMBLOCK_ATTR_HAS_ALIGNMENT;
    opt.alignment = alignment;
    
    SceUID memid = sceKernelAllocMemBlock(
        "AVPlayer_Tex",
        SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW,
        size,
        &opt
    );
    
    if (memid < 0) {
        printf("[ERROR] sceKernelAllocMemBlock falhou: 0x%08X\n", memid);
        return NULL;
    }
    
    void *base = NULL;
    int ret = sceKernelGetMemBlockBase(memid, &base);
    
    if (ret < 0 || !base) {
        printf("[ERROR] sceKernelGetMemBlockBase falhou: 0x%08X\n", ret);
        sceKernelFreeMemBlock(memid);
        return NULL;
    }
    
    // IMPORTANTE: Zera a memória da textura
    memset(base, 0, size);
    
    *((SceUID *)base) = memid;
    
    void *user_ptr = (void *)((uintptr_t)base + sizeof(SceUID));
    
    printf("[DEBUG] av_alloc_texture OK: %u KB @ 0x%08X (memid=0x%08X)\n",
           size / 1024, user_ptr, memid);
    
    return user_ptr;
}

static void av_free_texture(void *jumpback, void *ptr) {
    if (!ptr) return;
    
    void *base = (void *)((uintptr_t)ptr - sizeof(SceUID));
    SceUID memid = *((SceUID *)base);
    
    printf("[DEBUG] av_free_texture: 0x%08X (memid=0x%08X)\n", ptr, memid);
    
    sceKernelFreeMemBlock(memid);
}

// ============================================================================
// TESTE DE ALOCADORES
// ============================================================================

static int test_allocators() {
    printf("[TEST] Testando alocadores...\n");
    
    // Teste 1: Alocador normal
    void *test1 = av_alloc(NULL, 16, 1024);
    if (!test1) {
        printf("[TEST] FALHOU: av_alloc\n");
        return -1;
    }
    av_free(NULL, test1);
    printf("[TEST] av_alloc: OK\n");
    
    // Teste 2: Alocador de textura
    void *test2 = av_alloc_texture(NULL, 256 * 1024, 1024 * 1024);
    if (!test2) {
        printf("[TEST] FALHOU: av_alloc_texture\n");
        return -1;
    }
    av_free_texture(NULL, test2);
    printf("[TEST] av_alloc_texture: OK\n");
    
    printf("[TEST] Todos os alocadores funcionando!\n");
    return 0;
}

// ============================================================================
// THREAD DE ÁUDIO
// ============================================================================

struct AudioThreadContext {
    SceAvPlayerHandle player;
    volatile bool stop;
    int32_t audio_port;
    int32_t sample_rate;
    int32_t channels;
};

static int audio_thread_func(SceSize argc, void *argv) {
    AudioThreadContext *ctx = (AudioThreadContext *)argv;
    
    ctx->audio_port = sceAudioOutOpenPort(
        SCE_AUDIO_OUT_PORT_TYPE_MAIN,
        PLAYER_AUDIO_SAMPLES,
        48000,
        SCE_AUDIO_OUT_MODE_STEREO
    );
    
    if (ctx->audio_port < 0) {
        return -1;
    }

    ctx->sample_rate = 48000;
    ctx->channels = 2;

    int16_t *silence = (int16_t *)calloc(PLAYER_AUDIO_SAMPLES * 2, sizeof(int16_t));
    
    while (!ctx->stop) {
        if (sceAvPlayerIsActive(ctx->player)) {
            SceAvPlayerFrameInfo frame;
            memset(&frame, 0, sizeof(frame));
            
            if (sceAvPlayerGetAudioData(ctx->player, &frame)) {
                int32_t sr = frame.details.audio.sampleRate;
                int32_t ch = frame.details.audio.channelCount;
                
                if (sr > 0 && ch > 0 && (sr != ctx->sample_rate || ch != ctx->channels)) {
                    ctx->sample_rate = sr;
                    ctx->channels = ch;
                    sceAudioOutSetConfig(
                        ctx->audio_port,
                        PLAYER_AUDIO_SAMPLES,
                        sr,
                        (ch == 1) ? SCE_AUDIO_OUT_MODE_MONO : SCE_AUDIO_OUT_MODE_STEREO
                    );
                }
                
                sceAudioOutOutput(ctx->audio_port, frame.pData);
            } else {
                sceAudioOutOutput(ctx->audio_port, silence);
            }
        } else {
            sceKernelDelayThread(1000);
        }
    }
    
    free(silence);
    sceAudioOutReleasePort(ctx->audio_port);
    return 0;
}

// ============================================================================
// PLAYER PRINCIPAL
// ============================================================================

int player_play_embedded(const char *url, char *err, size_t err_sz) {
    if (!url || !url[0]) {
        set_err(err, err_sz, "URL vazia");
        return -1;
    }

    // Carrega módulos
    sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
    sceSysmoduleLoadModule(SCE_SYSMODULE_HTTP);
    sceSysmoduleLoadModule(SCE_SYSMODULE_SSL);
    sceSysmoduleLoadModule(SCE_SYSMODULE_AVPLAYER);

    // Verifica memória
    SceKernelFreeMemorySizeInfo mem_info;
    mem_info.size = sizeof(mem_info);
    sceKernelGetFreeMemorySize(&mem_info);
    
    printf("Memória USER: %u MB\n", mem_info.size_user / (1024 * 1024));
    printf("Memória CDRAM: %u MB\n", mem_info.size_cdram / (1024 * 1024));
    
    if (mem_info.size_user < 40 * 1024 * 1024) {
        set_err(err, err_sz, "Memória USER insuficiente: %u MB",
                mem_info.size_user / (1024 * 1024));
        return -1;
    }
    
    // Testa alocadores
    if (test_allocators() < 0) {
        set_err(err, err_sz, "Teste de alocadores falhou!");
        return -1;
    }

    // Inicializa SceAvPlayer
    SceAvPlayerInitData init;
    memset(&init, 0, sizeof(init));
    
    init.memoryReplacement.allocate = av_alloc;
    init.memoryReplacement.deallocate = av_free;
    init.memoryReplacement.allocateTexture = av_alloc_texture;
    init.memoryReplacement.deallocateTexture = av_free_texture;
    
    // IMPORTANTE: Inicializa g_stream_reader como NULL
    g_stream_reader = NULL;
    
    init.fileReplacement.objectPointer = &g_stream_reader;
    init.fileReplacement.open = av_file_open;
    init.fileReplacement.close = av_file_close;
    init.fileReplacement.readOffset = av_file_read_offset;
    init.fileReplacement.size = av_file_size;
    
    init.basePriority = SCE_KERNEL_DEFAULT_PRIORITY_USER;
    init.numOutputVideoFrameBuffers = 2;
    init.autoStart = 0;
    init.debugLevel = 0;

    printf("Chamando sceAvPlayerInit...\n");
    SceAvPlayerHandle player = sceAvPlayerInit(&init);
    
    if (player <= 0) {
        set_err(err, err_sz, "sceAvPlayerInit falhou: 0x%08X", player);
        return -1;
    }
    
    printf("sceAvPlayerInit OK! handle=0x%08X\n", player);

    // Adiciona fonte
    printf("Adicionando fonte: %s\n", url);
    int32_t ret = sceAvPlayerAddSource(player, url);
    if (ret < 0) {
        set_err(err, err_sz, "sceAvPlayerAddSource falhou: 0x%08X", ret);
        sceAvPlayerClose(player);
        return -1;
    }
    
    printf("Fonte adicionada com sucesso!\n");

    // Cria thread de áudio
    AudioThreadContext audio_ctx;
    memset(&audio_ctx, 0, sizeof(audio_ctx));
    audio_ctx.player = player;
    audio_ctx.stop = false;
    
    SceUID audio_thread = sceKernelCreateThread(
        "vflix_audio",
        audio_thread_func,
        SCE_KERNEL_DEFAULT_PRIORITY_USER - 10,
        0x10000,
        0, 0, NULL
    );
    
    if (audio_thread >= 0) {
        sceKernelStartThread(audio_thread, sizeof(audio_ctx), &audio_ctx);
    }

    sceKernelDelayThread(100000);
    
    ret = sceAvPlayerStart(player);
    if (ret < 0) {
        set_err(err, err_sz, "sceAvPlayerStart falhou: 0x%08X", ret);
        audio_ctx.stop = true;
        if (audio_thread >= 0) {
            sceKernelWaitThreadEnd(audio_thread, NULL, NULL);
            sceKernelDeleteThread(audio_thread);
        }
        sceAvPlayerClose(player);
        return -1;
    }

    // Loop de renderização
    vita2d_texture *tex = NULL;
    int32_t tex_w = 0, tex_h = 0;
    SceCtrlData pad;
    bool buffering = true;
    uint32_t buffering_frames = 0;
    bool is_paused = false;

    while (1) {
        sceCtrlPeekBufferPositive(0, &pad, 1);
        
        if (pad.buttons & SCE_CTRL_CIRCLE) {
            break;
        }
        
        if (pad.buttons & SCE_CTRL_CROSS) {
            if (!is_paused) {
                sceAvPlayerPause(player);
                is_paused = true;
            }
            sceKernelDelayThread(200000);
        }
        
        if (pad.buttons & SCE_CTRL_TRIANGLE) {
            if (is_paused) {
                sceAvPlayerResume(player);
                is_paused = false;
            }
            sceKernelDelayThread(200000);
        }

        if (sceAvPlayerIsActive(player)) {
            SceAvPlayerFrameInfo frame;
            memset(&frame, 0, sizeof(frame));
            
            if (sceAvPlayerGetVideoData(player, &frame)) {
                buffering = false;
                buffering_frames = 0;
                
                int32_t w = frame.details.video.width;
                int32_t h = frame.details.video.height;
                
                if (w > 0 && h > 0 && (!tex || w != tex_w || h != tex_h)) {
                    if (tex) {
                        vita2d_free_texture(tex);
                    }
                    tex = vita2d_create_empty_texture_format(
                        w, h,
                        SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR
                    );
                    tex_w = w;
                    tex_h = h;
                }
                
                if (tex && frame.pData) {
                    void *tdata = vita2d_texture_get_datap(tex);
                    memcpy(tdata, frame.pData, tex_w * tex_h * 4);
                }
            } else {
                buffering = true;
                buffering_frames++;
            }
        } else {
            break;
        }

        vita2d_start_drawing();
        vita2d_clear_screen();
        
        if (tex && !buffering) {
            float scale_w = 960.0f / tex_w;
            float scale_h = 544.0f / tex_h;
            float scale = (scale_w < scale_h) ? scale_w : scale_h;
            
            float draw_w = tex_w * scale;
            float draw_h = tex_h * scale;
            float x = (960.0f - draw_w) / 2.0f;
            float y = (544.0f - draw_h) / 2.0f;
            
            vita2d_draw_texture_scale(tex, x, y, scale, scale);
        }
        
        if (buffering && buffering_frames > 5) {
            util_font_draw(960/2 - 60, 544/2, 1.2f, 0xFFFFFFFF, "Carregando...");
        }
        
        if (is_paused) {
            util_font_draw(960/2 - 40, 544/2 + 40, 1.0f, 0xFFFFFF00, "PAUSADO");
        }

        vita2d_end_drawing();
        vita2d_swap_buffers();
    }

    // Limpeza
    audio_ctx.stop = true;
    if (audio_thread >= 0) {
        sceKernelWaitThreadEnd(audio_thread, NULL, NULL);
        sceKernelDeleteThread(audio_thread);
    }
    
    if (tex) {
        vita2d_free_texture(tex);
    }
    
    sceAvPlayerStop(player);
    sceAvPlayerClose(player);

    return 0;
}

// ============================================================================
// DOWNLOAD E PLAY
// ============================================================================

int player_download_and_play_external(const char *url, const char *dst_path, char *err, size_t err_sz) {
    if (!url || !url[0]) {
        set_err(err, err_sz, "URL vazia");
        return -1;
    }
    
    sceIoMkdir("ux0:download", 0777);
    
    char final_path[256];
    snprintf(final_path, sizeof(final_path), "ux0:download/video.mp4");
    
    DownloadProgress prog = {0};
    char dl_err[256] = {0};
    
    SceUID thread = sceKernelCreateThread(
        "dl_worker",
        [](SceSize argc, void *argv) -> int {
            struct DLCtx {
                const char *url;
                const char *path;
                DownloadProgress *prog;
                char *err;
                size_t err_sz;
            };
            DLCtx *ctx = (DLCtx *)argv;
            
            int rc = http_download_file_monitor(
                ctx->url, ctx->path, ctx->prog, ctx->err, ctx->err_sz
            );
            
            if (ctx->prog) {
                ctx->prog->done = (rc == 0) ? 1 : -1;
            }
            
            return 0;
        },
        SCE_KERNEL_DEFAULT_PRIORITY_USER,
        0x10000, 0, 0, NULL
    );
    
    struct {
        const char *url;
        const char *path;
        DownloadProgress *prog;
        char *err;
        size_t err_sz;
    } dl_ctx = {url, final_path, &prog, dl_err, sizeof(dl_err)};
    
    sceKernelStartThread(thread, sizeof(dl_ctx), &dl_ctx);
    
    SceCtrlData pad;
    while (1) {
        sceCtrlPeekBufferPositive(0, &pad, 1);
        if (pad.buttons & SCE_CTRL_CIRCLE) {
            prog.cancel = 1;
        }

        vita2d_start_drawing();
        vita2d_clear_screen();
        
        vita2d_draw_rectangle(100, 200, 760, 144, 0xFF202020);
        
        if (prog.done == 0) {
            util_font_draw(120, 240, 1.0f, 0xFFFFFFFF, 
                "Baixando: %.1f MB / %.1f MB", 
                prog.dlnow / (1024.0 * 1024.0),
                prog.dltotal / (1024.0 * 1024.0)
            );
            
            if (prog.dltotal > 0) {
                float p = (float)(prog.dlnow / prog.dltotal);
                vita2d_draw_rectangle(120, 280, 720 * p, 20, 0xFF00FF00);
            }
            
            util_font_draw(120, 330, 0.8f, 0xFFAAAAAA, "O - Cancelar");
        } 
        else if (prog.done == 1) {
            util_font_draw(120, 240, 1.0f, 0xFF00FF00, "Download concluído!");
            util_font_draw(120, 280, 0.9f, 0xFFFFFFFF, "Salvo em:");
            util_font_draw(120, 310, 0.8f, 0xFFCCCCCC, final_path);
            util_font_draw(120, 360, 0.8f, 0xFF00FFFF, "X - Fechar");
            
            if (pad.buttons & SCE_CTRL_CROSS) break;
        } 
        else {
            util_font_draw(120, 240, 1.0f, 0xFFFF0000, "Erro no download!");
            util_font_draw(120, 280, 0.8f, 0xFFFFFFFF, dl_err);
            util_font_draw(120, 330, 0.8f, 0xFF00FFFF, "X - Fechar");
            
            if (pad.buttons & SCE_CTRL_CROSS) break;
        }

        vita2d_end_drawing();
        vita2d_swap_buffers();
    }
    
    sceKernelWaitThreadEnd(thread, NULL, NULL);
    sceKernelDeleteThread(thread);
    
    return (prog.done == 1) ? 0 : -1;
}

int player_play_external(const char *local_path, char *err, size_t err_sz) {
    set_err(err, err_sz, "Use o VitaShell para abrir o arquivo");
    return -1;
}