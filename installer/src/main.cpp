/*
 * Injector Jisung Patch - installer homebrew PS4 (OpenOrbis).
 * Menu di layar: Pasang Mod Menu / Pasang update.rpf / Hapus Mod Menu / Keluar.
 *  - Pasang: salin /app0/assets/payload/scripthook.prx ke /data/GoldHEN/plugins/
 *            lalu daftarkan di /data/GoldHEN/plugins.ini bagian [CUSA00419].
 *  - Pasang update.rpf: salin afr.prx ke /data/GoldHEN/plugins/ (didaftarkan di bagian [default])
 *            dan update.rpf ke /data/GoldHEN/AFR/CUSA00419/update/ (folder CUSA00419 lama dihapus dulu).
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
#include <vector>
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
#define AFR_SRC       "/app0/assets/payload/afr.prx"
#define AFR_DST       PLUGIN_DIR "/afr.prx"
#define AFR_SECTION   "[default]"
#define RPF_SRC       "/app0/assets/payload/update.rpf"
#define AFR_TITLE_DIR "/data/GoldHEN/AFR/CUSA00419"
#define RPF_DIR       AFR_TITLE_DIR "/update"
#define RPF_DST       RPF_DIR "/update.rpf"
#define RPF_TMP       RPF_DST ".tmp"
/* 1 = saat pasang Mod Menu, baris plugin lain yang bentrok (BeachMenu/Velora/Oxagon/dimz/orbx) ikut dibuang dari plugins.ini.
   0 = hanya menambah baris scripthook.prx, tidak menyentuh baris lain. */
#define STRIP_CONFLICTS 1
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

static void (*g_redraw)(void) = NULL;   /* diisi main() kalau tampilan aktif */
static char g_msg[160] = "Pilih menu lalu tekan X.";
static int g_prog = -1;                 /* progres 0..100 untuk bar di kotak pesan; -1 = bar disembunyikan */
static int g_pbase = 0, g_pspan = 100;  /* rentang bar yang dipakai copy_file (base .. base+span) */
static int g_sel = 0;                   /* menu yang sedang dipilih (dipakai saat menggambar ulang) */
static unsigned long long g_ctotal = 0, g_csize = 0;   /* byte terbaca / ukuran sumber, untuk pesan galat */

/* set progres + pesan lalu gambar ulang (kalau tampilan aktif) */
static void step(int prog, const char *msg)
{
    g_prog = prog;
    snprintf(g_msg, sizeof g_msg, "%s", msg);
    if (g_redraw) g_redraw();
}

/* label != NULL: tampilkan persentase + bar progres di layar.
   Kode: 0 ok, -1 sumber tak bisa dibuka, -2 tujuan tak bisa dibuat, -3 memori, -4 gagal tulis,
   -5 kosong, -6 galat baca (ukuran tidak cocok), -9 ukuran file tujuan tidak sama dengan yang ditulis. */
