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
#include <sys/stat.h>   /* chmod */
#include <math.h>
#include <string>
#include <iostream>
#include <sstream>

#include <orbis/libkernel.h>
#include <orbis/Pad.h>
#include <orbis/UserService.h>

/* Keluar lewat System Service supaya PS4 menutup aplikasi dengan normal (tanpa dialog crash). */
#if defined(__has_include)
#  if __has_include(<orbis/SystemService.h>)
#    include <orbis/SystemService.h>
#    define HAVE_SYSTEMSERVICE_H 1
#  endif
#endif
#ifndef HAVE_SYSTEMSERVICE_H
extern "C" int sceSystemServiceLoadExec(const char *path, char *const argv[]);
#endif

/* Scene2D menyimpan framebuffer sebagai anggota private; kita butuh akses langsung supaya bisa
   menyalin satu frame penuh sekaligus (jauh lebih cepat daripada DrawPixel per piksel). */
#define class struct     /* anggota Scene2D private secara bawaan (class); jadikan struct = public */
#include "graphics.h"
#undef class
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
#define FONT_REG      "/app0/assets/fonts/jisung.ttf"
#define FONT_BOLD     "/app0/assets/fonts/jisung_bold.ttf"
#define BG_PATH       "/app0/assets/ui/bg.raw"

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

/* ---- proteksi PRX: izin hanya-baca (r--r--r--) ----
   Catatan: izin file hanya berlaku untuk klien yang tidak berjalan sebagai root.
   FTP bawaan PS4 jailbreak umumnya root, jadi ini lapisan pencegah, bukan jaminan mutlak. */
#define PRX_MODE_LOCKED   0444
#define PRX_MODE_UNLOCKED 0666

static void prx_unlock(void) { chmod(PRX_DST, PRX_MODE_UNLOCKED); }   /* sebelum timpa/hapus */
static void prx_lock(void)
{
    if (chmod(PRX_DST, PRX_MODE_LOCKED) != 0) logline("chmod 0444 PRX gagal errno=%d", errno, 0);
}

static bool prx_exists(void)
{
    FILE *f = fopen(PRX_DST, "rb");
    if (!f) return false;
    fclose(f);
    return true;
}

/* true kalau PRX_DST terdaftar di bawah [CUSA00419] pada teks t */
static bool buf_registered(const char *t)
{
    if (!t) return false;
    char *sec = strstr((char *)t, TITLE_SECTION);
    if (!sec) return false;
    char *next = strchr(sec + 1, '[');
    char *hit = strstr(sec, PRX_DST);
    return hit && (!next || hit < next);
}

/* true kalau PRX_DST terdaftar di bawah [CUSA00419] */
static bool ini_registered(void)
{
    size_t len = 0;
    char *t = read_all(INI_PATH, &len);
    bool ok = buf_registered(t);
    free(t);
    return ok;
}

/* Baris plugin lama yang bentrok dan harus dibuang otomatis saat pasang Jisung Patch */
static const char *CONFLICT_LINES[] = {
    "/data/GoldHEN/plugins/BeachMenu156.prx",
    "/data/GoldHEN/plugins/Velora.sprx",
    "/data/GoldHEN/plugins/Oxagon_156.prx",
    "/data/GoldHEN/plugins/dimz.prx",
    "/data/GoldHEN/plugins/orbx.prx",
    "/data/GoldHEN/plugins/BeachMenu156.prx=true",
    "/data/GoldHEN/plugins/Velora.sprx=true",
    "/data/GoldHEN/plugins/Oxagon_156.prx=true",
      "/data/GoldHEN/plugins/dimz.prx=true",
       "/data/GoldHEN/plugins/orbx.prx=true",
};

static bool is_conflict_line(const char *p, size_t ll)
{
    while (ll && (*p == ' ' || *p == '\t')) { p++; ll--; }
    while (ll && (p[ll - 1] == '\r' || p[ll - 1] == ' ' || p[ll - 1] == '\t')) ll--;
    for (size_t i = 0; i < sizeof(CONFLICT_LINES) / sizeof(CONFLICT_LINES[0]); i++)
        if (ll == strlen(CONFLICT_LINES[i]) && memcmp(p, CONFLICT_LINES[i], ll) == 0) return true;
    return false;
}

