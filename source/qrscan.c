/* Outer-camera capture + QR decoding with quirc (same approach as FBI). */
#include "qrscan.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "quirc.h"

static u16 *camBuf = NULL;
static struct quirc *qr = NULL;
static u32 transferUnit = 0;
static bool camOn = false;
static int frameNo = 0;
static int framesGot = 0;
static char errBuf[96] = "";
static char statusBuf[200] = "";
static int lastNz = 0;
int qr_nonzero(void) { return lastNz; }

const char *qr_error(void) { return errBuf; }
const char *qr_status(void) { return statusBuf; }
int qr_frames(void) { return framesGot; }

/* Append one step's result to the on-screen status line. */
static void note(const char *step, Result r) {
    char piece[48];
    snprintf(piece, sizeof(piece), "%s:%s ", step, R_FAILED(r) ? "FAIL" : "ok");
    if (strlen(statusBuf) + strlen(piece) < sizeof(statusBuf)) strcat(statusBuf, piece);
}

static bool check(Result r, const char *step) {
    note(step, r);
    if (R_FAILED(r)) {
        snprintf(errBuf, sizeof(errBuf), "%s failed (0x%08lX)", step, (unsigned long)r);
        return false;
    }
    return true;
}

bool qr_open(void) {
    errBuf[0] = '\0';
    statusBuf[0] = '\0';
    framesGot = 0;
    camBuf = (u16 *)linearAlloc(CAM_W * CAM_H * 2);
    if (!camBuf) { snprintf(errBuf, sizeof(errBuf), "Out of memory"); return false; }
    memset(camBuf, 0, CAM_W * CAM_H * 2);

    qr = quirc_new();
    if (!qr || quirc_resize(qr, CAM_W, CAM_H) < 0) {
        snprintf(errBuf, sizeof(errBuf), "Out of memory (decoder)");
        qr_close();
        return false;
    }

    if (!check(camInit(), "camInit")) { qr_close(); return false; }
    camOn = true;

    if (!check(CAMU_SetSize(SELECT_OUT1, SIZE_CTR_TOP_LCD, CONTEXT_A), "SetSize") ||
        !check(CAMU_SetOutputFormat(SELECT_OUT1, OUTPUT_RGB_565, CONTEXT_A), "SetOutputFormat") ||
        !check(CAMU_SetFrameRate(SELECT_OUT1, FRAME_RATE_30), "SetFrameRate") ||
        !check(CAMU_SetNoiseFilter(SELECT_OUT1, true), "SetNoiseFilter") ||
        !check(CAMU_SetAutoExposure(SELECT_OUT1, true), "SetAutoExposure") ||
        !check(CAMU_SetAutoWhiteBalance(SELECT_OUT1, true), "SetWhiteBalance") ||
        !check(CAMU_SetTrimming(PORT_CAM1, false), "SetTrimming") ||
        !check(CAMU_GetMaxBytes(&transferUnit, CAM_W, CAM_H), "GetMaxBytes") ||
        !check(CAMU_SetTransferBytes(PORT_CAM1, transferUnit, CAM_W, CAM_H), "SetTransferBytes") ||
        !check(CAMU_Activate(SELECT_OUT1), "Activate") ||
        !check(CAMU_ClearBuffer(PORT_CAM1), "ClearBuffer") ||
        !check(CAMU_StartCapture(PORT_CAM1), "StartCapture")) {
        qr_close();
        return false;
    }
    frameNo = 0;
    strcat(statusBuf, "capturing");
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
    Result r = CAMU_SetReceiving(&ev, camBuf, PORT_CAM1, CAM_W * CAM_H * 2, (s16)transferUnit);
    if (framesGot == 0 && R_FAILED(r))
        note("recv", r);
    if (R_FAILED(r)) {
        snprintf(errBuf, sizeof(errBuf), "SetReceiving failed (0x%08lX)", (unsigned long)r);
        return false;
    }
    /* Wait up to 1 s for a frame; a missed frame just shows the last one. */
    Result w = svcWaitSynchronization(ev, 1000000000ULL);
    svcCloseHandle(ev);
    if (R_SUCCEEDED(w)) framesGot++;
    else if (framesGot == 0) { snprintf(errBuf, sizeof(errBuf), "wait timed out (0x%08lX)", (unsigned long)w); }
    GSPGPU_InvalidateDataCache(camBuf, CAM_W * CAM_H * 2);
    /* sample pixels: how many are non-black in the last frame */
    int nz = 0;
    for (int i = 0; i < CAM_W * CAM_H; i += 7) if (camBuf[i]) nz++;
    lastNz = nz;

    /* Decoding is the slow part; do it every other frame. */
    if ((frameNo++ & 1) != 0) return false;

    int w2, h2;
    u8 *img = quirc_begin(qr, &w2, &h2);
    for (int i = 0; i < w2 * h2; i++) {
        u16 p = camBuf[i];
        int rr = (p >> 11) << 3, g = ((p >> 5) & 63) << 2, b = (p & 31) << 3;
        img[i] = (u8)((rr * 77 + g * 150 + b * 29) >> 8);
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
