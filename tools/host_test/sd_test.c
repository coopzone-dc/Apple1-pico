/* Host-side test of the SD-card start address (START) feature in aci.c.
 * Runs the real aci_execute() / aci_autoload() against an in-memory SD card.
 *   -DACI_SRC='"..."'  choose the aci.c to test (default "aci.c")
 *   -DLEGACY_ONLY      run only the scenarios that existed BEFORE the feature and print a transcript, so the
 *                      output of the new aci.c can be diffed against the pre-change one. */
#ifndef ACI_SRC
#define ACI_SRC "aci.c"
#endif
#include ACI_SRC
#include <stdlib.h>
#include <strings.h>

/* ---------------------------------------------------------------- in-memory SD card */
typedef struct { char path[160]; uint8_t data[8192]; unsigned len; int used; } file_t;
static file_t files[64];
static int mount_calls, dir_ops;
static int ffind(const char *p) { for (int i = 0; i < 64; i++) if (files[i].used && !strcasecmp(files[i].path, p)) return i; return -1; }
FRESULT f_mount(FATFS *fs, const TCHAR *p, BYTE o) { (void)fs; (void)p; (void)o; mount_calls++; return FR_OK; }
FRESULT f_open(FIL *f, const TCHAR *p, BYTE m) {
    int i = ffind(p);
    if (m & FA_CREATE_ALWAYS) {
        if (i < 0) { for (i = 0; i < 64 && files[i].used; i++) ; if (i == 64) return FR_DISK_ERR; snprintf(files[i].path, sizeof files[i].path, "%s", p); files[i].used = 1; }
        files[i].len = 0;
    } else if (i < 0) return FR_NO_FILE;
    f->idx = i; f->pos = 0; return FR_OK;
}
FRESULT f_close(FIL *f) { (void)f; return FR_OK; }
FRESULT f_read(FIL *f, void *b, UINT n, UINT *r) { file_t *x = &files[f->idx]; unsigned left = x->len > f->pos ? x->len - f->pos : 0; UINT k = n < left ? n : left; memcpy(b, x->data + f->pos, k); f->pos += k; *r = k; return FR_OK; }
FRESULT f_write(FIL *f, const void *b, UINT n, UINT *w) { file_t *x = &files[f->idx]; if (f->pos + n > sizeof x->data) return FR_DISK_ERR; memcpy(x->data + f->pos, b, n); f->pos += n; if (f->pos > x->len) x->len = f->pos; *w = n; return FR_OK; }
FRESULT f_mkdir(const TCHAR *p) { (void)p; dir_ops++; return FR_OK; }
FRESULT f_unlink(const TCHAR *p) { int i = ffind(p); if (i < 0) return FR_NO_FILE; files[i].used = 0; return FR_OK; }
FRESULT f_opendir(DIR *d, const TCHAR *p) {
    snprintf(d->prefix, sizeof d->prefix, "%s/", p); d->next = 0;
    for (int i = 0; i < 64; i++) if (files[i].used && !strncasecmp(files[i].path, d->prefix, strlen(d->prefix))) return FR_OK;
    return FR_NO_PATH;
}
FRESULT f_readdir(DIR *d, FILINFO *fi) {
    for (; d->next < 64; d->next++) {
        file_t *x = &files[d->next];
        if (x->used && !strncasecmp(x->path, d->prefix, strlen(d->prefix)) && !strchr(x->path + strlen(d->prefix), '/')) {
            snprintf(fi->fname, sizeof fi->fname, "%s", x->path + strlen(d->prefix)); fi->fsize = x->len; fi->fattrib = 0; d->next++; return FR_OK;
        }
    }
    fi->fname[0] = 0; return FR_OK;
}
FRESULT f_closedir(DIR *d) { (void)d; return FR_OK; }

#define TAPE "apple1/tape/"
static void put_file(const char *name, const void *data, unsigned len)
{
    char p[160]; snprintf(p, sizeof p, TAPE "%s", name);
    int i; for (i = 0; i < 64 && files[i].used; i++) ;
    snprintf(files[i].path, sizeof files[i].path, "%s", p); memcpy(files[i].data, data, len); files[i].len = len; files[i].used = 1;
}
static void put_map(const char *name, const char *text) { put_file(name, text, (unsigned)strlen(text)); }
static const char *get_text(const char *name) { static char t[8192]; char p[160]; snprintf(p, sizeof p, TAPE "%s", name); int i = ffind(p); if (i < 0) return NULL; memcpy(t, files[i].data, files[i].len); t[files[i].len] = 0; return t; }
static void reset_sd(void) { memset(files, 0, sizeof files); mount_calls = dir_ops = 0; }
static int nfiles(void) { int n = 0; for (int i = 0; i < 64; i++) n += files[i].used; return n; }

