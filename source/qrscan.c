/* Outer-camera capture + QR decoding with quirc (same approach as FBI). */
#include "qrscan.h"
#include <stdlib.h>
#include <string.h>
#include "quirc.h"

static u16 *camBuf = NULL;
static struct quirc *qr = NULL;
static u32 transferUnit = 0;
static bool camOn = false;
static int frameNo = 0;

bool qr_open(void) {
    camBuf = (u16 *)linearAlloc(CAM_W * CAM_H * 2);
    if (!camBuf) return false;
    memset(camBuf, 0, CAM_W * CAM_H * 2);

    qr = quirc_new();
    if (!qr || quirc_resize(qr, CAM_W, CAM_H) < 0) { qr_close(); return false; }

    if (R_FAILED(camInit())) { qr_close(); return false; }
    camOn = true;
    CAMU_SetSize(SELECT_OUT1, SIZE_CTR_TOP_LCD, CONTEXT_A);
    CAMU_SetOutputFormat(SELECT_OUT1, OUTPUT_RGB_565, CONTEXT_A);
    CAMU_SetFrameRate(SELECT_OUT1, FRAME_RATE_30);
    CAMU_SetNoiseFilter(SELECT_OUT1, true);
    CAMU_SetAutoExposure(SELECT_OUT1, true);
    CAMU_SetAutoWhiteBalance(SELECT_OUT1, true);
    CAMU_SetTrimming(PORT_CAM1, false);
    CAMU_GetMaxBytes(&transferUnit, CAM_W, CAM_H);
    CAMU_SetTransferBytes(PORT_CAM1, transferUnit, CAM_W, CAM_H);
    CAMU_Activate(SELECT_OUT1);
    CAMU_ClearBuffer(PORT_CAM1);
    CAMU_StartCapture(PORT_CAM1);
    frameNo = 0;
    return true;
}

void qr_close(void) {
    if (camOn) {
        CAMU_StopCapture(PORT_CAM1);
        CAMU_Activate(SELECT_NONE);
        camExit();
        camOn = false;
    }
    if (qr) { quirc_destroy(qr); qr = NULL; }
    if (camBuf) { linearFree(camBuf); camBuf = NULL; }
}

bool qr_frame(u16 **frame, char *result, int resLen) {
    *frame = camBuf;
    if (!camOn) return false;

    Handle ev = 0;
    CAMU_SetReceiving(&ev, camBuf, PORT_CAM1, CAM_W * CAM_H * 2, (s16)transferUnit);
    svcWaitSynchronization(ev, 300000000ULL);
    svcCloseHandle(ev);
    GSPGPU_InvalidateDataCache(camBuf, CAM_W * CAM_H * 2);

    /* Decoding is the slow part; do it every other frame. */
    if ((frameNo++ & 1) != 0) return false;

    int w, h;
    u8 *img = quirc_begin(qr, &w, &h);
    for (int i = 0; i < w * h; i++) {
        u16 p = camBuf[i];
        int r = (p >> 11) << 3, g = ((p >> 5) & 63) << 2, b = (p & 31) << 3;
        img[i] = (u8)((r * 77 + g * 150 + b * 29) >> 8);
    }
    quirc_end(qr);

    int count = quirc_count(qr);
    for (int i = 0; i < count; i++) {
        struct quirc_code code;
        struct quirc_data data;
        quirc_extract(qr, i, &code);
        quirc_decode_error_t e = quirc_decode(&code, &data);
        if (e == QUIRC_ERROR_DATA_ECC) {   /* maybe mirrored */
            quirc_flip(&code);
            e = quirc_decode(&code, &data);
        }
        if (e == QUIRC_SUCCESS && data.payload_len > 0) {
            int n = data.payload_len < resLen - 1 ? data.payload_len : resLen - 1;
            memcpy(result, data.payload, n);
            result[n] = '\0';
            return true;
        }
    }
    return false;
}
