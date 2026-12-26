#include "nt_vt.h"

#if defined(__APPLE__)

#include <CoreMedia/CoreMedia.h>
#include <CoreVideo/CoreVideo.h>
#include <VideoToolbox/VideoToolbox.h>
#include <dispatch/dispatch.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

// More waiting frames than this would only hold memory: the next frame shows everything anyway.
static uint32_t knob(const char *name, uint32_t usual) { const char *v = getenv(name); return v ? (uint32_t)atoi(v) : usual; }
#define MAX_WAITING knob("NT_VT_WAITING", 3)
#define TICKS 90000

typedef struct unit {
    struct unit *next;
    nt_vt_frame info;
    uint8_t bytes[];
} unit;

typedef struct {
    uint32_t width, height, fps;
    dispatch_queue_t queue;
    // Used only on the queue.
    VTCompressionSessionRef session;
    CVPixelBufferPoolRef pool;
    // Everything below is guarded by the lock.
    pthread_mutex_t lock;
    // Signaled when a frame is done.
    pthread_cond_t done;
    unit *first, *last;
    uint8_t *header;
    size_t header_len;
    uint32_t waiting;
    int32_t broken, hardware;
} encoder;

static encoder *of(uint64_t h) { return (encoder *)(uintptr_t)h; }

static void settle(encoder *e, unit *u, int failed) {
    pthread_mutex_lock(&e->lock);
    if (e->waiting > 0) e->waiting--;
    if (failed) e->broken = 1;
    if (u) {
        if (e->last) e->last->next = u; else e->first = u;
        e->last = u;
    }
    pthread_cond_signal(&e->done);
    pthread_mutex_unlock(&e->lock);
}

static void keep_header(encoder *e, CMSampleBufferRef sample) {
    CMFormatDescriptionRef format = CMSampleBufferGetFormatDescription(sample);
    if (!format) return;
    CFDictionaryRef atoms = CMFormatDescriptionGetExtension(format, kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms);
    if (!atoms || CFGetTypeID(atoms) != CFDictionaryGetTypeID()) return;
    CFDataRef data = CFDictionaryGetValue(atoms, CFSTR("avcC"));
    if (!data || CFGetTypeID(data) != CFDataGetTypeID()) return;
    size_t len = (size_t)CFDataGetLength(data);
    pthread_mutex_lock(&e->lock);
    if (!e->header && (e->header = malloc(len))) {
        memcpy(e->header, CFDataGetBytePtr(data), len);
        e->header_len = len;
    }
    pthread_mutex_unlock(&e->lock);
}

// VideoToolbox calls this on a thread of its own, in decoding order, which is also display order here.
static void on_frame(void *user, void *frame, OSStatus status, VTEncodeInfoFlags flags, CMSampleBufferRef sample) {
    encoder *e = user;
    (void)frame;
    if (status != noErr) return settle(e, NULL, 1);
    if (!sample || (flags & kVTEncodeInfo_FrameDropped)) return settle(e, NULL, 0);
    if (!e->header) keep_header(e, sample);
    CMBlockBufferRef block = CMSampleBufferGetDataBuffer(sample);
    size_t size = block ? CMBlockBufferGetDataLength(block) : 0;
    unit *u = size ? malloc(sizeof(unit) + size) : NULL;
    if (!u || CMBlockBufferCopyDataBytes(block, 0, size, u->bytes) != noErr) {
        free(u);
        return settle(e, NULL, 1);
    }
    u->next = NULL;
    u->info = (nt_vt_frame){ .at = (uint64_t)CMSampleBufferGetPresentationTimeStamp(sample).value, .size = size, .key = 1 };
    CFArrayRef notes = CMSampleBufferGetSampleAttachmentsArray(sample, false);
    if (notes && CFArrayGetCount(notes) > 0) {
        CFBooleanRef dependent = CFDictionaryGetValue(CFArrayGetValueAtIndex(notes, 0), kCMSampleAttachmentKey_NotSync);
        if (dependent && CFBooleanGetValue(dependent)) u->info.key = 0;
    }
    settle(e, u, 0);
}

