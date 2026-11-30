// LK2 deko3d proof of concept (phase 2). Loads every precompiled game shader (romfs:/game/*.dksh,
// built on the PC by scripts/deko3d_shaders.py with uam), draws each fragment shader into a grid cell
// with a test vertex shader, a test texture and a test GXFragment uniform block, and logs the
// timings to sdmc:/switch/lk2-deko3d-poc.log. Based on devkitPro's deko_basic example.
#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <deko3d.h>
#include <switch.h>

#define FB_NUM 2
#define FB_WIDTH 1280
#define FB_HEIGHT 720
#define CODEMEMSIZE (2 * 1024 * 1024)
#define CMDMEMSIZE (256 * 1024)
#define MAX_SHADERS 256
#define TEX_SIZE 16

static DkDevice device;
static DkMemBlock fbMem, codeMem, cmdMem, dataMem, imageMem;
static DkImage framebuffers[FB_NUM], texture;
static DkSwapchain swapchain;
static DkCmdBuf cmdbuf;
static DkCmdList cmdsBind[FB_NUM], cmdsRender;
static DkQueue queue;
static uint32_t codeOffset;
static DkShader testVertex, gameShaders[MAX_SHADERS];
static int gameStage[MAX_SHADERS]; // 0 vertex, 1 fragment
static unsigned gameCount, vertexCount, fragmentCount, failedCount;
static FILE* logFile;

static double ms(u64 ticks) { return (double)armTicksToNs(ticks) / 1e6; }

static void logf_(const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    if (logFile) { vfprintf(logFile, fmt, a); fflush(logFile); }
    va_end(a);
}

static bool loadShader(DkShader* shader, const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    uint32_t size = ftell(f);
    rewind(f);
    if (codeOffset + size > CODEMEMSIZE) { fclose(f); return false; }
    uint32_t at = codeOffset;
    codeOffset += (size + DK_SHADER_CODE_ALIGNMENT - 1) & ~(DK_SHADER_CODE_ALIGNMENT - 1);
    bool ok = fread((uint8_t*)dkMemBlockGetCpuAddr(codeMem) + at, size, 1, f) == 1;
    fclose(f);
    if (!ok) return false;
    DkShaderMaker maker;
    dkShaderMakerDefaults(&maker, codeMem, at);
    dkShaderInitialize(shader, &maker);
    return true;
}

static DkMemBlock makeBlock(uint32_t size, uint32_t flags) {
    DkMemBlockMaker m;
    dkMemBlockMakerDefaults(&m, device, (size + DK_MEMBLOCK_ALIGNMENT - 1) & ~(DK_MEMBLOCK_ALIGNMENT - 1));
    m.flags = flags;
    return dkMemBlockCreate(&m);
}