/* salinan teks tanpa baris bentrok; *removed = jumlah baris yang dibuang. Caller free(). */
static char *strip_conflicts(const char *src, size_t len, int *removed)
{
    char *out = (char *)malloc(len + 2);
    if (!out) return NULL;
    size_t o = 0;
    const char *p = src;
    *removed = 0;
    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t ll = eol ? (size_t)(eol - p) : strlen(p);
        if (is_conflict_line(p, ll)) {
            (*removed)++;
        } else {
            memcpy(out + o, p, ll); o += ll;
            if (eol) out[o++] = '\n';
        }
        p += ll + (eol ? 1 : 0);
    }
    out[o] = 0;
    return out;
}

static int update_ini_add(void)
{
    size_t len = 0, len2 = 0;
    char *raw = read_all(INI_PATH, &len);
    char *old = NULL, *out, *chk, *sec = NULL;
    int r, removed = 0;

    logline("plugins.ini terbaca: %d byte (ada=%d)", (int)len, raw != NULL);

    /* buang BeachMenu / Velora / Oxagon dari plugins.ini (di bagian mana pun) */
    if (raw) {
        old = strip_conflicts(raw, len, &removed);
        free(raw);
        if (!old) return -1;
        len = strlen(old);
    }
    logline("baris plugin bentrok dihapus: %d", removed, 0);

    if (buf_registered(old)) {            /* sudah terdaftar: cukup simpan hasil pembersihan */
        r = removed ? write_ini(old) : 0;
        free(old);
        return r;
    }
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
    prx_unlock();                     /* kalau sudah ada & terkunci, buka dulu supaya bisa ditimpa */
    int r = copy_file(PRX_SRC, PRX_DST);
    if (r == 0) prx_lock();           /* kunci: hanya-baca */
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
    snprintf(g_msg, sizeof g_msg, "Mod Menu Jisung Patch terpasang! Buka game GTA 5 JISUNG PATCH.");
    notify("Jisung Patch terpasang!\nBuka game GTA 5 JISUNG PATCH");
    return true;
}

