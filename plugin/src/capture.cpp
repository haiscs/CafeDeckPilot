// The color buffer copy follows the method used by ScreenshotWUPS (Maschell, GPLv3):
// https://github.com/wiiu-env/ScreenshotWUPS
#include "capture.h"
#include "log.h"
#include "server.h"
#include <cmath>
#include <coreinit/atomic.h>
#include <coreinit/cache.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <coreinit/title.h>
#include <csetjmp>
#include <cstdio>
#include <cstring>
#include <gx2/event.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include <gx2/surface.h>
#include <gx2/swap.h>
#include <gx2/display.h>
#include <jpeglib.h>
#include <memory/mappedmemory.h>
#include <wups.h>

namespace {
    enum : uint32_t { IDLE, REQUESTED, COPYING, READY, FAILED };
    volatile uint32_t sState = IDLE;
    volatile uint32_t sTarget = GX2_SCAN_TARGET_TV;
    GX2SurfaceFormat sTvFormat, sDrcFormat;
    GX2ColorBuffer sLastTv, sLastDrc;
    bool sHaveTv = false, sHaveDrc = false;

    struct {
        uint8_t *pixels;
        uint32_t width, height, pitch, size;
        bool srgb;
    } sShot;

    bool copySurface(const GX2ColorBuffer *src) {
        GX2Surface dst = {};
        dst.use        = (GX2SurfaceUse) (GX2_SURFACE_USE_COLOR_BUFFER | GX2_SURFACE_USE_TEXTURE);
        dst.dim        = GX2_SURFACE_DIM_TEXTURE_2D;
        dst.width      = src->surface.width;
        dst.height     = src->surface.height;
        dst.depth      = 1;
        dst.mipLevels  = 1;
        dst.format     = GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8;
        dst.aa         = GX2_AA_MODE1X;
        dst.tileMode   = GX2_TILE_MODE_LINEAR_ALIGNED;
        GX2CalcSurfaceSizeAndAlignment(&dst);
        dst.image = MEMAllocFromMappedMemoryForGX2Ex(dst.imageSize, dst.alignment);
        if (!dst.image) return false;
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU, dst.image, dst.imageSize);

        void *resolved = nullptr;
        if (src->surface.aa == GX2_AA_MODE1X) {
            GX2CopySurface(&src->surface, src->viewMip, src->viewFirstSlice, &dst, 0, 0);
        } else {
            GX2Surface tmp = src->surface;
            tmp.aa         = GX2_AA_MODE1X;
            GX2CalcSurfaceSizeAndAlignment(&tmp);
            tmp.image = resolved = MEMAllocFromMappedMemoryForGX2Ex(tmp.imageSize, tmp.alignment);
            if (!resolved) {
                MEMFreeToMappedMemory(dst.image);
                return false;
            }
            GX2ResolveAAColorBuffer(src, &tmp, 0, 0);
            GX2CopySurface(&tmp, 0, 0, &dst, 0, 0);
        }
        GX2Invalidate(GX2_INVALIDATE_MODE_COLOR_BUFFER, dst.image, dst.imageSize);
        GX2DrawDone(); // the GPU is done: safe to free and read
        if (resolved) MEMFreeToMappedMemory(resolved);
        DCInvalidateRange(dst.image, dst.imageSize);

        sShot.pixels = (uint8_t *) dst.image;
        sShot.width  = dst.width;
        sShot.height = dst.height;
        sShot.pitch  = dst.pitch;
        sShot.size   = dst.imageSize;
        return true;
    }

    void maybeCapture(const GX2ColorBuffer *buffer, uint32_t target) {
        if (sState != REQUESTED || !(target & sTarget) || !buffer || !buffer->surface.image) return;
        if (!OSCompareAndSwapAtomic(&sState, REQUESTED, COPYING)) return;
        sShot.srgb = ((sTarget == GX2_SCAN_TARGET_TV ? sTvFormat : sDrcFormat) & 0x400) != 0;
        bool ok    = copySurface(buffer);
        OSMemoryBarrier();
        sState = ok ? READY : FAILED;
    }

    struct JpegError {
        jpeg_error_mgr base;
        jmp_buf jump;
    };
    void onJpegError(j_common_ptr c) { longjmp(((JpegError *) c->err)->jump, 1); }
    void onJpegMessage(j_common_ptr) {}

    bool encode(int quality, unsigned char **out, unsigned long *outSize) {
        static uint8_t gamma[256];
        if (!gamma[255]) {
            for (int i = 0; i < 256; i++) {
                float c  = i / 255.f;
                gamma[i] = (uint8_t) (255.f * (c <= 0.0031308f ? 12.92f * c : 1.055f * powf(c, 1 / 2.4f) - 0.055f) + 0.01f);
            }
        }
        auto *row = (uint8_t *) malloc(sShot.width * 3);
        if (!row) return false;

        jpeg_compress_struct c;
        JpegError err;
        c.err                   = jpeg_std_error(&err.base);
        err.base.error_exit     = onJpegError;
        err.base.output_message = onJpegMessage;
        if (setjmp(err.jump)) {
            jpeg_destroy_compress(&c);
            free(row);
            return false;
        }
        jpeg_create_compress(&c);
        jpeg_mem_dest(&c, out, outSize);
        c.image_width      = sShot.width;
        c.image_height     = sShot.height;
        c.input_components = 3;
        c.in_color_space   = JCS_RGB;
        jpeg_set_defaults(&c);
        jpeg_set_quality(&c, quality, TRUE);
        c.dct_method = JDCT_IFAST;
        jpeg_start_compress(&c, TRUE);
        for (uint32_t y = 0; y < sShot.height; y++) {
            const uint8_t *p = sShot.pixels + (size_t) y * sShot.pitch * 4;
            for (uint32_t x = 0; x < sShot.width; x++, p += 4) {
                row[x * 3]     = sShot.srgb ? gamma[p[0]] : p[0];
                row[x * 3 + 1] = sShot.srgb ? gamma[p[1]] : p[1];
                row[x * 3 + 2] = sShot.srgb ? gamma[p[2]] : p[2];
            }
            JSAMPROW rows[1] = {row};
            jpeg_write_scanlines(&c, rows, 1);
        }
        jpeg_finish_compress(&c);
        jpeg_destroy_compress(&c);
        free(row);
        return true;
    }

    // Games that freeze when captured, according to ScreenshotWUPS (Nano Assault Neo and The Cave)
    bool captureHangs(uint64_t t) {
        switch (t) {
            case 0x0005000010110100ull: case 0x0005000010110600ull: case 0x0005000010136400ull:
            case 0x000500001010FA00ull: case 0x000500001012B500ull: case 0x0005000010135600ull:
                return true;
            default:
                return false;
        }
    }
} // namespace

