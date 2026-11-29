#pragma once
#include <3ds.h>
#include <stdbool.h>

#define CAM_W 400
#define CAM_H 240

bool qr_open(void);
void qr_close(void);
/* Grab one camera frame (RGB565, CAM_W x CAM_H). Returns true and fills
 * `result` when a QR code was decoded in this frame. */
bool qr_frame(u16 **frame, char *result, int resLen);
/* Text describing the last camera error (empty if none). */
const char *qr_error(void);
/* Number of camera frames received since qr_open(). */
int qr_frames(void);
/* Step-by-step camera status, e.g. "camInit:ok SetSize:ok ...". */
const char *qr_status(void);
/* Non-black pixels in the last frame (sampled 1 in 7). */
int qr_nonzero(void);
