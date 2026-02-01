#include "bgdl.hpp"

#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/sysmem.h>
#include <taihen.h>
#include <cstring>
#include <cstdio>
#include <vector>
#include <memory>

// =================================================================================
// 1. ENGENHARIA REVERSA DAS ESTRUTURAS (IPMI / SceShellSvc)
// Adaptado de NetStream e PKGJ para rodar sem PAF headers.
// =================================================================================

typedef struct ipmi_download_param {
    int type[2];
    char unk_0x08[0x68];
    char url[0x800];
    char icon_path[0x100];
    char title[0x33A];
    char license_path[0x100];
    char unk_0xDAA[0x16];
} ipmi_download_param;

typedef struct sce_ipmi_download_param {
    union {
        struct {
            uint32_t* ptr_to_dc0_ptr;
            uint32_t* ptr_to_2e0_ptr;
            uint32_t unk_1; // 2
            uint32_t unk_2; //-1
            uint32_t unk_3; // 0
            ipmi_download_param* addr_DC0;
            uint32_t sizeDC0;
        } init;

        struct {
            int32_t* result;
            uint32_t unk_2; // 0
            uint32_t unk_3; // 0
            uint32_t unk_4; // 1
            uint32_t unk_5; // 0
            uint32_t unk_6;
            uint32_t unk_7; // 0x00000A0A
        } state;
    };
    void* addr_2E0;
    uint32_t size2E0;
    uint32_t unk_4;
    uint32_t* pBgdlId; // points to -1
    uint32_t unk_5; // 4
    int32_t* result; // points to 1
    uint32_t unk_4_2;
    uint32_t shell_func_8;
} sce_ipmi_download_param;

typedef struct shellsvc_init_struct {
    uint32_t unk_0;
    char name[0x10];
    void* unk_ptr;
    uint32_t unk_1;
    uint32_t size1;
    uint32_t size2;
    uint32_t unk_2;
    uint32_t unk_3;
    uint32_t unk_4;
    uint32_t unk_5;
    char padding[0x84];
    uint32_t unk_7;
    uint32_t unk_8;
    void* unk_ptr_2;
    char padding2[0x88];
} shellsvc_init_struct;

typedef struct scedownload_class_header {
    uint32_t unk0;
    uint32_t unk1;
    uint32_t unk2;
    uint32_t** func_table;
    uint32_t unk3;
    uint32_t* bufC4;
    uint32_t* buf10000;
} scedownload_class_header;

// Typedefs para as funções virtuais do objeto SceDownload
typedef int (*SceDownloadInit)(uint32_t**, void*, int, shellsvc_init_struct*, int);
typedef int (*SceDownloadChangeState)(uint32_t**, int, void*, int, sce_ipmi_download_param);

typedef struct scedownload_class {
    shellsvc_init_struct init_header;
    scedownload_class_header* class_header;
    SceDownloadInit init;
    SceDownloadChangeState change_state;
} scedownload_class;

// Ponteiros para as funções exportadas pelo SceShellSvc
static int (*_SceIpmi_4E255C31)(const char* name, int unk) = NULL;
static int (*_SceIpmi_B282B430)(uint32_t***, const char*, scedownload_class_header*, uint32_t*) = NULL;

static bool g_imports_loaded = false;

// =================================================================================
// 2. IMPLEMENTAÇÃO (IPMI Logic)
// =================================================================================

static int load_shellsvc_imports() {
    if (g_imports_loaded) return 0;

    // Carrega libshellsvc (necessária para downloads de sistema)
    sceKernelLoadStartModule("vs0:sys/external/libshellsvc.suprx", 0, NULL, 0, NULL, NULL);

    // Resolve as funções via NID (Engenharia reversa do PKGJ/NetStream)
    if (taiGetModuleExportFunc("SceShellSvc", 0xF4E34EDB, 0x4E255C31, (uintptr_t*)&_SceIpmi_4E255C31) < 0) return -1;
    if (taiGetModuleExportFunc("SceShellSvc", 0xF4E34EDB, 0xB282B430, (uintptr_t*)&_SceIpmi_B282B430) < 0) return -2;

    g_imports_loaded = true;
    return 0;
}