static bool do_uninstall(void)
{
    int r = update_ini_remove();
    prx_unlock();                     /* PRX terkunci hanya-baca; buka dulu agar installer bisa menghapus */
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

#define W FRAME_WIDTH
#define H FRAME_HEIGHT

static Scene2D *scene;
static FT_Face fReg28, fReg34, fBold34, fBold30, fBold74;
static uint32_t *bb;      /* frame yang sedang digambar (RAM biasa, boleh dibaca) */
static uint32_t *bgbuf;   /* latar belakang jadi (artwork + panel) */

static const Color PINK   = {255, 60, 205};
static const Color PURPLE = {128, 60, 255};
static const Color WHITE  = {245, 245, 250};
static const Color LAV    = {200, 185, 255};
static const Color GREEN  = {90, 235, 140};
static const Color RED    = {255, 100, 110};
static const Color BLACK  = {8, 6, 16};

static inline void blend_px(int x, int y, Color c, int a)
{
    if (x < 0 || y < 0 || x >= W || y >= H || a <= 0) return;
    uint32_t *p = &bb[y * W + x];
    uint32_t d = *p;
    int dr = (d >> 16) & 255, dg = (d >> 8) & 255, db = d & 255;
    if (a > 255) a = 255;
    int r = dr + (((int)c.r - dr) * a) / 255;
    int g = dg + (((int)c.g - dg) * a) / 255;
    int b = db + (((int)c.b - db) * a) / 255;
    *p = 0x80000000u | (r << 16) | (g << 8) | b;
}

/* kotak membulat dengan gradasi horizontal c1 -> c2 dan transparansi a */
static void rrect(int x, int y, int w, int h, int rad, Color c1, Color c2, int a)
{
    for (int j = 0; j < h; j++) {
        int inset = 0;
        if (j < rad)           { int dy = rad - j;       inset = rad - (int)sqrtf((float)(rad * rad - dy * dy)); }
        else if (j >= h - rad) { int dy = j - (h - rad); inset = rad - (int)sqrtf((float)(rad * rad - dy * dy)); }
        for (int i = inset; i < w - inset; i++) {
            Color c;
            c.r = (uint8_t)(c1.r + ((int)c2.r - c1.r) * i / (w > 1 ? w - 1 : 1));
            c.g = (uint8_t)(c1.g + ((int)c2.g - c1.g) * i / (w > 1 ? w - 1 : 1));
            c.b = (uint8_t)(c1.b + ((int)c2.b - c1.b) * i / (w > 1 ? w - 1 : 1));
            blend_px(x + i, y + j, c, a);
        }
    }
}

static void rrect_border(int x, int y, int w, int h, int rad, int t, Color c, int a)
{
    /* garis tepi = kotak luar dikurangi kotak dalam (digambar sebagai 4 sisi lurus + sudut kasar) */
    for (int i = rad; i < w - rad; i++)
        for (int k = 0; k < t; k++) { blend_px(x + i, y + k, c, a); blend_px(x + i, y + h - 1 - k, c, a); }
    for (int j = rad; j < h - rad; j++)
        for (int k = 0; k < t; k++) { blend_px(x + k, y + j, c, a); blend_px(x + w - 1 - k, y + j, c, a); }
    for (int j = 0; j < rad; j++) {
        int dy = rad - j;
        int inx = rad - (int)sqrtf((float)(rad * rad - dy * dy));
        for (int k = 0; k < t; k++) {
            blend_px(x + inx + k, y + j, c, a);           blend_px(x + w - 1 - inx - k, y + j, c, a);
            blend_px(x + inx + k, y + h - 1 - j, c, a);   blend_px(x + w - 1 - inx - k, y + h - 1 - j, c, a);
        }
    }
}

static void dot(int cx, int cy, int r, Color c)
{
    for (int j = -r; j <= r; j++)
        for (int i = -r; i <= r; i++)
            if (i * i + j * j <= r * r) blend_px(cx + i, cy + j, c, 255);
}

static void arrow(int x, int cy, int hh, Color c)  /* segitiga menghadap kanan */
{
    for (int i = 0; i < hh; i++) {
        int half = (hh - i) * 6 / 10;
        for (int j = -half; j <= half; j++) blend_px(x + i, cy + j, c, 255);
    }
}

static int text_width(FT_Face f, const char *s, int spacing = 0)
{
    int w = 0;
    for (; *s; s++) {
        FT_UInt gi = FT_Get_Char_Index(f, (unsigned char)*s);
        if (FT_Load_Glyph(f, gi, FT_LOAD_DEFAULT)) continue;
        w += (f->glyph->advance.x >> 6) + spacing;
    }
    return w;
}

static void draw_text(FT_Face f, int x, int y, const char *s, Color c, int a = 255, int spacing = 0)
{
    FT_GlyphSlot slot = f->glyph;
    for (; *s; s++) {
        FT_UInt gi = FT_Get_Char_Index(f, (unsigned char)*s);
        if (FT_Load_Glyph(f, gi, FT_LOAD_DEFAULT)) continue;
        if (FT_Render_Glyph(slot, ft_render_mode_normal)) continue;
        int bx = x + slot->bitmap_left, by = y - slot->bitmap_top;
        for (int r = 0; r < (int)slot->bitmap.rows; r++)
            for (int q = 0; q < (int)slot->bitmap.width; q++) {
                int cov = slot->bitmap.buffer[r * slot->bitmap.pitch + q];
                if (cov) blend_px(bx + q, by + r, c, cov * a / 255);
            }
        x += (slot->advance.x >> 6) + spacing;
    }
}

static void draw_text_shadow(FT_Face f, int x, int y, const char *s, Color c, Color sh, int off)
{
    draw_text(f, x + off, y + off, s, sh, 200);
    draw_text(f, x, y, s, c);
}

/* bungkus teks per kata sesuai lebar maksimum; return jumlah baris */
static int draw_wrapped(FT_Face f, int x, int y, int maxw, int lineh, const char *s, Color c, int maxLines)
{
    char line[200]; int ll = 0, lines = 0;
    const char *p = s;
    line[0] = 0;
    while (*p && lines < maxLines) {
        char word[100]; int wl = 0;
        while (*p == ' ') p++;
        while (*p && *p != ' ' && wl < 99) word[wl++] = *p++;
        word[wl] = 0;
        if (!wl) break;
        char trial[300];
        snprintf(trial, sizeof trial, "%s%s%s", line, ll ? " " : "", word);
        if (ll && text_width(f, trial) > maxw) {
            draw_text(f, x, y + lines * lineh, line, c);
            lines++; line[0] = 0; ll = 0;
            if (lines >= maxLines) return lines;
        }
        snprintf(line + ll, sizeof line - ll, "%s%s", ll ? " " : "", word);
        ll = (int)strlen(line);
    }
    if (ll && lines < maxLines) { draw_text(f, x, y + lines * lineh, line, c); lines++; }
    return lines;
}

/* latar cadangan kalau bg.raw tidak ada: gradasi gelap ungu */
static void make_fallback_bg(void)
{
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            int t = y * 255 / H;
            int r = 22 + t / 10, g = 8, b = 40 + t / 6;
            bgbuf[y * W + x] = 0x80000000u | (r << 16) | (g << 8) | b;
        }
}

