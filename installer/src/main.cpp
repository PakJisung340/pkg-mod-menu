/*
 * Injector Jisung Patch - installer homebrew PS4 (OpenOrbis).
 * Menu di layar: Pasang / Hapus Mod Menu Jisung Patch / Keluar.
 *  - Pasang: salin /app0/assets/payload/scripthook.prx ke /data/GoldHEN/plugins/
 *            lalu daftarkan di /data/GoldHEN/plugins.ini bagian [CUSA00419].
 *  - Hapus : buang PRX dan barisnya dari plugins.ini.
 * Kontrol: D-Pad Atas/Bawah = pilih, X = jalankan, O = keluar.
 * Kalau font gagal dimuat, aplikasi jatuh ke mode tanpa tampilan (langsung memasang).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sstream>

#include <orbis/libkernel.h>
#include <orbis/Pad.h>
#include <orbis/UserService.h>

#include "graphics.h"
#include "log.h"

#define FRAME_WIDTH   1920
#define FRAME_HEIGHT  1080
#define FRAME_DEPTH      4

#define TITLE_SECTION "[CUSA00419]"
#define PRX_NAME      "scripthook.prx"
#define PRX_SRC       "/app0/assets/payload/" PRX_NAME
#define PLUGIN_DIR    "/data/GoldHEN/plugins"
#define PRX_DST       PLUGIN_DIR "/" PRX_NAME
#define INI_PATH      "/data/GoldHEN/plugins.ini"
#define LOG_PATH      "/data/GoldHEN/jisung_installer.log"
#define FONT_PATH     "/app0/assets/fonts/jisung.ttf"

std::stringstream debugLogStream;

/* ------------------------------------------------------------------ file ops */

static void logline(const char *fmt, int a, int b)
{
    FILE *f = fopen(LOG_PATH, "ab");
    if (!f) return;
    fprintf(f, fmt, a, b);
    fputc('\n', f);
    fclose(f);
}

static void notify(const char *msg)
{
    OrbisNotificationRequest req;
    memset(&req, 0, sizeof req);
    req.targetId = -1;
    req.useIconImageUri = 1;
    snprintf(req.message, sizeof req.message, "%s", msg);
    snprintf(req.iconUri, sizeof req.iconUri, "%s", "cxml://psnotification/tex_icon_system");
    sceKernelSendNotificationRequest(0, &req, sizeof req, 0);
}

static int copy_file(const char *src, const char *dst)
{
    FILE *in = fopen(src, "rb"), *out;
    char *buf; size_t n, total = 0;
    if (!in) return -1;
    out = fopen(dst, "wb");
    if (!out) { fclose(in); return -2; }
    buf = (char *)malloc(65536);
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
    b = (char *)malloc((size_t)sz + 1);
    if (!b) { fclose(f); return NULL; }
    *len = fread(b, 1, (size_t)sz, f);
    b[*len] = 0;
    fclose(f);
    return b;
}

/* Tulis ke plugins.ini; kalau gagal dibuka, hapus file lama lalu buat baru. */
static int write_ini(const char *data)
{
    FILE *f = fopen(INI_PATH, "wb");
    if (!f) {
        logline("fopen(plugins.ini) gagal errno=%d", errno, 0);
        remove(INI_PATH);
        f = fopen(INI_PATH, "wb");
    }
    if (!f) { logline("buat ulang plugins.ini gagal errno=%d", errno, 0); return -2; }
    size_t n = strlen(data);
    if (fwrite(data, 1, n, f) != n) { fclose(f); return -7; }
    fclose(f);
    return 0;
}

static bool prx_exists(void)
{
    FILE *f = fopen(PRX_DST, "rb");
    if (!f) return false;
    fclose(f);
    return true;
}

/* true kalau PRX_DST terdaftar di bawah [CUSA00419] */
static bool ini_registered(void)
{
    size_t len = 0;
    char *t = read_all(INI_PATH, &len);
    bool ok = false;
    if (t) {
        char *sec = strstr(t, TITLE_SECTION);
        if (sec) {
            char *next = strchr(sec + 1, '[');
            char *hit = strstr(sec, PRX_DST);
            ok = hit && (!next || hit < next);
        }
        free(t);
    }
    return ok;
}

