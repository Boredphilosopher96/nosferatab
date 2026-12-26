#include "nt_vt.h"

#if defined(__APPLE__)

#include <CoreMedia/CoreMedia.h>
#include <CoreVideo/CoreVideo.h>
#include <VideoToolbox/VideoToolbox.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint32_t width, height;
    CMFormatDescriptionRef format;
    VTDecompressionSessionRef session;
    // The newest picture, or NULL after a frame that failed.
    CVPixelBufferRef shown;
} decoder;

static decoder *of(uint64_t h) { return (decoder *)(uintptr_t)h; }

static void show(decoder *d, CVPixelBufferRef picture) {
    if (picture) CVPixelBufferRetain(picture);
    if (d->shown) CVPixelBufferRelease(d->shown);
    d->shown = picture;
}

// Runs before VTDecompressionSessionDecodeFrame returns, because nobody asks for asynchronous decoding.
static void on_picture(void *user, void *frame, OSStatus status, VTDecodeInfoFlags flags, CVImageBufferRef picture, CMTime at, CMTime duration) {
    (void)frame; (void)flags; (void)at; (void)duration;
    show(user, status == noErr ? picture : NULL);
}

static CFDictionaryRef dictionary(const void *key, const void *value) {
    return CFDictionaryCreate(NULL, &key, &value, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
}

static int start(decoder *d, const uint8_t *config, size_t len) {
    CFDataRef data = CFDataCreate(NULL, config, (CFIndex)len);
    if (!data) return 0;
    CFDictionaryRef atoms = dictionary(CFSTR("avcC"), data);
    CFDictionaryRef more = dictionary(kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms, atoms);
    OSStatus status = CMVideoFormatDescriptionCreate(NULL, kCMVideoCodecType_H264, (int32_t)d->width, (int32_t)d->height, more, &d->format);
    CFRelease(more);
    CFRelease(atoms);
    CFRelease(data);
    if (status != noErr) return 0;
    int32_t layout = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
    CFNumberRef number = CFNumberCreate(NULL, kCFNumberSInt32Type, &layout);
    CFDictionaryRef wanted = dictionary(kCVPixelBufferPixelFormatTypeKey, number);
    VTDecompressionOutputCallbackRecord callback = { on_picture, d };
    status = VTDecompressionSessionCreate(NULL, d->format, NULL, wanted, &callback, &d->session);
    CFRelease(wanted);
    CFRelease(number);
    return status == noErr;
}

uint64_t nt_vt_decoder_open(const uint8_t *config, size_t len, uint32_t width, uint32_t height) {
    decoder *d = calloc(1, sizeof *d);
    if (!d) return 0;
    d->width = width;
    d->height = height;
    if (start(d, config, len)) return (uint64_t)(uintptr_t)d;
    nt_vt_decoder_close((uint64_t)(uintptr_t)d);
    return 0;
}

int32_t nt_vt_decoder_feed(uint64_t h, const uint8_t *unit, size_t len) {
    decoder *d = of(h);
    show(d, NULL);
    CMBlockBufferRef block = NULL;
    // Lends the bytes, which are read before this returns.
    if (CMBlockBufferCreateWithMemoryBlock(NULL, (void *)(uintptr_t)unit, len, kCFAllocatorNull, NULL, 0, len, 0, &block) != noErr) return 0;
    CMSampleBufferRef sample = NULL;
    if (CMSampleBufferCreateReady(NULL, block, d->format, 1, 0, NULL, 1, &len, &sample) == noErr) {
        VTDecompressionSessionDecodeFrame(d->session, sample, 0, NULL, NULL);
        CFRelease(sample);
    }
    CFRelease(block);
    return d->shown != NULL;
}

int32_t nt_vt_decoder_picture(uint64_t h, uint8_t *planes, size_t len, uint32_t strip_rows) {
    decoder *d = of(h);
    size_t w = d->width, height = d->height;
    if (!d->shown || strip_rows == 0 || (strip_rows & 1) || len != w * height * 3 / 2) return 0;
    if (CVPixelBufferGetWidth(d->shown) < w || CVPixelBufferGetHeight(d->shown) < height) return 0;
    if (CVPixelBufferLockBaseAddress(d->shown, kCVPixelBufferLock_ReadOnly) != kCVReturnSuccess) return 0;
    for (size_t top = 0; top < height; top += strip_rows) {
        size_t rows = height - top < strip_rows ? height - top : strip_rows;
        for (size_t plane = 0; plane < 2; plane++) {
            size_t stride = CVPixelBufferGetBytesPerRowOfPlane(d->shown, plane), first = plane ? top / 2 : top;
            const uint8_t *from = (const uint8_t *)CVPixelBufferGetBaseAddressOfPlane(d->shown, plane) + first * stride;
            for (size_t y = 0; y < (plane ? rows / 2 : rows); y++, planes += w) memcpy(planes, from + y * stride, w);
        }
    }
    CVPixelBufferUnlockBaseAddress(d->shown, kCVPixelBufferLock_ReadOnly);
    return 1;
}

void nt_vt_decoder_close(uint64_t h) {
    decoder *d = of(h);
    if (d->session) {
        VTDecompressionSessionInvalidate(d->session);
        CFRelease(d->session);
    }
    if (d->format) CFRelease(d->format);
    show(d, NULL);
    free(d);
}

#else

uint64_t nt_vt_decoder_open(const uint8_t *config, size_t len, uint32_t width, uint32_t height) { (void)config; (void)len; (void)width; (void)height; return 0; }
int32_t nt_vt_decoder_feed(uint64_t h, const uint8_t *unit, size_t len) { (void)h; (void)unit; (void)len; return 0; }
int32_t nt_vt_decoder_picture(uint64_t h, uint8_t *planes, size_t len, uint32_t strip_rows) { (void)h; (void)planes; (void)len; (void)strip_rows; return 0; }
void nt_vt_decoder_close(uint64_t h) { (void)h; }

#endif
