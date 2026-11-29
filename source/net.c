#include "net.h"
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <curl/curl.h>

#define SOC_BUFSIZE 0x100000

static u32 *socBuf = NULL;
static bool netUp = false;

bool net_init(void) {
    if (netUp) return true;
    socBuf = (u32 *)memalign(0x1000, SOC_BUFSIZE);
    if (!socBuf) return false;
    if (R_FAILED(socInit(socBuf, SOC_BUFSIZE))) {
        free(socBuf);
        socBuf = NULL;
        return false;
    }
    curl_global_init(CURL_GLOBAL_DEFAULT);
    netUp = true;
    return true;
}

void net_exit(void) {
    if (!netUp) return;
    curl_global_cleanup();
    socExit();
    free(socBuf);
    socBuf = NULL;
    netUp = false;
}

typedef struct { FILE *f; DlProgressFn cb; bool cancelled; } DlCtx;

static size_t write_cb(void *ptr, size_t size, size_t nmemb, void *ud) {
    DlCtx *c = (DlCtx *)ud;
    return fwrite(ptr, size, nmemb, c->f) * size;
}

static int xfer_cb(void *ud, curl_off_t dltotal, curl_off_t dlnow,
                   curl_off_t ultotal, curl_off_t ulnow) {
    DlCtx *c = (DlCtx *)ud;
    if (c->cb && !c->cb((double)dlnow, (double)dltotal)) {
        c->cancelled = true;
        return 1;
    }
    return 0;
}

bool net_download(const char *url, const char *outPath, DlProgressFn cb,
                  char *err, int errLen) {
    if (!net_init()) {
        snprintf(err, errLen, "Couldn't start networking.");
        return false;
    }
    u32 wifi = 0;
    if (R_SUCCEEDED(acInit())) {
        ACU_GetWifiStatus(&wifi);
        acExit();
        if (wifi == 0) {
            snprintf(err, errLen, "Not connected to the internet.\nCheck that Wi-Fi is on and connected.");
            return false;
        }
    }

    FILE *f = fopen(outPath, "wb");
    if (!f) {
        snprintf(err, errLen, "Couldn't create a file on the SD card.");
        return false;
    }
    static char fbuf[64 * 1024];
    setvbuf(f, fbuf, _IOFBF, sizeof(fbuf));

    DlCtx ctx = { f, cb, false };
    CURL *h = curl_easy_init();
    if (!h) {
        fclose(f);
        snprintf(err, errLen, "Couldn't start the download.");
        return false;
    }
    char cerr[CURL_ERROR_SIZE] = "";
    curl_easy_setopt(h, CURLOPT_URL, url);
    curl_easy_setopt(h, CURLOPT_USERAGENT, "TomoModManager/2.0 (Nintendo 3DS)");
    curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(h, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(h, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT, 20L);
    /* The 3DS has no up-to-date CA store; mods are checked as zips anyway. */
    curl_easy_setopt(h, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(h, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(h, CURLOPT_BUFFERSIZE, 64 * 1024L);
    curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(h, CURLOPT_WRITEDATA, &ctx);
    curl_easy_setopt(h, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(h, CURLOPT_XFERINFOFUNCTION, xfer_cb);
    curl_easy_setopt(h, CURLOPT_XFERINFODATA, &ctx);
    curl_easy_setopt(h, CURLOPT_ERRORBUFFER, cerr);

    CURLcode res = curl_easy_perform(h);
    long code = 0;
    curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(h);
    fclose(f);

    if (res != CURLE_OK) {
        remove(outPath);
        if (ctx.cancelled) snprintf(err, errLen, "Download cancelled.");
        else if (res == CURLE_HTTP_RETURNED_ERROR)
            snprintf(err, errLen, "The server said no (HTTP %ld).\nIs the link still valid?", code);
        else
            snprintf(err, errLen, "Download failed:\n%.120s", cerr[0] ? cerr : curl_easy_strerror(res));
        return false;
    }
    return true;
}

void net_fix_url(const char *in, char *out, int outLen) {
    snprintf(out, outLen, "%s", in);
    char *p;
    /* Dropbox: dl=0 -> dl=1 */
    if (strstr(out, "dropbox.com") && (p = strstr(out, "dl=0"))) p[3] = '1';
    /* GitHub: /blob/ -> /raw/ */
    if (strstr(out, "github.com") && (p = strstr(out, "/blob/"))) {
        memcpy(p, "/raw/ ", 6);
        memmove(p + 5, p + 6, strlen(p + 6) + 1);
    }
    /* Google Drive: /file/d/<id>/view -> uc?export=download&id=<id> */
    if (strstr(out, "drive.google.com/file/d/")) {
        const char *id = strstr(in, "/file/d/") + 8;
        int len = strcspn(id, "/?");
        snprintf(out, outLen, "https://drive.google.com/uc?export=download&confirm=t&id=%.*s", len, id);
    }
}