static int update_ini_add(void)
{
    size_t len = 0, len2 = 0;
    char *old = read_all(INI_PATH, &len);
    char *out, *chk, *sec = NULL; int r;

    logline("plugins.ini terbaca: %d byte (ada=%d)", (int)len, old != NULL);
    if (ini_registered()) { free(old); return 0; }
    if (old) sec = strstr(old, TITLE_SECTION);

    out = (char *)malloc(len + 512);
    if (!out) { free(old); return -1; }
    out[0] = 0;
    if (old && sec) {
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
    r = write_ini(out);
    free(old); free(out);
    if (r != 0) return r;
    chk = read_all(INI_PATH, &len2);
    if (!chk || !strstr(chk, PRX_DST)) { free(chk); logline("verifikasi plugins.ini gagal", 0, 0); return -6; }
    free(chk);
    return 0;
}

/* buang semua baris yang persis sama dengan PRX_DST */
static int update_ini_remove(void)
{
    size_t len = 0;
    char *old = read_all(INI_PATH, &len);
    if (!old) return 0; /* tidak ada ini = tidak ada yang dihapus */
    char *out = (char *)malloc(len + 2);
    if (!out) { free(old); return -1; }
    size_t o = 0;
    const char *p = old;
    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t ll = eol ? (size_t)(eol - p) : strlen(p);
        size_t cl = ll;
        if (cl && p[cl - 1] == '\r') cl--;
        bool match = (cl == strlen(PRX_DST) && memcmp(p, PRX_DST, cl) == 0);
        if (!match) { memcpy(out + o, p, ll); o += ll; if (eol) out[o++] = '\n'; }
        p += ll + (eol ? 1 : 0);
    }
    out[o] = 0;
    int r = write_ini(out);
    free(old); free(out);
    return r;
}

static char g_msg[160] = "Pilih menu lalu tekan X.";

static bool do_install(void)
{
    sceKernelMkdir("/data/GoldHEN", 0777);
    sceKernelMkdir(PLUGIN_DIR, 0777);
    int r = copy_file(PRX_SRC, PRX_DST);
    if (r != 0) {
        snprintf(g_msg, sizeof g_msg, "GAGAL salin PRX (kode %d). Pastikan GoldHEN aktif.", r);
        notify("Install gagal: salin PRX");
        return false;
    }
    r = update_ini_add();
    if (r != 0) {
        snprintf(g_msg, sizeof g_msg, "PRX tersalin, plugins.ini GAGAL (kode %d, errno %d).", r, errno);
        notify("PRX tersalin, plugins.ini gagal");
        return false;
    }
    logline("selesai sukses", 0, 0);
    snprintf(g_msg, sizeof g_msg, "Mod Menu Jisung Patch terpasang! Buka game CUSA00419.");
    notify("Jisung Patch terpasang!\nBuka game CUSA00419");
    return true;
}

static bool do_uninstall(void)
{
    int r = update_ini_remove();
    remove(PRX_DST);
    if (r != 0) {
        snprintf(g_msg, sizeof g_msg, "Hapus dari plugins.ini GAGAL (kode %d).", r);
        notify("Hapus gagal: plugins.ini");
        return false;
    }
    snprintf(g_msg, sizeof g_msg, "Mod Menu Jisung Patch sudah dihapus.");
    notify("Jisung Patch dihapus");
    return true;
}

/* -------------------------------------------------------------------- UI */

static Scene2D *scene;
static FT_Face fontBig, fontMid, fontSmall;
static const Color BG     = {14, 14, 22};
static const Color PANEL  = {28, 28, 44};
static const Color ACCENT = {255, 168, 0};
static const Color WHITE  = {240, 240, 240};
static const Color GREY   = {150, 150, 170};
static const Color GREEN  = {80, 220, 120};
static const Color RED    = {240, 90, 90};
static const Color BLACK  = {10, 10, 10};