/* ---------------------------------------------------------------- host: memory + console */
static uint8_t mem[65536];
static char out[1 << 16]; static size_t outn;
static uint8_t h_rd(uint16_t a) { return mem[a]; }
static void h_wr(uint16_t a, uint8_t v) { mem[a] = v; }
static void h_pc(char c) { if (outn < sizeof out - 1) out[outn++] = c; }
static const aci_host_t host = { h_rd, h_wr, h_pc };
static void run(const char *cmd)                      /* type a line at the "*" prompt: bit 7 set, CR terminated */
{
    size_t i = 0; for (; cmd[i]; i++) mem[0x200 + i] = (uint8_t)(cmd[i] | 0x80); mem[0x200 + i] = 0x8D;
    outn = 0; aci_execute(&host); out[outn] = 0;
}
static void show(const char *label)                   /* transcript form: CR shown as '|' */
{
    printf("%-34s => ", label); for (size_t i = 0; i < outn; i++) putchar(out[i] == '\r' ? '|' : out[i] == '\n' ? '~' : out[i]); putchar('\n');
}
static void fill(uint16_t a, unsigned n) { for (unsigned k = 0; k < n; k++) mem[a + k] = (uint8_t)(k * 7 + 3); }
static int same(uint16_t a, unsigned n) { for (unsigned k = 0; k < n; k++) if (mem[a + k] != (uint8_t)(k * 7 + 3)) return 0; return 1; }

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("  FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
#define SAYS(s)  (strstr(out, (s)) != NULL)

/* ---------------------------------------------------------------- scenarios that existed before the feature */
__attribute__((unused)) static void legacy(void)
{
    char label[128];
    reset_sd(); memset(mem, 0, sizeof mem); fill(0x300, 16); fill(0x500, 8);
    const char *cmds[] = {
        "300.30FW PLAIN.DAT", "300.30FW 500.507W MULTI.DAT AUTO", "300.30FW BOOT.DAT AUTO", "300.30FW lower.dat auto",
        "L", "R PLAIN.DAT", "R MULTI.DAT", "R", "300.30FR PLAIN.DAT", "300.30FR MISSING.DAT", "R MISSING.DAT",
        "300.30FW PLAIN.DAT AUTO EXTRA", "300.30FW", "?", "L X", "R A B C", "300.30FW BAD/NAME", "30F.300W X.DAT", "BOGUS",
    };
    for (unsigned i = 0; i < sizeof cmds / sizeof *cmds; i++) {
        if (!strcmp(cmds[i], "R PLAIN.DAT") || !strcmp(cmds[i], "R MULTI.DAT")) { memset(mem + 0x300, 0, 16); memset(mem + 0x500, 0, 8); }
        run(cmds[i]); snprintf(label, sizeof label, "*%s", cmds[i]); show(label);
    }
    for (const char *f = "PLAIN.MAP"; f; f = !strcmp(f, "PLAIN.MAP") ? "MULTI.MAP" : !strcmp(f, "MULTI.MAP") ? "BOOT.MAP" : NULL) {
        const char *t = get_text(f); printf("%-34s => ", f); if (t) for (const char *p = t; *p; p++) putchar(*p == '\r' ? '|' : *p == '\n' ? '~' : *p); putchar('\n');
    }
    /* boot-time autoload of hand-made images */
    reset_sd(); put_file("A.DAT", "\x01\x02\x03\x04", 4); put_map("A.MAP", "AUTO\r\n0300.0303\r\n");
    put_file("B.DAT", "\x05\x06", 2); put_map("B.MAP", "0400.0401\r\n");               /* no AUTO: must not load */
    put_file("C.DAT", "\x07\x08\x09", 3); put_map("C.MAP", "0600.0601 AUTO ; second range follows\r\n0700.0700\r\n");
    outn = 0; int n = aci_autoload(&host); out[outn] = 0; printf("autoload returned %d\n", n); show("autoload output");
}

/* ---------------------------------------------------------------- the new feature */
static void feature(void)
{
    /* ---- saving: START (and AUTO, either order) ends up in the .MAP; the data file is unchanged */
    reset_sd(); memset(mem, 0, sizeof mem); fill(0x300, 16);
    run("300.30FW GAME.DAT START 300");
    CHECK(!strcmp(out, "OK\r"));
    CHECK(get_text("GAME.MAP") && !strcmp(get_text("GAME.MAP"), "START 0300\r\n0300.030F\r\n"));
    CHECK(files[ffind(TAPE "GAME.DAT")].len == 16);
    run("300.30FW G2.DAT AUTO START e000");  CHECK(!strcmp(out, "OK\r")); CHECK(!strcmp(get_text("G2.MAP"), "AUTO\r\nSTART E000\r\n0300.030F\r\n"));
    run("300.30FW G3.DAT START 300 AUTO");   CHECK(!strcmp(out, "OK\r")); CHECK(!strcmp(get_text("G3.MAP"), "AUTO\r\nSTART 0300\r\n0300.030F\r\n"));
    run("300.30FW G4.DAT RUN 1");            CHECK(!strcmp(out, "OK\r")); CHECK(!strcmp(get_text("G4.MAP"), "START 0001\r\n0300.030F\r\n"));
    run("300.30FW GAME.DAT");                CHECK(!strcmp(get_text("GAME.MAP"), "0300.030F\r\n"));   /* re-save without START: no stale START */
    run("300.30FW GAME.DAT START 300");

    /* ---- loading: the jump line appears for SD reads, with or without AUTO */
    memset(mem + 0x300, 0, 16); run("R GAME.DAT");
    CHECK(!strcmp(out, "JUMP TO 0300 (0300R)\rOK\r")); CHECK(same(0x300, 16));
    memset(mem + 0x300, 0, 16); run("300.30FR GAME.DAT");                    /* explicit ranges: still announced */
    CHECK(!strcmp(out, "JUMP TO 0300 (0300R)\rOK\r")); CHECK(same(0x300, 16));
    run("R G2.DAT");  CHECK(!strcmp(out, "JUMP TO E000 (E000R)\rOK\r"));
    put_file("NOSTART.DAT", "\x01\x02", 2); put_map("NOSTART.MAP", "0300.0301\r\n");
    run("R NOSTART.DAT"); CHECK(!strcmp(out, "OK\r"));                         /* no START: exactly as before */
    run("300.301R NOSTART.DAT"); CHECK(!strcmp(out, "OK\r"));
    put_file("NOMAP.DAT", "\x01\x02", 2);
    run("300.301R NOMAP.DAT"); CHECK(!strcmp(out, "OK\r"));                    /* no .MAP at all: as before */
    run("R MISSING.DAT"); CHECK(!strcmp(out, "ERR NO MAP\r"));
    put_file("SHORT.DAT", "\x01", 1); put_map("SHORT.MAP", "START 0300\r\n0300.0305\r\n");
    run("R SHORT.DAT"); CHECK(!strcmp(out, "ERR EOF\r")); CHECK(!SAYS("JUMP"));  /* a failed load does not announce a jump */

    /* ---- the listing */
    run("L"); if (getenv("SHOW_L")) { for (size_t i = 0; i < outn; i++) putchar(out[i] == '\r' ? '|' : out[i]); putchar('\n'); }
    CHECK(SAYS("GAME.DAT")); CHECK(SAYS("  START 0300|") == 0 /* CR not '|' here */);
    { out[outn] = 0; char *p = strstr(out, "GAME.DAT"); char *q = p ? strstr(p, "  START 0300\r") : NULL; char *nx = p ? strstr(p + strlen("GAME.DAT"), ".DAT") : NULL; CHECK(q && (!nx || q < nx)); }
    CHECK(!SAYS("NOSTART.DAT 2 ($0002)\r  0300.0301\r  START"));              /* files without START get no START line */

    /* ---- MAP spellings, written by hand on a PC */
    struct { const char *text; int32_t want; } maps[] = {
        { "0300.0303\r\nSTART 0300\r\n", 0x300 },      { "0300.0303\r\nstart 400\r\n", 0x400 },       { "0300.0303\r\nRUN 0500\r\n", 0x500 },
        { "0300.0303\r\nSTART=0600\r\n", 0x600 },      { "0300.0303\r\n  START   7  ; main\r\n", 0x7 }, { "0300.0303\nSTART 0800\n", 0x800 },
        { "AUTO\r\nSTART E000\r\n0300.0303\r\n", 0xE000 }, { "START 0900\r\nSTART 0A00\r\n0300.0303\r\n", 0xA00 },   /* last one wins */
        { "\xEF\xBB\xBF" "START 0B00\r\n0300.0303\r\n", 0xB00 },
        { "0300.0303\r\nSTART 12345\r\n", -1 },        { "0300.0303\r\nSTART XYZ\r\n", -1 },          { "0300.0303\r\nSTART\r\n", -1 },
        { "0300.0303\r\nSTARTUP 0300\r\n", -1 },       { "0300.0303\r\nSTART 0300 junk\r\n", -1 },    { "0300.0303 ; START 0300\r\n", -1 },
    };
    for (unsigned i = 0; i < sizeof maps / sizeof *maps; i++) {
        char nm[32], dat[48], map[48], cmd[64]; snprintf(nm, sizeof nm, "M%u", i); snprintf(dat, sizeof dat, "%s.DAT", nm); snprintf(map, sizeof map, "%s.MAP", nm);
        put_file(dat, "\x01\x02\x03\x04", 4); put_map(map, maps[i].text); snprintf(cmd, sizeof cmd, "R %s", dat); run(cmd);
        char want[48]; if (maps[i].want >= 0) snprintf(want, sizeof want, "JUMP TO %04X (%04XR)\rOK\r", (unsigned)maps[i].want, (unsigned)maps[i].want); else strcpy(want, "OK\r");
        if (strcmp(out, want)) { printf("  FAIL map #%u: got [%s]\n", i, out); fails++; }
        checks++;
    }
    put_file("ONLYSTART.DAT", "\x01", 1); put_map("ONLYSTART.MAP", "START 0300\r\n");
    run("R ONLYSTART.DAT"); CHECK(!strcmp(out, "ERR NO RANGES\r"));            /* a START line is not a range */

    /* ---- boot-time autoload announces it too; START without AUTO is not auto-loaded */
    reset_sd(); memset(mem, 0, sizeof mem);
    put_file("A.DAT", "\x01\x02\x03\x04", 4); put_map("A.MAP", "AUTO\r\nSTART 0300\r\n0300.0303\r\n");
    put_file("B.DAT", "\x05\x06", 2);         put_map("B.MAP", "AUTO\r\n0400.0401\r\n");
    put_file("C.DAT", "\x07\x08", 2);         put_map("C.MAP", "START 0500\r\n0500.0501\r\n");        /* no AUTO */
    outn = 0; int n = aci_autoload(&host); out[outn] = 0;
    CHECK(n == 2); CHECK(mem[0x300] == 1 && mem[0x400] == 5); CHECK(mem[0x500] == 0);
    CHECK(SAYS("AUTOLOAD: A.DAT (0300.0303)\r\n  JUMP TO 0300 (0300R)\r\n")); CHECK(SAYS("AUTOLOAD: B.DAT (0400.0401)\r\n")); CHECK(!SAYS("C.DAT")); CHECK(!SAYS("0500R"));
    { char *b = strstr(out, "B.DAT"); CHECK(b && !strstr(b, "JUMP")); }

    /* ---- syntax errors */
    reset_sd(); fill(0x300, 16);
    const char *bad[] = { "300.30FW G.DAT START", "300.30FW G.DAT START XYZ", "300.30FW G.DAT START 12345", "300.30FW G.DAT START 300 START 400",
                          "300.30FW G.DAT AUTO AUTO", "300.30FW G.DAT AUTO START", "300.30FR G.DAT START 300", "300.30FR G.DAT AUTO", "R G.DAT START 300",
                          "300.30FW G.DAT START 300 AUTO X", "300.30FW A B C D E", "300.30FW G.DAT 300" };
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) {
        int before = nfiles(); run(bad[i]);
        if (strcmp(out, "ERR SYNTAX\r")) { printf("  FAIL \"%s\": got [%s]\n", bad[i], out); fails++; }
        if (nfiles() != before) { printf("  FAIL \"%s\" wrote files\n", bad[i]); fails++; }
        checks += 2;
    }

    /* ---- cassette (audio) commands: dispatch untouched; the SD card and MAP code are never involved */
    reset_sd(); fill(0x300, 4); mount_calls = 0;
    run("300.303W"); CHECK(!strcmp(out, "OK\r")); CHECK(mount_calls == 0); CHECK(nfiles() == 0);
    run("300.303W START 300"); CHECK(!strcmp(out, "ERR SYNTAX\r") || mount_calls > 0);   /* a word after cassette-style W is an SD file name, as before */
}

int main(void)
{
#ifdef LEGACY_ONLY
    legacy(); return 0;
#else
    feature();
    printf(fails ? "  => %d of %d checks FAILED\n" : "  => all %d checks passed\n", fails ? fails : checks, checks);
    return fails != 0;
#endif
}