static void load_bg(void)
{
    size_t need = (size_t)W * H * 4, got = 0;
    FILE *f = fopen(BG_PATH, "rb");
    if (f) { got = fread(bgbuf, 1, need, f); fclose(f); }
    if (got != need) { logline("bg.raw tidak ada/rusak (%d byte)", (int)got, 0); make_fallback_bg(); }
}

/* gambar seluruh UI ke bb */
static void render(int sel, bool prxOk, bool iniOk, const char *msg, int msgState)
{
    static const char *items[3] = {"Pasang Mod Menu Jisung Patch", "Hapus Mod Menu", "Keluar"};
    const int PX = 70, PW = 700;

    memcpy(bb, bgbuf, (size_t)W * H * 4);

    /* ---- judul ---- */
    draw_text(fBold30, PX, 118, "INJECTOR", PINK, 255, 10);
    rrect(PX, 134, 120, 6, 3, PINK, PURPLE, 255);
    draw_text_shadow(fBold74, PX - 2, 222, "JISUNG PATCH", WHITE, PURPLE, 4);
    draw_text(fReg28, PX, 272, "Installer Mod Menu GTA V  |  CUSA00419", LAV, 230);

    /* ---- kartu status ---- */
    rrect(PX, 318, PW, 156, 18, BLACK, BLACK, 165);
    rrect_border(PX, 318, PW, 156, 18, 2, PURPLE, 150);
    rrect(PX, 340, 6, 112, 3, PINK, PURPLE, 255);
    const char *vals[2]  = { prxOk ? "Terpasang" : "Belum terpasang", iniOk ? "Terdaftar" : "Belum terdaftar" };
    bool ok[2] = { prxOk, iniOk };
    const char *labs[2]  = { "Plugin PRX", "plugins.ini" };
    for (int i = 0; i < 2; i++) {
        int by = 384 + i * 54;
        draw_text(fReg34, PX + 36, by, labs[i], WHITE, 235);
        int vx = PX + 360;                       /* kolom nilai rata kiri, titik sejajar */
        draw_text(fBold34, vx, by, vals[i], ok[i] ? GREEN : RED);
        dot(vx - 26, by - 12, 9, ok[i] ? GREEN : RED);
    }

    /* ---- menu ---- */
    for (int i = 0; i < 3; i++) {
        int y = 512 + i * 112, h = 92;
        bool on = (i == sel);
        if (on) {
            rrect(PX - 4, y - 4, PW + 8, h + 8, 24, PINK, PURPLE, 70);   /* cahaya di luar */
            rrect(PX, y, PW, h, 20, PINK, PURPLE, 255);
            rrect_border(PX, y, PW, h, 20, 2, WHITE, 200);
            arrow(PX + 30, y + h / 2, 22, WHITE);
            draw_text(fBold34, PX + 72, y + 59, items[i], WHITE);
        } else {
            rrect(PX, y, PW, h, 20, BLACK, BLACK, 150);
            rrect_border(PX, y, PW, h, 20, 2, LAV, 70);
            draw_text(fReg34, PX + 72, y + 59, items[i], WHITE, 225);
        }
    }

    /* ---- kotak pesan ---- */
    rrect(PX, 862, PW, 104, 18, BLACK, BLACK, 165);
    Color mc = msgState == 1 ? GREEN : (msgState == 2 ? RED : LAV);
    rrect(PX, 878, 6, 72, 3, mc, mc, 255);
    draw_wrapped(fReg28, PX + 32, 905, PW - 64, 36, msg, WHITE, 2);

    /* ---- petunjuk ---- */
    draw_text(fReg28, PX, 1032, "Atas/Bawah: Pilih     X: Jalankan     O: Keluar", LAV, 200);
}

