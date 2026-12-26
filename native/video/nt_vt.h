// H.264 through VideoToolbox. See toolbox.blood for the Blood side.
//
// An encoder may be used from one thread at a time. Its own work runs on a serial queue, where the
// session is created too, so that opening one does not hold up the page.
#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint64_t at;
    uint64_t size;
    uint32_t key;
    uint32_t pad;
} nt_vt_frame;

// Handles are never 0. 0 means that this size can't be encoded, or this system has no encoder.
uint64_t nt_vt_open(uint32_t width, uint32_t height, uint32_t fps);
// `planes` as nt.capture.Planes lays them out. `changed` has a byte per strip, and only strips where it is
// not 0 are read. Returns 1 when the frame was taken, 0 when too much is waiting, the sizes are wrong or
// the encoder is broken.
int32_t nt_vt_submit(uint64_t h, const uint8_t *planes, size_t len, const uint8_t *changed, size_t strips, uint32_t strip_rows, uint64_t at);
// Describes the next finished frame without taking it. With `wait`, it waits for one.
// Returns 0 when there is none, which with `wait` means that nothing is under way.
int32_t nt_vt_next(uint64_t h, int32_t wait, nt_vt_frame *out);
// Takes that frame. Returns 0 and keeps it when `len` is not its size.
int32_t nt_vt_take(uint64_t h, uint8_t *out, size_t len);
// Copies the avcC record and returns its size, or only returns the size when `len` is too small.
uint64_t nt_vt_header(uint64_t h, uint8_t *out, size_t len);
int32_t nt_vt_is_broken(uint64_t h);
// 1 when the media hardware does the work, 0 for Apple's software encoder or before the first frame.
int32_t nt_vt_is_hardware(uint64_t h);
void nt_vt_close(uint64_t h);

// A decoder reads the frames of one encoder back, one after the other, on the caller's thread.
// `config` is the avcC record. Returns 0 when it can't be used.
uint64_t nt_vt_decoder_open(const uint8_t *config, size_t len, uint32_t width, uint32_t height);
// Decodes a frame and returns 1 when that made a picture.
int32_t nt_vt_decoder_feed(uint64_t h, const uint8_t *unit, size_t len);
// Copies the picture of the last frame, laid out as nt.capture.Planes does. Returns 0 without one, or
// when `len` is not its size.
int32_t nt_vt_decoder_picture(uint64_t h, uint8_t *planes, size_t len, uint32_t strip_rows);
void nt_vt_decoder_close(uint64_t h);