static void text(FT_Face f, int x, int y, const char *s, Color c)
{
    scene->DrawText((char *)s, f, x, y, BG, c);
}

static void draw_frame(int sel, bool prxOk, bool iniOk)
{
    static const char *items[3] = {"Pasang Mod Menu Jisung Patch", "Hapus Mod Menu", "Keluar"};

    scene->FrameBufferFill(BG);
    scene->DrawRectangle(0, 0, FRAME_WIDTH, 12, ACCENT);

    text(fontBig, 200, 190, "INJECTOR JISUNG PATCH", WHITE);
    text(fontSmall, 204, 250, "Installer Mod Menu untuk GTA V (CUSA00419) via GoldHEN", GREY);

    /* panel status */
    scene->DrawRectangle(200, 300, 1520, 150, PANEL);
    text(fontMid, 240, 360, "Plugin PRX", WHITE);
    text(fontMid, 760, 360, prxOk ? "Terpasang" : "Belum terpasang", prxOk ? GREEN : RED);
    text(fontMid, 240, 420, "plugins.ini", WHITE);
    text(fontMid, 760, 420, iniOk ? "Terdaftar" : "Belum terdaftar", iniOk ? GREEN : RED);

    /* menu */
    for (int i = 0; i < 3; i++) {
        int y = 500 + i * 100;
        bool on = (i == sel);
        scene->DrawRectangle(200, y, 1520, 80, on ? ACCENT : PANEL);
        text(fontMid, 240, y + 55, items[i], on ? BLACK : WHITE);
    }

    /* pesan hasil + petunjuk */
    text(fontSmall, 204, 850, g_msg, WHITE);
    text(fontSmall, 204, 990, "D-Pad Atas/Bawah: Pilih    X: Jalankan    O: Keluar", GREY);
}

int main()
{
    setvbuf(stdout, NULL, _IONBF, 0);

    scene = new Scene2D(FRAME_WIDTH, FRAME_HEIGHT, FRAME_DEPTH);
    if (!scene->Init(0xC000000, 2)) {
        logline("Scene2D gagal init", 0, 0);
        do_install();            /* tanpa layar: tetap pasang */
        return 1;
    }

    if (!scene->InitFont(&fontBig, FONT_PATH, 76) ||
        !scene->InitFont(&fontMid, FONT_PATH, 44) ||
        !scene->InitFont(&fontSmall, FONT_PATH, 32)) {
        logline("font gagal dimuat", 0, 0);
        do_install();            /* tanpa tampilan: perilaku lama */
        return 1;
    }

    /* controller */
    int pad = -1, userID = 0;
    scePadInit();
    OrbisUserServiceInitializeParams up;
    up.priority = ORBIS_KERNEL_PRIO_FIFO_LOWEST;
    sceUserServiceInitialize(&up);
    sceUserServiceGetInitialUser(&userID);
    pad = scePadOpen(userID, 0, 0, NULL);

    int sel = 0, frameID = 0;
    unsigned prev = 0xFFFFFFFFu; /* anggap semua tombol "sedang ditahan" sampai dilepas */
    bool prxOk = prx_exists(), iniOk = ini_registered();

    for (;;) {
        OrbisPadData d;
        memset(&d, 0, sizeof d);
        unsigned cur = 0;
        if (pad >= 0 && scePadReadState(pad, &d) == 0) cur = d.buttons;
        unsigned pressed = cur & ~prev;
        prev = cur;

        if (frameID > 20) {
            if (pressed & ORBIS_PAD_BUTTON_UP)   sel = (sel + 2) % 3;
            if (pressed & ORBIS_PAD_BUTTON_DOWN) sel = (sel + 1) % 3;
            if (pressed & ORBIS_PAD_BUTTON_CIRCLE) break;
            if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                if (sel == 0) do_install();
                else if (sel == 1) do_uninstall();
                else break;
                prxOk = prx_exists();
                iniOk = ini_registered();
            }
        }

        draw_frame(sel, prxOk, iniOk);
        scene->SubmitFlip(frameID);
        scene->FrameWait(frameID);
        scene->FrameBufferSwap();
        frameID++;
    }
    return 0;
}