static void present(void)
{
    memcpy(scene->frameBuffers[scene->activeFrameBufferIdx], bb, (size_t)W * H * 4);
}

/* Keluar bersih: tutup controller lalu minta sistem menutup aplikasi (kembali ke Home),
   bukan return dari main() yang di PS4 dianggap crash (CE-xxxxx). */
static void exit_app(int pad)
{
    if (pad >= 0) scePadClose(pad);
    sceKernelUsleep(200000);                 /* beri waktu frame terakhir selesai */
    sceSystemServiceLoadExec("exit", NULL);  /* tidak kembali kalau berhasil */
    sceKernelUsleep(1000000);
    exit(0);                                 /* cadangan kalau LoadExec gagal */
}

int main()
{
    setvbuf(stdout, NULL, _IONBF, 0);

    scene = new Scene2D(FRAME_WIDTH, FRAME_HEIGHT, FRAME_DEPTH);
    if (!scene->Init(0xC000000, 2)) {
        logline("Scene2D gagal init", 0, 0);
        do_install();            /* tanpa layar: tetap pasang */
        exit_app(-1);
        return 0;
    }

    bb    = (uint32_t *)malloc((size_t)W * H * 4);
    bgbuf = (uint32_t *)malloc((size_t)W * H * 4);

    bool fontOk = scene->InitFont(&fReg28, FONT_REG, 28) && scene->InitFont(&fReg34, FONT_REG, 34);
    /* huruf tebal: kalau file bold tidak ada, pakai yang reguler */
    if (!scene->InitFont(&fBold34, FONT_BOLD, 34) || !scene->InitFont(&fBold30, FONT_BOLD, 30) ||
        !scene->InitFont(&fBold74, FONT_BOLD, 74)) {
        fBold34 = fReg34;
        fontOk = fontOk && scene->InitFont(&fBold30, FONT_REG, 30) && scene->InitFont(&fBold74, FONT_REG, 74);
    }
    if (!bb || !bgbuf || !fontOk) {
        logline("font/memori gagal (%d)", fontOk, 0);
        do_install();            /* tanpa tampilan: perilaku lama */
        exit_app(-1);
        return 0;
    }
    load_bg();

    /* controller */
    int pad = -1, userID = 0;
    scePadInit();
    OrbisUserServiceInitializeParams up;
    up.priority = ORBIS_KERNEL_PRIO_FIFO_LOWEST;
    sceUserServiceInitialize(&up);
    sceUserServiceGetInitialUser(&userID);
    pad = scePadOpen(userID, 0, 0, NULL);

    int sel = 0, frameID = 0, msgState = 0;
    unsigned prev = 0xFFFFFFFFu; /* anggap semua tombol "sedang ditahan" sampai dilepas */
    bool prxOk = prx_exists(), iniOk = ini_registered();
    bool dirty = true;

    for (;;) {
        OrbisPadData d;
        memset(&d, 0, sizeof d);
        unsigned cur = 0;
        if (pad >= 0 && scePadReadState(pad, &d) == 0) cur = d.buttons;
        unsigned pressed = cur & ~prev;
        prev = cur;

        if (frameID > 20) {
            if (pressed & ORBIS_PAD_BUTTON_UP)   { sel = (sel + 2) % 3; dirty = true; }
            if (pressed & ORBIS_PAD_BUTTON_DOWN) { sel = (sel + 1) % 3; dirty = true; }
            if (pressed & ORBIS_PAD_BUTTON_CIRCLE) break;
            if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                if (sel == 0)      msgState = do_install() ? 1 : 2;
                else if (sel == 1) msgState = do_uninstall() ? 1 : 2;
                else break;
                prxOk = prx_exists();
                iniOk = ini_registered();
                dirty = true;
            }
        }

        if (dirty) { render(sel, prxOk, iniOk, g_msg, msgState); dirty = false; }
        present();
        scene->SubmitFlip(frameID);
        scene->FrameWait(frameID);
        scene->FrameBufferSwap();
        frameID++;
    }
    exit_app(pad);
    return 0;
}