static void initialize(void) {
    DkDeviceMaker deviceMaker;
    dkDeviceMakerDefaults(&deviceMaker);
    device = dkDeviceCreate(&deviceMaker);

    DkImageLayoutMaker lm;
    dkImageLayoutMakerDefaults(&lm, device);
    lm.flags = DkImageFlags_UsageRender | DkImageFlags_UsagePresent | DkImageFlags_HwCompression;
    lm.format = DkImageFormat_RGBA8_Unorm;
    lm.dimensions[0] = FB_WIDTH;
    lm.dimensions[1] = FB_HEIGHT;
    DkImageLayout fbLayout;
    dkImageLayoutInitialize(&fbLayout, &lm);
    uint32_t fbAlign = dkImageLayoutGetAlignment(&fbLayout);
    uint32_t fbSize = (dkImageLayoutGetSize(&fbLayout) + fbAlign - 1) & ~(fbAlign - 1);
    fbMem = makeBlock(FB_NUM * fbSize, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    DkImage const* images[FB_NUM];
    for (unsigned i = 0; i < FB_NUM; ++i) {
        images[i] = &framebuffers[i];
        dkImageInitialize(&framebuffers[i], &fbLayout, fbMem, i * fbSize);
    }
    DkSwapchainMaker sm;
    dkSwapchainMakerDefaults(&sm, device, nwindowGetDefault(), images, FB_NUM);
    swapchain = dkSwapchainCreate(&sm);

    codeMem = makeBlock(CODEMEMSIZE, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code);
    codeOffset = 0;
    loadShader(&testVertex, "romfs:/shaders/poc_vsh.dksh");

    // Every precompiled game shader: the time a deko3d renderer would spend at start instead of
    // Mesa's prewarm (5-7 s for the same programs).
    u64 start = armGetSystemTick();
    DIR* dir = opendir("romfs:/game");
    struct dirent* e;
    while (dir && (e = readdir(dir)) && gameCount < MAX_SHADERS) {
        const char* n = e->d_name;
        size_t len = strlen(n);
        if (len < 6 || strcmp(n + len - 5, ".dksh")) continue;
        char path[512];
        snprintf(path, sizeof path, "romfs:/game/%s", n);
        if (!loadShader(&gameShaders[gameCount], path)) { ++failedCount; continue; }
        gameStage[gameCount] = strncmp(n, "frag", 4) == 0;
        if (gameStage[gameCount]) ++fragmentCount; else ++vertexCount;
        ++gameCount;
    }
    if (dir) closedir(dir);
    double loadMs = ms(armGetSystemTick() - start);
    logf_("SHADERS loaded=%u vertex=%u fragment=%u failed=%u code_bytes=%u load_ms=%.2f\n", gameCount, vertexCount,
          fragmentCount, failedCount, codeOffset, loadMs);

    cmdMem = makeBlock(CMDMEMSIZE, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    DkCmdBufMaker cm;
    dkCmdBufMakerDefaults(&cm, device);
    cmdbuf = dkCmdBufCreate(&cm);
    dkCmdBufAddMemory(cmdbuf, cmdMem, 0, CMDMEMSIZE);

    DkQueueMaker qm;
    dkQueueMakerDefaults(&qm, device);
    qm.flags = DkQueueFlags_Graphics;
    queue = dkQueueCreate(&qm);

    // Test texture (checkerboard), its descriptors and the GXFragment block (binding 4).
    dkImageLayoutMakerDefaults(&lm, device);
    lm.format = DkImageFormat_RGBA8_Unorm;
    lm.dimensions[0] = TEX_SIZE;
    lm.dimensions[1] = TEX_SIZE;
    DkImageLayout texLayout;
    dkImageLayoutInitialize(&texLayout, &lm);
    imageMem = makeBlock(dkImageLayoutGetSize(&texLayout), DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    dkImageInitialize(&texture, &texLayout, imageMem, 0);

    // dataMem: 0 staging texels, 0x1000 image descriptor, 0x1100 sampler descriptor, 0x2000 uniforms.
    dataMem = makeBlock(0x4000, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    uint8_t* cpu = (uint8_t*)dkMemBlockGetCpuAddr(dataMem);
    DkGpuAddr gpu = dkMemBlockGetGpuAddr(dataMem);
    for (int y = 0; y < TEX_SIZE; ++y)
        for (int x = 0; x < TEX_SIZE; ++x) {
            uint8_t* t = cpu + (y * TEX_SIZE + x) * 4;
            bool on = ((x >> 2) ^ (y >> 2)) & 1;
            t[0] = on ? 240 : 40; t[1] = (uint8_t)(x * 16); t[2] = (uint8_t)(y * 16); t[3] = on ? 255 : 128;
        }
    DkImageView view;
    dkImageViewDefaults(&view, &texture);
    DkImageDescriptor* imageDesc = (DkImageDescriptor*)(cpu + 0x1000);
    dkImageDescriptorInitialize(imageDesc, &view, false, false);
    DkSampler sampler;
    dkSamplerDefaults(&sampler);
    sampler.wrapMode[0] = sampler.wrapMode[1] = DkWrapMode_Repeat;
    DkSamplerDescriptor* samplerDesc = (DkSamplerDescriptor*)(cpu + 0x1100);
    dkSamplerDescriptorInitialize(samplerDesc, &sampler);
    float* u = (float*)(cpu + 0x2000);
    memset(u, 0, 0x1000);
    for (int i = 0; i < 16; ++i) u[i] = 0.5f;                                 // uGxTevKonst[4]
    for (int i = 0; i < 16; ++i) { u[20 + i * 4] = 1.0f; u[21 + i * 4] = 1.0f; } // uGxCoordinateScale[16]

    DkCopyBuf src = {gpu, 0, 0};
    DkImageRect rect = {0, 0, 0, TEX_SIZE, TEX_SIZE, 1};
    dkCmdBufCopyBufferToImage(cmdbuf, &src, &view, &rect, 0);
    dkCmdBufBarrier(cmdbuf, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
    dkQueueSubmitCommands(queue, dkCmdBufFinishList(cmdbuf));
    dkQueueWaitIdle(queue);

    for (unsigned i = 0; i < FB_NUM; ++i) {
        DkImageView fb;
        dkImageViewDefaults(&fb, &framebuffers[i]);
        dkCmdBufBindRenderTarget(cmdbuf, &fb, NULL);
        cmdsBind[i] = dkCmdBufFinishList(cmdbuf);
    }

    DkRasterizerState rs;
    DkColorState cs;
    DkColorWriteState cws;
    dkRasterizerStateDefaults(&rs);
    rs.cullMode = DkFace_None;
    dkColorStateDefaults(&cs);
    dkColorWriteStateDefaults(&cws);
    DkViewport full = {0, 0, FB_WIDTH, FB_HEIGHT, 0, 1};
    DkScissor fullScissor = {0, 0, FB_WIDTH, FB_HEIGHT};
    dkCmdBufSetViewports(cmdbuf, 0, &full, 1);
    dkCmdBufSetScissors(cmdbuf, 0, &fullScissor, 1);
    dkCmdBufClearColorFloat(cmdbuf, 0, DkColorMask_RGBA, 0.05f, 0.05f, 0.08f, 1.0f);
    dkCmdBufBindRasterizerState(cmdbuf, &rs);
    dkCmdBufBindColorState(cmdbuf, &cs);
    dkCmdBufBindColorWriteState(cmdbuf, &cws);
    dkCmdBufBindImageDescriptorSet(cmdbuf, gpu + 0x1000, 1);
    dkCmdBufBindSamplerDescriptorSet(cmdbuf, gpu + 0x1100, 1);
    DkResHandle handles[8];
    for (int i = 0; i < 8; ++i) handles[i] = dkMakeTextureHandle(0, 0);
    dkCmdBufBindTextures(cmdbuf, DkStage_Fragment, 0, handles, 8);
    dkCmdBufBindUniformBuffer(cmdbuf, DkStage_Fragment, 4, gpu + 0x2000, 0x1000);
    // One grid cell per fragment shader (10 x 6 cells).
    unsigned cell = 0;
    const int cols = 10, rows = 6, cw = FB_WIDTH / cols, ch = FB_HEIGHT / rows;
    for (unsigned i = 0; i < gameCount; ++i) {
        if (!gameStage[i]) continue;
        int cx = (int)(cell % cols), cy = (int)(cell / cols);
        if (cy >= rows) break;
        DkViewport v = {(float)(cx * cw + 2), (float)(cy * ch + 2), (float)(cw - 4), (float)(ch - 4), 0, 1};
        DkScissor s = {(uint32_t)(cx * cw + 2), (uint32_t)(cy * ch + 2), (uint32_t)(cw - 4), (uint32_t)(ch - 4)};
        dkCmdBufSetViewports(cmdbuf, 0, &v, 1);
        dkCmdBufSetScissors(cmdbuf, 0, &s, 1);
        DkShader const* pair[] = {&testVertex, &gameShaders[i]};
        dkCmdBufBindShaders(cmdbuf, DkStageFlag_GraphicsMask, pair, 2);
        dkCmdBufDraw(cmdbuf, DkPrimitive_Triangles, 3, 1, 0, 0);
        ++cell;
    }
    cmdsRender = dkCmdBufFinishList(cmdbuf);
    logf_("GRID cells=%u\n", cell);
}

static void frame(bool measure) {
    u64 start = armGetSystemTick();
    int slot = dkQueueAcquireImage(queue, swapchain);
    dkQueueSubmitCommands(queue, cmdsBind[slot]);
    dkQueueSubmitCommands(queue, cmdsRender);
    if (measure) {
        dkQueueWaitIdle(queue);
        logf_("FRAME gpu_and_submit_ms=%.2f (all %u fragment shaders drawn once)\n", ms(armGetSystemTick() - start), fragmentCount);
    }
    dkQueuePresentImage(queue, swapchain, slot);
}

int main(int argc, char* argv[]) {
    romfsInit();
    logFile = fopen("sdmc:/switch/lk2-deko3d-poc.log", "w");
    logf_("LK2 deko3d POC 1\n");
    initialize();
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    unsigned frames = 0;
    while (appletMainLoop()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & HidNpadButton_Plus) break;
        frame(frames < 3);
        ++frames;
    }
    logf_("EXIT frames=%u ok\n", frames);
    dkQueueWaitIdle(queue);
    dkQueueDestroy(queue);
    dkCmdBufDestroy(cmdbuf);
    dkMemBlockDestroy(cmdMem);
    dkMemBlockDestroy(dataMem);
    dkMemBlockDestroy(imageMem);
    dkMemBlockDestroy(codeMem);
    dkSwapchainDestroy(swapchain);
    dkMemBlockDestroy(fbMem);
    dkDeviceDestroy(device);
    if (logFile) fclose(logFile);
    romfsExit();
    return 0;
}
