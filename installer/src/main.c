/*
 * Installer scripthook.prx untuk PS4 (homebrew FPKG, OpenOrbis).
 * Saat dibuka: salin /app0/assets/payload/scripthook.prx ke /data/GoldHEN/plugins/ lalu pastikan
 * /data/GoldHEN/plugins.ini memuat baris plugin di bawah bagian [CUSA00419].
 * Hasil ditampilkan lewat notifikasi layar. Tidak menyentuh file game.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TITLE_SECTION "[CUSA00419]"
#define PRX_NAME      "scripthook.prx"
#define PRX_SRC       "/app0/assets/payload/" PRX_NAME
#define PLUGIN_DIR    "/data/GoldHEN/plugins"
#define PRX_DST       PLUGIN_DIR "/" PRX_NAME
#define INI_PATH      "/data/GoldHEN/plugins.ini"

extern int sceKernelMkdir(const char *path, int mode);
extern int sceKernelSendNotificationRequest(int device, void *req, size_t size, int blocking)
    __attribute__((weak));
extern void sceSystemServiceLoadExec(const char *path, char *const argv[]) __attribute__((weak));

typedef struct {
    int type, reqId, priority, msgId, targetId, userId, unk1, unk2, appId, errorNum, unk3;
    unsigned char useIconImageUri;
    char message[1024];
    char iconImageUri[1024];
    char unk[1024];
} notify_req;

static void notify(const char *msg)
{
    notify_req req;
    memset(&req, 0, sizeof req);
    req.targetId = -1;
    req.useIconImageUri = 1;
    snprintf(req.message, sizeof req.message, "%s", msg);
    snprintf(req.iconImageUri, sizeof req.iconImageUri, "%s", "cxml://psnotification/tex_icon_system");
    sceKernelSendNotificationRequest(0, &req, sizeof req, 0);
}

static int copy_file(const char *src, const char *dst)
{
    FILE *in = fopen(src, "rb"), *out;
    char *buf; size_t n, total = 0;
    if (!in) return -1;
    out = fopen(dst, "wb");
    if (!out) { fclose(in); return -2; }
    buf = malloc(65536);
    if (!buf) { fclose(in); fclose(out); return -3; }
    while ((n = fread(buf, 1, 65536, in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) { free(buf); fclose(in); fclose(out); return -4; }
        total += n;
    }
    free(buf); fclose(in); fclose(out);
    return total ? 0 : -5;
}

static char *read_all(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    char *b; long sz;
    *len = 0;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return NULL; }
    b = malloc((size_t)sz + 1);
    if (!b) { fclose(f); return NULL; }
    *len = fread(b, 1, (size_t)sz, f);
    b[*len] = 0;
    fclose(f);
    return b;
}

/* Pastikan PRX_DST ada di bawah [CUSA00419]. Return 0 sukses (termasuk "sudah ada"). */
static int update_ini(void)
{
    size_t len = 0;
    char *old = read_all(INI_PATH, &len);
    char *out; size_t cap; char *sec = NULL; FILE *f;

    if (old && strstr(old, PRX_DST)) {
        /* sudah terdaftar: cukup kalau barisnya ada di bagian yang benar */
        sec = strstr(old, TITLE_SECTION);
        if (sec) {
            char *next = strchr(sec + 1, '[');
            char *hit = strstr(sec, PRX_DST);
            if (hit && (!next || hit < next)) { free(old); return 0; }
        }
    }
    cap = len + 512;
    out = malloc(cap);
    if (!out) { free(old); return -1; }
    out[0] = 0;

    if (old && (sec = strstr(old, TITLE_SECTION)) != NULL) {
        /* sisipkan baris tepat setelah header bagian */
        char *eol = strchr(sec, '\n');
        size_t head = eol ? (size_t)(eol - old) + 1 : len;
        memcpy(out, old, head); out[head] = 0;
        if (!eol) strcat(out, "\n");
        strcat(out, PRX_DST "\n");
        if (eol) strcat(out, old + head);
    } else {
        if (old) strcat(out, old);
        if (old && len && old[len - 1] != '\n') strcat(out, "\n");
        strcat(out, TITLE_SECTION "\n" PRX_DST "\n");
    }
    f = fopen(INI_PATH, "wb");
    if (!f) { free(old); free(out); return -2; }
    fwrite(out, 1, strlen(out), f);
    fclose(f);
    free(old); free(out);
    return 0;
}

int main(void)
{
    int r;
    sceKernelMkdir("/data/GoldHEN", 0777);
    sceKernelMkdir(PLUGIN_DIR, 0777);

    r = copy_file(PRX_SRC, PRX_DST);
    if (r != 0) {
        char m[128];
        snprintf(m, sizeof m, "Install gagal: salin PRX (kode %d)\nCek GoldHEN aktif", r);
        notify(m);
        return 1;
    }
    r = update_ini();
    if (r != 0) {
        char m[128];
        snprintf(m, sizeof m, "PRX tersalin, plugins.ini gagal (kode %d)", r);
        notify(m);
        return 2;
    }
    notify("Jisung Script terpasang!\nBuka game CUSA00419");
    return 0;
}