static int init_download_class(scedownload_class* obj) {
    if (!obj || !_SceIpmi_4E255C31 || !_SceIpmi_B282B430) return -1;

    memset(obj, 0, sizeof(scedownload_class));
    strncpy(obj->init_header.name, "SceDownload", 0x10);
    obj->init_header.unk_1 = 1;
    obj->init_header.size1 = 0x1E00;
    obj->init_header.size2 = 0x1E00;
    obj->init_header.unk_2 = 1;
    obj->init_header.unk_3 = 0x0F00;
    obj->init_header.unk_4 = 0x0F00;
    obj->init_header.unk_5 = 1;
    obj->init_header.unk_7 = 2;
    obj->init_header.unk_8 = -1;

    int res = _SceIpmi_4E255C31((char*)&(obj->init_header.name), 0x1E00);
    if (res != 0xc4) return -10;

    // Alocação manual substituindo o "new char[]" do C++ puro
    obj->class_header = (scedownload_class_header*)malloc(sizeof(scedownload_class_header));
    memset(obj->class_header, 0, sizeof(scedownload_class_header));

    obj->class_header->bufC4 = (uint32_t*)calloc(1, res);
    obj->class_header->buf10000 = (uint32_t*)calloc(1, 0x1000);

    res = _SceIpmi_B282B430(
        &(obj->class_header->func_table),
        (char*)&(obj->init_header.name),
        obj->class_header,
        obj->class_header->buf10000
    );
    if (res != 0) return -11;

    // Pega os ponteiros da vtable
    obj->init = (SceDownloadInit)(*(obj->class_header->func_table))[1];
    obj->change_state = (SceDownloadChangeState)(*(obj->class_header->func_table))[5];

    res = obj->init(
        obj->class_header->func_table,
        *(obj->class_header->func_table),
        0x14,
        &(obj->init_header),
        2
    );
    
    return res;
}

static void free_download_class(scedownload_class* obj) {
    if (!obj) return;
    if (obj->class_header) {
        if (obj->class_header->bufC4) free(obj->class_header->bufC4);
        if (obj->class_header->buf10000) free(obj->class_header->buf10000);
        free(obj->class_header);
    }
}

// =================================================================================
// 3. API PÚBLICA (Wrapper)
// =================================================================================

int bgdl_start(const std::string& title, const std::string& url, const std::string& filename) {
    if (load_shellsvc_imports() < 0) return -99;

    scedownload_class dl_obj;
    if (init_download_class(&dl_obj) < 0) {
        free_download_class(&dl_obj);
        return -100;
    }

    int32_t result = 0;
    int32_t bgdlid = 1;

    sce_ipmi_download_param params;
    memset(&params, 0, sizeof(params));

    // Configura ponteiros IPMI
    params.init.ptr_to_dc0_ptr = (uint32_t*)&params.init.addr_DC0;
    params.init.ptr_to_2e0_ptr = (uint32_t*)&params.addr_2E0;
    params.init.unk_1 = 2;
    params.init.unk_2 = -1;
    params.init.unk_3 = 0;

    // Buffer DC0 (Dados principais)
    params.init.sizeDC0 = 0xDC0;
    std::vector<uint8_t> buf_dc0(params.init.sizeDC0);
    params.init.addr_DC0 = (ipmi_download_param*)buf_dc0.data();

    // Buffer 2E0 (Auxiliar)
    params.size2E0 = 0x2E0;
    std::vector<uint8_t> buf_2e0(params.size2E0);
    params.addr_2E0 = buf_2e0.data();

    params.pBgdlId = (uint32_t*)&bgdlid;
    params.unk_5 = 4;
    params.result = &result;
    params.shell_func_8 = (*(dl_obj.class_header->func_table))[8];

    // --- PREENCHIMENTO DOS DADOS DE DOWNLOAD ---
    
    // Título e URL
    strncpy((char*)params.init.addr_DC0->title, title.c_str(), 0x33A - 1);
    strncpy((char*)params.init.addr_DC0->url, url.c_str(), 0x800 - 1);
    
    // Ícone (Padrão do VitaFlix)
    strncpy((char*)params.init.addr_DC0->icon_path, "ux0:app/FLIX00001/sce_sys/icon0.png", 0x100 - 1);
    
    // Caminho do arquivo (O NetStream usa isso como destino)
    // Se for arquivo genérico, o sistema pode baixar para ux0:download automaticamente.
    // Vamos tentar setar o nome.
    // NOTA: Para arquivos genéricos (Type 0), o 'filename' pode ser ignorado pelo sistema
    // e ele salvar na pasta padrão de downloads, mas vale tentar.
    // strncpy((char*)params.init.addr_DC0->license_path, filename.c_str(), 0x100 - 1);

    // TIPO DE DOWNLOAD:
    // 0 = Genérico (Arquivo)
    // 0x16 = Jogo (Requer licença)
    params.init.addr_DC0->type[0] = 0; 
    params.init.addr_DC0->type[1] = 0;

    // --- EXECUÇÃO DO COMANDO ---

    // 1. Iniciar tarefa
    int res = dl_obj.change_state(
        dl_obj.class_header->func_table,
        0x12340012, // CMD_START
        params.init.ptr_to_dc0_ptr,
        1,
        params
    );

    if (res >= 0 && result >= 0) {
        // 2. Confirmar início (Commit)
        memset(&params, 0, sizeof(params));
        params.state.result = &result;
        params.state.unk_4 = 1;
        params.state.unk_7 = 0x00000A0A;

        res = dl_obj.change_state(
            dl_obj.class_header->func_table, 
            0x12340007, // CMD_COMMIT
            0, 
            0, 
            params
        );
    }

    free_download_class(&dl_obj);
    
    if (res < 0) return res;
    if (result < 0) return result;
    
    return 0; // Sucesso!
}