static void set_number(VTCompressionSessionRef s, CFStringRef key, double v) {
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberDoubleType, &v);
    VTSessionSetProperty(s, key, n);
    CFRelease(n);
}

static int start(encoder *e) {
    const void *keys[] = { kVTVideoEncoderSpecification_EnableHardwareAcceleratedVideoEncoder };
    const void *values[] = { kCFBooleanTrue };
    CFDictionaryRef spec = CFDictionaryCreate(NULL, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    OSStatus made = VTCompressionSessionCreate(NULL, (int32_t)e->width, (int32_t)e->height, kCMVideoCodecType_H264, spec, NULL, NULL, on_frame, e, &e->session);
    CFRelease(spec);
    if (made != noErr) return 0;
    VTCompressionSessionRef s = e->session;
    // An encoder may not know every property. Each only tunes the result, so a refusal is no error.
    VTSessionSetProperty(s, kVTCompressionPropertyKey_ProfileLevel, kVTProfileLevel_H264_High_AutoLevel);
    // The file format relies on frames coming out in the order they went in.
    if (VTSessionSetProperty(s, kVTCompressionPropertyKey_AllowFrameReordering, kCFBooleanFalse) != noErr) return 0;
    VTSessionSetProperty(s, kVTCompressionPropertyKey_RealTime, knob("NT_VT_REALTIME", 1) ? kCFBooleanTrue : kCFBooleanFalse);
    if (knob("NT_VT_SPEED", 0)) VTSessionSetProperty(s, kVTCompressionPropertyKey_PrioritizeEncodingSpeedOverQuality, kCFBooleanTrue);
    set_number(s, kVTCompressionPropertyKey_MaxFrameDelayCount, 1);
    set_number(s, kVTCompressionPropertyKey_ExpectedFrameRate, e->fps);
    set_number(s, kVTCompressionPropertyKey_MaxKeyFrameIntervalDuration, 10);
    set_number(s, kVTCompressionPropertyKey_Quality, 0.75);
    VTSessionSetProperty(s, kVTCompressionPropertyKey_ColorPrimaries, kCMFormatDescriptionColorPrimaries_ITU_R_709_2);
    VTSessionSetProperty(s, kVTCompressionPropertyKey_TransferFunction, kCMFormatDescriptionTransferFunction_sRGB);
    VTSessionSetProperty(s, kVTCompressionPropertyKey_YCbCrMatrix, kCMFormatDescriptionYCbCrMatrix_ITU_R_709_2);
    VTCompressionSessionPrepareToEncodeFrames(s);
    CFBooleanRef hardware = NULL;
    if (VTSessionCopyProperty(s, kVTCompressionPropertyKey_UsingHardwareAcceleratedVideoEncoder, NULL, &hardware) == noErr && hardware) {
        pthread_mutex_lock(&e->lock);
        e->hardware = CFBooleanGetValue(hardware);
        pthread_mutex_unlock(&e->lock);
        CFRelease(hardware);
    }
    return 1;
}

static CVPixelBufferPoolRef make_pool(uint32_t width, uint32_t height) {
    int32_t format = kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, w = (int32_t)width, h = (int32_t)height;
    CFMutableDictionaryRef d = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionaryRef surface = CFDictionaryCreate(NULL, NULL, NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFNumberRef nf = CFNumberCreate(NULL, kCFNumberSInt32Type, &format);
    CFNumberRef nw = CFNumberCreate(NULL, kCFNumberSInt32Type, &w);
    CFNumberRef nh = CFNumberCreate(NULL, kCFNumberSInt32Type, &h);
    CFDictionarySetValue(d, kCVPixelBufferPixelFormatTypeKey, nf);
    CFDictionarySetValue(d, kCVPixelBufferWidthKey, nw);
    CFDictionarySetValue(d, kCVPixelBufferHeightKey, nh);
    CFDictionarySetValue(d, kCVPixelBufferIOSurfacePropertiesKey, surface);
    CVPixelBufferPoolRef pool = NULL;
    CVPixelBufferPoolCreate(NULL, NULL, d, &pool);
    CFRelease(nf);
    CFRelease(nw);
    CFRelease(nh);
    CFRelease(surface);
    CFRelease(d);
    return pool;
}

uint64_t nt_vt_open(uint32_t width, uint32_t height, uint32_t fps) {
    // 4096 by 2304 is what level 5.2 and the hardware take, either way up.
    uint32_t longer = width > height ? width : height, shorter = width > height ? height : width;
    if (shorter < 2 || longer > 4096 || shorter > 2304 || ((width | height) & 1)) return 0;
    encoder *e = calloc(1, sizeof *e);
    if (!e) return 0;
    e->width = width;
    e->height = height;
    e->fps = fps ? fps : 25;
    e->pool = make_pool(width, height);
    if (!e->pool) {
        free(e);
        return 0;
    }
    pthread_mutex_init(&e->lock, NULL);
    pthread_cond_init(&e->done, NULL);
    // The page has the fast cores. This work can wait for the others.
    e->queue = dispatch_queue_create("nosferatab.video", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, knob("NT_VT_FAST", 0) ? QOS_CLASS_USER_INITIATED : QOS_CLASS_UTILITY, 0));
    dispatch_async(e->queue, ^{
        if (start(e)) return;
        pthread_mutex_lock(&e->lock);
        e->broken = 1;
        pthread_mutex_unlock(&e->lock);
    });
    return (uint64_t)(uintptr_t)e;
}

static void copy_rows(uint8_t *to, size_t to_stride, const uint8_t *from, size_t width, size_t rows) {
    if (to_stride == width) {
        memcpy(to, from, width * rows);
        return;
    }
    for (size_t y = 0; y < rows; y++) memcpy(to + y * to_stride, from + y * width, width);
}

int32_t nt_vt_submit(uint64_t h, const uint8_t *planes, size_t len, uint32_t strip_rows, uint64_t at) {
    encoder *e = of(h);
    size_t w = e->width;
    if (len != w * e->height * 3 / 2 || strip_rows == 0 || (strip_rows & 1)) return 0;
    pthread_mutex_lock(&e->lock);
    int full = e->broken || e->waiting >= MAX_WAITING;
    if (!full) e->waiting++;
    pthread_mutex_unlock(&e->lock);
    if (full) return 0;
    CVPixelBufferRef buffer = NULL;
    if (CVPixelBufferPoolCreatePixelBuffer(NULL, e->pool, &buffer) != kCVReturnSuccess || CVPixelBufferLockBaseAddress(buffer, 0) != kCVReturnSuccess) {
        if (buffer) CVPixelBufferRelease(buffer);
        settle(e, NULL, 1);
        return 0;
    }
    uint8_t *luma = CVPixelBufferGetBaseAddressOfPlane(buffer, 0), *chroma = CVPixelBufferGetBaseAddressOfPlane(buffer, 1);
    size_t luma_stride = CVPixelBufferGetBytesPerRowOfPlane(buffer, 0), chroma_stride = CVPixelBufferGetBytesPerRowOfPlane(buffer, 1);
    for (size_t y = 0; y < e->height; y += strip_rows) {
        size_t rows = e->height - y < strip_rows ? e->height - y : strip_rows;
        copy_rows(luma + y * luma_stride, luma_stride, planes, w, rows);
        copy_rows(chroma + y / 2 * chroma_stride, chroma_stride, planes + w * rows, w, rows / 2);
        planes += w * rows * 3 / 2;
    }
    CVPixelBufferUnlockBaseAddress(buffer, 0);
    CVBufferSetAttachment(buffer, kCVImageBufferColorPrimariesKey, kCVImageBufferColorPrimaries_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
    CVBufferSetAttachment(buffer, kCVImageBufferTransferFunctionKey, kCVImageBufferTransferFunction_sRGB, kCVAttachmentMode_ShouldPropagate);
    CVBufferSetAttachment(buffer, kCVImageBufferYCbCrMatrixKey, kCVImageBufferYCbCrMatrix_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
    dispatch_async(e->queue, ^{
        pthread_mutex_lock(&e->lock);
        int broken = e->broken;
        pthread_mutex_unlock(&e->lock);
        if (broken || VTCompressionSessionEncodeFrame(e->session, buffer, CMTimeMake((int64_t)at, TICKS), kCMTimeInvalid, NULL, NULL, NULL) != noErr) {
            settle(e, NULL, 1);
        }
        CVPixelBufferRelease(buffer);
    });
    return 1;
}

int32_t nt_vt_next(uint64_t h, int32_t wait, nt_vt_frame *out) {
    encoder *e = of(h);
    pthread_mutex_lock(&e->lock);
    // The others go on being compressed meanwhile. An encoder may keep a frame back until the next one
    // comes, which shows as nothing being done for a while.
    int late = 0;
    while (wait && !late && !e->first && e->waiting > 0) {
        struct timespec patience = { 0, 40 * 1000 * 1000 };
        late = pthread_cond_timedwait_relative_np(&e->done, &e->lock, &patience) != 0;
    }
    if (wait && !e->first && e->waiting > 0) {
        pthread_mutex_unlock(&e->lock);
        // Makes it hand over everything, and returns after every callback has.
        dispatch_sync(e->queue, ^{
            if (e->session) VTCompressionSessionCompleteFrames(e->session, kCMTimeInvalid);
        });
        pthread_mutex_lock(&e->lock);
    }
    int32_t found = e->first != NULL;
    if (found) *out = e->first->info;
    pthread_mutex_unlock(&e->lock);
    return found;
}

int32_t nt_vt_take(uint64_t h, uint8_t *out, size_t len) {
    encoder *e = of(h);
    pthread_mutex_lock(&e->lock);
    unit *u = e->first;
    if (u && u->info.size == len) {
        e->first = u->next;
        if (!e->first) e->last = NULL;
    } else {
        u = NULL;
    }
    pthread_mutex_unlock(&e->lock);
    if (!u) return 0;
    memcpy(out, u->bytes, len);
    free(u);
    return 1;
}

uint64_t nt_vt_header(uint64_t h, uint8_t *out, size_t len) {
    encoder *e = of(h);
    pthread_mutex_lock(&e->lock);
    size_t need = e->header_len;
    if (need && need <= len) memcpy(out, e->header, need);
    pthread_mutex_unlock(&e->lock);
    return need;
}

int32_t nt_vt_is_broken(uint64_t h) {
    encoder *e = of(h);
    pthread_mutex_lock(&e->lock);
    int32_t broken = e->broken;
    pthread_mutex_unlock(&e->lock);
    return broken;
}

int32_t nt_vt_is_hardware(uint64_t h) {
    encoder *e = of(h);
    pthread_mutex_lock(&e->lock);
    int32_t hardware = e->hardware;
    pthread_mutex_unlock(&e->lock);
    return hardware;
}

void nt_vt_close(uint64_t h) {
    encoder *e = of(h);
    dispatch_sync(e->queue, ^{
        if (!e->session) return;
        // After this no callback comes.
        VTCompressionSessionInvalidate(e->session);
        CFRelease(e->session);
    });
    dispatch_release(e->queue);
    CVPixelBufferPoolRelease(e->pool);
    for (unit *u = e->first, *next; u; u = next) {
        next = u->next;
        free(u);
    }
    free(e->header);
    pthread_cond_destroy(&e->done);
    pthread_mutex_destroy(&e->lock);
    free(e);
}

#else

uint64_t nt_vt_open(uint32_t width, uint32_t height, uint32_t fps) { (void)width; (void)height; (void)fps; return 0; }
int32_t nt_vt_submit(uint64_t h, const uint8_t *planes, size_t len, uint32_t strip_rows, uint64_t at) {
    (void)h; (void)planes; (void)len; (void)strip_rows; (void)at;
    return 0;
}
int32_t nt_vt_next(uint64_t h, int32_t wait, nt_vt_frame *out) { (void)h; (void)wait; (void)out; return 0; }
int32_t nt_vt_take(uint64_t h, uint8_t *out, size_t len) { (void)h; (void)out; (void)len; return 0; }
uint64_t nt_vt_header(uint64_t h, uint8_t *out, size_t len) { (void)h; (void)out; (void)len; return 0; }
int32_t nt_vt_is_broken(uint64_t h) { (void)h; return 1; }
int32_t nt_vt_is_hardware(uint64_t h) { (void)h; return 0; }
void nt_vt_close(uint64_t h) { (void)h; }

#endif