static int copy_file(const char *src, const char *dst, const char *label = NULL)
{
    FILE *in, *out;
    char *buf; size_t n;
    unsigned long long total = 0, size = 0, size2 = 0, dsz = 0;
    int last = -1;
    struct stat st, ds;
    const size_t CHUNK = 256 * 1024;

    errno = 0;                          /* supaya errno yang tampil bukan sisa dari mkdir */
    g_ctotal = g_csize = 0;
    in = fopen(src, "rb");
    if (!in) { logline("buka sumber gagal errno=%d", errno, 0); return -1; }
    if (stat(src, &st) == 0) size = (unsigned long long)st.st_size;
    if (fseek(in, 0, SEEK_END) == 0) {  /* ukuran kedua lewat ftell, sebagai pembanding stat */
        long e = ftell(in);
        if (e > 0) size2 = (unsigned long long)e;
        fseek(in, 0, SEEK_SET);
    }
    if (!size) size = size2;
    g_csize = size;
    out = fopen(dst, "wb");
    if (!out) { logline("buka tujuan gagal errno=%d", errno, 0); fclose(in); return -2; }
    buf = (char *)malloc(CHUNK);
    if (!buf) { fclose(in); fclose(out); return -3; }
    while ((n = fread(buf, 1, CHUNK, in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) { free(buf); fclose(in); fclose(out); return -4; }
        total += n;
        g_ctotal = total;
        if (label && size && g_redraw) {
            int pct = (int)(total * 100 / size);
            if (pct > 100) pct = 100;
            if (pct != last) {
                last = pct;
                g_prog = g_pbase + pct * g_pspan / 100;
                snprintf(g_msg, sizeof g_msg, "Menyalin %s... %d%% (jangan tutup aplikasi)", label, pct);
                g_redraw();
            }
        }
    }
    bool readErr = ferror(in) != 0;
    free(buf); fclose(in);
    if (fclose(out) != 0) return -4;
    if (stat(dst, &ds) == 0) dsz = (unsigned long long)ds.st_size;
    logline("salin: %d KB terbaca dari %d KB", (int)(total / 1024), (int)(size / 1024));
    logline("  ferror=%d, ukuran tujuan=%d KB", readErr, (int)(dsz / 1024));
    if (!total) return -5;
    if (dsz != total) return -9;        /* yang tertulis harus sama dengan yang terbaca */
    /* Dulu: ukuran sumber (stat) harus persis sama, sehingga salinan yang utuh pun ditolak (-6)
       kalau stat di /app0 memberi angka lain. Sekarang cukup: tidak ada galat baca, atau ukurannya cocok. */
    bool sizeOk = (total == size || total == size2);
    if (readErr && !sizeOk) return -6;
    return 0;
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

static bool file_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

static bool prx_exists(void) { return file_exists(PRX_DST); }

/* Cari baris yang isinya persis 'want' (spasi/CR diabaikan), mulai dari p.
   stopAtSection: berhenti begitu bertemu header bagian lain. Mengembalikan awal baris. */
static const char *find_line(const char *p, const char *want, bool stopAtSection)
{
    size_t wl = strlen(want);
    while (p && *p) {
        const char *eol = strchr(p, '\n');
        const char *a = p, *z = eol ? eol : p + strlen(p);
        while (a < z && (*a == ' ' || *a == '\t')) a++;
        while (z > a && (z[-1] == '\r' || z[-1] == ' ' || z[-1] == '\t')) z--;
        size_t ll = (size_t)(z - a);
        if (ll >= wl && memcmp(a, want, wl) == 0 &&
            (ll == wl || (ll == wl + 5 && memcmp(a + wl, "=true", 5) == 0))) return p;
        if (stopAtSection && ll && *a == '[') return NULL;
        p = eol ? eol + 1 : NULL;
    }
    return NULL;
}

/* true kalau path terdaftar di bawah bagian section */
static bool buf_has(const char *t, const char *section, const char *path)
{
    const char *sec = t ? find_line(t, section, false) : NULL;
    if (!sec) return false;
    const char *body = strchr(sec, '\n');
    return body && find_line(body + 1, path, true);
}

/* Sisipkan path tepat di bawah header section; bagian dibuat kalau belum ada
   ([default] di paling atas, lainnya di paling bawah). Caller free(). */
static char *ini_insert(const char *t, const char *section, const char *path, bool newAtTop)
{
    size_t len = strlen(t), cap = len + strlen(section) + strlen(path) + 8;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;
    const char *sec = find_line(t, section, false);
    if (sec) {
        const char *eol = strchr(sec, '\n');
        size_t head = eol ? (size_t)(eol - t) + 1 : len;
        snprintf(out, cap, "%.*s%s%s\n%s", (int)head, t, eol ? "" : "\n", path, t + head);
    } else if (newAtTop) {
        snprintf(out, cap, "%s\n%s\n%s", section, path, t);
    } else {
        snprintf(out, cap, "%s%s%s\n%s\n", t, (len && t[len - 1] != '\n') ? "\n" : "", section, path);
    }
    return out;
}

static bool ini_has(const char *section, const char *path)
{
    size_t len = 0;
    char *t = read_all(INI_PATH, &len);
    bool ok = buf_has(t, section, path);
    free(t);
    return ok;
}

static bool ini_registered(void) { return ini_has(TITLE_SECTION, PRX_DST); }

#if STRIP_CONFLICTS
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

#endif

static int update_ini_add(void)
{
    size_t len = 0;
    char *raw = read_all(INI_PATH, &len);
    char *text;
    int removed = 0;
    bool changed = false;

    logline("plugins.ini terbaca: %d byte (ada=%d)", (int)len, raw != NULL);

    /* buang BeachMenu / Velora / Oxagon dari plugins.ini (di bagian mana pun) */
#if STRIP_CONFLICTS
    text = strip_conflicts(raw ? raw : "", len, &removed);
    free(raw);
    if (!text) return -1;
    logline("baris plugin bentrok dihapus: %d", removed, 0);
    if (removed) changed = true;
#else
    (void)removed;
    text = strdup(raw ? raw : "");
    free(raw);
    if (!text) return -1;
#endif

    if (!buf_has(text, TITLE_SECTION, PRX_DST)) {
        char *n = ini_insert(text, TITLE_SECTION, PRX_DST, false);
        free(text);
        if (!n) return -1;
        text = n; changed = true;
    }
    int r = changed ? write_ini(text) : 0;
    free(text);
    if (r != 0) return r;
    if (!ini_registered()) { logline("verifikasi plugins.ini gagal", 0, 0); return -6; }
    return 0;
}

/* daftarkan afr.prx di bawah [default] */
static int update_ini_add_afr(void)
{
    size_t len = 0;
    char *raw = read_all(INI_PATH, &len);
    if (raw && buf_has(raw, AFR_SECTION, AFR_DST)) { free(raw); return 0; }
    char *text = ini_insert(raw ? raw : "", AFR_SECTION, AFR_DST, true);
    free(raw);
    if (!text) return -1;
    int r = write_ini(text);
    free(text);
    if (r != 0) return r;
    if (!ini_has(AFR_SECTION, AFR_DST)) { logline("verifikasi baris afr gagal", 0, 0); return -6; }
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

/* entri direktori gaya FreeBSD (yang dikembalikan sceKernelGetdents) */
struct KDirent { uint32_t fileno; uint16_t reclen; uint8_t type; uint8_t namlen; char name[256]; };
#define KDT_DIR 4

/* Hapus folder beserta seluruh isinya. Symlink hanya dibuang link-nya, tidak diikuti.
   Folder yang tidak ada dianggap sukses. */
static bool remove_tree(const std::string &dir, int depth = 0)
{
    if (!file_exists(dir.c_str())) return true;
    if (depth > 16) return false;
    int fd = sceKernelOpen(dir.c_str(), 0 /* O_RDONLY */, 0);
    if (fd < 0) return false;

    /* catat dulu semua isinya, baru hapus (jangan menghapus sambil membaca daftar) */
    std::vector<std::pair<std::string, int> > items;
    std::vector<char> buf(65536);
    int n;
    while ((n = sceKernelGetdents(fd, &buf[0], (int)buf.size())) > 0) {
        for (int off = 0; off < n; ) {
            const KDirent *e = (const KDirent *)&buf[off];
            if (!e->reclen) break;
            if (e->fileno && strcmp(e->name, ".") && strcmp(e->name, ".."))
                items.push_back(std::make_pair(dir + "/" + e->name, (int)e->type));
            off += e->reclen;
        }
    }
    sceKernelClose(fd);
    if (n < 0) return false;

    for (size_t i = 0; i < items.size(); i++) {
        const char *p = items[i].first.c_str();
        if (items[i].second == KDT_DIR) {
            if (!remove_tree(items[i].first, depth + 1)) return false;
        } else if (sceKernelUnlink(p) != 0) {
            chmod(p, 0666);                     /* file hanya-baca: buka izinnya lalu coba lagi */
            if (sceKernelUnlink(p) != 0) return false;
        }
    }
    return sceKernelRmdir(dir.c_str()) == 0;
}

/* update.rpf disalin ke .tmp dulu, supaya salinan yang gagal tidak meninggalkan file rusak.
   Kalau folder AFR/CUSA00419 sudah ada, dihapus dulu beserta isinya, lalu dibuat ulang. */
static int install_rpf(void)
{
    step(3, "Menghapus folder AFR/CUSA00419 lama...");
    if (!remove_tree(AFR_TITLE_DIR)) { logline("hapus folder AFR lama gagal", 0, 0); return -8; }
    step(5, "Menyiapkan folder AFR...");
    sceKernelMkdir("/data/GoldHEN", 0777);
    sceKernelMkdir("/data/GoldHEN/AFR", 0777);
    sceKernelMkdir(AFR_TITLE_DIR, 0777);
    sceKernelMkdir(RPF_DIR, 0777);
    g_pbase = 8; g_pspan = 80;                        /* bar 8% .. 88% */
    int r = copy_file(RPF_SRC, RPF_TMP, "update.rpf");
    if (r == 0) {
        step(90, "Memasang update.rpf...");
        if (rename(RPF_TMP, RPF_DST) != 0) {          /* timpa update.rpf lama kalau ada */
            remove(RPF_DST);
            if (rename(RPF_TMP, RPF_DST) != 0) r = -7;
        }
    }
    if (r != 0) remove(RPF_TMP);
    return r;
}

static bool do_install(void)
{
    step(2, "Menyiapkan folder plugin...");
    sceKernelMkdir("/data/GoldHEN", 0777);
    sceKernelMkdir(PLUGIN_DIR, 0777);
    prx_unlock();                     /* kalau sudah ada & terkunci, buka dulu supaya bisa ditimpa */
    g_pbase = 5; g_pspan = 70;                        /* bar 5% .. 75% */
    int r = copy_file(PRX_SRC, PRX_DST, "scripthook.prx");
    if (r == 0) prx_lock();           /* kunci: hanya-baca */
    if (r != 0) {
        g_prog = -1;
        if (r == -1) snprintf(g_msg, sizeof g_msg, "GAGAL: scripthook.prx tidak ada di dalam PKG (kode -1). Build ulang PKG.");
        else snprintf(g_msg, sizeof g_msg, "GAGAL salin PRX (kode %d, terbaca %d dari %d KB). Pastikan GoldHEN aktif.",
                      r, (int)(g_ctotal / 1024), (int)(g_csize / 1024));
        notify("Install gagal: salin PRX");
        return false;
    }
    step(80, "Mendaftarkan plugin di plugins.ini...");
    r = update_ini_add();
    if (r != 0) {
        g_prog = -1;
        snprintf(g_msg, sizeof g_msg, "PRX tersalin, plugins.ini GAGAL (kode %d, errno %d).", r, errno);
        notify("PRX tersalin, plugins.ini gagal");
        return false;
    }
    logline("selesai sukses", 0, 0);
    step(100, "Mod Menu Jisung Patch terpasang! Buka game GTA 5 JISUNG PATCH.");
    notify("Jisung Patch terpasang!\nBuka game GTA 5 JISUNG PATCH");
    return true;
}

static bool do_install_rpf(void)
{
    /* 1) update.rpf -> /data/GoldHEN/AFR/CUSA00419/update/ (folder dibuat kalau belum ada) */
    int r = install_rpf();
    if (r == -8) {
        g_prog = -1;
        snprintf(g_msg, sizeof g_msg, "GAGAL menghapus folder AFR/CUSA00419 lama. Hapus manual lewat FTP.");
        notify("Install gagal: folder AFR lama");
        return false;
    }
    if (r != 0) {
        g_prog = -1;
        if (r == -1) snprintf(g_msg, sizeof g_msg, "GAGAL: update.rpf tidak ada di dalam PKG (kode -1). Build ulang PKG.");
        else snprintf(g_msg, sizeof g_msg, "GAGAL salin update.rpf (kode %d, terbaca %d dari %d KB). Cek ruang kosong HDD.",
                      r, (int)(g_ctotal / 1024), (int)(g_csize / 1024));
        notify("Install gagal: salin update.rpf");
        return false;
    }

    /* 2) afr.prx -> /data/GoldHEN/plugins/ */
    sceKernelMkdir(PLUGIN_DIR, 0777);
    g_pbase = 92; g_pspan = 3;                        /* bar 92% .. 95% */
    r = copy_file(AFR_SRC, AFR_DST, "afr.prx");
    if (r != 0) {
        g_prog = -1;
        if (r == -1) snprintf(g_msg, sizeof g_msg, "update.rpf terpasang, tapi afr.prx tidak ada di dalam PKG (kode -1).");
        else snprintf(g_msg, sizeof g_msg, "update.rpf terpasang, GAGAL salin afr.prx (kode %d, terbaca %d dari %d KB).",
                      r, (int)(g_ctotal / 1024), (int)(g_csize / 1024));
        notify("Install gagal: salin afr.prx");
        return false;
    }

    /* 3) tulis baris afr.prx di plugins.ini */
    step(96, "Mendaftarkan afr.prx di plugins.ini...");
    r = update_ini_add_afr();
    if (r != 0) {
        g_prog = -1;
        snprintf(g_msg, sizeof g_msg, "update.rpf dan afr.prx tersalin, plugins.ini GAGAL (kode %d, errno %d).", r, errno);
        notify("plugins.ini gagal");
        return false;
    }
    logline("pasang update.rpf sukses", 0, 0);
    step(100, "update.rpf dan AFR terpasang!");
    notify("update.rpf dan AFR terpasang!");
    return true;
}

static bool do_uninstall(void)
{
    g_prog = -1;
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
    static const char *items[4] = {"Pasang Mod Menu Jisung Patch", "Pasang update.rpf", "Hapus Mod Menu", "Keluar"};
    const int PX = 70, PW = 700;

    memcpy(bb, bgbuf, (size_t)W * H * 4);

    /* ---- judul ---- */
    draw_text(fBold30, PX, 118, "INJECTOR", PINK, 255, 10);
    rrect(PX, 134, 120, 6, 3, PINK, PURPLE, 255);
    draw_text_shadow(fBold74, PX - 2, 222, "JISUNG PATCH", WHITE, PURPLE, 4);
    draw_text(fReg28, PX, 272, "Installer Mod Menu GTA V  |  CUSA00419", LAV, 230);

    /* ---- kartu status ---- */
    rrect(PX, 312, PW, 178, 18, BLACK, BLACK, 165);
    rrect_border(PX, 312, PW, 178, 18, 2, PURPLE, 150);
    rrect(PX, 332, 6, 138, 3, PINK, PURPLE, 255);
    bool afrOk = file_exists(AFR_DST) && ini_has(AFR_SECTION, AFR_DST), rpfOk = file_exists(RPF_DST);
    bool ok[4] = { prxOk, iniOk, afrOk, rpfOk };
    const char *vals[4] = { prxOk ? "Terpasang" : "Belum terpasang", iniOk ? "Terdaftar" : "Belum terdaftar",
                            afrOk ? "Terpasang" : "Belum terpasang", rpfOk ? "Terpasang" : "Belum terpasang" };
    const char *labs[4] = { "Plugin PRX", "plugins.ini", "Plugin AFR", "update.rpf" };
    for (int i = 0; i < 4; i++) {
        int by = 351 + i * 40;
        draw_text(fReg28, PX + 36, by, labs[i], WHITE, 235);
        int vx = PX + 360;                       /* kolom nilai rata kiri, titik sejajar */
        draw_text(fReg28, vx, by, vals[i], ok[i] ? GREEN : RED);
        dot(vx - 26, by - 10, 8, ok[i] ? GREEN : RED);
    }

    /* ---- menu ---- */
    for (int i = 0; i < 4; i++) {
        int y = 506 + i * 86, h = 74;
        bool on = (i == sel);
        if (on) {
            rrect(PX - 4, y - 4, PW + 8, h + 8, 24, PINK, PURPLE, 70);   /* cahaya di luar */
            rrect(PX, y, PW, h, 20, PINK, PURPLE, 255);
            rrect_border(PX, y, PW, h, 20, 2, WHITE, 200);
            arrow(PX + 30, y + h / 2, 22, WHITE);
            draw_text(fBold34, PX + 72, y + 49, items[i], WHITE);
        } else {
            rrect(PX, y, PW, h, 20, BLACK, BLACK, 150);
            rrect_border(PX, y, PW, h, 20, 2, LAV, 70);
            draw_text(fReg34, PX + 72, y + 49, items[i], WHITE, 225);
        }
    }

    /* ---- kotak pesan ---- */
    rrect(PX, 862, PW, 104, 18, BLACK, BLACK, 165);
    Color mc = msgState == 1 ? GREEN : (msgState == 2 ? RED : LAV);
    rrect(PX, 878, 6, 72, 3, mc, mc, 255);
    if (g_prog >= 0) {                       /* mode progres: teks di atas, bar di bawah */
        int pr = g_prog > 100 ? 100 : g_prog;
        Color c1 = pr >= 100 ? GREEN : PINK, c2 = pr >= 100 ? GREEN : PURPLE;
        draw_wrapped(fReg28, PX + 32, 893, PW - 64, 36, msg, WHITE, 2);
        int bx = PX + 32, bw = PW - 64 - 90, by = 944;
        rrect(bx, by, bw, 12, 6, LAV, LAV, 60);                     /* alur bar */
        int fw = bw * pr / 100;
        if (fw >= 12) rrect(bx, by, fw, 12, 6, c1, c2, 255);       /* isi bar */
        else if (fw > 0) rrect(bx, by, 12, 12, 6, c1, c1, 255);
        char pc[8]; snprintf(pc, sizeof pc, "%d%%", pr);
        draw_text(fReg28, bx + bw + 16, by + 12, pc, WHITE);
    } else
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

static int g_frameID = 0;

static void show_frame(void)
{
    present();
    scene->SubmitFlip(g_frameID);
    scene->FrameWait(g_frameID);
    scene->FrameBufferSwap();
    g_frameID++;
}

static void redraw_progress(void)
{
    render(g_sel, prx_exists(), ini_registered(), g_msg, 0);
    show_frame();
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

    int sel = 0, msgState = 0;
    g_redraw = redraw_progress;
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

        if (g_frameID > 20) {
            if (pressed & ORBIS_PAD_BUTTON_UP)   { sel = (sel + 3) % 4; g_prog = -1; dirty = true; }
            if (pressed & ORBIS_PAD_BUTTON_DOWN) { sel = (sel + 1) % 4; g_prog = -1; dirty = true; }
            if (pressed & ORBIS_PAD_BUTTON_CIRCLE) break;
            if (pressed & ORBIS_PAD_BUTTON_CROSS) {
                g_sel = sel;
                if (sel == 0)      msgState = do_install() ? 1 : 2;
                else if (sel == 1) msgState = do_install_rpf() ? 1 : 2;
                else if (sel == 2) msgState = do_uninstall() ? 1 : 2;
                else break;
                prxOk = prx_exists();
                iniOk = ini_registered();
                dirty = true;
            }
        }

        if (dirty) { render(sel, prxOk, iniOk, g_msg, msgState); dirty = false; }
        show_frame();
    }
    exit_app(pad);
    return 0;
}