Response captureScreen(bool gamepad, int quality) {
    if (captureHangs(OSGetTitleID())) return fail("this game freezes when the screen is captured");
    sTarget = gamepad ? GX2_SCAN_TARGET_DRC0 : GX2_SCAN_TARGET_TV;
    OSMemoryBarrier();
    sState = REQUESTED;
    for (int i = 0; sState == REQUESTED || sState == COPYING; i++) {
        if ((i >= 300 || serverStopping()) && OSCompareAndSwapAtomic(&sState, REQUESTED, IDLE)) {
            return fail("the console drew nothing new on that screen in 3 seconds");
        }
        if (i >= 1000) return fail("the capture did not finish");
        OSSleepTicks(OSMillisecondsToTicks(10));
    }
    if (sState == FAILED) {
        sState = IDLE;
        LOG("  capture: memory allocation failed");
        return fail("there is no free memory to capture in this game");
    }

    unsigned char *jpg = nullptr;
    unsigned long size = 0;
    bool ok            = encode(quality, &jpg, &size);
    MEMFreeToMappedMemory(sShot.pixels);
    sShot.pixels = nullptr;
    sState       = IDLE;
    if (!ok) {
        free(jpg);
        return fail("could not compress the image");
    }
    Response r;
    r.data = jpg;
    r.size = size;
    return r;
}

DECL_FUNCTION(void, GX2CopyColorBufferToScanBuffer, const GX2ColorBuffer *buffer, GX2ScanTarget target) {
    maybeCapture(buffer, target);
    real_GX2CopyColorBufferToScanBuffer(buffer, target);
}
DECL_FUNCTION(void, GX2SetTVBuffer, void *buffer, uint32_t size, int32_t mode, GX2SurfaceFormat format, GX2BufferingMode buffering) {
    sTvFormat = format;
    real_GX2SetTVBuffer(buffer, size, mode, format, buffering);
}
DECL_FUNCTION(void, GX2SetDRCBuffer, void *buffer, uint32_t size, uint32_t mode, GX2SurfaceFormat format, GX2BufferingMode buffering) {
    sDrcFormat = format;
    real_GX2SetDRCBuffer(buffer, size, mode, format, buffering);
}
// Some games draw directly into the scan buffer
DECL_FUNCTION(void, GX2GetCurrentScanBuffer, GX2ScanTarget target, GX2ColorBuffer *cb) {
    real_GX2GetCurrentScanBuffer(target, cb);
    if (!cb) return;
    if (target == GX2_SCAN_TARGET_TV) {
        sLastTv = *cb;
        sHaveTv = true;
    } else if (target == GX2_SCAN_TARGET_DRC0) {
        sLastDrc = *cb;
        sHaveDrc = true;
    }
}
DECL_FUNCTION(void, GX2MarkScanBufferCopied, GX2ScanTarget target) {
    if (target == GX2_SCAN_TARGET_TV && sHaveTv) maybeCapture(&sLastTv, target);
    if (target == GX2_SCAN_TARGET_DRC0 && sHaveDrc) maybeCapture(&sLastDrc, target);
    real_GX2MarkScanBufferCopied(target);
}
void captureOnAppStart() {
    // The buffers of the previous title no longer exist
    sHaveTv = sHaveDrc = false;
    sState             = IDLE;
}
WUPS_MUST_REPLACE(GX2CopyColorBufferToScanBuffer, WUPS_LOADER_LIBRARY_GX2, GX2CopyColorBufferToScanBuffer);
WUPS_MUST_REPLACE(GX2SetTVBuffer, WUPS_LOADER_LIBRARY_GX2, GX2SetTVBuffer);
WUPS_MUST_REPLACE(GX2SetDRCBuffer, WUPS_LOADER_LIBRARY_GX2, GX2SetDRCBuffer);
WUPS_MUST_REPLACE(GX2GetCurrentScanBuffer, WUPS_LOADER_LIBRARY_GX2, GX2GetCurrentScanBuffer);
WUPS_MUST_REPLACE(GX2MarkScanBufferCopied, WUPS_LOADER_LIBRARY_GX2, GX2MarkScanBufferCopied);
