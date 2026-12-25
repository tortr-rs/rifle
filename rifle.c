/* rifle: coreutils in one C file, on c.h. cat, ls, cp and the rest are links to this program, it runs
 * whichever name it was called by. build.sh makes them in bin/, "rifle --install DIR" anywhere else. */
#include "c.h"

#define VERSION "0.6.1"

/* the shell runs echo, printf and test in its own process: exit() in them comes back to it instead */
static jmp_buf *inproc_jmp;
static __attribute__((noreturn)) void rifle_exit(int c)
{
    if (inproc_jmp) { jmp_buf *j = inproc_jmp; inproc_jmp = NULL; longjmp(*j, (c & 255) + 1); }
    exit(c);
}
#define exit rifle_exit
#ifndef WIFCONTINUED
#define WIFCONTINUED(s) ((s) == 0xffff)
#endif
#ifndef SIGSTOP
#define SIGSTOP 19
#endif

/* ---- messages ---- */

static const char *prog = "rifle";
static const char *tool_usage;
static const char *tool_about;
static int status;                   /* 1 once something failed; tools go on with the next file */
static int usage_status = 1;           /* env and a few others exit 125 on a bad option */

static void say(const char *fmt, ...)
{
    va_list ap;
    fflush(stdout);
    fprintf(stderr, "%s: ", prog);
    va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
    fputc('\n', stderr);
}
static void perr(const char *fmt, ...)
{
    va_list ap;
    int e = errno;
    fflush(stdout);
    fprintf(stderr, "%s: ", prog);
    va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
    fprintf(stderr, ": %s\n", strerror(e));
}
static ssize_t selfexe(char *buf, size_t n)
{
#ifdef __FreeBSD__
    int mib[4] = { 1, 14, 12, -1 };  /* kern.proc.pathname.-1 */
    size_t len = n;
    if (sys6(SYS___sysctl, (long)mib, 4, (long)buf, (long)&len, 0, 0) < 0 || len < 2) return -1;
    return len - 1;
#else
    return readlink("/proc/self/exe", buf, n - 1);
#endif
}
static __attribute__((noreturn)) void die(int code, const char *fmt, ...)
{
    va_list ap;
    fflush(stdout);
    fprintf(stderr, "%s: ", prog);
    va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
    fputc('\n', stderr);
    exit(code);
}
static void try_help(void) { fprintf(stderr, "Try '%s --help' for more information.\n", prog); }
static __attribute__((noreturn)) void usage_error(void) { try_help(); exit(usage_status); }
static __attribute__((noreturn)) void missing_operand(void) { say("missing operand"); usage_error(); }
static __attribute__((noreturn)) void extra_operand(const char *s) { say("extra operand '%s'", s); usage_error(); }
static void print_usage(void)
{
    printf("Usage: %s %s\n%s\n", prog, tool_usage, tool_about);
}

static void *xmalloc(size_t n) { void *p = malloc(n ? n : 1); if (!p) die(1, "memory exhausted"); return p; }
static void *xrealloc(void *p, size_t n) { p = realloc(p, n ? n : 1); if (!p) die(1, "memory exhausted"); return p; }
static char *xstrdup(const char *s) { char *d = xmalloc(strlen(s) + 1); return strcpy(d, s); }

static int write_all(int fd, const char *buf, size_t n)
{
    while (n) {
        ssize_t w = write(fd, buf, n);
        if (w < 0) { if (errno == EINTR) continue; return -1; }
        buf += w; n -= w;
    }
    return 0;
}
static int finish_stdout(void)
{
    if (fflush(stdout) == EOF || ferror(stdout)) { say("write error: %s", strerror(errno ? errno : EIO)); return 1; }
    return 0;
}

//ptx
struct ptx_e { char *s; int o; } ptx_v[4096];
int ptx_cmp(const void *a, const void *b) {
    const struct ptx_e *x = a, *y = b;
    return strcmp(x->s + x->o, y->s + y->o);
}
int cmd_ptx(int argc, char **argv) {
    FILE *f = (argc > 1 && argv[1][0] != '-') ? fopen(argv[1], "r") : stdin;
    if (!f) return 1;
    char b[256]; int n = 0;
    while (fgets(b, sizeof(b), f) && n < 4096) {
        b[strcspn(b, "\r\n")] = 0;
        char *s = strdup(b);
        for (int i = 0; s[i]; i++)
            if ((i == 0 || s[i-1] == ' ') && s[i] != ' ' && n < 4096)
                ptx_v[n++] = (struct ptx_e){s, i};
    }
    qsort(ptx_v, n, sizeof(*ptx_v), ptx_cmp);
    for (int i = 0; i < n; i++)
        printf("%35.*s   %.35s\n", ptx_v[i].o, ptx_v[i].s, ptx_v[i].s + ptx_v[i].o);
    return 0;
}

//joey editor
    int cmd_joey(int argc, char **argv) {
    if (argc < 2) return 1;
    char c, seq[2];
    int len = 0, pos = 0, cap = 65536;
    char *buf = xmalloc(cap);                     /* grows as needed: no size limit */
    FILE *f = fopen(argv[1], "r");
    if (f) {
        size_t r;
        while ((r = fread(buf + len, 1, cap - len, f)) > 0) {
            len += r;
            if (len == cap) { cap *= 2; buf = xrealloc(buf, cap); }
        }
        fclose(f);
    }

    struct termios orig, raw;
    tcgetattr(0, &orig); raw = orig;
    raw.c_lflag &= ~(ECHO | ICANON | ISIG);
    raw.c_iflag &= ~(IXON | ICRNL);
    tcsetattr(0, TCSAFLUSH, &raw);

    while (1) {
        int r = 2, col = 1;
        for (int i = 0; i < pos; i++)
            if (buf[i] == '\n') { r++; col = 1; } else col++;
        dprintf(1, "\x1b[2J\x1b[H\x1b[7m joey: %s  [^S Save  ^X Exit] \x1b[0m\n", argv[1]);
        write(1, buf, len);
        dprintf(1, "\x1b[%d;%dH", r, col);

        if (read(0, &c, 1) <= 0 || c == 24) break;
        if (c == 19) {
            if ((f = fopen(argv[1], "w"))) { fwrite(buf, 1, len, f); fclose(f); }
        } else if (c == 27 && read(0, seq, 2) == 2 && seq[0] == '[') {
            if (seq[1] == 'D' && pos > 0) pos--;
            else if (seq[1] == 'C' && pos < len) pos++;
            else if (seq[1] == 'A') while (pos > 0 && buf[--pos] != '\n');
            else if (seq[1] == 'B') while (pos < len && buf[pos++] != '\n');
        } else if ((c == 127 || c == 8) && pos > 0) {
            memmove(buf + pos - 1, buf + pos, len - pos);
            pos--; len--;
        } else if (c == '\r' || (c >= 32 && c < 127)) {
            if (len + 1 >= cap) { cap *= 2; buf = xrealloc(buf, cap); }
            memmove(buf + pos + 1, buf + pos, len - pos);
            buf[pos++] = (c == '\r') ? '\n' : c;
            len++;
        }
    }

    tcsetattr(0, TCSAFLUSH, &orig);
    write(1, "\x1b[2J\x1b[H", 7);
    free(buf);
    return 0;
}


/* ---- options ----
 * getopt_long, more or less: options between operands, -abc and -s5, --name=x, short forms of long names.
 * a leading + in the short list stops at the first operand. what's left lands in ops */

struct opt { const char *name; int arg; int val; };
static char **ops;
static int nops;
static int opt_i = 1, opt_c, opt_stop;

static void opts_reset(void) { opt_i = 1; opt_c = 0; opt_stop = 0; nops = 0; optarg = NULL; }

static int getopts(int argc, char **argv, const char *shorts, const struct opt *longs)
{
    int posix = shorts[0] == '+';
    if (posix) shorts++;
    if (!ops) ops = xmalloc((argc + 1) * sizeof *ops);
    for (;;) {
        char *a;
        if (opt_c == 0) {
            if (opt_i >= argc) { ops[nops] = NULL; return 0; }
            a = argv[opt_i];
            if (opt_stop || a[0] != '-' || !a[1]) {
                if (posix) opt_stop = 1;
                ops[nops++] = a; opt_i++;
                continue;
            }
            if (a[1] == '-') {
                static const struct opt builtin[] = { { "help", 0, -100 }, { "version", 0, -101 }, { NULL, 0, 0 } };
                const struct opt *o = NULL, *hit;
                char *eq = strchr(a + 2, '=');
                size_t l = eq ? (size_t)(eq - a - 2) : strlen(a + 2);
                int found = 0, exact = 0, pass;
                if (!a[2]) { opt_stop = 1; opt_i++; continue; }
                /* the tool's own options, then --help and --version. an exact name wins, else a start that fits
                 * exactly one option (two names for the same option don't count as two) */
                for (pass = 0; pass < 2 && !exact; pass++)
                    for (hit = pass ? builtin : longs; hit && hit->name; hit++)
                        if (!strncmp(hit->name, a + 2, l)) {
                            if (!hit->name[l]) { o = hit; exact = 1; found = 1; break; }
                            if (!found) { o = hit; found = 1; }
                            else if (hit->val != o->val) found++;
                        }
                if (!found) { say("unrecognized option '%.*s'", (int)(eq ? eq - a : (long)strlen(a)), a); usage_error(); }
                if (found > 1) { say("option '%.*s' is ambiguous", (int)(eq ? eq - a : (long)strlen(a)), a); usage_error(); }
                if (o->val == -100) { print_usage(); exit(0); }
                if (o->val == -101) { printf("%s (rifle) " VERSION "\n", prog); exit(0); }
                opt_i++;
                if (o->arg == 0) {
                    if (eq) { say("option '--%s' doesn't allow an argument", o->name); usage_error(); }
                    optarg = NULL;
                } else if (eq) optarg = eq + 1;
                else if (o->arg == 1) {
                    if (opt_i >= argc) { say("option '--%s' requires an argument", o->name); usage_error(); }
                    optarg = argv[opt_i++];
                } else optarg = NULL;
                return o->val;
            }
            opt_c = 1;
        }
        a = argv[opt_i];
        {
            char c = a[opt_c++];
            const char *p = strchr(shorts, c);
            int last = !a[opt_c];
            if (!p || c == ':') { say("invalid option -- '%c'", c); usage_error(); }
            if (p[1] == ':' && p[2] == ':') {
                optarg = last ? NULL : a + opt_c;
                opt_c = 0; opt_i++;
            } else if (p[1] == ':') {
                if (!last) { optarg = a + opt_c; opt_c = 0; opt_i++; }
                else {
                    opt_c = 0; opt_i++;
                    if (opt_i >= argc) { say("option requires an argument -- '%c'", c); usage_error(); }
                    optarg = argv[opt_i++];
                }
            } else {
                optarg = NULL;
                if (last) { opt_c = 0; opt_i++; }
            }
            return (unsigned char)c;
        }
    }
}

/* ---- small helpers ---- */

static int parse_ulong(const char *s, unsigned long *out)
{
    char *end;
    if (!isdigit((unsigned char)*s)) return 0;
    errno = 0;
    *out = strtoul(s, &end, 10);
    return !*end && errno != ERANGE;
}

static const char *user_name(uid_t u)
{
    static char buf[24];
    struct passwd *p = getpwuid(u);
    if (p) return p->pw_name;
    snprintf(buf, sizeof buf, "%u", u);
    return buf;
}
static const char *group_name(gid_t g)
{
    static char buf[24];
    struct group *p = getgrgid(g);
    if (p) return p->gr_name;
    snprintf(buf, sizeof buf, "%u", g);
    return buf;
}
static int lookup_user(const char *s, uid_t *u)
{
    unsigned long n;
    struct passwd *p;
    if (!*s) return -1;
    if ((p = getpwnam(s))) { *u = p->pw_uid; return 0; }
    if (parse_ulong(s, &n)) { *u = n; return 0; }
    return -1;
}
static int lookup_group(const char *s, gid_t *g)
{
    unsigned long n;
    struct group *p;
    if (!*s) return -1;
    if ((p = getgrnam(s))) { *g = p->gr_gid; return 0; }
    if (parse_ulong(s, &n)) { *g = n; return 0; }
    return -1;
}

/* ---- modes ----
 * chmod's language (755, u=rwx,go=rx, g=u, +X ...), compiled to a list of changes and applied to the old mode */

struct change { char op; char flag; mode_t affected, value, mentioned; };
#define MODE_ORDINARY 0
#define MODE_COPY 1
#define MODE_X_IF_ANY 2
#define MODE_BITS 07777

static struct change *mode_compile(const char *s)
{
    struct change *list;
    int n = 0;
    if (*s >= '0' && *s <= '7') {
        unsigned long v = 0; const char *p = s;
        for (; *p >= '0' && *p <= '7'; p++) { v = v * 8 + (*p - '0'); if (v > 07777) return NULL; }
        if (*p) return NULL;
        list = xmalloc(2 * sizeof *list);
        list[0].op = '='; list[0].flag = MODE_ORDINARY; list[0].affected = MODE_BITS; list[0].value = v;
        /* with fewer than 5 digits the setuid and setgid bits are only touched if the mode has them */
        list[0].mentioned = (p - s < 5) ? ((v & (S_ISUID | S_ISGID)) | S_ISVTX | 0777) : MODE_BITS;
        list[1].op = 0;
        return list;
    }
    list = xmalloc((strlen(s) + 2) * sizeof *list);
    for (;;) {
        mode_t affected = 0;
        char op;
        for (;; s++) {
            if (*s == 'u') affected |= S_ISUID | S_IRWXU;
            else if (*s == 'g') affected |= S_ISGID | S_IRWXG;
            else if (*s == 'o') affected |= S_ISVTX | S_IRWXO;
            else if (*s == 'a') affected |= MODE_BITS;
            else break;
        }
        if (*s != '+' && *s != '-' && *s != '=') { free(list); return NULL; }
        while (*s == '+' || *s == '-' || *s == '=') {
            mode_t value = 0;
            char flag = MODE_ORDINARY;
            op = *s++;
            if (*s == 'u' || *s == 'g' || *s == 'o') {
                value = *s == 'u' ? S_IRWXU : *s == 'g' ? S_IRWXG : S_IRWXO;
                flag = MODE_COPY; s++;
            } else {
                for (;; s++) {
                    if (*s == 'r') value |= S_IRUSR | S_IRGRP | S_IROTH;
                    else if (*s == 'w') value |= S_IWUSR | S_IWGRP | S_IWOTH;
                    else if (*s == 'x') value |= S_IXUSR | S_IXGRP | S_IXOTH;
                    else if (*s == 'X') flag = MODE_X_IF_ANY;
                    else if (*s == 's') value |= S_ISUID | S_ISGID;
                    else if (*s == 't') value |= S_ISVTX;
                    else break;
                }
            }
            list[n].op = op; list[n].flag = flag; list[n].affected = affected; list[n].value = value;
            list[n].mentioned = affected ? (affected & value) : value;
            n++;
        }
        if (*s == ',') { s++; continue; }
        if (*s) { free(list); return NULL; }
        break;
    }
    list[n].op = 0;
    return list;
}

/* the mode a file gets: old is what it has, dir says whether it's a directory (setuid and setgid on those stay unless
 * asked about), umask is applied to changes that don't say who they're for */
static mode_t mode_apply(mode_t old, int dir, mode_t um, const struct change *c)
{
    mode_t newmode = old & MODE_BITS;
    for (; c->op; c++) {
        mode_t affected = c->affected, value = c->value;
        mode_t omit = (dir ? S_ISUID | S_ISGID : 0) & ~c->mentioned;
        if (c->flag == MODE_COPY) {
            value &= newmode;
            value |= ((value & (S_IRUSR | S_IRGRP | S_IROTH)) ? S_IRUSR | S_IRGRP | S_IROTH : 0)
                   | ((value & (S_IWUSR | S_IWGRP | S_IWOTH)) ? S_IWUSR | S_IWGRP | S_IWOTH : 0)
                   | ((value & (S_IXUSR | S_IXGRP | S_IXOTH)) ? S_IXUSR | S_IXGRP | S_IXOTH : 0);
        } else if (c->flag == MODE_X_IF_ANY) {
            if ((newmode & (S_IXUSR | S_IXGRP | S_IXOTH)) || dir) value |= S_IXUSR | S_IXGRP | S_IXOTH;
        }
        value &= (affected ? affected : (mode_t)~um) & ~omit;
        if (c->op == '=') {
            mode_t keep = (affected ? ~affected : 0) | omit;
            newmode = (newmode & keep) | value;
        } else if (c->op == '+') newmode |= value;
        else newmode &= ~value;
    }
    return newmode;
}

static void mode_string(mode_t m, char *s)
{
    s[0] = m & S_IRUSR ? 'r' : '-'; s[1] = m & S_IWUSR ? 'w' : '-';
    s[2] = m & S_ISUID ? (m & S_IXUSR ? 's' : 'S') : (m & S_IXUSR ? 'x' : '-');
    s[3] = m & S_IRGRP ? 'r' : '-'; s[4] = m & S_IWGRP ? 'w' : '-';
    s[5] = m & S_ISGID ? (m & S_IXGRP ? 's' : 'S') : (m & S_IXGRP ? 'x' : '-');
    s[6] = m & S_IROTH ? 'r' : '-'; s[7] = m & S_IWOTH ? 'w' : '-';
    s[8] = m & S_ISVTX ? (m & S_IXOTH ? 't' : 'T') : (m & S_IXOTH ? 'x' : '-');
    s[9] = 0;
}

static mode_t current_umask(void) { mode_t m = umask(0); umask(m); return m; }

static char *strtok_r_simple(char **p)
{
    char *s = *p, *w;
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') s++;
    if (!*s) { *p = s; return NULL; }
    w = s;
    while (*s && *s != ' ' && *s != '\t' && *s != '\n' && *s != '\r') s++;
    if (*s) *s++ = 0;
    *p = s;
    return w;
}

static const char *base_of(const char *p)
{
    const char *s = strrchr(p, '/');
    return s && s[1] ? s + 1 : p;
}

/* ---- true false ---- */

static int t_true(int argc, char **argv)
{
    /* they ignore everything, except as the only argument: --help and --version still work */
    if (argc == 2 && !strcmp(argv[1], "--help")) { print_usage(); return prog[0] == 'f'; }
    if (argc == 2 && !strcmp(argv[1], "--version")) { printf("%s (rifle) " VERSION "\n", prog); return prog[0] == 'f'; }
    return prog[0] == 'f';
}

/* ---- echo ---- */

static int t_echo(int argc, char **argv)
{
    int nl = 1, esc = 0, i = 1, first;
    if (argc == 2 && !strcmp(argv[1], "--help")) { print_usage(); return 0; }
    if (argc == 2 && !strcmp(argv[1], "--version")) { printf("echo (rifle) " VERSION "\n"); return 0; }
    for (; i < argc; i++) {
        char *a = argv[i]; int j;
        if (a[0] != '-' || !a[1]) break;
        for (j = 1; a[j] && strchr("neE", a[j]); j++) ;
        if (a[j]) break;
        for (j = 1; a[j]; j++) { if (a[j] == 'n') nl = 0; else if (a[j] == 'e') esc = 1; else esc = 0; }
    }
    first = i;
    for (; i < argc; i++) {
        const char *s = argv[i];
        if (i > first) putchar(' ');
        if (!esc) { fputs(s, stdout); continue; }
        while (*s) {
            int c = (unsigned char)*s++;
            if (c != '\\' || !*s) { putchar(c); continue; }
            c = *s++;
            switch (c) {
            case 'a': putchar('\a'); break;
            case 'b': putchar('\b'); break;
            case 'c': return finish_stdout();
            case 'e': putchar(27); break;
            case 'f': putchar('\f'); break;
            case 'n': putchar('\n'); break;
            case 'r': putchar('\r'); break;
            case 't': putchar('\t'); break;
            case 'v': putchar('\v'); break;
            case '\\': putchar('\\'); break;
            case 'x':
                if (!isxdigit((unsigned char)*s)) { putchar('\\'); putchar('x'); break; }
                c = digit_of(*s++);
                if (isxdigit((unsigned char)*s)) c = c * 16 + digit_of(*s++);
                putchar(c);
                break;
            case '0': case '1': case '2': case '3': case '4': case '5': case '6': case '7':
                if (c == '0') { if (!(*s >= '0' && *s <= '7')) { putchar(0); break; } c = *s++; }
                c -= '0';
                if (*s >= '0' && *s <= '7') c = c * 8 + (*s++ - '0');
                if (*s >= '0' && *s <= '7') c = c * 8 + (*s++ - '0');
                putchar(c & 255);
                break;
            default: putchar('\\'); putchar(c); break;
            }
        }
    }
    if (nl) putchar('\n');
    return finish_stdout();
}

/* ---- yes ---- */

static int t_yes(int argc, char **argv)
{
    static char buf[16384];
    size_t len = 0, i;
    int c;
    opts_reset();
    while ((c = getopts(argc, argv, "", NULL))) ;
    if (!nops) { memcpy(buf, "y\n", 2); len = 2; }
    else {
        for (i = 0; i < (size_t)nops; i++) {
            size_t l = strlen(ops[i]);
            if (len + l + 1 > sizeof buf) break;
            if (i) buf[len++] = ' ';
            memcpy(buf + len, ops[i], l); len += l;
        }
        buf[len++] = '\n';
    }
    for (i = len; i + len <= sizeof buf; i += len) memcpy(buf + i, buf, len);
    len = i;
    for (;;) if (write_all(1, buf, len) < 0) { perr("standard output"); return 1; }
}

/* ---- cat ---- */

static char cat_out[1 << 16];
static size_t cat_n;
static int cat_flush(void)
{
    int r = cat_n ? write_all(1, cat_out, cat_n) : 0;
    cat_n = 0;
    return r;
}

static int t_cat(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "show-all", 0, 'A' }, { "number-nonblank", 0, 'b' }, { "show-ends", 0, 'E' }, { "number", 0, 'n' },
        { "squeeze-blank", 0, 's' }, { "show-tabs", 0, 'T' }, { "show-nonprinting", 0, 'v' }, { NULL, 0, 0 } };
    int c, number = 0, nonblank = 0, ends = 0, tabs = 0, nonprint = 0, squeeze = 0, i;
    static char in[1 << 17];
    struct stat out_st; int out_reg;
    static unsigned long line_no;
    opts_reset();
    while ((c = getopts(argc, argv, "AbeEnstTuv", lo)))
        switch (c) {
        case 'A': nonprint = ends = tabs = 1; break;
        case 'b': number = nonblank = 1; break;
        case 'e': nonprint = ends = 1; break;
        case 'E': ends = 1; break;
        case 'n': number = 1; break;
        case 's': squeeze = 1; break;
        case 't': nonprint = tabs = 1; break;
        case 'T': tabs = 1; break;
        case 'v': nonprint = 1; break;
        default: break;
        }
    if (!nops) ops[nops++] = "-";
    out_reg = fstat(1, &out_st) == 0 && S_ISREG(out_st.st_mode);
    for (i = 0; i < nops; i++) {
        int fd = strcmp(ops[i], "-") ? open(ops[i], O_RDONLY) : 0;
        struct stat st;
        ssize_t n;
        int at_bol = 1, blank_run = 0;
        if (fd < 0) { perr("%s", ops[i]); status = 1; continue; }
        if (fstat(fd, &st) == 0 && out_reg && st.st_dev == out_st.st_dev && st.st_ino == out_st.st_ino &&
            lseek(fd, 0, SEEK_CUR) < st.st_size) {
            say("%s: input file is output file", ops[i]); status = 1; if (fd) close(fd); continue;
        }
        while ((n = read(fd, in, sizeof in)) != 0) {
            ssize_t k;
            if (n < 0) { if (errno == EINTR) continue; perr("%s", ops[i]); status = 1; break; }
            if (!(number || ends || tabs || nonprint || squeeze)) {
                if (cat_flush() < 0 || write_all(1, in, n) < 0) { perr("write error"); exit(1); }
                continue;
            }
            for (k = 0; k < n; k++) {
                int ch = (unsigned char)in[k];
                if (cat_n > sizeof cat_out - 32) if (cat_flush() < 0) { perr("write error"); exit(1); }
                if (at_bol) {
                    if (ch == '\n') {
                        if (squeeze && blank_run) continue;
                        blank_run++;
                        if (number && !nonblank) cat_n += snprintf(cat_out + cat_n, 32, "%6lu\t", ++line_no);
                        if (ends) cat_out[cat_n++] = '$';
                        cat_out[cat_n++] = '\n';
                        continue;
                    }
                    blank_run = 0;
                    if (number) cat_n += snprintf(cat_out + cat_n, 32, "%6lu\t", ++line_no);
                    at_bol = 0;
                }
                if (ch == '\n') { if (ends) cat_out[cat_n++] = '$'; cat_out[cat_n++] = '\n'; at_bol = 1; continue; }
                if (ch == '\t') { if (tabs) { cat_out[cat_n++] = '^'; cat_out[cat_n++] = 'I'; } else cat_out[cat_n++] = '\t'; continue; }
                if (nonprint) {
                    if (ch >= 128) { cat_out[cat_n++] = 'M'; cat_out[cat_n++] = '-'; ch -= 128; }
                    if (ch < 32) { cat_out[cat_n++] = '^'; cat_out[cat_n++] = ch + 64; continue; }
                    if (ch == 127) { cat_out[cat_n++] = '^'; cat_out[cat_n++] = '?'; continue; }
                }
                cat_out[cat_n++] = ch;
            }
        }
        if (fd) close(fd);
    }
    if (cat_flush() < 0) { perr("write error"); return 1; }
    return status;
}

/* ---- pwd ---- */

static int t_pwd(int argc, char **argv)
{
    static const struct opt lo[] = { { "logical", 0, 'L' }, { "physical", 0, 'P' }, { NULL, 0, 0 } };
    int c, logical = getenv("POSIXLY_CORRECT") != NULL;
    char buf[PATH_MAX], *w;
    opts_reset();
    while ((c = getopts(argc, argv, "LP", lo))) logical = c == 'L';
    if (nops) say("ignoring non-option arguments");
    if (logical && (w = getenv("PWD")) && w[0] == '/') {
        /* $PWD is good if it's this directory and has no . or .. in it */
        struct stat a, b; const char *p;
        int ok = stat(w, &a) == 0 && stat(".", &b) == 0 && a.st_dev == b.st_dev && a.st_ino == b.st_ino;
        for (p = w; ok && *p; ) {
            if (*p == '/') { p++; continue; }
            if (p[0] == '.' && (p[1] == '/' || !p[1])) ok = 0;
            if (p[0] == '.' && p[1] == '.' && (p[2] == '/' || !p[2])) ok = 0;
            while (*p && *p != '/') p++;
        }
        if (ok) { puts(w); return finish_stdout(); }
    }
    if (!getcwd(buf, sizeof buf)) { perr("cannot get current directory"); return 1; }
    puts(buf);
    return finish_stdout();
}

/* ---- sleep ---- */

static int t_sleep(int argc, char **argv)
{
    double total = 0;
    int i, bad = 0, c;
    struct timespec t;
    opts_reset();
    while ((c = getopts(argc, argv, "", NULL))) ;
    if (!nops) missing_operand();
    for (i = 0; i < nops; i++) {
        char *end;
        double v = strtod(ops[i], &end);
        double mult = 1;
        if (end == ops[i] || v < 0 || ops[i][0] == '-') { bad = 1; say("invalid time interval '%s'", ops[i]); continue; }
        if (*end == 's') end++;
        else if (*end == 'm') { mult = 60; end++; }
        else if (*end == 'h') { mult = 3600; end++; }
        else if (*end == 'd') { mult = 86400; end++; }
        if (*end) { bad = 1; say("invalid time interval '%s'", ops[i]); continue; }
        total += v * mult;
    }
    if (bad) usage_error();
    t.tv_sec = (long)total;
    t.tv_nsec = (long)((total - (double)t.tv_sec) * 1e9);
    while (nanosleep(&t, &t) < 0 && errno == EINTR) ;
    return 0;
}

/* ---- basename dirname ---- */

static int t_basename(int argc, char **argv)
{
    static const struct opt lo[] = { { "multiple", 0, 'a' }, { "suffix", 1, 's' }, { "zero", 0, 'z' }, { NULL, 0, 0 } };
    int c, multiple = 0, zero = 0, i;
    const char *suffix = NULL;
    opts_reset();
    while ((c = getopts(argc, argv, "as:z", lo)))
        switch (c) {
        case 'a': multiple = 1; break;
        case 's': multiple = 1; suffix = optarg; break;
        case 'z': zero = 1; break;
        }
    if (!nops) missing_operand();
    if (!multiple) {
        if (nops > 2) extra_operand(ops[2]);
        if (nops == 2) suffix = ops[1];
        nops = 1;
    }
    for (i = 0; i < nops; i++) {
        char *s = xstrdup(ops[i]), *b;
        size_t n = strlen(s);
        while (n > 1 && s[n - 1] == '/') s[--n] = 0;
        b = n > 1 || s[0] != '/' ? (strrchr(s, '/') ? strrchr(s, '/') + 1 : s) : s;
        if (suffix && *suffix) {
            size_t bl = strlen(b), sl = strlen(suffix);
            if (bl > sl && !memcmp(b + bl - sl, suffix, sl)) b[bl - sl] = 0;
        }
        fputs(b, stdout);
        putchar(zero ? 0 : '\n');
        free(s);
    }
    return finish_stdout();
}

static int t_dirname(int argc, char **argv)
{
    static const struct opt lo[] = { { "zero", 0, 'z' }, { NULL, 0, 0 } };
    int c, zero = 0, i;
    opts_reset();
    while ((c = getopts(argc, argv, "z", lo))) zero = 1;
    if (!nops) missing_operand();
    for (i = 0; i < nops; i++) {
        const char *s = ops[i];
        size_t n = strlen(s), k;
        while (n > 1 && s[n - 1] == '/') n--;
        k = n;
        while (k > 0 && s[k - 1] != '/') k--;
        if (k == 0) fputs(".", stdout);
        else {
            while (k > 1 && s[k - 1] == '/') k--;
            fwrite(s, 1, k, stdout);
        }
        putchar(zero ? 0 : '\n');
    }
    return finish_stdout();
}

/* ---- sync ---- */

static int t_sync(int argc, char **argv)
{
    static const struct opt lo[] = { { "data", 0, 'd' }, { "file-system", 0, 'f' }, { NULL, 0, 0 } };
    int c, data = 0, fs = 0, i, st = 0;
    opts_reset();
    while ((c = getopts(argc, argv, "df", lo))) { if (c == 'd') data = 1; else fs = 1; }
    if (data && fs) { say("cannot specify both --data and --file-system"); usage_error(); }
    if (data && !nops) { say("--data needs at least one argument"); usage_error(); }
    if (!nops) { sync(); return 0; }
    for (i = 0; i < nops; i++) {
        int fd = open(ops[i], O_RDONLY | O_NONBLOCK);
        if (fd < 0) fd = open(ops[i], O_WRONLY | O_NONBLOCK);
        if (fd < 0) { perr("error opening '%s'", ops[i]); st = 1; continue; }
        if ((fs ? syncfs(fd) : data ? fdatasync(fd) : fsync(fd)) < 0) { perr("error syncing '%s'", ops[i]); st = 1; }
        close(fd);
    }
    return st;
}

/* ---- uname arch hostname ---- */

static int t_uname(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "all", 0, 'a' }, { "kernel-name", 0, 's' }, { "nodename", 0, 'n' }, { "kernel-release", 0, 'r' },
        { "kernel-version", 0, 'v' }, { "machine", 0, 'm' }, { "processor", 0, 'p' },
        { "hardware-platform", 0, 'i' }, { "operating-system", 0, 'o' }, { NULL, 0, 0 } };
    struct utsname u;
    int c, all = 0, s = 0, n = 0, r = 0, v = 0, m = 0, p = 0, hw = 0, o = 0, any, first = 1;
    opts_reset();
    if (!strcmp(prog, "arch")) { m = 1; while ((c = getopts(argc, argv, "", NULL))) ; if (nops) extra_operand(ops[0]); }
    else {
        while ((c = getopts(argc, argv, "asnrvmpio", lo)))
            switch (c) {
            case 'a': all = 1; break; case 's': s = 1; break; case 'n': n = 1; break; case 'r': r = 1; break;
            case 'v': v = 1; break; case 'm': m = 1; break; case 'p': p = 1; break; case 'i': hw = 1; break;
            case 'o': o = 1; break;
            }
        if (nops) extra_operand(ops[0]);
        if (all) s = n = r = v = m = o = 1;
        any = s | n | r | v | m | p | hw | o;
        if (!any) s = 1;
    }
    if (uname(&u) < 0) { perr("cannot get system name"); return 1; }
#define PUT(flag, str) if (flag) { if (!first) putchar(' '); fputs(str, stdout); first = 0; }
    PUT(s, u.sysname) PUT(n, u.nodename) PUT(r, u.release) PUT(v, u.version) PUT(m, u.machine)
#ifdef __FreeBSD__
    PUT(p, "unknown") PUT(hw, "unknown") PUT(o, "Noel")
#else
    PUT(p, "unknown") PUT(hw, "unknown") PUT(o, "Linux")
#endif
    putchar('\n');
    return finish_stdout();
}

static int t_hostname(int argc, char **argv)
{
    struct utsname u;
    int c;
    opts_reset();
    while ((c = getopts(argc, argv, "", NULL))) ;
    if (nops > 1) extra_operand(ops[1]);
    if (nops == 1) {
        if (sethostname(ops[0], strlen(ops[0])) < 0) { perr("cannot set name to '%s'", ops[0]); return 1; }
        return 0;
    }
    if (uname(&u) < 0) { perr("cannot determine hostname"); return 1; }
    puts(u.nodename);
    return finish_stdout();
}

/* ---- net ---- */
#ifdef __FreeBSD__
#define N_IOC(d, g, n, t) ((unsigned long)(d) | ((unsigned long)(sizeof(t) & 0x1fff) << 16) | ((unsigned long)(g) << 8) | (n))
#define N_IOW(g, n, t) N_IOC(0x80000000u, g, n, t)
#define N_IOWR(g, n, t) N_IOC(0xc0000000u, g, n, t)

struct n_ifreq { char name[16]; union { struct sockaddr sa; struct sockaddr_in in; short flags[2]; int i; void *data; } u; };
struct n_ifconf { int len; char *buf; };
struct n_aliasreq { char name[16]; struct sockaddr_in addr, broad, mask; int vhid; };
struct n_sdl { unsigned char len, family; unsigned short index; unsigned char type, nlen, alen, slen; char data[46]; };
struct n_rtmsg {
    unsigned short msglen; unsigned char version, type; unsigned short index, spare;
    int flags, addrs, pid, seq, err, fmask; unsigned long inits, rmx[14];
};

#define N_SIOCSIFFLAGS N_IOW('i', 16, struct n_ifreq)
#define N_SIOCGIFFLAGS N_IOWR('i', 17, struct n_ifreq)
#define N_SIOCDIFADDR N_IOW('i', 25, struct n_ifreq)
#define N_SIOCGIFCONF N_IOWR('i', 36, struct n_ifconf)
#define N_SIOCGIFNETMASK N_IOWR('i', 37, struct n_ifreq)
#define N_SIOCAIFADDR N_IOW('i', 43, struct n_aliasreq)
#define N_IFF_UP 0x1
#define N_IFF_RUNNING 0x40
#define N_AF_LINK 18
#define N_PF_ROUTE 17

static int n_sock(void)
{
    static int fd = -1;
    if (fd < 0 && (fd = socket(AF_INET, SOCK_DGRAM, 0)) < 0) perr("socket");
    return fd;
}

static void n_name(char *dst, const char *ifname)
{
    memset(dst, 0, 16);
    strncpy(dst, ifname, 15);
}

static int n_flags(const char *ifname, int *fl)
{
    struct n_ifreq r;
    memset(&r, 0, sizeof r);
    n_name(r.name, ifname);
    if (ioctl(n_sock(), N_SIOCGIFFLAGS, &r) < 0) return -1;
    *fl = (r.u.flags[0] & 0xffff) | (r.u.flags[1] << 16);
    return 0;
}

static int n_setflag(const char *ifname, int bit, int on)
{
    struct n_ifreq r;
    int fl;
    if (n_flags(ifname, &fl) < 0) { perr("%s", ifname); return 1; }
    fl = on ? fl | bit : fl & ~bit;
    memset(&r, 0, sizeof r);
    n_name(r.name, ifname);
    r.u.flags[0] = fl & 0xffff; r.u.flags[1] = fl >> 16;
    if (ioctl(n_sock(), N_SIOCSIFFLAGS, &r) < 0) { perr("%s", ifname); return 1; }
    return 0;
}

static int n_bits(uint32_t mask)
{
    int n = 0;
    for (; mask; mask <<= 1) n++;
    return n;
}

/* a.b.c.d[/n] */
static int n_prefix(const char *s, struct in_addr *a, struct in_addr *m)
{
    char buf[32];
    const char *sl = strchr(s, '/');
    long n = 32;
    size_t l = sl ? (size_t)(sl - s) : strlen(s);
    if (l >= sizeof buf) return -1;
    memcpy(buf, s, l); buf[l] = 0;
    if (!inet_aton(buf, a)) return -1;
    if (sl) { char *e; n = strtol(sl + 1, &e, 10); if (*e || n < 0 || n > 32) return -1; }
    m->s_addr = htonl(n ? 0xffffffffu << (32 - n) : 0);
    return 0;
}

static int n_list(const char *only)
{
    static char buf[16384];
    struct n_ifconf c;
    char last[16] = "", *p, *e;
    int any = 0;
    c.len = sizeof buf; c.buf = buf;
    if (ioctl(n_sock(), N_SIOCGIFCONF, &c) < 0) { perr("interfaces"); return 1; }
    for (p = buf, e = buf + c.len; p < e; ) {
        struct n_ifreq *r = (struct n_ifreq *)p;
        size_t sl = r->u.sa.sa_len > sizeof(struct sockaddr) ? r->u.sa.sa_len : sizeof(struct sockaddr);
        p += 16 + sl;
        if (only && strcmp(r->name, only)) continue;
        if (strcmp(r->name, last)) {
            int fl = 0;
            if (any) putchar('\n');
            memcpy(last, r->name, 16);
            n_flags(r->name, &fl);
            printf("%-8s %s%s", r->name, fl & N_IFF_UP ? "up" : "down", fl & N_IFF_RUNNING ? " running" : "");
            any = 1;
        }
        if (r->u.sa.sa_family == AF_INET) {
            struct n_ifreq m;
            uint32_t mask = 0;
            memset(&m, 0, sizeof m);
            memcpy(m.name, r->name, 16);
            m.u.in = r->u.in;
            if (ioctl(n_sock(), N_SIOCGIFNETMASK, &m) == 0) mask = ntohl(m.u.in.sin_addr.s_addr);
            printf("  inet %s/%d", inet_ntoa(r->u.in.sin_addr), n_bits(mask));
        } else if (r->u.sa.sa_family == N_AF_LINK) {
            struct n_sdl *d = (struct n_sdl *)&r->u.sa;
            unsigned char *a = (unsigned char *)d->data + d->nlen;
            if (d->alen == 6)
                printf("  ether %02x:%02x:%02x:%02x:%02x:%02x", a[0], a[1], a[2], a[3], a[4], a[5]);
        }
    }
    if (any) putchar('\n');
    else if (only) { fprintf(stderr, "%s: %s: no such interface\n", prog, only); return 1; }
    return finish_stdout();
}

static int n_addr(const char *ifname, const char *arg, int del)
{
    struct in_addr a, m;
    if (n_prefix(arg, &a, &m) < 0) { fprintf(stderr, "%s: %s: not an address\n", prog, arg); return 1; }
    if (del) {
        struct n_ifreq r;
        memset(&r, 0, sizeof r);
        n_name(r.name, ifname);
        r.u.in.sin_len = sizeof r.u.in; r.u.in.sin_family = AF_INET; r.u.in.sin_addr = a;
        if (ioctl(n_sock(), N_SIOCDIFADDR, &r) < 0) { perr("%s: %s", ifname, arg); return 1; }
    } else {
        struct n_aliasreq q;
        memset(&q, 0, sizeof q);
        n_name(q.name, ifname);
        q.addr.sin_len = q.mask.sin_len = q.broad.sin_len = sizeof q.addr;
        q.addr.sin_family = q.mask.sin_family = q.broad.sin_family = AF_INET;
        q.addr.sin_addr = a; q.mask.sin_addr = m;
        q.broad.sin_addr.s_addr = a.s_addr | ~m.s_addr;
        if (ioctl(n_sock(), N_SIOCAIFADDR, &q) < 0) { perr("%s: %s", ifname, arg); return 1; }
    }
    return 0;
}

/* "-" only deletes */
static int n_rt(int type, const char *gw)
{
    char buf[sizeof(struct n_rtmsg) + 3 * sizeof(struct sockaddr_in)];
    struct n_rtmsg *h = (struct n_rtmsg *)buf;
    struct sockaddr_in *s = (struct sockaddr_in *)(h + 1);
    int fd, n, i;
    memset(buf, 0, sizeof buf);
    h->version = 5; h->type = type; h->seq = 1;
    h->flags = 0x1 | 0x2 | 0x800;
    h->addrs = 0x1 | 0x2 | 0x4;
    for (i = 0; i < 3; i++) { s[i].sin_len = sizeof *s; s[i].sin_family = AF_INET; }
    if (gw && !inet_aton(gw, &s[1].sin_addr)) { fprintf(stderr, "%s: %s: not an address\n", prog, gw); return -1; }
    h->msglen = n = sizeof buf;
    if ((fd = socket(N_PF_ROUTE, SOCK_RAW, 0)) < 0) { perr("routing socket"); return -1; }
    i = write(fd, buf, n);
    close(fd);
    return i == n ? 0 : -1;
}

static int n_route(const char *gw)
{
    if (n_rt(2, NULL) < 0 && errno != ESRCH) { perr("delete default route"); return 1; }
    if (!strcmp(gw, "-")) return 0;
    if (n_rt(1, gw) < 0) { perr("default route via %s", gw); return 1; }
    return 0;
}

/* bpf, for dhcp with no address yet and eapol */
struct n_bpfinsn { unsigned short code; unsigned char jt, jf; unsigned k; };
struct n_bpfprog { unsigned len; struct n_bpfinsn *insns; };
struct n_bpfhdr { struct timeval ts; unsigned caplen, datalen; unsigned short hdrlen; };
#define N_BIOCGBLEN N_IOC(0x40000000u, 'B', 102, unsigned)
#define N_BIOCSETF N_IOW('B', 103, struct n_bpfprog)
#define N_BIOCSETIF N_IOW('B', 108, struct n_ifreq)
#define N_BIOCIMMEDIATE N_IOW('B', 112, unsigned)
#define N_BIOCSHDRCMPLT N_IOW('B', 117, unsigned)

static int n_mac(const char *ifname, unsigned char *mac)
{
    static char buf[16384];
    struct n_ifconf c;
    char *p, *e;
    c.len = sizeof buf; c.buf = buf;
    if (ioctl(n_sock(), N_SIOCGIFCONF, &c) < 0) return -1;
    for (p = buf, e = buf + c.len; p < e; ) {
        struct n_ifreq *r = (struct n_ifreq *)p;
        size_t sl = r->u.sa.sa_len > sizeof(struct sockaddr) ? r->u.sa.sa_len : sizeof(struct sockaddr);
        p += 16 + sl;
        if (!strcmp(r->name, ifname) && r->u.sa.sa_family == N_AF_LINK) {
            struct n_sdl *d = (struct n_sdl *)&r->u.sa;
            if (d->alen != 6) return -1;
            memcpy(mac, d->data + d->nlen, 6);
            return 0;
        }
    }
    errno = ENXIO;
    return -1;
}

/* one ethertype, udp only to port if set */
static int n_bpf(const char *ifname, unsigned type, unsigned port, unsigned *blen)
{
    struct n_bpfinsn eth[] = {
        { 0x28, 0, 0, 12 }, { 0x15, 0, 1, type }, { 0x06, 0, 0, 0x40000 }, { 0x06, 0, 0, 0 },
    };
    struct n_bpfinsn udp[] = {
        { 0x28, 0, 0, 12 }, { 0x15, 0, 8, 0x0800 },
        { 0x30, 0, 0, 23 }, { 0x15, 0, 6, 17 },
        { 0x28, 0, 0, 20 }, { 0x45, 4, 0, 0x1fff },
        { 0xb1, 0, 0, 14 }, { 0x48, 0, 0, 16 }, { 0x15, 0, 1, port },
        { 0x06, 0, 0, 0x40000 }, { 0x06, 0, 0, 0 },
    };
    struct n_bpfprog pr;
    struct n_ifreq r;
    unsigned one = 1;
    int fd = open("/dev/bpf", O_RDWR);
    if (fd < 0) return -1;
    if (port) { pr.len = sizeof udp / sizeof *udp; pr.insns = udp; }
    else { pr.len = sizeof eth / sizeof *eth; pr.insns = eth; }
    memset(&r, 0, sizeof r);
    n_name(r.name, ifname);
    if (ioctl(fd, N_BIOCSETIF, &r) < 0 || ioctl(fd, N_BIOCIMMEDIATE, &one) < 0 ||
        ioctl(fd, N_BIOCSHDRCMPLT, &one) < 0 || ioctl(fd, N_BIOCSETF, &pr) < 0 || ioctl(fd, N_BIOCGBLEN, blen) < 0) {
        int e = errno; close(fd); errno = e; return -1;
    }
    return fd;
}

/* 0 on timeout */
static int n_frame(int fd, char *buf, unsigned blen, int *off, int *len, unsigned char **fr, int ms)
{
    struct pollfd p;
    for (;;) {
        if (*off < *len) {
            struct n_bpfhdr *h = (struct n_bpfhdr *)(buf + *off);
            int n = h->caplen;
            *fr = (unsigned char *)buf + *off + h->hdrlen;
            *off += (h->hdrlen + h->caplen + sizeof(long) - 1) & ~(sizeof(long) - 1);
            return n;
        }
        p.fd = fd; p.events = POLLIN;
        if (poll(&p, 1, ms) <= 0) return 0;
        if ((*len = read(fd, buf, blen)) <= 0) return -1;
        *off = 0;
    }
}

static unsigned short n_cksum(const unsigned char *p, int n)
{
    unsigned long s = 0;
    for (; n > 1; p += 2, n -= 2) s += p[0] << 8 | p[1];
    if (n) s += p[0] << 8;
    while (s >> 16) s = (s & 0xffff) + (s >> 16);
    return ~s & 0xffff;
}

struct n_lease { struct in_addr addr, mask, router, server, dns[3]; unsigned secs; int ndns; };

static int n_dhcpsend(int fd, const unsigned char *mac, unsigned xid, int type, const struct n_lease *l)
{
    unsigned char f[14 + 20 + 8 + 300];
    unsigned char *ip = f + 14, *udp = ip + 20, *b = udp + 8, *o = b + 240;
    unsigned short ck;
    memset(f, 0, sizeof f);
    memset(f, 0xff, 6); memcpy(f + 6, mac, 6); f[12] = 0x08; f[13] = 0x00;
    ip[0] = 0x45; ip[2] = (20 + 8 + 300) >> 8; ip[3] = (20 + 8 + 300) & 0xff;
    ip[8] = 64; ip[9] = 17; memset(ip + 16, 0xff, 4);
    ck = n_cksum(ip, 20); ip[10] = ck >> 8; ip[11] = ck & 0xff;
    udp[0] = 0; udp[1] = 68; udp[2] = 0; udp[3] = 67; udp[4] = (8 + 300) >> 8; udp[5] = (8 + 300) & 0xff;
    b[0] = 1; b[1] = 1; b[2] = 6;
    b[4] = xid >> 24; b[5] = xid >> 16; b[6] = xid >> 8; b[7] = xid;
    b[10] = 0x80;
    memcpy(b + 28, mac, 6);
    b[236] = 99; b[237] = 130; b[238] = 83; b[239] = 99;
    *o++ = 53; *o++ = 1; *o++ = type;
    *o++ = 61; *o++ = 7; *o++ = 1; memcpy(o, mac, 6); o += 6;
    if (type == 3) {
        *o++ = 50; *o++ = 4; memcpy(o, &l->addr, 4); o += 4;
        *o++ = 54; *o++ = 4; memcpy(o, &l->server, 4); o += 4;
    }
    *o++ = 55; *o++ = 4; *o++ = 1; *o++ = 3; *o++ = 6; *o++ = 51;
    *o = 255;
    return write(fd, f, sizeof f) == (ssize_t)sizeof f ? 0 : -1;
}

/* -1 unless a reply to xid */
static int n_dhcpparse(const unsigned char *f, int n, unsigned xid, struct n_lease *l)
{
    const unsigned char *ip = f + 14, *b, *o, *e;
    int hl, type = -1;
    if (n < 14 + 20 || f[12] != 0x08 || f[13] != 0x00) return -1;
    hl = (ip[0] & 15) * 4;
    b = ip + hl + 8;
    e = f + n;
    if (b + 240 > e || b[0] != 2) return -1;
    if (((unsigned)b[4] << 24 | b[5] << 16 | b[6] << 8 | b[7]) != xid) return -1;
    if (b[236] != 99 || b[237] != 130 || b[238] != 83 || b[239] != 99) return -1;
    memset(l, 0, sizeof *l);
    memcpy(&l->addr, b + 16, 4);
    for (o = b + 240; o < e && *o != 255; ) {
        int t = *o++, len;
        if (!t) continue;
        if (o >= e) break;
        len = *o++;
        if (o + len > e) break;
        if (t == 53 && len == 1) type = o[0];
        else if (t == 1 && len == 4) memcpy(&l->mask, o, 4);
        else if (t == 3 && len >= 4) memcpy(&l->router, o, 4);
        else if (t == 54 && len == 4) memcpy(&l->server, o, 4);
        else if (t == 51 && len == 4) l->secs = (unsigned)o[0] << 24 | o[1] << 16 | o[2] << 8 | o[3];
        else if (t == 6) for (l->ndns = 0; l->ndns < 3 && l->ndns * 4 + 4 <= len; l->ndns++) memcpy(&l->dns[l->ndns], o + l->ndns * 4, 4);
        o += len;
    }
    return type;
}

/* 3 tries: 2, 4, 8 s */
static int n_dhcpask(int fd, unsigned blen, const unsigned char *mac, unsigned xid, int type, int want, struct n_lease *l)
{
    static char buf[65536];
    int try, off = 0, len = 0;
    if (blen > sizeof buf) blen = sizeof buf;
    for (try = 0; try < 3; try++) {
        struct timespec t0, t1;
        int ms = 2000 << try;
        if (n_dhcpsend(fd, mac, xid, type, l) < 0) return -1;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        for (;;) {
            unsigned char *fr;
            struct n_lease r;
            int n, left, got;
            clock_gettime(CLOCK_MONOTONIC, &t1);
            left = ms - (int)((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000);
            if (left <= 0) break;
            if ((n = n_frame(fd, buf, blen, &off, &len, &fr, left)) < 0) return -1;
            if (!n) break;
            got = n_dhcpparse(fr, n, xid, &r);
            if (got == want || got == 6) { if (got == want) *l = r; return got; }
        }
    }
    errno = ETIMEDOUT;
    return -1;
}

static int n_dhcp(const char *ifname, int dry)
{
    unsigned char mac[6];
    struct n_lease l;
    unsigned blen, xid;
    int fd, got, i;
    char a[16], m[16];
    FILE *f;
    if (n_mac(ifname, mac) < 0) { perr("%s", ifname); return 1; }
    if ((fd = n_bpf(ifname, 0x0800, 68, &blen)) < 0) { perr("bpf on %s", ifname); return 1; }
    getrandom(&xid, sizeof xid, 0);
    memset(&l, 0, sizeof l);
    got = n_dhcpask(fd, blen, mac, xid, 1, 2, &l);
    if (got == 2 && !dry) got = n_dhcpask(fd, blen, mac, xid, 3, 5, &l);
    close(fd);
    if (got < 0) { perr("%s: no dhcp server answered", ifname); return 1; }
    if (got == 6) { fprintf(stderr, "%s: %s: the dhcp server refused the address\n", prog, ifname); return 1; }
    strcpy(a, inet_ntoa(l.addr)); strcpy(m, inet_ntoa(l.server));
    printf("%s %s/%d router %s server %s lease %us", dry ? "offered" : ifname, a, n_bits(ntohl(l.mask.s_addr)),
        inet_ntoa(l.router), m, l.secs);
    for (i = 0; i < l.ndns; i++) printf(" dns %s", inet_ntoa(l.dns[i]));
    putchar('\n');
    if (dry) return finish_stdout();
    snprintf(m, sizeof m, "/%d", n_bits(ntohl(l.mask.s_addr)));
    strcat(a, m);
    if (n_addr(ifname, a, 0)) return 1;
    if (l.router.s_addr && n_route(inet_ntoa(l.router))) return 1;
    if (l.ndns && (f = fopen("/etc/resolv.conf", "w"))) {
        for (i = 0; i < l.ndns; i++) fprintf(f, "nameserver %s\n", inet_ntoa(l.dns[i]));
        fclose(f);
    }
    return finish_stdout();
}

/* ---- wpa2 crypto ---- */
struct n_sha1 { uint32_t h[5]; uint64_t n; unsigned char b[64]; };

static uint32_t n_rol(uint32_t x, int s) { return x << s | x >> (32 - s); }

static void n_sha1blk(struct n_sha1 *c, const unsigned char *p)
{
    uint32_t w[80], a = c->h[0], b = c->h[1], d = c->h[2], e = c->h[3], f = c->h[4], t;
    int i;
    for (i = 0; i < 16; i++) w[i] = (uint32_t)p[4 * i] << 24 | p[4 * i + 1] << 16 | p[4 * i + 2] << 8 | p[4 * i + 3];
    for (; i < 80; i++) w[i] = n_rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    for (i = 0; i < 80; i++) {
        if (i < 20) t = ((b & d) | (~b & e)) + 0x5a827999;
        else if (i < 40) t = (b ^ d ^ e) + 0x6ed9eba1;
        else if (i < 60) t = ((b & d) | (b & e) | (d & e)) + 0x8f1bbcdc;
        else t = (b ^ d ^ e) + 0xca62c1d6;
        t += n_rol(a, 5) + f + w[i];
        f = e; e = d; d = n_rol(b, 30); b = a; a = t;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += d; c->h[3] += e; c->h[4] += f;
}

static void n_sha1init(struct n_sha1 *c)
{
    static const uint32_t iv[5] = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0 };
    memcpy(c->h, iv, sizeof iv);
    c->n = 0;
}

static void n_sha1add(struct n_sha1 *c, const void *v, size_t n)
{
    const unsigned char *p = v;
    while (n--) {
        c->b[c->n++ % 64] = *p++;
        if (!(c->n % 64)) n_sha1blk(c, c->b);
    }
}

static void n_sha1end(struct n_sha1 *c, unsigned char *out)
{
    uint64_t bits = c->n * 8;
    unsigned char z = 0x80;
    int i;
    n_sha1add(c, &z, 1);
    z = 0;
    while (c->n % 64 != 56) n_sha1add(c, &z, 1);
    for (i = 7; i >= 0; i--) { z = bits >> (8 * i); n_sha1add(c, &z, 1); }
    for (i = 0; i < 20; i++) out[i] = c->h[i / 4] >> (24 - 8 * (i % 4));
    memset(c, 0, sizeof *c);
}

static void n_hmac(const unsigned char *key, size_t klen, int n, const void **d, const size_t *l, unsigned char *out)
{
    unsigned char k[64], pad[64], in[20];
    struct n_sha1 c;
    int i;
    memset(k, 0, sizeof k);
    if (klen > 64) { n_sha1init(&c); n_sha1add(&c, key, klen); n_sha1end(&c, k); }
    else memcpy(k, key, klen);
    for (i = 0; i < 64; i++) pad[i] = k[i] ^ 0x36;
    n_sha1init(&c); n_sha1add(&c, pad, 64);
    for (i = 0; i < n; i++) n_sha1add(&c, d[i], l[i]);
    n_sha1end(&c, in);
    for (i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5c;
    n_sha1init(&c); n_sha1add(&c, pad, 64); n_sha1add(&c, in, 20); n_sha1end(&c, out);
    memset(k, 0, sizeof k); memset(pad, 0, sizeof pad); memset(in, 0, sizeof in);
}

/* pbkdf2-hmac-sha1, 4096 rounds */
static void n_psk(const char *pass, const unsigned char *ssid, size_t slen, unsigned char *psk)
{
    unsigned char u[20], t[20], idx[4] = { 0, 0, 0, 0 };
    size_t pl = strlen(pass);
    int blk, i, j;
    for (blk = 1; blk <= 2; blk++) {
        const void *d[2] = { ssid, idx };
        size_t l[2] = { slen, 4 };
        idx[3] = blk;
        n_hmac((const unsigned char *)pass, pl, 2, d, l, u);
        memcpy(t, u, 20);
        for (i = 1; i < 4096; i++) {
            const void *d1[1] = { u };
            size_t l1[1] = { 20 };
            n_hmac((const unsigned char *)pass, pl, 1, d1, l1, u);
            for (j = 0; j < 20; j++) t[j] ^= u[j];
        }
        memcpy(psk + (blk - 1) * 20, t, blk == 1 ? 20 : 12);
    }
    memset(u, 0, sizeof u); memset(t, 0, sizeof t);
}

/* 802.11i prf */
static void n_prf(const unsigned char *key, size_t klen, const char *label, const unsigned char *data, size_t dlen,
    unsigned char *out, size_t n)
{
    unsigned char zero = 0, i, h[20];
    size_t done;
    for (i = 0, done = 0; done < n; i++, done += 20) {
        const void *d[4] = { label, &zero, data, &i };
        size_t l[4] = { strlen(label), 1, dlen, 1 };
        n_hmac(key, klen, 4, d, l, h);
        memcpy(out + done, h, n - done < 20 ? n - done : 20);
    }
    memset(h, 0, sizeof h);
}

static const unsigned char n_sbox[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,
    0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,
    0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,
    0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,
    0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,
    0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16,
};

static unsigned char n_xt(unsigned char x) { return x << 1 ^ (x & 0x80 ? 0x1b : 0); }

static unsigned char n_mul(unsigned char a, unsigned char b)
{
    unsigned char r = 0;
    for (; b; b >>= 1, a = n_xt(a)) if (b & 1) r ^= a;
    return r;
}

static void n_aeskeys(const unsigned char *key, unsigned char rk[176])
{
    unsigned char t[4], rc = 1;
    int i, j;
    memcpy(rk, key, 16);
    for (i = 16; i < 176; i += 4) {
        memcpy(t, rk + i - 4, 4);
        if (!(i % 16)) {
            unsigned char u = t[0];
            t[0] = n_sbox[t[1]] ^ rc; t[1] = n_sbox[t[2]]; t[2] = n_sbox[t[3]]; t[3] = n_sbox[u];
            rc = n_xt(rc);
        }
        for (j = 0; j < 4; j++) rk[i + j] = rk[i + j - 16] ^ t[j];
    }
}

static void n_aesdec(const unsigned char rk[176], unsigned char *s)
{
    unsigned char inv[256], t[16];
    int i, r, c;
    for (i = 0; i < 256; i++) inv[n_sbox[i]] = i;
    for (i = 0; i < 16; i++) s[i] ^= rk[160 + i];
    for (r = 9; r >= 0; r--) {
        for (c = 0; c < 4; c++) for (i = 0; i < 4; i++) t[4 * ((c + i) % 4) + i] = s[4 * c + i];
        for (i = 0; i < 16; i++) s[i] = inv[t[i]] ^ rk[16 * r + i];
        if (!r) break;
        for (c = 0; c < 4; c++) {
            unsigned char *p = s + 4 * c, a0 = p[0], a1 = p[1], a2 = p[2], a3 = p[3];
            p[0] = n_mul(a0, 14) ^ n_mul(a1, 11) ^ n_mul(a2, 13) ^ n_mul(a3, 9);
            p[1] = n_mul(a0, 9) ^ n_mul(a1, 14) ^ n_mul(a2, 11) ^ n_mul(a3, 13);
            p[2] = n_mul(a0, 13) ^ n_mul(a1, 9) ^ n_mul(a2, 14) ^ n_mul(a3, 11);
            p[3] = n_mul(a0, 11) ^ n_mul(a1, 13) ^ n_mul(a2, 9) ^ n_mul(a3, 14);
        }
    }
    memset(t, 0, sizeof t);
}

/* rfc 3394 */
static int n_unwrap(const unsigned char *kek, const unsigned char *in, int n, unsigned char *out)
{
    unsigned char rk[176], a[8], b[16];
    int i, j, k, m = n / 8, bad = 0;
    if (n % 8 || n < 16) return -1;
    n_aeskeys(kek, rk);
    memcpy(a, in, 8);
    memcpy(out, in + 8, n);
    for (j = 5; j >= 0; j--)
        for (i = m; i >= 1; i--) {
            unsigned t = m * j + i;
            memcpy(b, a, 8);
            for (k = 0; k < 4; k++) b[7 - k] ^= t >> (8 * k);
            memcpy(b + 8, out + 8 * (i - 1), 8);
            n_aesdec(rk, b);
            memcpy(a, b, 8);
            memcpy(out + 8 * (i - 1), b + 8, 8);
        }
    for (i = 0; i < 8; i++) bad |= a[i] ^ 0xa6;
    memset(rk, 0, sizeof rk); memset(b, 0, sizeof b);
    return bad ? -1 : 0;
}

static int n_ctcmp(const unsigned char *a, const unsigned char *b, size_t n)
{
    unsigned char d = 0;
    while (n--) d |= *a++ ^ *b++;
    return d;
}

static int n_hex(const char *s, unsigned char *out)
{
    int n = 0;
    for (; s[0] && s[1]; s += 2) {
        int hi = isdigit((unsigned char)s[0]) ? s[0] - '0' : (s[0] | 32) - 'a' + 10;
        int lo = isdigit((unsigned char)s[1]) ? s[1] - '0' : (s[1] | 32) - 'a' + 10;
        out[n++] = hi << 4 | lo;
    }
    return n;
}

static int n_check(const char *what, const unsigned char *got, const char *hex)
{
    unsigned char want[64];
    int n = n_hex(hex, want), ok = !n_ctcmp(got, want, n);
    printf("%-8s %s\n", what, ok ? "ok" : "FAIL");
    return !ok;
}

static int n_test(void)
{
    unsigned char k[20], out[64], key[16], unw[16], in[24];
    struct n_sha1 c;
    const void *d[1];
    size_t l[1];
    int bad = 0;
    n_sha1init(&c); n_sha1add(&c, "abc", 3); n_sha1end(&c, out);
    bad |= n_check("sha1", out, "a9993e364706816aba3e25717850c26c9cd0d89d");
    memset(k, 0x0b, 20); d[0] = "Hi There"; l[0] = 8;
    n_hmac(k, 20, 1, d, l, out);
    bad |= n_check("hmac", out, "b617318655057264e28bc0b6fb378c8ef146be00");
    n_psk("password", (const unsigned char *)"IEEE", 4, out);
    bad |= n_check("pbkdf2", out, "f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e");
    n_prf(k, 20, "prefix", (const unsigned char *)"Hi There", 8, out, 64);
    bad |= n_check("prf", out, "bcd4c650b30b9684951829e0d75f9d54b862175ed9f00606e17d8da35402ffee"
        "75df78c3d31e0f889f012120c0862beb67753e7439ae242edb8373698356cf5a");
    n_hex("000102030405060708090a0b0c0d0e0f", key);
    n_hex("1fa68b0a8112b447aef34bd8fb5a7b829d3e862371d2cfe5", in);
    bad |= n_unwrap(key, in, 16, unw) < 0;
    bad |= n_check("unwrap", unw, "00112233445566778899aabbccddeeff");
    in[23] ^= 1;
    printf("%-8s %s\n", "tamper", n_unwrap(key, in, 16, unw) < 0 ? "ok" : "FAIL");
    bad |= n_unwrap(key, in, 16, unw) == 0;
    return bad || finish_stdout();
}

/* ---- net80211 ---- */
struct n_80211req { char name[16]; unsigned short type; short val; unsigned short len; void *data; };
struct n_clone { char parent[16]; unsigned short opmode, flags; unsigned char bssid[6], mac[6]; };
struct n_mlme { unsigned char op, ssidlen; unsigned short reason; unsigned char mac[6], ssid[32]; };
struct n_scanreq { int flags; unsigned duration, mindwell, maxdwell; int nssid; struct { int len; unsigned char ssid[32]; } ssid[3]; };
struct n_key {
    unsigned char type, pad; unsigned short keyix; unsigned char keylen, flags, mac[6];
    uint64_t rsc, tsc; unsigned char data[32];
};
#define N_SIOCIFCREATE2 N_IOWR('i', 124, struct n_ifreq)
#define N_SIOCS80211 N_IOW('i', 234, struct n_80211req)
#define N_SIOCG80211 N_IOWR('i', 235, struct n_80211req)
enum { N_SSID = 1, N_ROAMING = 16, N_PRIVACY = 17, N_DROPUNENC = 18, N_WPAKEY = 19, N_MLME = 21, N_WPA = 26,
    N_SCANRESULTS = 76, N_APPIE = 95, N_SCANREQ = 103 };

static int n_80211(const char *ifname, int set, int type, int val, void *data, int len)
{
    struct n_80211req r;
    memset(&r, 0, sizeof r);
    n_name(r.name, ifname);
    r.type = type; r.val = val; r.len = len; r.data = data;
    if (ioctl(n_sock(), set ? N_SIOCS80211 : N_SIOCG80211, &r) < 0) return -1;
    return r.len;
}

static int n_wlan(const char *parent)
{
    struct n_ifreq r;
    struct n_clone p;
    memset(&p, 0, sizeof p);
    n_name(p.parent, parent);
    p.opmode = 1;
    memset(&r, 0, sizeof r);
    n_name(r.name, "wlan");
    r.u.data = &p;
    if (ioctl(n_sock(), N_SIOCIFCREATE2, &r) < 0) { perr("wlan on %s", parent); return 1; }
    puts(r.name);
    return finish_stdout();
}

struct n_bss { unsigned char bssid[6], ssid[32], rsn[64]; int ssidlen, rsnlen, rssi, freq; };

static int n_scanlist(const char *ifname, int ask, struct n_bss *bs, int max)
{
    static unsigned char buf[24576];
    int n, i, cnt = 0;
    if (ask) {
        struct n_scanreq s;
        memset(&s, 0, sizeof s);
        s.flags = 0x2 | 0x10 | 0x40 | 0x10000 | 0x20000;
        s.duration = 0x7fffffff;
        if (n_80211(ifname, 1, N_SCANREQ, 0, &s, sizeof s) < 0 && errno != EINPROGRESS) return -1;
        sleep(4);
    }
    if ((n = n_80211(ifname, 0, N_SCANRESULTS, 0, buf, sizeof buf)) < 0) return -1;
    for (i = 0; i + 40 <= n && cnt < max; ) {
        unsigned char *e = buf + i, *ie, *end;
        int len = e[0] | e[1] << 8, ieoff = e[2] | e[3] << 8, ielen = e[4] | e[5] << 8;
        struct n_bss *b = &bs[cnt];
        if (len < 40 || i + len > n) break;
        memset(b, 0, sizeof *b);
        memcpy(b->bssid, e + 16, 6);
        b->freq = e[6] | e[7] << 8;
        b->rssi = (signed char)e[11];
        b->ssidlen = e[38] > 32 ? 32 : e[38];
        memcpy(b->ssid, e + ieoff, b->ssidlen);
        for (ie = e + ieoff + e[38] + e[39], end = ie + ielen; ie + 2 <= end && ie + 2 + ie[1] <= end; ie += 2 + ie[1])
            if (ie[0] == 48 && ie[1] + 2 <= (int)sizeof b->rsn) { b->rsnlen = ie[1] + 2; memcpy(b->rsn, ie, b->rsnlen); }
        cnt++;
        i += len;
    }
    return cnt;
}

/* ccmp + psk only */
static int n_rsnok(const struct n_bss *b)
{
    const unsigned char *p = b->rsn, *e = p + b->rsnlen, ccmp[4] = { 0, 0x0f, 0xac, 4 }, psk[4] = { 0, 0x0f, 0xac, 2 };
    int n, i, pw = 0, ak = 0;
    if (b->rsnlen < 8 || p[2] != 1 || p[3] != 0 || memcmp(p + 4, ccmp, 4)) return 0;
    p += 8;
    if (p + 2 > e) return 0;
    n = p[0] | p[1] << 8; p += 2;
    for (i = 0; i < n && p + 4 <= e; i++, p += 4) pw |= !memcmp(p, ccmp, 4);
    if (p + 2 > e) return 0;
    n = p[0] | p[1] << 8; p += 2;
    for (i = 0; i < n && p + 4 <= e; i++, p += 4) ak |= !memcmp(p, psk, 4);
    return pw && ak;
}

static int n_scan(const char *ifname)
{
    static struct n_bss bs[64];
    int n, i;
    if ((n = n_scanlist(ifname, 1, bs, 64)) < 0) { perr("scan on %s", ifname); return 1; }
    for (i = 0; i < n; i++)
        printf("%02x:%02x:%02x:%02x:%02x:%02x %4d %5d %-5s %.*s\n", bs[i].bssid[0], bs[i].bssid[1], bs[i].bssid[2],
            bs[i].bssid[3], bs[i].bssid[4], bs[i].bssid[5], bs[i].rssi, bs[i].freq,
            n_rsnok(&bs[i]) ? "wpa2" : bs[i].rsnlen ? "other" : "open", bs[i].ssidlen, bs[i].ssid);
    return finish_stdout();
}

/* /etc/net/wifi/SSID, root only */
static int n_pass(const char *ssid, char *pass, size_t max)
{
    char path[128];
    struct stat st;
    int fd, n;
    snprintf(path, sizeof path, "/etc/net/wifi/%s", ssid);
    if ((fd = open(path, O_RDONLY)) < 0) { perr("%s", path); return -1; }
    if (fstat(fd, &st) < 0 || st.st_uid != 0 || (st.st_mode & 077)) {
        fprintf(stderr, "%s: %s: must be root's, mode 600\n", prog, path);
        close(fd); return -1;
    }
    n = read(fd, pass, max - 1);
    close(fd);
    if (n < 0) return -1;
    while (n && (pass[n - 1] == '\n' || pass[n - 1] == '\r')) n--;
    pass[n] = 0;
    if (n < 8 || n > 63) { fprintf(stderr, "%s: %s: a passphrase is 8 to 63 characters\n", prog, path); memset(pass, 0, max); return -1; }
    return 0;
}

#define N_KI_PAIRWISE 0x0008
#define N_KI_INSTALL 0x0040
#define N_KI_ACK 0x0080
#define N_KI_MIC 0x0100
#define N_KI_SECURE 0x0200
#define N_KI_ENC 0x1000

struct n_wpa {
    char ifname[16];
    unsigned char mac[6], ap[6], pmk[32], kck[16], kek[16], tk[16], anonce[32], snonce[32], rsn[64], aprsn[64];
    unsigned char replay[8];
    int rsnlen, aprsnlen, havereplay, fd;
    unsigned blen;
};

static unsigned n_get16(const unsigned char *p) { return p[0] << 8 | p[1]; }

static void n_eapolmic(const unsigned char *kck, unsigned char *body, int n)
{
    unsigned char h[20];
    const void *d[1] = { body };
    size_t l[1] = { (size_t)n };
    memset(body + 4 + 77, 0, 16);
    n_hmac(kck, 16, 1, d, l, h);
    memcpy(body + 4 + 77, h, 16);
    memset(h, 0, sizeof h);
}

static int n_eapolok(const unsigned char *kck, const unsigned char *body, int n)
{
    unsigned char copy[2048], want[16];
    int bad;
    if (n > (int)sizeof copy) return 0;
    memcpy(copy, body, n);
    memcpy(want, body + 4 + 77, 16);
    n_eapolmic(kck, copy, n);
    bad = n_ctcmp(copy + 4 + 77, want, 16);
    memset(copy, 0, sizeof copy);
    return !bad;
}

static int n_eapolsend(struct n_wpa *w, unsigned ki, const unsigned char *nonce, const unsigned char *data, int dlen)
{
    unsigned char f[14 + 4 + 95 + 64], *b = f + 14, *k = b + 4;
    int n = 4 + 95 + dlen;
    if (dlen > 64) return -1;
    memset(f, 0, sizeof f);
    memcpy(f, w->ap, 6); memcpy(f + 6, w->mac, 6); f[12] = 0x88; f[13] = 0x8e;
    b[0] = 1; b[1] = 3; b[2] = (n - 4) >> 8; b[3] = (n - 4) & 0xff;
    k[0] = 2; k[1] = ki >> 8; k[2] = ki & 0xff;
    memcpy(k + 5, w->replay, 8);
    if (nonce) memcpy(k + 13, nonce, 32);
    k[93] = dlen >> 8; k[94] = dlen & 0xff;
    if (dlen) memcpy(k + 95, data, dlen);
    n_eapolmic(w->kck, b, n);
    return write(w->fd, f, 14 + n) == 14 + n ? 0 : -1;
}

static int n_setkey(struct n_wpa *w, const unsigned char *key, int ix, int group, const unsigned char *rsc)
{
    struct n_key k;
    int i, r;
    memset(&k, 0, sizeof k);
    k.type = 3;
    k.keyix = group ? ix : 0xffff;
    k.keylen = 16;
    k.flags = group ? 0x2 | 0x4 : 0x1 | 0x2;
    if (group) memset(k.mac, 0xff, 6); else memcpy(k.mac, w->ap, 6);
    if (rsc) for (i = 0; i < 6; i++) k.rsc |= (uint64_t)rsc[i] << (8 * i);
    memcpy(k.data, key, 16);
    r = n_80211(w->ifname, 1, N_WPAKEY, 0, &k, sizeof k);
    memset(&k, 0, sizeof k);
    return r < 0 ? -1 : 0;
}

/* gtk kde: dd len 00 0f ac 01 */
static int n_gtk(struct n_wpa *w, const unsigned char *kd, int n, const unsigned char *rsc, int needrsn)
{
    const unsigned char *p, *e = kd + n, oui[4] = { 0, 0x0f, 0xac, 1 };
    int gotrsn = 0;
    for (p = kd; p + 2 <= e && p + 2 + p[1] <= e; p += 2 + p[1]) {
        if (p[0] == 48) {
            if (p[1] + 2 != w->aprsnlen || n_ctcmp(p, w->aprsn, w->aprsnlen)) return -2;
            gotrsn = 1;
        } else if (p[0] == 0xdd && p[1] >= 6 + 16 && !memcmp(p + 2, oui, 4)) {
            if (needrsn && !gotrsn) return -2;
            return n_setkey(w, p + 8, p[6] & 3, 1, rsc);
        } else if (p[0] == 0xdd && p[1] == 0) break;
    }
    return -1;
}

static int n_replaynew(struct n_wpa *w, const unsigned char *r)
{
    if (w->havereplay && memcmp(r, w->replay, 8) <= 0) return 0;
    memcpy(w->replay, r, 8);
    w->havereplay = 1;
    return 1;
}

static int n_eapol(struct n_wpa *w, const unsigned char *f, int n, int *done)
{
    const unsigned char *b = f + 14, *k = b + 4;
    unsigned ki, dlen;
    unsigned char kd[256], ptk[48], data[76];
    int blen, r;
    if (n < 14 + 4 + 95 || memcmp(f + 6, w->ap, 6) || b[1] != 3 || k[0] != 2) return 0;
    blen = 4 + n_get16(b + 2);
    if (blen > n - 14) return 0;
    ki = n_get16(k + 1);
    dlen = n_get16(k + 93);
    if ((ki & 7) != 2 || 95 + dlen > (unsigned)blen - 4) return 0;
    if ((ki & (N_KI_PAIRWISE | N_KI_ACK | N_KI_MIC)) == (N_KI_PAIRWISE | N_KI_ACK)) {
        if (w->havereplay && memcmp(k + 5, w->replay, 8) < 0) return 0;
        memcpy(w->replay, k + 5, 8); w->havereplay = 1;
        memcpy(w->anonce, k + 13, 32);
        getrandom(w->snonce, 32, 0);
        {
            unsigned char *m1 = memcmp(w->mac, w->ap, 6) < 0 ? w->mac : w->ap, *m2 = m1 == w->mac ? w->ap : w->mac;
            unsigned char *n1 = memcmp(w->anonce, w->snonce, 32) < 0 ? w->anonce : w->snonce;
            unsigned char *n2 = n1 == w->anonce ? w->snonce : w->anonce;
            memcpy(data, m1, 6); memcpy(data + 6, m2, 6); memcpy(data + 12, n1, 32); memcpy(data + 44, n2, 32);
        }
        n_prf(w->pmk, 32, "Pairwise key expansion", data, 76, ptk, 48);
        memcpy(w->kck, ptk, 16); memcpy(w->kek, ptk + 16, 16); memcpy(w->tk, ptk + 32, 16);
        memset(ptk, 0, sizeof ptk);
        return n_eapolsend(w, 2 | N_KI_PAIRWISE | N_KI_MIC, w->snonce, w->rsn, w->rsnlen) < 0 ? -1 : 0;
    }
    if (!(ki & N_KI_MIC) || !n_eapolok(w->kck, (unsigned char *)b, blen)) return 0;
    if (!n_replaynew(w, k + 5)) return 0;
    if (dlen && (!(ki & N_KI_ENC) || dlen < 24 || dlen > sizeof kd + 8 || n_unwrap(w->kek, k + 95, dlen - 8, kd) < 0)) return 0;
    if (ki & N_KI_PAIRWISE) {
        if (!(ki & N_KI_INSTALL) || memcmp(k + 13, w->anonce, 32)) return 0;
        if (n_eapolsend(w, 2 | N_KI_PAIRWISE | N_KI_MIC | N_KI_SECURE, NULL, NULL, 0) < 0) return -1;
        if (n_setkey(w, w->tk, 0, 0, NULL) < 0) return -1;
        r = dlen ? n_gtk(w, kd, dlen - 8, k + 61, 1) : -1;
        memset(kd, 0, sizeof kd);
        if (r == -2) { errno = EPERM; return -1; }
        *done = 1;
        return 0;
    }
    if (!dlen) return 0;
    r = n_gtk(w, kd, dlen - 8, k + 61, 0);
    memset(kd, 0, sizeof kd);
    if (r < 0) return 0;
    return n_eapolsend(w, 2 | N_KI_MIC | N_KI_SECURE, NULL, NULL, 0) < 0 ? -1 : 0;
}

static int n_join(const char *ifname, const char *ssid)
{
    static struct n_bss bs[64];
    static char buf[65536];
    struct n_wpa w;
    struct n_mlme m;
    struct n_bss *best = NULL;
    char pass[64];
    size_t sl = strlen(ssid);
    int n, i, off = 0, len = 0, done = 0;
    unsigned char rsn[] = { 48, 20, 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 2, 0, 0 };
    if (sl > 32) { fprintf(stderr, "%s: %s: an ssid is at most 32 bytes\n", prog, ssid); return 1; }
    memset(&w, 0, sizeof w);
    if (n_pass(ssid, pass, sizeof pass) < 0) return 1;
    n_psk(pass, (const unsigned char *)ssid, sl, w.pmk);
    memset(pass, 0, sizeof pass);
    n_name(w.ifname, ifname);
    if (n_mac(ifname, w.mac) < 0) { perr("%s", ifname); goto fail; }
    n_setflag(ifname, N_IFF_UP, 1);
    n_80211(ifname, 1, N_ROAMING, 2, NULL, 0);
    if ((n = n_scanlist(ifname, 1, bs, 64)) < 0) { perr("scan on %s", ifname); goto fail; }
    for (i = 0; i < n; i++)
        if (bs[i].ssidlen == (int)sl && !memcmp(bs[i].ssid, ssid, sl) && n_rsnok(&bs[i]) && (!best || bs[i].rssi > best->rssi))
            best = &bs[i];
    if (!best) { fprintf(stderr, "%s: %s: no wpa2 network called %s\n", prog, ifname, ssid); goto fail; }
    memcpy(w.ap, best->bssid, 6);
    memcpy(w.aprsn, best->rsn, best->rsnlen); w.aprsnlen = best->rsnlen;
    memcpy(w.rsn, rsn, sizeof rsn); w.rsnlen = sizeof rsn;
    if ((w.fd = n_bpf(ifname, 0x888e, 0, &w.blen)) < 0) { perr("bpf on %s", ifname); goto fail; }
    if (w.blen > sizeof buf) w.blen = sizeof buf;
    if (n_80211(ifname, 1, N_WPA, 2, NULL, 0) < 0 || n_80211(ifname, 1, N_PRIVACY, 1, NULL, 0) < 0 ||
        n_80211(ifname, 1, N_DROPUNENC, 1, NULL, 0) < 0 || n_80211(ifname, 1, N_APPIE, 208, rsn, sizeof rsn) < 0) {
        perr("wpa on %s", ifname); goto fail;
    }
    memset(&m, 0, sizeof m);
    m.op = 1; m.ssidlen = sl; memcpy(m.ssid, ssid, sl); memcpy(m.mac, w.ap, 6);
    if (n_80211(ifname, 1, N_MLME, 0, &m, sizeof m) < 0) { perr("associate with %s", ssid); goto fail; }
    while (!done) {
        unsigned char *fr;
        if ((n = n_frame(w.fd, buf, w.blen, &off, &len, &fr, 10000)) < 0) { perr("%s", ifname); goto fail; }
        if (!n) { fprintf(stderr, "%s: %s: no handshake from %s; wrong passphrase?\n", prog, ifname, ssid); goto fail; }
        if (n_eapol(&w, fr, n, &done) < 0) { perr("handshake with %s", ssid); goto fail; }
    }
    printf("%s: joined %s (%02x:%02x:%02x:%02x:%02x:%02x)\n", ifname, ssid, w.ap[0], w.ap[1], w.ap[2], w.ap[3], w.ap[4], w.ap[5]);
    fflush(stdout);
    for (;;) {
        unsigned char *fr;
        if ((n = n_frame(w.fd, buf, w.blen, &off, &len, &fr, -1)) < 0) break;
        if (n > 0 && n_eapol(&w, fr, n, &done) < 0) break;
    }
    perr("%s", ifname);
fail:
    memset(&w, 0, sizeof w);
    return 1;
}

static int t_net(int argc, char **argv)
{
    int c;
    opts_reset();
    while ((c = getopts(argc, argv, "", NULL))) ;
    if (!nops) return n_list(NULL);
    if (nops == 1 && !strcmp(ops[0], "test")) return n_test();
    if (nops == 2 && !strcmp(ops[0], "wlan")) return n_wlan(ops[1]);
    if (nops == 2 && !strcmp(ops[0], "scan")) return n_scan(ops[1]);
    if (nops == 3 && !strcmp(ops[0], "join")) return n_join(ops[1], ops[2]);
    if (!strcmp(ops[0], "dhcp")) {
        int dry = nops == 3 && !strcmp(ops[1], "dry");
        if (nops != 2 + dry) { fprintf(stderr, "usage: net dhcp [dry] IF\n"); return 2; }
        return n_dhcp(ops[1 + dry], dry);
    }
    if (!strcmp(ops[0], "route")) {
        if (nops != 2) { fprintf(stderr, "usage: net route GATEWAY|-\n"); return 2; }
        return n_route(ops[1]);
    }
    if (nops == 1) return n_list(ops[0]);
    if (nops == 3 && !strcmp(ops[1], "del")) return n_addr(ops[0], ops[2], 1);
    if (nops != 2) { fprintf(stderr, "usage: net [IF [up|down|ADDR/N|del ADDR]] | net route GATEWAY|-\n"); return 2; }
    if (!strcmp(ops[1], "up")) return n_setflag(ops[0], N_IFF_UP, 1);
    if (!strcmp(ops[1], "down")) return n_setflag(ops[0], N_IFF_UP, 0);
    return n_addr(ops[0], ops[1], 0);
}
#else
static int t_net(int argc, char **argv)
{
    (void)argc; (void)argv;
    fprintf(stderr, "%s: net: Noel only\n", prog);
    return 1;
}
#endif

/* ---- printenv env ---- */

static int t_printenv(int argc, char **argv)
{
    static const struct opt lo[] = { { "null", 0, '0' }, { NULL, 0, 0 } };
    int c, nul = 0, i, st = 0;
    char **e;
    opts_reset();
    while ((c = getopts(argc, argv, "0", lo))) nul = 1;
    if (!nops) {
        for (e = environ; e && *e; e++) { fputs(*e, stdout); putchar(nul ? 0 : '\n'); }
        return finish_stdout();
    }
    for (i = 0; i < nops; i++) {
        char *v = strchr(ops[i], '=') ? NULL : getenv(ops[i]);
        if (!v) { st = 1; continue; }
        fputs(v, stdout); putchar(nul ? 0 : '\n');
    }
    return finish_stdout() ? 2 : st;
}

static int t_env(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "ignore-environment", 0, 'i' }, { "unset", 1, 'u' }, { "null", 0, '0' }, { "chdir", 1, 'C' }, { NULL, 0, 0 } };
    int c, nul = 0, i;
    const char *dir = NULL;
    usage_status = 125;
    opts_reset();
    for (i = 1; i < argc && !strcmp(argv[i], "-"); i++) argv[i] = "-i";
    while ((c = getopts(argc, argv, "+iu:0C:", lo)))
        switch (c) {
        case 'i': clearenv(); break;
        case 'u': unsetenv(optarg); break;
        case '0': nul = 1; break;
        case 'C': dir = optarg; break;
        }
    for (i = 0; i < nops && strchr(ops[i], '=') && ops[i][0] != '='; i++)
        if (putenv(ops[i]) < 0) die(125, "cannot set '%s'", ops[i]);
    if (i == nops) {
        char **e;
        if (dir && chdir(dir) < 0) { perr("cannot change directory to '%s'", dir); return 125; }
        for (e = environ; e && *e; e++) { fputs(*e, stdout); putchar(nul ? 0 : '\n'); }
        return finish_stdout();
    }
    if (nul) { say("cannot specify --null (-0) with command"); usage_error(); }
    if (dir && chdir(dir) < 0) { perr("cannot change directory to '%s'", dir); return 125; }
    fflush(stdout);
    execvp(ops[i], ops + i);
    perr("'%s'", ops[i]);
    return errno == ENOENT ? 127 : 126;
}

/* ---- link unlink ---- */

static int t_link(int argc, char **argv)
{
    int c;
    opts_reset();
    while ((c = getopts(argc, argv, "", NULL))) ;
    if (nops < 1) missing_operand();
    if (nops < 2) { say("missing operand after '%s'", ops[0]); usage_error(); }
    if (nops > 2) extra_operand(ops[2]);
    if (link(ops[0], ops[1]) < 0) { perr("cannot create link '%s' to '%s'", ops[1], ops[0]); return 1; }
    return 0;
}

static int t_unlink(int argc, char **argv)
{
    int c;
    opts_reset();
    while ((c = getopts(argc, argv, "", NULL))) ;
    if (nops < 1) missing_operand();
    if (nops > 1) extra_operand(ops[1]);
    if (unlink(ops[0]) < 0) { perr("cannot unlink '%s'", ops[0]); return 1; }
    return 0;
}

/* ---- tty nproc whoami logname hostid ---- */

static int t_tty(int argc, char **argv)
{
    static const struct opt lo[] = { { "silent", 0, 's' }, { "quiet", 0, 's' }, { NULL, 0, 0 } };
    int c, silent = 0;
    char *name;
    usage_status = 2;
    opts_reset();
    while ((c = getopts(argc, argv, "s", lo))) silent = 1;
    if (nops) extra_operand(ops[0]);
    if (isatty(0) && (name = ttyname(0))) {
        if (!silent) puts(name);
        return finish_stdout() ? 3 : 0;
    }
    if (!silent) puts("not a tty");
    return finish_stdout() ? 3 : 1;
}

static unsigned long omp_value(const char *name)
{
    const char *s = getenv(name);
    unsigned long v = 0;
    char *end;
    if (!s) return 0;
    v = strtoul(s, &end, 10);
    return end != s && (*end == 0 || *end == ',') ? v : 0;
}

static int t_nproc(int argc, char **argv)
{
    static const struct opt lo[] = { { "all", 0, 'a' }, { "ignore", 1, 'i' }, { NULL, 0, 0 } };
    int c, all = 0;
    unsigned long ignore = 0, n = 0;
    opts_reset();
    while ((c = getopts(argc, argv, "", lo)))
        switch (c) {
        case 'a': all = 1; break;
        case 'i': if (!parse_ulong(optarg, &ignore)) die(1, "invalid number: '%s'", optarg); break;
        }
    if (nops) extra_operand(ops[0]);
    if (all) {
        DIR *d = opendir("/sys/devices/system/cpu");
        struct dirent *e;
        if (d) {
            while ((e = readdir(d)))
                if (!strncmp(e->d_name, "cpu", 3) && isdigit((unsigned char)e->d_name[3])) n++;
            closedir(d);
        }
    }
    if (!n) {
        unsigned long mask[16], limit;
        int i;
        if (!all && (n = omp_value("OMP_NUM_THREADS"))) goto done;
        memset(mask, 0, sizeof mask);
        if (sched_getaffinity(0, sizeof mask, mask) < 0) n = 1;
        else for (i = 0; i < 16; i++) n += __builtin_popcountl(mask[i]);
        if (!all && (limit = omp_value("OMP_THREAD_LIMIT")) && limit < n) n = limit;
        if (!n) n = 1;
    }
done:
    n = ignore < n ? n - ignore : 1;
    printf("%lu\n", n);
    return finish_stdout();
}

static int t_whoami(int argc, char **argv)
{
    int c;
    struct passwd *p;
    opts_reset();
    while ((c = getopts(argc, argv, "", NULL))) ;
    if (nops) extra_operand(ops[0]);
    if (!(p = getpwuid(geteuid()))) die(1, "cannot find name for user ID %u", geteuid());
    puts(p->pw_name);
    return finish_stdout();
}

static int t_logname(int argc, char **argv)
{
    int c;
    char buf[32];
    ssize_t n;
    int fd;
    unsigned long uid;
    opts_reset();
    while ((c = getopts(argc, argv, "", NULL))) ;
    if (nops) extra_operand(ops[0]);
    fd = open("/proc/self/loginuid", O_RDONLY);
    n = fd < 0 ? -1 : read(fd, buf, sizeof buf - 1);
    if (fd >= 0) close(fd);
    if (n > 0) {
        buf[n] = 0;
        if (parse_ulong(buf, &uid) || (buf[n - 1] == '\n' && (buf[n - 1] = 0, parse_ulong(buf, &uid))))
            if (uid != 4294967295UL && getpwuid(uid)) { puts(getpwuid(uid)->pw_name); return finish_stdout(); }
    }
    die(1, "no login name");
}

static int t_hostid(int argc, char **argv)
{
    int c;
    unsigned id = 0;
    int fd;
    opts_reset();
    while ((c = getopts(argc, argv, "", NULL))) ;
    if (nops) extra_operand(ops[0]);
    fd = open("/etc/hostid", O_RDONLY);
    if (fd >= 0 && read(fd, &id, 4) == 4) { close(fd); }
    else {
        /* like glibc without /etc/hostid: our name's IPv4 address from /etc/hosts, halves swapped */
        struct utsname u; FILE *f; char line[1024];
        if (fd >= 0) close(fd);
        id = 0;
        if (uname(&u) == 0 && (f = fopen("/etc/hosts", "r"))) {
            while (fgets(line, sizeof line, f)) {
                char *p = line, *tok, *ip = NULL, *hash = strchr(line, '#');
                int idx = 0, hit = 0;
                if (hash) *hash = 0;
                while ((tok = strtok_r_simple(&p))) {
                    if (idx++ == 0) { ip = tok; continue; }
                    if (!strcasecmp(tok, u.nodename)) hit = 1;
                }
                if (hit && ip) {
                    unsigned b[4] = { 0 }; int k = 0; char *q = ip;
                    for (; *q && k < 4; q++) { if (*q == '.') k++; else if (isdigit((unsigned char)*q)) b[k] = b[k] * 10 + *q - '0'; else { k = 9; break; } }
                    if (k == 3) { unsigned ipn = b[0] | b[1] << 8 | b[2] << 16 | b[3] << 24; id = ipn << 16 | ipn >> 16; break; }
                }
            }
            fclose(f);
        }
    }
    printf("%08x\n", id);
    return finish_stdout();
}

/* ---- sizes, inputs, paths, dates ---- */

/* 10, 4K, 2M, 1kB: a number with the size suffixes the GNU tools take */
static int parse_size(const char *s, unsigned long long *out)
{
    char *end;
    unsigned long long v, mult = 1;
    errno = 0;
    if (!isdigit((unsigned char)*s)) return 0;
    v = strtoull(s, &end, 10);
    if (errno == ERANGE) return 0;
    if (*end) {
        static const struct { const char *s; unsigned long long m; } suf[] = {
            { "b", 512 }, { "kB", 1000 }, { "KB", 1000 }, { "K", 1024 }, { "KiB", 1024 }, { "k", 1024 },
            { "MB", 1000000ULL }, { "M", 1ULL << 20 }, { "MiB", 1ULL << 20 },
            { "GB", 1000000000ULL }, { "G", 1ULL << 30 }, { "GiB", 1ULL << 30 },
            { "TB", 1000000000000ULL }, { "T", 1ULL << 40 }, { "TiB", 1ULL << 40 },
            { "PB", 1000000000000000ULL }, { "P", 1ULL << 50 }, { "PiB", 1ULL << 50 },
            { "EB", 1000000000000000000ULL }, { "E", 1ULL << 60 }, { "EiB", 1ULL << 60 }, { NULL, 0 } };
        int i;
        for (i = 0; suf[i].s; i++) if (!strcmp(end, suf[i].s)) { mult = suf[i].m; break; }
        if (!suf[i].s) return 0;
    }
    if (mult > 1 && v > ~0ULL / mult) { *out = ~0ULL; return 1; }
    *out = v * mult;
    return 1;
}

/* the rest of fd in one block, with a NUL after it */
static int read_all(int fd, char **buf, size_t *len)
{
    size_t cap = 65536, n = 0;
    char *b = xmalloc(cap + 1);
    for (;;) {
        ssize_t r;
        if (n == cap) { cap *= 2; b = xrealloc(b, cap + 1); }
        r = read(fd, b + n, cap - n);
        if (r < 0) { if (errno == EINTR) continue; free(b); return -1; }
        if (!r) break;
        n += r;
    }
    b[n] = 0;
    *buf = b; *len = n;
    return 0;
}
static int open_input(const char *name) { return strcmp(name, "-") ? open(name, O_RDONLY) : 0; }

/* . and .. resolved and symlinks followed. CAN_EXISTING is readlink -e, CAN_ALL_BUT_LAST is -f, CAN_MISSING is -m */
#define CAN_EXISTING 0
#define CAN_ALL_BUT_LAST 1
#define CAN_MISSING 2
static char *canonicalize(const char *path, int mode, int nolinks)
{
    char *dest = xmalloc(PATH_MAX + 2), *rest = xstrdup(path), *p;
    size_t n = 0;               /* used part of dest. no slash at the end, n 0 is the root */
    int links = 0;
    dest[0] = 0;
    if (path[0] != '/') {
        if (!getcwd(dest, PATH_MAX)) goto fail;
        n = strlen(dest);
        if (n == 1) n = 0;
        dest[n] = 0;
    }
    p = rest;
    for (;;) {
        char *seg, *q;
        size_t l;
        int last;
        struct stat sb;
        while (*p == '/') p++;
        if (!*p) break;
        seg = p;
        while (*p && *p != '/') p++;
        l = p - seg;
        if (l == 1 && seg[0] == '.') continue;
        if (l == 2 && seg[0] == '.' && seg[1] == '.') { while (n && dest[n - 1] != '/') n--; if (n) n--; dest[n] = 0; continue; }
        if (n + l + 2 > PATH_MAX) { errno = ENAMETOOLONG; goto fail; }
        dest[n++] = '/'; memcpy(dest + n, seg, l); n += l; dest[n] = 0;
        for (q = p; *q == '/'; q++) ;
        last = !*q;
        if (nolinks) continue;
        if (lstat(dest, &sb) < 0) {
            if (errno == ENOENT && (mode == CAN_MISSING || (mode == CAN_ALL_BUT_LAST && last))) continue;
            goto fail;
        }
        if (S_ISLNK(sb.st_mode)) {
            char target[PATH_MAX], *nr;
            ssize_t k;
            if (++links > 40) { errno = ELOOP; goto fail; }
            if ((k = readlink(dest, target, sizeof target - 1)) < 0) goto fail;
            target[k] = 0;
            n -= l + 1; dest[n] = 0;
            if (target[0] == '/') { n = 0; dest[0] = 0; }
            nr = xmalloc(strlen(target) + strlen(p) + 2);
            strcpy(nr, target); strcat(nr, "/"); strcat(nr, p);
            free(rest); rest = nr; p = rest;
        } else if (!S_ISDIR(sb.st_mode) && !last) { errno = ENOTDIR; goto fail; }
    }
    if (!n) { dest[0] = '/'; dest[1] = 0; }
    free(rest);
    return dest;
fail:
    free(dest); free(rest);
    return NULL;
}

/* `to` as seen from the directory `from`, both canonical */
static char *relative_path(const char *from, const char *to)
{
    char *r = xmalloc(strlen(from) * 3 + strlen(to) + 8);
    const char *f = from, *t = to;
    size_t n = 0;
    for (;;) {
        const char *fe, *te;
        while (*f == '/') f++;
        while (*t == '/') t++;
        for (fe = f; *fe && *fe != '/'; fe++) ;
        for (te = t; *te && *te != '/'; te++) ;
        if (fe == f || te == t || fe - f != te - t || memcmp(f, t, fe - f)) break;
        f = fe; t = te;
    }
    for (;;) {
        while (*f == '/') f++;
        if (!*f) break;
        memcpy(r + n, "../", 3); n += 3;
        while (*f && *f != '/') f++;
    }
    while (*t == '/') t++;
    strcpy(r + n, t);
    n = strlen(r);
    if (n > 1 && r[n - 1] == '/') r[n - 1] = 0;
    if (!r[0]) strcpy(r, ".");
    return r;
}

/* @SECONDS, 2024-01-31, 2024-01-31 10:20[:30[.123]], now, today, yesterday, tomorrow, "3 days ago", "+2 hours".
 * a date is local time unless Z, UTC or +hh[:mm] follows it. 0 on success */
static int parse_date(const char *s, struct timespec *ts)
{
    struct timespec now;
    struct tm t;
    long y, mo, d, h = 0, mi = 0, sec = 0;
    long nsec = 0, off = 0;
    int utc = 0;
    const char *p = s;
    clock_gettime(0, &now);
    while (*p == ' ') p++;
    if (*p == '@') {
        char *end; long long v = strtoll(p + 1, &end, 10);
        if (end == p + 1) return -1;
        ts->tv_sec = v; ts->tv_nsec = 0;
        if (*end == '.') { long f = 0, digits = 0; end++; while (isdigit((unsigned char)*end)) { if (digits < 9) { f = f * 10 + *end - '0'; digits++; } end++; } while (digits++ < 9) f *= 10; ts->tv_nsec = f; }
        return *end ? -1 : 0;
    }
    ts->tv_sec = now.tv_sec; ts->tv_nsec = now.tv_nsec;
    if (!*p) return 0;
    if (isdigit((unsigned char)*p)) {
        char *end;
        y = strtol(p, &end, 10);
        if (end - p == 4 && *end == '-') {
            p = end + 1; mo = strtol(p, &end, 10);
            if (*end != '-' || end == p) return -1;
            p = end + 1; d = strtol(p, &end, 10);
            if (end == p) return -1;
            p = end;
            if (*p == ' ' || *p == 'T') {
                p++;
                h = strtol(p, &end, 10);
                if (*end != ':' || end == p) return -1;
                p = end + 1; mi = strtol(p, &end, 10);
                if (end == p) return -1;
                p = end;
                if (*p == ':') { p++; sec = strtol(p, &end, 10); if (end == p) return -1; p = end; }
                if (*p == '.' || *p == ',') { long f = 0, digits = 0; p++; while (isdigit((unsigned char)*p)) { if (digits < 9) { f = f * 10 + *p - '0'; digits++; } p++; } while (digits++ < 9) f *= 10; nsec = f; }
            }
            while (*p == ' ') p++;
            if (*p == 'Z') p++, utc = 1;
            else if (!strncasecmp(p, "UTC", 3) || !strncasecmp(p, "GMT", 3)) p += 3, utc = 1;
            else if ((*p == '+' || *p == '-') && isdigit((unsigned char)p[1]) && isdigit((unsigned char)p[2])) {
                off = ((p[1] - '0') * 10 + p[2] - '0') * 3600L;
                end = (char *)p + 3;
                if (*end == ':') end++;
                if (isdigit((unsigned char)end[0]) && isdigit((unsigned char)end[1])) off += ((end[0] - '0') * 10 + end[1] - '0') * 60, end += 2;
                if (*p == '-') off = -off;
                p = end; utc = 1;
            }
            while (*p == ' ') p++;
            if (*p) return -1;
            if (mo < 1 || mo > 12 || d < 1 || d > 31 || h > 24 || mi > 59 || sec > 61) return -1;
            memset(&t, 0, sizeof t);
            t.tm_year = y - 1900; t.tm_mon = mo - 1; t.tm_mday = d; t.tm_hour = h; t.tm_min = mi; t.tm_sec = sec;
            t.tm_isdst = -1;
            ts->tv_sec = utc ? timegm(&t) - off : mktime(&t); ts->tv_nsec = nsec;
            return 0;
        }
    }
    {
        char word[64];
        long total = 0;
        int sign = 1, any = 0;
        while (*p) {
            char *end;
            long n;
            int i = 0;
            while (*p == ' ') p++;
            if (!*p) break;
            if (*p == '+' || *p == '-' || isdigit((unsigned char)*p)) {
                sign = *p == '-' ? -1 : 1;
                if (*p == '+' || *p == '-') p++;
                n = strtol(p, &end, 10);
                if (end == p) return -1;
                p = end;
                while (*p == ' ') p++;
                while (isalpha((unsigned char)*p) && i < 63) word[i++] = tolower(*p++);
                word[i] = 0;
                if (!strncmp(word, "sec", 3) || !strcmp(word, "s")) total += sign * n;
                else if (!strncmp(word, "min", 3)) total += sign * n * 60;
                else if (!strncmp(word, "hour", 4) || !strcmp(word, "h")) total += sign * n * 3600;
                else if (!strncmp(word, "day", 3)) total += sign * n * 86400;
                else if (!strncmp(word, "week", 4)) total += sign * n * 7 * 86400;
                else return -1;
                any = 1;
                continue;
            }
            while (isalpha((unsigned char)*p) && i < 63) word[i++] = tolower(*p++);
            word[i] = 0;
            if (!word[0]) return -1;
            if (!strcmp(word, "now") || !strcmp(word, "today")) ;
            else if (!strcmp(word, "yesterday")) total -= 86400;
            else if (!strcmp(word, "tomorrow")) total += 86400;
            else if (!strcmp(word, "ago")) total = -total;
            else return -1;
            any = 1;
        }
        if (!any) return -1;
        ts->tv_sec += total;
        return 0;
    }
}

/* ---- walking trees ----
 * children first, then the directory, so chmod -R 000 works */

typedef int (*visit_fn)(const char *path, const struct stat *st, void *ctx);

static int walk(const char *path, int top, int follow_top, int follow_all, int recurse, visit_fn fn, void *ctx)
{
    struct stat st;
    int follow = top ? follow_top : follow_all, bad = 0;
    if ((follow ? stat(path, &st) : lstat(path, &st)) < 0) {
        perr("cannot access '%s'", path);
        return 1;
    }
    if (recurse && S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (!d) { perr("cannot read directory '%s'", path); bad = 1; }
        else {
            struct dirent *e;
            char **names = NULL; int n = 0, cap = 0, i;
            while ((e = readdir(d))) {
                if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
                if (n == cap) { cap = cap ? cap * 2 : 32; names = xrealloc(names, cap * sizeof *names); }
                names[n++] = xstrdup(e->d_name);
            }
            closedir(d);
            for (i = 0; i < n; i++) {
                size_t pl = strlen(path);
                char *child = xmalloc(pl + strlen(names[i]) + 2);
                memcpy(child, path, pl);
                if (pl && path[pl - 1] != '/') child[pl++] = '/';
                strcpy(child + pl, names[i]);
                bad |= walk(child, 0, follow_top, follow_all, recurse, fn, ctx);
                free(child); free(names[i]);
            }
            free(names);
        }
    }
    return bad | fn(path, &st, ctx);
}

/* ---- mkdir rmdir ---- */

static int t_mkdir(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "mode", 1, 'm' }, { "parents", 0, 'p' }, { "verbose", 0, 'v' }, { "context", 2, 'Z' }, { NULL, 0, 0 } };
    int c, parents = 0, verbose = 0, i, st = 0;
    struct change *change = NULL;
    mode_t um = current_umask(), mode = 0777;
    opts_reset();
    while ((c = getopts(argc, argv, "m:pvZ", lo)))
        switch (c) {
        case 'm': if (!(change = mode_compile(optarg))) die(1, "invalid mode '%s'", optarg); break;
        case 'p': parents = 1; break;
        case 'v': verbose = 1; break;
        default: break;
        }
    if (!nops) missing_operand();
    if (change) mode = mode_apply(0777 & ~um, 1, um, change);
    for (i = 0; i < nops; i++) {
        char *path = xstrdup(ops[i]), *p;
        struct stat sb;
        if (parents) {
            /* parents get the umask's mode plus u+wx so we can go on into them */
            for (p = path; *p == '/'; p++) ;
            for (; *p; p++) {
                if (*p != '/') continue;
                *p = 0;
                if (stat(path, &sb) < 0 && errno == ENOENT) {
                    if (mkdir(path, (0777 & ~um) | S_IWUSR | S_IXUSR) < 0) {
                        if (errno != EEXIST || stat(path, &sb) < 0 || !S_ISDIR(sb.st_mode)) { perr("cannot create directory '%s'", path); st = 1; goto next; }
                    } else if (verbose) printf("%s: created directory '%s'\n", prog, path);
                }
                *p = '/';
                while (p[1] == '/') p++;
            }
            if (stat(path, &sb) == 0 && S_ISDIR(sb.st_mode)) goto next;
        }
        if (change) umask(0);
        if (mkdir(path, change ? (mode & 0777) : 0777) < 0) {
            if (change) umask(um);
            if (parents && errno == EEXIST && stat(path, &sb) == 0 && S_ISDIR(sb.st_mode)) goto next; /* someone else made it meanwhile */
            perr("cannot create directory '%s'", path); st = 1; goto next;
        }
        if (change) {
            umask(um);
            if (mode & ~0777) chmod(path, mode);
        }
        if (verbose) printf("%s: created directory '%s'\n", prog, path);
next:
        free(path);
    }
    return finish_stdout() ? 1 : st;
}

static int t_rmdir(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "ignore-fail-on-non-empty", 0, 'I' }, { "parents", 0, 'p' }, { "verbose", 0, 'v' }, { NULL, 0, 0 } };
    int c, ignore = 0, parents = 0, verbose = 0, i, st = 0;
    opts_reset();
    while ((c = getopts(argc, argv, "pv", lo))) { if (c == 'I') ignore = 1; else if (c == 'p') parents = 1; else verbose = 1; }
    if (!nops) missing_operand();
    for (i = 0; i < nops; i++) {
        char *dir = xstrdup(ops[i]);
        int first = 1;
        for (;;) {
            char *slash;
            if (verbose) printf("%s: removing directory, '%s'\n", prog, dir);
            if (rmdir(dir) < 0) {
                if (ignore && (errno == ENOTEMPTY || errno == EEXIST)) break;
                if (first) perr("failed to remove '%s'", dir); else perr("failed to remove directory '%s'", dir);
                st = 1;
                break;
            }
            if (!parents) break;
            first = 0;
            slash = dir + strlen(dir);
            while (slash > dir && slash[-1] == '/') slash--;
            while (slash > dir && slash[-1] != '/') slash--;
            while (slash > dir && slash[-1] == '/') slash--;
            if (slash == dir) break;
            *slash = 0;
        }
        free(dir);
    }
    return finish_stdout() ? 1 : st;
}

/* ---- rm ---- */

struct rm_opts { int force, ask, recursive, dir, verbose; };

static int rm_confirm(const char *what, const char *path)
{
    char line[16];
    fflush(stdout);
    fprintf(stderr, "%s: remove %s '%s'? ", prog, what, path);
    if (!fgets(line, sizeof line, stdin)) return 0;
    return line[0] == 'y' || line[0] == 'Y';
}

static int rm_entry(int dfd, const char *name, const char *path, const struct rm_opts *o)
{
    struct stat st;
    if (fstatat(dfd, name, &st, AT_SYMLINK_NOFOLLOW) < 0) {
        if (o->force && errno == ENOENT) return 0;
        perr("cannot remove '%s'", path);
        return 1;
    }
    if (S_ISDIR(st.st_mode)) {
        if (!o->recursive) {
            if (!o->dir) { say("cannot remove '%s': Is a directory", path); return 1; }
            if (o->ask && !rm_confirm("directory", path)) return 0;
            if (unlinkat(dfd, name, AT_REMOVEDIR) < 0) { perr("cannot remove '%s'", path); return 1; }
            if (o->verbose) printf("removed directory '%s'\n", path);
            return 0;
        } else {
            int fd, bad = 0, n = 0, cap = 0, i;
            DIR *d;
            struct dirent *e;
            char **names = NULL;
            if (o->ask && !rm_confirm("directory", path)) return 0;
            fd = openat(dfd, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
            if (fd < 0 || !(d = fdopendir(fd))) { perr("cannot remove '%s'", path); if (fd >= 0) close(fd); return 1; }
            while ((e = readdir(d))) {
                if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
                if (n == cap) { cap = cap ? cap * 2 : 32; names = xrealloc(names, cap * sizeof *names); }
                names[n++] = xstrdup(e->d_name);
            }
            for (i = 0; i < n; i++) {
                size_t pl = strlen(path);
                char *child = xmalloc(pl + strlen(names[i]) + 2);
                memcpy(child, path, pl);
                if (pl && path[pl - 1] != '/') child[pl++] = '/';
                strcpy(child + pl, names[i]);
                bad |= rm_entry(dirfd(d), names[i], child, o);
                free(child); free(names[i]);
            }
            free(names);
            closedir(d);
            if (bad) return 1;
            if (unlinkat(dfd, name, AT_REMOVEDIR) < 0) { perr("cannot remove '%s'", path); return 1; }
            if (o->verbose) printf("removed directory '%s'\n", path);
            return 0;
        }
    }
    if (o->ask && !rm_confirm(S_ISLNK(st.st_mode) ? "symbolic link" : st.st_size ? "regular file" : "regular empty file", path))
        return 0;
    if (unlinkat(dfd, name, 0) < 0) { perr("cannot remove '%s'", path); return 1; }
    if (o->verbose) printf("removed '%s'\n", path);
    return 0;
}

static int t_rm(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "force", 0, 'f' }, { "interactive", 2, 'i' }, { "recursive", 0, 'r' }, { "dir", 0, 'd' }, { "verbose", 0, 'v' },
        { "preserve-root", 2, 'P' }, { "no-preserve-root", 0, 'N' }, { "one-file-system", 0, 'x' }, { NULL, 0, 0 } };
    struct rm_opts o = { 0, 0, 0, 0, 0 };
    int c, preserve_root = 1, i, st = 0;
    opts_reset();
    while ((c = getopts(argc, argv, "fiIrRdv", lo)))
        switch (c) {
        case 'f': o.force = 1; o.ask = 0; break;
        case 'i': o.ask = !(optarg && (!strcmp(optarg, "never") || !strcmp(optarg, "no") || !strcmp(optarg, "none"))); o.force = 0; break;
        case 'I': break;
        case 'r': case 'R': o.recursive = 1; break;
        case 'd': o.dir = 1; break;
        case 'v': o.verbose = 1; break;
        case 'P': preserve_root = 1; break;
        case 'N': preserve_root = 0; break;
        default: break;
        }
    if (!nops) { if (o.force) return 0; missing_operand(); }
    for (i = 0; i < nops; i++) {
        const char *path = ops[i], *b = base_of(path);
        /* the root check comes before anything is touched */
        if (o.recursive && preserve_root) {
            struct stat a, r;
            if (stat(path, &a) == 0 && stat("/", &r) == 0 && a.st_dev == r.st_dev && a.st_ino == r.st_ino) {
                say("it is dangerous to operate recursively on '%s'", path);
                say("use --no-preserve-root to override this failsafe");
                st = 1; continue;
            }
        }
        if (o.recursive && (!strcmp(b, ".") || !strcmp(b, ".."))) {
            say("refusing to remove '.' or '..' directory: skipping '%s'", path);
            st = 1; continue;
        }
        st |= rm_entry(AT_FDCWD, path, path, &o);
    }
    return finish_stdout() ? 1 : st;
}

/* ---- chmod chown chgrp ---- */

struct chmod_ctx { const struct change *change; int verbose, changes_only, quiet; mode_t um; };

static int chmod_visit(const char *path, const struct stat *st, void *v)
{
    struct chmod_ctx *x = v;
    mode_t old = st->st_mode & MODE_BITS, new;
    char a[10], b[10];
    if (S_ISLNK(st->st_mode)) return 0;
    new = mode_apply(st->st_mode, S_ISDIR(st->st_mode), x->um, x->change) & MODE_BITS;
    if (chmod(path, new) < 0) {
        if (!x->quiet) perr("changing permissions of '%s'", path);
        return 1;
    }
    if (x->verbose || x->changes_only) {
        mode_string(old, a); mode_string(new, b);
        if (new != old) printf("mode of '%s' changed from %04o (%s) to %04o (%s)\n", path, old, a, new, b);
        else if (x->verbose) printf("mode of '%s' retained as %04o (%s)\n", path, old, a);
    }
    return 0;
}

static int t_chmod(int argc, char **argv)
{
    struct chmod_ctx x = { NULL, 0, 0, 0, 0 };
    char *modestr = NULL, *reference = NULL;
    char **files = xmalloc((argc + 1) * sizeof *files);
    int nfiles = 0, i, recurse = 0, st = 0, ends = 0;
    /* an argument starting with - that isn't an option is the mode: chmod -w f */
    for (i = 1; i < argc; i++) {
        char *a = argv[i];
        if (ends || a[0] != '-' || !a[1]) {
            if (!modestr && !reference) modestr = a; else files[nfiles++] = a;
            continue;
        }
        if (!strcmp(a, "--")) { ends = 1; continue; }
        if (a[1] == '-') {
            if (!strcmp(a, "--recursive")) recurse = 1;
            else if (!strcmp(a, "--verbose")) x.verbose = 1;
            else if (!strcmp(a, "--changes")) x.changes_only = 1;
            else if (!strcmp(a, "--silent") || !strcmp(a, "--quiet")) x.quiet = 1;
            else if (!strncmp(a, "--reference=", 12)) reference = a + 12;
            else if (!strcmp(a, "--reference") && i + 1 < argc) reference = argv[++i];
            else if (!strcmp(a, "--no-preserve-root") || !strcmp(a, "--preserve-root")) ;
            else if (!strcmp(a, "--help")) { print_usage(); return 0; }
            else if (!strcmp(a, "--version")) { printf("chmod (rifle) " VERSION "\n"); return 0; }
            else { say("unrecognized option '%s'", a); usage_error(); }
            continue;
        }
        if (strchr("Rcfv", a[1])) {
            int j;
            for (j = 1; a[j]; j++) {
                if (a[j] == 'R') recurse = 1; else if (a[j] == 'c') x.changes_only = 1;
                else if (a[j] == 'f') x.quiet = 1; else if (a[j] == 'v') x.verbose = 1;
                else { say("invalid option -- '%c'", a[j]); usage_error(); }
            }
            continue;
        }
        if (!modestr && !reference) modestr = a; else files[nfiles++] = a;   /* -w, -x, -rw: it's the mode */
    }
    if (reference) {
        struct stat rs; struct change *list;
        if (stat(reference, &rs) < 0) die(1, "failed to get attributes of '%s': %s", reference, strerror(errno));
        list = xmalloc(2 * sizeof *list);
        list[0].op = '='; list[0].flag = MODE_ORDINARY; list[0].affected = MODE_BITS; list[0].value = rs.st_mode & MODE_BITS;
        list[0].mentioned = MODE_BITS; list[1].op = 0;
        x.change = list;
        if (modestr) files[nfiles++] = modestr;
    } else {
        if (!modestr) missing_operand();
        if (!(x.change = mode_compile(modestr))) { say("invalid mode: '%s'", modestr); usage_error(); }
    }
    if (!nfiles) { if (reference) missing_operand(); say("missing operand after '%s'", modestr); usage_error(); }
    x.um = current_umask();
    for (i = 0; i < nfiles; i++) st |= walk(files[i], 1, 1, 0, recurse, chmod_visit, &x);
    return finish_stdout() ? 1 : st;
}

struct chown_ctx {
    int have_u, have_g, verbose, changes_only, quiet, deref;
    uid_t u; gid_t g;
    int from_u, from_g; uid_t fu; gid_t fg;
};

static int chown_visit(const char *path, const struct stat *st, void *v)
{
    struct chown_ctx *x = v;
    uid_t nu = x->have_u ? x->u : st->st_uid;
    gid_t ng = x->have_g ? x->g : st->st_gid;
    int ch;
    if (x->from_u && st->st_uid != x->fu) return 0;
    if (x->from_g && st->st_gid != x->fg) return 0;
    if ((S_ISLNK(st->st_mode) ? lchown(path, x->have_u ? x->u : (uid_t)-1, x->have_g ? x->g : (gid_t)-1)
                              : chown(path, x->have_u ? x->u : (uid_t)-1, x->have_g ? x->g : (gid_t)-1)) < 0) {
        if (!x->quiet) perr("changing ownership of '%s'", path);
        return 1;
    }
    ch = nu != st->st_uid || ng != st->st_gid;
    if (x->verbose || (x->changes_only && ch)) {
        char old[100], new[100];
        const char *what = x->have_u ? "ownership" : "group";
        if (x->have_u && x->have_g) {
            snprintf(old, sizeof old, "%s:%s", user_name(st->st_uid), group_name(st->st_gid));
            snprintf(new, sizeof new, "%s:%s", user_name(nu), group_name(ng));
        } else if (x->have_u) {
            snprintf(old, sizeof old, "%s", user_name(st->st_uid)); snprintf(new, sizeof new, "%s", user_name(nu));
        } else {
            snprintf(old, sizeof old, "%s", group_name(st->st_gid)); snprintf(new, sizeof new, "%s", group_name(ng));
        }
        if (ch) printf("changed %s of '%s' from %s to %s\n", what, path, old, new);
        else printf("%s of '%s' retained as %s\n", what, path, new);
    }
    return 0;
}

/* "user", "user:group", "user:", ":group", or numbers. returns -1 after saying what was wrong */
static int parse_owner(const char *spec, struct chown_ctx *x, int group_only)
{
    char *s = xstrdup(spec), *colon = group_only ? NULL : strchr(s, ':'), *g = NULL, *u = s;
    if (group_only) g = s, u = NULL;
    else if (!colon && strchr(s, '.') && lookup_user(s, &x->u) < 0) colon = strchr(s, '.');
    if (colon) { *colon = 0; g = colon + 1; }
    if (u && *u) {
        if (lookup_user(u, &x->u) < 0) { say("invalid user: '%s'", spec); return -1; }
        x->have_u = 1;
    }
    if (g && *g) {
        if (lookup_group(g, &x->g) < 0) { say("invalid group: '%s'", spec); return -1; }
        x->have_g = 1;
    } else if (colon && x->have_u) {
        struct passwd *p = getpwuid(x->u);
        if (!p) { say("invalid spec: '%s'", spec); return -1; }
        x->g = p->pw_gid; x->have_g = 1;
    }
    free(s);
    return 0;
}

static int t_chown(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "recursive", 0, 'R' }, { "verbose", 0, 'v' }, { "changes", 0, 'c' }, { "silent", 0, 'f' }, { "quiet", 0, 'f' },
        { "no-dereference", 0, 'h' }, { "dereference", 0, 'D' }, { "from", 1, 'F' }, { "reference", 1, 'r' },
        { "preserve-root", 0, 'p' }, { "no-preserve-root", 0, 'n' }, { NULL, 0, 0 } };
    struct chown_ctx x; int c, recurse = 0, follow_top = 0, follow_all = 0, deref = -1, i, st = 0, isgrp = !strcmp(prog, "chgrp");
    const char *reference = NULL, *from = NULL;
    memset(&x, 0, sizeof x);
    opts_reset();
    while ((c = getopts(argc, argv, "RvcfhHLP", lo)))
        switch (c) {
        case 'R': recurse = 1; break;
        case 'v': x.verbose = 1; break;
        case 'c': x.changes_only = 1; break;
        case 'f': x.quiet = 1; break;
        case 'h': deref = 0; break;
        case 'D': deref = 1; break;
        case 'H': follow_top = 1; break;
        case 'L': follow_all = follow_top = 1; break;
        case 'P': follow_top = follow_all = 0; break;
        case 'F': from = optarg; break;
        case 'r': reference = optarg; break;
        default: break;
        }
    if (!nops) missing_operand();
    if (reference) {
        struct stat rs;
        if (stat(reference, &rs) < 0) die(1, "failed to get attributes of '%s': %s", reference, strerror(errno));
        if (!isgrp) { x.u = rs.st_uid; x.have_u = 1; }
        x.g = rs.st_gid; x.have_g = 1;
    } else {
        if (nops < 2) { say("missing operand after '%s'", ops[0]); usage_error(); }
        if (parse_owner(ops[0], &x, isgrp) < 0) return 1;
        ops++; nops--;
    }
    if (from) {
        struct chown_ctx f; memset(&f, 0, sizeof f);
        if (parse_owner(from, &f, 0) < 0) return 1;
        x.from_u = f.have_u; x.fu = f.u; x.from_g = f.have_g; x.fg = f.g;
    }
    if (!nops) missing_operand();
    if (!recurse) { follow_top = deref != 0; follow_all = 0; }
    else if (deref == 0) follow_top = follow_all = 0;
    for (i = 0; i < nops; i++) st |= walk(ops[i], 1, follow_top, follow_all, recurse, chown_visit, &x);
    return finish_stdout() ? 1 : st;
}

/* ---- mkfifo mknod ---- */

static int t_mkfifo(int argc, char **argv)
{
    static const struct opt lo[] = { { "mode", 1, 'm' }, { "context", 2, 'Z' }, { NULL, 0, 0 } };
    int c, i, st = 0;
    struct change *change = NULL;
    mode_t um = current_umask(), mode = 0666;
    opts_reset();
    while ((c = getopts(argc, argv, "m:Z", lo)))
        if (c == 'm' && !(change = mode_compile(optarg))) die(1, "invalid mode '%s'", optarg);
    if (!nops) missing_operand();
    if (change) mode = mode_apply(0666 & ~um, 0, um, change);
    for (i = 0; i < nops; i++) {
        if (change) umask(0);
        if (mkfifo(ops[i], mode) < 0) { perr("cannot create fifo '%s'", ops[i]); st = 1; }
        if (change) umask(um);
    }
    return st;
}

static int t_mknod(int argc, char **argv)
{
    static const struct opt lo[] = { { "mode", 1, 'm' }, { "context", 2, 'Z' }, { NULL, 0, 0 } };
    int c;
    struct change *change = NULL;
    mode_t um = current_umask(), mode = 0666, type;
    dev_t dev = 0;
    opts_reset();
    while ((c = getopts(argc, argv, "m:Z", lo)))
        if (c == 'm' && !(change = mode_compile(optarg))) die(1, "invalid mode '%s'", optarg);
    if (nops < 1) missing_operand();
    if (nops < 2) { say("missing operand after '%s'", ops[0]); usage_error(); }
    if (change) mode = mode_apply(0666 & ~um, 0, um, change);
    if (strlen(ops[1]) != 1 || !strchr("pbcu", ops[1][0])) { say("invalid device type '%s'", ops[1]); usage_error(); }
    if (ops[1][0] == 'p') {
        if (nops > 2) { say("Fifos do not have major and minor device numbers."); usage_error(); }
        type = S_IFIFO;
    } else {
        unsigned long ma, mi;
        if (nops < 4) { say("Special files require major and minor device numbers."); usage_error(); }
        if (nops > 4) extra_operand(ops[4]);
        if (!parse_ulong(ops[2], &ma)) die(1, "invalid major device number '%s'", ops[2]);
        if (!parse_ulong(ops[3], &mi)) die(1, "invalid minor device number '%s'", ops[3]);
        dev = makedev(ma, mi);
        type = ops[1][0] == 'b' ? S_IFBLK : S_IFCHR;
    }
    if (change) umask(0);
    c = mknod(ops[0], type | (mode & 07777), dev);
    if (change) umask(um);
    if (c < 0) { perr("'%s'", ops[0]); return 1; }
    return 0;
}

/* ---- touch ---- */

/* [[CC]YY]MMDDhhmm[.ss] */
static int parse_stamp(const char *s, struct timespec *ts)
{
    char buf[32];
    size_t n, i;
    long cc = 0, yy, mo, d, h, mi, sec = 0;
    struct tm t;
    const char *dot = strchr(s, '.');
    n = dot ? (size_t)(dot - s) : strlen(s);
    if (n != 8 && n != 10 && n != 12) return -1;
    for (i = 0; i < n; i++) if (!isdigit((unsigned char)s[i])) return -1;
    memcpy(buf, s, n); buf[n] = 0;
    if (dot) { if (strlen(dot) != 3 || !isdigit((unsigned char)dot[1]) || !isdigit((unsigned char)dot[2])) return -1; sec = (dot[1] - '0') * 10 + dot[2] - '0'; }
#define TWO(p) ((p)[0] - '0') * 10 + (p)[1] - '0'
    {
        const char *p = buf;
        long year;
        if (n == 12) { cc = TWO(p); p += 2; yy = TWO(p); p += 2; year = cc * 100 + yy; }
        else if (n == 10) { yy = TWO(p); p += 2; year = yy < 69 ? 2000 + yy : 1900 + yy; }
        else { clock_gettime(0, ts); { time_t now = ts->tv_sec; year = localtime(&now)->tm_year + 1900; } }
        mo = TWO(p); p += 2; d = TWO(p); p += 2; h = TWO(p); p += 2; mi = TWO(p);
        if (mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || sec > 61) return -1;
        memset(&t, 0, sizeof t);
        t.tm_year = year - 1900; t.tm_mon = mo - 1; t.tm_mday = d; t.tm_hour = h; t.tm_min = mi; t.tm_sec = sec;
    }
    t.tm_isdst = -1;
    ts->tv_sec = mktime(&t); ts->tv_nsec = 0;
    return 0;
}

static int t_touch(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "no-create", 0, 'c' }, { "date", 1, 'd' }, { "no-dereference", 0, 'h' }, { "reference", 1, 'r' }, { "time", 1, 'T' }, { NULL, 0, 0 } };
    int c, a_only = 0, m_only = 0, nocreate = 0, nofollow = 0, i, st = 0;
    const char *datestr = NULL, *stamp = NULL, *ref = NULL;
    struct timespec ts[2];
    opts_reset();
    while ((c = getopts(argc, argv, "acd:fhmr:t:", lo)))
        switch (c) {
        case 'a': a_only = 1; break;
        case 'm': m_only = 1; break;
        case 'c': nocreate = 1; break;
        case 'd': datestr = optarg; break;
        case 'h': nofollow = 1; break;
        case 'r': ref = optarg; break;
        case 't': stamp = optarg; break;
        case 'T':
            if (!strcmp(optarg, "atime") || !strcmp(optarg, "access") || !strcmp(optarg, "use")) a_only = 1;
            else if (!strcmp(optarg, "mtime") || !strcmp(optarg, "modify")) m_only = 1;
            else die(1, "invalid argument '%s' for '--time'", optarg);
            break;
        }
    if (!nops) { say("missing file operand"); usage_error(); }
    ts[0].tv_sec = ts[1].tv_sec = 0; ts[0].tv_nsec = ts[1].tv_nsec = UTIME_NOW;
    if (ref) {
        struct stat rs;
        if ((nofollow ? lstat(ref, &rs) : stat(ref, &rs)) < 0) die(1, "failed to get attributes of '%s': %s", ref, strerror(errno));
        ts[0].tv_sec = rs.st_atime; ts[0].tv_nsec = rs.st_atime_nsec;
        ts[1].tv_sec = rs.st_mtime; ts[1].tv_nsec = rs.st_mtime_nsec;
    }
    if (datestr) {
        struct timespec when;
        if (parse_date(datestr, &when) < 0) die(1, "invalid date format '%s'", datestr);
        ts[0] = ts[1] = when;
    }
    if (stamp) {
        struct timespec when;
        if (parse_stamp(stamp, &when) < 0) die(1, "invalid date format '%s'", stamp);
        ts[0] = ts[1] = when;
    }
    if (a_only && !m_only) ts[1].tv_nsec = UTIME_OMIT;
    if (m_only && !a_only) ts[0].tv_nsec = UTIME_OMIT;
    for (i = 0; i < nops; i++) {
        int flags = nofollow ? AT_SYMLINK_NOFOLLOW : 0, r;
        if (!strcmp(ops[i], "-")) { r = utimensat(1, NULL, ts, 0); if (r < 0) { perr("setting times of standard output"); st = 1; } continue; }
        r = utimensat(AT_FDCWD, ops[i], ts, flags);
        if (r < 0 && errno == ENOENT && !nocreate) {
            int fd = open(ops[i], O_WRONLY | O_CREAT | O_NOCTTY | O_NONBLOCK, 0666);
            if (fd >= 0) { close(fd); r = utimensat(AT_FDCWD, ops[i], ts, flags); }
        }
        if (r < 0 && !(nocreate && errno == ENOENT)) { perr("cannot touch '%s'", ops[i]); st = 1; }
    }
    return st;
}

/* ---- ln ---- */

static int t_ln(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "symbolic", 0, 's' }, { "force", 0, 'f' }, { "no-dereference", 0, 'n' }, { "verbose", 0, 'v' }, { "relative", 0, 'r' },
        { "no-target-directory", 0, 'T' }, { "target-directory", 1, 't' }, { "interactive", 0, 'i' }, { "logical", 0, 'L' },
        { "physical", 0, 'P' }, { NULL, 0, 0 } };
    int c, sym = 0, force = 0, nofollow = 0, verbose = 0, rel = 0, notdir = 0, ask = 0, i, st = 0, ntargets;
    const char *tdir = NULL;
    char **targets;
    struct stat sb;
    opts_reset();
    while ((c = getopts(argc, argv, "sfnvrTt:iLPdF", lo)))
        switch (c) {
        case 's': sym = 1; break; case 'f': force = 1; ask = 0; break; case 'n': nofollow = 1; break;
        case 'v': verbose = 1; break; case 'r': rel = 1; break; case 'T': notdir = 1; break;
        case 't': tdir = optarg; break; case 'i': ask = 1; force = 0; break;
        default: break;
        }
    if (!nops) missing_operand();
    if (tdir && notdir) { say("cannot combine --target-directory and --no-target-directory"); usage_error(); }
    if (tdir) { targets = ops; ntargets = nops; }
    else if (notdir) {
        if (nops < 2) { say("missing destination file operand after '%s'", ops[0]); usage_error(); }
        if (nops > 2) extra_operand(ops[2]);
        targets = ops; ntargets = 1; tdir = NULL;
    } else if (nops == 1) { targets = ops; ntargets = 1; tdir = "."; }
    else {
        const char *last = ops[nops - 1];
        int isdir = (nofollow ? lstat(last, &sb) : stat(last, &sb)) == 0 && S_ISDIR(sb.st_mode);
        if (isdir) { tdir = last; targets = ops; ntargets = nops - 1; }
        else if (nops == 2) { targets = ops; ntargets = 1; }
        else { say("target '%s' is not a directory", last); usage_error(); }
    }
    for (i = 0; i < ntargets; i++) {
        const char *src = targets[i];
        char *dest, *tmp = NULL;
        if (tdir) {
            char *b;
            tmp = xstrdup(src);
            { size_t n = strlen(tmp); while (n > 1 && tmp[n - 1] == '/') tmp[--n] = 0; }
            b = strrchr(tmp, '/'); b = b && b[1] ? b + 1 : tmp;
            dest = xmalloc(strlen(tdir) + strlen(b) + 2);
            sprintf(dest, "%s%s%s", tdir, tdir[strlen(tdir) - 1] == '/' ? "" : "/", b);
        } else dest = xstrdup(targets[ntargets]);
        if (!sym) {
            struct stat a, b;
            if (stat(src, &a) < 0 && lstat(src, &a) < 0) { perr("failed to access '%s'", src); st = 1; goto next; }
            if (lstat(dest, &b) == 0 && a.st_dev == b.st_dev && a.st_ino == b.st_ino && !S_ISLNK(b.st_mode) && !S_ISLNK(a.st_mode)) {
                say("'%s' and '%s' are the same file", src, dest); st = 1; goto next;
            }
        }
        if (ask && lstat(dest, &sb) == 0) {
            char line[8];
            fprintf(stderr, "%s: replace '%s'? ", prog, dest);
            if (!fgets(line, sizeof line, stdin) || (line[0] != 'y' && line[0] != 'Y')) goto next;
            force = 1;
        }
        {
            const char *text = src;
            char *relp = NULL;
            if (sym && rel) {
                char *dd = xstrdup(dest), *s2, *d2, *dir;
                char *sl = strrchr(dd, '/');
                if (sl) { if (sl == dd) dd[1] = 0; else *sl = 0; } else strcpy(dd, ".");
                s2 = canonicalize(src, CAN_MISSING, 0); d2 = canonicalize(dd, CAN_MISSING, 0);
                if (s2 && d2) { dir = relative_path(d2, s2); relp = dir; text = relp; }
                free(s2); free(d2); free(dd);
            }
            for (;;) {
                int r = sym ? symlink(text, dest) : link(src, dest);
                if (r == 0) {
                    if (verbose) printf("'%s' %s '%s'\n", dest, sym ? "->" : "=>", text);
                    break;
                }
                if (errno == EEXIST && force && unlink(dest) == 0) continue;
                if (sym) perr("failed to create symbolic link '%s'", dest);
                else perr("failed to create hard link '%s' => '%s'", dest, src);
                st = 1;
                break;
            }
            free(relp);
        }
next:
        free(dest); free(tmp);
    }
    return finish_stdout() ? 1 : st;
}

/* ---- cp mv ---- */

/* where each operand goes: into a directory (*tdir) or onto one name (the last operand) */
static int plan_dest(const char *tdir_opt, int notdir, int follow, const char **tdir, char ***srcs, int *nsrcs)
{
    struct stat sb;
    *tdir = tdir_opt;
    *srcs = ops; *nsrcs = nops;
    if (!nops) missing_operand();
    if (tdir_opt && notdir) { say("cannot combine --target-directory and --no-target-directory"); usage_error(); }
    if (tdir_opt) return 0;
    if (nops == 1) { say("missing destination file operand after '%s'", ops[0]); usage_error(); }
    if (notdir) {
        if (nops > 2) extra_operand(ops[2]);
        *nsrcs = 1;
        return 0;
    }
    *nsrcs = nops - 1;
    if ((follow ? stat(ops[nops - 1], &sb) : lstat(ops[nops - 1], &sb)) == 0 && S_ISDIR(sb.st_mode)) *tdir = ops[nops - 1];
    else if (nops > 2) { say("target '%s' is not a directory", ops[nops - 1]); usage_error(); }
    return 0;
}

static char *dest_in(const char *dir, const char *src)
{
    char *t = xstrdup(src), *b, *d;
    size_t n = strlen(t);
    while (n > 1 && t[n - 1] == '/') t[--n] = 0;
    b = strrchr(t, '/'); b = b && b[1] ? b + 1 : t;
    d = xmalloc(strlen(dir) + strlen(b) + 2);
    sprintf(d, "%s%s%s", dir, dir[strlen(dir) - 1] == '/' ? "" : "/", b);
    free(t);
    return d;
}

static int yes_answer(void)
{
    char line[16];
    return fgets(line, sizeof line, stdin) && (line[0] == 'y' || line[0] == 'Y');
}

struct cp {
    int rec, force, ask, keep, verbose, preserve, follow_top, follow_all, hard, sym, update;
    mode_t um;
    dev_t top_dev; ino_t top_ino;           /* the destination directory we are filling */
    const char *top_src, *top_dest;
};

static int cp_data(int in, int out)
{
    char buf[65536];
    ssize_t n;
    while ((n = read(in, buf, sizeof buf)) > 0)
        if (write_all(out, buf, n) < 0) return -1;
    return n < 0 ? -1 : 0;
}

static void cp_keep(const struct cp *o, const char *dest, const struct stat *st, int fd)
{
    struct timespec t[2];
    if (!o->preserve) return;
    if (fd >= 0) { if (fchown(fd, st->st_uid, st->st_gid) < 0) fchown(fd, -1, st->st_gid); }
    else if (lchown(dest, st->st_uid, st->st_gid) < 0) lchown(dest, -1, st->st_gid);
    if (!S_ISLNK(st->st_mode)) {
        if (fd >= 0) fchmod(fd, st->st_mode & 07777); else chmod(dest, st->st_mode & 07777);
    }
    t[0].tv_sec = st->st_atime; t[0].tv_nsec = st->st_atime_nsec;
    t[1].tv_sec = st->st_mtime; t[1].tv_nsec = st->st_mtime_nsec;
    utimensat(AT_FDCWD, dest, t, S_ISLNK(st->st_mode) ? AT_SYMLINK_NOFOLLOW : 0);
}

static int cp_one(struct cp *o, const char *src, const char *dest, int top)
{
    struct stat st, ds;
    int follow = top ? o->follow_top : o->follow_all, have;
    if ((follow ? stat(src, &st) : lstat(src, &st)) < 0) { perr("cannot stat '%s'", src); return 1; }
    have = lstat(dest, &ds) == 0;
    if (have && !S_ISDIR(st.st_mode) && !S_ISLNK(st.st_mode) && !o->hard) {
        struct stat dd;
        if (stat(dest, &dd) == 0 && dd.st_dev == st.st_dev && dd.st_ino == st.st_ino) {
            say("'%s' and '%s' are the same file", src, dest);
            return 1;
        }
    }
    if (S_ISDIR(st.st_mode)) {
        mode_t m;
        int bad = 0, n = 0, cap = 0, i;
        DIR *d;
        struct dirent *e;
        char **names = NULL;
        if (!o->rec) { say("-r not specified; omitting directory '%s'", src); return 1; }
        if (o->top_ino && st.st_dev == o->top_dev && st.st_ino == o->top_ino) {
            say("cannot copy a directory, '%s', into itself, '%s'", o->top_src, o->top_dest);
            return 1;
        }
        if (have && !S_ISDIR(ds.st_mode)) { say("cannot overwrite non-directory '%s' with directory '%s'", dest, src); return 1; }
        m = o->preserve ? st.st_mode & 07777 : st.st_mode & ~o->um & 0777;
        if (!have) {
            if (mkdir(dest, m | S_IRWXU) < 0) { perr("cannot create directory '%s'", dest); return 1; }
            if (o->verbose) printf("'%s' -> '%s'\n", src, dest);
        }
        if (top) {
            struct stat t;
            if (stat(dest, &t) == 0) { o->top_dev = t.st_dev; o->top_ino = t.st_ino; o->top_src = src; o->top_dest = dest; }
        }
        d = opendir(src);
        if (!d) { perr("cannot access '%s'", src); return 1; }
        while ((e = readdir(d))) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            if (n == cap) { cap = cap ? cap * 2 : 32; names = xrealloc(names, cap * sizeof *names); }
            names[n++] = xstrdup(e->d_name);
        }
        closedir(d);
        for (i = 0; i < n; i++) {
            char *cs = xmalloc(strlen(src) + strlen(names[i]) + 2), *cd = xmalloc(strlen(dest) + strlen(names[i]) + 2);
            sprintf(cs, "%s%s%s", src, src[strlen(src) - 1] == '/' ? "" : "/", names[i]);
            sprintf(cd, "%s%s%s", dest, dest[strlen(dest) - 1] == '/' ? "" : "/", names[i]);
            bad |= cp_one(o, cs, cd, 0);
            free(cs); free(cd); free(names[i]);
        }
        free(names);
        if (!have) chmod(dest, m);
        cp_keep(o, dest, &st, -1);
        return bad;
    }
    if (have && S_ISDIR(ds.st_mode)) { say("cannot overwrite directory '%s' with non-directory", dest); return 1; }
    if (have) {
        if (o->update) {
            struct stat dd;
            if (stat(dest, &dd) == 0 && (dd.st_mtime > st.st_mtime || (dd.st_mtime == st.st_mtime && dd.st_mtime_nsec >= st.st_mtime_nsec))) return 0;
        }
        if (o->keep) return 0;
        if (o->ask) {
            fflush(stdout);
            fprintf(stderr, "%s: overwrite '%s'? ", prog, dest);
            if (!yes_answer()) return 0;
        }
    }
    if (o->hard || o->sym) {
        int r;
        if (have && (unlink(dest) < 0 && errno != ENOENT)) { perr("cannot remove '%s'", dest); return 1; }
        r = o->sym ? symlink(src, dest) : link(src, dest);
        if (r < 0) { perr("cannot create %s link '%s'", o->sym ? "symbolic" : "hard", dest); return 1; }
        if (o->verbose) printf("'%s' -> '%s'\n", src, dest);
        return 0;
    }
    if (S_ISLNK(st.st_mode)) {
        char tgt[PATH_MAX];
        ssize_t n = readlink(src, tgt, sizeof tgt - 1);
        if (n < 0) { perr("cannot read symbolic link '%s'", src); return 1; }
        tgt[n] = 0;
        if (have) unlink(dest);
        if (symlink(tgt, dest) < 0) { perr("cannot create symbolic link '%s'", dest); return 1; }
        if (o->verbose) printf("'%s' -> '%s'\n", src, dest);
        cp_keep(o, dest, &st, -1);
        return 0;
    }
    if (S_ISFIFO(st.st_mode) && o->rec) {
        if (have) unlink(dest);
        if (mkfifo(dest, st.st_mode & 0777 & ~o->um) < 0) { perr("cannot create fifo '%s'", dest); return 1; }
        if (o->verbose) printf("'%s' -> '%s'\n", src, dest);
        cp_keep(o, dest, &st, -1);
        return 0;
    }
    if ((S_ISCHR(st.st_mode) || S_ISBLK(st.st_mode)) && o->rec) {
        if (have) unlink(dest);
        if (mknod(dest, st.st_mode, st.st_rdev) < 0) { perr("cannot create special file '%s'", dest); return 1; }
        if (o->verbose) printf("'%s' -> '%s'\n", src, dest);
        cp_keep(o, dest, &st, -1);
        return 0;
    }
    {
        int in = open(src, O_RDONLY), out;
        mode_t m = o->preserve ? st.st_mode & 07777 : st.st_mode & ~o->um & 0777;
        if (in < 0) { perr("cannot open '%s' for reading", src); return 1; }
        out = open(dest, O_WRONLY | O_CREAT | (have ? O_TRUNC : O_EXCL), m);
        if (out < 0 && have && o->force) { unlink(dest); out = open(dest, O_WRONLY | O_CREAT | O_EXCL, m); }
        if (out < 0) { perr("cannot create regular file '%s'", dest); close(in); return 1; }
        if (o->verbose) printf("'%s' -> '%s'\n", src, dest);
        if (cp_data(in, out) < 0) { perr("error copying '%s'", src); close(in); close(out); return 1; }
        cp_keep(o, dest, &st, out);
        close(in);
        if (close(out) < 0) { perr("failed to close '%s'", dest); return 1; }
    }
    return 0;
}

static int t_cp(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "recursive", 0, 'R' }, { "archive", 0, 'a' }, { "force", 0, 'f' }, { "interactive", 0, 'i' }, { "no-clobber", 0, 'n' },
        { "verbose", 0, 'v' }, { "preserve", 2, 'p' }, { "no-dereference", 0, 'P' }, { "dereference", 0, 'L' },
        { "link", 0, 'l' }, { "symbolic-link", 0, 's' }, { "update", 0, 'u' }, { "no-target-directory", 0, 'T' },
        { "target-directory", 1, 't' }, { NULL, 0, 0 } };
    struct cp o = { 0 };
    int c, notdir = 0, bad = 0, i, nsrc, h = 0, l = 0, p = 0;
    const char *tdir = NULL;
    char **srcs;
    opts_reset();
    while ((c = getopts(argc, argv, "rRafinvpPLHlsuTt:d", lo)))
        switch (c) {
        case 'r': case 'R': o.rec = 1; break;
        case 'a': o.rec = 1; o.preserve = 1; p = 1; break;
        case 'f': o.force = 1; o.ask = 0; break;
        case 'i': o.ask = 1; o.keep = 0; break;
        case 'n': o.keep = 1; o.ask = 0; break;
        case 'v': o.verbose = 1; break;
        case 'p': o.preserve = 1; break;
        case 'P': p = 1; l = 0; h = 0; break;
        case 'L': l = 1; p = 0; h = 0; break;
        case 'H': h = 1; l = 0; p = 0; break;
        case 'd': p = 1; l = 0; h = 0; break;
        case 'l': o.hard = 1; break;
        case 's': o.sym = 1; break;
        case 'u': o.update = 1; break;
        case 'T': notdir = 1; break;
        case 't': tdir = optarg; break;
        default: break;
        }
    o.um = current_umask();
    o.follow_all = l || (!o.rec && !p);
    o.follow_top = l || h || o.follow_all;
    plan_dest(tdir, notdir, 1, &tdir, &srcs, &nsrc);
    for (i = 0; i < nsrc; i++) {
        char *dest = tdir ? dest_in(tdir, srcs[i]) : xstrdup(ops[nops - 1]);
        o.top_ino = 0;
        bad |= cp_one(&o, srcs[i], dest, 1);
        free(dest);
    }
    return finish_stdout() ? 1 : bad;
}

static int t_mv(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "force", 0, 'f' }, { "interactive", 0, 'i' }, { "no-clobber", 0, 'n' }, { "verbose", 0, 'v' },
        { "update", 0, 'u' }, { "no-target-directory", 0, 'T' }, { "target-directory", 1, 't' }, { NULL, 0, 0 } };
    int c, notdir = 0, bad = 0, i, nsrc, force = 0, ask = 0, keep = 0, verbose = 0, update = 0;
    const char *tdir = NULL;
    char **srcs;
    opts_reset();
    while ((c = getopts(argc, argv, "finvuTt:", lo)))
        switch (c) {
        case 'f': force = 1; ask = 0; keep = 0; break;
        case 'i': ask = 1; force = 0; keep = 0; break;
        case 'n': keep = 1; ask = 0; force = 0; break;
        case 'v': verbose = 1; break;
        case 'u': update = 1; break;
        case 'T': notdir = 1; break;
        case 't': tdir = optarg; break;
        default: break;
        }
    plan_dest(tdir, notdir, 1, &tdir, &srcs, &nsrc);
    for (i = 0; i < nsrc; i++) {
        const char *src = srcs[i];
        char *dest = tdir ? dest_in(tdir, src) : xstrdup(ops[nops - 1]);
        struct stat s, d;
        int have;
        if (lstat(src, &s) < 0) { perr("cannot stat '%s'", src); bad = 1; goto next; }
        have = lstat(dest, &d) == 0;
        if (have && s.st_dev == d.st_dev && s.st_ino == d.st_ino && !S_ISLNK(s.st_mode)) {
            say("'%s' and '%s' are the same file", src, dest); bad = 1; goto next;
        }
        if (have && S_ISDIR(d.st_mode) && !S_ISDIR(s.st_mode)) { say("cannot overwrite directory '%s' with non-directory", dest); bad = 1; goto next; }
        if (have && !S_ISDIR(d.st_mode) && S_ISDIR(s.st_mode)) { say("cannot overwrite non-directory '%s' with directory '%s'", dest, src); bad = 1; goto next; }
        if (have && update && s.st_mtime < d.st_mtime) goto next;
        if (have && keep) goto next;
        if (have && (ask || (!force && access(dest, W_OK) < 0 && !S_ISLNK(d.st_mode) && isatty(0)))) {
            fflush(stdout);
            fprintf(stderr, ask ? "%s: overwrite '%s'? " : "%s: replace '%s', overriding mode? ", prog, dest);
            if (!yes_answer()) goto next;
        }
        if (rename(src, dest) == 0) {
            if (verbose) printf("renamed '%s' -> '%s'\n", src, dest);
        } else if (errno == EXDEV) {
            struct cp o = { 0 };
            struct rm_opts r = { 1, 0, 1, 0, 0 };
            o.rec = 1; o.preserve = 1; o.verbose = verbose; o.um = current_umask();
            if (have && !S_ISDIR(d.st_mode)) unlink(dest);
            if (cp_one(&o, src, dest, 1)) { bad = 1; goto next; }
            if (rm_entry(AT_FDCWD, src, src, &r)) bad = 1;
        } else if (errno == EINVAL && S_ISDIR(s.st_mode)) {
            say("cannot move '%s' to a subdirectory of itself, '%s'", src, dest); bad = 1;
        } else { perr("cannot move '%s' to '%s'", src, dest); bad = 1; }
next:
        free(dest);
    }
    return finish_stdout() ? 1 : bad;
}

/* ---- readlink realpath ---- */

static int t_readlink(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "canonicalize", 0, 'f' }, { "canonicalize-existing", 0, 'e' }, { "canonicalize-missing", 0, 'm' },
        { "no-newline", 0, 'n' }, { "quiet", 0, 'q' }, { "silent", 0, 's' }, { "verbose", 0, 'v' }, { "zero", 0, 'z' }, { NULL, 0, 0 } };
    int c, mode = -1, nonl = 0, verbose = 0, zero = 0, i, st = 0;
    opts_reset();
    while ((c = getopts(argc, argv, "femnqsvz", lo)))
        switch (c) {
        case 'f': mode = CAN_ALL_BUT_LAST; break; case 'e': mode = CAN_EXISTING; break; case 'm': mode = CAN_MISSING; break;
        case 'n': nonl = 1; break; case 'v': verbose = 1; break; case 'z': zero = 1; break;
        }
    if (!nops) missing_operand();
    if (nops > 1 && nonl) { say("ignoring --no-newline with multiple arguments"); nonl = 0; }
    for (i = 0; i < nops; i++) {
        char buf[PATH_MAX], *r;
        if (mode < 0) {
            ssize_t n = readlink(ops[i], buf, sizeof buf - 1);
            if (n < 0) { if (verbose) perr("%s", ops[i]); st = 1; continue; }
            buf[n] = 0; r = buf;
        } else {
            r = canonicalize(ops[i], mode, 0);
            if (!r) { if (verbose) perr("%s", ops[i]); st = 1; continue; }
        }
        fputs(r, stdout);
        if (!nonl) putchar(zero ? 0 : '\n');
        if (r != buf) free(r);
    }
    return finish_stdout() ? 1 : st;
}

static int t_realpath(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "canonicalize-existing", 0, 'e' }, { "canonicalize-missing", 0, 'm' }, { "logical", 0, 'L' }, { "physical", 0, 'P' },
        { "strip", 0, 's' }, { "no-symlinks", 0, 's' }, { "quiet", 0, 'q' }, { "zero", 0, 'z' }, { "relative-to", 1, 'R' },
        { "relative-base", 1, 'B' }, { NULL, 0, 0 } };
    int c, mode = CAN_ALL_BUT_LAST, nolinks = 0, quiet = 0, zero = 0, i, st = 0;
    const char *relto = NULL, *relbase = NULL;
    opts_reset();
    while ((c = getopts(argc, argv, "emLPsqz", lo)))
        switch (c) {
        case 'e': mode = CAN_EXISTING; break; case 'm': mode = CAN_MISSING; break; case 's': nolinks = 1; break;
        case 'L': nolinks = 0; break; case 'P': nolinks = 0; break; case 'q': quiet = 1; break; case 'z': zero = 1; break;
        case 'R': relto = optarg; break; case 'B': relbase = optarg; break;
        }
    if (!nops) missing_operand();
    {
        char *to = relto ? canonicalize(relto, mode == CAN_EXISTING ? CAN_EXISTING : CAN_MISSING, nolinks) : NULL;
        char *base = relbase ? canonicalize(relbase, CAN_MISSING, nolinks) : NULL;
        if (relto && !to) die(1, "%s: %s", relto, strerror(errno));
        if (relbase && !base) die(1, "%s: %s", relbase, strerror(errno));
        if (base && !to) to = base;
        for (i = 0; i < nops; i++) {
            char *r = canonicalize(ops[i], mode, nolinks), *out = r;
            if (r && mode == CAN_EXISTING && nolinks) { struct stat sb; if (lstat(r, &sb) < 0) { free(r); r = NULL; } }
            if (!r) { if (!quiet) perr("%s", ops[i]); st = 1; continue; }
            if (to) {
                size_t bl = base ? strlen(base) : 0;
                int inside = !base || (!strncmp(r, base, bl) && (r[bl] == '/' || !r[bl] || bl == 1));
                if (inside) out = relative_path(to, r);
            }
            fputs(out, stdout);
            putchar(zero ? 0 : '\n');
            if (out != r) free(out);
            free(r);
        }
    }
    return finish_stdout() ? 1 : st;
}

/* ---- mktemp ---- */

static int t_mktemp(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "directory", 0, 'd' }, { "dry-run", 0, 'u' }, { "quiet", 0, 'q' }, { "tmpdir", 2, 'p' }, { "suffix", 1, 'S' }, { NULL, 0, 0 } };
    int c, dir = 0, dry = 0, quiet = 0, use_tmpdir = 0, tries;
    const char *tmpdir = NULL, *suffix = "", *tmpl;
    char *path, *x;
    size_t len, nx = 0, sl;
    static const char alpha[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    opts_reset();
    while ((c = getopts(argc, argv, "dqp:tuV", lo)))
        switch (c) {
        case 'd': dir = 1; break; case 'u': dry = 1; break; case 'q': quiet = 1; break;
        case 'p': use_tmpdir = 1; tmpdir = optarg; break; case 't': use_tmpdir = 1; break;
        case 'S': suffix = optarg; break; default: break;
        }
    if (nops > 1) extra_operand(ops[1]);
    if (!nops) { tmpl = "tmp.XXXXXXXXXX"; use_tmpdir = 1; } else tmpl = ops[0];
    if (use_tmpdir && !tmpdir) tmpdir = getenv("TMPDIR") && *getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp";
    if (strchr(suffix, '/')) die(1, "invalid suffix '%s', contains directory separator", suffix);
    len = strlen(tmpl); sl = strlen(suffix);
    if (use_tmpdir && strchr(tmpl, '/') && nops) die(1, "invalid template, '%s', contains directory separator", tmpl);
    path = xmalloc((tmpdir ? strlen(tmpdir) : 0) + len + sl + 4);
    path[0] = 0;
    if (use_tmpdir) { strcpy(path, tmpdir); if (path[0] && path[strlen(path) - 1] != '/') strcat(path, "/"); }
    strcat(path, tmpl); strcat(path, suffix);
    {
        size_t end = strlen(path) - sl;
        x = path + end;
        while (x > path && x[-1] == 'X') { x--; nx++; }
    }
    if (nx < 3) { if (!quiet) say("too few X's in template '%s'", tmpl); return 1; }
    for (tries = 0; tries < 100; tries++) {
        unsigned char rnd[64];
        size_t k;
        if (getrandom(rnd, nx, 0) < (ssize_t)nx) { size_t j; unsigned long long v = (unsigned long long)time(NULL) * 6364136223846793005ULL + tries; for (j = 0; j < nx; j++) { v = v * 6364136223846793005ULL + 1442695040888963407ULL; rnd[j] = v >> 33; } }
        for (k = 0; k < nx; k++) x[k] = alpha[rnd[k] % (sizeof alpha - 1)];
        if (dry) { struct stat sb; if (lstat(path, &sb) < 0 && errno == ENOENT) break; continue; }
        if (dir) { if (mkdir(path, 0700) == 0) break; }
        else { int fd = open(path, O_RDWR | O_CREAT | O_EXCL, 0600); if (fd >= 0) { close(fd); break; } }
        if (errno != EEXIST) { if (!quiet) perr("failed to create %s via template '%s'", dir ? "directory" : "file", tmpl); return 1; }
    }
    if (tries == 100) { if (!quiet) say("too many files could not be created"); return 1; }
    puts(path);
    return finish_stdout();
}

/* ---- head tail ---- */

/* head -5 and fold -5 for -n 5 and -w 5: only as the first argument, digits and maybe a b, k or m */
static char **old_count_form(int *argc, char **argv, const char *opt)
{
    char **n;
    const char *a;
    int i;
    if (*argc < 2) return argv;
    a = argv[1];
    if (a[0] != '-' || !isdigit((unsigned char)a[1])) return argv;
    for (i = 1; isdigit((unsigned char)a[i]); i++) ;
    if (a[i] && !(strchr("bkm", a[i]) && !a[i + 1])) return argv;
    n = xmalloc((*argc + 2) * sizeof *n);
    n[0] = argv[0]; n[1] = (char *)opt; n[2] = (char *)a + 1;
    for (i = 2; i <= *argc; i++) n[i + 1] = argv[i];
    (*argc)++;
    return n;
}

static void print_header(const char *name, int *first)
{
    printf("%s==> %s <==\n", *first ? "" : "\n", !strcmp(name, "-") ? "'standard input'" : name);
    *first = 0;
}

static int t_head(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "bytes", 1, 'c' }, { "lines", 1, 'n' }, { "quiet", 0, 'q' }, { "silent", 0, 'q' }, { "verbose", 0, 'v' },
        { "zero-terminated", 0, 'z' }, { NULL, 0, 0 } };
    int c, bytes = 0, quiet = 0, verbose = 0, i, st = 0, first = 1, sep = '\n', from_end = 0;
    unsigned long long count = 10;
    static char buf[1 << 16];
    argv = old_count_form(&argc, argv, "-n");
    opts_reset();
    while ((c = getopts(argc, argv, "c:n:qvz", lo)))
        switch (c) {
        case 'c': case 'n': {
            const char *s = optarg;
            bytes = c == 'c'; from_end = 0;
            if (*s == '-') { from_end = 1; s++; } else if (*s == '+') s++;
            if (!parse_size(s, &count)) die(1, "invalid number of %s: '%s'", bytes ? "bytes" : "lines", optarg);
            break;
        }
        case 'q': quiet = 1; break;
        case 'v': verbose = 1; break;
        case 'z': sep = 0; break;
        }
    if (!nops) ops[nops++] = "-";
    for (i = 0; i < nops; i++) {
        int fd = open_input(ops[i]);
        unsigned long long left = count;
        ssize_t n;
        if (fd < 0) { perr("cannot open '%s' for reading", ops[i]); st = 1; continue; }
        if (verbose || (!quiet && nops > 1)) print_header(ops[i], &first);
        fflush(stdout);
        if (from_end) {
            char *data; size_t len, end;
            if (read_all(fd, &data, &len) < 0) { perr("error reading '%s'", ops[i]); st = 1; if (fd) close(fd); continue; }
            if (bytes) end = len > count ? len - count : 0;
            else if (count == 0) end = len;
            else {
                /* the newline at the very end doesn't start another line; the Nth one from the back ends what we keep */
                size_t q = len;
                unsigned long long seen = 0;
                if (len && data[len - 1] == sep) q = len - 1;
                end = 0;
                while (q > 0) {
                    q--;
                    if (data[q] == sep && ++seen == count) { end = q + 1; break; }
                }
            }
            if (write_all(1, data, end) < 0) { perr("error writing 'standard output'"); exit(1); }
            free(data);
        } else if (bytes) {
            while (left && (n = read(fd, buf, left < sizeof buf ? left : sizeof buf)) != 0) {
                if (n < 0) { if (errno == EINTR) continue; perr("error reading '%s'", ops[i]); st = 1; break; }
                if (write_all(1, buf, n) < 0) { perr("error writing 'standard output'"); exit(1); }
                left -= n;
            }
        } else {
            while (left && (n = read(fd, buf, sizeof buf)) != 0) {
                ssize_t k, upto = n;
                if (n < 0) { if (errno == EINTR) continue; perr("error reading '%s'", ops[i]); st = 1; break; }
                for (k = 0; k < n; k++)
                    if (buf[k] == sep && --left == 0) { upto = k + 1; break; }
                if (write_all(1, buf, upto) < 0) { perr("error writing 'standard output'"); exit(1); }
            }
        }
        if (fd) close(fd);
    }
    return st;
}

struct follow { char *name; int fd; off_t pos; dev_t dev; ino_t ino; };

static int t_tail(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "bytes", 1, 'c' }, { "lines", 1, 'n' }, { "quiet", 0, 'q' }, { "silent", 0, 'q' }, { "verbose", 0, 'v' },
        { "zero-terminated", 0, 'z' }, { "follow", 2, 'f' }, { "sleep-interval", 1, 's' },
        { "pid", 1, 'p' }, { NULL, 0, 0 } };
    int c, bytes = 0, quiet = 0, verbose = 0, i, st = 0, first = 1, sep = '\n', from_start = 0, follow = 0, byname = 0;
    unsigned long long count = 10;
    double interval = 0.25;
    struct follow *fl;
    argv = old_count_form(&argc, argv, "-n");
    opts_reset();
    while ((c = getopts(argc, argv, "c:n:qvzfFs:", lo)))
        switch (c) {
        case 'c': case 'n': {
            const char *s = optarg;
            bytes = c == 'c'; from_start = 0;
            if (*s == '+') { from_start = 1; s++; } else if (*s == '-') s++;
            if (!parse_size(s, &count)) die(1, "invalid number of %s: '%s'", bytes ? "bytes" : "lines", optarg);
            break;
        }
        case 'q': quiet = 1; break;
        case 'v': verbose = 1; break;
        case 'z': sep = 0; break;
        case 'f': follow = 1; if (optarg && !strcmp(optarg, "name")) byname = 1; break;
        case 'F': follow = 1; byname = 1; break;
        case 's': interval = strtod(optarg, NULL); if (interval <= 0) interval = 0.25; break;
        default: break;
        }
    if (!nops) ops[nops++] = "-";
    fl = xmalloc(nops * sizeof *fl);
    for (i = 0; i < nops; i++) {
        int fd = open_input(ops[i]);
        struct stat sb;
        char *data = NULL; size_t len = 0, start = 0;
        fl[i].name = ops[i]; fl[i].fd = fd; fl[i].pos = 0; fl[i].dev = fl[i].ino = 0;
        if (fd < 0) { perr("cannot open '%s' for reading", ops[i]); st = 1; continue; }
        if (verbose || (!quiet && nops > 1)) print_header(ops[i], &first);
        fflush(stdout);
        if (fstat(fd, &sb) == 0) { fl[i].dev = sb.st_dev; fl[i].ino = sb.st_ino; }
        if (fstat(fd, &sb) == 0 && S_ISREG(sb.st_mode) && !from_start) {
            /* a file we can seek in: look backwards from the end */
            off_t size = sb.st_size, pos = size;
            if (bytes) start = size > (off_t)count ? size - count : 0;
            else if (count == 0) start = size;
            else {
                char blk[8192];
                unsigned long long seen = 0;
                int skip_last = 0;
                if (size > 0) { char lastc; if (pread(fd, &lastc, 1, size - 1) == 1 && lastc == sep) skip_last = 1; }
                start = 0;
                while (pos > 0) {
                    off_t from = pos > (off_t)sizeof blk ? pos - sizeof blk : 0;
                    ssize_t got = pread(fd, blk, pos - from, from), k;
                    if (got <= 0) break;
                    for (k = got - 1; k >= 0; k--) {
                        if (from + k == size - 1 && skip_last) continue;
                        if (blk[k] == sep && ++seen == count) { start = from + k + 1; goto found; }
                    }
                    pos = from;
                }
found:
                ;
            }
            lseek(fd, start, SEEK_SET);
            fl[i].pos = start;
            {
                char buf[1 << 16]; ssize_t n;
                while ((n = read(fd, buf, sizeof buf)) != 0) {
                    if (n < 0) { if (errno == EINTR) continue; perr("error reading '%s'", ops[i]); st = 1; break; }
                    if (write_all(1, buf, n) < 0) { perr("error writing 'standard output'"); exit(1); }
                    fl[i].pos += n;
                }
            }
            continue;
        }
        if (read_all(fd, &data, &len) < 0) { perr("error reading '%s'", ops[i]); st = 1; continue; }
        if (from_start) {
            if (bytes) start = count > 1 ? (count - 1 < len ? count - 1 : len) : 0;
            else {
                unsigned long long k = 1;
                while (k < count && start < len) { char *nl = memchr(data + start, sep, len - start); if (!nl) { start = len; break; } start = nl - data + 1; k++; }
                if (k < count) start = len;
            }
        } else if (bytes) start = len > count ? len - count : 0;
        else if (count == 0) start = len;
        else {
            unsigned long long seen = 0;
            size_t q = len;
            int skip_last = len && data[len - 1] == sep;
            start = 0;
            while (q > 0) {
                q--;
                if (skip_last && q == len - 1) continue;
                if (data[q] == sep && ++seen == count) { start = q + 1; break; }
            }
        }
        if (write_all(1, data + start, len - start) < 0) { perr("error writing 'standard output'"); exit(1); }
        free(data);
        fl[i].pos = len;
    }
    if (follow) {
        int last = -1;
        for (;;) {
            struct timespec t;
            for (i = 0; i < nops; i++) {
                struct stat sb, ps;
                char buf[1 << 16];
                ssize_t n;
                if (byname && stat(fl[i].name, &ps) == 0 && (fl[i].fd < 0 || ps.st_ino != fl[i].ino || ps.st_dev != fl[i].dev)) {
                    int fd = open(fl[i].name, O_RDONLY);
                    if (fd >= 0) {
                        if (fl[i].fd > 0) close(fl[i].fd);
                        if (fl[i].fd >= 0) say("'%s' has been replaced;  following new file", fl[i].name);
                        else say("'%s' has appeared;  following new file", fl[i].name);
                        fl[i].fd = fd; fl[i].pos = 0; fl[i].dev = ps.st_dev; fl[i].ino = ps.st_ino;
                    }
                }
                if (fl[i].fd < 0) continue;
                if (fstat(fl[i].fd, &sb) == 0 && S_ISREG(sb.st_mode) && sb.st_size < fl[i].pos) {
                    say("%s: file truncated", fl[i].name);
                    lseek(fl[i].fd, 0, SEEK_SET); fl[i].pos = 0;
                }
                while ((n = read(fl[i].fd, buf, sizeof buf)) > 0) {
                    if (nops > 1 && !quiet && last != i) print_header(fl[i].name, &first);
                    last = i;
                    if (write_all(1, buf, n) < 0) { perr("error writing 'standard output'"); exit(1); }
                    fl[i].pos += n;
                }
            }
            fflush(stdout);
            t.tv_sec = (long)interval; t.tv_nsec = (long)((interval - (double)t.tv_sec) * 1e9);
            nanosleep(&t, NULL);
        }
    }
    return st;
}

/* ---- wc ---- */

static int utf8_locale(void)
{
    const char *v = getenv("LC_ALL");
    if (!v || !*v) v = getenv("LC_CTYPE");
    if (!v || !*v) v = getenv("LANG");
    return v && (strstr(v, "UTF-8") || strstr(v, "utf8") || strstr(v, "UTF8") || strstr(v, "utf-8"));
}

struct counts { unsigned long long lines, words, chars, bytes, maxlen; };

static int wc_count(int fd, struct counts *c, int utf8)
{
    static char buf[1 << 16];
    ssize_t n;
    int in_word = 0;
    unsigned long long col = 0;
    memset(c, 0, sizeof *c);
    while ((n = read(fd, buf, sizeof buf)) != 0) {
        ssize_t k;
        if (n < 0) { if (errno == EINTR) continue; return -1; }
        c->bytes += n;
        for (k = 0; k < n; k++) {
            unsigned char ch = buf[k];
            if (utf8 && (ch & 0xc0) == 0x80) continue;
            c->chars++;
            if (ch == '\n') { c->lines++; if (col > c->maxlen) c->maxlen = col; col = 0; in_word = 0; continue; }
            if (ch == '\t') col = (col / 8 + 1) * 8;
            else if (ch == '\r' || ch == '\f') { if (col > c->maxlen) c->maxlen = col; col = 0; }
            else if (ch >= 32 && ch != 127) col++;
            if (isspace(ch)) in_word = 0;
            else if (!in_word) { in_word = 1; c->words++; }
        }
    }
    if (col > c->maxlen) c->maxlen = col;
    return 0;
}

static int t_wc(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "bytes", 0, 'c' }, { "chars", 0, 'm' }, { "lines", 0, 'l' }, { "words", 0, 'w' }, { "max-line-length", 0, 'L' },
        { "files0-from", 1, 'F' }, { "total", 1, 'T' }, { NULL, 0, 0 } };
    int c, pl = 0, pw = 0, pc = 0, pb = 0, pL = 0, i, st = 0, ncols, width = 1, utf8 = utf8_locale();
    int total_mode = 0;                     /* auto, always, only, never: 0 to 3 */
    const char *from0 = NULL;
    char **names; int nnames;
    struct counts total;
    unsigned long long reg_total = 0;
    int stdin_only;
    opts_reset();
    while ((c = getopts(argc, argv, "cmlwL", lo)))
        switch (c) {
        case 'c': pb = 1; break; case 'm': pc = 1; break; case 'l': pl = 1; break; case 'w': pw = 1; break; case 'L': pL = 1; break;
        case 'F': from0 = optarg; break;
        case 'T':
            if (!strcmp(optarg, "auto")) total_mode = 0; else if (!strcmp(optarg, "always")) total_mode = 1;
            else if (!strcmp(optarg, "only")) total_mode = 2; else if (!strcmp(optarg, "never")) total_mode = 3;
            else die(1, "invalid argument '%s' for '--total'", optarg);
            break;
        }
    if (!(pl | pw | pc | pb | pL)) pl = pw = pb = 1;
    ncols = pl + pw + pc + pb + pL;
    if (from0) {
        char *data; size_t len, k = 0;
        int fd;
        if (nops) { say("extra operand '%s'", ops[0]); fprintf(stderr, "file operands cannot be combined with --files0-from\n"); usage_error(); }
        fd = open_input(from0);
        if (fd < 0 || read_all(fd, &data, &len) < 0) die(1, "cannot open '%s' for reading: %s", from0, strerror(errno));
        names = xmalloc((len + 2) * sizeof *names); nnames = 0;
        while (k < len) { names[nnames++] = data + k; k += strlen(data + k) + 1; }
    } else { names = ops; nnames = nops; }
    stdin_only = nnames == 0;
    if (stdin_only) { names = (char *[]){ "-", NULL }; nnames = 1; }
    /* width as GNU does it: from the sizes of regular files, 7 if any input is something else (a pipe), 1 for one
     * input with one column */
    if (!(nnames <= 1 && ncols == 1) && total_mode != 2) {
        for (i = 0; i < nnames; i++) {
            struct stat sb;
            int r = !strcmp(names[i], "-") ? fstat(0, &sb) : stat(names[i], &sb);
            if (r < 0) continue;
            if (S_ISREG(sb.st_mode)) reg_total += sb.st_size; else { width = 7; break; }
        }
        if (width != 7) for (; reg_total >= 10; reg_total /= 10) width++;
    }
    memset(&total, 0, sizeof total);
#define SHOW(flag, v) if (flag) { printf("%s%*llu", first_col ? "" : " ", width, v); first_col = 0; }
    for (i = 0; i < nnames; i++) {
        struct counts k;
        int fd = open_input(names[i]), first_col = 1;
        struct stat sb;
        if (fd < 0) { perr("%s", names[i]); st = 1; continue; }
        if (fstat(fd, &sb) == 0 && S_ISDIR(sb.st_mode)) {
            memset(&k, 0, sizeof k);
            if (total_mode != 2) {
                SHOW(pl, 0) SHOW(pw, 0) SHOW(pc, 0) SHOW(pb, 0) SHOW(pL, 0)
                if (!stdin_only) printf(" %s", names[i]);
                putchar('\n');
            }
            perr("%s", names[i]); st = 1; if (fd) close(fd);
            continue;
        }
        if (wc_count(fd, &k, utf8) < 0) { perr("%s", names[i]); st = 1; if (fd) close(fd); continue; }
        if (fd) close(fd);
        total.lines += k.lines; total.words += k.words; total.chars += k.chars; total.bytes += k.bytes;
        if (k.maxlen > total.maxlen) total.maxlen = k.maxlen;
        if (total_mode == 2) continue;
        SHOW(pl, k.lines) SHOW(pw, k.words) SHOW(pc, utf8 ? k.chars : k.bytes) SHOW(pb, k.bytes) SHOW(pL, k.maxlen)
        if (!stdin_only) printf(" %s", names[i]);
        putchar('\n');
    }
    if (total_mode == 1 || total_mode == 2 || (total_mode == 0 && nnames > 1)) {
        int first_col = 1;
        SHOW(pl, total.lines) SHOW(pw, total.words) SHOW(pc, utf8 ? total.chars : total.bytes) SHOW(pb, total.bytes) SHOW(pL, total.maxlen)
        if (total_mode != 2) printf(" total");
        putchar('\n');
    }
    return finish_stdout() ? 1 : st;
}

/* ---- tee ---- */

static int t_tee(int argc, char **argv)
{
    static const struct opt lo[] = { { "append", 0, 'a' }, { "ignore-interrupts", 0, 'i' }, { "output-error", 2, 'e' }, { NULL, 0, 0 } };
    int c, append = 0, i, n, st = 0;
    int *fds;
    static char buf[1 << 16];
    ssize_t r;
    opts_reset();
    while ((c = getopts(argc, argv, "aip", lo)))
        switch (c) { case 'a': append = 1; break; case 'i': signal(SIGINT, SIG_IGN); break; }
    n = nops;
    fds = xmalloc((n + 1) * sizeof *fds);
    for (i = 0; i < n; i++) {
        fds[i] = open(ops[i], O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC), 0666);
        if (fds[i] < 0) { perr("%s", ops[i]); st = 1; }
    }
    while ((r = read(0, buf, sizeof buf)) != 0) {
        if (r < 0) { if (errno == EINTR) continue; perr("standard input"); st = 1; break; }
        if (write_all(1, buf, r) < 0) { perr("standard output"); st = 1; break; }
        for (i = 0; i < n; i++)
            if (fds[i] >= 0 && write_all(fds[i], buf, r) < 0) { perr("%s", ops[i]); fds[i] = -1; st = 1; }
    }
    for (i = 0; i < n; i++) if (fds[i] > 1) close(fds[i]);
    return st;
}

/* ---- tr ---- */

static int is_blank_c(int c) { return c == ' ' || c == '\t'; }
static int is_cntrl_c(int c) { return c < 32 || c == 127; }
static int is_graph_c(int c) { return c > 32 && c < 127; }
static int is_punct_c(int c) { return is_graph_c(c) && !isalnum(c); }

static int tr_escape(const char **p)
{
    int c = (unsigned char)**p;
    if (c >= '0' && c <= '7') {
        int v = 0, n = 0;
        for (; n < 3 && **p >= '0' && **p <= '7'; n++, (*p)++) v = v * 8 + **p - '0';
        return v & 255;
    }
    (*p)++;
    switch (c) {
    case 'a': return 7;
    case 'b': return 8;
    case 'f': return 12;
    case 'n': return 10;
    case 'r': return 13;
    case 't': return 9;
    case 'v': return 11;
    case 0: (*p)--; return '\\';
    }
    return c;
}

static int in_class(const char *name, int ch)
{
    if (!strcmp(name, "alnum")) return isalnum(ch);
    if (!strcmp(name, "alpha")) return isalpha(ch);
    if (!strcmp(name, "blank")) return is_blank_c(ch);
    if (!strcmp(name, "cntrl")) return is_cntrl_c(ch);
    if (!strcmp(name, "digit")) return isdigit(ch);
    if (!strcmp(name, "graph")) return is_graph_c(ch);
    if (!strcmp(name, "lower")) return islower(ch);
    if (!strcmp(name, "print")) return isprint(ch);
    if (!strcmp(name, "punct")) return is_punct_c(ch);
    if (!strcmp(name, "space")) return isspace(ch);
    if (!strcmp(name, "upper")) return isupper(ch);
    if (!strcmp(name, "xdigit")) return isxdigit(ch);
    return -1;
}

/* a tr SET as a list of bytes. a [c*] with no count has to stretch to fit the other set, so its place is
 * returned in fill_at */
static unsigned char *tr_expand(const char *s, size_t *len, int *fill_at, int *fill_ch)
{
    size_t cap = strlen(s) * 4 + 256, n = 0;
    unsigned char *r = xmalloc(cap);
    *fill_at = *fill_ch = -1;
#define PUSH(ch) do { if (n == cap) { cap *= 2; r = xrealloc(r, cap); } r[n++] = (ch); } while (0)
    while (*s) {
        const char *e;
        if (s[0] == '[' && s[1] == ':' && (e = strstr(s + 2, ":]"))) {
            char name[16];
            int ch;
            if ((size_t)(e - s - 2) >= sizeof name) die(1, "invalid character class '%.*s'", (int)(e - s - 2), s + 2);
            memcpy(name, s + 2, e - s - 2);
            name[e - s - 2] = 0;
            if (in_class(name, 'a') < 0) die(1, "invalid character class '%s'", name);
            for (ch = 0; ch < 256; ch++) if (in_class(name, ch)) PUSH(ch);
            s = e + 2;
            continue;
        }
        if (s[0] == '[' && s[1] == '=' && s[2] && !strncmp(s + 3, "=]", 2)) { PUSH((unsigned char)s[2]); s += 5; continue; }
        if (s[0] == '[' && s[1]) {
            const char *q = s + 1;
            int ch;
            if (*q == '\\') { q++; ch = tr_escape(&q); } else ch = (unsigned char)*q++;
            if (*q == '*') {
                char *end;
                unsigned long cnt;
                if (q[1] == ']') { *fill_at = n; *fill_ch = ch; s = q + 2; continue; }
                cnt = strtoul(q + 1, &end, q[1] == '0' ? 8 : 10);
                if (end != q + 1 && *end == ']') { while (cnt--) PUSH(ch); s = end + 1; continue; }
            }
        }
        {
            int ch, hi;
            if (*s == '\\') { s++; ch = tr_escape(&s); } else ch = (unsigned char)*s++;
            if (*s == '-' && s[1]) {
                s++;
                if (*s == '\\') { s++; hi = tr_escape(&s); } else hi = (unsigned char)*s++;
                if (hi < ch) die(1, "range-endpoints of '%c-%c' are in reverse collating sequence order", ch, hi);
                for (; ch <= hi; ch++) PUSH(ch);
            } else PUSH(ch);
        }
    }
    *len = n;
    return r;
}

static int t_tr(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "complement", 0, 'c' }, { "delete", 0, 'd' }, { "squeeze-repeats", 0, 's' }, { "truncate-set1", 0, 't' }, { NULL, 0, 0 } };
    static unsigned char in[1 << 16], out[1 << 16];
    unsigned char *s1, *s2 = NULL, map[256], inset[256], sqset[256];
    size_t n1, n2 = 0, k;
    int c, comp = 0, del = 0, sq = 0, trunc = 0, i, f1, c1, f2 = -1, c2 = -1, translate, prev = -1;
    ssize_t r;
    opts_reset();
    while ((c = getopts(argc, argv, "cCdst", lo)))
        switch (c) {
        case 'c': case 'C': comp = 1; break;
        case 'd': del = 1; break;
        case 's': sq = 1; break;
        case 't': trunc = 1; break;
        }
    if (!nops) missing_operand();
    if (nops > 2) extra_operand(ops[2]);
    if (nops == 1 && !del && !sq) {
        say("missing operand after '%s'", ops[0]);
        fprintf(stderr, "Two strings must be given when translating.\n");
        usage_error();
    }
    if (nops == 2 && del && !sq) {
        say("extra operand '%s'", ops[1]);
        fprintf(stderr, "Only one string may be given when deleting without squeezing repeats.\n");
        usage_error();
    }
    s1 = tr_expand(ops[0], &n1, &f1, &c1);
    if (comp) {
        unsigned char seen[256], *nw = xmalloc(256);
        size_t m = 0;
        memset(seen, 0, sizeof seen);
        for (k = 0; k < n1; k++) seen[s1[k]] = 1;
        for (i = 0; i < 256; i++) if (!seen[i]) nw[m++] = i;
        free(s1); s1 = nw; n1 = m;
    }
    translate = !del && nops == 2;
    if (nops == 2) s2 = tr_expand(ops[1], &n2, &f2, &c2);
    memset(inset, 0, sizeof inset);
    memset(sqset, 0, sizeof sqset);
    for (i = 0; i < 256; i++) map[i] = i;
    for (k = 0; k < n1; k++) inset[s1[k]] = 1;
    if (translate) {
        if (f2 >= 0 && n1 > n2) {
            size_t want = n1 - n2;
            unsigned char *g = xmalloc(n1 + 1);
            memcpy(g, s2, f2);
            memset(g + f2, c2, want);
            memcpy(g + f2 + want, s2 + f2, n2 - f2);
            free(s2); s2 = g; n2 = n1;
        }
        if (!n2 && !trunc) die(1, "when not truncating set1, string2 must be non-empty");
        if (trunc && n1 > n2) n1 = n2;
        for (k = 0; k < n1; k++) map[s1[k]] = k < n2 ? s2[k] : s2[n2 - 1];
        if (sq) for (k = 0; k < n2; k++) sqset[s2[k]] = 1;
    } else if (sq) {
        if (nops == 2) for (k = 0; k < n2; k++) sqset[s2[k]] = 1;
        else memcpy(sqset, inset, sizeof sqset);
    }
    while ((r = read(0, in, sizeof in)) != 0) {
        size_t o = 0;
        if (r < 0) { if (errno == EINTR) continue; perr("read error"); return 1; }
        for (k = 0; k < (size_t)r; k++) {
            int ch = in[k];
            if (del && inset[ch]) continue;
            if (translate) ch = map[ch];
            if (sq && sqset[ch]) { if (ch == prev) continue; prev = ch; }
            else prev = -1;
            out[o++] = ch;
        }
        if (write_all(1, (char *)out, o) < 0) { perr("write error"); return 1; }
    }
    return 0;
}

/* ---- seq ---- */

static int all_digits(const char *s)
{
    if (*s == '+' || *s == '-') s++;
    if (!*s) return 0;
    for (; *s; s++) if (!isdigit((unsigned char)*s)) return 0;
    return 1;
}

static int decimals(const char *s)
{
    const char *dot = strchr(s, '.');
    int n = 0;
    if (strpbrk(s, "eE")) return -1;
    if (dot) for (dot++; isdigit((unsigned char)*dot); dot++) n++;
    return n;
}

/* a number starting with - is an operand: seq -5 5 */
static void guard_negative(int *argc, char ***argv)
{
    int i, j;
    char **n;
    for (i = 1; i < *argc; i++) {
        const char *a = (*argv)[i];
        if (!strcmp(a, "--")) return;
        if (a[0] == '-' && (isdigit((unsigned char)a[1]) || a[1] == '.')) break;
    }
    if (i == *argc) return;
    n = xmalloc((*argc + 2) * sizeof *n);
    for (j = 0; j < i; j++) n[j] = (*argv)[j];
    n[i] = "--";
    for (j = i; j <= *argc; j++) n[j + 1] = (*argv)[j];
    (*argc)++;
    *argv = n;
}

/* zeros between the sign and the digits, for -w */
static void put_padded(const char *t, size_t width)
{
    size_t l = strlen(t), neg = t[0] == '-';
    if (l < width) {
        if (neg) putchar('-');
        for (; l < width; l++) putchar('0');
        fputs(t + neg, stdout);
    } else fputs(t, stdout);
}

static int t_seq(int argc, char **argv)
{
    static const struct opt lo[] = { { "format", 1, 'f' }, { "separator", 1, 's' }, { "equal-width", 0, 'w' }, { NULL, 0, 0 } };
    const char *fmt = NULL, *sep = "\n", *sf, *si, *sl;
    char *end, t[512];
    size_t width = 0;
    int c, eq = 0;
    guard_negative(&argc, &argv);
    opts_reset();
    while ((c = getopts(argc, argv, "f:s:w", lo)))
        switch (c) {
        case 'f': fmt = optarg; break;
        case 's': sep = optarg; break;
        case 'w': eq = 1; break;
        }
    if (!nops) missing_operand();
    if (nops > 3) extra_operand(ops[3]);
    sf = nops > 1 ? ops[0] : "1";
    si = nops > 2 ? ops[1] : "1";
    sl = ops[nops - 1];
    if (all_digits(sf) && all_digits(si) && all_digits(sl) && !fmt) {
        long long first = strtoll(sf, NULL, 10), inc = strtoll(si, NULL, 10), last = strtoll(sl, NULL, 10), v;
        int started = 0;
        if (!inc) die(1, "invalid Zero increment value: '%s'", si);
        if (eq) {
            size_t a = snprintf(t, sizeof t, "%lld", first), b = snprintf(t, sizeof t, "%lld", last);
            width = a > b ? a : b;
        }
        for (v = first; inc > 0 ? v <= last : v >= last; v += inc) {
            if (started) fputs(sep, stdout);
            started = 1;
            snprintf(t, sizeof t, "%lld", v);
            put_padded(t, width);
            if (inc > 0 ? v > last - inc : v < last - inc) break;
        }
        if (started) putchar('\n');
    } else {
        double first = strtod(sf, &end), inc, last;
        int prec = 0, p, k, started = 0;
        if (*end) die(1, "invalid floating point argument: '%s'", sf);
        inc = strtod(si, &end);
        if (*end) die(1, "invalid floating point argument: '%s'", si);
        last = strtod(sl, &end);
        if (*end) die(1, "invalid floating point argument: '%s'", sl);
        if (inc == 0) die(1, "invalid Zero increment value: '%s'", si);
        p = decimals(sf); if (p > prec) prec = p;
        p = decimals(si); if (p > prec) prec = p;
        p = decimals(sl); if (p > prec) prec = p;
        if (prec < 0) prec = 6;
        if (eq && !fmt) {
            size_t a = snprintf(t, sizeof t, "%.*f", prec, first), b = snprintf(t, sizeof t, "%.*f", prec, last);
            width = a > b ? a : b;
        }
        for (k = 0; ; k++) {
            double v = first + k * inc;
            if (inc > 0 ? v > last + inc * 1e-9 : v < last + inc * 1e-9) break;
            if (started) fputs(sep, stdout);
            started = 1;
            if (fmt) snprintf(t, sizeof t, fmt, v);
            else snprintf(t, sizeof t, "%.*f", prec, v);
            put_padded(t, width);
        }
        if (started) putchar('\n');
    }
    return finish_stdout();
}

/* ---- tac nl fold ---- */

static int t_tac(int argc, char **argv)
{
    static const struct opt lo[] = { { "before", 0, 'b' }, { "regex", 0, 'r' }, { "separator", 1, 's' }, { NULL, 0, 0 } };
    const char *sep = "\n";
    int c, before = 0, i, st = 0;
    size_t sl;
    opts_reset();
    while ((c = getopts(argc, argv, "brs:", lo))) {
        if (c == 'b') before = 1;
        else if (c == 's') sep = optarg;
    }
    if (!*sep) die(1, "separator cannot be empty");
    sl = strlen(sep);
    if (!nops) ops[nops++] = "-";
    for (i = 0; i < nops; i++) {
        char *d;
        size_t len, end, k;
        int fd = open_input(ops[i]);
        if (fd < 0) { perr("failed to open '%s' for reading", ops[i]); st = 1; continue; }
        if (read_all(fd, &d, &len) < 0) { perr("%s: read error", ops[i]); st = 1; if (fd) close(fd); continue; }
        if (fd) close(fd);
        for (end = len; end; end = k) {
            k = end;
            if (before) {
                while (k >= sl && memcmp(d + k - sl, sep, sl)) k--;     /* back to a separator at the start of a record */
                k = k >= sl ? k - sl : 0;
            } else {
                if (k >= sl && !memcmp(d + k - sl, sep, sl)) k -= sl;    /* this record's own separator */
                while (k >= sl && memcmp(d + k - sl, sep, sl)) k--;
                if (k < sl) k = 0;
            }
            if (write_all(1, d + k, end - k) < 0) { perr("write error"); return 1; }
        }
        free(d);
    }
    return st;
}

static int t_nl(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "body-numbering", 1, 'b' }, { "header-numbering", 1, 'h' }, { "footer-numbering", 1, 'f' }, { "number-format", 1, 'n' },
        { "number-width", 1, 'w' }, { "number-separator", 1, 's' }, { "starting-line-number", 1, 'v' },
        { "line-increment", 1, 'i' }, { "join-blank-lines", 1, 'l' }, { "no-renumber", 0, 'p' }, { "section-delimiter", 1, 'd' }, { NULL, 0, 0 } };
    const char *style = "t", *fmt = "rn", *sep = "\t";
    long long no = 1, inc = 1;
    int c, i, st = 0, width = 6, join = 1;
    opts_reset();
    while ((c = getopts(argc, argv, "b:h:f:n:w:s:v:i:l:pd:", lo)))
        switch (c) {
        case 'b':
            style = optarg;
            if (strcmp(style, "a") && strcmp(style, "t") && strcmp(style, "n")) die(1, "invalid body numbering style: '%s'", style);
            break;
        case 'n':
            fmt = optarg;
            if (strcmp(fmt, "ln") && strcmp(fmt, "rn") && strcmp(fmt, "rz")) die(1, "invalid line numbering format: '%s'", fmt);
            break;
        case 'w': width = atoi(optarg); if (width < 1) die(1, "invalid line number field width: '%s'", optarg); break;
        case 's': sep = optarg; break;
        case 'v': no = atoll(optarg); break;
        case 'i': inc = atoll(optarg); break;
        case 'l': join = atoi(optarg); if (join < 1) die(1, "invalid line number of blank lines: '%s'", optarg); break;
        }
    if (nops > 1) extra_operand(ops[1]);
    if (!nops) ops[nops++] = "-";
    for (i = 0; i < nops; i++) {
        char *d;
        size_t len, p = 0;
        int fd = open_input(ops[i]), blanks = 0;
        if (fd < 0) { perr("%s", ops[i]); st = 1; continue; }
        if (read_all(fd, &d, &len) < 0) { perr("%s", ops[i]); st = 1; if (fd) close(fd); continue; }
        if (fd) close(fd);
        while (p < len) {
            char *nl = memchr(d + p, '\n', len - p);
            size_t l = nl ? (size_t)(nl - d) - p : len - p;
            int number = style[0] == 'a' || (style[0] == 't' && l > 0);
            if (style[0] == 'a' && l == 0) {
                if (++blanks < join) number = 0;
                else blanks = 0;
            } else if (l) blanks = 0;
            if (number) {
                printf(!strcmp(fmt, "ln") ? "%-*lld" : !strcmp(fmt, "rz") ? "%0*lld" : "%*lld", width, no);
                fputs(sep, stdout);
                no += inc;
            } else printf("%*s", width + (int)strlen(sep), "");
            fwrite(d + p, 1, l, stdout);
            putchar('\n');
            p += l + !!nl;
        }
        free(d);
    }
    return finish_stdout() ? 1 : st;
}

static unsigned long advance(unsigned long col, unsigned char ch, int bytes)
{
    if (bytes) return col + 1;
    if (ch == '\t') return (col / 8 + 1) * 8;
    if (ch == '\b') return col ? col - 1 : 0;
    if (ch == '\r') return 0;
    return col + 1;
}

static int t_fold(int argc, char **argv)
{
    static const struct opt lo[] = { { "bytes", 0, 'b' }, { "spaces", 0, 's' }, { "width", 1, 'w' }, { NULL, 0, 0 } };
    unsigned long width = 80;
    char *line = NULL;
    size_t cap = 0;
    int c, bytes = 0, spaces = 0, i, st = 0;
    argv = old_count_form(&argc, argv, "-w");
    opts_reset();
    while ((c = getopts(argc, argv, "bsw:", lo)))
        switch (c) {
        case 'b': bytes = 1; break;
        case 's': spaces = 1; break;
        case 'w': if (!parse_ulong(optarg, &width) || !width) die(1, "invalid number of columns: '%s'", optarg); break;
        }
    if (!nops) ops[nops++] = "-";
    for (i = 0; i < nops; i++) {
        char *d;
        size_t len, k, n = 0;
        unsigned long col = 0;
        int fd = open_input(ops[i]);
        if (fd < 0) { perr("%s", ops[i]); st = 1; continue; }
        if (read_all(fd, &d, &len) < 0) { perr("%s", ops[i]); st = 1; if (fd) close(fd); continue; }
        if (fd) close(fd);
        for (k = 0; k < len; k++) {
            unsigned char ch = d[k];
            unsigned long next;
            if (n + 2 > cap) { cap = cap ? cap * 2 : 256; line = xrealloc(line, cap); }
            if (ch == '\n') { fwrite(line, 1, n, stdout); putchar('\n'); n = 0; col = 0; continue; }
            next = advance(col, ch, bytes);
            if (next > width && ch != '\b' && ch != '\r') {
                size_t cut = n, j;
                if (spaces) {
                    for (j = n; j > 0 && line[j - 1] != ' ' && line[j - 1] != '\t'; j--) ;
                    if (j) cut = j;
                }
                fwrite(line, 1, cut, stdout);
                putchar('\n');
                memmove(line, line + cut, n - cut);
                n -= cut;
                for (col = 0, j = 0; j < n; j++) col = advance(col, line[j], bytes);
                next = advance(col, ch, bytes);
            }
            line[n++] = ch;
            col = next;
        }
        fwrite(line, 1, n, stdout);
        free(d);
    }
    return finish_stdout() ? 1 : st;
}

/* ---- cut paste ---- */

/* lines of a buffer, cut at sep. the last one may have no terminator */
static size_t split_lines(char *d, size_t len, int sep, char ***out)
{
    size_t n = 0, cap = 256, p = 0;
    char **v = xmalloc(cap * sizeof *v);
    while (p < len) {
        char *e = memchr(d + p, sep, len - p);
        if (n == cap) { cap *= 2; v = xrealloc(v, cap * sizeof *v); }
        v[n++] = d + p;
        if (!e) break;
        *e = 0;
        p = e - d + 1;
    }
    *out = v;
    return n;
}

struct ranges { unsigned char *sel; unsigned long limit, open_from; int complement; };

static int selected(const struct ranges *r, unsigned long i)
{
    int in = (i <= r->limit && r->sel[i]) || i >= r->open_from;
    return in != r->complement;
}

static void parse_list(const char *s, struct ranges *r, const char *what)
{
    const char *p;
    unsigned long max = 0;
    r->open_from = ~0UL;
    for (p = s; *p; ) {                                  /* first pass: how far do the numbers go */
        char *e;
        unsigned long lo = 0, hi = 0;
        if (*p != '-') { lo = strtoul(p, &e, 10); if (e == p || !lo) goto bad; p = e; } else lo = 1;
        if (*p == '-') {
            p++;
            if (isdigit((unsigned char)*p)) { hi = strtoul(p, &e, 10); p = e; if (hi < lo) die(1, "invalid decreasing range"); }
            else hi = ~0UL;
        } else hi = lo;
        if (hi != ~0UL && hi > max) max = hi;
        if (hi == ~0UL && lo > max) max = lo;
        if (*p == ',' || *p == ' ') p++;
        else if (*p) goto bad;
    }
    r->limit = max;
    r->sel = xmalloc(max + 2);
    memset(r->sel, 0, max + 2);
    for (p = s; *p; ) {
        char *e;
        unsigned long lo = 1, hi, i;
        if (*p != '-') { lo = strtoul(p, &e, 10); p = e; }
        if (*p == '-') {
            p++;
            if (isdigit((unsigned char)*p)) { hi = strtoul(p, &e, 10); p = e; } else hi = ~0UL;
        } else hi = lo;
        if (hi == ~0UL) { if (lo < r->open_from) r->open_from = lo; }
        else for (i = lo; i <= hi; i++) r->sel[i] = 1;
        if (*p == ',' || *p == ' ') p++;
    }
    return;
bad:
    die(1, "invalid %s list: '%s'", what, s);
}

static int t_cut(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "bytes", 1, 'b' }, { "characters", 1, 'c' }, { "fields", 1, 'f' }, { "delimiter", 1, 'd' }, { "only-delimited", 0, 's' },
        { "complement", 0, 'C' }, { "output-delimiter", 1, 'O' }, { "zero-terminated", 0, 'z' }, { NULL, 0, 0 } };
    struct ranges r = { NULL, 0, 0, 0 };
    const char *list = NULL, *odelim = NULL;
    int c, mode = 0, delim = '\t', onlydel = 0, sep = '\n', i, st = 0;
    opts_reset();
    while ((c = getopts(argc, argv, "b:c:f:d:nsz", lo)))
        switch (c) {
        case 'b': case 'c': case 'f':
            if (mode && mode != c) die(1, "only one type of list may be specified");
            mode = c; list = optarg;
            break;
        case 'd':
            if (strlen(optarg) > 1) die(1, "the delimiter must be a single character");
            delim = (unsigned char)optarg[0];
            break;
        case 's': onlydel = 1; break;
        case 'C': r.complement = 1; break;
        case 'O': odelim = optarg; break;
        case 'z': sep = 0; break;
        }
    if (!mode) { say("you must specify a list of bytes, characters, or fields"); usage_error(); }
    if (onlydel && mode != 'f') die(1, "suppressing non-delimited lines makes sense only when operating on fields");
    parse_list(list, &r, mode == 'f' ? "field" : "byte/character position");
    if (!nops) ops[nops++] = "-";
    for (i = 0; i < nops; i++) {
        char *d, **v;
        size_t len, n, k;
        int fd = open_input(ops[i]);
        if (fd < 0) { perr("%s", ops[i]); st = 1; continue; }
        if (read_all(fd, &d, &len) < 0) { perr("%s", ops[i]); st = 1; if (fd) close(fd); continue; }
        if (fd) close(fd);
        n = split_lines(d, len, sep, &v);
        for (k = 0; k < n; k++) {
            const char *line = v[k], *p;
            size_t ll = strlen(line), j;
            if (mode == 'f') {
                unsigned long f = 1;
                int printed = 0;
                if (!memchr(line, delim, ll)) {
                    if (!onlydel) { fputs(line, stdout); putchar(sep); }
                    continue;
                }
                for (p = line; ; f++) {
                    const char *e = memchr(p, delim, line + ll - p);
                    size_t fl = e ? (size_t)(e - p) : (size_t)(line + ll - p);
                    if (selected(&r, f)) {
                        if (printed) { if (odelim) fputs(odelim, stdout); else putchar(delim); }
                        fwrite(p, 1, fl, stdout);
                        printed = 1;
                    }
                    if (!e) break;
                    p = e + 1;
                }
                putchar(sep);
            } else {
                int printed = 0, gap = 0;
                for (j = 0; j < ll; j++) {
                    if (selected(&r, j + 1)) {
                        if (gap && printed && odelim) fputs(odelim, stdout);
                        putchar(line[j]);
                        printed = 1; gap = 0;
                    } else gap = 1;
                }
                putchar(sep);
            }
        }
        free(v); free(d);
    }
    return finish_stdout() ? 1 : st;
}

struct reader { char *d; size_t len, pos; int ok; };

static int next_line(struct reader *r, char **line, size_t *ll, int sep)
{
    char *e;
    if (r->pos >= r->len) return 0;
    e = memchr(r->d + r->pos, sep, r->len - r->pos);
    *line = r->d + r->pos;
    *ll = e ? (size_t)(e - r->d) - r->pos : r->len - r->pos;
    r->pos += *ll + (e != NULL);
    return 1;
}

static int t_paste(int argc, char **argv)
{
    static const struct opt lo[] = { { "delimiters", 1, 'd' }, { "serial", 0, 's' }, { "zero-terminated", 0, 'z' }, { NULL, 0, 0 } };
    char *delims = "\t", dl[256];
    int c, serial = 0, sep = '\n', i, nd, st = 0;
    struct reader *rd, stdin_rd;
    int stdin_loaded = 0;
    opts_reset();
    while ((c = getopts(argc, argv, "d:sz", lo)))
        switch (c) { case 'd': delims = optarg; break; case 's': serial = 1; break; case 'z': sep = 0; break; }
    /* the delimiter list: \n \t \\ and \0 (nothing at all) are escapes */
    {
        const char *p = delims;
        nd = 0;
        for (; *p && nd < (int)sizeof dl; p++) {
            if (*p == '\\' && p[1]) {
                p++;
                dl[nd++] = *p == 'n' ? '\n' : *p == 't' ? '\t' : *p == '0' ? 0 : *p == '\\' ? '\\' : *p;
            } else if (*p == '\\') die(1, "delimiter list ends with an unescaped backslash: %s", delims);
            else dl[nd++] = *p;
        }
        if (!nd) { dl[0] = 0; nd = 1; }
    }
    if (!nops) ops[nops++] = "-";
    rd = xmalloc(nops * sizeof *rd);
    for (i = 0; i < nops; i++) {
        if (!strcmp(ops[i], "-")) {
            if (!stdin_loaded) { if (read_all(0, &stdin_rd.d, &stdin_rd.len) < 0) { perr("standard input"); return 1; } stdin_rd.pos = 0; stdin_loaded = 1; }
            rd[i] = stdin_rd;
            rd[i].ok = 2;                                     /* shares stdin's position, see below */
        } else {
            int fd = open(ops[i], O_RDONLY);
            rd[i].ok = 1; rd[i].d = ""; rd[i].len = rd[i].pos = 0;
            if (fd < 0 || read_all(fd, &rd[i].d, &rd[i].len) < 0) { perr("%s", ops[i]); return 1; }
            close(fd);
        }
    }
#define RD(i) (rd[i].ok == 2 ? &stdin_rd : &rd[i])
    if (serial) {
        for (i = 0; i < nops; i++) {
            char *line; size_t ll; int first = 1; unsigned k = 0;
            if (!rd[i].ok) continue;
            while (next_line(RD(i), &line, &ll, sep)) {
                if (!first) { char ch = dl[k++ % nd]; if (ch) putchar(ch); }
                first = 0;
                fwrite(line, 1, ll, stdout);
            }
            putchar(sep);
        }
    } else {
        for (;;) {
            int any = 0;
            for (i = 0; i < nops; i++) if (RD(i)->pos < RD(i)->len) any = 1;
            if (!any) break;
            for (i = 0; i < nops; i++) {
                char *line; size_t ll;
                if (next_line(RD(i), &line, &ll, sep)) fwrite(line, 1, ll, stdout);
                if (i + 1 < nops && dl[i % nd]) putchar(dl[i % nd]);
            }
            putchar(sep);
        }
    }
    return finish_stdout() ? 1 : st;
}

/* ---- uniq comm ---- */

/* what uniq compares: past -f fields and -s characters, at most -w of them */
static const char *uniq_key(const char *s, size_t len, unsigned long skipf, unsigned long skips, unsigned long maxw, int has_w, size_t *kl)
{
    const char *p = s, *end = s + len;
    while (skipf-- && p < end) {
        while (p < end && (*p == ' ' || *p == '\t')) p++;
        while (p < end && *p != ' ' && *p != '\t') p++;
    }
    while (skips-- && p < end) p++;
    *kl = end - p;
    if (has_w && maxw < *kl) *kl = maxw;
    return p;
}

static int t_uniq(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "count", 0, 'c' }, { "repeated", 0, 'd' }, { "all-repeated", 2, 'D' }, { "skip-fields", 1, 'f' }, { "ignore-case", 0, 'i' },
        { "skip-chars", 1, 's' }, { "unique", 0, 'u' }, { "check-chars", 1, 'w' }, { "zero-terminated", 0, 'z' }, { NULL, 0, 0 } };
    unsigned long skipf = 0, skips = 0, maxw = 0;
    int c, count = 0, dup = 0, alldup = 0, uniq_only = 0, icase = 0, has_w = 0, sep = '\n';
    char *d, **v;
    size_t len, n, i, g;
    int fd;
    opts_reset();
    while ((c = getopts(argc, argv, "cdDf:is:uw:z", lo)))
        switch (c) {
        case 'c': count = 1; break;
        case 'd': dup = 1; break;
        case 'D': alldup = 1; break;
        case 'f': if (!parse_ulong(optarg, &skipf)) die(1, "%s: invalid number of fields to skip", optarg); break;
        case 'i': icase = 1; break;
        case 's': if (!parse_ulong(optarg, &skips)) die(1, "%s: invalid number of bytes to skip", optarg); break;
        case 'u': uniq_only = 1; break;
        case 'w': if (!parse_ulong(optarg, &maxw)) die(1, "%s: invalid number of bytes to compare", optarg); has_w = 1; break;
        case 'z': sep = 0; break;
        }
    if (nops > 2) extra_operand(ops[2]);
    fd = nops ? open_input(ops[0]) : 0;
    if (fd < 0) { perr("%s", ops[0]); return 1; }
    if (read_all(fd, &d, &len) < 0) { perr("%s", nops ? ops[0] : "standard input"); return 1; }
    if (nops > 1 && strcmp(ops[1], "-") && !freopen(ops[1], "w", stdout)) { perr("%s", ops[1]); return 1; }
    n = split_lines(d, len, sep, &v);
    for (i = 0; i < n; i = g) {
        size_t kl, kl2;
        const char *k = uniq_key(v[i], strlen(v[i]), skipf, skips, maxw, has_w, &kl);
        for (g = i + 1; g < n; g++) {
            const char *k2 = uniq_key(v[g], strlen(v[g]), skipf, skips, maxw, has_w, &kl2);
            if (kl != kl2 || (icase ? strncasecmp(k, k2, kl) : memcmp(k, k2, kl))) break;
        }
        {
            size_t times = g - i, j;
            if ((dup || alldup) && times < 2) continue;
            if (uniq_only && times != 1) continue;
            if (alldup) { for (j = i; j < g; j++) { fputs(v[j], stdout); putchar(sep); } continue; }
            if (count) printf("%7lu ", (unsigned long)times);
            fputs(v[i], stdout);
            putchar(sep);
        }
    }
    return finish_stdout();
}

static int t_comm(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "output-delimiter", 1, 'O' }, { "check-order", 0, 'k' }, { "nocheck-order", 0, 'n' }, { "total", 0, 't' },
        { "zero-terminated", 0, 'z' }, { NULL, 0, 0 } };
    const char *odel = "\t";
    int c, h1 = 0, h2 = 0, h3 = 0, sep = '\n', total = 0, fd;
    char *d1, *d2, **v1, **v2;
    size_t l1, l2, n1, n2, i = 0, j = 0, t1 = 0, t2 = 0, t3 = 0;
    opts_reset();
    while ((c = getopts(argc, argv, "123z", lo)))
        switch (c) {
        case '1': h1 = 1; break;
        case '2': h2 = 1; break;
        case '3': h3 = 1; break;
        case 'O': odel = optarg; break;
        case 't': total = 1; break;
        case 'z': sep = 0; break;
        }
    if (nops < 2) { if (!nops) missing_operand(); say("missing operand after '%s'", ops[0]); usage_error(); }
    if (nops > 2) extra_operand(ops[2]);
    fd = open_input(ops[0]);
    if (fd < 0 || read_all(fd, &d1, &l1) < 0) die(1, "%s: %s", ops[0], strerror(errno));
    if (fd) close(fd);
    fd = open_input(ops[1]);
    if (fd < 0 || read_all(fd, &d2, &l2) < 0) die(1, "%s: %s", ops[1], strerror(errno));
    if (fd) close(fd);
    n1 = split_lines(d1, l1, sep, &v1);
    n2 = split_lines(d2, l2, sep, &v2);
    while (i < n1 || j < n2) {
        int cmp = i >= n1 ? 1 : j >= n2 ? -1 : strcmp(v1[i], v2[j]);
        if (cmp < 0) { t1++; if (!h1) { fputs(v1[i], stdout); putchar(sep); } i++; }
        else if (cmp > 0) {
            t2++;
            if (!h2) { if (!h1) fputs(odel, stdout); fputs(v2[j], stdout); putchar(sep); }
            j++;
        } else {
            t3++;
            if (!h3) { if (!h1) fputs(odel, stdout); if (!h2) fputs(odel, stdout); fputs(v1[i], stdout); putchar(sep); }
            i++; j++;
        }
    }
    if (total) printf("%lu%s%lu%s%lu%stotal\n", (unsigned long)t1, odel, (unsigned long)t2, odel, (unsigned long)t3, odel);
    return finish_stdout();
}

/* ---- sort ---- */

struct sline { char *p; size_t len; };

#define K_NUM 1
#define K_GEN 2
#define K_HUM 4
#define K_MON 8
#define K_VER 16
#define K_DICT 32
#define K_FOLD 64
#define K_IGN 128
#define K_REV 256
#define K_BLANK 512
#define K_RAND 1024

struct skey {
    unsigned long sword, schar, eword, echar;    /* sword ~0 is the start of the line, eword ~0 the end */
    int flags, eblank;
};

static struct skey keys[32];
static int nkeys, gflags, stable, unique, tabch = -1;

static int is_blank(int c) { return c == ' ' || c == '\t'; }

static const char *begfield(const struct sline *l, const struct skey *k)
{
    const char *p = l->p, *lim = l->p + l->len;
    unsigned long w = k->sword;
    if (w == ~0UL) return p;
    if (tabch >= 0) {
        while (p < lim && w--) { while (p < lim && *p != tabch) p++; if (p < lim) p++; }
    } else {
        while (p < lim && w--) { while (p < lim && is_blank(*p)) p++; while (p < lim && !is_blank(*p)) p++; }
    }
    if (k->flags & K_BLANK) while (p < lim && is_blank(*p)) p++;
    return k->schar < (unsigned long)(lim - p) ? p + k->schar : lim;
}

static const char *limfield(const struct sline *l, const struct skey *k)
{
    const char *p = l->p, *lim = l->p + l->len;
    unsigned long w = k->eword, ec = k->echar;
    if (w == ~0UL) return lim;
    if (!ec) w++;
    if (tabch >= 0) {
        while (p < lim && w--) { while (p < lim && *p != tabch) p++; if (p < lim && (w | ec)) p++; }
    } else {
        while (p < lim && w--) { while (p < lim && is_blank(*p)) p++; while (p < lim && !is_blank(*p)) p++; }
    }
    if (ec) {
        if (k->eblank) while (p < lim && is_blank(*p)) p++;
        p = ec < (unsigned long)(lim - p) ? p + ec : lim;
    }
    return p;
}

struct num { int neg; const char *ip, *fp; size_t il, fl; };

static struct num parse_num(const char *s, size_t n)
{
    struct num r = { 0, NULL, NULL, 0, 0 };
    size_t k;
    while (n && is_blank(*s)) s++, n--;
    if (n && *s == '-') { r.neg = 1; s++; n--; }
    while (n && *s == '0') s++, n--;
    r.ip = s;
    while (r.il < n && isdigit((unsigned char)s[r.il])) r.il++;
    if (r.il < n && s[r.il] == '.') {
        r.fp = s + r.il + 1;
        while (r.il + 1 + r.fl < n && isdigit((unsigned char)r.fp[r.fl])) r.fl++;
    }
    for (k = 0; k < r.fl && r.fp[k] == '0'; k++) ;
    if (!r.il && k == r.fl) r.neg = 0;                      /* -0 is 0 */
    return r;
}

static int numcmp(const char *a, size_t al, const char *b, size_t bl)
{
    struct num x = parse_num(a, al), y = parse_num(b, bl);
    size_t i, n;
    int r = 0;
    if (x.neg != y.neg) return x.neg ? -1 : 1;
    if (x.il != y.il) r = x.il < y.il ? -1 : 1;
    else if (x.il && (r = memcmp(x.ip, y.ip, x.il))) r = r < 0 ? -1 : 1;
    else {
        n = x.fl > y.fl ? x.fl : y.fl;
        for (i = 0; i < n && !r; i++) {
            int da = i < x.fl ? x.fp[i] : '0', db = i < y.fl ? y.fp[i] : '0';
            r = da < db ? -1 : da > db;
        }
    }
    return x.neg ? -r : r;
}

static int gencmp(const char *a, size_t al, const char *b, size_t bl)
{
    char ta[128], tb[128], *ea, *eb;
    double x, y;
    int va, vb;
    snprintf(ta, sizeof ta, "%.*s", (int)(al < 127 ? al : 127), a);
    snprintf(tb, sizeof tb, "%.*s", (int)(bl < 127 ? bl : 127), b);
    x = strtod(ta, &ea); y = strtod(tb, &eb);
    va = ea != ta; vb = eb != tb;
    if (!va || !vb) return va == vb ? 0 : va ? 1 : -1;
    if (x != x || y != y) return (x != x) == (y != y) ? 0 : x != x ? -1 : 1;
    return x < y ? -1 : x > y;
}

static int humcmp(const char *a, size_t al, const char *b, size_t bl)
{
    const char *sfx = "KMGTPEZY";
    size_t ia = 0, ib = 0;
    int ua = 0, ub = 0;
    while (al && is_blank(*a)) a++, al--;
    while (bl && is_blank(*b)) b++, bl--;
    while (ia < al && (isdigit((unsigned char)a[ia]) || a[ia] == '.' || (ia == 0 && a[ia] == '-'))) ia++;
    while (ib < bl && (isdigit((unsigned char)b[ib]) || b[ib] == '.' || (ib == 0 && b[ib] == '-'))) ib++;
    if (ia < al && strchr(sfx, toupper((unsigned char)a[ia]))) ua = strchr(sfx, toupper((unsigned char)a[ia])) - sfx + 1;
    if (ib < bl && strchr(sfx, toupper((unsigned char)b[ib]))) ub = strchr(sfx, toupper((unsigned char)b[ib])) - sfx + 1;
    {
        int na = ia && a[0] == '-', nb = ib && b[0] == '-';
        if (na != nb) return na ? -1 : 1;
        if (ua != ub) return (ua < ub ? -1 : 1) * (na ? -1 : 1);
    }
    return numcmp(a, ia, b, ib);
}

static int month_of(const char *s, size_t n)
{
    static const char *m[] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };
    int i;
    while (n && is_blank(*s)) s++, n--;
    if (n < 3) return 0;
    for (i = 0; i < 12; i++) if (!strncasecmp(s, m[i], 3)) return i + 1;
    return 0;
}

static int vercmp(const char *a, size_t al, const char *b, size_t bl)
{
    size_t i = 0, j = 0;
    while (i < al || j < bl) {
        int ca = i < al ? (unsigned char)a[i] : 0, cb = j < bl ? (unsigned char)b[j] : 0;
        if (isdigit(ca) && isdigit(cb)) {
            size_t si = i, sj = j, li, lj;
            while (si < al && a[si] == '0') si++;
            while (sj < bl && b[sj] == '0') sj++;
            for (li = 0; si + li < al && isdigit((unsigned char)a[si + li]); li++) ;
            for (lj = 0; sj + lj < bl && isdigit((unsigned char)b[sj + lj]); lj++) ;
            if (li != lj) return li < lj ? -1 : 1;
            if (memcmp(a + si, b + sj, li)) return memcmp(a + si, b + sj, li) < 0 ? -1 : 1;
            i = si + li; j = sj + lj;
            continue;
        }
        if (ca != cb) {
            int oa = ca == '~' ? -1 : isalpha(ca) ? ca : ca ? ca + 256 : 0, ob = cb == '~' ? -1 : isalpha(cb) ? cb : cb ? cb + 256 : 0;
            return oa < ob ? -1 : 1;
        }
        i++; j++;
    }
    return 0;
}

/* plain text, skipping or folding as -d -f -i ask */
static int textcmp(const char *a, size_t al, const char *b, size_t bl, int flags)
{
    size_t i = 0, j = 0;
    for (;;) {
        int ca = -1, cb = -1;
        while (i < al) {
            int c = (unsigned char)a[i];
            if (((flags & K_DICT) && !isalnum(c) && !is_blank(c)) || ((flags & K_IGN) && !isprint(c))) { i++; continue; }
            ca = (flags & K_FOLD) ? toupper(c) : c;
            break;
        }
        while (j < bl) {
            int c = (unsigned char)b[j];
            if (((flags & K_DICT) && !isalnum(c) && !is_blank(c)) || ((flags & K_IGN) && !isprint(c))) { j++; continue; }
            cb = (flags & K_FOLD) ? toupper(c) : c;
            break;
        }
        if (ca < 0 || cb < 0) return ca == cb ? 0 : ca < 0 ? -1 : 1;
        if (ca != cb) return ca < cb ? -1 : 1;
        i++; j++;
    }
}

static int compare_keys(const struct sline *a, const struct sline *b)
{
    int i, n = nkeys ? nkeys : 1;
    for (i = 0; i < n; i++) {
        struct skey whole = { ~0UL, 0, ~0UL, 0, gflags, 0 };
        const struct skey *k = nkeys ? &keys[i] : &whole;
        const char *pa = a->p, *pb = b->p, *ea = a->p + a->len, *eb = b->p + b->len;
        int r, f = k->flags;
        if (nkeys) { pa = begfield(a, k); ea = limfield(a, k); pb = begfield(b, k); eb = limfield(b, k); if (ea < pa) ea = pa; if (eb < pb) eb = pb; }
        else if (f & K_BLANK) { while (pa < ea && is_blank(*pa)) pa++; while (pb < eb && is_blank(*pb)) pb++; }
        if (f & K_NUM) r = numcmp(pa, ea - pa, pb, eb - pb);
        else if (f & K_GEN) r = gencmp(pa, ea - pa, pb, eb - pb);
        else if (f & K_HUM) r = humcmp(pa, ea - pa, pb, eb - pb);
        else if (f & K_MON) { int x = month_of(pa, ea - pa), y = month_of(pb, eb - pb); r = x < y ? -1 : x > y; }
        else if (f & K_VER) r = vercmp(pa, ea - pa, pb, eb - pb);
        else if (f & (K_DICT | K_FOLD | K_IGN)) r = textcmp(pa, ea - pa, pb, eb - pb, f);
        else {
            size_t la = ea - pa, lb = eb - pb;
            r = memcmp(pa, pb, la < lb ? la : lb);
            if (!r) r = la < lb ? -1 : la > lb;
            r = r < 0 ? -1 : r > 0;
        }
        if (r) return f & K_REV ? -r : r;
    }
    return 0;
}

static int compare_lines(const struct sline *a, const struct sline *b)
{
    int r = compare_keys(a, b);
    if (r || stable || unique) return r;
    {
        size_t m = a->len < b->len ? a->len : b->len;
        r = memcmp(a->p, b->p, m);
        if (!r) r = a->len < b->len ? -1 : a->len > b->len;
        r = r < 0 ? -1 : r > 0;
    }
    return gflags & K_REV ? -r : r;
}

static void msort(struct sline *v, struct sline *tmp, size_t n)
{
    size_t m = n / 2, i = 0, j = 0, k = 0;
    if (n < 2) return;
    msort(v, tmp, m);
    msort(v + m, tmp, n - m);
    while (i < m && j < n - m) tmp[k++] = compare_lines(&v[i], &v[m + j]) <= 0 ? v[i++] : v[m + j++];
    while (i < m) tmp[k++] = v[i++];
    while (j < n - m) tmp[k++] = v[m + j++];
    memcpy(v, tmp, n * sizeof *v);
}

/* F[.C][bdfghiMnRrV]: the field, the character in it (counted from 0 for a start), and the flags after them */
static unsigned long parse_pos(const char *s, const char **end, unsigned long *chr, int *blank, int *flags, int start)
{
    char *e;
    unsigned long w = strtoul(s, &e, 10);
    *chr = 0;
    if (e == s) die(2, "invalid number at field start: invalid count at start of '%s'", s);
    if (*e == '.') {
        s = e + 1;
        *chr = strtoul(s, &e, 10);
        if (e == s) die(2, "invalid number after '.'");
        if (start) { if (!*chr) die(2, "character offset is zero: invalid field specification"); (*chr)--; }
    }
    for (; *e && *e != ','; e++) {
        switch (*e) {
        case 'b': *blank = 1; break;
        case 'd': *flags |= K_DICT; break;
        case 'f': *flags |= K_FOLD; break;
        case 'g': *flags |= K_GEN; break;
        case 'h': *flags |= K_HUM; break;
        case 'i': *flags |= K_IGN; break;
        case 'M': *flags |= K_MON; break;
        case 'n': *flags |= K_NUM; break;
        case 'R': *flags |= K_RAND; break;
        case 'r': *flags |= K_REV; break;
        case 'V': *flags |= K_VER; break;
        default: die(2, "stray character in field spec: invalid field specification '%s'", s);
        }
    }
    *end = e;
    return w;
}

static int t_sort(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "ignore-leading-blanks", 0, 'b' }, { "dictionary-order", 0, 'd' }, { "ignore-case", 0, 'f' }, { "general-numeric-sort", 0, 'g' },
        { "human-numeric-sort", 0, 'h' }, { "ignore-nonprinting", 0, 'i' }, { "key", 1, 'k' }, { "month-sort", 0, 'M' },
        { "numeric-sort", 0, 'n' }, { "random-sort", 0, 'R' }, { "reverse", 0, 'r' }, { "version-sort", 0, 'V' },
        { "check", 2, 'c' }, { "merge", 0, 'm' }, { "output", 1, 'o' }, { "stable", 0, 's' }, { "unique", 0, 'u' },
        { "zero-terminated", 0, 'z' }, { "field-separator", 1, 't' }, { "buffer-size", 1, 'S' }, { "temporary-directory", 1, 'T' },
        { "parallel", 1, 'P' }, { "batch-size", 1, 'B' }, { "compress-program", 1, 'X' }, { "sort", 1, 'W' }, { NULL, 0, 0 } };
    const char *outfile = NULL;
    int c, check = 0, merge = 0, sep = '\n', i, st = 0;
    char *data = NULL;
    size_t total = 0, n = 0, cap = 0, k, *foff, *fline;
    struct sline *v = NULL, *tmp;
    usage_status = 2;
    opts_reset();
    while ((c = getopts(argc, argv, "bdfghik:MnRrVcCmo:suzt:S:T:y", lo)))
        switch (c) {
        case 'b': gflags |= K_BLANK; break;
        case 'd': gflags |= K_DICT; break;
        case 'f': gflags |= K_FOLD; break;
        case 'g': gflags |= K_GEN; break;
        case 'h': gflags |= K_HUM; break;
        case 'i': gflags |= K_IGN; break;
        case 'M': gflags |= K_MON; break;
        case 'n': gflags |= K_NUM; break;
        case 'R': gflags |= K_RAND; break;
        case 'r': gflags |= K_REV; break;
        case 'V': gflags |= K_VER; break;
        case 'c': case 'C': check = c == 'C' ? 2 : 1; break;
        case 'o': outfile = optarg; break;
        case 'm': merge = 1; break;
        case 's': stable = 1; break;
        case 'u': unique = 1; break;
        case 'z': sep = 0; break;
        case 't':
            if (!strcmp(optarg, "\\0")) tabch = 0;
            else if (strlen(optarg) != 1) die(2, "multi-character tab '%s'", optarg);
            else tabch = (unsigned char)optarg[0];
            break;
        case 'W':
            if (!strcmp(optarg, "numeric")) gflags |= K_NUM; else if (!strcmp(optarg, "general-numeric")) gflags |= K_GEN;
            else if (!strcmp(optarg, "human-numeric")) gflags |= K_HUM; else if (!strcmp(optarg, "month")) gflags |= K_MON;
            else if (!strcmp(optarg, "version")) gflags |= K_VER; else if (!strcmp(optarg, "random")) gflags |= K_RAND;
            else die(2, "invalid argument '%s' for '--sort'", optarg);
            break;
        case 'k': {
            struct skey *key;
            const char *e;
            unsigned long w, ew;
            int sb = 0, eb = 0;
            if (nkeys == 32) die(2, "too many keys");
            key = &keys[nkeys++];
            memset(key, 0, sizeof *key);
            w = parse_pos(optarg, &e, &key->schar, &sb, &key->flags, 1);
            if (!w) die(2, "field number is zero: invalid field specification '%s'", optarg);
            key->sword = w - 1;
            if (sb) key->flags |= K_BLANK;
            if (!key->sword && !key->schar) key->sword = ~0UL;
            if (*e == ',') {
                ew = parse_pos(e + 1, &e, &key->echar, &eb, &key->flags, 0);
                if (!ew) die(2, "field number is zero: invalid field specification '%s'", optarg);
                key->eword = ew - 1;
                key->eblank = eb;
            } else key->eword = ~0UL;
            break;
        }
        default: break;
        }
    for (i = 0; i < nkeys; i++)                                   /* a key with no flags of its own gets the global ones */
        if (!keys[i].flags && !keys[i].eblank) keys[i].flags = gflags;
    if (!nops) ops[nops++] = "-";
    foff = xmalloc((nops + 1) * sizeof *foff);
    fline = xmalloc((nops + 2) * sizeof *fline);
    for (i = 0; i < nops; i++) {
        char *d;
        size_t len;
        int fd = open_input(ops[i]);
        if (fd < 0) { say("cannot read: %s: %s", ops[i], strerror(errno)); return 2; }
        if (read_all(fd, &d, &len) < 0) { say("read failed: %s: %s", ops[i], strerror(errno)); return 2; }
        if (fd) close(fd);
        foff[i] = total;
        data = xrealloc(data, total + len + 2);
        memcpy(data + total, d, len);
        total += len;
        if (len && d[len - 1] != sep) data[total++] = sep;
        free(d);
    }
    /* lines point into data, which can move while it grows: so cut it up only now */
    for (k = 0, i = 0; k < total; ) {
        char *e = memchr(data + k, sep, total - k);
        while (i < nops && k >= foff[i]) fline[i++] = n;
        if (n == cap) { cap = cap ? cap * 2 : 1024; v = xrealloc(v, cap * sizeof *v); }
        v[n].p = data + k;
        v[n].len = e ? (size_t)(e - (data + k)) : total - k;
        n++;
        k += v[n - 1].len + 1;
    }
    while (i <= nops) fline[i++] = n;
    if (check) {
        for (k = 1; k < n; k++) {
            int r = compare_keys(&v[k - 1], &v[k]);
            if (r > 0 || (unique && !r)) {
                if (check == 1) say("%s:%lu: disorder: %.*s", ops[0], (unsigned long)k + 1, (int)v[k].len, v[k].p);
                return 1;
            }
        }
        return 0;
    }
    tmp = xmalloc((n + 1) * sizeof *tmp);
    if (gflags & K_RAND) {                                       /* a shuffle, not grouped by key like GNU's */
        for (k = n; k > 1; k--) {
            unsigned long long r;
            struct sline t;
            size_t j;
            getrandom(&r, sizeof r, 0);
            j = r % k;
            t = v[k - 1]; v[k - 1] = v[j]; v[j] = t;
        }
    } else if (merge) {
        struct sline *m = xmalloc((n + 1) * sizeof *m);
        size_t *head = xmalloc(nops * sizeof *head), cnt = 0;
        for (i = 0; i < nops; i++) head[i] = fline[i];
        for (;;) {
            int best = -1;
            for (i = 0; i < nops; i++)
                if (head[i] < fline[i + 1] && (best < 0 || compare_lines(&v[head[i]], &v[head[best]]) < 0)) best = i;
            if (best < 0) break;
            m[cnt++] = v[head[best]++];
        }
        v = m;
    } else msort(v, tmp, n);
    if (outfile && !freopen(outfile, "w", stdout)) { perr("open failed: %s", outfile); return 2; }
    for (k = 0; k < n; k++) {
        if (unique && k && !compare_keys(&v[k - 1], &v[k])) continue;
        fwrite(v[k].p, 1, v[k].len, stdout);
        putchar(sep);
    }
    return finish_stdout() ? 2 : st;
}

/* ---- helpers for the later tools ---- */

static int glob_match(const char *p, const char *s)
{
    for (; *p; p++, s++) {
        if (*p == '*') {
            while (p[1] == '*') p++;
            if (!p[1]) return 1;
            for (; *s; s++) if (glob_match(p + 1, s)) return 1;
            return glob_match(p + 1, s);
        }
        if (!*s) return 0;
        if (*p == '?') continue;
        if (*p == '[') {
            int neg = p[1] == '!' || p[1] == '^', ok = 0;
            const char *q = p + 1 + neg;
            if (*q == ']') { if (*s == ']') ok = 1; q++; }
            for (; *q && *q != ']'; q++) {
                if (q[1] == '-' && q[2] && q[2] != ']') { if ((unsigned char)*s >= (unsigned char)q[0] && (unsigned char)*s <= (unsigned char)q[2]) ok = 1; q += 2; }
                else if (*q == *s) ok = 1;
            }
            if (!*q || ok == neg) return 0;
            p = q;
            continue;
        }
        if (*p == '\\' && p[1]) p++;
        if (*p != *s) return 0;
    }
    return !*s;
}

/* ---- test [ ---- */

static char **targv;
static int targc, tpos;

static int test_or(void);

static int t_binop(const char *s)
{
    static const char *const names[] = { "=", "==", "!=", "<", ">", "-eq", "-ne", "-lt", "-le", "-gt", "-ge", "-nt", "-ot", "-ef", NULL };
    int i;
    for (i = 0; names[i]; i++) if (!strcmp(s, names[i])) return 1;
    return 0;
}

static long long t_int(const char *s)
{
    char *e;
    long long v;
    while (isspace((unsigned char)*s)) s++;
    errno = 0;
    v = strtoll(s, &e, 10);
    while (isspace((unsigned char)*e)) e++;
    if (e == s || *e) die(2, "%s: integer expression expected", s);
    return v;
}

static int t_unary(const char *op, const char *a)
{
    struct stat st;
    int r;
    if (!strcmp(op, "-n")) return *a != 0;
    if (!strcmp(op, "-z")) return *a == 0;
    if (!strcmp(op, "-t")) return isatty((int)t_int(a));
    if (!strcmp(op, "-h") || !strcmp(op, "-L")) return lstat(a, &st) == 0 && S_ISLNK(st.st_mode);
    r = stat(a, &st);
    if (op[1] == 'r') return access(a, R_OK) == 0;
    if (op[1] == 'w') return access(a, W_OK) == 0;
    if (op[1] == 'x') return access(a, X_OK) == 0;
    if (r < 0) return 0;
    switch (op[1]) {
    case 'e': return 1;
    case 'f': return S_ISREG(st.st_mode);
    case 'd': return S_ISDIR(st.st_mode);
    case 'b': return S_ISBLK(st.st_mode);
    case 'c': return S_ISCHR(st.st_mode);
    case 'p': return S_ISFIFO(st.st_mode);
    case 'S': return S_ISSOCK(st.st_mode);
    case 's': return st.st_size > 0;
    case 'u': return !!(st.st_mode & S_ISUID);
    case 'g': return !!(st.st_mode & S_ISGID);
    case 'k': return !!(st.st_mode & S_ISVTX);
    case 'O': return st.st_uid == geteuid();
    case 'G': return st.st_gid == getegid();
    case 'N': return st.st_mtime > st.st_atime || (st.st_mtime == st.st_atime && st.st_mtime_nsec > st.st_atime_nsec);
    }
    return 0;
}

static int t_isunary(const char *s)
{
    return s[0] == '-' && s[1] && !s[2] && strchr("nzthLebcdfgkprsuwxOGNS", s[1]);
}

static int t_binary(const char *a, const char *op, const char *b)
{
    struct stat x, y;
    if (!strcmp(op, "=") || !strcmp(op, "==")) return !strcmp(a, b);
    if (!strcmp(op, "!=")) return strcmp(a, b) != 0;
    if (!strcmp(op, "<")) return strcmp(a, b) < 0;
    if (!strcmp(op, ">")) return strcmp(a, b) > 0;
    if (!strcmp(op, "-nt") || !strcmp(op, "-ot")) {
        int ha = stat(a, &x) == 0, hb = stat(b, &y) == 0, nt = op[1] == 'n';
        if (!ha || !hb) return nt ? ha && !hb : hb && !ha;
        if (x.st_mtime != y.st_mtime) return nt ? x.st_mtime > y.st_mtime : x.st_mtime < y.st_mtime;
        return nt ? x.st_mtime_nsec > y.st_mtime_nsec : x.st_mtime_nsec < y.st_mtime_nsec;
    }
    if (!strcmp(op, "-ef")) return stat(a, &x) == 0 && stat(b, &y) == 0 && x.st_dev == y.st_dev && x.st_ino == y.st_ino;
    {
        long long l = t_int(a), r = t_int(b);
        if (!strcmp(op, "-eq")) return l == r;
        if (!strcmp(op, "-ne")) return l != r;
        if (!strcmp(op, "-lt")) return l < r;
        if (!strcmp(op, "-le")) return l <= r;
        if (!strcmp(op, "-gt")) return l > r;
        return l >= r;
    }
}

static int test_primary(void)
{
    char *a;
    if (tpos >= targc) die(2, "missing argument");
    a = targv[tpos];
    if (!strcmp(a, "(") && !(tpos + 2 < targc && t_binop(targv[tpos + 1]) && tpos + 3 >= targc)) {
        int v;
        tpos++;
        v = test_or();
        if (tpos >= targc || strcmp(targv[tpos], ")")) die(2, "expected ')'");
        tpos++;
        return v;
    }
    if (tpos + 2 < targc + 0 && t_binop(targv[tpos + 1])) {
        int v = t_binary(a, targv[tpos + 1], targv[tpos + 2]);
        tpos += 3;
        return v;
    }
    if (t_isunary(a) && tpos + 1 < targc) {
        int v = t_unary(a, targv[tpos + 1]);
        tpos += 2;
        return v;
    }
    tpos++;
    return *a != 0;
}

static int test_not(void)
{
    if (tpos < targc && !strcmp(targv[tpos], "!") && tpos + 1 < targc) {
        tpos++;
        return !test_not();
    }
    return test_primary();
}

static int test_and(void)
{
    int v = test_not();
    while (tpos < targc && !strcmp(targv[tpos], "-a")) { tpos++; v = test_not() && v; }
    return v;
}

static int test_or(void)
{
    int v = test_and();
    while (tpos < targc && !strcmp(targv[tpos], "-o")) { tpos++; v = test_and() || v; }
    return v;
}

static int t_test(int argc, char **argv)
{
    int v;
    targv = argv + 1; targc = argc - 1; tpos = 0;
    if (!strcmp(prog, "[")) {
        if (argc == 2 && !strcmp(argv[1], "--help")) { print_usage(); return 0; }
        if (argc == 2 && !strcmp(argv[1], "--version")) { printf("[ (rifle) " VERSION "\n"); return 0; }
        if (targc < 1 || strcmp(targv[targc - 1], "]")) die(2, "missing ']'");
        targc--;
    } else if (argc == 2 && !strcmp(argv[1], "--help")) { print_usage(); return 0; }
    else if (argc == 2 && !strcmp(argv[1], "--version")) { printf("test (rifle) " VERSION "\n"); return 0; }
    if (!targc) return 1;
    v = test_or();
    if (tpos < targc) die(2, "extra argument '%s'", targv[tpos]);
    return !v;
}

/* ---- printf ---- */

static int pf_status;

static unsigned pf_hex(const char *p, int max, int *n)
{
    unsigned v = 0;
    *n = 0;
    while (*n < max && isxdigit((unsigned char)p[*n])) {
        v = v * 16 + (isdigit((unsigned char)p[*n]) ? p[*n] - '0' : (p[*n] | 32) - 'a' + 10);
        (*n)++;
    }
    return v;
}

static void pf_utf8(unsigned c, char *out)
{
    if (c < 0x80) { *out++ = c; }
    else if (c < 0x800) { *out++ = 0xc0 | c >> 6; *out++ = 0x80 | (c & 63); }
    else if (c < 0x10000) { *out++ = 0xe0 | c >> 12; *out++ = 0x80 | (c >> 6 & 63); *out++ = 0x80 | (c & 63); }
    else { *out++ = 0xf0 | c >> 18; *out++ = 0x80 | (c >> 12 & 63); *out++ = 0x80 | (c >> 6 & 63); *out++ = 0x80 | (c & 63); }
    *out = 0;
}

/* p is just past the backslash. the bytes go to out, the return is how far we got, *stop is set by \c */
static const char *pf_esc(const char *p, int in_b, char *out, size_t *olen, int *stop)
{
    int n, k;
    unsigned v;
    *olen = 1;
    switch (*p) {
    case 'a': out[0] = 7; return p + 1;
    case 'b': out[0] = 8; return p + 1;
    case 'f': out[0] = 12; return p + 1;
    case 'n': out[0] = 10; return p + 1;
    case 'r': out[0] = 13; return p + 1;
    case 't': out[0] = 9; return p + 1;
    case 'v': out[0] = 11; return p + 1;
    case 'e': out[0] = 27; return p + 1;
    case '\\': out[0] = '\\'; return p + 1;
    case '"': if (!in_b) { out[0] = '"'; return p + 1; } break;
    case 'c': *stop = 1; *olen = 0; return p + 1;
    case '0': case '1': case '2': case '3': case '4': case '5': case '6': case '7':
        v = 0; n = 0;
        if (in_b && *p == '0') p++;
        for (k = 0; k < 3 && p[n] >= '0' && p[n] <= '7'; k++, n++) v = v * 8 + p[n] - '0';
        out[0] = v;
        return p + n;
    case 'x':
        v = pf_hex(p + 1, 2, &n);
        if (!n) break;
        out[0] = v;
        return p + 1 + n;
    case 'u': case 'U':
        v = pf_hex(p + 1, *p == 'u' ? 4 : 8, &n);
        if (!n) break;
        pf_utf8(v, out);
        *olen = strlen(out);
        return p + 1 + n;
    }
    out[0] = '\\';
    *olen = 1;
    return p;
}

static long long pf_num(const char *s, int is_unsigned)
{
    char *e;
    long long v;
    if (!s) return 0;
    if (*s == '\'' || *s == '"') return (unsigned char)s[1];
    errno = 0;
    v = is_unsigned ? (long long)strtoull(s, &e, 0) : strtoll(s, &e, 0);
    if (e == s) { say("'%s': expected a numeric value", s); pf_status = 1; return 0; }
    if (*e) { say("'%s': value not completely converted", s); pf_status = 1; }
    return v;
}

static void pf_quote(const char *s)
{
    int plain = 1;
    const char *p;
    if (!*s) { fputs("''", stdout); return; }
    for (p = s; *p; p++) if (!isprint((unsigned char)*p)) plain = 0;
    if (!plain) {
        fputs("$'", stdout);
        for (p = s; *p; p++) {
            unsigned char c = *p;
            if (c == '\n') fputs("\\n", stdout); else if (c == '\t') fputs("\\t", stdout);
            else if (c == '\'' || c == '\\') printf("\\%c", c);
            else if (c < 32 || c == 127) printf("\\%03o", c);
            else putchar(c);
        }
        putchar('\'');
        return;
    }
    for (p = s; *p; p++) if (!isalnum((unsigned char)*p) && !strchr("_-./:,%+=@~^", *p)) break;
    if (!*p) { fputs(s, stdout); return; }
    putchar('\'');
    for (p = s; *p; p++) { if (*p == '\'') fputs("'\\''", stdout); else putchar(*p); }
    putchar('\'');
}

static int t_printf(int argc, char **argv)
{
    const char *fmt;
    char **args;
    int nargs, ai = 0, a1 = 1;
    if (argc == 2 && !strcmp(argv[1], "--help")) { print_usage(); return 0; }
    if (argc == 2 && !strcmp(argv[1], "--version")) { printf("printf (rifle) " VERSION "\n"); return 0; }
    if (argc > 1 && !strcmp(argv[1], "--")) a1 = 2;
    if (a1 >= argc) { say("missing operand"); usage_error(); }
    fmt = argv[a1];
    args = argv + a1 + 1; nargs = argc - a1 - 1;
    for (;;) {
        const char *p = fmt;
        int used = 0, stop = 0;
        while (*p && !stop) {
            if (*p == '\\') {
                char b[8];
                size_t n;
                p = pf_esc(p + 1, 0, b, &n, &stop);
                fwrite(b, 1, n, stdout);
            } else if (*p != '%') putchar(*p++);
            else {
                char spec[64], conv;
                int k = 0, wstar = 0, pstar = 0;
                const char *arg;
                long long w = 0, pr = -1;
                p++;
                if (*p == '%') { putchar('%'); p++; continue; }
                spec[k++] = '%';
                while (*p && strchr("-+ #0'", *p) && k < 20) { if (*p != '\'') spec[k++] = *p; p++; }
                if (*p == '*') { wstar = 1; p++; if (ai < nargs) w = pf_num(args[ai++], 0); used++; }
                else while (isdigit((unsigned char)*p) && k < 40) spec[k++] = *p++;
                if (*p == '.') {
                    p++;
                    if (*p == '*') { pstar = 1; p++; if (ai < nargs) pr = pf_num(args[ai++], 0); used++; }
                    else { pr = 0; while (isdigit((unsigned char)*p)) pr = pr * 10 + *p++ - '0'; }
                }
                while (*p == 'l' || *p == 'h' || *p == 'L' || *p == 'j' || *p == 'z' || *p == 't') p++;
                conv = *p;
                if (!conv) { say("%.*s: invalid conversion specification", (int)(p - fmt), fmt); return 1; }
                p++;
                if (!strchr("diouxXeEfFgGaAcsbq", conv)) { say("%%%c: invalid conversion specification", conv); return 1; }
                used++;
                arg = ai < nargs ? args[ai++] : NULL;
                if (wstar) k += sprintf(spec + k, "%lld", w);
                if (pr >= 0 || pstar) { if (pr < 0) pr = 0; k += sprintf(spec + k, ".%lld", pr); }
                spec[k] = 0;
                if (strchr("di", conv)) { strcat(spec, "lld"); printf(spec, pf_num(arg, 0)); }
                else if (strchr("ouxX", conv)) { strcat(spec, "ll"); k = strlen(spec); spec[k] = conv; spec[k + 1] = 0; printf(spec, (unsigned long long)pf_num(arg, 1)); }
                else if (strchr("eEfFgGaA", conv)) {
                    double d = 0;
                    if (arg) {
                        char *e;
                        d = strtod(arg, &e);
                        if (e == arg) { say("'%s': expected a numeric value", arg); pf_status = 1; }
                        else if (*e) { say("'%s': value not completely converted", arg); pf_status = 1; }
                    }
                    k = strlen(spec); spec[k] = conv; spec[k + 1] = 0;
                    printf(spec, d);
                } else if (conv == 'c') { strcat(spec, "c"); printf(spec, arg ? (unsigned char)arg[0] : 0); }
                else if (conv == 's') { strcat(spec, "s"); printf(spec, arg ? arg : ""); }
                else if (conv == 'q') pf_quote(arg ? arg : "");
                else {
                    char *buf = xmalloc((arg ? strlen(arg) : 0) + 1), *o = buf;
                    const char *s = arg ? arg : "";
                    while (*s && !stop) {
                        if (*s == '\\') { char b[8]; size_t n; s = pf_esc(s + 1, 1, b, &n, &stop); memcpy(o, b, n); o += n; }
                        else *o++ = *s++;
                    }
                    *o = 0;
                    strcat(spec, "s");
                    printf(spec, buf);
                    free(buf);
                }
            }
        }
        if (stop || ai >= nargs || !used) break;
    }
    return finish_stdout() ? 1 : pf_status;
}

/* ---- expr ---- */

struct ev { int num; long long n; char *s; };

static char **eargv;
static int eargc, epos;

static int ev_true(const struct ev *v) { return v->num ? v->n != 0 : v->s[0] && !(strspn(v->s, "0") == strlen(v->s)); }
static void ev_str(struct ev *v) { if (v->num) { v->s = xmalloc(24); sprintf(v->s, "%lld", v->n); v->num = 0; } }
static int ev_isnum(struct ev *v)
{
    char *e;
    if (v->num) return 1;
    if (!*v->s) return 0;
    v->n = strtoll(v->s, &e, 10);
    if (*e || (!isdigit((unsigned char)v->s[0]) && v->s[0] != '-' && v->s[0] != '+')) return 0;
    return 1;
}
static long long ev_int(struct ev *v) { if (!ev_isnum(v)) die(2, "non-integer argument"); return v->n; }

/* a small BRE: . * [] \( \) \{ \} \+ \? \| ^ $ and backtracking through groups */
struct re { const char *p; const char *start[10], *stop[10]; int ng; };
struct cont { const char *after, *body; struct cont *next; int g, count, min, max; const char *at; };

static const char *re_close(const char *p)
{
    int d = 0;
    while (*p) {
        if (p[0] == '\\' && p[1]) {
            if (p[1] == '(') d++;
            else if (p[1] == ')') { if (!d) return p; d--; }
            p += 2;
        } else p++;
    }
    return p;
}

static const char *re_atom_end(const char *p)
{
    if (*p == '\\' && p[1] == '(') return re_close(p + 2) + 2;
    if (*p == '\\' && p[1]) return p + 2;
    if (*p == '[') {
        p++;
        if (*p == '^') p++;
        if (*p == ']') p++;
        while (*p && *p != ']') {
            if (*p == '[' && (p[1] == ':' || p[1] == '.' || p[1] == '=')) { const char *q = strstr(p + 2, p[1] == ':' ? ":]" : p[1] == '.' ? ".]" : "=]"); if (q) p = q + 1; }
            p++;
        }
        return *p ? p + 1 : p;
    }
    return p + 1;
}

static int re_class(const char *p, const char *end, int c)
{
    int neg = 0, ok = 0;
    p++;
    if (*p == '^') { neg = 1; p++; }
    for (; p < end - 1; p++) {
        if (*p == '[' && p[1] == ':') {
            const char *q = strstr(p + 2, ":]");
            char name[16];
            size_t l = q ? q - p - 2 : 0;
            if (q && l < sizeof name) {
                memcpy(name, p + 2, l); name[l] = 0;
                if ((!strcmp(name, "alpha") && isalpha(c)) || (!strcmp(name, "digit") && isdigit(c)) || (!strcmp(name, "alnum") && isalnum(c)) ||
                    (!strcmp(name, "upper") && isupper(c)) || (!strcmp(name, "lower") && islower(c)) || (!strcmp(name, "space") && isspace(c)) ||
                    (!strcmp(name, "punct") && ispunct(c)) || (!strcmp(name, "xdigit") && isxdigit(c)) || (!strcmp(name, "print") && isprint(c)) ||
                    (!strcmp(name, "blank") && (c == ' ' || c == '\t'))) ok = 1;
                p = q + 1;
                continue;
            }
        }
        if (p[1] == '-' && p + 2 < end - 1) { if (c >= (unsigned char)p[0] && c <= (unsigned char)p[2]) ok = 1; p += 2; }
        else if ((unsigned char)*p == c) ok = 1;
    }
    return ok != neg;
}

static int re_one(const char *atom, const char *aend, int c)
{
    if (!c) return 0;
    if (*atom == '.') return 1;
    if (*atom == '[') return re_class(atom, aend, c);
    if (*atom == '\\') return (unsigned char)atom[1] == c;
    return (unsigned char)*atom == c;
}

static const char *re_m(struct re *r, const char *p, const char *s, struct cont *k);

/* the next alternative of a group body, or NULL */
static const char *re_next_alt(const char *p)
{
    int d = 0;
    while (*p) {
        if (p[0] == '\\' && p[1]) {
            if (p[1] == '(') d++;
            else if (p[1] == ')') { if (!d) return NULL; d--; }
            else if (p[1] == '|' && !d) return p + 2;
            p += 2;
        } else p++;
    }
    return NULL;
}

static const char *re_group(struct re *r, const char *body, const char *s, struct cont *k)
{
    const char *alt;
    for (alt = body; alt; alt = re_next_alt(alt)) {
        const char *res = re_m(r, alt, s, k);
        if (res) return res;
    }
    return NULL;
}

static const char *re_m(struct re *r, const char *p, const char *s, struct cont *k)
{
    const char *aend, *rest;
    int min = 1, max = 1;
    if (!*p || (p[0] == '\\' && p[1] == '|')) {
        if (!k) return s;
        p = re_close(p);
    }
    if (p[0] == '\\' && p[1] == ')') {
        int cnt;
        if (!k) return s;
        cnt = k->count + 1;
        r->stop[k->g] = s;
        if (cnt < k->max && s != k->at) {
            struct cont nk = *k;
            const char *res, *os = r->start[k->g];
            nk.count = cnt; nk.at = s;
            r->start[k->g] = s;
            res = re_group(r, k->body, s, &nk);
            if (res) return res;
            r->start[k->g] = os;
        }
        if (cnt >= k->min) return re_m(r, k->after, s, k->next);
        return NULL;
    }
    if (*p == '$' && (!p[1] || (p[1] == '\\' && (p[2] == '|' || p[2] == ')')))) return *s ? NULL : re_m(r, p + 1, s, k);
    if (*p == '^' && p == r->p) return re_m(r, p + 1, s, k);
    aend = re_atom_end(p);
    rest = aend;
    if (*aend == '*') { min = 0; max = 1 << 30; rest = aend + 1; }
    else if (aend[0] == '\\' && aend[1] == '+') { min = 1; max = 1 << 30; rest = aend + 2; }
    else if (aend[0] == '\\' && aend[1] == '?') { min = 0; max = 1; rest = aend + 2; }
    else if (aend[0] == '\\' && aend[1] == '{') {
        char *e;
        min = strtol(aend + 2, &e, 10); max = min;
        if (*e == ',') { e++; max = isdigit((unsigned char)*e) ? (int)strtol(e, &e, 10) : 1 << 30; }
        rest = e + 2;
    }
    if (p[0] == '\\' && p[1] == '(') {
        struct cont nk;
        const char *res;
        nk.after = rest; nk.body = p + 2; nk.next = k; nk.g = ++r->ng; nk.count = 0; nk.min = min; nk.max = max; nk.at = s;
        if (max > 0) {
            r->start[nk.g] = s;
            res = re_group(r, nk.body, s, &nk);
            if (res) return res;
        }
        if (min == 0) return re_m(r, rest, s, k);
        return NULL;
    }
    {
        int n = 0;
        while (n < max && re_one(p, aend, (unsigned char)s[n])) n++;
        for (; n >= min; n--) {
            const char *res = re_m(r, rest, s + n, k);
            if (res) return res;
        }
    }
    return NULL;
}

static int re_match(const char *re, const char *s, struct ev *out)
{
    struct re r;
    const char *p = re, *e = NULL, *q;
    int has = 0;
    memset(&r, 0, sizeof r);
    r.p = re;
    for (;;) {
        r.ng = 0;
        e = re_m(&r, p, s, NULL);
        if (e) break;
        p = re_next_alt(p);
        if (!p) break;
    }
    for (q = re; *q; q++) { if (q[0] == '\\' && q[1] == '(') { has = 1; break; } if (q[0] == '\\' && q[1]) q++; }
    if (has) {
        out->num = 0;
        if (!e || !r.stop[1] || !r.start[1]) out->s = xstrdup("");
        else { out->s = xmalloc(r.stop[1] - r.start[1] + 1); memcpy(out->s, r.start[1], r.stop[1] - r.start[1]); out->s[r.stop[1] - r.start[1]] = 0; }
    } else { out->num = 1; out->n = e ? e - s : 0; }
    return e != NULL;
}

static struct ev ex_or(void);

static int ex_tok(const char *t) { return epos < eargc && !strcmp(eargv[epos], t); }

static struct ev ex_prim(void)
{
    struct ev v;
    if (epos >= eargc) die(2, "syntax error: missing argument");
    if (ex_tok("(")) {
        epos++;
        v = ex_or();
        if (!ex_tok(")")) die(2, epos >= eargc ? "syntax error: expecting ')' after '%s'" : "syntax error: expecting ')' instead of '%s'", eargv[epos < eargc ? epos : epos - 1]);
        epos++;
        return v;
    }
    if (ex_tok("match") && epos + 2 < eargc + 0) {
        struct ev r; v.num = 0;
        r.num = 0; r.s = eargv[epos + 1];
        v.s = eargv[epos + 2]; epos += 3;
        {
            struct ev out;
            re_match(v.s, r.s, &out);
            return out;
        }
    }
    if (ex_tok("substr") && epos + 3 < eargc + 0) {
        long long pos = atoll(eargv[epos + 2]), len = atoll(eargv[epos + 3]);
        const char *s = eargv[epos + 1];
        long long sl = strlen(s);
        v.num = 0;
        if (pos < 1 || len < 1 || pos > sl) v.s = xstrdup("");
        else { if (len > sl - pos + 1) len = sl - pos + 1; v.s = xmalloc(len + 1); memcpy(v.s, s + pos - 1, len); v.s[len] = 0; }
        epos += 4;
        return v;
    }
    if (ex_tok("index") && epos + 2 < eargc + 0) {
        const char *s = eargv[epos + 1], *c = eargv[epos + 2], *f = s + strcspn(s, c);
        v.num = 1; v.n = *f ? f - s + 1 : 0;
        epos += 3;
        return v;
    }
    if (ex_tok("length") && epos + 1 < eargc + 0) {
        v.num = 1; v.n = strlen(eargv[epos + 1]);
        epos += 2;
        return v;
    }
    if (ex_tok("+") && epos + 1 < eargc) epos++;
    v.num = 0; v.s = eargv[epos++];
    return v;
}

static struct ev ex_match(void)
{
    struct ev l = ex_prim();
    while (ex_tok(":")) {
        struct ev r, out;
        epos++;
        r = ex_prim();
        ev_str(&l); ev_str(&r);
        re_match(r.s, l.s, &out);
        l = out;
    }
    return l;
}

static struct ev ex_mul(void)
{
    struct ev l = ex_match();
    while (ex_tok("*") || ex_tok("/") || ex_tok("%")) {
        char op = eargv[epos++][0];
        struct ev r = ex_match();
        long long a = ev_int(&l), b = ev_int(&r);
        if (op != '*' && !b) die(2, "division by zero");
        l.num = 1;
        l.n = op == '*' ? a * b : op == '/' ? a / b : a % b;
    }
    return l;
}

static struct ev ex_add(void)
{
    struct ev l = ex_mul();
    while (ex_tok("+") || ex_tok("-")) {
        char op = eargv[epos++][0];
        struct ev r = ex_mul();
        long long a = ev_int(&l), b = ev_int(&r);
        l.num = 1;
        l.n = op == '+' ? a + b : a - b;
    }
    return l;
}

static struct ev ex_cmp(void)
{
    struct ev l = ex_add();
    while (ex_tok("=") || ex_tok("==") || ex_tok("!=") || ex_tok("<") || ex_tok("<=") || ex_tok(">") || ex_tok(">=")) {
        const char *op = eargv[epos++];
        struct ev r = ex_add();
        int c;
        if (ev_isnum(&l) && ev_isnum(&r)) c = l.n < r.n ? -1 : l.n > r.n;
        else { ev_str(&l); ev_str(&r); c = strcoll(l.s, r.s); }
        l.num = 1;
        if (!strcmp(op, "=") || !strcmp(op, "==")) l.n = c == 0;
        else if (!strcmp(op, "!=")) l.n = c != 0;
        else if (!strcmp(op, "<")) l.n = c < 0;
        else if (!strcmp(op, "<=")) l.n = c <= 0;
        else if (!strcmp(op, ">")) l.n = c > 0;
        else l.n = c >= 0;
    }
    return l;
}

static struct ev ex_and(void)
{
    struct ev l = ex_cmp();
    while (ex_tok("&")) {
        struct ev r;
        epos++;
        r = ex_cmp();
        if (!ev_true(&l) || !ev_true(&r)) { l.num = 1; l.n = 0; }
    }
    return l;
}

static struct ev ex_or(void)
{
    struct ev l = ex_and();
    while (ex_tok("|")) {
        struct ev r;
        epos++;
        r = ex_and();
        if (!ev_true(&l)) l = ev_true(&r) ? r : (struct ev){ 1, 0, NULL };
    }
    return l;
}

static int t_expr(int argc, char **argv)
{
    struct ev v;
    if (argc == 2 && !strcmp(argv[1], "--help")) { print_usage(); return 0; }
    if (argc == 2 && !strcmp(argv[1], "--version")) { printf("expr (rifle) " VERSION "\n"); return 0; }
    if (argc < 2) { say("missing operand"); usage_error(); }
    usage_status = 2;
    eargv = argv + 1; eargc = argc - 1; epos = 0;
    v = ex_or();
    if (epos < eargc) die(2, "syntax error: unexpected argument '%s'", eargv[epos]);
    if (v.num) printf("%lld\n", v.n); else printf("%s\n", v.s);
    return finish_stdout() ? 1 : !ev_true(&v);
}

/* ---- id groups ---- */

static int t_id(int argc, char **argv)
{
    static const struct opt lo[] = { { "user", 0, 'u' }, { "group", 0, 'g' }, { "groups", 0, 'G' }, { "name", 0, 'n' },
        { "real", 0, 'r' }, { "zero", 0, 'z' }, { NULL, 0, 0 } };
    int c, u = 0, g = 0, G = 0, n = 0, r = 0, z = 0, bad = 0, ngr, i, isgroups = !strcmp(prog, "groups");
    uid_t ruid, euid, uid;
    gid_t rgid, egid, gid, list[256];
    struct passwd *pw = NULL;
    opts_reset();
    while ((c = getopts(argc, argv, isgroups ? "" : "ugGnrzaZ", lo)))
        switch (c) {
        case 'u': u = 1; break; case 'g': g = 1; break; case 'G': G = 1; break; case 'n': n = 1; break;
        case 'r': r = 1; break; case 'z': z = 1; break; default: break;
        }
    if (isgroups) G = n = 1;
    if (u + g + G > 1) die(1, "cannot print \"only\" of more than one choice");
    if ((n || r) && !(u || g || G)) die(1, "cannot print only names or real IDs in default format");
    if (z && !(u || g || G)) die(1, "option --zero not permitted in default format");
    if (nops > 1 && !isgroups) extra_operand(ops[1]);
    do {
        const char *who = nops ? ops[isgroups ? bad : 0] : NULL;
        if (who) {
            pw = getpwnam(who);
            if (!pw) {
                unsigned long v;
                if (parse_ulong(who, &v)) pw = getpwuid(v);
            }
            if (!pw) { say("'%s': no such user", who); return 1; }
            ruid = euid = uid = pw->pw_uid; rgid = egid = gid = pw->pw_gid;
            ngr = 0;
            {
                FILE *gf = fopen("/etc/group", "r");
                char *gl = NULL;
                size_t gc = 0;
                list[ngr++] = gid;
                while (gf && getline(&gl, &gc, gf) > 0) {
                    char *f[4], *q = gl;
                    int k;
                    for (k = 0; k < 3; k++) { f[k] = q; q = strchr(q, ':'); if (!q) break; *q++ = 0; }
                    if (k < 3) continue;
                    f[3] = q;
                    q[strcspn(q, "\n")] = 0;
                    for (; f[3]; f[3] = q) {
                        q = strchr(f[3], ',');
                        if (q) *q++ = 0;
                        if (!strcmp(f[3], pw->pw_name) && ngr < 256 && (gid_t)atoi(f[2]) != gid) list[ngr++] = atoi(f[2]);
                    }
                }
                if (gf) fclose(gf);
            }
        } else {
            ruid = getuid(); euid = geteuid(); rgid = getgid(); egid = getegid();
            uid = r ? ruid : euid; gid = r ? rgid : egid;
            ngr = getgroups(256, list);
            if (ngr < 0) ngr = 0;
        }
        if (isgroups && nops) printf("%s : ", who);
        if (u) printf("%s", n ? user_name(uid) : (snprintf(NULL, 0, "") , ""));
        if (u && !n) printf("%u", uid);
        else if (g) { if (n) printf("%s", group_name(gid)); else printf("%u", gid); }
        else if (G) {
            int first = 1;
            gid_t main_g = who ? gid : egid;
            for (i = -1; i < ngr; i++) {
                gid_t x = i < 0 ? main_g : list[i];
                int j, dup = 0;
                if (i >= 0 && x == main_g) continue;
                for (j = 0; j < i; j++) if (list[j] == x) dup = 1;
                if (dup) continue;
                if (!first) putchar(isgroups || n ? ' ' : z ? 0 : ' ');
                first = 0;
                if (n) printf("%s", group_name(x)); else printf("%u", x);
            }
        } else if (!u) {
            printf("uid=%u(%s) gid=%u(%s)", ruid, user_name(ruid), rgid, group_name(rgid));
            if (euid != ruid) printf(" euid=%u(%s)", euid, user_name(euid));
            if (egid != rgid) printf(" egid=%u(%s)", egid, group_name(egid));
            printf(" groups=");
            {
                int first = 1;
                gid_t main_g = who ? gid : egid;
                for (i = -1; i < ngr; i++) {
                    gid_t x = i < 0 ? main_g : list[i];
                    int j, dup = 0;
                    if (i >= 0 && x == main_g) continue;
                    for (j = 0; j < i; j++) if (list[j] == x) dup = 1;
                    if (dup) continue;
                    printf("%s%u(%s)", first ? "" : ",", x, group_name(x));
                    first = 0;
                }
            }
        }
        putchar(z ? 0 : '\n');
        bad++;
    } while (isgroups && bad < nops);
    return finish_stdout() ? 1 : 0;
}
/* ---- md5sum sha*sum cksum sum ---- */

enum { A_MD5, A_SHA1, A_SHA224, A_SHA256, A_SHA384, A_SHA512, A_B2 };

static unsigned b2bits = 512;

struct hash {
    int alg;
    uint32_t s[8];
    uint64_t q[8];
    uint64_t len;
    unsigned char buf[128];
    size_t n;
};

#define ROL(x, n) (((x) << (n)) | ((x) >> (32 - (n))))
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
#define ROR64(x, n) (((x) >> (n)) | ((x) << (64 - (n))))

static const uint32_t k256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
    0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
    0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
    0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
    0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
    0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };

static const uint64_t k512[80] = {
    0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL, 0xe9b5dba58189dbbcULL, 0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL,
    0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL, 0xd807aa98a3030242ULL, 0x12835b0145706fbeULL, 0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL,
    0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL, 0xc19bf174cf692694ULL, 0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL,
    0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL, 0x2de92c6f592b0275ULL, 0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
    0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL, 0xb00327c898fb213fULL, 0xbf597fc7beef0ee4ULL, 0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL,
    0x06ca6351e003826fULL, 0x142929670a0e6e70ULL, 0x27b70a8546d22ffcULL, 0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL,
    0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL, 0x92722c851482353bULL, 0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL,
    0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL, 0xd192e819d6ef5218ULL, 0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
    0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL, 0x2748774cdf8eeb99ULL, 0x34b0bcb5e19b48a8ULL, 0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL,
    0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL, 0x748f82ee5defb2fcULL, 0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL, 0xc67178f2e372532bULL, 0xca273eceea26619cULL, 0xd186b8c721c0c207ULL,
    0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL, 0x06f067aa72176fbaULL, 0x0a637dc5a2c898a6ULL, 0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
    0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL, 0x431d67c49c100d4cULL, 0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL,
    0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL };

static void md5_block(struct hash *h, const unsigned char *p)
{
    static const int sh[64] = { 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
        4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21 };
    static uint32_t k[64];
    uint32_t m[16], a = h->s[0], b = h->s[1], c = h->s[2], d = h->s[3];
    int i;
    if (!k[0]) {
        static const uint32_t t[64] = { 0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
            0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821, 0xf61e2562, 0xc040b340,
            0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8, 0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed,
            0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a, 0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9,
            0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
            0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0,
            0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391 };
        memcpy(k, t, sizeof k);
    }
    for (i = 0; i < 16; i++) m[i] = p[i * 4] | p[i * 4 + 1] << 8 | p[i * 4 + 2] << 16 | (uint32_t)p[i * 4 + 3] << 24;
    for (i = 0; i < 64; i++) {
        uint32_t f, t;
        int g;
        if (i < 16) { f = (b & c) | (~b & d); g = i; }
        else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) & 15; }
        else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) & 15; }
        else { f = c ^ (b | ~d); g = (7 * i) & 15; }
        t = d; d = c; c = b;
        b = b + ROL(a + f + k[i] + m[g], sh[i]);
        a = t;
    }
    h->s[0] += a; h->s[1] += b; h->s[2] += c; h->s[3] += d;
}

static void sha1_block(struct hash *h, const unsigned char *p)
{
    uint32_t w[80], a = h->s[0], b = h->s[1], c = h->s[2], d = h->s[3], e = h->s[4];
    int i;
    for (i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | p[i * 4 + 1] << 16 | p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (i = 16; i < 80; i++) w[i] = ROL(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    for (i = 0; i < 80; i++) {
        uint32_t f, k, t;
        if (i < 20) { f = (b & c) | (~b & d); k = 0x5a827999; }
        else if (i < 40) { f = b ^ c ^ d; k = 0x6ed9eba1; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8f1bbcdc; }
        else { f = b ^ c ^ d; k = 0xca62c1d6; }
        t = ROL(a, 5) + f + e + k + w[i];
        e = d; d = c; c = ROL(b, 30); b = a; a = t;
    }
    h->s[0] += a; h->s[1] += b; h->s[2] += c; h->s[3] += d; h->s[4] += e;
}

static void sha256_block(struct hash *h, const unsigned char *p)
{
    uint32_t w[64], v[8];
    int i;
    for (i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | p[i * 4 + 1] << 16 | p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3), s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    memcpy(v, h->s, sizeof v);
    for (i = 0; i < 64; i++) {
        uint32_t t1 = v[7] + (ROR(v[4], 6) ^ ROR(v[4], 11) ^ ROR(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k256[i] + w[i];
        uint32_t t2 = (ROR(v[0], 2) ^ ROR(v[0], 13) ^ ROR(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
        v[7] = v[6]; v[6] = v[5]; v[5] = v[4]; v[4] = v[3] + t1; v[3] = v[2]; v[2] = v[1]; v[1] = v[0]; v[0] = t1 + t2;
    }
    for (i = 0; i < 8; i++) h->s[i] += v[i];
}

static void sha512_block(struct hash *h, const unsigned char *p)
{
    uint64_t w[80], v[8];
    int i, j;
    for (i = 0; i < 16; i++) { w[i] = 0; for (j = 0; j < 8; j++) w[i] = w[i] << 8 | p[i * 8 + j]; }
    for (i = 16; i < 80; i++) {
        uint64_t s0 = ROR64(w[i - 15], 1) ^ ROR64(w[i - 15], 8) ^ (w[i - 15] >> 7), s1 = ROR64(w[i - 2], 19) ^ ROR64(w[i - 2], 61) ^ (w[i - 2] >> 6);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    memcpy(v, h->q, sizeof v);
    for (i = 0; i < 80; i++) {
        uint64_t t1 = v[7] + (ROR64(v[4], 14) ^ ROR64(v[4], 18) ^ ROR64(v[4], 41)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k512[i] + w[i];
        uint64_t t2 = (ROR64(v[0], 28) ^ ROR64(v[0], 34) ^ ROR64(v[0], 39)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
        v[7] = v[6]; v[6] = v[5]; v[5] = v[4]; v[4] = v[3] + t1; v[3] = v[2]; v[2] = v[1]; v[1] = v[0]; v[0] = t1 + t2;
    }
    for (i = 0; i < 8; i++) h->q[i] += v[i];
}

static const uint64_t b2iv[8] = { 0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
    0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL, 0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL };
static const unsigned char b2sigma[10][16] = {
    { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 }, { 14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3 },
    { 11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4 }, { 7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8 },
    { 9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13 }, { 2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9 },
    { 12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11 }, { 13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10 },
    { 6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5 }, { 10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0 } };

static void b2_block(struct hash *h, const unsigned char *p, int last)
{
    uint64_t m[16], v[16];
    int i, r;
    for (i = 0; i < 16; i++) { int k; m[i] = 0; for (k = 7; k >= 0; k--) m[i] = m[i] << 8 | p[i * 8 + k]; }
    for (i = 0; i < 8; i++) { v[i] = h->q[i]; v[i + 8] = b2iv[i]; }
    v[12] ^= h->len;
    if (last) v[14] = ~v[14];
#define B2G(a, b, c, d, x, y) \
    v[a] += v[b] + (x); v[d] = ROR64(v[d] ^ v[a], 32); v[c] += v[d]; v[b] = ROR64(v[b] ^ v[c], 24); \
    v[a] += v[b] + (y); v[d] = ROR64(v[d] ^ v[a], 16); v[c] += v[d]; v[b] = ROR64(v[b] ^ v[c], 63);
    for (r = 0; r < 12; r++) {
        const unsigned char *s = b2sigma[r % 10];
        B2G(0, 4, 8, 12, m[s[0]], m[s[1]]) B2G(1, 5, 9, 13, m[s[2]], m[s[3]]) B2G(2, 6, 10, 14, m[s[4]], m[s[5]]) B2G(3, 7, 11, 15, m[s[6]], m[s[7]])
        B2G(0, 5, 10, 15, m[s[8]], m[s[9]]) B2G(1, 6, 11, 12, m[s[10]], m[s[11]]) B2G(2, 7, 8, 13, m[s[12]], m[s[13]]) B2G(3, 4, 9, 14, m[s[14]], m[s[15]])
    }
    for (i = 0; i < 8; i++) h->q[i] ^= v[i] ^ v[i + 8];
}

static size_t hash_bsize(int alg) { return alg >= A_SHA384 ? 128 : 64; }
static size_t hash_size(int alg) { static const size_t n[] = { 16, 20, 28, 32, 48, 64 }; return alg == A_B2 ? b2bits / 8 : n[alg]; }

static void hash_init(struct hash *h, int alg)
{
    static const uint32_t i224[8] = { 0xc1059ed8, 0x367cd507, 0x3070dd17, 0xf70e5939, 0xffc00b31, 0x68581511, 0x64f98fa7, 0xbefa4fa4 };
    static const uint32_t i256[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    static const uint64_t i384[8] = { 0xcbbb9d5dc1059ed8ULL, 0x629a292a367cd507ULL, 0x9159015a3070dd17ULL, 0x152fecd8f70e5939ULL,
        0x67332667ffc00b31ULL, 0x8eb44a8768581511ULL, 0xdb0c2e0d64f98fa7ULL, 0x47b5481dbefa4fa4ULL };
    static const uint64_t i512[8] = { 0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
        0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL, 0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL };
    memset(h, 0, sizeof *h);
    h->alg = alg;
    if (alg == A_MD5) { h->s[0] = 0x67452301; h->s[1] = 0xefcdab89; h->s[2] = 0x98badcfe; h->s[3] = 0x10325476; }
    else if (alg == A_SHA1) { h->s[0] = 0x67452301; h->s[1] = 0xefcdab89; h->s[2] = 0x98badcfe; h->s[3] = 0x10325476; h->s[4] = 0xc3d2e1f0; }
    else if (alg == A_SHA224) memcpy(h->s, i224, sizeof i224);
    else if (alg == A_SHA256) memcpy(h->s, i256, sizeof i256);
    else if (alg == A_SHA384) memcpy(h->q, i384, sizeof i384);
    else if (alg == A_B2) { memcpy(h->q, b2iv, sizeof b2iv); h->q[0] ^= 0x01010000 ^ (b2bits / 8); }
    else memcpy(h->q, i512, sizeof i512);
}

static void hash_block(struct hash *h, const unsigned char *p)
{
    switch (h->alg) {
    case A_MD5: md5_block(h, p); break;
    case A_SHA1: sha1_block(h, p); break;
    case A_SHA224: case A_SHA256: sha256_block(h, p); break;
    default: sha512_block(h, p); break;
    }
}

static void hash_add(struct hash *h, const void *data, size_t n)
{
    const unsigned char *p = data;
    size_t bs = hash_bsize(h->alg);
    if (h->alg == A_B2) {
        while (n) {
            if (h->n == 128) { h->len += 128; b2_block(h, h->buf, 0); h->n = 0; }
            { size_t take = 128 - h->n < n ? 128 - h->n : n; memcpy(h->buf + h->n, p, take); h->n += take; p += take; n -= take; }
        }
        return;
    }
    h->len += n;
    if (h->n) {
        size_t take = bs - h->n < n ? bs - h->n : n;
        memcpy(h->buf + h->n, p, take);
        h->n += take; p += take; n -= take;
        if (h->n == bs) { hash_block(h, h->buf); h->n = 0; }
    }
    while (n >= bs) { hash_block(h, p); p += bs; n -= bs; }
    if (n) { memcpy(h->buf, p, n); h->n = n; }
}

static void hash_end(struct hash *h, unsigned char *out)
{
    size_t bs = hash_bsize(h->alg), lenbytes = bs == 128 ? 16 : 8;
    uint64_t bits = h->len * 8;
    if (h->alg == A_B2) {
        size_t i;
        memset(h->buf + h->n, 0, 128 - h->n);
        h->len += h->n;
        b2_block(h, h->buf, 1);
        for (i = 0; i < b2bits / 8; i++) out[i] = h->q[i / 8] >> (8 * (i % 8));
        return;
    }
    unsigned char pad[144];
    size_t padn = (h->n < bs - lenbytes ? bs - lenbytes - h->n : 2 * bs - lenbytes - h->n), i;
    memset(pad, 0, sizeof pad);
    pad[0] = 0x80;
    for (i = 0; i < 8; i++) pad[padn + i + (lenbytes - 8)] = h->alg == A_MD5 ? bits >> (8 * i) : bits >> (56 - 8 * i);
    hash_add(h, pad, padn + lenbytes);
    {
        size_t n = hash_size(h->alg);
        for (i = 0; i < n; i++) {
            if (h->alg == A_MD5) out[i] = h->s[i / 4] >> (8 * (i % 4));
            else if (h->alg >= A_SHA384) out[i] = h->q[i / 8] >> (56 - 8 * (i % 8));
            else out[i] = h->s[i / 4] >> (24 - 8 * (i % 4));
        }
    }
}

static void hex_of(const unsigned char *d, size_t n, char *out)
{
    size_t i;
    for (i = 0; i < n; i++) sprintf(out + 2 * i, "%02x", d[i]);
}

static int hash_fd(int fd, int alg, char *hex)
{
    struct hash h;
    unsigned char buf[65536], d[64];
    ssize_t n;
    hash_init(&h, alg);
    while ((n = read(fd, buf, sizeof buf)) > 0) hash_add(&h, buf, n);
    if (n < 0) return -1;
    hash_end(&h, d);
    hex_of(d, hash_size(alg), hex);
    return 0;
}

static const char *const alg_names[] = { "MD5", "SHA1", "SHA224", "SHA256", "SHA384", "SHA512", "BLAKE2b" };

static const char *alg_tag(int alg, char *buf)
{
    if (alg == A_B2 && b2bits != 512) { sprintf(buf, "BLAKE2b-%u", b2bits); return buf; }
    return alg_names[alg];
}

static int t_digest(int argc, char **argv)
{
    static const struct opt lo[] = { { "binary", 0, 'b' }, { "text", 0, 't' }, { "check", 0, 'c' }, { "tag", 0, 'T' }, { "quiet", 0, 'q' },
        { "status", 0, 's' }, { "warn", 0, 'w' }, { "strict", 0, 'S' }, { "ignore-missing", 0, 'I' }, { "zero", 0, 'z' }, { "untagged", 0, 'U' }, { "length", 1, 'l' }, { NULL, 0, 0 } };
    int alg = !strcmp(prog, "b2sum") ? A_B2 : !strcmp(prog, "md5sum") ? A_MD5 : !strcmp(prog, "sha1sum") ? A_SHA1 : !strcmp(prog, "sha224sum") ? A_SHA224 :
        !strcmp(prog, "sha256sum") ? A_SHA256 : !strcmp(prog, "sha384sum") ? A_SHA384 : A_SHA512;
    int c, bin = 0, check = 0, tag = 0, quiet = 0, stat_only = 0, strict = 0, ignmiss = 0, zero = 0, bad = 0, i;
    char hex[130];
    opts_reset();
    while ((c = getopts(argc, argv, alg == A_B2 ? "btczwl:" : "btczw", lo)))
        switch (c) {
        case 'l': {
            unsigned long n;
            if (!parse_ulong(optarg, &n)) die(1, "invalid length: '%s'", optarg);
            if (n > 512) { say("invalid length: '%s'", optarg); die(1, "maximum digest length for 'BLAKE2b' is 512 bits"); }
            if (n % 8) { say("invalid length: '%s'", optarg); die(1, "length is not a multiple of 8"); }
            b2bits = n ? n : 512;
            break;
        }
        case 'b': bin = 1; break; case 't': bin = 0; break; case 'c': check = 1; break; case 'T': tag = 1; break;
        case 'q': quiet = 1; break; case 's': stat_only = 1; break; case 'S': strict = 1; break; case 'I': ignmiss = 1; break;
        case 'z': zero = 1; break; default: break;
        }
    if (!nops) ops[nops++] = "-";
    if (!check) {
        for (i = 0; i < nops; i++) {
            int fd = open_input(ops[i]);
            const char *name = ops[i];
            int esc = 0;
            if (fd < 0 || hash_fd(fd, alg, hex) < 0) { perr("%s", ops[i]); bad = 1; if (fd > 0) close(fd); continue; }
            if (fd) close(fd);
            if (!zero) {
                const char *s;
                for (s = name; *s; s++) if (*s == '\\' || *s == '\n') esc = 1;
                if (esc) putchar('\\');
            }
            if (tag) {
                { char tb[24]; printf("%s (", alg_tag(alg, tb)); }
                if (esc) { const char *s; for (s = name; *s; s++) fputs(*s == '\\' ? "\\\\" : *s == '\n' ? "\\n" : (char[]){ *s, 0 }, stdout); }
                else fputs(name, stdout);
                printf(") = %s", hex);
            } else {
                printf("%s %c", hex, bin ? '*' : ' ');
                if (esc) { const char *s; for (s = name; *s; s++) fputs(*s == '\\' ? "\\\\" : *s == '\n' ? "\\n" : (char[]){ *s, 0 }, stdout); }
                else fputs(name, stdout);
            }
            putchar(zero ? 0 : '\n');
        }
        return finish_stdout() ? 1 : bad;
    }
    {
        long fail = 0, unread = 0, improper = 0;
        for (i = 0; i < nops; i++) {
            FILE *f = !strcmp(ops[i], "-") ? stdin : fopen(ops[i], "r");
            char *line = NULL;
            size_t cap = 0;
            ssize_t n;
            long found = 0;
            if (!f) { perr("%s", ops[i]); bad = 1; continue; }
            while ((n = getline(&line, &cap, f)) >= 0) {
                char *p = line, *name, *want;
                char got[130];
                int fd, esc = 0, t = alg;
                if (n && line[n - 1] == '\n') line[--n] = 0;
                if (*p == '\\') { esc = 1; p++; }
                if (!*p || *p == '#') continue;
                {
                    int a;
                    size_t l = 0;
                    for (a = 0; a < 7; a++) {
                        l = strlen(alg_names[a]);
                        if (!strncmp(p, alg_names[a], l)) {
                            if (a == A_B2 && p[l] == '-') { l += strspn(p + l + 1, "0123456789") + 1; }
                            if (p[l] == ' ' && p[l + 1] == '(') { t = a; break; }
                        }
                    }
                    if (a < 7 && a == alg) {
                        char *close_p = strstr(p, ") = ");
                        if (!close_p) { improper++; continue; }
                        if (a == A_B2) { unsigned long nb = 512; if (p[7] == '-') nb = strtoul(p + 8, NULL, 10); if (nb > 512 || nb % 8 || !nb) { improper++; continue; } b2bits = nb; }
                        name = p + l + 2; *close_p = 0; want = close_p + 4;
                        goto have;
                    }
                }
                {
                    size_t hl = strspn(p, "0123456789abcdefABCDEF");
                    if (alg == A_B2 && hl && hl % 2 == 0 && hl <= 128 && p[hl] == ' ') b2bits = hl * 4;
                    if (hl != hash_size(alg) * 2 || p[hl] != ' ' || (p[hl + 1] != ' ' && p[hl + 1] != '*')) { improper++; continue; }
                    p[hl] = 0; want = p; name = p + hl + 2;
                }
have:
                found++;
                if (esc) {
                    char *r = name, *w = name;
                    while (*r) { if (*r == '\\' && r[1] == 'n') { *w++ = '\n'; r += 2; } else if (*r == '\\' && r[1] == '\\') { *w++ = '\\'; r += 2; } else *w++ = *r++; }
                    *w = 0;
                }
                fd = open_input(name);
                if (fd < 0) {
                    if (ignmiss && errno == ENOENT) continue;
                    fflush(stdout);
                    fprintf(stderr, "%s: %s: %s\n", prog, name, strerror(errno));
                    if (!stat_only) printf("%s: FAILED open or read\n", name);
                    unread++; continue;
                }
                if (hash_fd(fd, t, got) < 0) { perr("%s", name); unread++; if (fd) close(fd); continue; }
                if (fd) close(fd);
                {
                    size_t k;
                    int same = strlen(want) == strlen(got);
                    for (k = 0; same && got[k]; k++) if (tolower((unsigned char)want[k]) != got[k]) same = 0;
                    if (same) { if (!quiet && !stat_only) printf("%s: OK\n", name); }
                    else { fail++; if (!stat_only) printf("%s: FAILED\n", name); }
                }
            }
            free(line);
            if (f != stdin) fclose(f);
            if (!found) { if (!stat_only) say("%s: no properly formatted checksum lines found", ops[i]); bad = 1; }
        }
        fflush(stdout);
        if (!stat_only) {
            if (improper) say("WARNING: %ld line%s improperly formatted", improper, improper == 1 ? " is" : "s are");
            if (unread) say("WARNING: %ld listed file%s could not be read", unread, unread == 1 ? "" : "s");
            if (fail) say("WARNING: %ld computed checksum%s did NOT match", fail, fail == 1 ? "" : "s");
        }
        return finish_stdout() ? 1 : (bad || fail || unread || (strict && improper)) ? 1 : 0;
    }
}

static uint32_t crc_table[256];

static void crc_init(void)
{
    int i, j;
    for (i = 0; i < 256; i++) {
        uint32_t c = (uint32_t)i << 24;
        for (j = 0; j < 8; j++) c = c & 0x80000000 ? c << 1 ^ 0x04c11db7 : c << 1;
        crc_table[i] = c;
    }
}

static int t_cksum(int argc, char **argv)
{
    static const struct opt lo[] = { { "algorithm", 1, 'a' }, { "tag", 0, 'T' }, { "untagged", 0, 'U' }, { "binary", 0, 'b' }, { "text", 0, 't' }, { NULL, 0, 0 } };
    int c, bad = 0, i, mode = 0;
    const char *al = "crc";
    int issum = !strcmp(prog, "sum"), sysv = 0, implicit;
    opts_reset();
    while ((c = getopts(argc, argv, issum ? "rs" : "a:bt", lo)))
        switch (c) {
        case 'a': al = optarg; break; case 's': sysv = 1; break; default: break;
        }
    if (issum) al = sysv ? "sysv" : "bsd";
    if (!strcmp(al, "crc")) mode = 0; else if (!strcmp(al, "sysv")) mode = 1; else if (!strcmp(al, "bsd")) mode = 2;
    else {
        int a;
        for (a = 0; a < 6; a++) {
            char low[16];
            size_t k;
            for (k = 0; alg_names[a][k]; k++) low[k] = tolower((unsigned char)alg_names[a][k]);
            low[k] = 0;
            if (!strcmp(al, low)) {
                char **nv = xmalloc((argc + 2) * sizeof *nv);
                int n = 0, j;
                static const char *const progs[] = { "md5sum", "sha1sum", "sha224sum", "sha256sum", "sha384sum", "sha512sum" };
                nv[n++] = (char *)progs[a]; nv[n++] = "--tag";
                for (j = 0; j < nops; j++) nv[n++] = ops[j];
                nv[n] = NULL;
                prog = progs[a];
                opts_reset();
                return t_digest(n, nv);
            }
        }
        die(1, "invalid argument '%s' for '--algorithm'", al);
    }
    crc_init();
    implicit = !nops;
    if (!nops) ops[nops++] = "-";
    for (i = 0; i < nops; i++) {
        int fd = open_input(ops[i]);
        unsigned char buf[65536];
        ssize_t n, k;
        uint32_t crc = 0;
        unsigned long long len = 0, sum = 0;
        unsigned bsd = 0;
        if (fd < 0) { perr("%s", ops[i]); bad = 1; continue; }
        while ((n = read(fd, buf, sizeof buf)) > 0) {
            len += n;
            for (k = 0; k < n; k++) {
                if (mode == 0) crc = crc << 8 ^ crc_table[(crc >> 24 ^ buf[k]) & 255];
                else if (mode == 1) sum += buf[k];
                else { bsd = (bsd >> 1) + ((bsd & 1) << 15); bsd = (bsd + buf[k]) & 0xffff; }
            }
        }
        if (n < 0) { perr("%s", ops[i]); bad = 1; if (fd) close(fd); continue; }
        if (fd) close(fd);
        if (mode == 0) {
            unsigned long long l = len;
            for (; l; l >>= 8) crc = crc << 8 ^ crc_table[(crc >> 24 ^ (unsigned)(l & 255)) & 255];
            crc = ~crc;
            printf("%u %llu", crc, len);
        } else if (mode == 1) {
            unsigned r = (sum & 0xffff) + ((sum & 0xffffffff) >> 16);
            r = (r & 0xffff) + (r >> 16);
            printf("%u %llu", r, (len + (issum ? 511 : 511)) / 512);
        } else printf("%05u %5llu", bsd, (len + 1023) / 1024);
        if (!implicit && (!issum || nops > 1)) printf(" %s", ops[i]);
        putchar('\n');
    }
    return finish_stdout() ? 1 : bad;
}

/* ---- base64 base32 ---- */

static const char *base_alpha;
static int base_b32 = -1;

static int t_base(int argc, char **argv)
{
    static const struct opt lo[] = { { "decode", 0, 'd' }, { "wrap", 1, 'w' }, { "ignore-garbage", 0, 'i' }, { NULL, 0, 0 } };
    int b32 = base_b32 >= 0 ? base_b32 : !strcmp(prog, "base32"), c, dec = 0, ign = 0, bad = 0, col = 0;
    unsigned long wrap = 76;
    const char *alpha = base_alpha ? base_alpha : b32 ? "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567" : "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    int bits = b32 ? 5 : 6, grp = b32 ? 5 : 3, outc = b32 ? 8 : 4;
    unsigned char *d;
    size_t len, i;
    int fd;
    opts_reset();
    while ((c = getopts(argc, argv, "diw:", lo)))
        switch (c) {
        case 'd': dec = 1; break; case 'i': ign = 1; break;
        case 'w': if (!parse_ulong(optarg, &wrap)) die(1, "invalid wrap size: '%s'", optarg); break;
        default: break;
        }
    if (nops > 1) extra_operand(ops[1]);
    fd = open_input(nops ? ops[0] : "-");
    if (fd < 0) { perr("%s", ops[0]); return 1; }
    if (read_all(fd, (char **)&d, &len) < 0) { perr("read error"); return 1; }
    if (!dec) {
        for (i = 0; i < len; i += grp) {
            unsigned long long v = 0;
            size_t have = len - i < (size_t)grp ? len - i : (size_t)grp;
            int k, nchars = (int)((have * 8 + bits - 1) / bits);
            for (k = 0; k < grp; k++) v = v << 8 | (k < (int)have ? d[i + k] : 0);
            for (k = 0; k < outc; k++) {
                char ch = k < nchars ? alpha[(v >> ((outc - 1 - k) * bits)) & ((1 << bits) - 1)] : '=';
                if (wrap && col == (int)wrap) { putchar('\n'); col = 0; }
                putchar(ch); col++;
            }
        }
        if (col && wrap) putchar('\n');
    } else {
        unsigned long long acc = 0;
        int nb = 0, pad = 0;
        for (i = 0; i < len && !bad; i++) {
            const char *p;
            int k;
            if (d[i] == '\n') continue;
            if (d[i] == '=') {
                pad++;
                if (!nb || nb + pad > outc) { bad = 1; pad = 0; continue; }
                if (nb + pad == outc) goto flush;
                continue;
            }
            p = d[i] ? strchr(alpha, d[i]) : NULL;
            if (!p || pad) { if (ign) continue; bad = 1; break; }
            acc = acc << bits | (p - alpha);
            if (++nb == outc) {
                for (k = grp - 1; k >= 0; k--) putchar((acc >> (8 * k)) & 255);
                acc = 0; nb = 0;
            }
            continue;
flush:
            {
                int bytes = nb * bits / 8, rem = nb * bits % 8;
                if (rem >= bits || (acc & ((1ULL << rem) - 1))) bad = 1;
                for (k = bytes - 1; k >= 0; k--) putchar((acc >> (rem + 8 * k)) & 255);
                acc = 0; nb = 0; pad = 0;
            }
        }
        if (!bad && pad) bad = 1;
        if (nb) {
            int bytes = nb * bits / 8, rem = nb * bits % 8, k;
            if (rem >= bits || (acc & ((1ULL << rem) - 1))) bad = 1;
            for (k = bytes - 1; k >= 0; k--) putchar((acc >> (rem + 8 * k)) & 255);
        }
        if (bad) { fflush(stdout); say("invalid input"); return 1; }
    }
    return finish_stdout() ? 1 : 0;
}


/* ---- basenc ---- */

static void bn_out(unsigned long wrap, int *col, int ch)
{
    if (wrap && *col == (int)wrap) { putchar('\n'); *col = 0; }
    putchar(ch);
    (*col)++;
}

static int t_basenc(int argc, char **argv)
{
    static const struct opt lo[] = { { "base64", 0, 1 }, { "base64url", 0, 2 }, { "base32", 0, 3 }, { "base32hex", 0, 4 }, { "base16", 0, 5 },
        { "base2msbf", 0, 6 }, { "base2lsbf", 0, 7 }, { "z85", 0, 8 }, { "decode", 0, 'd' }, { "wrap", 1, 'w' }, { "ignore-garbage", 0, 'i' }, { NULL, 0, 0 } };
    static const char z85[] = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ.-:+=^!/*?&<>()[]{}@%$#";
    int c, kind = 0, dec = 0, ign = 0, col = 0, fd, bad = 0;
    unsigned long wrap = 76;
    unsigned char *d;
    size_t len, i;
    opts_reset();
    while ((c = getopts(argc, argv, "diw:", lo)))
        switch (c) {
        case 'd': dec = 1; break; case 'i': ign = 1; break;
        case 'w': if (!parse_ulong(optarg, &wrap)) die(1, "invalid wrap size: '%s'", optarg); break;
        default: if (c >= 1 && c <= 8) { kind = c; } break;
        }
    if (!kind) { say("missing encoding type"); usage_error(); }
    if (nops > 1) extra_operand(ops[1]);
    if (kind <= 4) {
        static const char *const al[] = { NULL, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/", "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_",
            "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567", "0123456789ABCDEFGHIJKLMNOPQRSTUV" };
        char *nv[8];
        int n = 0;
        nv[n++] = argv[0];
        if (dec) nv[n++] = "-d";
        if (ign) nv[n++] = "-i";
        { char w[24]; snprintf(w, sizeof w, "-w%lu", wrap); nv[n++] = strdup(w); }
        if (nops) nv[n++] = ops[0];
        nv[n] = NULL;
        base_alpha = al[kind];
        base_b32 = kind >= 3;
        opts_reset();
        return t_base(n, nv);
    }
    fd = open_input(nops ? ops[0] : "-");
    if (fd < 0) { perr("%s", ops[0]); return 1; }
    if (read_all(fd, (char **)&d, &len) < 0) { perr("read error"); return 1; }
    if (!dec) {
        if (kind == 8) {
            if (len % 4) { say("invalid input (length must be multiple of 4 characters)"); return 1; }
            for (i = 0; i < len; i += 4) {
                unsigned long v = (unsigned long)d[i] << 24 | d[i + 1] << 16 | d[i + 2] << 8 | d[i + 3];
                char t[5];
                int k;
                for (k = 4; k >= 0; k--) { t[k] = z85[v % 85]; v /= 85; }
                for (k = 0; k < 5; k++) bn_out(wrap, &col, t[k]);
            }
        } else for (i = 0; i < len; i++) {
            int k;
            if (kind == 5) { static const char hx[] = "0123456789ABCDEF"; bn_out(wrap, &col, hx[d[i] >> 4]); bn_out(wrap, &col, hx[d[i] & 15]); }
            else for (k = 0; k < 8; k++) bn_out(wrap, &col, '0' + (kind == 6 ? d[i] >> (7 - k) & 1 : d[i] >> k & 1));
        }
        if (col && wrap) putchar('\n');
        return finish_stdout() ? 1 : 0;
    }
    {
        unsigned long acc = 0;
        int nb = 0, per = kind == 5 ? 2 : kind == 8 ? 5 : 8;
        for (i = 0; i < len && !bad; i++) {
            int v = -1;
            unsigned char ch = d[i];
            if (ch == '\n') continue;
            if (kind == 5) v = isdigit(ch) ? ch - '0' : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : -1;
            else if (kind == 8) { const char *p = ch ? strchr(z85, ch) : NULL; v = p ? p - z85 : -1; }
            else v = ch == '0' || ch == '1' ? ch - '0' : -1;
            if (v < 0) { if (ign) continue; bad = 1; break; }
            if (kind == 8) acc = acc * 85 + v; else if (kind == 5) acc = acc << 4 | v; else acc = kind == 6 ? acc << 1 | v : acc | (unsigned long)v << nb;
            if (++nb == per) {
                if (kind == 8) { int k; for (k = 3; k >= 0; k--) putchar(acc >> (8 * k) & 255); }
                else putchar(acc & 255);
                acc = 0; nb = 0;
            }
        }
        if (nb && !bad) bad = 1;
        if (bad) { fflush(stdout); say("invalid input"); return 1; }
    }
    return finish_stdout() ? 1 : 0;
}

/* ---- shred ---- */

static void rnd_fill(unsigned char *b, size_t n)
{
    static int fd = -2;
    size_t got = 0;
    if (fd == -2) fd = open("/dev/urandom", O_RDONLY);
    while (fd >= 0 && got < n) { ssize_t r = read(fd, b + got, n - got); if (r <= 0) break; got += r; }
    while (got < n) b[got++] = (unsigned char)rand();
}

static int shred_pass(int fd, unsigned long long size, const unsigned char *pat, int plen, int rnd, int exact)
{
    unsigned char buf[65536];
    unsigned long long done = 0;
    size_t i;
    if (lseek(fd, 0, SEEK_SET) < 0) return -1;
    while (done < size || (!exact && done == 0 && !size)) {
        size_t n = size - done < sizeof buf ? size - done : sizeof buf;
        if (!n) break;
        if (rnd) rnd_fill(buf, n); else for (i = 0; i < n; i++) buf[i] = pat[(done + i) % plen];
        if (write(fd, buf, n) != (ssize_t)n) return -1;
        done += n;
    }
    return fsync(fd);
}

static int t_shred(int argc, char **argv)
{
    static const struct opt lo[] = { { "force", 0, 'f' }, { "iterations", 1, 'n' }, { "size", 1, 's' }, { "remove", 2, 'u' }, { "verbose", 0, 'v' },
        { "exact", 0, 'x' }, { "zero", 0, 'z' }, { "random-source", 1, 1000 }, { NULL, 0, 0 } };
    static const unsigned char pats[][3] = { { 0x55, 0x55, 0x55 }, { 0xaa, 0xaa, 0xaa }, { 0x92, 0x49, 0x24 }, { 0x49, 0x24, 0x92 }, { 0x24, 0x92, 0x49 },
        { 0x6d, 0xb6, 0xdb }, { 0xb6, 0xdb, 0x6d }, { 0xdb, 0x6d, 0xb6 }, { 0x00, 0x00, 0x00 }, { 0xff, 0xff, 0xff }, { 0x11, 0x11, 0x11 },
        { 0x22, 0x22, 0x22 }, { 0x33, 0x33, 0x33 }, { 0x44, 0x44, 0x44 }, { 0x66, 0x66, 0x66 }, { 0x77, 0x77, 0x77 }, { 0x88, 0x88, 0x88 },
        { 0x99, 0x99, 0x99 }, { 0xbb, 0xbb, 0xbb }, { 0xcc, 0xcc, 0xcc }, { 0xdd, 0xdd, 0xdd }, { 0xee, 0xee, 0xee } };
    int c, force = 0, remove_ = 0, verbose = 0, exact = 0, zero = 0, bad = 0, i;
    unsigned long iters = 3;
    long long fsize = -1;
    opts_reset();
    while ((c = getopts(argc, argv, "fn:s:uvxz", lo)))
        switch (c) {
        case 'f': force = 1; break; case 'v': verbose = 1; break; case 'x': exact = 1; break; case 'z': zero = 1; break; case 'u': remove_ = 1; break;
        case 'n': if (!parse_ulong(optarg, &iters)) die(1, "invalid number of passes: '%s'", optarg); break;
        case 's': { unsigned long n; char *e; n = strtoul(optarg, &e, 10); if (e == optarg) die(1, "invalid file size: '%s'", optarg);
            if (*e == 'K') n *= 1024; else if (*e == 'M') n <<= 20; else if (*e == 'G') n <<= 30; else if (*e == 'k') n *= 1000; else if (*e && *e != 'c') die(1, "invalid file size: '%s'", optarg);
            fsize = n; break; }
        default: break;
        }
    if (!nops) { say("missing file operand"); usage_error(); }
    for (i = 0; i < nops; i++) {
        const char *f = ops[i];
        int fd, p, total, isstd = !strcmp(f, "-");
        struct stat st;
        unsigned long long size;
        if (isstd) fd = 1;
        else {
            fd = open(f, O_WRONLY);
            if (fd < 0 && force && errno == EACCES) { chmod(f, 0600); fd = open(f, O_WRONLY); }
            if (fd < 0) { say("%s: failed to open for writing: %s", f, strerror(errno)); bad = 1; continue; }
        }
        if (fstat(fd, &st) < 0) { perr("%s: failed to stat", f); bad = 1; continue; }
        size = fsize >= 0 ? (unsigned long long)fsize : S_ISREG(st.st_mode) ? (unsigned long long)st.st_size : 0;
        if (!exact && fsize < 0 && size % st.st_blksize) size += st.st_blksize - size % st.st_blksize;
        total = iters + zero;
        for (p = 1; p <= total; p++) {
            int rnd = p <= (int)iters, zp = !rnd;
            unsigned char z[3] = { 0, 0, 0 };
            const char *label = rnd ? "random" : "000000";
            unsigned char sel[3];
            if (rnd && iters > 3 && p != 1 && p != (int)iters) { memcpy(sel, pats[(p * 7) % 22], 3); rnd = 0; { static char lb[8]; snprintf(lb, sizeof lb, "%02x%02x%02x", sel[0], sel[1], sel[2]); label = lb; } }
            if (verbose) say("%s: pass %d/%d (%s)...", f, p, total, label);
            if (shred_pass(fd, size, zp ? z : sel, 3, rnd, exact) < 0) { say("%s: error writing at offset %llu: %s", f, size, strerror(errno)); bad = 1; break; }
        }
        if (!isstd) close(fd);
        if (remove_ && !isstd && !bad) {
            char dir[PATH_MAX], *sl, nm[PATH_MAX];
            size_t l;
            int k;
            if (verbose) say("%s: removing", f);
            snprintf(dir, sizeof dir, "%s", f);
            sl = strrchr(dir, '/');
            if (sl) sl[1] = 0; else dir[0] = 0;
            l = strlen(f) - (sl ? sl + 1 - dir : 0);
            { const char *base = sl ? f + (sl + 1 - dir) : f; char cur[PATH_MAX]; snprintf(cur, sizeof cur, "%s", f);
              for (; l > 0; l--) {
                  snprintf(nm, sizeof nm, "%s", dir);
                  for (k = 0; k < (int)l; k++) strcat(nm, "0");
                  if (!rename(cur, nm)) {
                      if (verbose) say("%s: renamed to %s", cur, nm);
                      snprintf(cur, sizeof cur, "%s", nm);
                  } else if (errno != EEXIST) break;
              }
              (void)base;
              if (unlink(cur) < 0) { say("%s: failed to remove: %s", cur, strerror(errno)); bad = 1; }
              else if (verbose) say("%s: removed", f); }
        }
    }
    return bad;
}

/* ---- dd ---- */

static unsigned long long dd_num(const char *s)
{
    unsigned long long v = 0, m;
    char *e;
    const char *x;
    if (!isdigit((unsigned char)*s)) die(1, "invalid number: '%s'", s);
    v = strtoull(s, &e, 10);
    for (;;) {
        m = 1;
        switch (*e) {
        case 'c': m = 1; e++; break; case 'w': m = 2; e++; break; case 'b': m = 512; e++; break;
        case 'k': case 'K': m = 1024; e++; if (*e == 'B') { m = 1000; e++; } break;
        case 'M': m = 1 << 20; e++; if (*e == 'B') { m = 1000000; e++; } break;
        case 'G': m = 1ULL << 30; e++; if (*e == 'B') { m = 1000000000; e++; } break;
        case 'T': m = 1ULL << 40; e++; break;
        default: break;
        }
        v *= m;
        if (*e == 'x') { x = e + 1; if (!isdigit((unsigned char)*x)) die(1, "invalid number: '%s'", s); v *= strtoull(x, &e, 10); continue; }
        break;
    }
    if (*e) die(1, "invalid number: '%s'", s);
    return v;
}

static int t_dd(int argc, char **argv)
{
    const char *in = NULL, *out = NULL;
    unsigned long long ibs = 512, obs = 512, count = ~0ULL, skip = 0, seek = 0, rin = 0, pin = 0, rout = 0, pout = 0, bytes = 0;
    int notrunc = 0, sync_ = 0, noerror = 0, ucase = 0, lcase = 0, swab = 0, excl = 0, nocreat = 0, status = 1, i, fi = 0, fo = 1;
    unsigned char *buf, *ob;
    size_t on = 0;
    int rc = 0;
    if (argc == 2 && !strcmp(argv[1], "--help")) { print_usage(); return 0; }
    if (argc == 2 && !strcmp(argv[1], "--version")) { printf("dd (rifle) " VERSION "\n"); return 0; }
    for (i = 1; i < argc; i++) {
        char *a = argv[i], *v = strchr(a, '=');
        if (!v) { say("unrecognized operand '%s'", a); usage_error(); }
        *v++ = 0;
        if (!strcmp(a, "if")) in = v; else if (!strcmp(a, "of")) out = v;
        else if (!strcmp(a, "bs")) { ibs = obs = dd_num(v); }
        else if (!strcmp(a, "ibs")) ibs = dd_num(v); else if (!strcmp(a, "obs")) obs = dd_num(v);
        else if (!strcmp(a, "count")) count = dd_num(v); else if (!strcmp(a, "skip") || !strcmp(a, "iseek")) skip = dd_num(v);
        else if (!strcmp(a, "seek") || !strcmp(a, "oseek")) seek = dd_num(v);
        else if (!strcmp(a, "status")) status = !strcmp(v, "none") ? 0 : !strcmp(v, "noxfer") ? 2 : 1;
        else if (!strcmp(a, "conv")) {
            char *t = v, *e;
            while (t) {
                e = strchr(t, ','); if (e) *e++ = 0;
                if (!strcmp(t, "notrunc")) notrunc = 1; else if (!strcmp(t, "sync")) sync_ = 1; else if (!strcmp(t, "noerror")) noerror = 1;
                else if (!strcmp(t, "ucase")) ucase = 1; else if (!strcmp(t, "lcase")) lcase = 1; else if (!strcmp(t, "swab")) swab = 1;
                else if (!strcmp(t, "excl")) excl = 1; else if (!strcmp(t, "nocreat")) nocreat = 1; else if (strcmp(t, "fsync") && strcmp(t, "fdatasync")) die(1, "invalid conversion: '%s'", t);
                t = e;
            }
        } else if (strcmp(a, "iflag") && strcmp(a, "oflag")) { say("unrecognized operand '%s=%s'", a, v); usage_error(); }
    }
    if (!ibs || !obs) die(1, "invalid number: '0'");
    if (in) { fi = open(in, O_RDONLY); if (fi < 0) { perr("failed to open '%s'", in); return 1; } }
    if (out) {
        int fl = O_WRONLY | (nocreat ? 0 : O_CREAT) | (excl ? O_EXCL : 0) | (notrunc || seek ? 0 : O_TRUNC);
        fo = open(out, fl, 0666);
        if (fo < 0) { perr("failed to open '%s'", out); return 1; }
    }
    buf = xmalloc(ibs); ob = xmalloc(obs + ibs);
    if (skip) {
        if (lseek(fi, skip * ibs, SEEK_CUR) < 0) {
            unsigned long long k;
            for (k = 0; k < skip; k++) { ssize_t r = read(fi, buf, ibs); if (r <= 0) break; }
        }
    }
    if (seek) {
        if (lseek(fo, seek * obs, SEEK_SET) < 0) perr("cannot seek '%s'", out ? out : "standard output");
    }
    while (count == ~0ULL || rin + pin < count) {
        ssize_t n = read(fi, buf, ibs);
        size_t k;
        if (n < 0) {
            perr("error reading '%s'", in ? in : "standard input");
            rc = 1;
            if (!noerror) break;
            if (status) { fprintf(stderr, "%llu+%llu records in\n%llu+%llu records out\n", rin, pin, rout, pout); }
            n = 0;
            if (sync_) n = 0;
            if (!sync_) continue;
        }
        if (n == 0 && !(sync_ && rc)) break;
        if ((unsigned long long)n < ibs) {
            pin++;
            if (sync_) { memset(buf + n, ucase || lcase ? ' ' : 0, ibs - n); n = ibs; }
        } else rin++;
        if (swab) for (k = 0; k + 1 < (size_t)n; k += 2) { unsigned char t = buf[k]; buf[k] = buf[k + 1]; buf[k + 1] = t; }
        if (ucase) for (k = 0; k < (size_t)n; k++) buf[k] = toupper(buf[k]);
        if (lcase) for (k = 0; k < (size_t)n; k++) buf[k] = tolower(buf[k]);
        memcpy(ob + on, buf, n); on += n;
        while (on >= obs) {
            if (write_all(fo, (char *)ob, obs) < 0) { perr("error writing '%s'", out ? out : "standard output"); return 1; }
            bytes += obs; rout++;
            memmove(ob, ob + obs, on - obs); on -= obs;
        }
    }
    if (on) {
        if (write_all(fo, (char *)ob, on) < 0) { perr("error writing '%s'", out ? out : "standard output"); return 1; }
        bytes += on; pout++;
    }
    if (out && !notrunc && seek) ftruncate(fo, seek * obs + bytes);
    if (status) {
        fprintf(stderr, "%llu+%llu records in\n%llu+%llu records out\n", rin, pin, rout, pout);
        if (status == 1) fprintf(stderr, "%llu bytes copied\n", bytes);
    }
    if (out && close(fo) < 0) { perr("closing output file"); return 1; }
    return rc;
}

/* ---- od ---- */

struct odfmt { char kind; int size; int width; };

static const char *const od_names[] = { "nul", "soh", "stx", "etx", "eot", "enq", "ack", "bel", "bs", "ht", "nl", "vt", "ff", "cr", "so", "si",
    "dle", "dc1", "dc2", "dc3", "dc4", "nak", "syn", "etb", "can", "em", "sub", "esc", "fs", "gs", "rs", "us", "sp" };

static int od_spec(const char *s, struct odfmt *f, int max)
{
    int n = 0;
    while (*s) {
        char k = *s++;
        int size = 0;
        if (n == max) die(1, "too many -t formats");
        if (k == 'a' || k == 'c') { f[n].kind = k; f[n].size = 1; f[n].width = 3; n++; continue; }
        if (!strchr("doux", k) && k != 'f') die(1, "invalid type string '%c'", k);
        if (isdigit((unsigned char)*s)) { size = strtol(s, (char **)&s, 10); }
        else if (*s == 'C') { size = 1; s++; } else if (*s == 'S') { size = 2; s++; } else if (*s == 'I') { size = 4; s++; } else if (*s == 'L') { size = 8; s++; }
        else if (*s == 'F' || *s == 'D') { size = *s == 'F' ? 4 : 8; s++; }
        else size = k == 'f' ? 8 : 4;
        if (k == 'f') { if (size != 4 && size != 8) die(1, "invalid type string 'f%d'", size); }
        else if (size != 1 && size != 2 && size != 4 && size != 8) die(1, "invalid type string '%c%d'", k, size);
        f[n].kind = k; f[n].size = size;
        if (k == 'f') f[n].width = size == 4 ? 15 : 24;
        else if (k == 'o') f[n].width = size == 1 ? 3 : size == 2 ? 6 : size == 4 ? 11 : 22;
        else if (k == 'x') f[n].width = size * 2;
        else if (k == 'u') f[n].width = size == 1 ? 3 : size == 2 ? 5 : size == 4 ? 10 : 20;
        else f[n].width = size == 1 ? 4 : size == 2 ? 6 : size == 4 ? 11 : 20;
        n++;
    }
    return n;
}

static void od_field(const struct odfmt *f, const unsigned char *p, size_t avail)
{
    unsigned long long v = 0;
    int i;
    unsigned char tmp[8] = { 0 };
    memcpy(tmp, p, avail < (size_t)f->size ? avail : (size_t)f->size);
    for (i = f->size - 1; i >= 0; i--) v = v << 8 | tmp[i];
    switch (f->kind) {
    case 'a': { int c = tmp[0] & 127; printf(" %*s", 3, c < 33 ? od_names[c] : c == 127 ? "del" : (char[]){ c, 0 }); break; }
    case 'c': {
        int c = tmp[0];
        char b[8];
        switch (c) {
        case 0: strcpy(b, "\\0"); break; case 7: strcpy(b, "\\a"); break; case 8: strcpy(b, "\\b"); break; case 12: strcpy(b, "\\f"); break;
        case 10: strcpy(b, "\\n"); break; case 13: strcpy(b, "\\r"); break; case 9: strcpy(b, "\\t"); break; case 11: strcpy(b, "\\v"); break;
        default: if (c >= 32 && c < 127) { b[0] = c; b[1] = 0; } else sprintf(b, "%03o", c);
        }
        printf(" %*s", 3, b);
        break;
    }
    case 'o': printf(" %0*llo", f->width, v); break;
    case 'x': printf(" %0*llx", f->width, v); break;
    case 'u': printf(" %*llu", f->width, v); break;
    case 'd': {
        long long sv = f->size == 1 ? (signed char)v : f->size == 2 ? (short)v : f->size == 4 ? (int)v : (long long)v;
        printf(" %*lld", f->width, sv);
        break;
    }
    case 'f': {
        if (f->size == 4) { float x; memcpy(&x, tmp, 4); printf(" %*.8g", f->width, (double)x); }
        else { double x; memcpy(&x, tmp, 8); printf(" %*.17g", f->width, x); }
        break;
    }
    }
}

static int t_od(int argc, char **argv)
{
    static const struct opt lo[] = { { "address-radix", 1, 'A' }, { "format", 1, 't' }, { "read-bytes", 1, 'N' }, { "skip-bytes", 1, 'j' },
        { "output-duplicates", 0, 'v' }, { "width", 2, 'w' }, { NULL, 0, 0 } };
    struct odfmt fm[16];
    int nf = 0, c, radix = 'o', dups = 0, i, fd, bad = 0;
    unsigned long width = 16, limit = ~0UL, skip = 0;
    unsigned char *data, *prev = NULL;
    size_t len = 0, pos;
    int starred = 0, aw;
    opts_reset();
    while ((c = getopts(argc, argv, "A:t:N:j:vw::abcdfhilosxCDFIL", lo)))
        switch (c) {
        case 'A': if (!strchr("doxn", optarg[0]) || optarg[1]) die(1, "invalid output address radix '%s'; it must be one character from [doxn]", optarg); radix = optarg[0]; break;
        case 't': nf += od_spec(optarg, fm + nf, 16 - nf); break;
        case 'N': if (!parse_ulong(optarg, &limit)) die(1, "invalid -N argument '%s'", optarg); break;
        case 'j': if (!parse_ulong(optarg, &skip)) die(1, "invalid -j argument '%s'", optarg); break;
        case 'v': dups = 1; break;
        case 'w': width = optarg ? strtoul(optarg, NULL, 10) : 32; if (!width) width = 16; break;
        case 'a': nf += od_spec("a", fm + nf, 16 - nf); break;
        case 'b': nf += od_spec("o1", fm + nf, 16 - nf); break;
        case 'c': nf += od_spec("c", fm + nf, 16 - nf); break;
        case 'd': nf += od_spec("u2", fm + nf, 16 - nf); break;
        case 'f': nf += od_spec("f4", fm + nf, 16 - nf); break;
        case 'h': case 'x': nf += od_spec("x2", fm + nf, 16 - nf); break;
        case 'i': nf += od_spec("d2", fm + nf, 16 - nf); break;
        case 'l': nf += od_spec("d8", fm + nf, 16 - nf); break;
        case 'o': nf += od_spec("o2", fm + nf, 16 - nf); break;
        case 's': nf += od_spec("d2", fm + nf, 16 - nf); break;
        default: break;
        }
    if (!nf) nf = od_spec("o2", fm, 16);
    {
        size_t cap = 0, got = 0;
        char *all = NULL;
        int k;
        if (!nops) ops[nops++] = "-";
        for (k = 0; k < nops; k++) {
            char *d;
            size_t l;
            fd = open_input(ops[k]);
            if (fd < 0) { perr("%s", ops[k]); bad = 1; continue; }
            if (read_all(fd, &d, &l) < 0) { perr("%s", ops[k]); bad = 1; continue; }
            if (fd) close(fd);
            if (got + l > cap) { cap = got + l; all = xrealloc(all, cap + 1); }
            memcpy(all + got, d, l); got += l; free(d);
        }
        data = (unsigned char *)all; len = got;
    }
    if (skip) { if (skip > len) skip = len; data += skip; len -= skip; }
    if (limit < len) len = limit;
    aw = radix == 'd' ? 7 : radix == 'x' ? 6 : 7;
    {
        int maxs = 1;
        for (i = 0; i < nf; i++) if (fm[i].size > maxs) maxs = fm[i].size;
        if (width % maxs) width = (width / maxs + 1) * maxs;
    }
    for (pos = 0; pos < len; pos += width) {
        size_t n = len - pos < width ? len - pos : width;
        int first = 1;
        if (!dups && prev && n == width && !memcmp(prev, data + pos, width)) {
            if (!starred) { puts("*"); starred = 1; }
            continue;
        }
        starred = 0;
        prev = data + pos;
        for (i = 0; i < nf; i++) {
            size_t k;
            if (first && radix != 'n') {
                if (radix == 'd') printf("%0*lu", aw, (unsigned long)(pos + skip));
                else if (radix == 'x') printf("%0*lx", aw, (unsigned long)(pos + skip));
                else printf("%0*lo", aw, (unsigned long)(pos + skip));
            } else if (radix != 'n') printf("%*s", aw, "");
            first = 0;
            for (k = 0; k < n; k += fm[i].size) od_field(&fm[i], data + pos + k, n - k);
            putchar('\n');
        }
    }
    if (radix != 'n') {
        unsigned long end = len + skip;
        if (radix == 'd') printf("%0*lu\n", aw, end); else if (radix == 'x') printf("%0*lx\n", aw, end); else printf("%0*lo\n", aw, end);
    }
    return finish_stdout() ? 1 : bad;
}
/* ---- ls ---- */

struct ent { char *name, *path, *link; struct stat st; int ok, linkok; struct stat lst; };

static struct {
    int all, almost, list, one, cols, across, comma, classify, slash, dir, inode, blocks, human, si, sortsz, sortt, sortu, sortc, rev, rec;
    int deref, derefcmd, numeric, noown, nogrp, unsorted, ver, ext, quote, escape, dirfirst, kib, full, nolist;
    int timestyle_iso, timestyle_long;
    unsigned width;
    const char *ignore[16]; int nignore;
    const char *hide[16]; int nhide;
} L;

static int ls_cmp(const void *a, const void *b)
{
    const struct ent *x = a, *y = b;
    int r = 0;
    if (L.dirfirst) {
        int dx = x->ok && S_ISDIR(x->st.st_mode), dy = y->ok && S_ISDIR(y->st.st_mode);
        if (dx != dy) return dx ? -1 : 1;
    }
    if (L.sortsz) r = y->st.st_size < x->st.st_size ? -1 : y->st.st_size > x->st.st_size;
    else if (L.sortt || L.sortu || L.sortc) {
        long sx, nx, sy, ny;
        if (L.sortu) { sx = x->st.st_atime; nx = x->st.st_atime_nsec; sy = y->st.st_atime; ny = y->st.st_atime_nsec; }
        else if (L.sortc) { sx = x->st.st_ctime; nx = x->st.st_ctime_nsec; sy = y->st.st_ctime; ny = y->st.st_ctime_nsec; }
        else { sx = x->st.st_mtime; nx = x->st.st_mtime_nsec; sy = y->st.st_mtime; ny = y->st.st_mtime_nsec; }
        r = sy < sx ? -1 : sy > sx ? 1 : ny < nx ? -1 : ny > nx;
    } else if (L.ver) r = vercmp(x->name, strlen(x->name), y->name, strlen(y->name));
    else if (L.ext) {
        const char *ex = strrchr(x->name, '.'), *ey = strrchr(y->name, '.');
        r = strcmp(ex ? ex : "", ey ? ey : "");
    }
    if (!r) r = strcmp(x->name, y->name);
    return L.rev ? -r : r;
}

static const char *ls_human(unsigned long long n, char *buf)
{
    static const char suf[] = " KMGTPE", sufsi[] = " kMGTPE";
    unsigned long long base = L.si ? 1000 : 1024, v = n;
    int i = 0;
    if (n < base) { sprintf(buf, "%llu", n); return buf; }
    while (v >= base && i < 6) { v /= base; i++; if (v < base) break; }
    {
        double d = (double)n;
        int k;
        for (k = 0; k < i; k++) d /= base;
        if (d < 10) { unsigned t = (unsigned)(d * 10 + 0.9999999); sprintf(buf, "%u.%u%c", t / 10, t % 10, (L.si ? sufsi : suf)[i]); if (t >= 100) sprintf(buf, "%u%c", t / 10, (L.si ? sufsi : suf)[i]); }
        else sprintf(buf, "%llu%c", (unsigned long long)(d + 0.9999999), (L.si ? sufsi : suf)[i]);
    }
    return buf;
}

static char ls_type(mode_t m)
{
    if (S_ISDIR(m)) return 'd'; if (S_ISLNK(m)) return 'l'; if (S_ISCHR(m)) return 'c'; if (S_ISBLK(m)) return 'b';
    if (S_ISFIFO(m)) return 'p'; if (S_ISSOCK(m)) return 's';
    return '-';
}

static char ls_mark(const struct ent *e)
{
    mode_t m = e->st.st_mode;
    if (S_ISDIR(m)) return L.classify || L.slash ? '/' : 0;
    if (!L.classify) return 0;
    if (S_ISLNK(m)) return '@'; if (S_ISFIFO(m)) return '|'; if (S_ISSOCK(m)) return '='; if (m & 0111) return '*';
    return 0;
}

static void ls_putname(const char *n)
{
    const char *p;
    if (L.quote) {
        putchar('"');
        for (p = n; *p; p++) { if (*p == '"' || *p == '\\') putchar('\\'); putchar(*p); }
        putchar('"');
    } else if (L.escape) {
        for (p = n; *p; p++) {
            unsigned char c = *p;
            if (c == ' ') fputs("\\ ", stdout); else if (c == '\\') fputs("\\\\", stdout); else if (c == '\n') fputs("\\n", stdout);
            else if (c == '\t') fputs("\\t", stdout); else if (c < 32 || c == 127) printf("\\%03o", c); else putchar(c);
        }
    } else fputs(n, stdout);
}

static size_t ls_namelen(const struct ent *e)
{
    size_t n = strlen(e->name);
    if (L.quote) n += 2;
    if (ls_mark(e)) n++;
    return n;
}

static void ls_time(const struct stat *st, char *out)
{
    time_t t = L.sortu ? st->st_atime : L.sortc ? st->st_ctime : st->st_mtime;
    long ns = L.sortu ? st->st_atime_nsec : L.sortc ? st->st_ctime_nsec : st->st_mtime_nsec;
    struct tm tm;
    time_t now = time(NULL);
    struct tm *g = localtime(&t);
    if (!g) { sprintf(out, "%lld", (long long)t); return; }
    tm = *g;
    if (L.full) strftime(out, 48, "%Y-%m-%d %H:%M:%S", &tm), sprintf(out + strlen(out), ".%09ld", ns), strftime(out + strlen(out), 8, " %z", &tm);
    else if (L.timestyle_long) strftime(out, 64, "%Y-%m-%d %H:%M", &tm);
    else if (L.timestyle_iso) strftime(out, 64, (t > now - 15778476 && t < now + 3600) ? "%m-%d %H:%M" : "%Y-%m-%d ", &tm);
    else if (t > now - 15778476 && t < now + 3600) strftime(out, 64, "%b %e %H:%M", &tm);
    else strftime(out, 64, "%b %e  %Y", &tm);
}

static void ls_mode(mode_t m, char *s)
{
    mode_string(m, s + 1);
    s[0] = ls_type(m);
}

static long long ls_blocks(const struct ent *e) { return e->st.st_blocks; }

static void ls_show(struct ent *v, int n, int dirtotal)
{
    int i;
    if (L.list) {
        size_t wl = 1, wu = 1, wg = 1, ws = 1, wi = 1, wb = 1;
        char **us = xmalloc((n + 1) * sizeof *us), **gs = xmalloc((n + 1) * sizeof *gs), **sz = xmalloc((n + 1) * sizeof *sz);
        long long total = 0;
        char buf[64];
        for (i = 0; i < n; i++) {
            struct ent *e = &v[i];
            size_t l;
            us[i] = gs[i] = sz[i] = NULL;
            if (!e->ok) continue;
            total += ls_blocks(e);
            l = snprintf(buf, sizeof buf, "%lu", (unsigned long)e->st.st_nlink); if (l > wl) wl = l;
            us[i] = xstrdup(L.numeric ? (snprintf(buf, sizeof buf, "%u", e->st.st_uid), buf) : user_name(e->st.st_uid));
            gs[i] = xstrdup(L.numeric ? (snprintf(buf, sizeof buf, "%u", e->st.st_gid), buf) : group_name(e->st.st_gid));
            if (strlen(us[i]) > wu) wu = strlen(us[i]);
            if (strlen(gs[i]) > wg) wg = strlen(gs[i]);
            if (S_ISCHR(e->st.st_mode) || S_ISBLK(e->st.st_mode)) {
                unsigned long d = e->st.st_rdev;
                snprintf(buf, sizeof buf, "%lu, %lu", (d >> 8) & 0xfff, (d & 0xff) | ((d >> 12) & 0xfff00));
            } else if (L.human) ls_human(e->st.st_size, buf);
            else snprintf(buf, sizeof buf, "%lld", (long long)e->st.st_size);
            sz[i] = xstrdup(buf);
            if (strlen(buf) > ws) ws = strlen(buf);
            l = snprintf(buf, sizeof buf, "%lu", (unsigned long)e->st.st_ino); if (l > wi) wi = l;
            if (L.human) ls_human(ls_blocks(e) * 512, buf); else snprintf(buf, sizeof buf, "%lld", (ls_blocks(e) * 512 + (L.kib || 1 ? 1023 : 0)) / 1024);
            l = strlen(buf); if (l > wb) wb = l;
        }
        if (dirtotal) {
            if (L.human) { ls_human(total * 512, buf); printf("total %s\n", buf); }
            else printf("total %lld\n", (total * 512 + 1023) / 1024);
        }
        for (i = 0; i < n; i++) {
            struct ent *e = &v[i];
            char mode[16], tm[64];
            char mk;
            if (!e->ok) { printf("? ?????????? ? ? ? ? ? %s\n", e->name); continue; }
            if (L.inode) printf("%*lu ", (int)wi, (unsigned long)e->st.st_ino);
            if (L.blocks) {
                if (L.human) ls_human(ls_blocks(e) * 512, buf); else snprintf(buf, sizeof buf, "%lld", (ls_blocks(e) * 512 + 1023) / 1024);
                printf("%*s ", (int)wb, buf);
            }
            ls_mode(e->st.st_mode, mode);
            ls_time(&e->st, tm);
            printf("%s %*lu", mode, (int)wl, (unsigned long)e->st.st_nlink);
            if (!L.noown) printf(" %-*s", (int)wu, us[i]);
            if (!L.nogrp) printf(" %-*s", (int)wg, gs[i]);
            printf(" %*s %s ", (int)ws, sz[i], tm);
            ls_putname(e->name);
            mk = ls_mark(e);
            if (mk && !S_ISLNK(e->st.st_mode)) putchar(mk);
            if (S_ISLNK(e->st.st_mode) && e->link) { fputs(" -> ", stdout); fputs(e->link, stdout); if (L.classify && e->linkok) { struct ent t = *e; t.st = e->lst; if (ls_mark(&t)) putchar(ls_mark(&t)); } }
            putchar('\n');
            free(us[i]); free(gs[i]); free(sz[i]);
        }
        free(us); free(gs); free(sz);
        return;
    }
    if (dirtotal && L.blocks) {
        long long total = 0;
        for (i = 0; i < n; i++) if (v[i].ok) total += ls_blocks(&v[i]);
        printf("total %lld\n", (total * 512 + 1023) / 1024);
    }
    if (L.comma) {
        size_t col = 0;
        for (i = 0; i < n; i++) {
            size_t l = ls_namelen(&v[i]) + 2;
            if (i && col + l + 0 > L.width) { putchar('\n'); col = 0; }
            if (i && col) putchar(' ');
            ls_putname(v[i].name);
            if (ls_mark(&v[i])) putchar(ls_mark(&v[i]));
            col += l;
            if (i + 1 < n) putchar(',');
        }
        if (n) putchar('\n');
        return;
    }
    if (L.cols || L.across) {
        size_t maxw = 0, ncols, nrows, r, c;
        for (i = 0; i < n; i++) {
            size_t l = ls_namelen(&v[i]) + (L.inode ? 8 : 0) + (L.blocks ? 5 : 0);
            if (l > maxw) maxw = l;
        }
        ncols = L.width / (maxw + 2);
        if (!ncols) ncols = 1;
        {
            size_t best = 1;
            size_t cand;
            for (cand = ncols < (size_t)n ? ncols : (size_t)n; cand >= 1; cand--) {
                size_t rows = (n + cand - 1) / cand, tot = 0, k, j;
                size_t *w = xmalloc(cand * sizeof *w);
                for (j = 0; j < cand; j++) w[j] = 0;
                for (k = 0; k < (size_t)n; k++) {
                    size_t cc = L.across ? k % cand : k / rows;
                    size_t l = ls_namelen(&v[k]) + (L.inode ? 8 : 0) + (L.blocks ? 5 : 0);
                    if (l > w[cc]) w[cc] = l;
                }
                for (j = 0; j < cand; j++) tot += w[j] + (j + 1 < cand ? 2 : 0);
                free(w);
                if (tot <= L.width || cand == 1) { best = cand; break; }
            }
            ncols = best;
        }
        nrows = (n + ncols - 1) / ncols;
        {
            size_t *w = xmalloc(ncols * sizeof *w);
            for (c = 0; c < ncols; c++) w[c] = 0;
            for (i = 0; i < n; i++) {
                size_t cc = L.across ? (size_t)i % ncols : (size_t)i / nrows, l = ls_namelen(&v[i]) + (L.inode ? 8 : 0) + (L.blocks ? 5 : 0);
                if (l > w[cc]) w[cc] = l;
            }
            for (r = 0; r < nrows; r++) {
                for (c = 0; c < ncols; c++) {
                    size_t idx = L.across ? r * ncols + c : c * nrows + r, used;
                    char mk;
                    if (idx >= (size_t)n) break;
                    if (L.inode) printf("%7lu ", (unsigned long)v[idx].st.st_ino);
                    if (L.blocks) printf("%4lld ", (ls_blocks(&v[idx]) * 512 + 1023) / 1024);
                    ls_putname(v[idx].name);
                    mk = ls_mark(&v[idx]);
                    if (mk) putchar(mk);
                    used = ls_namelen(&v[idx]) + (L.inode ? 8 : 0) + (L.blocks ? 5 : 0);
                    if (c + 1 < ncols && (L.across ? idx + 1 : idx + nrows) < (size_t)n) printf("%*s", (int)(w[c] - used + 2), "");
                }
                putchar('\n');
            }
            free(w);
        }
        return;
    }
    for (i = 0; i < n; i++) {
        char mk;
        if (L.inode) printf("%lu ", (unsigned long)v[i].st.st_ino);
        if (L.blocks) {
            char buf[32];
            if (L.human) ls_human(ls_blocks(&v[i]) * 512, buf); else snprintf(buf, sizeof buf, "%lld", (ls_blocks(&v[i]) * 512 + 1023) / 1024);
            printf("%s ", buf);
        }
        ls_putname(v[i].name);
        mk = ls_mark(&v[i]);
        if (mk) putchar(mk);
        putchar('\n');
    }
}

static int ls_ignored(const char *name)
{
    int i;
    for (i = 0; i < L.nignore; i++) if (glob_match(L.ignore[i], name)) return 1;
    return 0;
}

static void ls_stat(struct ent *e, int top)
{
    int follow = L.deref || (top && L.derefcmd);
    e->ok = (follow ? stat(e->path, &e->st) : lstat(e->path, &e->st)) == 0;
    if (!e->ok && follow) e->ok = lstat(e->path, &e->st) == 0;
    e->link = NULL; e->linkok = 0;
    if (e->ok && S_ISLNK(e->st.st_mode)) {
        char buf[PATH_MAX];
        ssize_t n = readlink(e->path, buf, sizeof buf - 1);
        if (n >= 0) { buf[n] = 0; e->link = xstrdup(buf); }
        if (L.list && L.classify) e->linkok = stat(e->path, &e->lst) == 0;
    }
}

static int ls_dir(const char *path, int header, int *first);

static int ls_dir(const char *path, int header, int *first)
{
    DIR *d = opendir(path);
    struct dirent *de;
    struct ent *v = NULL;
    int n = 0, cap = 0, i, bad = 0;
    if (!d) { perr("cannot open directory '%s'", path); return 1; }
    while ((de = readdir(d))) {
        struct ent *e;
        const char *nm = de->d_name;
        if (!L.all && !L.almost && nm[0] == '.') continue;
        if (L.almost && (!strcmp(nm, ".") || !strcmp(nm, ".."))) continue;
        if (!L.all && ls_ignored(nm)) continue;
        if (n == cap) { cap = cap ? cap * 2 : 64; v = xrealloc(v, cap * sizeof *v); }
        e = &v[n++];
        e->name = xstrdup(nm);
        e->path = xmalloc(strlen(path) + strlen(nm) + 2);
        sprintf(e->path, "%s%s%s", path, path[strlen(path) - 1] == '/' ? "" : "/", nm);
        ls_stat(e, 0);
        if (!e->ok) { perr("cannot access '%s'", e->path); bad = 1; }
    }
    closedir(d);
    if (!L.unsorted) qsort(v, n, sizeof *v, ls_cmp);
    if (header) { if (!*first) putchar('\n'); printf("%s:\n", path); }
    *first = 0;
    if (L.list || (L.blocks && 1)) ls_show(v, n, 1); else ls_show(v, n, 0);
    if (L.rec)
        for (i = 0; i < n; i++)
            if (v[i].ok && S_ISDIR(v[i].st.st_mode) && !(S_ISLNK(v[i].st.st_mode)) && strcmp(v[i].name, ".") && strcmp(v[i].name, ".."))
                bad |= ls_dir(v[i].path, 1, first);
    for (i = 0; i < n; i++) { free(v[i].name); free(v[i].path); free(v[i].link); }
    free(v);
    return bad;
}

static int t_tree(int argc, char **argv);

static int t_ls(int argc, char **argv)
{
    static const struct opt lo[] = { { "all", 0, 'a' }, { "almost-all", 0, 'A' }, { "classify", 2, 'F' }, { "directory", 0, 'd' }, { "inode", 0, 'i' },
        { "size", 0, 's' }, { "human-readable", 0, 'h' }, { "si", 0, 'H' + 256 }, { "reverse", 0, 'r' }, { "recursive", 0, 'R' }, { "dereference", 0, 'L' },
        { "dereference-command-line", 0, 'H' }, { "numeric-uid-gid", 0, 'n' }, { "no-group", 0, 'G' }, { "color", 2, 'C' + 256 }, { "full-time", 0, 'T' + 256 },
        { "group-directories-first", 0, 'g' + 256 }, { "sort", 1, 'o' + 256 }, { "time", 1, 't' + 256 }, { "ignore", 1, 'I' }, { "hide", 1, 'h' + 256 },
        { "quote-name", 0, 'Q' }, { "escape", 0, 'b' }, { "hide-control-chars", 0, 'q' }, { "width", 1, 'w' }, { "format", 1, 'f' + 256 },
        { "indicator-style", 1, 'i' + 256 }, { "time-style", 1, 'y' + 256 }, { "kibibytes", 0, 'k' }, { "file-type", 0, 'F' + 512 }, { NULL, 0, 0 } };
    int c, i, first = 1, bad = 0, nfiles = 0, ndirs = 0, tty = isatty(1);
    struct ent *files = NULL, *dirs = NULL;
    for (i = 1; i < argc && strcmp(argv[i], "--"); i++)
        if (!strcmp(argv[i], "--tree")) {      /* ls --tree is tree */
            memmove(argv + i, argv + i + 1, (argc - i) * sizeof *argv);
            return t_tree(argc - 1, argv);
        }
    memset(&L, 0, sizeof L);
    L.width = 80;
    {
        const char *w = getenv("COLUMNS");
        if (w && atoi(w) > 0) L.width = atoi(w);
    }
    L.one = !tty;
    L.cols = tty;
    opts_reset();
    while ((c = getopts(argc, argv, "aAlCx1FpdisShrRLHnogGtuUcvXkmqQbfw:I:T:", lo)))
        switch (c) {
        case 'a': L.all = 1; break; case 'A': L.almost = 1; break;
        case 'l': L.list = 1; L.cols = L.across = L.comma = 0; break;
        case 'o': L.list = 1; L.nogrp = 1; L.cols = 0; break;
        case 'g': L.list = 1; L.noown = 1; L.cols = 0; break;
        case 'n': L.list = 1; L.numeric = 1; L.cols = 0; break;
        case '1': L.one = 1; L.cols = L.across = L.comma = L.list = 0; break;
        case 'C': L.cols = 1; L.across = L.comma = L.list = 0; break;
        case 'x': L.across = 1; L.cols = 0; L.comma = 0; L.list = 0; break;
        case 'm': L.comma = 1; L.cols = L.across = L.list = 0; break;
        case 'F': L.classify = 1; break; case 'p': L.slash = 1; break; case 'd': L.dir = 1; break;
        case 'i': L.inode = 1; break; case 's': L.blocks = 1; break; case 'S': L.sortsz = 1; break;
        case 'h': L.human = 1; break; case 'H': L.derefcmd = 1; break; case 'H' + 256: L.human = L.si = 1; break;
        case 'r': L.rev = 1; break; case 'R': L.rec = 1; break; case 'L': L.deref = 1; break;
        case 'G': L.nogrp = 1; break; case 't': L.sortt = 1; break; case 'u': L.sortu = 1; break; case 'c': L.sortc = 1; break;
        case 'U': L.unsorted = 1; break; case 'v': L.ver = 1; break; case 'X': L.ext = 1; break;
        case 'k': L.kib = 1; break; case 'q': break; case 'Q': L.quote = 1; break; case 'b': L.escape = 1; break;
        case 'f': L.all = 1; L.unsorted = 1; L.list = 0; break;
        case 'w': L.width = strtoul(optarg, NULL, 10); break;
        case 'I': if (L.nignore < 16) L.ignore[L.nignore++] = optarg; break;
        case 'C' + 256: break;
        case 'T' + 256: L.full = 1; L.list = 1; L.cols = 0; break;
        case 'g' + 256: L.dirfirst = 1; break;
        case 'h' + 256: if (L.nignore < 16) L.ignore[L.nignore++] = optarg; break;
        case 'o' + 256:
            if (!strcmp(optarg, "size")) L.sortsz = 1; else if (!strcmp(optarg, "time")) L.sortt = 1; else if (!strcmp(optarg, "none")) L.unsorted = 1;
            else if (!strcmp(optarg, "version")) L.ver = 1; else if (!strcmp(optarg, "extension")) L.ext = 1; else if (strcmp(optarg, "name")) die(2, "invalid argument '%s' for '--sort'", optarg);
            break;
        case 't' + 256: if (!strcmp(optarg, "atime") || !strcmp(optarg, "access")) L.sortu = 1; else if (!strcmp(optarg, "ctime") || !strcmp(optarg, "status")) L.sortc = 1; break;
        case 'y' + 256: L.timestyle_iso = !strcmp(optarg, "iso"); L.timestyle_long = !strcmp(optarg, "long-iso"); if (!strcmp(optarg, "full-iso")) L.full = 1; break;
        case 'f' + 256:
            if (!strcmp(optarg, "long") || !strcmp(optarg, "verbose")) { L.list = 1; L.cols = 0; }
            else if (!strcmp(optarg, "commas")) { L.comma = 1; L.cols = 0; } else if (!strcmp(optarg, "across") || !strcmp(optarg, "horizontal")) { L.across = 1; L.cols = 0; }
            else if (!strcmp(optarg, "single-column")) { L.one = 1; L.cols = 0; } else if (!strcmp(optarg, "vertical")) L.cols = 1;
            break;
        case 'i' + 256: if (!strcmp(optarg, "slash")) L.slash = 1; else if (!strcmp(optarg, "classify")) L.classify = 1; break;
        case 'F' + 512: L.classify = 1; break;
        default: break;
        }
    if (L.list) L.one = 0;
    if (!nops) ops[nops++] = ".";
    for (i = 0; i < nops; i++) {
        struct ent e;
        e.name = ops[i]; e.path = ops[i];
        ls_stat(&e, 1);
        if (!e.ok) { perr("cannot access '%s'", ops[i]); bad = 2; continue; }
        if (S_ISDIR(e.st.st_mode) && !L.dir) { dirs = xrealloc(dirs, (ndirs + 1) * sizeof *dirs); dirs[ndirs++] = e; }
        else { files = xrealloc(files, (nfiles + 1) * sizeof *files); files[nfiles++] = e; }
    }
    if (!L.unsorted) { qsort(files, nfiles, sizeof *files, ls_cmp); qsort(dirs, ndirs, sizeof *dirs, ls_cmp); }
    if (nfiles) { ls_show(files, nfiles, 0); first = 0; }
    for (i = 0; i < ndirs; i++) {
        int r = ls_dir(dirs[i].path, nops > 1 || L.rec, &first);
        if (r && !bad) bad = 1;
        if (r && bad < 2) bad = r;
    }
    return finish_stdout() ? 2 : bad;
}

/* ---- stat ---- */

static const char *st_kind(mode_t m)
{
    if (S_ISREG(m)) return "regular file"; if (S_ISDIR(m)) return "directory"; if (S_ISLNK(m)) return "symbolic link";
    if (S_ISCHR(m)) return "character special file"; if (S_ISBLK(m)) return "block special file"; if (S_ISFIFO(m)) return "fifo";
    if (S_ISSOCK(m)) return "socket";
    return "weird file";
}

static void st_time(char *out, time_t t, long ns)
{
    struct tm *g = localtime(&t);
    if (!g) { sprintf(out, "%lld", (long long)t); return; }
    strftime(out, 40, "%Y-%m-%d %H:%M:%S", g);
    sprintf(out + strlen(out), ".%09ld", ns);
    strftime(out + strlen(out), 8, " %z", g);
}

static void st_perm(mode_t m, char *s) { mode_string(m, s + 1); s[0] = ls_type(m); }

static void st_quote(const char *s)
{
    const char *p;
    for (p = s; *p; p++) if (!isalnum((unsigned char)*p) && !strchr("_-./:,%+=@~^", *p)) break;
    if (!*p && *s) { fputs(s, stdout); return; }
    putchar('\'');
    for (p = s; *p; p++) { if (*p == '\'') fputs("'\\''", stdout); else putchar(*p); }
    putchar('\'');
}

static void st_format(const char *fmt, const char *name, const struct stat *st, int deref, int esc)
{
    const char *p;
    char b[64];
    for (p = fmt; *p; p++) {
        char flag = 0;
        int width = 0;
        if (esc && *p == '\\') {
            char eb[8];
            size_t en;
            int stop = 0;
            p = pf_esc(p + 1, 0, eb, &en, &stop) - 1;
            fwrite(eb, 1, en, stdout);
            continue;
        }
        if (*p != '%') { putchar(*p); continue; }
        p++;
        if (*p == '-' || *p == '0' || *p == '+' || *p == ' ' || *p == '#') flag = *p++;
        while (isdigit((unsigned char)*p)) width = width * 10 + *p++ - '0';
        switch (*p) {
        case '%': putchar('%'); break;
        case 'a': snprintf(b, sizeof b, "%o", st->st_mode & 07777); break;
        case 'A': st_perm(st->st_mode, b); break;
        case 'b': snprintf(b, sizeof b, "%lld", (long long)st->st_blocks); break;
        case 'B': strcpy(b, "512"); break;
        case 'd': snprintf(b, sizeof b, "%lu", (unsigned long)st->st_dev); break;
        case 'D': snprintf(b, sizeof b, "%lx", (unsigned long)st->st_dev); break;
        case 'f': snprintf(b, sizeof b, "%x", st->st_mode); break;
        case 'F': snprintf(b, sizeof b, "%s", st_kind(st->st_mode)); break;
        case 'g': snprintf(b, sizeof b, "%u", st->st_gid); break;
        case 'G': snprintf(b, sizeof b, "%s", group_name(st->st_gid)); break;
        case 'h': snprintf(b, sizeof b, "%lu", (unsigned long)st->st_nlink); break;
        case 'i': snprintf(b, sizeof b, "%lu", (unsigned long)st->st_ino); break;
        case 'm': strcpy(b, "/"); break;
        case 'n': snprintf(b, sizeof b, "%s", name); break;
        case 'N': {
            if (S_ISLNK(st->st_mode) && !deref) {
                char t[PATH_MAX];
                ssize_t n = readlink(name, t, sizeof t - 1);
                if (n >= 0) { t[n] = 0; st_quote(name); fputs(" -> ", stdout); st_quote(t); b[0] = 0; width = 0; break; }
            }
            st_quote(name); b[0] = 0; width = 0;
            break;
        }
        case 'o': strcpy(b, "4096"); break;
        case 's': snprintf(b, sizeof b, "%lld", (long long)st->st_size); break;
        case 't': snprintf(b, sizeof b, "%lx", (unsigned long)((st->st_rdev >> 8) & 0xfff)); break;
        case 'T': snprintf(b, sizeof b, "%lx", (unsigned long)((st->st_rdev & 0xff) | ((st->st_rdev >> 12) & 0xfff00))); break;
        case 'u': snprintf(b, sizeof b, "%u", st->st_uid); break;
        case 'U': snprintf(b, sizeof b, "%s", user_name(st->st_uid)); break;
        case 'w': strcpy(b, "-"); break;
        case 'W': strcpy(b, "0"); break;
        case 'x': st_time(b, st->st_atime, st->st_atime_nsec); break;
        case 'y': st_time(b, st->st_mtime, st->st_mtime_nsec); break;
        case 'z': st_time(b, st->st_ctime, st->st_ctime_nsec); break;
        case 'X': snprintf(b, sizeof b, "%ld", (long)st->st_atime); break;
        case 'Y': snprintf(b, sizeof b, "%ld", (long)st->st_mtime); break;
        case 'Z': snprintf(b, sizeof b, "%ld", (long)st->st_ctime); break;
        default: putchar('?'); b[0] = 0; width = 0; break;
        }
        if (b[0] || width) {
            if (flag == '-') printf("%-*s", width, b);
            else if (flag == '0' && strchr("abdDfghiosTtuWXYZ", *p)) printf("%0*s", width, b);
            else printf("%*s", width, b);
        }
        b[0] = 0;
    }
}

static int t_stat(int argc, char **argv)
{
    static const struct opt lo[] = { { "dereference", 0, 'L' }, { "format", 1, 'c' }, { "printf", 1, 'p' }, { "terse", 0, 't' }, { "file-system", 0, 'f' }, { NULL, 0, 0 } };
    int c, deref = 0, terse = 0, fsys = 0, i, bad = 0, nl = 1, esc = 0;
    const char *fmt = NULL;
    opts_reset();
    while ((c = getopts(argc, argv, "Lc:tf", lo)))
        switch (c) {
        case 'L': deref = 1; break; case 'c': fmt = optarg; break; case 'p': fmt = optarg; nl = 0; esc = 1; break;
        case 't': terse = 1; break; case 'f': fsys = 1; break; default: break;
        }
    if (!nops) missing_operand();
    for (i = 0; i < nops; i++) {
        struct stat st;
        if ((deref ? stat(ops[i], &st) : lstat(ops[i], &st)) < 0) { perr("cannot statx '%s'", ops[i]); bad = 1; continue; }
        if (fsys) {
            struct statfs f;
            if (statfs(ops[i], &f) < 0) { perr("cannot read file system information for '%s'", ops[i]); bad = 1; continue; }
            printf("  File: \"%s\"\n    ID: %lx Namelen: %ld     Type: ext2/ext3\nBlock size: %ld      Fundamental block size: %ld\nBlocks: Total: %lu   Free: %lu   Available: %lu\nInodes: Total: %lu   Free: %lu\n",
                   ops[i], 0UL, (long)f.f_namelen, (long)f.f_bsize, (long)f.f_bsize, (unsigned long)f.f_blocks, (unsigned long)f.f_bfree, (unsigned long)f.f_bavail,
                   (unsigned long)f.f_files, (unsigned long)f.f_ffree);
            continue;
        }
        if (fmt) { st_format(fmt, ops[i], &st, deref, esc); if (nl) putchar('\n'); continue; }
        if (terse) {
            printf("%s %lld %lld %x %u %u %lx %lu %lu %lx %lx %ld %ld %ld %d 4096\n", ops[i], (long long)st.st_size, (long long)st.st_blocks, st.st_mode, st.st_uid, st.st_gid,
                   (unsigned long)st.st_dev, (unsigned long)st.st_ino, (unsigned long)st.st_nlink, (unsigned long)((st.st_rdev >> 8) & 0xfff),
                   (unsigned long)((st.st_rdev & 0xff) | ((st.st_rdev >> 12) & 0xfff00)), (long)st.st_atime, (long)st.st_mtime, (long)st.st_ctime, 0);
            continue;
        }
        {
            char perm[16], a[48], m[48], ch[48];
            st_perm(st.st_mode, perm);
            st_time(a, st.st_atime, st.st_atime_nsec); st_time(m, st.st_mtime, st.st_mtime_nsec); st_time(ch, st.st_ctime, st.st_ctime_nsec);
            printf("  File: ");
            st_format("%N", ops[i], &st, deref, 0);
            printf("\n  Size: %-10lld\tBlocks: %-10lld IO Block: %-6d %s\n", (long long)st.st_size, (long long)st.st_blocks, 4096, st_kind(st.st_mode));
            printf("Device: %lu,%lu\tInode: %-10lu  Links: %lu", (unsigned long)(st.st_dev >> 8), (unsigned long)(st.st_dev & 255), (unsigned long)st.st_ino, (unsigned long)st.st_nlink);
            if (S_ISCHR(st.st_mode) || S_ISBLK(st.st_mode)) printf("     Device type: %lx,%lx", (unsigned long)((st.st_rdev >> 8) & 0xfff), (unsigned long)(st.st_rdev & 0xff));
            printf("\nAccess: (%04o/%s)  Uid: (%5u/%8s)   Gid: (%5u/%8s)\n", st.st_mode & 07777, perm, st.st_uid, user_name(st.st_uid), st.st_gid, group_name(st.st_gid));
            printf("Access: %s\nModify: %s\nChange: %s\n Birth: -\n", a, m, ch);
        }
    }
    return finish_stdout() ? 1 : bad;
}

/* ---- du ---- */

struct du { int all, human, si, sum, total, apparent, xdev, deref, zero, null; long depth; unsigned long long blk; dev_t dev; };
struct seen { dev_t d; ino_t i; };
static struct seen *du_seen;
static size_t du_nseen, du_cap;

static int du_hard(const struct stat *st)
{
    size_t i;
    if (st->st_nlink < 2) return 0;
    for (i = 0; i < du_nseen; i++) if (du_seen[i].d == st->st_dev && du_seen[i].i == st->st_ino) return 1;
    if (du_nseen == du_cap) { du_cap = du_cap ? du_cap * 2 : 256; du_seen = xrealloc(du_seen, du_cap * sizeof *du_seen); }
    du_seen[du_nseen].d = st->st_dev; du_seen[du_nseen].i = st->st_ino; du_nseen++;
    return 0;
}

static void du_print(const struct du *o, unsigned long long bytes, const char *name)
{
    char buf[32];
    if (o->human) { L.si = o->si; ls_human(bytes, buf); }
    else sprintf(buf, "%llu", o->blk == 1 ? bytes : (bytes + o->blk - 1) / o->blk);
    printf("%s\t%s%c", buf, name, o->null ? 0 : '\n');
}

static int du_walk(const struct du *o, const char *path, int level, int top, unsigned long long *out, int *bad)
{
    struct stat st;
    unsigned long long mine, sub = 0;
    if ((o->deref ? stat(path, &st) : lstat(path, &st)) < 0) { perr("cannot access '%s'", path); *bad = 1; return 0; }
    if (o->xdev && !top && st.st_dev != o->dev) return 0;
    if (du_hard(&st)) return 0;
    mine = o->apparent ? (S_ISDIR(st.st_mode) ? 0 : (unsigned long long)st.st_size) : (unsigned long long)st.st_blocks * 512;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        struct dirent *e;
        if (!d) { perr("cannot read directory '%s'", path); *bad = 1; }
        else {
            char **names = NULL;
            int n = 0, cap = 0, i;
            while ((e = readdir(d))) {
                if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
                if (n == cap) { cap = cap ? cap * 2 : 32; names = xrealloc(names, cap * sizeof *names); }
                names[n++] = xstrdup(e->d_name);
            }
            closedir(d);
            for (i = 0; i < n; i++) {
                char *child = xmalloc(strlen(path) + strlen(names[i]) + 2);
                unsigned long long got = 0;
                sprintf(child, "%s%s%s", path, path[strlen(path) - 1] == '/' ? "" : "/", names[i]);
                du_walk(o, child, level + 1, 0, &got, bad);
                sub += got;
                free(child); free(names[i]);
            }
            free(names);
        }
    }
    *out = mine + sub;
    if ((S_ISDIR(st.st_mode) ? 1 : o->all || top) && !o->sum && (o->depth < 0 || level <= o->depth)) du_print(o, *out, path);
    else if (o->sum && top) du_print(o, *out, path);
    return 0;
}

static int t_du(int argc, char **argv)
{
    static const struct opt lo[] = { { "all", 0, 'a' }, { "human-readable", 0, 'h' }, { "si", 0, 'H' }, { "summarize", 0, 's' }, { "total", 0, 'c' },
        { "apparent-size", 0, 'A' }, { "bytes", 0, 'b' }, { "max-depth", 1, 'd' }, { "one-file-system", 0, 'x' }, { "dereference", 0, 'L' },
        { "block-size", 1, 'B' }, { "null", 0, '0' }, { "separate-dirs", 0, 'S' }, { NULL, 0, 0 } };
    struct du o;
    int c, i, bad = 0;
    unsigned long long grand = 0;
    memset(&o, 0, sizeof o);
    o.depth = -1; o.blk = 1024;
    opts_reset();
    while ((c = getopts(argc, argv, "ahsckmbd:xLPB:0SH", lo)))
        switch (c) {
        case 'a': o.all = 1; break; case 'h': o.human = 1; break; case 'H': o.human = o.si = 1; break; case 's': o.sum = 1; break;
        case 'c': o.total = 1; break; case 'A': o.apparent = 1; break; case 'b': o.apparent = 1; o.blk = 1; break;
        case 'k': o.blk = 1024; break; case 'm': o.blk = 1 << 20; break; case 'x': o.xdev = 1; break; case 'L': o.deref = 1; break;
        case '0': o.null = 1; break;
        case 'd': o.depth = atol(optarg); break;
        case 'B': { unsigned long long v; if (parse_size(optarg, &v) < 0) die(1, "invalid -B argument '%s'", optarg); o.blk = v; break; }
        default: break;
        }
    if (!nops) ops[nops++] = ".";
    for (i = 0; i < nops; i++) {
        struct stat st;
        unsigned long long got = 0;
        if (o.xdev && stat(ops[i], &st) == 0) o.dev = st.st_dev;
        du_walk(&o, ops[i], 0, 1, &got, &bad);
        grand += got;
    }
    if (o.total) du_print(&o, grand, "total");
    return finish_stdout() ? 1 : bad;
}

/* ---- df ---- */

static int t_df(int argc, char **argv)
{
    static const struct opt lo[] = { { "human-readable", 0, 'h' }, { "si", 0, 'H' }, { "print-type", 0, 'T' }, { "all", 0, 'a' }, { "portability", 0, 'P' },
        { "block-size", 1, 'B' }, { "local", 0, 'l' }, { "inodes", 0, 'i' }, { "total", 0, 't' + 256 }, { NULL, 0, 0 } };
    int c, human = 0, kind = 0, all = 0, inodes = 0, bad = 0, any = 0, i;
    unsigned long long blk = 1024;
    FILE *f;
    char *line = NULL;
    size_t cap = 0;
    char **dev = NULL, **mnt = NULL, **typ = NULL;
    int n = 0, m = 0;
    opts_reset();
    while ((c = getopts(argc, argv, "hHTaPkB:lit", lo)))
        switch (c) {
        case 'h': human = 1; break; case 'H': human = 2; break; case 'T': kind = 1; break; case 'a': all = 1; break; case 'P': break;
        case 'k': blk = 1024; break; case 'l': break; case 'i': inodes = 1; break;
        case 'B': { unsigned long long v; if (parse_size(optarg, &v) < 0) die(1, "invalid --block-size argument '%s'", optarg); blk = v; break; }
        default: break;
        }
    f = fopen("/proc/self/mounts", "r");
    if (!f) { perr("cannot read table of mounted file systems"); return 1; }
    while (getline(&line, &cap, f) > 0) {
        char d[256], mp[256], t[64];
        {
            char *a = line, *b, *e;
            b = strchr(a, ' '); if (!b) continue; *b++ = 0;
            e = strchr(b, ' '); if (!e) continue; *e++ = 0;
            strncpy(d, a, 255); d[255] = 0; strncpy(mp, b, 255); mp[255] = 0;
            a = e; b = strchr(a, ' '); if (b) *b = 0;
            strncpy(t, a, 63); t[63] = 0;
        }
        if (m == n) { m = m ? m * 2 : 32; dev = xrealloc(dev, m * sizeof *dev); mnt = xrealloc(mnt, m * sizeof *mnt); typ = xrealloc(typ, m * sizeof *typ); }
        {
            char *o = mp, *w = mp;
            while (*o) { if (o[0] == '\\' && isdigit((unsigned char)o[1]) && isdigit((unsigned char)o[2]) && isdigit((unsigned char)o[3])) { *w++ = ((o[1] - '0') << 6) | ((o[2] - '0') << 3) | (o[3] - '0'); o += 4; } else *w++ = *o++; }
            *w = 0;
        }
        dev[n] = xstrdup(d); mnt[n] = xstrdup(mp); typ[n] = xstrdup(t); n++;
    }
    fclose(f);
    {
        int j, count = nops ? nops : n;
        for (j = 0; j < count; j++) {
            int idx = -1;
            struct statfs s;
            struct stat st;
            char sz[3][32], pct[8];
            if (nops) {
                struct stat ms;
                if (stat(ops[j], &st) < 0) { perr("%s", ops[j]); bad = 1; continue; }
                for (i = 0; i < n; i++) if (stat(mnt[i], &ms) == 0 && ms.st_dev == st.st_dev) idx = i;
                if (idx < 0) { say("%s: can't find mount point", ops[j]); bad = 1; continue; }
            } else idx = j;
            if (statfs(mnt[idx], &s) < 0) continue;
            if (!nops && !all && (s.f_blocks == 0 || !strcmp(typ[idx], "autofs"))) continue;
            if (!nops && !all) {
                int dup = 0, k;
                for (k = 0; k < idx; k++) if (!strcmp(dev[k], dev[idx]) && dev[idx][0] == '/') dup = 1;
                if (dup) continue;
            }
            if (!any) {
                if (inodes) printf("%-14s%s %9s %9s %9s %4s %s\n", "Filesystem", kind ? "Type          " : "", "Inodes", "IUsed", "IFree", "IUse%", "Mounted on");
                else if (human) printf("%-14s%s %5s %5s %5s %4s %s\n", "Filesystem", kind ? "Type          " : "", "Size", "Used", "Avail", "Use%", "Mounted on");
                else printf("%-14s%s %9s %9s %9s %4s %s\n", "Filesystem", kind ? "Type          " : "", blk == 1024 ? "1K-blocks" : "Blocks", "Used", "Available", "Use%", "Mounted on");
            }
            any = 1;
            if (inodes) {
                unsigned long long tot = s.f_files, fr = s.f_ffree, us = tot - fr;
                sprintf(pct, tot ? "%llu%%" : "-", tot ? (us * 100 + tot - 1) / tot : 0);
                printf("%-14s%s%s %9llu %9llu %9llu %4s %s\n", dev[idx], kind ? " " : "", kind ? typ[idx] : "", tot, us, fr, pct, mnt[idx]);
                continue;
            }
            {
                unsigned long long bs = s.f_bsize, tot = s.f_blocks * bs, fr = s.f_bfree * bs, av = s.f_bavail * bs, us = tot - fr;
                unsigned long long usedp = us + av ? (us * 100 + (us + av) - 1) / (us + av) : 0;
                if (human) {
                    L.si = human == 2;
                    ls_human(tot, sz[0]); ls_human(us, sz[1]); ls_human(av, sz[2]);
                } else {
                    sprintf(sz[0], "%llu", (tot + blk - 1) / blk); sprintf(sz[1], "%llu", (us + blk - 1) / blk); sprintf(sz[2], "%llu", av / blk);
                }
                if (tot) sprintf(pct, "%llu%%", usedp); else strcpy(pct, "-");
                if (kind) printf("%-14s %-13s", dev[idx], typ[idx]); else printf("%-14s", dev[idx]);
                if (human) printf(" %5s %5s %5s %4s %s\n", sz[0], sz[1], sz[2], pct, mnt[idx]);
                else printf(" %9s %9s %9s %4s %s\n", sz[0], sz[1], sz[2], pct, mnt[idx]);
            }
        }
    }
    return finish_stdout() ? 1 : bad;
}

/* ---- date ---- */

static int date_zone(char *o, const struct tm *tm)     /* +hh:mm */
{
    long m = labs(tm->tm_gmtoff) / 60;
    return sprintf(o, "%c%02ld:%02ld", tm->tm_gmtoff < 0 ? '-' : '+', m / 60, m % 60);
}
static int t_date(int argc, char **argv)
{
    static const struct opt lo[] = { { "date", 1, 'd' }, { "utc", 0, 'u' }, { "universal", 0, 'u' }, { "reference", 1, 'r' }, { "iso-8601", 2, 'I' },
        { "rfc-email", 0, 'R' }, { "rfc-2822", 0, 'R' }, { "set", 1, 's' }, { NULL, 0, 0 } };
    int c;
    const char *ds = NULL, *ref = NULL, *iso = NULL, *fmt = "%a %b %e %H:%M:%S %Z %Y";
    int rfc = 0, haveiso = 0;
    struct timespec ts;
    struct tm tm;
    char out[512], f2[512], *o;
    const char *p;
    opts_reset();
    while ((c = getopts(argc, argv, "d:ur:I::Rs:", lo)))
        switch (c) {
        case 'd': ds = optarg; break; case 'r': ref = optarg; break; case 'u': setenv("TZ", "UTC0", 1); break;
        case 'I': haveiso = 1; iso = optarg; break; case 'R': rfc = 1; break;
        case 's': die(1, "cannot set date: Operation not permitted"); break;
        default: break;
        }
    if (nops > 1) extra_operand(ops[1]);
    if (nops && ops[0][0] == '+') fmt = ops[0] + 1;
    else if (nops) die(1, "invalid date '%s'", ops[0]);
    if (ref) {
        struct stat st;
        if (stat(ref, &st) < 0) { perr("%s", ref); return 1; }
        ts.tv_sec = st.st_mtime; ts.tv_nsec = st.st_mtime_nsec;
    } else if (ds) {
        if (parse_date(ds, &ts) < 0) die(1, "invalid date '%s'", ds);
    } else clock_gettime(0, &ts);
    if (rfc) fmt = "%a, %d %b %Y %H:%M:%S %z";
    if (haveiso) {
        if (!iso || !strcmp(iso, "date")) fmt = "%Y-%m-%d";
        else if (!strcmp(iso, "hours")) fmt = "%Y-%m-%dT%H%z";
        else if (!strcmp(iso, "minutes")) fmt = "%Y-%m-%dT%H:%M%z";
        else if (!strcmp(iso, "seconds")) fmt = "%Y-%m-%dT%H:%M:%S%z";
        else if (!strcmp(iso, "ns")) fmt = "%Y-%m-%dT%H:%M:%S,%N%z";
        else die(1, "invalid argument '%s' for '--iso-8601'", iso);
    }
    if (!localtime(&ts.tv_sec)) die(1, "time %lld is out of range", (long long)ts.tv_sec);
    tm = *localtime(&ts.tv_sec);
    o = f2;
    for (p = fmt; *p && o < f2 + sizeof f2 - 24; p++) {
        if (p[0] == '%' && p[1] == 'N') { o += sprintf(o, "%09ld", ts.tv_nsec); p++; }
        else if (p[0] == '%' && p[1] == '%') { *o++ = '%'; *o++ = '%'; p++; }
        else if (p[0] == '%' && p[1] == ':' && p[2] == 'z') { o += date_zone(o, &tm); p += 2; }
        else if (p[0] == '%' && p[1] == 'z' && haveiso) { o += date_zone(o, &tm); p++; }
        else if (p[0] == '%' && p[1] == 'U') { o += sprintf(o, "%02d", (tm.tm_yday + 7 - tm.tm_wday) / 7); p++; }
        else if (p[0] == '%' && p[1] == 'W') { o += sprintf(o, "%02d", (tm.tm_yday + 7 - (tm.tm_wday + 6) % 7) / 7); p++; }
        else *o++ = *p;
    }
    *o = 0;
    if (!strftime(out, sizeof out, f2, &tm)) out[0] = 0;
    puts(out);
    return finish_stdout() ? 1 : 0;
}
/* ---- install ---- */

static int make_dirs(const char *path, mode_t mode, int verbose, int leaf_only_mode)
{
    char *p = xstrdup(path), *s;
    int r = 0;
    size_t n = strlen(p);
    while (n > 1 && p[n - 1] == '/') p[--n] = 0;
    for (s = p + 1; *s; s++) {
        if (*s != '/') continue;
        *s = 0;
        if (mkdir(p, 0777 & ~current_umask()) == 0 && verbose) printf("%s: creating directory '%s'\n", prog, p);
        *s = '/';
    }
    if (mkdir(p, mode) == 0) { if (verbose) printf("%s: creating directory '%s'\n", prog, p); if (leaf_only_mode) chmod(p, mode); }
    else if (errno != EEXIST) { perr("cannot create directory '%s'", p); r = 1; }
    free(p);
    return r;
}

static int t_install(int argc, char **argv)
{
    static const struct opt lo[] = { { "directory", 0, 'd' }, { "mode", 1, 'm' }, { "owner", 1, 'o' }, { "group", 1, 'g' }, { "verbose", 0, 'v' },
        { "preserve-timestamps", 0, 'p' }, { "target-directory", 1, 't' }, { "no-target-directory", 0, 'T' }, { "compare", 0, 'C' }, { "strip", 0, 's' }, { NULL, 0, 0 } };
    int c, dirmode = 0, mkparents = 0, verbose = 0, preserve = 0, notdir = 0, bad = 0, i, nsrc;
    mode_t mode = 0755;
    uid_t uid = -1; gid_t gid = -1;
    const char *tdir = NULL;
    char **srcs;
    opts_reset();
    while ((c = getopts(argc, argv, "dDm:o:g:cvpt:TCsb", lo)))
        switch (c) {
        case 'd': dirmode = 1; break; case 'D': mkparents = 1; break;
        case 'm': {
            struct change *ch = mode_compile(optarg);
            if (!ch) die(1, "invalid mode '%s'", optarg);
            mode = mode_apply(0, 0, 0, ch);
            break;
        }
        case 'o': if (lookup_user(optarg, &uid) < 0) die(1, "invalid user '%s'", optarg); break;
        case 'g': if (lookup_group(optarg, &gid) < 0) die(1, "invalid group '%s'", optarg); break;
        case 'v': verbose = 1; break; case 'p': preserve = 1; break; case 't': tdir = optarg; break; case 'T': notdir = 1; break;
        default: break;
        }
    if (dirmode) {
        if (!nops) { say("missing file operand"); usage_error(); }
        for (i = 0; i < nops; i++) {
            bad |= make_dirs(ops[i], mode, verbose, 1);
            if (uid != (uid_t)-1 || gid != (gid_t)-1) chown(ops[i], uid, gid);
        }
        return finish_stdout() ? 1 : bad;
    }
    if (!nops) { say("missing file operand"); usage_error(); }
    if (!tdir && nops == 1) { say("missing destination file operand after '%s'", ops[0]); usage_error(); }
    plan_dest(tdir, notdir, 1, &tdir, &srcs, &nsrc);
    for (i = 0; i < nsrc; i++) {
        struct cp o;
        char *dest = tdir ? dest_in(tdir, srcs[i]) : xstrdup(ops[nops - 1]), *dir;
        struct stat st;
        memset(&o, 0, sizeof o);
        o.follow_all = o.follow_top = 1; o.verbose = verbose; o.preserve = preserve; o.um = 0;
        if (stat(srcs[i], &st) < 0) { perr("cannot stat '%s'", srcs[i]); bad = 1; free(dest); continue; }
        if (S_ISDIR(st.st_mode)) { say("omitting directory '%s'", srcs[i]); bad = 1; free(dest); continue; }
        if (mkparents) {
            dir = xstrdup(dest);
            { char *sl = strrchr(dir, '/'); if (sl && sl != dir) { *sl = 0; bad |= make_dirs(dir, 0755, verbose, 0); } }
            free(dir);
        }
        unlink(dest);
        if (cp_one(&o, srcs[i], dest, 1)) { bad = 1; free(dest); continue; }
        /* the owner first: chown clears setuid and setgid, so the mode comes after it */
        if ((uid != (uid_t)-1 || gid != (gid_t)-1) && chown(dest, uid, gid) < 0) { perr("cannot change ownership of '%s'", dest); bad = 1; }
        if (chmod(dest, mode) < 0) { perr("cannot set permissions of '%s'", dest); bad = 1; }
        free(dest);
    }
    return finish_stdout() ? 1 : bad;
}

/* ---- timeout nice nohup chroot ---- */

static int sig_number(const char *s);


static int parse_secs(const char *s, double *out)
{
    char *e;
    double v;
    if (!(isdigit((unsigned char)*s) || *s == '.')) return -1;
    v = strtod(s, &e);
    if (e == s) return -1;
    if (*e == 's') e++; else if (*e == 'm') { v *= 60; e++; } else if (*e == 'h') { v *= 3600; e++; } else if (*e == 'd') { v *= 86400; e++; }
    if (*e) return -1;
    *out = v;
    return 0;
}

static double mono(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

static int t_timeout(int argc, char **argv)
{
    static const struct opt lo[] = { { "signal", 1, 's' }, { "kill-after", 1, 'k' }, { "preserve-status", 0, 'p' }, { "foreground", 0, 'f' }, { "verbose", 0, 'v' }, { NULL, 0, 0 } };
    int c, sig = 15, keep = 0, verbose = 0, st = 0, killed_by_us = 0;
    double dur, kill_after = 0;
    pid_t pid;
    double start, limit;
    usage_status = 125;
    opts_reset();
    while ((c = getopts(argc, argv, "+s:k:pfv", lo)))
        switch (c) {
        case 's': sig = sig_number(optarg); if (sig < 0) die(125, "%s: invalid signal", optarg); break;
        case 'k': if (parse_secs(optarg, &kill_after) < 0) die(125, "invalid time interval '%s'", optarg); break;
        case 'p': keep = 1; break; case 'v': verbose = 1; break; default: break;
        }
    if (nops < 1) { say("missing operand"); usage_error(); }
    if (nops < 2) { say("missing operand after '%s'", ops[0]); usage_error(); }
    if (parse_secs(ops[0], &dur) < 0) die(125, "invalid time interval '%s'", ops[0]);
    fflush(stdout);
    pid = fork();
    if (pid < 0) die(125, "fork system call failed: %s", strerror(errno));
    if (!pid) {
        execvp(ops[1], ops + 1);
        fprintf(stderr, "%s: failed to run command '%s': %s\n", prog, ops[1], strerror(errno));
        _exit(errno == ENOENT ? 127 : 126);
    }
    start = mono();
    limit = dur ? start + dur : 0;
    for (;;) {
        pid_t r = waitpid(pid, &st, WNOHANG);
        if (r == pid) break;
        if (r < 0 && errno != EINTR) die(125, "waitpid: %s", strerror(errno));
        if (limit && mono() >= limit) {
            if (!killed_by_us) {
                if (verbose) fprintf(stderr, "%s: sending signal %d to command '%s'\n", prog, sig, ops[1]);
                kill(pid, sig);
                if (sig != SIGKILL && sig != SIGSTOP) kill(pid, SIGCONT);
                killed_by_us = 1;
                if (kill_after > 0) limit = mono() + kill_after; else limit = 0;
            } else {
                kill(pid, 9);
                killed_by_us = 2;
                limit = 0;
            }
        }
        {
            struct timespec ts = { 0, 2000000 };
            nanosleep(&ts, NULL);
        }
    }
    if ((st & 0x7f) == 0) {
        int code = (st >> 8) & 255;
        if (killed_by_us && !keep) return 124;
        return code;
    }
    {
        int s = st & 0x7f;
        if (killed_by_us == 2) return keep ? 128 + s : 137;
        if (killed_by_us && !keep && s != 9) return 124;
        return 128 + s;
    }
}

static int t_nice(int argc, char **argv)
{
    int adj = 10, i = 1, cur;
    usage_status = 125;
    if (argc > 1 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "--version"))) {
        if (argv[1][2] == 'h') print_usage(); else printf("nice (rifle) " VERSION "\n");
        return 0;
    }
    if (i < argc && (!strcmp(argv[i], "-n") || !strcmp(argv[i], "--adjustment"))) {
        if (i + 1 >= argc) die(125, "option requires an argument -- 'n'");
        adj = atoi(argv[i + 1]); i += 2;
    } else if (i < argc && !strncmp(argv[i], "--adjustment=", 13)) { adj = atoi(argv[i] + 13); i++; }
    else if (i < argc && !strncmp(argv[i], "-n", 2) && argv[i][2]) { adj = atoi(argv[i] + 2); i++; }
    else if (i < argc && argv[i][0] == '-' && (isdigit((unsigned char)argv[i][1]) || (argv[i][1] == '-' && isdigit((unsigned char)argv[i][2])))) {
        adj = argv[i][1] == '-' ? -atoi(argv[i] + 2) : atoi(argv[i] + 1);
        if (argv[i][1] != '-') adj = atoi(argv[i] + 1);
        i++;
    } else if (i < argc && argv[i][0] == '-' && argv[i][1] == '-' && !argv[i][2]) i++;
    cur = getpriority(0, 0);
    if (i >= argc) {
        if (adj != 10 || argc > 1) { say("a command must be given with an adjustment"); usage_error(); }
        printf("%d\n", 20 - cur);
        return finish_stdout() ? 125 : 0;
    }
    {
        int want = 20 - cur + adj;
        if (want > 19) want = 19;
        if (want < -20) want = -20;
        if (setpriority(0, 0, want) < 0) fprintf(stderr, "%s: cannot set niceness: %s\n", prog, strerror(errno));
    }
    execvp(argv[i], argv + i);
    fprintf(stderr, "%s: '%s': %s\n", prog, argv[i], strerror(errno));
    return errno == ENOENT ? 127 : 126;
}

static int t_nohup(int argc, char **argv)
{
    int ign_in = isatty(0), ign_out = isatty(1), ign_err = isatty(2), saved = 0;
    usage_status = 125;
    if (argc == 2 && !strcmp(argv[1], "--help")) { print_usage(); return 0; }
    if (argc == 2 && !strcmp(argv[1], "--version")) { printf("nohup (rifle) " VERSION "\n"); return 0; }
    if (argc > 1 && !strcmp(argv[1], "--")) { argv++; argc--; }
    if (argc < 2) { say("missing operand"); usage_error(); }
    if (ign_in) {
        int fd = open("/dev/null", O_RDONLY);
        if (fd >= 0) { dup2(fd, 0); if (fd) close(fd); }
    }
    if (ign_out) {
        int fd = open("nohup.out", O_WRONLY | O_CREAT | O_APPEND, 0600);
        if (fd < 0) {
            char *home = getenv("HOME");
            if (home) {
                char p[PATH_MAX];
                snprintf(p, sizeof p, "%s/nohup.out", home);
                fd = open(p, O_WRONLY | O_CREAT | O_APPEND, 0600);
            }
        }
        if (fd < 0) { fprintf(stderr, "%s: failed to open 'nohup.out': %s\n", prog, strerror(errno)); return 125; }
        dup2(fd, 1); if (fd != 1) close(fd);
        saved = 1;
    }
    if (ign_err) dup2(1, 2);
    if (ign_in || ign_out || ign_err) {
        fprintf(stderr, "%s: %s\n", prog, ign_in && saved ? "ignoring input and appending output to 'nohup.out'" :
            ign_in && ign_err && !ign_out ? "ignoring input and redirecting stderr to stdout" : ign_in ? "ignoring input" :
            saved ? "appending output to 'nohup.out'" : "redirecting stderr to stdout");
    }
    signal(SIGHUP, SIG_IGN);
    execvp(argv[1], argv + 1);
    fprintf(stderr, "%s: failed to run command '%s': %s\n", prog, argv[1], strerror(errno));
    return errno == ENOENT ? 127 : 126;
}

static int t_chroot(int argc, char **argv)
{
    static const struct opt lo[] = { { "skip-chdir", 0, 's' }, { "userspec", 1, 'u' }, { "groups", 1, 'g' }, { NULL, 0, 0 } };
    int c, skip = 0;
    usage_status = 125;
    opts_reset();
    while ((c = getopts(argc, argv, "+", lo))) if (c == 's') skip = 1;
    if (!nops) { say("missing operand"); usage_error(); }
    if (chroot(ops[0]) < 0) { fprintf(stderr, "%s: cannot change root directory to '%s': %s\n", prog, ops[0], strerror(errno)); return 125; }
    if (!skip && chdir("/") < 0) { fprintf(stderr, "%s: cannot chdir to root directory: %s\n", prog, strerror(errno)); return 125; }
    if (nops > 1) execvp(ops[1], ops + 1);
    else {
        char *sh = getenv("SHELL");
        char *av[] = { sh ? sh : "/bin/sh", "-i", NULL };
        execvp(av[0], av);
    }
    fprintf(stderr, "%s: failed to run command '%s': %s\n", prog, nops > 1 ? ops[1] : "/bin/sh", strerror(errno));
    return errno == ENOENT ? 127 : 126;
}

/* ---- truncate ---- */

static int t_truncate(int argc, char **argv)
{
    static const struct opt lo[] = { { "size", 1, 's' }, { "no-create", 0, 'c' }, { "reference", 1, 'r' }, { "io-blocks", 0, 'o' }, { NULL, 0, 0 } };
    int c, nocreate = 0, bad = 0, i;
    const char *sz = NULL, *ref = NULL;
    opts_reset();
    while ((c = getopts(argc, argv, "s:cr:o", lo)))
        switch (c) { case 's': sz = optarg; break; case 'c': nocreate = 1; break; case 'r': ref = optarg; break; case 'o': break; default: break; }
    if (!sz && !ref) { say("you must specify either '--size' or '--reference'"); usage_error(); }
    if (!nops) { say("missing file operand"); usage_error(); }
    for (i = 0; i < nops; i++) {
        struct stat st;
        long long cur = 0, want = 0;
        int fd = open(ops[i], O_WRONLY | (nocreate ? 0 : O_CREAT), 0666);
        char op = 0;
        const char *s = sz;
        if (fd < 0) { if (nocreate && errno == ENOENT) continue; perr("cannot open '%s' for writing", ops[i]); bad = 1; continue; }
        if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode)) cur = st.st_size;
        if (ref) {
            struct stat rs;
            if (stat(ref, &rs) < 0) { perr("cannot stat '%s'", ref); return 1; }
            want = rs.st_size;
        }
        if (s) {
            unsigned long long n;
            if (*s == '+' || *s == '-' || *s == '<' || *s == '>' || *s == '/' || *s == '%') op = *s++;
            if (parse_size(s, &n) < 0) die(1, "Invalid number: '%s'", sz);
            want = ref ? want : (long long)n;
            if (ref) {
                if (op == '+') want = cur + n; else if (op == '-') want = cur - n;
            } else switch (op) {
            case '+': want = cur + n; break; case '-': want = cur - n; break; case '<': want = cur < (long long)n ? cur : (long long)n; break;
            case '>': want = cur > (long long)n ? cur : (long long)n; break;
            case '/': want = n ? cur / n * n : cur; break; case '%': want = n ? (cur + n - 1) / n * n : cur; break;
            }
        }
        if (want < 0) want = 0;
        if (ftruncate(fd, want) < 0) { perr("failed to truncate '%s' at %lld bytes", ops[i], want); bad = 1; }
        close(fd);
    }
    return bad;
}

/* ---- split ---- */

static void split_name(char *out, const char *prefix, const char *add, unsigned long k, int numeric, unsigned long fixed)
{
    unsigned long base = numeric ? 10 : 26, w, i, cap;
    size_t n = strlen(prefix);
    int zs = 0;
    strcpy(out, prefix);
    if (fixed) {
        w = fixed;
        for (cap = 1, i = 0; i < w; i++) cap *= base;
        if (k >= cap && w < 20) die(1, "output file suffixes exhausted");
    } else {
        w = 2;
        for (;;) {
            for (cap = base - 1, i = 1; i < w; i++) cap *= base;
            if (k < cap) break;
            k -= cap; zs++; w++;
        }
    }
    for (i = 0; i < (unsigned long)zs; i++) out[n++] = numeric ? '9' : 'z';
    for (i = w; i-- > 0; ) { out[n + i] = (numeric ? '0' : 'a') + k % base; k /= base; }
    out[n + w] = 0;
    strcat(out, add);
}

static int t_split(int argc, char **argv)
{
    static const struct opt lo[] = { { "lines", 1, 'l' }, { "bytes", 1, 'b' }, { "number", 1, 'n' }, { "suffix-length", 1, 'a' }, { "numeric-suffixes", 2, 'd' },
        { "additional-suffix", 1, 'x' + 256 }, { "verbose", 0, 'v' }, { "line-bytes", 1, 'C' }, { "elide-empty-files", 0, 'e' }, { NULL, 0, 0 } };
    int c, numeric = 0, verbose = 0, fd, fdo = -1, elide = 0, autolen = 1;
    unsigned long suflen = 2, lines = 1000;
    unsigned long long bytes = 0, chunks = 0, lb = 0;
    const char *prefix = "x", *add = "";
    unsigned long idx = 0;
    char *buf, *name = NULL;
    size_t len, i;
    int mode = 0;
    opts_reset();
    while ((c = getopts(argc, argv, "l:b:n:a:d::C:ev", lo)))
        switch (c) {
        case 'l': if (!parse_ulong(optarg, &lines) || !lines) die(1, "invalid number of lines: '%s'", optarg); mode = 0; break;
        case 'b': if (parse_size(optarg, &bytes) < 0 || !bytes) die(1, "invalid number of bytes: '%s'", optarg); mode = 1; break;
        case 'C': if (parse_size(optarg, &lb) < 0 || !lb) die(1, "invalid number of bytes: '%s'", optarg); mode = 2; break;
        case 'n': { unsigned long v; if (!parse_ulong(optarg, &v) || !v) die(1, "invalid number of chunks: '%s'", optarg); chunks = v; mode = 3; break; }
        case 'a': if (!parse_ulong(optarg, &suflen) || !suflen) die(1, "invalid suffix length: '%s'", optarg); autolen = 0; break;
        case 'd': numeric = 1; break; case 'v': verbose = 1; break; case 'e': elide = 1; break;
        case 'x' + 256: add = optarg; break;
        default: break;
        }
    if (nops > 2) extra_operand(ops[2]);
    if (nops == 2) prefix = ops[1];
    fd = open_input(nops ? ops[0] : "-");
    if (fd < 0) { perr("cannot open '%s' for reading", ops[0]); return 1; }
    if (read_all(fd, &buf, &len) < 0) { perr("read error"); return 1; }
    name = xmalloc(strlen(prefix) + strlen(add) + 128 + suflen);
#define OPEN_NEXT() do { \
        if (fdo >= 0) close(fdo); \
        split_name(name, prefix, add, idx++, numeric, autolen ? 0 : suflen); \
        if (verbose) printf("creating file '%s'\n", name); \
        fdo = open(name, O_WRONLY | O_CREAT | O_TRUNC, 0666); \
        if (fdo < 0) { perr("%s", name); exit(1); } } while (0)
    if (mode == 3) {
        unsigned long long k, base = len / chunks, extra = len % chunks, pos = 0;
        for (k = 0; k < chunks; k++) {
            unsigned long long n = base + (k < extra);
            if (elide && !n) continue;
            OPEN_NEXT();
            write_all(fdo, buf + pos, n);
            pos += n;
        }
    } else if (mode == 1) {
        for (i = 0; i < len; i += bytes) {
            size_t n = len - i < bytes ? len - i : bytes;
            OPEN_NEXT();
            write_all(fdo, buf + i, n);
        }
    } else if (mode == 2) {
        size_t start = 0;
        while (start < len) {
            size_t end = start, lastnl = 0;
            int found = 0;
            while (end < len && end - start < lb) { if (buf[end] == '\n') { lastnl = end + 1; found = 1; } end++; }
            if (end < len && found) end = lastnl;
            OPEN_NEXT();
            write_all(fdo, buf + start, end - start);
            start = end;
        }
    } else {
        unsigned long long n = 0;
        for (i = 0; i < len; i++) {
            if (fdo < 0 || n == 0) { OPEN_NEXT(); }
            {
                size_t e = i;
                while (e < len && buf[e] != '\n') e++;
                if (e < len) e++;
                write_all(fdo, buf + i, e - i);
                i = e - 1;
            }
            if (++n == lines) { n = 0; if (i + 1 < len) { close(fdo); fdo = -1; } }
        }
    }
    if (fdo >= 0) close(fdo);
    return finish_stdout() ? 1 : 0;
}

/* ---- expand unexpand ---- */

static int t_expand(int argc, char **argv)
{
    static const struct opt lo[] = { { "tabs", 1, 't' }, { "initial", 0, 'i' }, { "all", 0, 'a' }, { "first-only", 0, 'i' + 256 }, { NULL, 0, 0 } };
    int un = !strcmp(prog, "unexpand"), c, init = 0, all = 0, i, bad = 0;
    int tabs[128], ntabs = 0, step = 8;
    opts_reset();
    while ((c = getopts(argc, argv, un ? "at:" : "it:", lo)))
        switch (c) {
        case 'i': init = 1; break; case 'a': all = 1; break;
        case 't': {
            char *s = optarg, *e;
            ntabs = 0;
            while (*s) {
                long v = strtol(s, &e, 10);
                if (e == s || v < 0 || ((*e) && *e != ',' && *e != ' ')) die(1, "tab size contains invalid character(s): '%s'", s);
                if (ntabs && v <= tabs[ntabs - 1]) die(1, "tab sizes must be ascending");
                if (ntabs < 128) tabs[ntabs++] = v;
                s = *e ? e + 1 : e;
            }
            if (ntabs == 1) { step = tabs[0]; if (!step) die(1, "tab size cannot be 0"); ntabs = 0; }
            if (un) all = 1;
            break;
        }
        default: break;
        }
    if (!nops) ops[nops++] = "-";
    for (i = 0; i < nops; i++) {
        FILE *f = !strcmp(ops[i], "-") ? stdin : fopen(ops[i], "r");
        int ch, col = 0, blank = 1;
        if (!f) { perr("%s", ops[i]); bad = 1; continue; }
        {
#define NEXT_STOP(col) (ntabs ? ({ int t_ = 0, k_; for (k_ = 0; k_ < ntabs; k_++) if (tabs[k_] > (col)) { t_ = tabs[k_]; break; } t_ ? t_ : (col) + 1; }) : ((col) / step + 1) * step)
            if (!un) {
                while ((ch = getc(f)) != EOF) {
                    if (ch == '\t' && !(init && !blank)) { int nx = NEXT_STOP(col); while (col < nx) { putchar(' '); col++; } }
                    else {
                        putchar(ch);
                        if (ch == '\n') { col = 0; blank = 1; } else if (ch == '\b') { if (col) col--; } else { col++; if (ch != ' ' && ch != '\t') blank = 0; }
                        if (ch == '\t') col = NEXT_STOP(col - 1 > 0 ? col - 1 : 0);
                    }
                }
            } else {
                char *line = NULL;
                size_t cap = 0;
                ssize_t n;
                while ((n = getline(&line, &cap, f)) >= 0) {
                    ssize_t k = 0;
                    int c2 = 0, pend = 0, pstart = 0;
                    int leading = 1;
                    for (k = 0; k < n; k++) {
                        char x = line[k];
                        if ((x == ' ' || x == '\t') && (all || leading)) {
                            if (!pend) { pstart = c2; pend = 1; }
                            if (x == '\t') c2 = NEXT_STOP(c2); else c2++;
                            continue;
                        }
                        if (pend) {
                            int cc = pstart;
                            while (1) {
                                int nx = NEXT_STOP(cc);
                                if (nx <= c2 && nx - cc > 1) { putchar('\t'); cc = nx; }
                                else break;
                            }
                            while (cc < c2) { putchar(' '); cc++; }
                            pend = 0;
                        }
                        putchar(x);
                        if (x == '\b') { if (c2) c2--; } else c2++;
                        leading = 0;
                    }
                    if (pend) {
                        int cc = pstart;
                        while (1) { int nx = NEXT_STOP(cc); if (nx <= c2 && nx - cc > 1) { putchar('\t'); cc = nx; } else break; }
                        while (cc < c2) { putchar(' '); cc++; }
                    }
                }
                free(line);
            }
        }
        if (f != stdin) fclose(f);
    }
    return finish_stdout() ? 1 : bad;
}

/* ---- shuf ---- */

static unsigned long long rnd64(void)
{
    unsigned long long v;
    if (getrandom(&v, sizeof v, 0) != (ssize_t)sizeof v) v = (unsigned long long)time(NULL) * 6364136223846793005ULL;
    return v;
}

static unsigned long long rnd_below(unsigned long long n)
{
    unsigned long long lim = ~0ULL - (~0ULL % n), v;
    do v = rnd64(); while (v >= lim);
    return v % n;
}

static int t_shuf(int argc, char **argv)
{
    static const struct opt lo[] = { { "echo", 0, 'e' }, { "input-range", 1, 'i' }, { "head-count", 1, 'n' }, { "repeat", 0, 'r' }, { "zero-terminated", 0, 'z' },
        { "output", 1, 'o' }, { "random-source", 1, 'R' }, { NULL, 0, 0 } };
    int c, echo = 0, rep = 0, zero = 0;
    unsigned long long lo_ = 0, hi_ = 0, count = ~0ULL;
    int haverange = 0;
    char **items = NULL, *data = NULL;
    size_t n = 0, i;
    const char *outf = NULL;
    FILE *out = stdout;
    int sep;
    opts_reset();
    while ((c = getopts(argc, argv, "ei:n:rzo:", lo)))
        switch (c) {
        case 'e': echo = 1; break;
        case 'i': {
            char *dash = strchr(optarg, '-');
            if (!dash) die(1, "invalid input range: '%s'", optarg);
            lo_ = strtoull(optarg, NULL, 10); hi_ = strtoull(dash + 1, NULL, 10);
            if (hi_ + 1 < lo_) die(1, "invalid input range: '%s'", optarg);
            haverange = 1;
            break;
        }
        case 'n': { unsigned long v; if (!parse_ulong(optarg, &v)) die(1, "invalid line count: '%s'", optarg); if (v < count) count = v; break; }
        case 'r': rep = 1; break; case 'z': zero = 1; break; case 'o': outf = optarg; break;
        default: break;
        }
    sep = zero ? 0 : '\n';
    if (outf) { out = fopen(outf, "w"); if (!out) { perr("%s", outf); return 1; } }
    if (haverange) {
        unsigned long long k, total = hi_ - lo_ + 1;
        unsigned long long *v;
        if (rep) {
            if (!total) die(1, "no lines to repeat");
            for (k = 0; k < count; k++) fprintf(out, "%llu%c", lo_ + rnd_below(total), sep);
        } else {
            v = xmalloc((total ? total : 1) * sizeof *v);
            for (k = 0; k < total; k++) v[k] = lo_ + k;
            for (k = 0; k < total && k < count; k++) {
                unsigned long long j = k + rnd_below(total - k), t = v[k];
                v[k] = v[j]; v[j] = t;
                fprintf(out, "%llu%c", v[k], sep);
            }
        }
        return finish_stdout() ? 1 : 0;
    }
    if (echo) { items = ops; n = nops; }
    else {
        size_t len, cap = 0, start = 0;
        int fd;
        if (nops > 1) extra_operand(ops[1]);
        fd = open_input(nops ? ops[0] : "-");
        if (fd < 0) { perr("%s", ops[0]); return 1; }
        if (read_all(fd, &data, &len) < 0) { perr("read error"); return 1; }
        for (i = 0; i < len; i++) {
            if ((unsigned char)data[i] == (unsigned)sep || (i + 1 == len)) {
                if (n == cap) { cap = cap ? cap * 2 : 64; items = xrealloc(items, cap * sizeof *items); }
                items[n++] = data + start;
                if ((unsigned char)data[i] == (unsigned)sep) data[i] = 0; else { data = xrealloc(data, len + 1); data[len] = 0; items[n - 1] = data + start; }
                start = i + 1;
            }
        }
    }
    if (rep) {
        unsigned long long k;
        if (!n) die(1, "no lines to repeat");
        for (k = 0; k < count; k++) fprintf(out, "%s%c", items[rnd_below(n)], sep);
    } else {
        size_t k;
        for (k = 0; k < n && k < count; k++) {
            size_t j = k + rnd_below(n - k);
            char *t = items[k];
            items[k] = items[j]; items[j] = t;
            fprintf(out, "%s%c", items[k], sep);
        }
    }
    if (outf) fclose(out);
    return finish_stdout() ? 1 : 0;
}

/* ---- join ---- */

struct jl { char *line; char **f; int nf; };

static int jtab = -1, jicase;
static const char *jempty = "";

static void j_split(struct jl *l)
{
    char *p = l->line, **f = NULL;
    int n = 0, cap = 0;
    for (;;) {
        char *s;
        if (jtab < 0) while (*p == ' ' || *p == '\t') p++;
        s = p;
        if (jtab < 0) while (*p && *p != ' ' && *p != '\t') p++; else while (*p && *p != jtab) p++;
        if (n == cap) { cap = cap ? cap * 2 : 8; f = xrealloc(f, cap * sizeof *f); }
        f[n++] = xmalloc(p - s + 1);
        memcpy(f[n - 1], s, p - s); f[n - 1][p - s] = 0;
        if (!*p) break;
        if (jtab >= 0) p++;
        else { while (*p == ' ' || *p == '\t') p++; if (!*p) break; }
    }
    l->f = f; l->nf = n;
}

static int j_cmp(const char *a, const char *b) { return jicase ? strcasecmp(a, b) : strcmp(a, b); }

static int j_read(const char *name, struct jl **out)
{
    int fd = open_input(name);
    char *d;
    size_t len, i, start = 0;
    int n = 0, cap = 0;
    struct jl *v = NULL;
    if (fd < 0) { perr("%s", name); exit(1); }
    if (read_all(fd, &d, &len) < 0) { perr("%s", name); exit(1); }
    for (i = 0; i < len; i++) {
        if (d[i] == '\n' || i + 1 == len) {
            size_t e = d[i] == '\n' ? i : i + 1;
            if (n == cap) { cap = cap ? cap * 2 : 64; v = xrealloc(v, cap * sizeof *v); }
            v[n].line = xmalloc(e - start + 1);
            memcpy(v[n].line, d + start, e - start); v[n].line[e - start] = 0;
            j_split(&v[n]);
            n++;
            start = i + 1;
        }
    }
    *out = v;
    return n;
}

static int t_join(int argc, char **argv)
{
    static const struct opt lo[] = { { "ignore-case", 0, 'i' }, { NULL, 0, 0 } };
    int c, k1 = 1, k2 = 1, a1 = 0, a2 = 0, v1 = 0, v2 = 0, nf1, nf2, i1 = 0, i2 = 0, nout = 0;
    struct jl *l1, *l2;
    struct { int file, field; } outf[64];
    int useout = 0;
    opts_reset();
    while ((c = getopts(argc, argv, "1:2:j:t:a:v:e:o:i", lo)))
        switch (c) {
        case '1': k1 = atoi(optarg); break; case '2': k2 = atoi(optarg); break; case 'j': k1 = k2 = atoi(optarg); break;
        case 't': jtab = optarg[0]; break; case 'i': jicase = 1; break; case 'e': jempty = optarg; break;
        case 'a': if (atoi(optarg) == 1) a1 = 1; else if (atoi(optarg) == 2) a2 = 1; else die(1, "invalid file number: '%s'", optarg); break;
        case 'v': if (atoi(optarg) == 1) { v1 = 1; a1 = 1; } else if (atoi(optarg) == 2) { v2 = 1; a2 = 1; } else die(1, "invalid file number: '%s'", optarg); break;
        case 'o': {
            char *s = optarg;
            useout = 1;
            while (*s) {
                if (!strncmp(s, "0", 1) && (s[1] == ',' || s[1] == ' ' || !s[1])) { outf[nout].file = 0; outf[nout].field = 0; nout++; s++; }
                else {
                    outf[nout].file = atoi(s); s += strspn(s, "0123456789");
                    if (*s != '.') die(1, "invalid field specifier: '%s'", optarg);
                    outf[nout].field = atoi(s + 1); s += 1 + strspn(s + 1, "0123456789"); nout++;
                }
                while (*s == ',' || *s == ' ') s++;
            }
            break;
        }
        default: break;
        }
    if (nops != 2) { if (nops < 2) { say("missing operand after '%s'", nops ? ops[nops - 1] : argv[0]); } else extra_operand(ops[2]); usage_error(); }
    nf1 = j_read(ops[0], &l1);
    nf2 = j_read(ops[1], &l2);
#define EMIT_KEY(l, k) (((k) <= (l)->nf && (l)->f[(k) - 1][0]) ? (l)->f[(k) - 1] : jempty)
    {
        char sep = jtab >= 0 ? jtab : ' ';
        while (i1 < nf1 || i2 < nf2) {
            int r;
            const char *ka = i1 < nf1 ? EMIT_KEY(&l1[i1], k1) : NULL, *kb = i2 < nf2 ? EMIT_KEY(&l2[i2], k2) : NULL;
            if (!ka) r = 1; else if (!kb) r = -1; else r = j_cmp(ka, kb);
            if (r < 0) {
                if (a1) {
                    struct jl *l = &l1[i1];
                    int f;
                    if (useout) { for (f = 0; f < nout; f++) { if (f) putchar(sep); if (outf[f].file == 0) fputs(ka, stdout); else if (outf[f].file == 1) fputs(outf[f].field <= l->nf ? l->f[outf[f].field - 1] : jempty, stdout); else fputs(jempty, stdout); } }
                    else { fputs(ka, stdout); for (f = 0; f < l->nf; f++) if (f != k1 - 1) { putchar(sep); fputs(l->f[f], stdout); } }
                    putchar('\n');
                }
                i1++;
            } else if (r > 0) {
                if (a2) {
                    struct jl *l = &l2[i2];
                    int f;
                    if (useout) { for (f = 0; f < nout; f++) { if (f) putchar(sep); if (outf[f].file == 0) fputs(kb, stdout); else if (outf[f].file == 2) fputs(outf[f].field <= l->nf ? l->f[outf[f].field - 1] : jempty, stdout); else fputs(jempty, stdout); } }
                    else { fputs(kb, stdout); for (f = 0; f < l->nf; f++) if (f != k2 - 1) { putchar(sep); fputs(l->f[f], stdout); } }
                    putchar('\n');
                }
                i2++;
            } else {
                int e1 = i1, e2 = i2, x, y;
                while (e1 < nf1 && !j_cmp(EMIT_KEY(&l1[e1], k1), ka)) e1++;
                while (e2 < nf2 && !j_cmp(EMIT_KEY(&l2[e2], k2), kb)) e2++;
                if (!v1 && !v2)
                    for (x = i1; x < e1; x++)
                        for (y = i2; y < e2; y++) {
                            struct jl *a = &l1[x], *b = &l2[y];
                            int f;
                            if (useout) {
                                for (f = 0; f < nout; f++) {
                                    if (f) putchar(sep);
                                    if (outf[f].file == 0) fputs(ka, stdout);
                                    else { struct jl *l = outf[f].file == 1 ? a : b; fputs(outf[f].field <= l->nf && outf[f].field > 0 ? l->f[outf[f].field - 1] : jempty, stdout); }
                                }
                            } else {
                                fputs(ka, stdout);
                                for (f = 0; f < a->nf; f++) if (f != k1 - 1) { putchar(sep); fputs(a->f[f], stdout); }
                                for (f = 0; f < b->nf; f++) if (f != k2 - 1) { putchar(sep); fputs(b->f[f], stdout); }
                            }
                            putchar('\n');
                        }
                i1 = e1; i2 = e2;
            }
        }
    }
    return finish_stdout() ? 1 : 0;
}

/* ---- tsort ---- */

static int t_tsort(int argc, char **argv)
{
    char *d, **names = NULL, *tok;
    size_t len;
    int fd, n = 0, cap = 0, ne = 0, ecap = 0, *ef = NULL, *et = NULL, *indeg, *done, *queue, qh = 0, qt = 0, bad = 0, emitted = 0, k;
    opts_reset();
    while (getopts(argc, argv, "", NULL)) {}
    if (nops > 1) extra_operand(ops[1]);
    fd = open_input(nops ? ops[0] : "-");
    if (fd < 0) { perr("%s", ops[0]); return 1; }
    if (read_all(fd, &d, &len) < 0) { perr("read error"); return 1; }
    {
        int pending = -1;
        size_t p = 0;
        d = xrealloc(d, len + 1); d[len] = 0;
        while (p < len) {
            int id = -1;
            while (p < len && isspace((unsigned char)d[p])) p++;
            if (p >= len) break;
            tok = d + p;
            while (p < len && !isspace((unsigned char)d[p])) p++;
            d[p] = 0; p++;
            for (k = 0; k < n; k++) if (!strcmp(names[k], tok)) { id = k; break; }
            if (id < 0) { if (n == cap) { cap = cap ? cap * 2 : 64; names = xrealloc(names, cap * sizeof *names); } names[n] = tok; id = n++; }
            if (pending < 0) pending = id;
            else {
                if (ne == ecap) { ecap = ecap ? ecap * 2 : 64; ef = xrealloc(ef, ecap * sizeof *ef); et = xrealloc(et, ecap * sizeof *et); }
                ef[ne] = pending; et[ne] = id; ne++;
                pending = -1;
            }
        }
        if (pending >= 0) die(1, "%s: input contains an odd number of tokens", nops ? ops[0] : "-");
    }
    indeg = xmalloc((n + 1) * sizeof *indeg); done = xmalloc((n + 1) * sizeof *done); queue = xmalloc((n + 1) * sizeof *queue);
    for (k = 0; k < n; k++) { indeg[k] = 0; done[k] = 0; }
    for (k = 0; k < ne; k++) if (ef[k] != et[k]) indeg[et[k]]++;
    for (k = 0; k < n; k++) if (!indeg[k]) queue[qt++] = k;
    while (emitted < n) {
        while (qh < qt) {
            int u = queue[qh++];
            done[u] = 1; emitted++;
            puts(names[u]);
            for (k = 0; k < ne; k++) if (ef[k] == u && et[k] != u && !--indeg[et[k]]) queue[qt++] = et[k];
        }
        if (emitted < n) {
            int first = -1;
            for (k = 0; k < n; k++) if (!done[k]) { if (first < 0) first = k; }
            fflush(stdout);
            say("%s: input contains a loop:", nops ? ops[0] : "-");
            for (k = 0; k < n; k++) if (!done[k] && indeg[k]) fprintf(stderr, "%s: %s\n", prog, names[k]);
            bad = 1;
            indeg[first] = 0;
            queue[qt++] = first;
        }
    }
    return finish_stdout() ? 1 : bad;
}

/* ---- factor ---- */

typedef unsigned long long u64;

#ifdef __i386__
static u64 mulmod(u64 a, u64 b, u64 m)
{
    u64 r = 0;
    a %= m;
    while (b) {
        if (b & 1) r = r >= m - a ? r - (m - a) : r + a;
        a = a >= m - a ? a - (m - a) : a + a;
        b >>= 1;
    }
    return r;
}
#else
static u64 mulmod(u64 a, u64 b, u64 m)
{
    u64 r;
    __asm__("mulq %2\n divq %3" : "=&d"(r), "+a"(a) : "r"(b), "r"(m) : "cc");
    return r;
}
#endif

static u64 powmod(u64 b, u64 e, u64 m)
{
    u64 r = 1;
    b %= m;
    while (e) { if (e & 1) r = mulmod(r, b, m); b = mulmod(b, b, m); e >>= 1; }
    return r;
}

static int is_prime(u64 n)
{
    static const u64 bases[] = { 2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37 };
    u64 d = n - 1;
    int s = 0, i;
    if (n < 2) return 0;
    for (i = 0; i < 12; i++) { if (n == bases[i]) return 1; if (n % bases[i] == 0) return 0; }
    while (!(d & 1)) { d >>= 1; s++; }
    for (i = 0; i < 12; i++) {
        u64 x = powmod(bases[i], d, n);
        int r;
        if (x == 1 || x == n - 1) continue;
        for (r = 1; r < s; r++) { x = mulmod(x, x, n); if (x == n - 1) break; }
        if (r == s) return 0;
    }
    return 1;
}

static u64 gcd64(u64 a, u64 b) { while (b) { u64 t = a % b; a = b; b = t; } return a; }

static u64 rho(u64 n)
{
    u64 c;
    for (c = 1;; c++) {
        u64 x = 2, y = 2, d = 1;
        while (d == 1) {
            x = (mulmod(x, x, n) + c) % n;
            y = (mulmod(y, y, n) + c) % n;
            y = (mulmod(y, y, n) + c) % n;
            d = gcd64(x > y ? x - y : y - x, n);
        }
        if (d != n) return d;
    }
}

static void factor_into(u64 n, u64 *out, int *cnt)
{
    if (n == 1) return;
    if (is_prime(n)) { out[(*cnt)++] = n; return; }
    {
        u64 d = rho(n);
        factor_into(d, out, cnt);
        factor_into(n / d, out, cnt);
    }
}

static int factor_one(const char *s)
{
    char *e;
    u64 n, f[64];
    int cnt = 0, i, j;
    const char *p = s;
    while (isspace((unsigned char)*p)) p++;
    if (*p == '+') p++;
    if (!isdigit((unsigned char)*p)) { say("'%s' is not a valid positive integer", s); return 1; }
    for (n = 0, e = (char *)p; isdigit((unsigned char)*e); e++) {
        if (n > (~0ULL - (*e - '0')) / 10) { say("'%s' is too large for rifle's factor", s); return 1; }
        n = n * 10 + (*e - '0');
    }
    if (*e) { say("'%s' is not a valid positive integer", s); return 1; }
    printf("%llu:", n);
    if (n > 1) {
        u64 q;
        for (q = 2; q < 1000 && q * q <= n; q++) while (n % q == 0) { f[cnt++] = q; n /= q; }
        factor_into(n, f, &cnt);
    }
    for (i = 0; i < cnt; i++) for (j = i + 1; j < cnt; j++) if (f[j] < f[i]) { u64 t = f[i]; f[i] = f[j]; f[j] = t; }
    for (i = 0; i < cnt; i++) printf(" %llu", f[i]);
    putchar('\n');
    return 0;
}

static int t_factor(int argc, char **argv)
{
    int i, bad = 0;
    opts_reset();
    while (getopts(argc, argv, "", NULL)) {}
    if (nops) { for (i = 0; i < nops; i++) bad |= factor_one(ops[i]); }
    else {
        char tok[64];
        int c, k = 0;
        while ((c = getchar()) != EOF) {
            if (isspace(c)) { if (k) { tok[k] = 0; bad |= factor_one(tok); k = 0; } }
            else if (k < 63) tok[k++] = c;
        }
        if (k) { tok[k] = 0; bad |= factor_one(tok); }
    }
    return finish_stdout() ? 1 : bad;
}
/* ---- regex ----
 * BRE and ERE read the way GNU reads them (\w \< \b \+ \| work in a BRE too), on bytes. a pattern becomes a node tree,
 * the tree a short program, and a backtracking machine runs that, keeping the longest match from the leftmost start.
 * grep and sed both use it */

enum { R_CHAR, R_ANY, R_SET, R_SPLIT, R_JMP, R_SAVE, R_BOL, R_EOL, R_WB, R_NWB, R_WBEG, R_WEND, R_BEFORE, R_AFTER,
       R_BREF, R_MARK, R_PROG, R_BOS, R_EOS, R_MATCH };
enum { N_EMPTY, N_CHAR, N_ANY, N_SET, N_CAT, N_ALT, N_REP, N_GRP, N_ASSERT, N_BREF };

struct rinst { int op, x, y, id; };
struct rnode { int t, c, min, max; struct rnode *a, *b; };
struct regex {
    struct rinst *prog; int n, cap, ngrp, nslot, nsplit, nmark, backref, icase, ml, first;
    unsigned char (*sets)[32]; int nsets;
};
struct rparse { const char *p, *e; int ere, sed, depth, local; struct regex *re; };

static int re_exit = 2;
#define RE_DUP_MAX 32767

static __attribute__((noreturn)) void re_die(const char *m) { die(re_exit, "%s", m); }

static struct rnode *rn(int t, struct rnode *a, struct rnode *b)
{
    struct rnode *n = xmalloc(sizeof *n);
    memset(n, 0, sizeof *n);
    n->t = t; n->a = a; n->b = b;
    return n;
}
static struct rnode *rn_cat(struct rnode *a, struct rnode *b) { return a ? rn(N_CAT, a, b) : b; }

static struct regex *re_new(int icase)
{
    struct regex *re = xmalloc(sizeof *re);
    memset(re, 0, sizeof *re);
    re->icase = icase; re->first = -1;
    return re;
}

static int re_newset(struct regex *re)
{
    re->sets = xrealloc(re->sets, (re->nsets + 1) * sizeof *re->sets);
    memset(re->sets[re->nsets], 0, 32);
    return re->nsets++;
}
#define SET_ADD(s, c) ((s)[(unsigned char)(c) >> 3] |= 1 << ((c) & 7))
#define SET_HAS(s, c) ((s)[(unsigned char)(c) >> 3] >> ((c) & 7) & 1)

static void set_fold(unsigned char *s)
{
    int c;
    for (c = 'a'; c <= 'z'; c++) {
        if (SET_HAS(s, c) || SET_HAS(s, c - 32)) { SET_ADD(s, c); SET_ADD(s, c - 32); }
    }
}

static struct rnode *re_ch(struct rparse *ps, int c)
{
    struct rnode *n;
    if (ps->re->icase && isalpha(c)) {
        n = rn(N_SET, NULL, NULL);
        n->c = re_newset(ps->re);
        SET_ADD(ps->re->sets[n->c], c); SET_ADD(ps->re->sets[n->c], c ^ 32);
        return n;
    }
    n = rn(N_CHAR, NULL, NULL);
    n->c = c;
    return n;
}

static int class_has(const char *name, size_t l, int c)
{
    static const char *names[] = { "alpha", "digit", "alnum", "upper", "lower", "space", "blank", "punct", "print", "graph", "cntrl", "xdigit" };
    int k;
    for (k = 0; k < 12; k++) if (strlen(names[k]) == l && !strncmp(names[k], name, l)) break;
    switch (k) {
    case 0: return isalpha(c);
    case 1: return isdigit(c);
    case 2: return isalnum(c);
    case 3: return isupper(c);
    case 4: return islower(c);
    case 5: return isspace(c);
    case 6: return c == ' ' || c == '\t';
    case 7: return ispunct(c);
    case 8: return c >= 32 && c < 127;
    case 9: return c > 32 && c < 127;
    case 10: return c < 32 || c == 127;
    case 11: return isxdigit(c);
    }
    return -1;
}

static int class_name_ok(const char *name, size_t l) { return class_has(name, l, 'a') >= 0; }

static void class_add(unsigned char *set, const char *name, size_t l)
{
    int c;
    for (c = 0; c < 256; c++) if (class_has(name, l, c) > 0) SET_ADD(set, c);
}

static int re_bchar(struct rparse *ps, const char **pp)
{
    const char *p = *pp;
    int c = (unsigned char)*p++;
    if (c == '[' && p < ps->e && *p == '.') {
        if (p + 3 >= ps->e || p[2] != '.' || p[3] != ']') re_die("Invalid collation character");
        c = (unsigned char)p[1]; p += 4;
    } else if (ps->sed && c == '\\' && p < ps->e && (*p == 'n' || *p == 't')) c = *p++ == 'n' ? '\n' : '\t';
    *pp = p;
    return c;
}

/* after the [ */
static struct rnode *re_bracket(struct rparse *ps)
{
    struct regex *re = ps->re;
    int idx = re_newset(re), neg = 0, first = 1, c, k;
    const char *p = ps->p, *start;
    if (p < ps->e && *p == '^') { neg = 1; p++; }
    start = p;
    for (;; first = 0) {
        int lo;
        if (p >= ps->e) re_die("Unmatched [, [^, [:, [., or [=");
        if (*p == ']' && !first) { p++; break; }
        if (*p == '[' && p + 1 < ps->e && (p[1] == ':' || p[1] == '=')) {
            const char *q = p + 2;
            while (q + 1 < ps->e && !(*q == p[1] && q[1] == ']')) q++;
            if (q + 1 >= ps->e) re_die("Unmatched [, [^, [:, [., or [=");
            if (p[1] == ':') {
                if (!class_name_ok(p + 2, q - p - 2)) re_die("Invalid character class name");
                class_add(re->sets[idx], p + 2, q - p - 2);
            } else {
                if (q - p != 3) re_die("Invalid collation character");
                SET_ADD(re->sets[idx], p[2]);
            }
            p = q + 2;
            continue;
        }
        lo = re_bchar(ps, &p);
        if (p + 1 < ps->e && *p == '-' && p[1] != ']') {
            int hi;
            p++;
            hi = re_bchar(ps, &p);
            if (hi < lo) re_die("Invalid range end");
            for (c = lo; c <= hi; c++) SET_ADD(re->sets[idx], c);
        } else SET_ADD(re->sets[idx], lo);
    }
    if (p - start >= 3 && *start == ':' && p[-2] == ':') re_die("character class syntax is [[:space:]], not [:space:]");
    ps->p = p;
    if (re->icase) set_fold(re->sets[idx]);
    if (neg) for (k = 0; k < 32; k++) re->sets[idx][k] = ~re->sets[idx][k];
    {
        struct rnode *n = rn(N_SET, NULL, NULL);
        n->c = idx;
        return n;
    }
}

static struct rnode *re_alt(struct rparse *ps);

static struct rnode *re_assert(int op)
{
    struct rnode *n = rn(N_ASSERT, NULL, NULL);
    n->c = op;
    return n;
}

static struct rnode *re_shorthand(struct rparse *ps, int c)
{
    struct rnode *n = rn(N_SET, NULL, NULL);
    unsigned char *s;
    int k;
    n->c = re_newset(ps->re);
    s = ps->re->sets[n->c];
    for (k = 0; k < 256; k++) {
        int w = isalnum(k) || k == '_', sp = isspace(k);
        if (c == 'w' ? w : c == 'W' ? !w : c == 's' ? sp : !sp) SET_ADD(s, k);
    }
    return n;
}

/* the {m,n} after a brace. in an ERE a brace that doesn't make an interval is only a brace, in a BRE it is an error */
static int re_interval(struct rparse *ps, int *mn, int *mx)
{
    const char *p = ps->p;
    long a = -1, b = -1;
    int comma = 0;
    while (p < ps->e && isdigit((unsigned char)*p)) { a = (a < 0 ? 0 : a) * 10 + *p++ - '0'; if (a > RE_DUP_MAX + 1) a = RE_DUP_MAX + 1; }
    if (p < ps->e && *p == ',') {
        comma = 1; p++;
        while (p < ps->e && isdigit((unsigned char)*p)) { b = (b < 0 ? 0 : b) * 10 + *p++ - '0'; if (b > RE_DUP_MAX + 1) b = RE_DUP_MAX + 1; }
    }
    if (ps->ere ? !(p < ps->e && *p == '}') : !(p + 1 < ps->e && p[0] == '\\' && p[1] == '}')) {
        if (ps->ere) return 0;
        re_die(p >= ps->e ? "Unmatched \\{" : "Invalid content of \\{\\}");
    }
    if (a < 0 && !comma) { if (ps->ere) return 0; re_die("Invalid content of \\{\\}"); }
    p += ps->ere ? 1 : 2;
    if (a < 0) a = 0;
    if (!comma) b = a;
    if (b >= 0 && a > b) re_die("Invalid content of \\{\\}");
    if (a > RE_DUP_MAX || b > RE_DUP_MAX) re_die("Regular expression too big");
    *mn = a; *mx = b;
    ps->p = p;
    return 1;
}

/* one atom, no repetition. *anchor says it was the ^ of a BRE, after which a * is still an ordinary character */
static struct rnode *re_atom(struct rparse *ps, int start, int *anchor)
{
    const char *p = ps->p;
    int c = (unsigned char)*p++, ere = ps->ere;
    *anchor = 0;
    if (c == '\\') {
        if (p >= ps->e) re_die("Trailing backslash");
        c = (unsigned char)*p++;
        if (!ere && c == '(') goto group;
        switch (c) {
        case 'w': case 'W': case 's': case 'S': ps->p = p; return re_shorthand(ps, c);
        case 'b': ps->p = p; return re_assert(R_WB);
        case 'B': ps->p = p; return re_assert(R_NWB);
        case '<': ps->p = p; return re_assert(R_WBEG);
        case '>': ps->p = p; return re_assert(R_WEND);
        case '`': ps->p = p; return re_assert(R_BOS);
        case '\'': ps->p = p; return re_assert(R_EOS);
        }
        if (c >= '1' && c <= '9') {
            struct rnode *n;
            if (c - '0' > ps->local) re_die("Invalid back reference");
            n = rn(N_BREF, NULL, NULL);
            n->c = ps->re->ngrp - ps->local + c - '0';
            ps->re->backref = 1;
            ps->p = p;
            return n;
        }
        if (ps->sed) {
            int v = c == 'n' ? '\n' : c == 't' ? '\t' : c == 'f' ? '\f' : c == 'v' ? '\v' : c == 'a' ? 7 : c == 'r' ? '\r' : -1;
            if (c == 'x' && p + 1 < ps->e && isxdigit((unsigned char)p[0]) && isxdigit((unsigned char)p[1])) {
                v = (isdigit((unsigned char)p[0]) ? p[0] - '0' : (p[0] | 32) - 'a' + 10) * 16 + (isdigit((unsigned char)p[1]) ? p[1] - '0' : (p[1] | 32) - 'a' + 10);
                p += 2;
            }
            if (v >= 0) c = v;
        }
        ps->p = p;
        return re_ch(ps, c);
    }
    if (ere && c == '(') {
    group:
        {
            struct rnode *g = rn(N_GRP, NULL, NULL);
            g->c = ++ps->re->ngrp; ps->local++;
            ps->p = p; ps->depth++;
            g->a = re_alt(ps);
            ps->depth--;
            if (ps->ere ? !(ps->p < ps->e && *ps->p == ')') : !(ps->p + 1 < ps->e && ps->p[0] == '\\' && ps->p[1] == ')'))
                re_die("Unmatched ( or \\(");
            ps->p += ps->ere ? 1 : 2;
            return g;
        }
    }
    ps->p = p;
    switch (c) {
    case '.': return rn(N_ANY, NULL, NULL);
    case '[': return re_bracket(ps);
    case '^':
        if (ere) return re_assert(R_BOL);
        if (start) { *anchor = 1; return re_assert(R_BOL); }
        break;
    case '$':
        if (ere || p >= ps->e || (p + 1 < ps->e && p[0] == '\\' && (p[1] == ')' || p[1] == '|'))) return re_assert(R_EOL);
        break;
    }
    return re_ch(ps, c);
}

/* is there a repetition operator next? */
static int re_op(struct rparse *ps, int *mn, int *mx)
{
    const char *p = ps->p;
    int bs = 0;
    if (p >= ps->e) return 0;
    if (!ps->ere && *p == '\\') { if (p + 1 >= ps->e) return 0; bs = 1; p++; }
    if (!bs && *p == '*') { *mn = 0; *mx = -1; ps->p = p + 1; return 1; }
    if (bs == ps->ere) return 0;
    if (*p == '+') { *mn = 1; *mx = -1; ps->p = p + 1; return 1; }
    if (*p == '?') { *mn = 0; *mx = 1; ps->p = p + 1; return 1; }
    if (*p == '{') { const char *save = ps->p; ps->p = p + 1; if (re_interval(ps, mn, mx)) return 1; ps->p = save; }
    return 0;
}

static struct rnode *re_cat(struct rparse *ps)
{
    struct rnode *head = NULL;
    int start = 1;
    while (ps->p < ps->e) {
        struct rnode *n;
        int anchor, mn, mx;
        if (ps->ere) {
            if (*ps->p == '|' || (*ps->p == ')' && ps->depth)) break;
        } else if (*ps->p == '\\' && ps->p + 1 < ps->e && (ps->p[1] == '|' || ps->p[1] == ')')) {
            if (ps->p[1] == ')' && !ps->depth) re_die("Unmatched ) or \\)");
            break;
        }
        if (start && ps->ere && re_op(ps, &mn, &mx)) continue;
        n = re_atom(ps, start, &anchor);
        start = anchor;
        if (!anchor)
            while (re_op(ps, &mn, &mx)) {
                struct rnode *r = rn(N_REP, n, NULL);
                r->min = mn; r->max = mx;
                n = r;
            }
        head = head ? rn(N_CAT, head, n) : n;
    }
    return head ? head : rn(N_EMPTY, NULL, NULL);
}

static struct rnode *re_alt(struct rparse *ps)
{
    struct rnode *n = re_cat(ps);
    while (ps->p < ps->e && (ps->ere ? *ps->p == '|' : (*ps->p == '\\' && ps->p + 1 < ps->e && ps->p[1] == '|'))) {
        ps->p += ps->ere ? 1 : 2;
        n = rn(N_ALT, n, re_cat(ps));
    }
    return n;
}

static struct rnode *re_parse(struct regex *re, const char *pat, size_t len, int ere, int sed)
{
    struct rparse ps = { pat, pat + len, ere, sed, 0, 0, re };
    return re_alt(&ps);
}

static struct rnode *re_literal(struct regex *re, const char *pat, size_t len)
{
    struct rparse ps = { pat, pat + len, 0, 0, 0, 0, re };
    struct rnode *n = NULL;
    size_t i;
    for (i = 0; i < len; i++) n = rn_cat(n, re_ch(&ps, (unsigned char)pat[i]));
    return n ? n : rn(N_EMPTY, NULL, NULL);
}

static int re_put(struct regex *re, int op, int x, int y)
{
    if (re->n == re->cap) {
        if (re->cap > (1 << 22)) re_die("Regular expression too big");
        re->cap = re->cap ? re->cap * 2 : 64;
        re->prog = xrealloc(re->prog, re->cap * sizeof *re->prog);
    }
    re->prog[re->n].op = op; re->prog[re->n].x = x; re->prog[re->n].y = y; re->prog[re->n].id = 0;
    return re->n++;
}
static int re_split(struct regex *re)
{
    int j = re_put(re, R_SPLIT, 0, 0);
    re->prog[j].x = re->n; re->prog[j].id = re->nsplit++;
    return j;
}

static int re_nullable(const struct rnode *n)
{
    switch (n->t) {
    case N_CHAR: case N_ANY: case N_SET: return 0;
    case N_CAT: return re_nullable(n->a) && re_nullable(n->b);
    case N_ALT: return re_nullable(n->a) || re_nullable(n->b);
    case N_REP: return !n->min || re_nullable(n->a);
    case N_GRP: return re_nullable(n->a);
    }
    return 1;
}

static void re_emit(struct regex *re, const struct rnode *n)
{
    int i, j, k;
    switch (n->t) {
    case N_CHAR: re_put(re, R_CHAR, n->c, 0); break;
    case N_ANY: re_put(re, R_ANY, 0, 0); break;
    case N_SET: re_put(re, R_SET, n->c, 0); break;
    case N_ASSERT: re_put(re, n->c, 0, 0); break;
    case N_BREF: re_put(re, R_BREF, n->c, 0); break;
    case N_CAT: re_emit(re, n->a); re_emit(re, n->b); break;
    case N_GRP:
        re_put(re, R_SAVE, 2 * n->c, 0);
        re_emit(re, n->a);
        re_put(re, R_SAVE, 2 * n->c + 1, 0);
        break;
    case N_ALT:
        j = re_split(re);
        re_emit(re, n->a);
        k = re_put(re, R_JMP, 0, 0);
        re->prog[j].y = re->n;
        re_emit(re, n->b);
        re->prog[k].x = re->n;
        break;
    case N_REP:
        for (i = 0; i < n->min; i++) re_emit(re, n->a);
        if (n->max < 0) {
            int mk = re_nullable(n->a) ? re->nmark++ : -1;
            j = re_split(re);
            if (mk >= 0) re_put(re, R_MARK, mk, 0);
            re_emit(re, n->a);
            if (mk >= 0) re_put(re, R_PROG, mk, 0);
            re_put(re, R_JMP, j, 0);
            re->prog[j].y = re->n;
        } else if (n->max > n->min) {
            int *js = xmalloc((n->max - n->min) * sizeof *js);
            for (i = 0; i < n->max - n->min; i++) { js[i] = re_split(re); re_emit(re, n->a); }
            for (i = 0; i < n->max - n->min; i++) re->prog[js[i]].y = re->n;
            free(js);
        }
        break;
    }
}

/* the program for a tree. the group slots come first, then one slot for each loop that could match nothing */
static void re_finish(struct regex *re, struct rnode *n)
{
    int i;
    re_emit(re, n);
    re_put(re, R_MATCH, 0, 0);
    for (i = 0; i < re->n; i++) if (re->prog[i].op == R_MARK || re->prog[i].op == R_PROG) re->prog[i].x += 2 * (re->ngrp + 1);
    re->nslot = 2 * (re->ngrp + 1) + re->nmark;
    if (re->prog[0].op == R_CHAR) re->first = re->prog[0].x;
}

static int word_at(const char *s, size_t len, long i) { return i >= 0 && (size_t)i < len && (isalnum((unsigned char)s[i]) || s[i] == '_'); }

struct rframe { int pc, slot; long v; };

/* the leftmost match at or after start. caps gets 2 * (ngrp + 1) offsets, -1 for a group that didn't take part.
 * longest 0 stops at the first way to match, which is all a yes-or-no question needs */
static int re_exec(const struct regex *re, const char *s, size_t len, size_t start, int longest, long *caps)
{
    static struct rframe *stk;
    static size_t stkcap;
    static long *work;
    static size_t workcap;
    static uint32_t *seen, gen;
    static size_t seencap;
    size_t st, stride = len + 1, need = (size_t)re->nsplit * stride;
    int memo = !re->backref && need && need <= (1u << 26), ncap = 2 * (re->ngrp + 1);
    const struct rinst *prog = re->prog;
    if (workcap < (size_t)re->nslot) { workcap = re->nslot; work = xrealloc(work, workcap * sizeof *work); }
    if (memo) {
        if (seencap < need) { seencap = need; seen = xrealloc(seen, seencap * sizeof *seen); memset(seen, 0, seencap * sizeof *seen); gen = 0; }
        if (++gen == 0) { memset(seen, 0, seencap * sizeof *seen); gen = 1; }
    }
    for (st = start; st <= len; st++) {
        long best = -1;
        size_t sp = 0;
        int pc = 0, i;
        long pos = st;
        if (re->first >= 0) {
            const char *q = memchr(s + st, re->first, len - st);
            if (!q) return 0;
            st = pos = q - s;
        }
        for (i = 0; i < re->nslot; i++) work[i] = -1;
        for (;;) {
            const struct rinst *in = &prog[pc];
            switch (in->op) {
            case R_CHAR: if ((size_t)pos < len && (unsigned char)s[pos] == in->x) { pos++; pc++; continue; } goto fail;
            case R_ANY: if ((size_t)pos < len) { pos++; pc++; continue; } goto fail;
            case R_SET: if ((size_t)pos < len && SET_HAS(re->sets[in->x], s[pos])) { pos++; pc++; continue; } goto fail;
            case R_SPLIT:
                if (memo) {
                    uint32_t *m = &seen[(size_t)in->id * stride + pos];
                    if (*m == gen) goto fail;
                    *m = gen;
                }
                if (sp == stkcap) { stkcap = stkcap ? stkcap * 2 : 256; stk = xrealloc(stk, stkcap * sizeof *stk); }
                stk[sp].pc = in->y; stk[sp].v = pos; sp++;
                pc = in->x;
                continue;
            case R_JMP: pc = in->x; continue;
            case R_SAVE: case R_MARK:
                if (sp == stkcap) { stkcap = stkcap ? stkcap * 2 : 256; stk = xrealloc(stk, stkcap * sizeof *stk); }
                stk[sp].slot = in->x; stk[sp].pc = -1; stk[sp].v = work[in->x]; sp++;
                work[in->x] = pos; pc++;
                continue;
            case R_PROG: if (work[in->x] == pos) goto fail; pc++; continue;
            case R_BOL: if (pos == 0 || (re->ml && s[pos - 1] == '\n')) { pc++; continue; } goto fail;
            case R_EOL: if ((size_t)pos == len || (re->ml && s[pos] == '\n')) { pc++; continue; } goto fail;
            case R_BOS: if (pos == 0) { pc++; continue; } goto fail;
            case R_EOS: if ((size_t)pos == len) { pc++; continue; } goto fail;
            case R_WB: if (word_at(s, len, pos - 1) != word_at(s, len, pos)) { pc++; continue; } goto fail;
            case R_NWB: if (word_at(s, len, pos - 1) == word_at(s, len, pos)) { pc++; continue; } goto fail;
            case R_WBEG: if (!word_at(s, len, pos - 1) && word_at(s, len, pos)) { pc++; continue; } goto fail;
            case R_WEND: if (word_at(s, len, pos - 1) && !word_at(s, len, pos)) { pc++; continue; } goto fail;
            case R_BEFORE: if (!word_at(s, len, pos - 1)) { pc++; continue; } goto fail;
            case R_AFTER: if (!word_at(s, len, pos)) { pc++; continue; } goto fail;
            case R_BREF: {
                long a = work[2 * in->x], b = work[2 * in->x + 1], n;
                if (a < 0 || b < 0) goto fail;
                n = b - a;
                if ((size_t)(pos + n) > len || (re->icase ? strncasecmp(s + a, s + pos, n) : memcmp(s + a, s + pos, n))) goto fail;
                pos += n; pc++;
                continue;
            }
            case R_MATCH:
                if (pos > best) {
                    best = pos;
                    if (caps) { memcpy(caps, work, ncap * sizeof *caps); caps[0] = st; caps[1] = pos; }
                }
                if (!longest || (size_t)pos == len) return 1;
                goto fail;
            }
        fail:
            for (;;) {
                if (!sp) goto done;
                sp--;
                if (stk[sp].pc < 0) work[stk[sp].slot] = stk[sp].v;
                else { pc = stk[sp].pc; pos = stk[sp].v; break; }
            }
        }
    done:
        if (best >= 0) return 1;
    }
    return 0;
}

/* ---- reading lines ----
 * a chunk at a time, so grep and sed can start answering while a pipe is still filling. a line is good until the next call */

struct lr { int fd, eof, err, binary; char *buf; size_t cap, pos, end, scan; };

static void lr_init(struct lr *r, int fd) { memset(r, 0, sizeof *r); r->fd = fd; }

static int lr_fill(struct lr *r)
{
    ssize_t n;
    if (r->pos) {
        memmove(r->buf, r->buf + r->pos, r->end - r->pos);
        r->scan -= r->pos; r->end -= r->pos; r->pos = 0;
    }
    if (r->end == r->cap) { r->cap = r->cap ? r->cap * 2 : 65536; r->buf = xrealloc(r->buf, r->cap); }
    do n = read(r->fd, r->buf + r->end, r->cap - r->end); while (n < 0 && errno == EINTR);
    if (n <= 0) { if (n < 0) r->err = errno; r->eof = 1; return 0; }
    if (memchr(r->buf + r->end, 0, n)) r->binary = 1;
    r->end += n;
    return 1;
}

static int lr_line(struct lr *r, char **s, size_t *len, int *nl)
{
    for (;;) {
        char *e = r->end > r->scan ? memchr(r->buf + r->scan, '\n', r->end - r->scan) : NULL;
        if (e) {
            *s = r->buf + r->pos; *len = e - *s; *nl = 1;
            r->pos = r->scan = e - r->buf + 1;
            return 1;
        }
        r->scan = r->end;
        if (r->eof) {
            if (r->pos == r->end) return 0;
            *s = r->buf + r->pos; *len = r->end - r->pos; *nl = 0;
            r->pos = r->end;
            return 1;
        }
        lr_fill(r);
    }
}

/* is there more after the line just read? sed needs it for $. a line from before is gone once this reads */
static int lr_more(struct lr *r) { return r->pos < r->end || (!r->eof && lr_fill(r)); }

/* ---- grep ---- */

static struct regex *g_re;
static int g_invert, g_count, g_list, g_nolist, g_num, g_name, g_only, g_quiet, g_nomsg, g_byte, g_null, g_text, g_recurse,
    g_dirs, g_ctx, g_lbuf, g_any, g_err, g_printed;
static long g_after, g_before, g_max = -1, *g_caps;
static char **g_inc, **g_exc, **g_excd;
static int g_ninc, g_nexc, g_nexcd;
static const char *g_label = "(standard input)";
static const char *gf_name;
static int gf_show;
static long gf_last;

static void g_prefix(long no, long off, int sep)
{
    if (gf_show) { fputs(gf_name, stdout); putchar(g_null ? 0 : sep); }
    if (g_num) printf("%ld%c", no, sep);
    if (g_byte) printf("%ld%c", off, sep);
}

static void g_line(long no, long off, const char *s, size_t len, int sep)
{
    if (g_ctx && g_printed && !(gf_last >= 0 && no == gf_last + 1)) puts("--");
    g_printed = 1; gf_last = no;
    if (g_only) {
        size_t st = 0;
        if (sep != ':' || g_invert) return;
        while (st <= len && re_exec(g_re, s, len, st, 1, g_caps)) {
            if (g_caps[1] == g_caps[0]) { st = g_caps[1] + 1; continue; }
            g_prefix(no, off + g_caps[0], sep);
            fwrite(s + g_caps[0], 1, g_caps[1] - g_caps[0], stdout);
            putchar('\n');
            st = g_caps[1];
        }
    } else {
        g_prefix(no, off, sep);
        fwrite(s, 1, len, stdout);
        putchar('\n');
    }
    if (g_lbuf) fflush(stdout);
}

struct held { char *s; size_t len, cap; long no, off; };

static long grep_fd(int fd)
{
    struct lr r;
    struct held *ring = NULL;
    char *s;
    size_t len;
    int nl, done = 0;
    long no = 0, off = 0, count = 0, left = 0, j;
    lr_init(&r, fd);
    gf_last = -1;
    if (g_before) { ring = xmalloc(g_before * sizeof *ring); memset(ring, 0, g_before * sizeof *ring); }
    while (lr_line(&r, &s, &len, &nl)) {
        int sel;
        no++;
        if (r.binary && g_text == 2) { count = 0; break; }
        if (done) {
            if (left-- <= 0) break;
            g_line(no, off, s, len, '-');
        } else if ((sel = re_exec(g_re, s, len, 0, 0, NULL) != g_invert)) {
            count++; g_any = 1;
            if (g_quiet) exit(0);
            if (g_list || g_nolist) break;
            if (!g_count) {
                if (r.binary && !g_text) { say("%s: binary file matches", gf_name); break; }
                for (j = no - g_before; j < no; j++)
                    if (j >= 1 && j > gf_last && ring[j % g_before].no == j) g_line(j, ring[j % g_before].off, ring[j % g_before].s, ring[j % g_before].len, '-');
                g_line(no, off, s, len, ':');
                left = g_after;
            }
            if (g_max >= 0 && count >= g_max) { done = 1; if (g_count || !left) break; }
        } else if (!g_count && !g_list && !g_nolist) {
            if (left > 0) { left--; g_line(no, off, s, len, '-'); }
            else if (g_before) {
                struct held *h = &ring[no % g_before];
                if (h->cap < len) { h->cap = len + 64; h->s = xrealloc(h->s, h->cap); }
                memcpy(h->s, s, len); h->len = len; h->no = no; h->off = off;
            }
        }
        off += len + nl;
    }
    if (r.err) { if (!g_nomsg) { errno = r.err; perr("%s", gf_name); } g_err = 1; }
    free(r.buf);
    if (ring) { for (j = 0; j < g_before; j++) free(ring[j].s); free(ring); }
    return count;
}

static int name_listed(char **v, int n, const char *path)
{
    const char *b = base_of(path);
    int i;
    for (i = 0; i < n; i++) if (glob_match(v[i], b) || glob_match(v[i], path)) return 1;
    return 0;
}

static int cmp_names(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static const char g_dot[] = ".";

static void grep_path(const char *path, int top)
{
    struct stat st;
    int fd;
    long count;
    const char *shown = path;
    if (top && !strcmp(path, "-")) { fd = 0; shown = g_label; goto go; }
    if (g_recurse || g_dirs) {
        if ((top || g_recurse == 2 ? stat(path, &st) : lstat(path, &st)) < 0) {
            if (!g_nomsg) perr("%s", path);
            g_err = 1;
            return;
        }
        if (S_ISLNK(st.st_mode)) return;
        if (S_ISDIR(st.st_mode)) {
            if (g_dirs == 1 || (g_nexcd && strcmp(path, ".") && name_listed(g_excd, g_nexcd, path))) return;
            if (g_recurse) {
                DIR *d = opendir(path);
                struct dirent *e;
                char **v = NULL;
                int n = 0, cap = 0, i;
                if (!d) { if (!g_nomsg) perr("%s", path); g_err = 1; return; }
                while ((e = readdir(d))) {
                    if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
                    if (n == cap) { cap = cap ? cap * 2 : 32; v = xrealloc(v, cap * sizeof *v); }
                    v[n++] = xstrdup(e->d_name);
                }
                closedir(d);
                qsort(v, n, sizeof *v, cmp_names);
                for (i = 0; i < n; i++) {
                    size_t pl = path == g_dot ? 0 : strlen(path);
                    char *child = xmalloc(pl + strlen(v[i]) + 2);
                    memcpy(child, path, pl);
                    if (pl && path[pl - 1] != '/') child[pl++] = '/';
                    strcpy(child + pl, v[i]);
                    grep_path(child, 0);
                    free(child); free(v[i]);
                }
                free(v);
                return;
            }
        } else if (!top && !S_ISREG(st.st_mode)) return;
    }
    if ((g_ninc && !name_listed(g_inc, g_ninc, path)) || (g_nexc && name_listed(g_exc, g_nexc, path))) return;
    fd = open(path, O_RDONLY);
    if (fd < 0) { if (!g_nomsg) perr("%s", path); g_err = 1; return; }
go:
    gf_name = shown;
    gf_show = g_name > 0 || (g_name < 0 && !top);
    count = grep_fd(fd);
    if (fd) close(fd);
    if (g_count) {
        if (gf_show) { fputs(shown, stdout); putchar(g_null ? 0 : ':'); }
        printf("%ld\n", count);
    }
    if ((g_list && count) || (g_nolist && !count)) { fputs(shown, stdout); putchar(g_null ? 0 : '\n'); }
}

static int t_grep(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "extended-regexp", 0, 'E' }, { "fixed-strings", 0, 'F' }, { "basic-regexp", 0, 'G' }, { "perl-regexp", 0, 'P' },
        { "regexp", 1, 'e' }, { "file", 1, 'f' }, { "ignore-case", 0, 'i' }, { "no-ignore-case", 0, 'j' }, { "invert-match", 0, 'v' },
        { "word-regexp", 0, 'w' }, { "line-regexp", 0, 'x' }, { "count", 0, 'c' }, { "color", 2, 'k' }, { "colour", 2, 'k' },
        { "files-without-match", 0, 'L' }, { "files-with-matches", 0, 'l' }, { "max-count", 1, 'm' }, { "only-matching", 0, 'o' },
        { "quiet", 0, 'q' }, { "silent", 0, 'q' }, { "no-messages", 0, 's' }, { "byte-offset", 0, 'b' }, { "with-filename", 0, 'H' },
        { "no-filename", 0, 'h' }, { "label", 1, 300 }, { "line-number", 0, 'n' }, { "null", 0, 'Z' }, { "text", 0, 'a' },
        { "binary-files", 1, 301 }, { "directories", 1, 'd' }, { "devices", 1, 'D' }, { "recursive", 0, 'r' },
        { "dereference-recursive", 0, 'R' }, { "include", 1, 'N' }, { "exclude", 1, 'X' }, { "exclude-dir", 1, 'Y' },
        { "after-context", 1, 'A' }, { "before-context", 1, 'B' }, { "context", 1, 'C' }, { "line-buffered", 0, 'u' },
        { "binary", 0, 'U' }, { "initial-tab", 0, 'T' }, { NULL, 0, 0 } };
    int c, ere = 0, fixed = 0, icase = 0, w = 0, x = 0, havepat = 0, digits = 0, mode = 0;
    char *pbuf = NULL;
    size_t plen = 0;
    struct rnode *all = NULL;
    const char *p, *e;
    usage_status = 2;
    if (!strcmp(prog, "egrep")) ere = 1;
    if (!strcmp(prog, "fgrep")) fixed = 1;
    g_name = -2;
    opts_reset();
    while ((c = getopts(argc, argv, "EFGPe:f:iyvwxcLlm:oqsbHhnZaIUTd:D:rRA:B:C:V0123456789", lo))) {
        if (c >= '0' && c <= '9') {
            g_after = g_before = (digits ? g_after * 10 : 0) + c - '0';
            g_ctx = digits = 1;
            continue;
        }
        digits = 0;
        switch (c) {
        case 'E': case 'F': case 'G':
            if (mode && mode != c) die(2, "conflicting matchers specified");
            mode = c; ere = c == 'E'; fixed = c == 'F';
            break;
        case 'P': die(2, "Perl matching not supported in a --disable-perl-regexp build");
        case 'e': case 'f': {
            const char *add = optarg;
            size_t al = strlen(optarg);
            char *fb = NULL;
            havepat = 1;
            if (c == 'f') {
                int fd = open_input(optarg);
                if (fd < 0 || read_all(fd, &fb, &al) < 0) die(2, "%s: %s", optarg, strerror(errno));
                if (fd) close(fd);
                add = fb;
            }
            pbuf = xrealloc(pbuf, plen + al + 2);
            memcpy(pbuf + plen, add, al); plen += al;
            if (c == 'e' || (al && add[al - 1] != '\n')) pbuf[plen++] = '\n';
            free(fb);
            break;
        }
        case 'i': case 'y': icase = 1; break;
        case 'j': icase = 0; break;
        case 'v': g_invert = 1; break;
        case 'w': w = 1; break;
        case 'x': x = 1; break;
        case 'c': g_count = 1; break;
        case 'L': g_nolist = 1; g_list = 0; break;
        case 'l': g_list = 1; g_nolist = 0; break;
        case 'm': { unsigned long m; if (!parse_ulong(optarg, &m)) die(2, "invalid max count"); g_max = m; break; }
        case 'o': g_only = 1; break;
        case 'q': g_quiet = 1; break;
        case 's': g_nomsg = 1; break;
        case 'b': g_byte = 1; break;
        case 'H': g_name = 1; break;
        case 'h': g_name = 0; break;
        case 'n': g_num = 1; break;
        case 'Z': g_null = 1; break;
        case 'a': g_text = 1; break;
        case 'I': g_text = 2; break;
        case 300: g_label = optarg; break;
        case 301: g_text = !strcmp(optarg, "text") ? 1 : !strcmp(optarg, "without-match") ? 2 : !strcmp(optarg, "binary") ? 0 : (die(2, "unknown binary-files type"), 0); break;
        case 'd':
            if (!strcmp(optarg, "recurse")) g_recurse = 1;
            else if (strcmp(optarg, "read") && !(g_dirs = !strcmp(optarg, "skip"))) die(2, "invalid argument '%s' for '--directories'", optarg);
            break;
        case 'r': g_recurse = 1; break;
        case 'R': g_recurse = 2; break;
        case 'N': g_inc = xrealloc(g_inc, (g_ninc + 1) * sizeof *g_inc); g_inc[g_ninc++] = optarg; break;
        case 'X': g_exc = xrealloc(g_exc, (g_nexc + 1) * sizeof *g_exc); g_exc[g_nexc++] = optarg; break;
        case 'Y': g_excd = xrealloc(g_excd, (g_nexcd + 1) * sizeof *g_excd); g_excd[g_nexcd++] = optarg; break;
        case 'A': case 'B': case 'C': {
            unsigned long n;
            if (!parse_ulong(optarg, &n)) die(2, "%s: invalid context length argument", optarg);
            if (c != 'B') g_after = n;
            if (c != 'A') g_before = n;
            g_ctx = 1;
            break;
        }
        case 'u': g_lbuf = 1; break;
        case 'V': printf("grep (rifle) " VERSION "\n"); return 0;
        }
    }
    if (!havepat) {
        if (!nops) { say("no pattern given"); usage_error(); }
        p = ops[0];
        pbuf = xmalloc(strlen(p) + 2);
        plen = strlen(p);
        memcpy(pbuf, p, plen); pbuf[plen++] = '\n';
        ops++; nops--;
    }
    g_re = re_new(icase);
    for (p = pbuf; p < pbuf + plen; p = e + 1) {
        struct rnode *n;
        e = memchr(p, '\n', pbuf + plen - p);
        n = fixed ? re_literal(g_re, p, e - p) : re_parse(g_re, p, e - p, ere, 0);
        all = all ? rn(N_ALT, all, n) : n;
    }
    if (!all) { all = rn(N_SET, NULL, NULL); all->c = re_newset(g_re); }
    if (x) all = rn(N_CAT, re_assert(R_BOL), rn(N_CAT, all, re_assert(R_EOL)));
    else if (w) all = rn(N_CAT, re_assert(R_BEFORE), rn(N_CAT, all, re_assert(R_AFTER)));
    re_finish(g_re, all);
    g_caps = xmalloc(2 * (g_re->ngrp + 1) * sizeof *g_caps);
    if (g_name == -2) g_name = nops > 1 ? 1 : g_recurse ? -1 : 0;
    if (g_max == 0) return 1;
    if (!nops) {
        grep_path(g_recurse ? g_dot : "-", 1);
    } else {
        int i;
        for (i = 0; i < nops; i++) grep_path(ops[i], 1);
    }
    if (finish_stdout()) return 2;
    return g_err ? 2 : g_any ? 0 : 1;
}

/* ---- sed ---- */

struct saddr { int t; long n, step; struct regex *re; };   /* t: 0 none, n line, $ last, r regex, ~ first~step, + addr1,+N, % addr1,~N */
struct srep { int kind; char *s; size_t len; int n; };      /* kind: 0 text, 1 group, 2 case change \U \L \u \l \E */
struct scmd {
    struct saddr a1, a2;
    int c, neg, active, jump, wf, nrep, g, p, nth;
    long end, num;
    char *text; size_t tlen;
    struct regex *re;
    struct srep *rep;
};
struct sbuf { char *p; size_t len, cap; int chomped; };
struct sout { FILE *f; int missing; };
struct sfile { char *name; struct sout o; };

static struct scmd *sc;
static int nsc, nflag, sep_files, ere_sed, inplace, quit_now, replaced;
static const char *inplace_suffix;
static long s_lineno, s_wrap = 70;
static int s_status, s_next, s_end, s_open;
static char **s_files;
static const char *s_fname = "-";
static struct lr s_lr;
static struct sbuf s_ps, s_hs;
static struct sout s_stdout, *s_out;
static struct sfile *s_wfiles;
static int s_nwfiles;
static struct { int kind; char *s; size_t len; } *s_app;
static int s_napp;
static struct regex *s_lastre;
static long *s_caps;
static int s_ncaps;

static void sb_add(struct sbuf *b, const char *s, size_t n)
{
    if (b->len + n + 1 > b->cap) { b->cap = (b->len + n + 1) * 2; b->p = xrealloc(b->p, b->cap); }
    memcpy(b->p + b->len, s, n);
    b->len += n;
}

static void s_put(struct sout *o, const char *p, size_t n, int nl)
{
    if (o->missing) { putc('\n', o->f); o->missing = 0; }
    fwrite(p, 1, n, o->f);
    if (nl) putc('\n', o->f); else o->missing = 1;
}
static void s_raw(struct sout *o, const char *p, size_t n)
{
    if (o->missing) { putc('\n', o->f); o->missing = 0; }
    fwrite(p, 1, n, o->f);
}

/* ---- reading the script ---- */

static const char *sp, *se, *sstart;
static __attribute__((noreturn)) void sdie(const char *m) { die(1, "-e expression #1, char %ld: %s", (long)(sp - sstart), m); }

static void s_skip(void) { while (sp < se && (*sp == ' ' || *sp == '\t')) sp++; }
static void s_skipall(void) { while (sp < se && (isspace((unsigned char)*sp) || *sp == ';')) sp++; }

static long s_num(void)
{
    long n = 0;
    while (sp < se && isdigit((unsigned char)*sp)) n = n * 10 + *sp++ - '0';
    return n;
}

/* up to the next unescaped delimiter. \delim is the delimiter itself, the rest of the escapes stay for whoever reads them */
static char *s_slash(int delim, size_t *len, int regex)
{
    char *b = xmalloc(se - sp + 1);
    size_t n = 0;
    while (sp < se) {
        int c = *sp++;
        if (c == delim) { *len = n; b[n] = 0; return b; }
        if (c == '\\' && sp < se) {
            if (*sp == delim) { b[n++] = *sp++; continue; }
            if (*sp == '\n' && regex) { b[n++] = '\n'; sp++; continue; }
            b[n++] = c; b[n++] = *sp++;
            continue;
        }
        if (c == '\n' && regex) break;
        b[n++] = c;
        if (c == '[' && regex) { /* the delimiter means nothing inside [...], as in s:[[:space:]]:: */
            const char *q = sp;
            if (q < se && *q == '^') q++;
            if (q < se && *q == ']') q++;
            while (q < se && *q != ']' && *q != '\n') {
                if (*q == '[' && q + 1 < se && strchr(":.=", q[1])) {
                    const char *e = q + 2;
                    while (e + 1 < se && !(e[0] == q[1] && e[1] == ']')) e++;
                    if (e + 1 >= se) break;
                    q = e + 2;
                } else q++;
            }
            if (q < se && *q == ']') { while (sp <= q) b[n++] = *sp++; }
        }
    }
    sdie("unterminated `s' command");
}

static struct regex *s_regex(const char *pat, size_t len, int icase, int ml)
{
    struct regex *re;
    struct rnode *n;
    if (!len) return NULL;
    re = re_new(icase);
    re->ml = ml;
    n = re_parse(re, pat, len, ere_sed, 1);
    re_finish(re, n);
    if (re->ngrp + 1 > s_ncaps) { s_ncaps = re->ngrp + 1; s_caps = xrealloc(s_caps, 2 * s_ncaps * sizeof *s_caps); }
    return re;
}

static int s_addr(struct saddr *a)
{
    memset(a, 0, sizeof *a);
    if (sp >= se) return 0;
    if (isdigit((unsigned char)*sp)) {
        a->n = s_num();
        if (sp < se && *sp == '~') { sp++; a->t = '~'; a->step = s_num(); }
        else a->t = 'n';
    } else if (*sp == '$') { sp++; a->t = '$'; }
    else if (*sp == '/' || *sp == '\\') {
        int d = '/', icase = 0, ml = 0;
        char *pat;
        size_t l;
        if (*sp == '\\') { sp++; if (sp >= se) sdie("unexpected `,'"); d = *sp; }
        sp++;
        pat = s_slash(d, &l, 1);
        for (; sp < se; sp++) { if (*sp == 'I') icase = 1; else if (*sp == 'M') ml = 1; else break; }
        a->t = 'r';
        a->re = s_regex(pat, l, icase, ml);
    } else return 0;
    return 1;
}

static struct sout *s_wfile(const char *name)
{
    int i;
    if (!strcmp(name, "/dev/stdout")) return &s_stdout;
    for (i = 0; i < s_nwfiles; i++) if (!strcmp(s_wfiles[i].name, name)) return &s_wfiles[i].o;
    s_wfiles = xrealloc(s_wfiles, (s_nwfiles + 1) * sizeof *s_wfiles);
    s_wfiles[s_nwfiles].name = xstrdup(name);
    s_wfiles[s_nwfiles].o.missing = 0;
    s_wfiles[s_nwfiles].o.f = !strcmp(name, "/dev/stderr") ? stderr : fopen(name, "w");
    if (!s_wfiles[s_nwfiles].o.f) die(4, "couldn't open file %s: %s", name, strerror(errno));
    return &s_wfiles[s_nwfiles++].o;
}

static char *s_rest(void)
{
    const char *b;
    char *r;
    s_skip();
    b = sp;
    while (sp < se && *sp != '\n') sp++;
    if (b == sp) sdie("missing filename in r/R/w/W commands");
    r = xmalloc(sp - b + 1);
    memcpy(r, b, sp - b); r[sp - b] = 0;
    return r;
}

static int s_hex(int c) { return isdigit(c) ? c - '0' : (c | 32) - 'a' + 10; }

/* the text of a, i and c: a one-liner, or a backslash and a newline first, a backslash before a newline carries on */
static void s_text(struct scmd *c)
{
    struct sbuf b = { 0 };
    s_skip();
    if (sp < se && *sp == '\\') {
        const char *after = ++sp;
        s_skip();
        if (sp < se && *sp == '\n') sp++;
        else sp = after;
    }
    if (sp >= se) sdie("expected \\ after `a', `c' or `i'");
    while (sp < se && *sp != '\n') {
        char ch = *sp++, e;
        if (ch == '\\' && sp < se) {
            e = *sp++;
            if (e == 'n') ch = '\n';
            else if (e == 't') ch = '\t';
            else if (e == 'f') ch = '\f';
            else if (e == 'v') ch = '\v';
            else if (e == 'a') ch = 7;
            else if (e == 'r') ch = '\r';
            else if (e == 'x' && sp + 1 < se && isxdigit((unsigned char)sp[0]) && isxdigit((unsigned char)sp[1])) { ch = s_hex(sp[0]) * 16 + s_hex(sp[1]); sp += 2; }
            else ch = e;
        }
        sb_add(&b, &ch, 1);
    }
    sb_add(&b, "\n", 1);
    c->text = b.p; c->tlen = b.len;
}

static void s_replacement(struct scmd *c, const char *s, size_t n)
{
    struct sbuf lit = { 0 };
    size_t i;
    int cap = 0;
    c->rep = NULL; c->nrep = 0;
#define S_LIT() do { if (lit.len) { c->rep = xrealloc(c->rep, (c->nrep + 1) * sizeof *c->rep); c->rep[c->nrep].kind = 0; c->rep[c->nrep].s = lit.p; c->rep[c->nrep].len = lit.len; c->nrep++; memset(&lit, 0, sizeof lit); } } while (0)
#define S_PUSH(k, v) do { S_LIT(); c->rep = xrealloc(c->rep, (c->nrep + 1) * sizeof *c->rep); c->rep[c->nrep].kind = (k); c->rep[c->nrep].n = (v); c->nrep++; } while (0)
    for (i = 0; i < n; i++) {
        char ch = s[i];
        if (ch == '&') { S_PUSH(1, 0); continue; }
        if (ch == '\\' && i + 1 < n) {
            ch = s[++i];
            if (isdigit((unsigned char)ch)) { S_PUSH(1, ch - '0'); cap = cap > ch - '0' ? cap : ch - '0'; continue; }
            if (ch == 'U' || ch == 'L' || ch == 'u' || ch == 'l' || ch == 'E') { S_PUSH(2, ch); continue; }
            if (ch == 'n') ch = '\n';
            else if (ch == 't') ch = '\t';
            else if (ch == 'f') ch = '\f';
            else if (ch == 'v') ch = '\v';
            else if (ch == 'a') ch = 7;
            else if (ch == 'r') ch = '\r';
            else if (ch == 'x' && i + 2 < n && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2])) { ch = s_hex(s[i + 1]) * 16 + s_hex(s[i + 2]); i += 2; }
        }
        sb_add(&lit, &ch, 1);
    }
    S_LIT();
    if (c->re && cap > c->re->ngrp) die(1, "invalid reference \\%d on `s' command's RHS", cap);
}

static void s_end_of_cmd(void)
{
    s_skip();
    if (sp >= se || *sp == '\n' || *sp == ';') { if (sp < se) sp++; return; }
    if (*sp == '}' || *sp == '#') return;
    sdie("extra characters after command");
}

static void s_label(struct scmd *c, int jump)
{
    const char *b;
    s_skip();
    b = sp;
    while (sp < se && !isspace((unsigned char)*sp) && *sp != ';' && !(jump && *sp == '}')) sp++;
    c->text = xmalloc(sp - b + 1);
    memcpy(c->text, b, sp - b); c->text[sp - b] = 0;
}

static void s_parse(const char *script, size_t len)
{
    int *stack = xmalloc((len + 1) * sizeof *stack), depth = 0, i;
    sp = sstart = script; se = script + len;
    for (;;) {
        struct scmd *c;
        s_skipall();
        if (sp >= se) break;
        if (*sp == '#') { while (sp < se && *sp != '\n') sp++; continue; }
        sc = xrealloc(sc, (nsc + 1) * sizeof *sc);
        c = &sc[nsc];
        memset(c, 0, sizeof *c);
        c->jump = -1; c->wf = -1;
        if (s_addr(&c->a1)) {
            s_skip();
            if (sp < se && *sp == ',') {
                sp++; s_skip();
                if (sp < se && (*sp == '+' || *sp == '~') && sp + 1 < se && isdigit((unsigned char)sp[1])) {
                    c->a2.t = *sp == '+' ? '+' : '%'; sp++; c->a2.n = s_num();
                } else if (!s_addr(&c->a2)) sdie("unexpected `,'");
                else if (c->a2.t == '~') sdie("unexpected `,'");
            }
            if (c->a1.t == 'n' && c->a1.n == 0 && c->a2.t != 'r') sdie("invalid usage of line address 0");
        }
        s_skip();
        while (sp < se && *sp == '!') { c->neg = 1; sp++; s_skip(); }
        if (sp >= se) sdie("missing command");
        c->c = *sp++;
        switch (c->c) {
        case '{': stack[depth++] = nsc; nsc++; continue;
        case '}':
            if (!depth) sdie("unexpected `}'");
            if (c->a1.t) sdie("} doesn't want any addresses");
            sc[stack[--depth]].jump = nsc;
            nsc++;
            s_end_of_cmd();
            continue;
        case ':':
            if (c->a1.t) sdie(": doesn't want any addresses");
            s_label(c, 0);
            if (!*c->text) sdie("\":\" lacks a label");
            break;
        case 'b': case 't': case 'T': s_label(c, 1); s_end_of_cmd(); break;
        case 'a': case 'i': case 'c': s_text(c); break;
        case 'r': c->text = s_rest(); break;
        case 'w': c->text = s_rest(); c->wf = 0; s_wfile(c->text); break;
        case 'q': case 'Q': case 'l': case 'L':
            s_skip();
            c->num = -1;
            if (sp < se && isdigit((unsigned char)*sp)) c->num = s_num();
            s_end_of_cmd();
            break;
        case '=': case 'd': case 'D': case 'g': case 'G': case 'h': case 'H': case 'n': case 'N': case 'p': case 'P': case 'x': case 'z': case 'F':
            s_end_of_cmd();
            break;
        case 'y': {
            char *a, *b;
            size_t la, lb, k, m = 0;
            int d;
            unsigned char map[256];
            if (sp >= se) sdie("unterminated `y' command");
            d = *sp++;
            a = s_slash(d, &la, 0); b = s_slash(d, &lb, 0);
            for (k = 0; k < 256; k++) map[k] = k;
            {
                char *x = xmalloc(la + 1), *y = xmalloc(lb + 1);
                size_t nx = 0, ny = 0;
                for (k = 0; k < la; k++) { if (a[k] == '\\' && k + 1 < la) { k++; x[nx++] = a[k] == 'n' ? '\n' : a[k] == 't' ? '\t' : a[k]; } else x[nx++] = a[k]; }
                for (k = 0; k < lb; k++) { if (b[k] == '\\' && k + 1 < lb) { k++; y[ny++] = b[k] == 'n' ? '\n' : b[k] == 't' ? '\t' : b[k]; } else y[ny++] = b[k]; }
                if (nx != ny) sdie("strings for `y' command are different lengths");
                for (; m < nx; m++) map[(unsigned char)x[m]] = y[m];
            }
            c->text = xmalloc(256); memcpy(c->text, map, 256);
            s_end_of_cmd();
            break;
        }
        case 's': {
            char *pat, *rep;
            size_t lp, lr;
            int d, icase = 0, ml = 0;
            if (sp >= se) sdie("unterminated `s' command");
            d = *sp++;
            pat = s_slash(d, &lp, 1);
            rep = s_slash(d, &lr, 0);
            for (; sp < se; sp++) {
                if (*sp == 'g' && !c->g) c->g = 1;
                else if (*sp == 'p' && !c->p) c->p = 1;
                else if (*sp == 'i' || *sp == 'I') icase = 1;
                else if (*sp == 'm' || *sp == 'M') ml = 1;
                else if (isdigit((unsigned char)*sp)) { c->nth = s_num(); sp--; if (!c->nth) sdie("number option to `s' command may not be zero"); }
                else if (*sp == 'w') { sp++; c->text = s_rest(); c->wf = 0; s_wfile(c->text); break; }
                else break;
            }
            c->re = s_regex(pat, lp, icase, ml);
            s_replacement(c, rep, lr);
            s_end_of_cmd();
            break;
        }
        default: sdie("unknown command");
        }
        nsc++;
    }
    if (depth) sdie("unmatched `{'");
    for (i = 0; i < nsc; i++) {
        struct scmd *c = &sc[i];
        int k;
        if (c->c != 'b' && c->c != 't' && c->c != 'T') continue;
        if (!*c->text) { c->jump = nsc; continue; }
        for (k = 0; k < nsc; k++) if (sc[k].c == ':' && !strcmp(sc[k].text, c->text)) break;
        if (k == nsc) die(4, "-e expression #1, char 0: can't find label for jump to `%s'", c->text);
        c->jump = k;
    }
    free(stack);
}

/* ---- running it ---- */

static int s_open_next(void)
{
    int fd;
    while (s_next < s_end) {
        const char *f = s_files[s_next++];
        fd = open_input(f);
        if (fd < 0) { say("can't read %s: %s", f, strerror(errno)); s_status = 2; continue; }
        lr_init(&s_lr, fd);
        s_open = 1; s_fname = f;
        return 1;
    }
    return 0;
}
static void s_close(void) { if (s_lr.fd) close(s_lr.fd); free(s_lr.buf); s_open = 0; }

static int s_getline(void)
{
    char *s; size_t len; int nl;
    for (;;) {
        if (s_open) {
            if (lr_line(&s_lr, &s, &len, &nl)) {
                s_ps.len = 0; sb_add(&s_ps, s, len);
                s_ps.chomped = nl; s_lineno++; replaced = 0;
                return 1;
            }
            s_close();
        }
        if (!s_open_next()) return 0;
    }
}

static int s_islast(void)
{
    for (;;) {
        if (s_open) { if (lr_more(&s_lr)) return 0; s_close(); }
        if (!s_open_next()) return 1;
    }
}

static int s_match1(struct saddr *a)
{
    switch (a->t) {
    case 'n': return s_lineno == a->n;
    case '$': return s_islast();
    case '~': return s_lineno >= a->n && (a->step ? (s_lineno - a->n) % a->step == 0 : s_lineno == a->n);
    case 'r': {
        struct regex *re = a->re ? a->re : s_lastre;
        if (!re) die(1, "no previous regular expression");
        s_lastre = re;
        return re_exec(re, s_ps.p, s_ps.len, 0, 0, NULL);
    }
    }
    return 1;
}

static int s_match(struct scmd *c)
{
    if (!c->a1.t) return 1;
    if (!c->a2.t) return s_match1(&c->a1);
    if (c->active) {
        if (c->a2.t == 'n' || c->a2.t == '+' || c->a2.t == '%') {
            if (s_lineno >= c->end) c->active = 0;
            return s_lineno <= c->end;
        }
        if (s_match1(&c->a2)) c->active = 0;
        return 1;
    }
    if (!s_match1(&c->a1)) return 0;
    switch (c->a2.t) {
    case 'n': c->end = c->a2.n; break;
    case '+': c->end = s_lineno + c->a2.n; break;
    case '%': c->end = c->a2.n > 0 ? s_lineno + c->a2.n - s_lineno % c->a2.n : s_lineno; break;
    default: c->active = 1; return 1;
    }
    c->active = s_lineno < c->end;
    return 1;
}

static void s_flush_app(void)
{
    int i;
    for (i = 0; i < s_napp; i++) {
        if (s_app[i].kind == 0) s_raw(s_out, s_app[i].s, s_app[i].len);
        else {
            int fd = open(s_app[i].s, O_RDONLY);
            char *d; size_t n;
            if (fd >= 0) { if (read_all(fd, &d, &n) == 0) { s_raw(s_out, d, n); free(d); } close(fd); }
        }
    }
    s_napp = 0;
}
static void s_queue(int kind, char *s, size_t len)
{
    s_app = xrealloc(s_app, (s_napp + 1) * sizeof *s_app);
    s_app[s_napp].kind = kind; s_app[s_napp].s = s; s_app[s_napp].len = len; s_napp++;
}

static void s_list(long width)
{
    size_t i;
    long col = 0;
    for (i = 0; i < s_ps.len; i++) {
        unsigned char ch = s_ps.p[i];
        char b[8];
        int n;
        switch (ch) {
        case '\\': strcpy(b, "\\\\"); break;
        case 7: strcpy(b, "\\a"); break;
        case '\b': strcpy(b, "\\b"); break;
        case '\f': strcpy(b, "\\f"); break;
        case '\n': strcpy(b, "\\n"); break;
        case '\r': strcpy(b, "\\r"); break;
        case '\t': strcpy(b, "\\t"); break;
        case '\v': strcpy(b, "\\v"); break;
        default:
            if (ch >= 32 && ch < 127) { b[0] = ch; b[1] = 0; }
            else snprintf(b, sizeof b, "\\%03o", ch);
        }
        n = strlen(b);
        if (width > 0 && col + n > width - 1) { s_raw(s_out, "\\\n", 2); col = 0; }
        s_raw(s_out, b, n);
        col += n;
    }
    s_raw(s_out, "$\n", 2);
}

static void s_case(struct sbuf *b, const char *s, size_t n, int *mode, int *once)
{
    size_t i;
    for (i = 0; i < n; i++) {
        unsigned char ch = s[i];
        if (*once) { ch = *once == 'u' ? toupper(ch) : tolower(ch); *once = 0; }
        else if (*mode) ch = *mode == 'U' ? toupper(ch) : tolower(ch);
        sb_add(b, (char *)&ch, 1);
    }
}

static int s_subst(struct scmd *c)
{
    struct regex *re = c->re ? c->re : s_lastre;
    struct sbuf out = { 0 };
    size_t pos = 0, copied = 0;
    long prev = -1, count = 0;
    int did = 0, nth = c->nth ? c->nth : 1;
    if (!re) die(1, "no previous regular expression");
    s_lastre = re;
    while (pos <= s_ps.len && re_exec(re, s_ps.p, s_ps.len, pos, 1, s_caps)) {
        long ms = s_caps[0], me = s_caps[1];
        int i, mode = 0, once = 0;
        if (me == ms && ms == prev) {
            if ((size_t)ms >= s_ps.len) break;
            pos = ms + 1;
            continue;
        }
        count++;
        if (count >= nth) {
            sb_add(&out, s_ps.p + copied, ms - copied);
            for (i = 0; i < c->nrep; i++) {
                struct srep *r = &c->rep[i];
                if (r->kind == 0) s_case(&out, r->s, r->len, &mode, &once);
                else if (r->kind == 1) {
                    if (r->n <= re->ngrp && s_caps[2 * r->n] >= 0) s_case(&out, s_ps.p + s_caps[2 * r->n], s_caps[2 * r->n + 1] - s_caps[2 * r->n], &mode, &once);
                } else if (r->n == 'E') mode = once = 0;
                else if (r->n == 'U' || r->n == 'L') mode = r->n;
                else once = r->n;
            }
            copied = me; did = 1;
            if (!c->g) break;
        }
        prev = me;
        if (me == ms) { if ((size_t)ms >= s_ps.len) break; pos = me + 1; } else pos = me;
    }
    if (!did) { free(out.p); return 0; }
    sb_add(&out, s_ps.p + copied, s_ps.len - copied);
    out.chomped = s_ps.chomped;
    free(s_ps.p);
    s_ps = out;
    return 1;
}

static void s_print(struct sbuf *b) { s_put(s_out, b->p, b->len, b->chomped); }

/* one pass of the script over the pattern space. returns 1 to go on with the next line, 0 once sed should stop */
static int s_cycle(void)
{
    int pc = 0, replay;
    do {
        replay = 0;
        pc = 0;
        while (pc < nsc) {
            struct scmd *c = &sc[pc];
            int hit = s_match(c) != c->neg;
            if (!hit) { pc = c->c == '{' ? c->jump + 1 : pc + 1; continue; }
            pc++;
            switch (c->c) {
            case '{': case '}': case ':': break;
            case '=': { char b[24]; int n = snprintf(b, sizeof b, "%ld\n", s_lineno); s_raw(s_out, b, n); break; }
            case 'a': s_queue(0, c->text, c->tlen); break;
            case 'i': s_raw(s_out, c->text, c->tlen); break;
            case 'c':
                if (!c->a2.t || c->neg || !c->active) s_raw(s_out, c->text, c->tlen);
                goto delete;
            case 'b': pc = c->jump; break;
            case 't': if (replaced) { replaced = 0; pc = c->jump; } break;
            case 'T': if (!replaced) pc = c->jump; else replaced = 0; break;
            case 'd': delete: s_ps.len = 0; s_flush_app(); return 1;
            case 'D': {
                char *nlp = memchr(s_ps.p, '\n', s_ps.len);
                if (!nlp) goto delete;
                s_ps.len -= nlp + 1 - s_ps.p;
                memmove(s_ps.p, nlp + 1, s_ps.len);
                s_flush_app();
                replay = 1;
                pc = nsc;
                break;
            }
            case 'F': s_put(s_out, s_fname, strlen(s_fname), 1); break;
            case 'g': s_ps.len = 0; sb_add(&s_ps, s_hs.p, s_hs.len); s_ps.chomped = s_hs.chomped; break;
            case 'G': sb_add(&s_ps, "\n", 1); sb_add(&s_ps, s_hs.p, s_hs.len); s_ps.chomped = s_hs.chomped; break;
            case 'h': s_hs.len = 0; sb_add(&s_hs, s_ps.p, s_ps.len); s_hs.chomped = s_ps.chomped; break;
            case 'H': sb_add(&s_hs, "\n", 1); sb_add(&s_hs, s_ps.p, s_ps.len); s_hs.chomped = s_ps.chomped; break;
            case 'x': { struct sbuf t = s_ps; s_ps = s_hs; s_hs = t; break; }
            case 'l': s_list(c->num >= 0 ? c->num : s_wrap); break;
            case 'n':
                if (s_islast()) { if (!nflag) s_print(&s_ps); s_flush_app(); return 0; }
                if (!nflag) s_print(&s_ps);
                s_flush_app();
                s_getline();
                break;
            case 'N':
                if (s_islast()) { if (!nflag) s_print(&s_ps); s_flush_app(); return 0; }
                s_flush_app();
                {
                    struct sbuf keep = s_ps;
                    memset(&s_ps, 0, sizeof s_ps);
                    s_getline();
                    sb_add(&keep, "\n", 1);
                    sb_add(&keep, s_ps.p, s_ps.len);
                    keep.chomped = s_ps.chomped;
                    free(s_ps.p);
                    s_ps = keep;
                }
                break;
            case 'p': s_print(&s_ps); break;
            case 'P': { char *nlp = memchr(s_ps.p, '\n', s_ps.len); s_put(s_out, s_ps.p, nlp ? (size_t)(nlp - s_ps.p) : s_ps.len, 1); break; }
            case 'q': if (!nflag) s_print(&s_ps); s_flush_app(); quit_now = 1; s_status = c->num >= 0 ? c->num : s_status; return 0;
            case 'Q': quit_now = 1; s_status = c->num >= 0 ? c->num : s_status; return 0;
            case 'r': s_queue(1, c->text, 0); break;
            case 's':
                if (s_subst(c)) {
                    replaced = 1;
                    if (c->p) s_print(&s_ps);
                    if (c->wf >= 0) { struct sout *o = s_wfile(c->text); s_put(o, s_ps.p, s_ps.len, s_ps.chomped); }
                }
                break;
            case 'w': { struct sout *o = s_wfile(c->text); s_put(o, s_ps.p, s_ps.len, s_ps.chomped); break; }
            case 'y': { size_t i; for (i = 0; i < s_ps.len; i++) s_ps.p[i] = c->text[(unsigned char)s_ps.p[i]]; break; }
            case 'z': s_ps.len = 0; break;
            }
        }
    } while (replay);
    if (!nflag) s_print(&s_ps);
    s_flush_app();
    return 1;
}

static void s_run(void)
{
    int i;
    for (i = 0; i < nsc; i++) sc[i].active = sc[i].a1.t == 'n' && sc[i].a1.n == 0 && sc[i].a2.t == 'r';
    s_lineno = 0;
    while (s_getline()) if (!s_cycle()) break;
}

/* -i: the output goes to a file beside the original, which is then replaced by it */
static char *s_ip_tmp;
static struct sout s_ip_o;

static int s_inplace_open(const char *name)
{
    struct stat st;
    const char *slash = strrchr(name, '/');
    size_t dl = slash ? slash - name + 1 : 0;
    int fd;
    if (stat(name, &st) < 0) { say("can't read %s: %s", name, strerror(errno)); s_status = 2; return 1; }
    if (!S_ISREG(st.st_mode)) { say("couldn't edit %s: not a regular file", name); s_status = 4; return 1; }
    s_ip_tmp = xmalloc(dl + 32);
    memcpy(s_ip_tmp, name, dl);
    snprintf(s_ip_tmp + dl, 32, "sed%ld", (long)getpid());
    fd = open(s_ip_tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) die(4, "couldn't open temporary file %s: %s", s_ip_tmp, strerror(errno));
    fchmod(fd, st.st_mode & 07777);
    fchown(fd, st.st_uid, st.st_gid);
    s_ip_o.f = fdopen(fd, "w"); s_ip_o.missing = 0;
    s_out = &s_ip_o;
    return 0;
}

static void s_inplace_close(const char *name)
{
    if (fclose(s_ip_o.f)) die(4, "couldn't flush %s: %s", s_ip_tmp, strerror(errno));
    if (inplace_suffix && *inplace_suffix) {
        const char *base = base_of(name), *p;
        size_t dl = base - name;
        char *bak = xmalloc(dl + strlen(inplace_suffix) * (strlen(base) + 1) + strlen(base) + 2), *o = bak;
        if (!strchr(inplace_suffix, '/')) { memcpy(o, name, dl); o += dl; }
        if (strchr(inplace_suffix, '*')) {
            for (p = inplace_suffix; *p; p++) { if (*p == '*') { strcpy(o, base); o += strlen(base); } else *o++ = *p; }
            *o = 0;
        } else sprintf(o, "%s%s", base, inplace_suffix);
        if (rename(name, bak) < 0) die(4, "cannot rename %s: %s", name, strerror(errno));
    }
    if (rename(s_ip_tmp, name) < 0) die(4, "cannot rename %s: %s", s_ip_tmp, strerror(errno));
    free(s_ip_tmp);
    s_out = &s_stdout;
}

static int t_sed(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "quiet", 0, 'n' }, { "silent", 0, 'n' }, { "expression", 1, 'e' }, { "file", 1, 'f' }, { "regexp-extended", 0, 'E' },
        { "in-place", 2, 'i' }, { "separate", 0, 's' }, { "line-length", 1, 'l' }, { "unbuffered", 0, 'u' }, { "posix", 0, 'u' },
        { "binary", 0, 'u' }, { "follow-symlinks", 0, 'u' }, { "sandbox", 0, 'u' }, { NULL, 0, 0 } };
    int c, have = 0;
    struct sbuf script = { 0 };
    opts_reset();
    while ((c = getopts(argc, argv, "nEre:f:i::sl:u", lo)))
        switch (c) {
        case 'n': nflag = 1; break;
        case 'E': case 'r': ere_sed = 1; break;
        case 'e': sb_add(&script, optarg, strlen(optarg)); sb_add(&script, "\n", 1); have = 1; break;
        case 'f': {
            int fd = open_input(optarg);
            char *d; size_t n;
            if (fd < 0 || read_all(fd, &d, &n) < 0) die(1, "couldn't open file %s: %s", optarg, strerror(errno));
            if (fd) close(fd);
            sb_add(&script, d, n);
            if (n && d[n - 1] != '\n') sb_add(&script, "\n", 1);
            free(d);
            have = 1;
            break;
        }
        case 'i': inplace = sep_files = 1; inplace_suffix = optarg; break;
        case 's': sep_files = 1; break;
        case 'l': { unsigned long w; if (!parse_ulong(optarg, &w)) die(1, "invalid line length"); s_wrap = w; break; }
        }
    if (!have) {
        if (!nops) { fputs("Usage: sed [OPTION]... {script-only-if-no-other-script} [input-file]...\n", stderr); return 1; }
        sb_add(&script, ops[0], strlen(ops[0]));
        ops++; nops--;
    }
    re_exit = 1;
    if (script.len >= 2 && script.p[0] == '#' && script.p[1] == 'n' && (script.len == 2 || script.p[2] == '\n')) nflag = 1;
    s_parse(script.p ? script.p : "", script.len);
    s_stdout.f = stdout;
    s_hs.chomped = 1;
    s_out = &s_stdout;
    if (!nops) { static char *dash[] = { "-", NULL }; if (inplace) die(4, "no input files"); s_files = dash; s_next = 0; s_end = 1; }
    else { s_files = ops; s_next = 0; s_end = nops; }
    if (!sep_files) s_run();
    else {
        int i, n = s_end;
        for (i = 0; i < n && !quit_now; i++) {
            s_next = i; s_end = i + 1;
            if (inplace && s_inplace_open(s_files[i])) continue;
            s_run();
            if (inplace) s_inplace_close(s_files[i]);
        }
    }
    {
        int i;
        for (i = 0; i < s_nwfiles; i++) if (s_wfiles[i].o.f != stderr) fclose(s_wfiles[i].o.f);
    }
    return finish_stdout() ? 4 : s_status;
}

/* ---- find ---- */

enum { F_AND, F_OR, F_NOT, F_COMMA, F_TRUE, F_FALSE, F_NAME, F_INAME, F_PATH, F_IPATH, F_TYPE, F_XTYPE, F_SIZE, F_TIME, F_NEWER, F_PERM,
       F_USER, F_GROUP, F_UID, F_GID, F_EMPTY, F_LINKS, F_INUM, F_ACCESS, F_NOUSER, F_NOGROUP, F_PRUNE, F_QUIT, F_PRINT, F_PRINT0,
       F_PRINTF, F_DELETE, F_EXEC, F_LNAME };

struct fnode {
    int op, cmp, kind, plus, argc, nbatch, batchcap;
    struct fnode *a, *b;
    char *s, **argv, **batch;
    long n;
    unsigned long long unit;
    mode_t mode;
    struct timespec ref;
    size_t blen;
};
struct fctx { const char *path; const struct stat *st; int prune; };

static char **fa;
static int fi, fn_, f_depth, f_given_depth, f_xdev, f_follow, f_status, f_quit;
static long f_min = 0, f_max = 1 << 30;
static time_t f_now;
static struct fnode **f_plus;
static int f_nplus;

static __attribute__((noreturn)) void fdie(const char *fmt, ...)
{
    va_list ap;
    fprintf(stderr, "find: ");
    va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
    fputc('\n', stderr);
    exit(1);
}

static struct fnode *fnew(int op, struct fnode *a, struct fnode *b)
{
    struct fnode *n = xmalloc(sizeof *n);
    memset(n, 0, sizeof *n);
    n->op = op; n->a = a; n->b = b;
    return n;
}

static char *farg(const char *name)
{
    if (fi >= fn_) fdie("missing argument to `%s'", name);
    return fa[fi++];
}

static int fcmp(const char **s)
{
    int cmp = 0;
    if (**s == '+') { cmp = 1; (*s)++; } else if (**s == '-') { cmp = -1; (*s)++; }
    return cmp;
}
static long fnum(const char *s, const char *name)
{
    char *end;
    long v = strtol(s, &end, 10);
    if (!isdigit((unsigned char)*s) || *end) fdie("invalid argument `%s' to " "%s", s, name);
    return v;
}

static struct fnode *f_or(void);

static struct fnode *f_primary(void)
{
    const char *t, *a;
    struct fnode *n;
    if (fi >= fn_) fdie("invalid expression; expected an expression after `%s'", fi ? fa[fi - 1] : "find");
    t = fa[fi++];
    if (!strcmp(t, "(")) {
        n = f_or();
        if (fi >= fn_ || strcmp(fa[fi], ")")) fdie("invalid expression; I was expecting to find a ')' somewhere but did not see one.");
        fi++;
        return n;
    }
    if (!strcmp(t, "!") || !strcmp(t, "-not")) { n = f_primary(); return fnew(F_NOT, n, NULL); }
    if (!strcmp(t, "-true")) return fnew(F_TRUE, NULL, NULL);
    if (!strcmp(t, "-false")) return fnew(F_FALSE, NULL, NULL);
    if (!strcmp(t, "-name") || !strcmp(t, "-iname") || !strcmp(t, "-path") || !strcmp(t, "-ipath") || !strcmp(t, "-wholename") || !strcmp(t, "-iwholename") || !strcmp(t, "-lname")) {
        int ic = t[1] == 'i';
        n = fnew(!strcmp(t, "-lname") ? F_LNAME : t[1 + ic] == 'n' ? (ic ? F_INAME : F_NAME) : (ic ? F_IPATH : F_PATH), NULL, NULL);
        n->s = xstrdup(farg(t));
        if (ic) { char *p; for (p = n->s; *p; p++) *p = tolower((unsigned char)*p); }
        return n;
    }
    if (!strcmp(t, "-type") || !strcmp(t, "-xtype")) {
        n = fnew(t[1] == 'x' ? F_XTYPE : F_TYPE, NULL, NULL);
        n->s = xstrdup(farg(t));
        for (a = n->s; *a; a++) {
            if (!strchr("bcdpfls", *a)) fdie("Unknown argument to -type: %s", a);
            if (a[1] && a[1] != ',') fdie("Must separate multiple arguments to -type using: ','");
            if (a[1]) a++;
        }
        return n;
    }
    if (!strcmp(t, "-size")) {
        const char *s = farg(t);
        char *end;
        n = fnew(F_SIZE, NULL, NULL);
        n->cmp = fcmp(&s);
        if (!isdigit((unsigned char)*s)) fdie("invalid argument `%s' to -size", s);
        n->n = strtol(s, &end, 10);
        n->unit = 512;
        if (*end) {
            if (end[1]) fdie("invalid -size type `%s'", end);
            switch (*end) {
            case 'c': n->unit = 1; break; case 'w': n->unit = 2; break; case 'b': n->unit = 512; break;
            case 'k': n->unit = 1024; break; case 'M': n->unit = 1 << 20; break; case 'G': n->unit = 1 << 30; break;
            default: fdie("invalid -size type `%s'", end);
            }
        }
        return n;
    }
    if (t[0] == '-' && (!strcmp(t + 2, "time") || !strcmp(t + 2, "min")) && strchr("mac", t[1])) {
        const char *s = farg(t);
        n = fnew(F_TIME, NULL, NULL);
        n->kind = t[1];
        n->unit = t[2] == 't' ? 86400 : 60;
        n->cmp = fcmp(&s);
        n->n = fnum(s, t);
        return n;
    }
    if (!strcmp(t, "-newer") || !strcmp(t, "-anewer") || !strcmp(t, "-cnewer")) {
        struct stat st;
        const char *f = farg(t);
        n = fnew(F_NEWER, NULL, NULL);
        n->kind = t[1] == 'n' ? 'm' : t[1];
        if ((f_follow ? stat(f, &st) : lstat(f, &st)) < 0) { fprintf(stderr, "find: '%s': %s\n", f, strerror(errno)); exit(1); }
        n->ref.tv_sec = st.st_mtime;
        n->ref.tv_nsec = st.st_mtime_nsec;
        return n;
    }
    if (!strcmp(t, "-perm")) {
        const char *s = farg(t);
        struct change *ch;
        n = fnew(F_PERM, NULL, NULL);
        if (*s == '-') { n->cmp = 1; s++; } else if (*s == '/' || *s == '+') { n->cmp = 2; s++; }
        if (!(ch = mode_compile(s))) fdie("invalid mode `%s'", s);
        n->mode = mode_apply(0, 0, 0, ch) & MODE_BITS;
        return n;
    }
    if (!strcmp(t, "-user") || !strcmp(t, "-group") || !strcmp(t, "-uid") || !strcmp(t, "-gid")) {
        const char *s = farg(t);
        n = fnew(t[1] == 'u' ? (t[2] == 's' ? F_USER : F_UID) : (t[2] == 'r' ? F_GROUP : F_GID), NULL, NULL);
        if (n->op == F_USER) { uid_t u; if (lookup_user(s, &u) < 0) fdie("`%s' is not the name of a known user", s); n->n = u; }
        else if (n->op == F_GROUP) { gid_t g; if (lookup_group(s, &g) < 0) fdie("`%s' is not the name of an existing group", s); n->n = g; }
        else { n->cmp = fcmp(&s); n->n = fnum(s, t); }
        return n;
    }
    if (!strcmp(t, "-nouser")) return fnew(F_NOUSER, NULL, NULL);
    if (!strcmp(t, "-nogroup")) return fnew(F_NOGROUP, NULL, NULL);
    if (!strcmp(t, "-empty")) return fnew(F_EMPTY, NULL, NULL);
    if (!strcmp(t, "-links") || !strcmp(t, "-inum")) {
        const char *s = farg(t);
        n = fnew(t[1] == 'l' ? F_LINKS : F_INUM, NULL, NULL);
        n->cmp = fcmp(&s);
        n->n = fnum(s, t);
        return n;
    }
    if (!strcmp(t, "-readable") || !strcmp(t, "-writable") || !strcmp(t, "-executable")) {
        n = fnew(F_ACCESS, NULL, NULL);
        n->kind = t[1] == 'r' ? 4 : t[1] == 'w' ? 2 : 1;
        return n;
    }
    if (!strcmp(t, "-prune")) return fnew(F_PRUNE, NULL, NULL);
    if (!strcmp(t, "-quit")) return fnew(F_QUIT, NULL, NULL);
    if (!strcmp(t, "-print") || !strcmp(t, "-print0")) return fnew(t[6] ? F_PRINT0 : F_PRINT, NULL, NULL);
    if (!strcmp(t, "-printf")) { n = fnew(F_PRINTF, NULL, NULL); n->s = xstrdup(farg(t)); return n; }
    if (!strcmp(t, "-delete")) { f_depth = 1; return fnew(F_DELETE, NULL, NULL); }
    if (!strcmp(t, "-exec")) {
        int start = fi;
        n = fnew(F_EXEC, NULL, NULL);
        while (fi < fn_ && strcmp(fa[fi], ";") && !(fi > start && !strcmp(fa[fi], "+") && !strcmp(fa[fi - 1], "{}"))) fi++;
        if (fi >= fn_ || fi == start) fdie("missing argument to `-exec'");
        n->plus = fa[fi][0] == '+';
        n->argc = fi - start - n->plus;
        n->argv = xmalloc((n->argc + 1) * sizeof *n->argv);
        memcpy(n->argv, fa + start, n->argc * sizeof *n->argv);
        n->argv[n->argc] = NULL;
        fi++;
        if (n->plus) { f_plus = xrealloc(f_plus, (f_nplus + 1) * sizeof *f_plus); f_plus[f_nplus++] = n; }
        return n;
    }
    if (!strcmp(t, "-maxdepth") || !strcmp(t, "-mindepth")) {
        long v = fnum(farg(t), t);
        if (t[2] == 'a') f_max = v; else f_min = v;
        return fnew(F_TRUE, NULL, NULL);
    }
    if (!strcmp(t, "-depth") || !strcmp(t, "-d")) { f_depth = f_given_depth = 1; return fnew(F_TRUE, NULL, NULL); }
    if (!strcmp(t, "-xdev") || !strcmp(t, "-mount")) { f_xdev = 1; return fnew(F_TRUE, NULL, NULL); }
    if (!strcmp(t, "-follow")) { f_follow = 2; return fnew(F_TRUE, NULL, NULL); }
    if (!strcmp(t, "-noleaf") || !strcmp(t, "-ignore_readdir_race") || !strcmp(t, "-nowarn") || !strcmp(t, "-warn")) return fnew(F_TRUE, NULL, NULL);
    if (t[0] == '-') fdie("unknown predicate `%s'", t);
    fdie("paths must precede expression: `%s'", t);
}

static struct fnode *f_and(void)
{
    struct fnode *n = f_primary();
    for (;;) {
        if (fi >= fn_ || !strcmp(fa[fi], "-o") || !strcmp(fa[fi], "-or") || !strcmp(fa[fi], ")") || !strcmp(fa[fi], ",")) return n;
        if (!strcmp(fa[fi], "-a") || !strcmp(fa[fi], "-and")) fi++;
        n = fnew(F_AND, n, f_primary());
    }
}
static struct fnode *f_or(void)
{
    struct fnode *n = f_and();
    for (;;) {
        if (fi < fn_ && (!strcmp(fa[fi], "-o") || !strcmp(fa[fi], "-or"))) { fi++; n = fnew(F_OR, n, f_and()); }
        else if (fi < fn_ && !strcmp(fa[fi], ",")) { fi++; n = fnew(F_COMMA, n, f_and()); }
        else return n;
    }
}

static int f_has(struct fnode *n, int op)
{
    if (!n) return 0;
    if (op < 0 ? (n->op == F_PRINT || n->op == F_PRINT0 || n->op == F_PRINTF || n->op == F_DELETE || n->op == F_EXEC) : n->op == op) return 1;
    return f_has(n->a, op) || f_has(n->b, op);
}

static int f_run(char **argv)
{
    int st;
    pid_t pid;
    fflush(stdout);
    pid = fork();
    if (pid < 0) { perr("cannot fork"); return -1; }
    if (!pid) {
        execvp(argv[0], argv);
        fprintf(stderr, "find: '%s': %s\n", argv[0], strerror(errno));
        _exit(127);
    }
    while (waitpid(pid, &st, 0) < 0) if (errno != EINTR) return -1;
    return (st & 0x7f) ? -1 : (st >> 8) & 255;
}

static void f_flush(struct fnode *n)
{
    char **v;
    int i;
    if (!n->nbatch) return;
    v = xmalloc((n->argc + n->nbatch + 1) * sizeof *v);
    for (i = 0; i < n->argc; i++) v[i] = n->argv[i];
    for (i = 0; i < n->nbatch; i++) v[n->argc + i] = n->batch[i];
    v[n->argc + n->nbatch] = NULL;
    if (f_run(v) != 0) f_status = 1;
    for (i = 0; i < n->nbatch; i++) free(n->batch[i]);
    n->nbatch = 0; n->blen = 0;
    free(v);
}

static char *f_subst(const char *arg, const char *path)
{
    size_t pl = strlen(path), n = 0;
    const char *p;
    char *r, *o;
    for (p = arg; *p; p++) if (p[0] == '{' && p[1] == '}') { n++; p++; }
    r = o = xmalloc(strlen(arg) + n * pl + 1);
    for (p = arg; *p; p++) {
        if (p[0] == '{' && p[1] == '}') { memcpy(o, path, pl); o += pl; p++; }
        else *o++ = *p;
    }
    *o = 0;
    return r;
}

static void f_printf(const char *fmt, const char *path, const struct stat *st, const char *start_path)
{
    const char *p;
    for (p = fmt; *p; p++) {
        if (*p == '\\' && p[1]) {
            p++;
            switch (*p) {
            case 'n': putchar('\n'); break; case 't': putchar('\t'); break; case '\\': putchar('\\'); break;
            case '0': putchar(0); break; case 'r': putchar('\r'); break; case 'a': putchar(7); break; case 'f': putchar('\f'); break;
            case 'v': putchar('\v'); break; case 'b': putchar('\b'); break;
            default: putchar('\\'); putchar(*p);
            }
        } else if (*p == '%' && p[1]) {
            const char *b = base_of(path);
            p++;
            switch (*p) {
            case '%': putchar('%'); break;
            case 'p': fputs(path, stdout); break;
            case 'f': fputs(b, stdout); break;
            case 'h': { const char *sl = strrchr(path, '/'); if (!sl) fputs(".", stdout); else if (sl == path) fputs("/", stdout); else fwrite(path, 1, sl - path, stdout); break; }
            case 'P': { size_t l = strlen(start_path); const char *r = path + l; if (!strncmp(path, start_path, l)) { while (*r == '/') r++; fputs(r, stdout); } break; }
            case 's': printf("%lld", (long long)st->st_size); break;
            case 'm': printf("%o", (unsigned)(st->st_mode & 07777)); break;
            case 'M': { char m[11]; st_perm(st->st_mode, m); fputs(m, stdout); break; }
            case 'n': printf("%lu", (unsigned long)st->st_nlink); break;
            case 'i': printf("%lu", (unsigned long)st->st_ino); break;
            case 'u': fputs(user_name(st->st_uid), stdout); break;
            case 'g': fputs(group_name(st->st_gid), stdout); break;
            case 'U': printf("%u", (unsigned)st->st_uid); break;
            case 'G': printf("%u", (unsigned)st->st_gid); break;
            case 'y': putchar(S_ISDIR(st->st_mode) ? 'd' : S_ISLNK(st->st_mode) ? 'l' : S_ISREG(st->st_mode) ? 'f' : S_ISBLK(st->st_mode) ? 'b' : S_ISCHR(st->st_mode) ? 'c' : S_ISFIFO(st->st_mode) ? 'p' : 's'); break;
            default: putchar('%'); putchar(*p);
            }
        } else putchar(*p);
    }
}

static const char *f_start;

static int f_eval(struct fnode *n, struct fctx *x)
{
    const struct stat *st = x->st;
    switch (n->op) {
    case F_AND: return f_eval(n->a, x) && !f_quit && f_eval(n->b, x);
    case F_OR: return f_eval(n->a, x) || (!f_quit && f_eval(n->b, x));
    case F_COMMA: f_eval(n->a, x); return f_eval(n->b, x);
    case F_NOT: return !f_eval(n->a, x);
    case F_TRUE: return 1;
    case F_FALSE: return 0;
    case F_NAME: case F_INAME: case F_PATH: case F_IPATH: {
        const char *subject = n->op == F_NAME || n->op == F_INAME ? base_of(x->path) : x->path;
        char *tmp = NULL;
        int r;
        if (n->op == F_INAME || n->op == F_IPATH) {
            char *p;
            tmp = xstrdup(subject);
            for (p = tmp; *p; p++) *p = tolower((unsigned char)*p);
            subject = tmp;
        }
        r = glob_match(n->s, subject);
        free(tmp);
        return r;
    }
    case F_LNAME: {
        char buf[PATH_MAX];
        ssize_t k;
        if (!S_ISLNK(st->st_mode) || (k = readlink(x->path, buf, sizeof buf - 1)) < 0) return 0;
        buf[k] = 0;
        return glob_match(n->s, buf);
    }
    case F_TYPE: case F_XTYPE: {
        struct stat t = *st;
        const char *a;
        int ty;
        if (n->op == F_XTYPE && S_ISLNK(t.st_mode) && stat(x->path, &t) < 0) lstat(x->path, &t);
        ty = S_ISDIR(t.st_mode) ? 'd' : S_ISREG(t.st_mode) ? 'f' : S_ISLNK(t.st_mode) ? 'l' : S_ISBLK(t.st_mode) ? 'b' : S_ISCHR(t.st_mode) ? 'c' : S_ISFIFO(t.st_mode) ? 'p' : 's';
        for (a = n->s; *a; a++) if (*a == ty) return 1;
        return 0;
    }
    case F_SIZE: {
        long long blocks = n->unit == 1 ? st->st_size : (st->st_size + n->unit - 1) / n->unit;
        return n->cmp > 0 ? blocks > n->n : n->cmp < 0 ? blocks < n->n : blocks == n->n;
    }
    case F_TIME: {
        long long t = n->kind == 'a' ? st->st_atime : n->kind == 'c' ? st->st_ctime : st->st_mtime, age = f_now - t;
        if (n->unit == 86400) {
            long long d = age / 86400;
            return n->cmp > 0 ? d > n->n : n->cmp < 0 ? d < n->n : d == n->n;
        }
        return n->cmp > 0 ? age > n->n * 60 : n->cmp < 0 ? age < n->n * 60 : (age > (n->n - 1) * 60 && age <= n->n * 60);
    }
    case F_NEWER: {
        long s = n->kind == 'a' ? st->st_atime : n->kind == 'c' ? st->st_ctime : st->st_mtime;
        long ns = n->kind == 'a' ? st->st_atime_nsec : n->kind == 'c' ? st->st_ctime_nsec : st->st_mtime_nsec;
        return s > n->ref.tv_sec || (s == n->ref.tv_sec && ns > n->ref.tv_nsec);
    }
    case F_PERM: {
        mode_t m = st->st_mode & MODE_BITS;
        return n->cmp == 0 ? m == n->mode : n->cmp == 1 ? (m & n->mode) == n->mode : (!n->mode || (m & n->mode));
    }
    case F_USER: return st->st_uid == (uid_t)n->n;
    case F_GROUP: return st->st_gid == (gid_t)n->n;
    case F_UID: return n->cmp > 0 ? (long)st->st_uid > n->n : n->cmp < 0 ? (long)st->st_uid < n->n : (long)st->st_uid == n->n;
    case F_GID: return n->cmp > 0 ? (long)st->st_gid > n->n : n->cmp < 0 ? (long)st->st_gid < n->n : (long)st->st_gid == n->n;
    case F_NOUSER: return !getpwuid(st->st_uid);
    case F_NOGROUP: return !getgrgid(st->st_gid);
    case F_LINKS: return n->cmp > 0 ? (long)st->st_nlink > n->n : n->cmp < 0 ? (long)st->st_nlink < n->n : (long)st->st_nlink == n->n;
    case F_INUM: return n->cmp > 0 ? (long)st->st_ino > n->n : n->cmp < 0 ? (long)st->st_ino < n->n : (long)st->st_ino == n->n;
    case F_ACCESS: return access(x->path, n->kind) == 0;
    case F_EMPTY:
        if (S_ISREG(st->st_mode)) return st->st_size == 0;
        if (S_ISDIR(st->st_mode)) {
            DIR *d = opendir(x->path);
            struct dirent *e;
            int empty = 1;
            if (!d) return 0;
            while ((e = readdir(d))) if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) { empty = 0; break; }
            closedir(d);
            return empty;
        }
        return 0;
    case F_PRUNE: x->prune = 1; return 1;
    case F_QUIT: f_quit = 1; return 1;
    case F_PRINT: puts(x->path); return 1;
    case F_PRINT0: fputs(x->path, stdout); putchar(0); return 1;
    case F_PRINTF: f_printf(n->s, x->path, st, f_start); return 1;
    case F_DELETE:
        if (!strcmp(x->path, ".")) return 1;
        if (S_ISDIR(st->st_mode) ? rmdir(x->path) : unlink(x->path)) { fprintf(stderr, "find: cannot delete '%s': %s\n", x->path, strerror(errno)); f_status = 1; return 0; }
        return 1;
    case F_EXEC:
        if (n->plus) {
            if (n->nbatch == n->batchcap) { n->batchcap = n->batchcap ? n->batchcap * 2 : 64; n->batch = xrealloc(n->batch, n->batchcap * sizeof *n->batch); }
            n->batch[n->nbatch++] = xstrdup(x->path);
            n->blen += strlen(x->path) + 1;
            if (n->blen > 65536) f_flush(n);
            return 1;
        } else {
            char **v = xmalloc((n->argc + 1) * sizeof *v);
            int i, r;
            for (i = 0; i < n->argc; i++) v[i] = f_subst(n->argv[i], x->path);
            v[n->argc] = NULL;
            r = f_run(v);
            for (i = 0; i < n->argc; i++) free(v[i]);
            free(v);
            return r == 0;
        }
    }
    return 0;
}

static struct fnode *f_root;

static void f_walk(const char *path, int level, dev_t topdev)
{
    struct stat st;
    struct fctx x;
    int isdir;
    if (f_quit) return;
    if ((f_follow == 2 || (f_follow == 1 && !level) ? stat(path, &st) : lstat(path, &st)) < 0) {
        if (f_follow && lstat(path, &st) == 0) goto ok;
        fprintf(stderr, "find: '%s': %s\n", path, strerror(errno));
        f_status = 1;
        return;
    }
ok:
    x.path = path; x.st = &st; x.prune = 0;
    isdir = S_ISDIR(st.st_mode);
    if (!f_depth && level >= f_min) f_eval(f_root, &x);
    if (isdir && !x.prune && level < f_max && !f_quit && !(f_xdev && level && st.st_dev != topdev)) {
        DIR *d = opendir(path);
        if (!d) { fprintf(stderr, "find: '%s': %s\n", path, strerror(errno)); f_status = 1; }
        else {
            struct dirent *e;
            char **v = NULL;
            int n = 0, cap = 0, i;
            while ((e = readdir(d))) {
                if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
                if (n == cap) { cap = cap ? cap * 2 : 32; v = xrealloc(v, cap * sizeof *v); }
                v[n++] = xstrdup(e->d_name);
            }
            closedir(d);
            for (i = 0; i < n; i++) {
                size_t pl = strlen(path);
                char *child = xmalloc(pl + strlen(v[i]) + 2);
                memcpy(child, path, pl);
                if (pl && path[pl - 1] != '/') child[pl++] = '/';
                strcpy(child + pl, v[i]);
                f_walk(child, level + 1, topdev);
                free(child); free(v[i]);
            }
            free(v);
        }
    }
    if (f_depth && level >= f_min && !f_quit) f_eval(f_root, &x);
}

static int t_find(int argc, char **argv)
{
    int i, first, pend;
    fa = argv; fn_ = argc; fi = 1;
    while (fi < fn_ && (!strcmp(fa[fi], "-H") || !strcmp(fa[fi], "-L") || !strcmp(fa[fi], "-P"))) { f_follow = fa[fi][1] == 'L' ? 2 : fa[fi][1] == 'H'; fi++; }
    first = fi;
    while (fi < fn_ && (fa[fi][0] != '-' || !fa[fi][1]) && strcmp(fa[fi], "(") && strcmp(fa[fi], "!") && strcmp(fa[fi], ")") && strcmp(fa[fi], ",")) fi++;
    pend = fi;
    char **from = NULL; size_t nfrom = 0;
    if (fi < fn_ && !strcmp(fa[fi], "-files0-from")) { /* the starting points come from a file, each ended by a NUL */
        char *d; size_t dl, k;
        int fd;
        if (fi + 1 >= fn_) fdie("missing argument to `-files0-from'");
        if (pend != first) fdie("extra operand `%s'", fa[first]);
        if ((fd = open_input(fa[fi + 1])) < 0 || read_all(fd, &d, &dl) < 0) fdie("cannot read %s: %s", fa[fi + 1], strerror(errno));
        if (fd) close(fd);
        from = xmalloc((dl + 1) * sizeof *from);
        for (k = 0; k < dl; k += strlen(d + k) + 1)
            if (d[k]) from[nfrom++] = d + k;
        fi += 2;
    }
    if (fi < fn_ && !strcmp(fa[fi], "--help")) { print_usage(); return 0; }
    if (fi < fn_) {
        f_root = f_or();
        if (fi < fn_) fdie("unexpected extra predicate `%s'", fa[fi]);
        if (f_has(f_root, F_DELETE) && f_has(f_root, F_PRUNE) && !f_given_depth) fdie("The -delete action automatically turns on -depth, but -prune does nothing when -depth is in effect.  If you want to carry on anyway, just explicitly use the -depth option.");
        if (!f_has(f_root, -1)) f_root = fnew(F_AND, f_root, fnew(F_PRINT, NULL, NULL));
    } else f_root = fnew(F_PRINT, NULL, NULL);
    f_now = time(NULL);
    if (!from) { from = fa + first; nfrom = pend - first; if (!nfrom) from = (char *[]){ "." }, nfrom = 1; }
    for (i = 0; i < (int)nfrom && !f_quit; i++) {
        struct stat st;
        f_start = from[i];
        if (stat(from[i], &st) < 0 && lstat(from[i], &st) < 0) st.st_dev = 0;
        f_walk(from[i], 0, st.st_dev);
    }
    for (i = 0; i < f_nplus; i++) f_flush(f_plus[i]);
    return finish_stdout() ? 1 : f_status;
}

/* ---- xargs ---- */

struct xitem { char *s; int eol; };

/* the input as items. by default blanks and newlines separate them, quotes and backslashes group, and a line that ends
 * in a blank carries on into the next one. with -I only newlines separate. -0 and -d split at one byte and nothing else */
static size_t x_items(char *d, size_t len, int delim, int onlynl, struct xitem **out, int *badquote)
{
    struct xitem *v = NULL;
    size_t n = 0, cap = 0, i = 0;
    char *b = xmalloc(len + 1);
    while (i < len) {
        size_t bl = 0;
        int quote = 0, eol = 0;
        if (delim >= 0) {
            while (i < len && d[i] != delim) b[bl++] = d[i++];
            i++;
            eol = 1;
        } else {
            while (i < len && (d[i] == '\n' || d[i] == ' ' || d[i] == '\t')) i++;
            if (i >= len) break;
            while (i < len) {
                char c = d[i];
                if (quote) {
                    if (c == '\n') break;
                    if (c == quote) quote = 0; else b[bl++] = c;
                    i++;
                    continue;
                }
                if (c == '\n') { eol = 1; i++; break; }
                if (!onlynl && (c == ' ' || c == '\t')) {
                    while (i < len && (d[i] == ' ' || d[i] == '\t')) i++;
                    if (i < len && d[i] == '\n') i++;
                    break;
                }
                if (c == '\'' || c == '"') { quote = c; i++; continue; }
                if (c == '\\' && i + 1 < len) { b[bl++] = d[i + 1]; i += 2; continue; }
                b[bl++] = c; i++;
            }
            if (quote) { *badquote = quote; break; }
            if (i >= len) eol = 1;
        }
        if (*badquote) break;
        if (n == cap) { cap = cap ? cap * 2 : 64; v = xrealloc(v, cap * sizeof *v); }
        b[bl] = 0;
        v[n].s = xstrdup(b); v[n].eol = eol; n++;
    }
    free(b);
    *out = v;
    return n;
}

static void xq_die(int quote)
{
    die(1, "unmatched %s quote; by default quotes are special to xargs unless you use the -0 option", quote == '"' ? "double" : "single");
}

static int x_exec(char **argv, int verbose)
{
    int st, i;
    pid_t pid;
    if (verbose) { for (i = 0; argv[i]; i++) fprintf(stderr, "%s%s", i ? " " : "", argv[i]); fputc('\n', stderr); }
    fflush(stdout);
    pid = fork();
    if (pid < 0) die(1, "cannot fork: %s", strerror(errno));
    if (!pid) {
        execvp(argv[0], argv);
        fprintf(stderr, "%s: failed to run command '%s': %s\n", prog, argv[0], strerror(errno));
        _exit(errno == ENOENT ? 127 : 126);
    }
    while (waitpid(pid, &st, 0) < 0) if (errno != EINTR) die(1, "waitpid: %s", strerror(errno));
    if (st & 0x7f) die(125, "%s: terminated by signal %d", argv[0], st & 0x7f);
    st = (st >> 8) & 255;
    if (st == 126 || st == 127) exit(st);
    if (st == 255) die(124, "%s: exited with status 255; aborting", argv[0]);
    return st;
}

static int t_xargs(int argc, char **argv)
{
    static const struct opt lo[] = {
        { "null", 0, '0' }, { "arg-file", 1, 'a' }, { "delimiter", 1, 'd' }, { "eof", 2, 'e' }, { "replace", 2, 'i' }, { "max-lines", 2, 'l' },
        { "max-args", 1, 'n' }, { "max-procs", 1, 'P' }, { "no-run-if-empty", 0, 'r' }, { "max-chars", 1, 's' }, { "verbose", 0, 't' },
        { "exit", 0, 'x' }, { NULL, 0, 0 } };
    int c, delim = -1, norun = 0, verbose = 0, exitbig = 0, fd = 0, status = 0, ncmd, i, badquote = 0;
    const char *repl = NULL, *eofs = NULL;
    unsigned long maxargs = 0, maxlines = 0, maxchars = 131072, v;
    char **cmd, *d;
    size_t len, n, k, cmdsize = 0;
    struct xitem *it;
    usage_status = 1;
    opts_reset();
    while ((c = getopts(argc, argv, "+0a:d:E:e::I:i::L:l::n:P:rs:tx", lo)))
        switch (c) {
        case '0': delim = 0; break;
        case 'a': fd = open(optarg, O_RDONLY); if (fd < 0) die(1, "Cannot open input file '%s': %s", optarg, strerror(errno)); break;
        case 'd':
            if (!strcmp(optarg, "\\n")) delim = '\n'; else if (!strcmp(optarg, "\\t")) delim = '\t'; else if (!strcmp(optarg, "\\0")) delim = 0;
            else if (!strcmp(optarg, "\\\\")) delim = '\\'; else if (strlen(optarg) == 1) delim = (unsigned char)optarg[0];
            else die(1, "Invalid input delimiter specification %s: the delimiter must be either a single character or an escape sequence starting with \\", optarg);
            break;
        case 'E': eofs = optarg; break;
        case 'e': eofs = optarg && *optarg ? optarg : NULL; break;
        case 'I': repl = optarg; maxlines = 1; maxargs = 0; break;
        case 'i': repl = optarg ? optarg : "{}"; maxlines = 1; maxargs = 0; break;
        case 'L': case 'l':
            if (optarg) { if (!parse_ulong(optarg, &v) || !v) die(1, "invalid number for -%c option", c); maxlines = v; } else maxlines = 1;
            maxargs = 0; repl = NULL;
            break;
        case 'n': if (!parse_ulong(optarg, &v) || !v) die(1, "invalid number for -n option"); maxargs = v; maxlines = 0; repl = NULL; break;
        case 's': if (!parse_ulong(optarg, &maxchars)) die(1, "invalid number for -s option"); break;
        case 'r': norun = 1; break;
        case 't': verbose = 1; break;
        case 'x': exitbig = 1; break;
        case 'P': break;
        }
    ncmd = nops ? nops : 1;
    cmd = xmalloc((ncmd + 2) * sizeof *cmd);
    if (nops) memcpy(cmd, ops, nops * sizeof *cmd); else cmd[0] = "echo";
    for (i = 0; i < ncmd; i++) cmdsize += strlen(cmd[i]) + 1;
    if (read_all(fd, &d, &len) < 0) die(1, "%s", strerror(errno));
    n = x_items(d, len, delim, repl != NULL, &it, &badquote);
    if (eofs && delim < 0) for (k = 0; k < n; k++) if (!strcmp(it[k].s, eofs)) { n = k; break; }
    if (repl) {
        for (k = 0; k < n; k++) {
            char **av = xmalloc((ncmd + 1) * sizeof *av);
            for (i = 0; i < ncmd; i++) {
                const char *p = cmd[i], *hit;
                struct sbuf b = { 0 };
                size_t rl = strlen(repl);
                while (*repl && (hit = strstr(p, repl))) { sb_add(&b, p, hit - p); sb_add(&b, it[k].s, strlen(it[k].s)); p = hit + rl; }
                sb_add(&b, p, strlen(p));
                sb_add(&b, "", 1);
                av[i] = b.p;
            }
            av[ncmd] = NULL;
            if (x_exec(av, verbose)) status = 123;
        }
        if (badquote) xq_die(badquote);
        return status;
    }
    {
        char **batch = xmalloc((ncmd + n + 1) * sizeof *batch);
        size_t nb = 0, size = cmdsize, lines = 0;
        memcpy(batch, cmd, ncmd * sizeof *batch);
        if (cmdsize > maxchars) die(1, "can not fit single argument within argument list size limit");
        for (k = 0; k < n; k++) {
            size_t l = strlen(it[k].s) + 1;
            if (nb && size + l > maxchars) {
                if (exitbig && (maxargs || maxlines)) die(1, "argument line too long");
                batch[ncmd + nb] = NULL;
                if (x_exec(batch, verbose)) status = 123;
                nb = 0; size = cmdsize; lines = 0;
            }
            if (size + l > maxchars) die(1, "can not fit single argument within argument list size limit");
            batch[ncmd + nb++] = it[k].s;
            size += l;
            if (it[k].eol) lines++;
            if ((maxargs && nb >= maxargs) || (maxlines && lines >= maxlines)) {
                batch[ncmd + nb] = NULL;
                if (x_exec(batch, verbose)) status = 123;
                nb = 0; size = cmdsize; lines = 0;
            }
        }
        if (nb || (!n && !norun && !badquote)) {
            batch[ncmd + nb] = NULL;
            if (x_exec(batch, verbose)) status = 123;
        }
    }
    if (badquote) xq_die(badquote);
    return status;
}

/* ---- dir vdir ---- */

static int t_dir(int argc, char **argv)
{
    char **v = xmalloc((argc + 4) * sizeof *v);
    int i, n = 0;
    v[n++] = argv[0];
    v[n++] = !strcmp(prog, "vdir") ? "-l" : "-C";
    v[n++] = "-b";
    for (i = 1; i < argc; i++) v[n++] = argv[i];
    v[n] = NULL;
    return t_ls(n, v);
}

/* ---- kill ---- */

#ifdef __FreeBSD__
static const char *const signames[] = { NULL, "HUP", "INT", "QUIT", "ILL", "TRAP", "ABRT", "EMT", "FPE", "KILL", "BUS", "SEGV", "SYS", "PIPE",
    "ALRM", "TERM", "URG", "STOP", "TSTP", "CONT", "CHLD", "TTIN", "TTOU", "IO", "XCPU", "XFSZ", "VTALRM", "PROF", "WINCH", "INFO", "USR1", "USR2",
    "THR", "LIBRT" };
#define RTMIN 65
#define RTMAX 126
#else
static const char *const signames[] = { NULL, "HUP", "INT", "QUIT", "ILL", "TRAP", "ABRT", "BUS", "FPE", "KILL", "USR1", "SEGV", "USR2", "PIPE",
    "ALRM", "TERM", "STKFLT", "CHLD", "CONT", "STOP", "TSTP", "TTIN", "TTOU", "URG", "XCPU", "XFSZ", "VTALRM", "PROF", "WINCH", "POLL", "PWR", "SYS" };
#define RTMIN 34
#define RTMAX 64
#endif
#define NSIGNAMES ((int)(sizeof signames / sizeof signames[0]))

static int sig_number(const char *s)
{
    unsigned long n;
    int i;
    if (parse_ulong(s, &n)) return n <= RTMAX ? (int)n : -1;
    if (!strncasecmp(s, "SIG", 3)) s += 3;
    for (i = 1; i < NSIGNAMES; i++) if (!strcasecmp(s, signames[i])) return i;
    if (!strcasecmp(s, "EXIT")) return 0;
    if (!strcasecmp(s, "IO") || !strcasecmp(s, "POLL")) return SIGIO;
    if (!strcasecmp(s, "CLD")) return SIGCHLD;
    if (!strcasecmp(s, "IOT")) return 6;
    if (!strcasecmp(s, "RTMIN")) return RTMIN;
    if (!strcasecmp(s, "RTMAX")) return RTMAX;
    if (!strncasecmp(s, "RTMIN+", 6) && parse_ulong(s + 6, &n) && n < 31) return RTMIN + n;
    if (!strncasecmp(s, "RTMAX-", 6) && parse_ulong(s + 6, &n) && n < 31) return RTMAX - n;
    return -1;
}

static const char *sig_name(int n, char *buf)
{
    if (n > 0 && n < NSIGNAMES) return signames[n];
    if (n == RTMIN) return "RTMIN";
    if (n == RTMAX) return "RTMAX";
    if (n > RTMIN && n <= (RTMIN + RTMAX) / 2) { sprintf(buf, "RTMIN+%d", n - RTMIN); return buf; }
    if (n > RTMIN && n < RTMAX) { sprintf(buf, "RTMAX-%d", RTMAX - n); return buf; }
    return NULL;
}

static int t_kill(int argc, char **argv)
{
    int sig = SIGTERM, i = 1, bad = 0;
    char nb[16];
    if (argc > 1 && (!strcmp(argv[1], "-l") || !strcmp(argv[1], "--list") || !strcmp(argv[1], "-t") || !strcmp(argv[1], "--table"))) {
        int table = argv[1][1] == 't' || argv[1][2] == 't';
        if (argc == 2) {
            int n, col = 0, w;
            for (n = 1; n <= RTMAX; n++) {
                const char *s = sig_name(n, nb);
                if (!s) continue;
                if (table) { printf("%2d %-8s%s", n, s, ++col % 4 ? "" : "\n"); continue; }
                w = strlen(s) + 1;
                if (col && col + w > 80) { putchar('\n'); col = 0; }
                printf("%s%s", col ? " " : "", s);
                col += w;
            }
            if (!table || col % 4) putchar('\n');
            return finish_stdout() ? 1 : 0;
        }
        for (i = 2; i < argc; i++) {
            int n = sig_number(argv[i]);
            unsigned long v;
            if (parse_ulong(argv[i], &v)) { if (v > 128) v &= 127; n = (int)v; const char *s = sig_name(n, nb); if (!s) { say("%s: invalid signal", argv[i]); bad = 1; } else puts(s); }
            else if (n < 0) { say("%s: invalid signal", argv[i]); bad = 1; }
            else if (table) printf("%2d %s\n", n, sig_name(n, nb));
            else printf("%d\n", n);
        }
        return finish_stdout() ? 1 : bad;
    }
    if (argc > 1 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))) { print_usage(); return 0; }
    if (argc > 1 && (!strcmp(argv[1], "-s") || !strcmp(argv[1], "--signal") || !strcmp(argv[1], "-n"))) {
        if (argc < 3) { say("option requires an argument -- 's'"); usage_error(); }
        if ((sig = sig_number(argv[2])) < 0) die(1, "invalid signal '%s'", argv[2]);
        i = 3;
    } else if (argc > 1 && !strncmp(argv[1], "--signal=", 9)) {
        if ((sig = sig_number(argv[1] + 9)) < 0) die(1, "invalid signal '%s'", argv[1] + 9);
        i = 2;
    } else if (argc > 1 && argv[1][0] == '-' && argv[1][1] && strcmp(argv[1], "--")) {
        if ((sig = sig_number(argv[1] + 1)) < 0) die(1, "invalid signal '%s'", argv[1] + 1);
        i = 2;
    }
    if (i < argc && !strcmp(argv[i], "--")) i++;
    if (i >= argc) { say("not enough arguments"); usage_error(); }
    for (; i < argc; i++) {
        long pid;
        char *end;
        errno = 0;
        pid = strtol(argv[i], &end, 10);
        if (!*argv[i] || *end) { say("failed to parse argument: '%s'", argv[i]); bad = 1; continue; }
        if (kill((pid_t)pid, sig) < 0) { say("(%ld): %s", pid, strerror(errno)); bad = 1; }
    }
    return bad;
}

/* ---- peek ----
 * the pager. the whole file (or stdin) goes into memory, a screenful shows, keys move it:
 * j, down, enter: a line down   k, up: a line up   space, f: a page down   b: a page up
 * g / G: top / bottom   /text: search   n: next match   q: quit
 * colour codes and man's overstrike are taken out. when stdout isn't a terminal it's just cat */

struct pk_row { const char *s; size_t n; };
static struct pk_row *pk_row;
static size_t pk_nrows;
static int pk_h, pk_w;

/* cut the text into screen rows: a line longer than the screen goes on the next row */
static void pk_wrap(const char *b, size_t len)
{
    size_t cap = 1024, i = 0;
    pk_nrows = 0;
    pk_row = xrealloc(pk_row, cap * sizeof *pk_row);
    while (i < len || (i == len && pk_nrows == 0)) {
        size_t start = i; int col = 0;
        while (i < len && b[i] != '\n') {
            int w = b[i] == '\t' ? 8 - col % 8 : ((unsigned char)b[i] & 0xC0) == 0x80 ? 0 : 1;
            if (col + w > pk_w) break;
            col += w; i++;
        }
        if (pk_nrows == cap) { cap *= 2; pk_row = xrealloc(pk_row, cap * sizeof *pk_row); }
        pk_row[pk_nrows].s = b + start; pk_row[pk_nrows].n = i - start; pk_nrows++;
        if (i < len && b[i] == '\n') { i++; if (i == len) break; }
        if (i >= len) break;
    }
}

/* what git and man send a pager, made plain: colour and other escape codes go (ESC [ ... letter, ESC ] ... BEL),
 * and man's overstrike, "x BS x" for bold and "_ BS x" for underline, is just x. done in place, the text only shrinks */
static size_t pk_clean(char *b, size_t len)
{
    size_t i = 0, o = 0;
    while (i < len) {
        unsigned char c = b[i];
        if (c == 27 && i + 1 < len && b[i + 1] == '[') {          /* CSI: parameters, then one final letter */
            for (i += 2; i < len && ((unsigned char)b[i] < 0x40 || (unsigned char)b[i] > 0x7e); i++) {}
            i++;
        } else if (c == 27 && i + 1 < len && b[i + 1] == ']') {   /* OSC, like git's links: up to BEL or ESC \ */
            for (i += 2; i < len && b[i] != 7 && !(b[i] == 27 && i + 1 < len && b[i + 1] == '\\'); i++) {}
            i += i < len && b[i] == 27 ? 2 : 1;
        } else if (c == 27) i += 2;                                /* any other ESC and its one character */
        else if (c == 8 && o) {                                    /* overstrike: drop the character before */
            do o--; while (o && ((unsigned char)b[o] & 0xC0) == 0x80);
            i++;
        } else b[o++] = b[i++];
    }
    return o;
}

static int pk_size(int tty)
{
    struct winsize ws; int h = 24, w = 80;
    if (ioctl(tty, TIOCGWINSZ, &ws) == 0 && ws.ws_row && ws.ws_col) { h = ws.ws_row; w = ws.ws_col; }
    if (h == pk_h && w == pk_w) return 0;
    pk_h = h; pk_w = w;
    return 1;
}

static int pk_find(const char *pat, size_t from)
{
    size_t m = strlen(pat), r, j;
    if (!m) return -1;
    for (r = from; r < pk_nrows; r++)
        for (j = 0; j + m <= pk_row[r].n; j++)
            if (!memcmp(pk_row[r].s + j, pat, m)) return (int)r;
    return -1;
}

static int t_peek(int argc, char **argv)
{
    char *buf = NULL, *all = NULL, pat[256] = "", c;
    size_t len = 0, alen = 0, top = 0;
    int i, tty, body;
    const char *name = "stdin";
    struct termios orig, raw;
    opts_reset();
    while (getopts(argc, argv, "", NULL)) {}
    if (!nops) { if (read_all(0, &all, &alen) < 0) die(1, "-: %s", strerror(errno)); }
    else for (i = 0; i < nops; i++) {
        int fd = open_input(ops[i]);
        if (fd < 0 || read_all(fd, &buf, &len) < 0) die(1, "%s: %s", ops[i], strerror(errno));
        if (fd) close(fd);
        all = xrealloc(all, alen + len + 1); memcpy(all + alen, buf, len); alen += len; all[alen] = 0;
        free(buf);
        name = ops[0];
    }
    if (!isatty(1)) { fwrite(all, 1, alen, stdout); return finish_stdout(); }
    alen = pk_clean(all, alen);
    if ((tty = open("/dev/tty", O_RDONLY)) < 0) die(1, "/dev/tty: %s", strerror(errno));
    tcgetattr(tty, &orig); raw = orig;
    raw.c_lflag &= ~(ECHO | ICANON);
    tcsetattr(tty, TCSAFLUSH, &raw);
    fputs("\x1b[?1049h", stdout);                           /* own screen, the old one comes back on q */
    for (;;) {
        if (pk_size(1)) pk_wrap(all, alen);
        body = pk_h - 1;
        if (pk_nrows <= (size_t)body) top = 0;
        else if (top > pk_nrows - body) top = pk_nrows - body;
        fputs("\x1b[H\x1b[2J", stdout);
        for (i = 0; i < body && top + i < pk_nrows; i++) {
            fwrite(pk_row[top + i].s, 1, pk_row[top + i].n, stdout);
            fputs("\r\n", stdout);
        }
        printf("\x1b[%d;1H\x1b[7m %s  %zu-%zu/%zu  %s \x1b[0m", pk_h, name, pk_nrows ? top + 1 : 0,
               top + i, pk_nrows, top + i >= pk_nrows ? "(end) q quit" : "q quit  / search");
        fflush(stdout);
        if (read(tty, &c, 1) <= 0 || c == 'q') break;
        if (c == 'j' || c == '\n' || c == '\r') top++;
        else if (c == 'k' && top) top--;
        else if (c == ' ' || c == 'f') top += body;
        else if (c == 'b') top = top > (size_t)body ? top - body : 0;
        else if (c == 'g') top = 0;
        else if (c == 'G') top = pk_nrows;
        else if (c == 27) {                                     /* arrows and page keys */
            char s[3] = "";
            if (read(tty, s, 1) == 1 && s[0] == '[' && read(tty, s + 1, 1) == 1) {
                if (s[1] == 'B') top++;
                else if (s[1] == 'A' && top) top--;
                else if (s[1] == '6' || s[1] == '5') {
                    read(tty, s + 2, 1);                        /* the ~ */
                    if (s[1] == '6') top += body; else top = top > (size_t)body ? top - body : 0;
                }
            }
        } else if (c == '/' || c == 'n') {
            int r;
            if (c == '/') {
                size_t n = 0;
                printf("\x1b[%d;1H\x1b[2K/", pk_h); fflush(stdout);
                while (read(tty, &c, 1) == 1 && c != '\n' && c != '\r') {
                    if ((c == 127 || c == 8) && n) { n--; fputs("\b \b", stdout); }
                    else if (c >= 32 && n < sizeof pat - 1) { pat[n++] = c; putchar(c); }
                    fflush(stdout);
                }
                pat[n] = 0;
                r = pk_find(pat, top);
            } else r = pk_find(pat, top + 1);
            if (r >= 0) top = r;
        }
    }
    fputs("\x1b[?1049l", stdout); fflush(stdout);
    tcsetattr(tty, TCSAFLUSH, &orig);
    return 0;
}

/* ---- pathchk ---- */

static int t_pathchk(int argc, char **argv)
{
    static const struct opt lo[] = { { "portability", 0, 'P' }, { NULL, 0, 0 } };
    int c, posix = 0, extra = 0, bad = 0, i;
    opts_reset();
    while ((c = getopts(argc, argv, "pP", lo)))
        switch (c) { case 'p': posix = 1; break; case 'P': extra = 1; break; case 'P' + 1: break; default: break; }
    if (!nops) { say("missing operand"); usage_error(); }
    for (i = 0; i < nops; i++) {
        const char *path = ops[i], *p, *start;
        size_t plen = strlen(path), maxpath = posix ? 256 : PATH_MAX, maxname = posix ? 14 : 255;
        int ok = 1;
        if (extra || posix) {
            if (!plen) { say("empty file name"); bad = 1; continue; }
        }
        if (!extra && !posix && !plen) { say("'': No such file or directory"); bad = 1; continue; }
        if (plen >= maxpath || (posix && plen > 255)) {
            say("limit %lu exceeded by length %lu of file name '%s'", (unsigned long)(posix ? 255 : maxpath - 1), (unsigned long)plen, path);
            bad = 1; continue;
        }
        if (extra) {
            for (p = path; *p; p++) if (*p == '-' && (p == path || p[-1] == '/')) { say("leading '-' in a component of file name '%s'", path); ok = 0; break; }
            if (!ok) { bad = 1; continue; }
        }
        for (start = p = path; ok; p++) {
            if (*p == '/' || !*p) {
                size_t l = p - start;
                if (l > maxname) { say("limit %lu exceeded by length %lu of file name component '%.*s'", (unsigned long)maxname, (unsigned long)l, (int)l, start); ok = 0; break; }
                if (!*p) break;
                start = p + 1;
            } else if (posix || extra) {
                if (!(isalnum((unsigned char)*p) || strchr("._-", *p))) { say("non-portable character '%c' in file name '%s'", *p, path); ok = 0; }
            }
        }
        if (!ok) bad = 1;
    }
    return bad;
}

/* ---- who users pinky uptime ---- */

enum { UT_EMPTY, UT_RUN_LVL, UT_BOOT_TIME, UT_NEW_TIME, UT_OLD_TIME, UT_INIT, UT_LOGIN, UT_USER, UT_DEAD, UT_ACCT };

struct ut { int type, pid, term, exit; long sec; char line[33], id[5], user[33], host[257]; };

#ifdef __FreeBSD__
/* utx.active: packed records of 197 bytes, numbers big-endian, the time in microseconds */
static int ut_read(const char *file, struct ut **out)
{
    static const char types[] = { UT_EMPTY, UT_BOOT_TIME, UT_OLD_TIME, UT_NEW_TIME, UT_USER, UT_INIT, UT_LOGIN, UT_DEAD };
    unsigned char rec[197];
    struct ut *v = NULL;
    int n = 0, k, fd = open(file ? file : "/var/run/utx.active", O_RDONLY);
    *out = NULL;
    if (fd < 0 && !file && errno == ENOENT) return 0;
    if (fd < 0) { perr("%s", file ? file : "/var/run/utx.active"); return -1; }
    while (read(fd, rec, sizeof rec) == (ssize_t)sizeof rec) {
        struct ut *u;
        uint64_t t = 0;
        v = xrealloc(v, (n + 1) * sizeof *v);
        u = &v[n++];
        memset(u, 0, sizeof *u);
        u->type = rec[0] < sizeof types ? types[rec[0]] : UT_EMPTY;
        for (k = 1; k < 9; k++) t = t << 8 | rec[k];
        u->sec = t / 1000000;
        memcpy(u->id, rec + 9, 4);
        u->pid = (int)((uint32_t)rec[17] << 24 | rec[18] << 16 | rec[19] << 8 | rec[20]);
        memcpy(u->user, rec + 21, 32); memcpy(u->line, rec + 53, 16); memcpy(u->host, rec + 69, 128);
    }
    close(fd);
    *out = v;
    return n;
}
#else
static int ut_read(const char *file, struct ut **out)
{
    unsigned char rec[384];
    struct ut *v = NULL;
    int n = 0, fd = open(file ? file : "/var/run/utmp", O_RDONLY);
    if (fd < 0 && !file) fd = open("/run/utmp", O_RDONLY);
    if (fd < 0) { perr("%s", file ? file : "/var/run/utmp"); return -1; }
    while (read(fd, rec, sizeof rec) == (ssize_t)sizeof rec) {
        struct ut *u;
        int32_t i32;
        int16_t i16;
        v = xrealloc(v, (n + 1) * sizeof *v);
        u = &v[n++];
        memset(u, 0, sizeof *u);
        memcpy(&i16, rec, 2); u->type = i16;
        memcpy(&i32, rec + 4, 4); u->pid = i32;
        memcpy(u->line, rec + 8, 32); memcpy(u->id, rec + 40, 4); memcpy(u->user, rec + 44, 32); memcpy(u->host, rec + 76, 256);
        memcpy(&i16, rec + 332, 2); u->term = i16;
        memcpy(&i16, rec + 334, 2); u->exit = i16;
        memcpy(&i32, rec + 340, 4); u->sec = i32;
    }
    close(fd);
    *out = v;
    return n;
}
#endif

/* a login that has no process left is stale, the way gnulib's read_utmp drops it */
static int ut_alive(const struct ut *u)
{
#ifdef __FreeBSD__
    /* security.bsd.see_other_uids=0 hides the login process. login takes its record away itself, a boot takes them all */
    char d[48];
    snprintf(d, sizeof d, "/dev/%s", u->line);
    return !u->line[0] || access(d, F_OK) == 0;
#else
    return u->pid <= 0 || kill(u->pid, 0) == 0 || errno != ESRCH;
#endif
}
static int ut_isuser(const struct ut *u) { return u->user[0] && u->type == UT_USER && ut_alive(u); }

static int ut_cmp_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static int t_users(int argc, char **argv)
{
    struct ut *v;
    char **names;
    int n, i, k = 0;
    opts_reset();
    while (getopts(argc, argv, "", NULL)) ;
    if (nops > 1) extra_operand(ops[1]);
    if ((n = ut_read(nops ? ops[0] : NULL, &v)) < 0) return 1;
    names = xmalloc((n + 1) * sizeof *names);
    for (i = 0; i < n; i++) if (v[i].type == UT_USER && v[i].user[0] && (nops || ut_alive(&v[i]))) names[k++] = v[i].user;
    qsort(names, k, sizeof *names, ut_cmp_name);
    for (i = 0; i < k; i++) printf("%s%s", i ? " " : "", names[i]);
    if (k) putchar('\n');
    return finish_stdout() ? 1 : 0;
}

static void ut_time(long sec, char *buf, size_t cap)
{
    time_t t = sec;
    strftime(buf, cap, "%b %e %H:%M", localtime(&t));
}

/* whether the tty takes messages, and how long since it was touched */
static void ut_tty(const char *line, char *mesg, long *idle)
{
    char path[64];
    struct stat st;
    snprintf(path, sizeof path, "/dev/%s", line);
    if (stat(path, &st) < 0) { *mesg = '?'; *idle = -1; return; }
    *mesg = st.st_mode & S_IWGRP ? '+' : '-';
    *idle = time(NULL) - st.st_atime;
}

struct whocols { int mesg, idle, pid, exit; };

static void who_row(const struct whocols *c, char mesg, const char *user, const char *line, long sec, const char *idle, int pid, const char *comment)
{
    char buf[600], tm[32];
    int n = snprintf(buf, sizeof buf, "%-8s", user);
    if (c->mesg) n += snprintf(buf + n, sizeof buf - n, " %c", mesg);
    ut_time(sec, tm, sizeof tm);
    n += snprintf(buf + n, sizeof buf - n, " %-12s %s", line, tm);
    if (c->idle) n += snprintf(buf + n, sizeof buf - n, " %-6s", idle);
    if (c->pid) {
        if (pid > 0) n += snprintf(buf + n, sizeof buf - n, " %10d", pid);
        else n += snprintf(buf + n, sizeof buf - n, " %10s", "");
    }
    if (*comment) n += snprintf(buf + n, sizeof buf - n, " %s", comment);
    while (n > 0 && buf[n - 1] == ' ') buf[--n] = 0;
    puts(buf);
}

static int t_who(int argc, char **argv)
{
    static const struct opt lo[] = { { "all", 0, 'a' }, { "boot", 0, 'b' }, { "dead", 0, 'd' }, { "heading", 0, 'H' }, { "login", 0, 'l' }, { "lookup", 0, 1000 },
        { "only-current-tty", 0, 'm' }, { "process", 0, 'p' }, { "count", 0, 'q' }, { "runlevel", 0, 'r' }, { "short", 0, 's' }, { "time", 0, 't' },
        { "mesg", 0, 'T' }, { "message", 0, 'T' }, { "writable", 0, 'T' }, { "users", 0, 'u' }, { "ips", 0, 1001 }, { NULL, 0, 0 } };
    int c, all = 0, boot = 0, dead = 0, head = 0, login = 0, cur = 0, proc = 0, count = 0, runl = 0, tim = 0, mesg = 0, users = 0, i, n, sel;
    struct whocols col;
    struct ut *v;
    const char *file = NULL, *me = NULL;
    opts_reset();
    while ((c = getopts(argc, argv, "abdHlmpqrstTuw", lo)))
        switch (c) {
        case 'a': all = 1; break; case 'b': boot = 1; break; case 'd': dead = 1; break; case 'H': head = 1; break; case 'l': login = 1; break;
        case 'm': cur = 1; break; case 'p': proc = 1; break; case 'q': count = 1; break; case 'r': runl = 1; break; case 't': tim = 1; break;
        case 'T': mesg = 1; break; case 'u': users = 1; break; default: break;
        }
    if (all) boot = dead = login = proc = runl = tim = mesg = users = 1;
    if (nops == 2 && !strcasecmp(ops[0], "am") && !strcasecmp(ops[1], "i")) { cur = 1; nops = 0; }
    else if (nops > 1) extra_operand(ops[1]);
    if (nops) file = ops[0];
    sel = boot || dead || login || proc || runl || tim;
    if ((n = ut_read(file, &v)) < 0) return 1;
    if (cur) { const char *t = ttyname(0); if (!t || strncmp(t, "/dev/", 5)) return 0; me = t + 5; }
    if (count) {
        int k = 0;
        for (i = 0; i < n; i++) if (v[i].type == UT_USER && v[i].user[0] && (file || ut_alive(&v[i]))) { printf("%s%s", k ? " " : "", v[i].user); k++; }
        printf("%s# users=%d\n", k ? "\n" : "", k);
        return finish_stdout() ? 1 : 0;
    }
    col.mesg = mesg;
    col.idle = users || dead || login || runl;
    col.pid = users || sel;
    col.exit = dead;
    if (head) {
        char buf[200];
        int m = snprintf(buf, sizeof buf, "%-8s", "NAME");
        if (col.mesg) m += snprintf(buf + m, sizeof buf - m, "  ");
        m += snprintf(buf + m, sizeof buf - m, " %-12s %-12s", "LINE", "TIME");
        if (col.idle) m += snprintf(buf + m, sizeof buf - m, " %-6s", "IDLE");
        if (col.pid) m += snprintf(buf + m, sizeof buf - m, " %10s", "PID");
        m += snprintf(buf + m, sizeof buf - m, " COMMENT");
        if (col.exit) snprintf(buf + m, sizeof buf - m, "  EXIT");
        puts(buf);
    }
    for (i = 0; i < n; i++) {
        struct ut *u = &v[i];
        char comment[300] = "", idle[16] = "", name[40], m = ' ';
        long id = -1;
        if (me && strcmp(u->line, me)) continue;
        switch (u->type) {
        case UT_USER:
            if (sel && !users) continue;
            if (!u->user[0] || (!file && !ut_alive(u))) continue;
            ut_tty(u->line, &m, &id);
            if (!mesg) m = ' ';
            if (col.idle) { if (id < 0) strcpy(idle, "  ?"); else if (id < 60) strcpy(idle, "  .  "); else if (id < 24 * 3600) snprintf(idle, sizeof idle, "%02ld:%02ld", id / 3600, id / 60 % 60); else strcpy(idle, " old "); }
            if (u->host[0]) snprintf(comment, sizeof comment, "(%s)", u->host);
            who_row(&col, m, u->user, u->line, u->sec, idle, col.pid ? u->pid : 0, comment);
            break;
        case UT_BOOT_TIME: if (boot) who_row(&col, ' ', "", "system boot", u->sec, "", 0, ""); break;
        case UT_RUN_LVL:
            if (!runl) break;
            snprintf(name, sizeof name, "run-level %c", u->pid & 255 ? u->pid & 255 : ' ');
            snprintf(comment, sizeof comment, "last=%c", u->pid >> 8 & 255 ? u->pid >> 8 & 255 : 'S');
            who_row(&col, ' ', "", name, u->sec, "", 0, comment);
            break;
        case UT_LOGIN: if (login) { snprintf(comment, sizeof comment, "id=%s", u->id); who_row(&col, ' ', "LOGIN", u->line, u->sec, "", u->pid, comment); } break;
        case UT_INIT: if (proc) { snprintf(comment, sizeof comment, "id=%s", u->id); who_row(&col, ' ', "", u->line, u->sec, "", u->pid, comment); } break;
        case UT_DEAD: if (dead) { snprintf(comment, sizeof comment, "id=%-4s  term=%d exit=%d", u->id, u->term, u->exit); who_row(&col, ' ', "", u->line, u->sec, "", u->pid, comment); } break;
        case UT_NEW_TIME: if (tim) who_row(&col, ' ', "", "new time", u->sec, "", 0, ""); break;
        case UT_OLD_TIME: if (tim) who_row(&col, ' ', "", "old time", u->sec, "", 0, ""); break;
        default: break;
        }
    }
    return finish_stdout() ? 1 : 0;
}

static int t_pinky(int argc, char **argv)
{
    int c, longf = 0, nohead = 0, noname = 0, nohost = 0, noidle = 0, nodir = 0, i, n, m;
    struct ut *v;
    char hdr[200];
    opts_reset();
    while ((c = getopts(argc, argv, "lbhpswfiq", NULL)))
        switch (c) {
        case 'l': longf = 1; break; case 'f': nohead = 1; break; case 'b': nodir = 1; break; case 'w': noname = 1; break;
        case 'i': noname = nohost = 1; break; case 'q': noname = nohost = noidle = 1; break; default: break;
        }
    if (longf) {
        if (!nops) { say("no username specified; at least one must be specified when using -l"); usage_error(); }
        for (i = 0; i < nops; i++) {
            struct passwd *p = getpwnam(ops[i]);
            char name[128], *comma;
            if (!p) { printf("Login name: %-28sIn real life:  ???\n", ops[i]); continue; }
            snprintf(name, sizeof name, "%s", p->pw_gecos ? p->pw_gecos : "");
            if ((comma = strchr(name, ','))) *comma = 0;
            printf("Login name: %-28sIn real life:  %s\n", p->pw_name, name);
            if (!nodir) printf("Directory: %-29sShell:  %s\n", p->pw_dir, p->pw_shell);
            putchar('\n');
        }
        return finish_stdout() ? 1 : 0;
    }
    if ((n = ut_read(NULL, &v)) < 0) return 1;
    if (!nohead) {
        m = snprintf(hdr, sizeof hdr, "%-8s", "Login");
        if (!noname) m += snprintf(hdr + m, sizeof hdr - m, " %-19s", "Name");
        m += snprintf(hdr + m, sizeof hdr - m, "  %-8s", "TTY");
        if (!noidle) m += snprintf(hdr + m, sizeof hdr - m, " %-6s", "Idle");
        m += snprintf(hdr + m, sizeof hdr - m, " %-12s", "When");
        if (!nohost) snprintf(hdr + m, sizeof hdr - m, " Where");
        puts(hdr);
    }
    for (i = 0; i < n; i++) {
        struct ut *u = &v[i];
        struct passwd *p;
        char real[128] = "", tm[32], m1, idle[16] = "", line[600];
        long id;
        int len, j, want = nops == 0;
        if (!ut_isuser(u)) continue;
        for (j = 0; j < nops; j++) if (!strncmp(ops[j], u->user, 32)) want = 1;
        if (!want) continue;
        if ((p = getpwnam(u->user)) && p->pw_gecos) {
            char *comma;
            snprintf(real, sizeof real, "%s", p->pw_gecos);
            if ((comma = strchr(real, ','))) *comma = 0;
        }
        ut_tty(u->line, &m1, &id);
        if (id >= 60) { if (id < 24 * 3600) snprintf(idle, sizeof idle, "%02ld:%02ld", id / 3600, id / 60 % 60); else strcpy(idle, "old"); }
        ut_time(u->sec, tm, sizeof tm);
        len = snprintf(line, sizeof line, "%-8s", u->user);
        if (!noname) len += snprintf(line + len, sizeof line - len, " %-19.19s", real);
        len += snprintf(line + len, sizeof line - len, " %c%-8s", m1 == '+' ? ' ' : '*', u->line);
        if (!noidle) len += snprintf(line + len, sizeof line - len, " %-6s", idle);
        len += snprintf(line + len, sizeof line - len, " %s", tm);
        if (!nohost && u->host[0]) len += snprintf(line + len, sizeof line - len, " %s", u->host);
        while (len > 0 && line[len - 1] == ' ') line[--len] = 0;
        puts(line);
    }
    return finish_stdout() ? 1 : 0;
}

static int t_uptime(int argc, char **argv)
{
    struct ut *v;
    FILE *f;
    double la[3] = { 0, 0, 0 }, up = 0;
    long secs, days, hours, mins;
    int users = 0, n, i;
    time_t now = time(NULL);
    struct tm *tm;
    char buf[160];
    int len;
    opts_reset();
    while (getopts(argc, argv, "", NULL)) ;
    if (nops > 1) extra_operand(ops[1]);
    if ((n = ut_read(nops ? ops[0] : NULL, &v)) < 0 && nops) return 1;
    for (i = 0; i < n; i++) if (ut_isuser(&v[i])) users++;
    if (nops) { for (i = 0; i < n; i++) if (v[i].type == UT_BOOT_TIME) up = now - v[i].sec; }
    else if ((f = fopen("/proc/uptime", "r"))) { { char l[64]; up = fgets(l, sizeof l, f) ? strtod(l, NULL) : 0; } fclose(f); }
    if ((f = fopen("/proc/loadavg", "r"))) { { char l[96], *e = l; if (fgets(l, sizeof l, f)) { int k; for (k = 0; k < 3; k++) { la[k] = strtod(e, &e); } } } fclose(f); }
    tm = localtime(&now);
    secs = (long)up; days = secs / 86400; hours = secs % 86400 / 3600; mins = secs % 3600 / 60;
    len = snprintf(buf, sizeof buf, " %2d:%02d:%02d up ", tm->tm_hour, tm->tm_min, tm->tm_sec);
    if (days > 0) len += snprintf(buf + len, sizeof buf - len, "%ld day%s, ", days, days == 1 ? "" : "s");
    if (days || hours) len += snprintf(buf + len, sizeof buf - len, "%2ld:%02ld", hours, mins);
    else len += snprintf(buf + len, sizeof buf - len, "%ld min", mins);
    snprintf(buf + len, sizeof buf - len, ",  %d user%s,  load average: %.2f, %.2f, %.2f", users, users == 1 ? "" : "s", la[0], la[1], la[2]);
    puts(buf);
    return finish_stdout() ? 1 : 0;
}

/* ---- stdbuf ---- */

static int stdbuf_mode(const char *s, const char *name, char *out, size_t cap)
{
    char *end;
    unsigned long long v;
    if (!strcmp(s, "L")) { if (name[0] == 'i') return -1; snprintf(out, cap, "L"); return 0; }
    errno = 0;
    v = strtoull(s, &end, 10);
    if (end == s || errno) return -1;
    if (*end) {
        static const char suf[] = "KMGTPEZY";
        const char *p;
        int b = 1024;
        if (end[1] == 'B' && !end[2]) b = 1000, end++;
        else if (end[1]) return -1;
        else if (end[0] == 'B') { end++; goto done; }
        if (!(p = strchr(suf, *end)) || !*end) return -1;
        { int k; for (k = 0; k <= p - suf; k++) v *= b; }
    }
done:
    snprintf(out, cap, "%llu", v);
    return 0;
}

static int t_stdbuf(int argc, char **argv)
{
    static const struct opt lo[] = { { "input", 1, 'i' }, { "output", 1, 'o' }, { "error", 1, 'e' }, { NULL, 0, 0 } };
    static const char *const libs[] = { "/usr/libexec/coreutils/libstdbuf.so", "/usr/lib/coreutils/libstdbuf.so", "/usr/local/libexec/coreutils/libstdbuf.so", NULL };
    int c, i;
    char val[32], preload[PATH_MAX + 32];
    const char *lib = NULL, *old;
    opts_reset();
    while ((c = getopts(argc, argv, "+i:o:e:", lo))) {
        const char *var = c == 'i' ? "_STDBUF_I" : c == 'o' ? "_STDBUF_O" : c == 'e' ? "_STDBUF_E" : NULL;
        if (!var) continue;
        if (stdbuf_mode(optarg, c == 'i' ? "input" : c == 'o' ? "output" : "error", val, sizeof val) < 0) die(125, "invalid mode '%s'", optarg);
        setenv(var, val, 1);
        i = 1;
    }
    if (!nops) { say("missing operand"); usage_status = 125; usage_error(); }
    for (i = 0; libs[i]; i++) if (!access(libs[i], R_OK)) { lib = libs[i]; break; }
    if (!lib) die(125, "failed to find libstdbuf.so");
    old = getenv("LD_PRELOAD");
    snprintf(preload, sizeof preload, "%s%s%s", old ? old : "", old ? ":" : "", lib);
    setenv("LD_PRELOAD", preload, 1);
    execvp(ops[0], ops);
    say("failed to run command '%s': %s", ops[0], strerror(errno));
    return errno == ENOENT ? 127 : 126;
}

/* ---- chcon runcon ---- */

static int t_runcon(int argc, char **argv)
{
    opts_reset();
    while (getopts(argc, argv, "+", NULL)) ;
    if (!nops) { say("missing operand"); usage_status = 125; usage_error(); }
    die(125, "runcon may be used only on a SELinux kernel");
}

static int t_chcon(int argc, char **argv)
{
    static const struct opt lo[] = { { "reference", 1, 1003 }, { "recursive", 0, 'R' }, { "verbose", 0, 'v' }, { "user", 1, 'u' }, { "role", 1, 'l' },
        { "type", 1, 't' }, { "range", 1, 'z' }, { "no-dereference", 0, 'h' }, { "dereference", 0, 1000 }, { "preserve-root", 0, 1001 }, { "no-preserve-root", 0, 1002 }, { NULL, 0, 0 } };
    int c, i, first = 0, parts = 0, bad = 0;
    const char *ref = NULL, *ctx = NULL;
    opts_reset();
    while ((c = getopts(argc, argv, "RHLPhvu:r:l:t:", lo)))
        switch (c) { case 'u': case 'l': case 't': case 'z': parts = 1; break; default: break; }
    (void)ref;
    if (!parts) first = 1;
    if (!parts && nops < 2) { if (!nops) missing_operand(); say("missing operand after '%s'", ops[0]); usage_error(); }
    if (parts && !nops) missing_operand();
    if (!parts) ctx = ops[0];
    for (i = first; i < nops; i++) {
        say("failed to change context of '%s' to '%s': Operation not supported", ops[i], ctx ? ctx : "");
        bad = 1;
    }
    return bad;
}

/* ---- csplit ---- */

struct cspat { int kind; /* 0 line, 1 regex, 2 skip */ long n, off, rep; int inf; struct regex *re; char *text; };

static char **cs_names;
static int cs_nfiles;
static const char *cs_prefix = "xx", *cs_fmt = "%02d";
static int cs_keep, cs_quiet, cs_elide, cs_suppress, cs_open_fail;
static char *cs_sizes;
static size_t cs_nsz;

static char *cs_name(int n)
{
    char *b = xmalloc(strlen(cs_prefix) + 64), *p;
    strcpy(b, cs_prefix);
    p = b + strlen(b);
    snprintf(p, 64, cs_fmt, n);
    return b;
}

static char cs_conv(const char *f)
{
    int n = 0;
    char last = 0;
    for (; *f; f++) {
        if (*f != '%') continue;
        if (f[1] == '%') { f++; continue; }
        f++;
        while (strchr("#0+- '", *f)) f++;
        while (isdigit((unsigned char)*f)) f++;
        if (*f == '.') { f++; while (isdigit((unsigned char)*f)) f++; }
        if (!*f) die(1, "missing conversion specifier in suffix");
        if (!strchr("diuoxX", *f)) die(1, "invalid conversion specifier in suffix: %c", *f);
        if (++n > 1) die(1, "too many %% conversion specifications in suffix");
        last = *f;
    }
    if (!n) die(1, "missing conversion specifier in suffix");
    return last;
}

/* write lines [from, to) as the next file, a size line for it unless -s */
static int cs_write(const char *buf, const long *ls, long from, long to, long total)
{
    size_t a = from < total ? ls[from] : ls[total], b = to < total ? ls[to] : ls[total], len = b - a;
    char *name;
    int fd;
    if (cs_elide && !len) return 0;
    name = cs_name(cs_nfiles);
    fd = open(name, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) { say("%s: %s", name, strerror(errno)); cs_open_fail = 1; return -1; }
    if (len && write(fd, buf + a, len) != (ssize_t)len) { say("write error for '%s': %s", name, strerror(errno)); close(fd); return -1; }
    close(fd);
    cs_names = xrealloc(cs_names, (cs_nfiles + 1) * sizeof *cs_names);
    cs_names[cs_nfiles++] = name;
    if (!cs_quiet) { char t[32]; snprintf(t, sizeof t, "%zu\n", len); cs_sizes = xrealloc(cs_sizes, cs_nsz + strlen(t) + 1); strcpy(cs_sizes + cs_nsz, t); cs_nsz += strlen(t); }
    return 0;
}

static void cs_cleanup(void)
{
    int i;
    if (!cs_keep) for (i = 0; i < cs_nfiles; i++) unlink(cs_names[i]);
}

static int t_csplit(int argc, char **argv)
{
    static const struct opt lo[] = { { "suffix-format", 1, 'b' }, { "prefix", 1, 'f' }, { "keep-files", 0, 'k' }, { "digits", 1, 'n' }, { "quiet", 0, 's' },
        { "silent", 0, 's' }, { "elide-empty-files", 0, 'z' }, { "suppress-matched", 0, 1000 }, { NULL, 0, 0 } };
    int c, i, np = 0, fd, ndig = 2, havefmt = 0;
    struct cspat *pats = NULL;
    char *buf;
    size_t len, k;
    long *ls, total = 0, cur = 0, lastmatch = -1, prevn = 0, p, rep;
    int skipfail = 0;
    const char *file;
    opts_reset();
    while ((c = getopts(argc, argv, "b:f:kn:sqz", lo)))
        switch (c) {
        case 'b': cs_fmt = optarg; havefmt = 1; break; case 'f': cs_prefix = optarg; break; case 'k': cs_keep = 1; break;
        case 'n': { unsigned long n; if (!parse_ulong(optarg, &n)) die(1, "%s: invalid number", optarg); ndig = n; break; }
        case 's': case 'q': cs_quiet = 1; break; case 'z': cs_elide = 1; break; case 1000: cs_suppress = 1; break; default: break;
        }
    if (!nops) { say("missing operand"); usage_error(); }
    if (nops < 2) { say("missing operand after '%s'", ops[0]); usage_error(); }
    file = ops[0];
    if (havefmt) cs_conv(cs_fmt);
    else { char *f = xmalloc(24); snprintf(f, 24, "%%0%ud", ndig); cs_fmt = f; }
    for (i = 1; i < nops; i++) {
        const char *s = ops[i];
        struct cspat *pt;
        if (*s == '{') {
            char *e;
            struct cspat *prev = np ? &pats[np - 1] : NULL;
            if (!prev || prev->rep || prev->inf) die(1, "'%s': invalid pattern", s);
            if (!strcmp(s, "{*}")) { prev->inf = 1; continue; }
            prev->rep = strtol(s + 1, &e, 10);
            if (e == s + 1 || *e != '}' || e[1]) die(1, "'%.*s'}: integer required between '{' and '}'", (int)strlen(s) - 1, s);
            continue;
        }
        pats = xrealloc(pats, (np + 1) * sizeof *pats);
        pt = &pats[np++];
        memset(pt, 0, sizeof *pt);
        pt->text = (char *)s;
        if (*s == '/' || *s == '%') {
            char d = *s, *e = strrchr(s + 1, d), *tail;
            struct rnode *nd;
            if (!e) die(1, "%s: closing delimiter '%c' missing", s, d);
            pt->kind = d == '/' ? 1 : 2;
            tail = e + 1;
            if (*tail == '+' || *tail == '-') {
                char *q;
                pt->off = strtol(tail, &q, 10);
                if (*q || q == tail + 1) die(1, "'%s': integer expected after delimiter", s);
            } else if (*tail) die(1, "'%s': integer expected after delimiter", s);
            pt->re = re_new(0);
            nd = re_parse(pt->re, s + 1, e - s - 1, 0, 0);
            re_finish(pt->re, nd);
        } else if (isdigit((unsigned char)*s)) {
            char *e;
            pt->n = strtol(s, &e, 10);
            if (*e) die(1, "'%s': invalid pattern", s);
            if (!pt->n) die(1, "%s: line number must be greater than zero", s);
            if (pt->n < prevn) die(1, "line number '%s' is smaller than preceding line number, %ld", s, prevn);
            if (pt->n == prevn) say("warning: line number '%s' is the same as preceding line number", s);
            prevn = pt->n;
        } else die(1, "'%s': invalid pattern", s);
    }
    fd = open_input(file);
    if (fd < 0) { say("cannot open '%s' for reading: %s", file, strerror(errno)); return 1; }
    if (read_all(fd, &buf, &len) < 0) { perr("read error"); return 1; }
    ls = xmalloc((len + 2) * sizeof *ls);
    for (k = 0; k < len; ) {
        const char *nl = memchr(buf + k, '\n', len - k);
        ls[total++] = k;
        k = nl ? (size_t)(nl - buf) + 1 : len;
    }
    ls[total] = len;
    for (p = 0; p < np; p++) {
        struct cspat *pt = &pats[p];
        long nrep = pt->inf ? -1 : pt->rep;
        skipfail = pt->kind == 2;
        for (rep = 0; nrep < 0 || rep <= nrep; rep++) {
            long split;
            const char *what = pt->text;
            char where[64];
            where[0] = 0;
            if (rep) snprintf(where, sizeof where, " on repetition %ld", rep);
            if (pt->kind == 0) {
                long target = pt->n * (rep + 1);
                if (target > total || target < 1) { say("'%s': line number out of range%s", what, where); goto fail_rest; }
                split = target - 1;
                if (split < cur) { say("'%s': line number out of range%s", what, where); goto fail_rest; }
                if (cs_write(buf, ls, cur, split, total) < 0) goto fail_rest;
                cur = split; lastmatch = -1;
                if (cs_suppress && cur < total) cur++;
            } else {
                long m = -1, start = cur > lastmatch + 1 ? cur : lastmatch + 1, j;
                for (j = start; j < total; j++) {
                    size_t l = ls[j + 1] - ls[j];
                    if (l && buf[ls[j] + l - 1] == '\n') l--;
                    if (re_exec(pt->re, buf + ls[j], l, 0, 0, NULL)) { m = j; break; }
                }
                if (m < 0) {
                    if (pt->inf && rep) goto done_inf;
                    say("'%s': match not found%s", what, where);
                    goto fail_rest;
                }
                split = m + pt->off;
                if (split < cur) { say("'%s': line number out of range%s", what, where); cur = total; goto fail_rest; }
                if (split > total) { say("'%s': line number out of range%s", what, where); goto fail_rest; }
                if (pt->kind == 1) { if (cs_write(buf, ls, cur, split, total) < 0) goto fail_rest; }
                cur = split; lastmatch = m;
                if (cs_suppress && pt->kind == 1 && cur < total) cur++;
            }
        }
        continue;
done_inf:
        goto finish;
    }
finish:
    if (cs_write(buf, ls, cur, total, total) < 0) { cs_cleanup(); return 1; }
    if (cs_sizes) fputs(cs_sizes, stdout);
    return finish_stdout() ? 1 : 0;
fail_rest:
    if (!skipfail) cs_write(buf, ls, cur, total, total);
    if (cs_sizes) fputs(cs_sizes, stdout);
    cs_cleanup();
    finish_stdout();
    return 1;
}

/* ---- numfmt ---- */

enum { NF_NONE, NF_SI, NF_IEC, NF_IECI, NF_AUTO };
enum { RD_UP, RD_DOWN, RD_FROM_ZERO, RD_TOWARDS_ZERO, RD_NEAREST };
enum { IV_ABORT, IV_FAIL, IV_WARN, IV_IGNORE };

static int nf_term = '\n', nf_from, nf_to, nf_round = RD_FROM_ZERO, nf_invalid, nf_pad, nf_haspad, nf_zeroflag, nf_left, nf_fw, nf_hasfw, nf_prec = -1, nf_status;
static double nf_fromunit = 1, nf_tounit = 1;
static const char *nf_suffix = "", *nf_fpre = "", *nf_fpost = "";

static const char nf_letters[] = "KMGTPEZYRQ";

static double nf_rnd(double x)
{
    switch (nf_round) {
    case RD_UP: return ceil(x);
    case RD_DOWN: return floor(x);
    case RD_FROM_ZERO: return x < 0 ? floor(x) : ceil(x);
    case RD_TOWARDS_ZERO: return x < 0 ? ceil(x) : floor(x);
    default: return x < 0 ? ceil(x - 0.5) : floor(x + 0.5);
    }
}

static double nf_round_to(double x, int prec)
{
    double m = 1;
    int i;
    for (i = 0; i < prec; i++) m *= 10;
    return nf_rnd(x * m) / m;
}

static double nf_unit_arg(const char *s)
{
    char *e;
    double v = strtod(s, &e), m = 1;
    if (e == s || v < 1 || v != floor(v)) die(1, "invalid unit size: '%s'", s);
    if (*e) {
        const char *q = strchr(nf_letters, *e);
        int base = 1000, p;
        if (!q) die(1, "invalid unit size: '%s'", s);
        if (e[1] == 'i') { base = 1024; e++; }
        if (e[1]) die(1, "invalid unit size: '%s'", s);
        for (p = 0; p <= q - nf_letters; p++) m *= base;
    }
    return v * m;
}

static char nf_orig[160];

static int nf_parse(const char *tok0, double *val, int *decimals, int *scaled, char *err, size_t cap)
{
    const char *tok = tok0, *p, *q, *dot;
    char buf[512], *e;
    size_t sl = strlen(nf_suffix), tl;
    int digits = 0, hasdot = 0, seen_i = 0;
    double mult = 1;
    while (*tok == ' ' || *tok == '\t') tok++;
    p = tok;
    snprintf(buf, sizeof buf, "%s", p);
    tl = strlen(buf);
    while (tl && (buf[tl - 1] == ' ' || buf[tl - 1] == '\t')) buf[--tl] = 0;
    if (sl && tl >= sl && !strcmp(buf + tl - sl, nf_suffix)) buf[tl - sl] = 0;
    q = buf;
    if (*q == '-') q++;
    while (isdigit((unsigned char)*q) || (*q == '.' && !hasdot)) {
        if (*q == '.') { hasdot = 1; if (!isdigit((unsigned char)q[1])) { digits = 0; break; } }
        else digits++;
        q++;
    }
    if (!digits) { snprintf(err, cap, "invalid number: '%s'", tok); return -1; }
    dot = strchr(buf, '.');
    *decimals = dot && dot < q ? (int)(q - dot - 1) : 0;
    *val = strtod(buf, &e);
    { size_t ol = q - buf; if (ol >= sizeof nf_orig) ol = sizeof nf_orig - 1; memcpy(nf_orig, buf, ol); nf_orig[ol] = 0; }
    *scaled = 0;
    if (*q) {
        const char *l = isalpha((unsigned char)*q) ? strchr(nf_letters, toupper((unsigned char)*q)) : NULL;
        if (!l || (islower((unsigned char)*q) && *q != 'k')) { snprintf(err, cap, "invalid suffix in input: '%s'", tok); return -1; }
        if (nf_from == NF_NONE) { snprintf(err, cap, "rejecting suffix in input: '%s' (consider using --from)", tok); return -1; }
        seen_i = q[1] == 'i';
        if (seen_i && (nf_from == NF_SI || nf_from == NF_IEC)) { snprintf(err, cap, "invalid suffix in input '%s': 'i'", tok); return -1; }
        if (q[1 + seen_i]) { snprintf(err, cap, "invalid suffix in input: '%s'", tok); return -1; }
        if (nf_from == NF_IECI && !seen_i) { snprintf(err, cap, "missing 'i' suffix in input: '%s' (e.g Ki/Mi/Gi)", tok); return -1; }
        { int base = nf_from == NF_SI ? 1000 : nf_from == NF_IEC ? 1024 : seen_i ? 1024 : 1000, k; for (k = 0; k <= l - nf_letters; k++) mult *= base; }
        *scaled = 1;
    }
    *val = *val * mult * nf_fromunit;
    if (nf_fromunit != 1) *scaled = 1;
    return 0;
}

static int nf_format(char *out, size_t cap, double v, int decimals, int scaled, char *err, size_t ecap)
{
    char num[160], suf[16] = "", tail[64];
    int prec = nf_prec, base = nf_to == NF_SI ? 1000 : 1024, power = 0, useorig = 0;
    double x = v / nf_tounit;
    if (nf_to == NF_NONE) {
        if (prec >= 0) x = nf_round_to(x, prec);
        else if (scaled || nf_tounit != 1) { x = nf_rnd(x); prec = 0; }
        else { prec = decimals; useorig = 1; }
        if (fabs(x) >= 1e19) { snprintf(err, ecap, "value too large to be printed: '%g' (consider using --to)", x); return -1; }
        if (useorig) {
            const char *o = nf_orig, *z;
            int neg = *o == '-';
            if (neg) o++;
            while (o[0] == '0' && isdigit((unsigned char)o[1])) o++;
            for (z = o; *z == '0' || *z == '.'; z++) ;
            neg = neg && *z;
            snprintf(num, sizeof num, "%s%s", neg ? "-" : "", o);
        } else {
            snprintf(num, sizeof num, "%.*f", prec, x);
            if (x == 0 && num[0] == '-') memmove(num, num + 1, strlen(num));
        }
    } else {
        double ax = fabs(x), r, sx;
        int pp;
        while (ax >= base && power < 10) { ax /= base; power++; }
        sx = x < 0 ? -ax : ax;
        if (!power && prec < 0 && ax < 10) {
            double f = floor(ax), d = ax - f, e = d > 0.5 ? f + 1 : d < 0.5 ? f : fmod(f, 2) == 0 ? f : f + 1;
            snprintf(num, sizeof num, "%s%.0f", x < 0 ? "-" : "", e);
        } else if (!power && prec < 0 && fabs(r = nf_round_to(sx, 0)) < base) snprintf(num, sizeof num, "%.0f", r);
        else if (!power && prec >= 0 && fabs(r = nf_round_to(sx, prec)) < base) snprintf(num, sizeof num, "%.*f", prec, r);
        else {
            if (!power) { sx /= base; ax /= base; power = 1; }
            pp = prec >= 0 ? prec : (ax < 10 ? 1 : 0);
            r = nf_round_to(sx, pp);
            if (fabs(r) >= base && power < 10) { r /= base; power++; if (prec < 0) pp = fabs(r) < 10 ? 1 : 0; }
            else if (prec < 0) pp = fabs(r) < 10 ? 1 : 0;
            if (fabs(r) >= base) { snprintf(err, ecap, "value too large to be printed: '%g' (cannot handle values > 999Q)", v); return -1; }
            snprintf(num, sizeof num, "%.*f", pp, r);
            snprintf(suf, sizeof suf, "%c%s", power == 1 && nf_to == NF_SI ? 'k' : nf_letters[power - 1], nf_to == NF_IECI ? "i" : "");
        }
    }
    snprintf(tail, sizeof tail, "%s%s", suf, nf_suffix);
    {
        int len = strlen(num), tl = strlen(tail), pad = nf_fw - len - tl;
        char *r = out;
        r += snprintf(r, cap, "%s", nf_fpre);
        if (nf_hasfw && nf_zeroflag && !nf_left) {
            pad = nf_fw - len;
            while (pad-- > 0) *r++ = '0';
            r += sprintf(r, "%s%s", num, tail);
        } else {
            if (nf_hasfw && !nf_left) while (pad-- > 0) *r++ = ' ';
            r += sprintf(r, "%s%s", num, tail);
            if (nf_hasfw && nf_left) while (pad-- > 0) *r++ = ' ';
        }
        strcpy(r, nf_fpost);
    }
    return 0;
}

struct nfrange { long lo, hi; };

static int nf_in(const struct nfrange *r, int n, long k)
{
    int i;
    for (i = 0; i < n; i++) if (k >= r[i].lo && k <= r[i].hi) return 1;
    return 0;
}

/* converts one field; the text that goes in its place lands in out */
static int nf_field(const char *fld, int wsmode, int first, char *out, size_t cap, char *err, size_t ecap)
{
    double v;
    int dec, scaled, lead = 0;
    const char *p = fld;
    char body[640];
    while (*p == ' ' || *p == '\t') { p++; lead++; }
    if (nf_parse(fld, &v, &dec, &scaled, err, ecap) < 0) return -1;
    if (nf_format(body, sizeof body, v, dec, scaled, err, ecap) < 0) return -1;
    if (nf_haspad && !nf_hasfw) {
        int w = nf_pad < 0 ? -nf_pad : nf_pad, l = strlen(body), pad = w > l ? w - l : 0;
        char *r = out;
        if (wsmode && !first && lead) *r++ = ' ';
        if (nf_pad >= 0) { while (pad-- > 0) *r++ = ' '; strcpy(r, body); }
        else { strcpy(r, body); r += l; while (pad-- > 0) *r++ = ' '; *r = 0; }
    } else if (wsmode && lead) {
        int w = lead + (int)strlen(p), l = strlen(body), pad = w > l ? w - l : 0;
        char *r = out;
        while (pad-- > 0) *r++ = ' ';
        strcpy(r, body);
    } else snprintf(out, cap, "%s", body);
    return 0;
}

static void nf_line(const char *line, int delim, struct nfrange *rg, int nr)
{
    char out[8192], err[700];
    size_t o = 0, printed = 0;
    int ws = delim < 0;
    const char *p = line;
    long k = 0;
    if (!*p && nf_in(rg, nr, 1)) {
        if (nf_field("", ws, 1, out, sizeof out, err, sizeof err) < 0) {
            if (nf_invalid != IV_IGNORE) { fflush(stdout); say("%s", err); }
            if (nf_invalid != IV_WARN && nf_invalid != IV_IGNORE) nf_status = 2;
            if (nf_invalid == IV_ABORT) { finish_stdout(); exit(2); }
        }
        fputs(line, stdout); putchar(nf_term);
        return;
    }
    out[0] = 0;
    for (;;) {
        const char *s = p, *e;
        char fld[2048];
        size_t fl;
        k++;
        if (ws) {
            const char *t = p;
            while (*t == ' ' || *t == '\t') t++;
            if (!*t) { /* nothing left but blanks */ o += snprintf(out + o, sizeof out - o, "%s", p); break; }
            while (*t && *t != ' ' && *t != '\t') t++;
            e = t;
        } else {
            e = strchr(p, delim);
            if (!e) e = p + strlen(p);
        }
        fl = e - s;
        if (fl >= sizeof fld) fl = sizeof fld - 1;
        memcpy(fld, s, fl);
        fld[fl] = 0;
        if (nf_in(rg, nr, k)) {
            char conv[1024];
            if (nf_field(fld, ws, k == 1, conv, sizeof conv, err, sizeof err) < 0) {
                size_t skip = ws && (*s == ' ' || *s == '\t');
                if (nf_invalid != IV_IGNORE) {
                    fwrite(out + printed, 1, o - printed, stdout);
                    if (skip) putchar(*s);
                    printed = o + skip;
                    fflush(stdout);
                    say("%s", err);
                }
                if (nf_invalid != IV_WARN && nf_invalid != IV_IGNORE) nf_status = 2;
                if (nf_invalid == IV_ABORT) { finish_stdout(); exit(2); }
                if (printed > o) { o += snprintf(out + o, sizeof out - o, "%s", fld + skip); printed = o - strlen(fld + skip); }
                else o += snprintf(out + o, sizeof out - o, "%s", fld);
            } else o += snprintf(out + o, sizeof out - o, "%s", conv);
        } else o += snprintf(out + o, sizeof out - o, "%s", fld);
        if (!*e) break;
        if (!ws) { out[o++] = delim; out[o] = 0; }
        p = ws ? e : e + 1;
        if (ws && !*p) break;
    }
    fputs(out + printed, stdout); putchar(nf_term);
}

static const char *nf_q(const char *s)
{
    char *b = xmalloc(strlen(s) * 2 + 3), *p = b;
    *p++ = '\'';
    for (; *s; s++) { if (*s == '\'') *p++ = '\\'; *p++ = *s; }
    *p++ = '\'';
    *p = 0;
    return b;
}

static int nf_choice(const char *name, const char *arg, const char *const *list, int n)
{
    int i, hit = -1;
    for (i = 0; i < n; i++) {
        if (!strcmp(list[i], arg)) return i;
        if (!strncmp(list[i], arg, strlen(arg))) hit = hit == -1 ? i : -2;
    }
    if (hit >= 0) return hit;
    say("invalid argument '%s' for '--%s'", arg, name);
    fprintf(stderr, "Valid arguments are:\n");
    for (i = 0; i < n; i++) fprintf(stderr, "  - '%s'\n", list[i]);
    usage_error();
    return 0;
}

static int t_numfmt(int argc, char **argv)
{
    static const struct opt lo[] = { { "from", 1, 1 }, { "to", 1, 2 }, { "from-unit", 1, 3 }, { "to-unit", 1, 4 }, { "round", 1, 5 }, { "suffix", 1, 6 },
        { "padding", 1, 7 }, { "format", 1, 8 }, { "field", 1, 9 }, { "delimiter", 1, 'd' }, { "header", 2, 10 }, { "invalid", 1, 11 },
        { "zero-terminated", 0, 'z' }, { "grouping", 0, 12 }, { "debug", 0, 13 }, { NULL, 0, 0 } };
    static const char *const units[] = { "none", "si", "iec", "iec-i", "auto" };
    static const char *const rounds[] = { "up", "down", "from-zero", "towards-zero", "nearest" };
    static const char *const invs[] = { "abort", "fail", "warn", "ignore" };
    int c, delim = -1, zero = 0, header = 0, nr = 0, group = 0, i;
    const char *fmt = NULL, *fields = "1";
    struct nfrange rg[64];
    char *line = NULL;
    size_t cap = 0;
    ssize_t n;
    opts_reset();
    while ((c = getopts(argc, argv, "d:z", lo)))
        switch (c) {
        case 1: nf_from = nf_choice("from", optarg, units, 5); break;
        case 2: nf_to = nf_choice("to", optarg, units, 4); break;
        case 3: nf_fromunit = nf_unit_arg(optarg); break;
        case 4: nf_tounit = nf_unit_arg(optarg); break;
        case 5: nf_round = nf_choice("round", optarg, rounds, 5); break;
        case 6: nf_suffix = optarg; break;
        case 7: { char *e; long v = strtol(optarg, &e, 10); if (*e || !v) die(1, "invalid padding value '%s'", optarg); nf_pad = v; nf_haspad = 1; break; }
        case 8: fmt = optarg; break;
        case 9: fields = optarg; break;
        case 'd': if (optarg[0] && optarg[1]) die(1, "the delimiter must be a single character"); delim = (unsigned char)optarg[0]; break;
        case 10: if (optarg) { char *e; long v = strtol(optarg, &e, 10); if (*e || v < 1) die(1, "invalid header value '%s'", optarg); header = v; } else header = 1; break;
        case 11: nf_invalid = nf_choice("invalid", optarg, invs, 4); break;
        case 'z': zero = 1; break;
        case 12: group = 1; break;
        default: break;
        }
    if (fmt) {
        const char *p = fmt;
        int found = 0;
        for (; *p; p++) {
            const char *d;
            if (*p != '%') continue;
            if (p[1] == '%') { p++; continue; }
            if (found) die(1, "format %s has too many %% directives", nf_q(fmt));
            found = 1;
            d = p + 1;
            if (*d == '0') { nf_zeroflag = 1; d++; }
            if (*d == '\'') { group = 1; d++; }
            if (*d == '-') { nf_left = 1; d++; }
            if (isdigit((unsigned char)*d)) { nf_fw = 0; nf_hasfw = 1; while (isdigit((unsigned char)*d)) nf_fw = nf_fw * 10 + *d++ - '0'; }
            if (*d == '.') { d++; nf_prec = 0; while (isdigit((unsigned char)*d)) nf_prec = nf_prec * 10 + *d++ - '0'; }
            if (*d != 'f') die(1, "invalid format %s, directive must be %%[0]['][-][N][.][N]f", nf_q(fmt));
            { char *pre = xmalloc(p - fmt + 1); memcpy(pre, fmt, p - fmt); pre[p - fmt] = 0; nf_fpre = pre; }
            nf_fpost = d + 1;
            p = d;
        }
        if (!found) die(1, "format %s has no %% directive", nf_q(fmt));
    }
    if (group && nf_to != NF_NONE) die(1, "grouping cannot be combined with --to");
    {
        const char *p = fields;
        while (*p) {
            char *e;
            long lo_ = 1, hi = 1000000;
            if (*p == '-') { p++; hi = isdigit((unsigned char)*p) ? strtol(p, &e, 10) : 1000000; if (!isdigit((unsigned char)*p)) e = (char *)p; }
            else {
                lo_ = strtol(p, &e, 10);
                if (e == p || lo_ < 1) die(1, "invalid field value '%s'", fields);
                hi = lo_;
                if (*e == '-') { p = e + 1; if (isdigit((unsigned char)*p)) hi = strtol(p, &e, 10); else { hi = 1000000; e = (char *)p; } }
            }
            p = e;
            if (nr == 64) die(1, "too many fields");
            rg[nr].lo = lo_; rg[nr].hi = hi; nr++;
            if (*p == ',') p++; else if (*p) die(1, "invalid field value '%s'", fields);
        }
    }
    if (zero) nf_term = 0;
    if (nops) {
        for (i = 0; i < nops; i++) nf_line(ops[i], delim, rg, nr);
    } else {
        long ln = 0;
        while ((n = getdelim(&line, &cap, zero ? 0 : '\n', stdin)) >= 0) {
            if (n && line[n - 1] == (zero ? 0 : '\n')) line[--n] = 0;
            if (++ln <= header) { fputs(line, stdout); putchar(nf_term); continue; }
            nf_line(line, delim, rg, nr);
        }
    }
    return finish_stdout() ? 1 : nf_status;
}

static const char *const dc_db[] = {
    "# colors for ls --color, in the dircolors format\n",
    "# TERM and COLORTERM lines say which terminals the lines after them are for\n",
    "\n",
    "COLORTERM ?*\n",
    "TERM Eterm\n",
    "TERM ansi\n",
    "TERM *color*\n",
    "TERM con[0-9]*x[0-9]*\n",
    "TERM cons25\n",
    "TERM console\n",
    "TERM cygwin\n",
    "TERM *direct*\n",
    "TERM dtterm\n",
    "TERM gnome\n",
    "TERM hurd\n",
    "TERM jfbterm\n",
    "TERM konsole\n",
    "TERM kterm\n",
    "TERM linux\n",
    "TERM linux-c\n",
    "TERM mlterm\n",
    "TERM putty\n",
    "TERM rxvt*\n",
    "TERM screen*\n",
    "TERM st\n",
    "TERM terminator\n",
    "TERM tmux*\n",
    "TERM vt100\n",
    "TERM vt220\n",
    "TERM xterm*\n",
    "\n",
    "# file types\n",
    "RESET 0\n",
    "DIR 01;34\n",
    "LINK 01;36\n",
    "MULTIHARDLINK 00\n",
    "FIFO 40;33\n",
    "SOCK 01;35\n",
    "DOOR 01;35\n",
    "BLK 40;33;01\n",
    "CHR 40;33;01\n",
    "ORPHAN 01;05;37;41\n",
    "MISSING 01;05;37;41\n",
    "SETUID 37;41\n",
    "SETGID 30;43\n",
    "CAPABILITY 00\n",
    "STICKY_OTHER_WRITABLE 30;42\n",
    "OTHER_WRITABLE 34;42\n",
    "STICKY 37;44\n",
    "EXEC 01;32\n",
    "\n",
    "# file name endings\n",
    ".7z 01;31\n",
    ".ace 01;31\n",
    ".alz 01;31\n",
    ".apk 01;31\n",
    ".arc 01;31\n",
    ".arj 01;31\n",
    ".bz 01;31\n",
    ".bz2 01;31\n",
    ".cab 01;31\n",
    ".cpio 01;31\n",
    ".crate 01;31\n",
    ".deb 01;31\n",
    ".drpm 01;31\n",
    ".dwm 01;31\n",
    ".dz 01;31\n",
    ".ear 01;31\n",
    ".egg 01;31\n",
    ".esd 01;31\n",
    ".gz 01;31\n",
    ".jar 01;31\n",
    ".lha 01;31\n",
    ".lrz 01;31\n",
    ".lz 01;31\n",
    ".lz4 01;31\n",
    ".lzh 01;31\n",
    ".lzma 01;31\n",
    ".lzo 01;31\n",
    ".pyz 01;31\n",
    ".rar 01;31\n",
    ".rpm 01;31\n",
    ".rz 01;31\n",
    ".sar 01;31\n",
    ".swm 01;31\n",
    ".t7z 01;31\n",
    ".tar 01;31\n",
    ".taz 01;31\n",
    ".tbz 01;31\n",
    ".tbz2 01;31\n",
    ".tgz 01;31\n",
    ".tlz 01;31\n",
    ".txz 01;31\n",
    ".tz 01;31\n",
    ".tzo 01;31\n",
    ".tzst 01;31\n",
    ".udeb 01;31\n",
    ".war 01;31\n",
    ".whl 01;31\n",
    ".wim 01;31\n",
    ".xz 01;31\n",
    ".z 01;31\n",
    ".zip 01;31\n",
    ".zoo 01;31\n",
    ".zst 01;31\n",
    ".avif 01;35\n",
    ".jpg 01;35\n",
    ".jpeg 01;35\n",
    ".jxl 01;35\n",
    ".mjpg 01;35\n",
    ".mjpeg 01;35\n",
    ".gif 01;35\n",
    ".bmp 01;35\n",
    ".pbm 01;35\n",
    ".pgm 01;35\n",
    ".ppm 01;35\n",
    ".tga 01;35\n",
    ".xbm 01;35\n",
    ".xpm 01;35\n",
    ".tif 01;35\n",
    ".tiff 01;35\n",
    ".png 01;35\n",
    ".svg 01;35\n",
    ".svgz 01;35\n",
    ".mng 01;35\n",
    ".pcx 01;35\n",
    ".mov 01;35\n",
    ".mpg 01;35\n",
    ".mpeg 01;35\n",
    ".m2v 01;35\n",
    ".mkv 01;35\n",
    ".webm 01;35\n",
    ".webp 01;35\n",
    ".ogm 01;35\n",
    ".mp4 01;35\n",
    ".m4v 01;35\n",
    ".mp4v 01;35\n",
    ".vob 01;35\n",
    ".qt 01;35\n",
    ".nuv 01;35\n",
    ".wmv 01;35\n",
    ".asf 01;35\n",
    ".rm 01;35\n",
    ".rmvb 01;35\n",
    ".flc 01;35\n",
    ".avi 01;35\n",
    ".fli 01;35\n",
    ".flv 01;35\n",
    ".gl 01;35\n",
    ".dl 01;35\n",
    ".xcf 01;35\n",
    ".xwd 01;35\n",
    ".yuv 01;35\n",
    ".cgm 01;35\n",
    ".emf 01;35\n",
    ".ogv 01;35\n",
    ".ogx 01;35\n",
    ".cfg 00;32\n",
    ".conf 00;32\n",
    ".diff 00;32\n",
    ".doc 00;32\n",
    ".ini 00;32\n",
    ".log 00;32\n",
    ".patch 00;32\n",
    ".pdf 00;32\n",
    ".ps 00;32\n",
    ".tex 00;32\n",
    ".txt 00;32\n",
    ".aac 00;36\n",
    ".au 00;36\n",
    ".flac 00;36\n",
    ".m4a 00;36\n",
    ".mid 00;36\n",
    ".midi 00;36\n",
    ".mka 00;36\n",
    ".mp3 00;36\n",
    ".mpc 00;36\n",
    ".ogg 00;36\n",
    ".ra 00;36\n",
    ".wav 00;36\n",
    ".oga 00;36\n",
    ".opus 00;36\n",
    ".spx 00;36\n",
    ".xspf 00;36\n",
    "*~ 00;90\n",
    "*# 00;90\n",
    ".bak 00;90\n",
    ".crdownload 00;90\n",
    ".dpkg-dist 00;90\n",
    ".dpkg-new 00;90\n",
    ".dpkg-old 00;90\n",
    ".dpkg-tmp 00;90\n",
    ".old 00;90\n",
    ".orig 00;90\n",
    ".part 00;90\n",
    ".rej 00;90\n",
    ".rpmnew 00;90\n",
    ".rpmorig 00;90\n",
    ".rpmsave 00;90\n",
    ".swp 00;90\n",
    ".tmp 00;90\n",
    ".ucf-dist 00;90\n",
    ".ucf-new 00;90\n",
    ".ucf-old 00;90\n",
    NULL };

static const struct { const char *kw, *key; } dc_keys[] = {
    { "RESET", "rs" }, { "NORMAL", "no" }, { "NORM", "no" }, { "FILE", "fi" }, { "DIR", "di" }, { "LNK", "ln" }, { "LINK", "ln" }, { "SYMLINK", "ln" },
    { "ORPHAN", "or" }, { "MISSING", "mi" }, { "FIFO", "pi" }, { "PIPE", "pi" }, { "SOCK", "so" }, { "BLK", "bd" }, { "BLOCK", "bd" }, { "CHR", "cd" },
    { "CHAR", "cd" }, { "DOOR", "do" }, { "EXEC", "ex" }, { "LEFT", "lc" }, { "LEFTCODE", "lc" }, { "RIGHT", "rc" }, { "RIGHTCODE", "rc" },
    { "END", "ec" }, { "ENDCODE", "ec" }, { "SUID", "su" }, { "SETUID", "su" }, { "SGID", "sg" }, { "SETGID", "sg" }, { "STICKY", "st" },
    { "OTHER_WRITABLE", "ow" }, { "OWR", "ow" }, { "STICKY_OTHER_WRITABLE", "tw" }, { "OWT", "tw" }, { "CAPABILITY", "ca" }, { "MULTIHARDLINK", "mh" },
    { "CLRTOEOL", "cl" }, { NULL, NULL } };

static void dc_quote(char **buf, size_t *len, size_t *cap, const char *s, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) {
        char t[8];
        int k;
        if (s[i] == '\'') memcpy(t, "'\\''", k = 4);
        else if (s[i] == ':' || s[i] == '=') { t[0] = '\\'; t[1] = s[i]; k = 2; }
        else { t[0] = s[i]; k = 1; }
        if (*len + k + 1 > *cap) { *cap = *cap * 2 + 64; *buf = xrealloc(*buf, *cap); }
        memcpy(*buf + *len, t, k);
        *len += k;
    }
}

static void dc_add(char **buf, size_t *len, size_t *cap, const char *s, size_t n)
{
    if (*len + n + 1 > *cap) { *cap = *cap * 2 + n + 64; *buf = xrealloc(*buf, *cap); }
    memcpy(*buf + *len, s, n);
    *len += n;
}

static int t_dircolors(int argc, char **argv)
{
    static const struct opt lo[] = { { "bourne-shell", 0, 'b' }, { "sh", 0, 'b' }, { "csh", 0, 'c' }, { "c-shell", 0, 'c' }, { "print-database", 0, 'p' },
        { "print-ls-colors", 0, 1000 }, { NULL, 0, 0 } };
    int c, shell = 0, print = 0, lscolors = 0, ok = 1, state = 0, i;
    const char *term = getenv("TERM"), *cterm = getenv("COLORTERM");
    char *buf = NULL;
    size_t len = 0, cap = 0, lineno = 0;
    FILE *f = NULL;
    char *line = NULL, *lp;
    size_t lcap = 0;
    const char *file = NULL;
    opts_reset();
    while ((c = getopts(argc, argv, "bcp", lo)))
        switch (c) { case 'b': shell = 1; break; case 'c': shell = 2; break; case 'p': print = 1; break; case 1000: lscolors = 1; break; default: break; }
    if (nops > 1) extra_operand(ops[1]);
    if (print && nops) {
        say("extra operand '%s'", ops[0]);
        fprintf(stderr, "file operands cannot be combined with --print-database (-p)\n");
        usage_error();
    }
    if (print && shell) { say("the options to output non shell syntax,\nand to select a shell syntax are mutually exclusive"); usage_error(); }
    if (print) {
        for (i = 0; dc_db[i]; i++) fputs(dc_db[i], stdout);
        return finish_stdout() ? 1 : 0;
    }
    if (!shell && !lscolors) {
        const char *sh = getenv("SHELL");
        size_t l;
        if (!sh || !*sh) die(1, "no SHELL environment variable, and no shell type option given");
        l = strlen(sh);
        shell = (l >= 3 && !strcmp(sh + l - 3, "csh")) ? 2 : 1;
    }
    file = nops ? ops[0] : NULL;
    if (file) {
        f = !strcmp(file, "-") ? stdin : fopen(file, "r");
        if (!f) { perr("%s", file); return 1; }
    }
    if (!term) term = "none";
    i = 0;
    for (;;) {
        char *kw, *arg, *e;
        size_t kl;
        int k;
        if (f) { ssize_t n = getline(&line, &lcap, f); if (n < 0) break; lp = line; }
        else { if (!dc_db[i]) break; lcap = strlen(dc_db[i]) + 1; line = xrealloc(line, lcap); strcpy(line, dc_db[i++]); lp = line; }
        lineno++;
        while (*lp == ' ' || *lp == '\t') lp++;
        if (!*lp || *lp == '#' || *lp == '\n') continue;
        e = lp + strlen(lp);
        while (e > lp && (e[-1] == '\n' || e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) *--e = 0;
        kw = lp;
        while (*lp && *lp != ' ' && *lp != '\t') lp++;
        kl = lp - kw;
        if (*lp) *lp++ = 0;
        while (*lp == ' ' || *lp == '\t') lp++;
        if (!*lp || *lp == '#') { say("%s:%zu: invalid line;  missing second token", file ? file : "<internal>", lineno); ok = 0; continue; }
        arg = lp;
        while (*lp && *lp != ' ' && *lp != '\t') lp++;
        *lp = 0;
        if (!strcasecmp(kw, "TERM") || !strcasecmp(kw, "COLORTERM")) {
            const char *env = kw[0] == 'T' || kw[0] == 't' ? term : cterm;
            if (env && glob_match(arg, env)) state = 3;
            else if (state != 3) state = 1;
            continue;
        }
        if (state == 3) state = 2;
        if (state == 1) continue;
        if (!strcasecmp(kw, "COLOR") || !strcasecmp(kw, "OPTIONS") || !strcasecmp(kw, "EIGHTBIT")) continue;
        if (*kw == '*' || *kw == '.') {
            if (*kw == '.') dc_add(&buf, &len, &cap, "*", 1);
            dc_quote(&buf, &len, &cap, kw, kl);
            dc_add(&buf, &len, &cap, "=", 1);
        } else {
            for (k = 0; dc_keys[k].kw; k++) if (!strcasecmp(kw, dc_keys[k].kw)) break;
            if (!dc_keys[k].kw) { say("%s:%zu: unrecognized keyword %s", file ? file : "<internal>", lineno, kw); ok = 0; continue; }
            dc_add(&buf, &len, &cap, dc_keys[k].key, 2);
            dc_add(&buf, &len, &cap, "=", 1);
        }
        dc_quote(&buf, &len, &cap, arg, strlen(arg));
        dc_add(&buf, &len, &cap, ":", 1);
    }
    if (f && f != stdin) fclose(f);
    if (!ok) return 1;
    if (!buf) buf = xstrdup("");
    buf[len] = 0;
    if (lscolors) {
        char *p = buf;
        while (*p) {
            char *v = NULL, *q = p, key[256], val[256];
            size_t kn = 0, vn = 0;
            while (*q && *q != ':') {
                if (!strncmp(q, "'\\''", 4)) { if (v) { if (vn < sizeof val - 1) val[vn++] = '\''; } else if (kn < sizeof key - 1) key[kn++] = '\''; q += 4; continue; }
                if (*q == '\\' && q[1]) q++;
                if (*q == '=' && !v && q[-1] != '\\') { v = q + 1; q++; continue; }
                if (v) { if (vn < sizeof val - 1) val[vn++] = *q; } else if (kn < sizeof key - 1) key[kn++] = *q;
                q++;
            }
            key[kn] = val[vn] = 0;
            printf("\033[%sm%s\t%s\033[0m\n", val, key, val);
            p = *q ? q + 1 : q;
        }
        return finish_stdout() ? 1 : 0;
    }
    if (shell == 2) printf("setenv LS_COLORS '%s'\n", buf);
    else printf("LS_COLORS='%s';\nexport LS_COLORS\n", buf);
    return finish_stdout() ? 1 : 0;
}

/* ---- stty ---- */

struct ktermios { unsigned iflag, oflag, cflag, lflag; unsigned char line, cc[19]; unsigned ispeed, ospeed; };

enum { SM_I, SM_O, SM_C, SM_L };

struct stmode { const char *name; int type; unsigned bits, mask; int sane; };
/* sane: 1 is set by sane, 2 is cleared by it, 0 is left alone */
static const struct stmode st_modes[] = {
    { "parenb", SM_C, 0x100, 0x100, 2 }, { "parodd", SM_C, 0x200, 0x200, 2 }, { "cmspar", SM_C, 0x40000000, 0x40000000, 2 },
    { "cs5", SM_C, 0, 0x30, 0 }, { "cs6", SM_C, 0x10, 0x30, 0 }, { "cs7", SM_C, 0x20, 0x30, 0 }, { "cs8", SM_C, 0x30, 0x30, 1 },
    { "hupcl", SM_C, 0x400, 0x400, 0 }, { "hup", SM_C, 0x400, 0x400, 0 }, { "cstopb", SM_C, 0x40, 0x40, 2 }, { "cread", SM_C, 0x80, 0x80, 1 },
    { "clocal", SM_C, 0x800, 0x800, 2 }, { "crtscts", SM_C, 0x80000000, 0x80000000, 2 },
    { "ignbrk", SM_I, 1, 1, 2 }, { "brkint", SM_I, 2, 2, 1 }, { "ignpar", SM_I, 4, 4, 0 }, { "parmrk", SM_I, 8, 8, 0 }, { "inpck", SM_I, 0x10, 0x10, 0 },
    { "istrip", SM_I, 0x20, 0x20, 0 }, { "inlcr", SM_I, 0x40, 0x40, 2 }, { "igncr", SM_I, 0x80, 0x80, 2 }, { "icrnl", SM_I, 0x100, 0x100, 1 },
    { "ixon", SM_I, 0x400, 0x400, 0 }, { "ixoff", SM_I, 0x1000, 0x1000, 2 }, { "tandem", SM_I, 0x1000, 0x1000, 2 }, { "iuclc", SM_I, 0x200, 0x200, 2 },
    { "ixany", SM_I, 0x800, 0x800, 2 }, { "imaxbel", SM_I, 0x2000, 0x2000, 1 }, { "iutf8", SM_I, 0x4000, 0x4000, 2 },
    { "opost", SM_O, 1, 1, 1 }, { "olcuc", SM_O, 2, 2, 2 }, { "ocrnl", SM_O, 8, 8, 2 }, { "onlcr", SM_O, 4, 4, 1 }, { "onocr", SM_O, 0x10, 0x10, 2 },
    { "onlret", SM_O, 0x20, 0x20, 2 }, { "ofill", SM_O, 0x40, 0x40, 2 }, { "ofdel", SM_O, 0x80, 0x80, 2 },
    { "nl0", SM_O, 0, 0x100, 1 }, { "nl1", SM_O, 0x100, 0x100, 0 }, { "cr0", SM_O, 0, 0x600, 1 }, { "cr1", SM_O, 0x200, 0x600, 0 },
    { "cr2", SM_O, 0x400, 0x600, 0 }, { "cr3", SM_O, 0x600, 0x600, 0 }, { "tab0", SM_O, 0, 0x1800, 1 }, { "tab1", SM_O, 0x800, 0x1800, 0 },
    { "tab2", SM_O, 0x1000, 0x1800, 0 }, { "tab3", SM_O, 0x1800, 0x1800, 0 }, { "bs0", SM_O, 0, 0x2000, 1 }, { "bs1", SM_O, 0x2000, 0x2000, 0 },
    { "vt0", SM_O, 0, 0x4000, 1 }, { "vt1", SM_O, 0x4000, 0x4000, 0 }, { "ff0", SM_O, 0, 0x8000, 1 }, { "ff1", SM_O, 0x8000, 0x8000, 0 },
    { "isig", SM_L, 1, 1, 1 }, { "icanon", SM_L, 2, 2, 1 }, { "iexten", SM_L, 0x8000, 0x8000, 1 }, { "echo", SM_L, 8, 8, 1 }, { "echoe", SM_L, 0x10, 0x10, 1 },
    { "crterase", SM_L, 0x10, 0x10, 1 }, { "echok", SM_L, 0x20, 0x20, 1 }, { "echonl", SM_L, 0x40, 0x40, 2 }, { "noflsh", SM_L, 0x80, 0x80, 2 },
    { "xcase", SM_L, 4, 4, 2 }, { "tostop", SM_L, 0x100, 0x100, 2 }, { "echoprt", SM_L, 0x400, 0x400, 2 }, { "prterase", SM_L, 0x400, 0x400, 2 },
    { "echoctl", SM_L, 0x200, 0x200, 1 }, { "ctlecho", SM_L, 0x200, 0x200, 1 }, { "echoke", SM_L, 0x800, 0x800, 1 }, { "crtkill", SM_L, 0x800, 0x800, 1 },
    { "flusho", SM_L, 0x1000, 0x1000, 2 }, { "extproc", SM_L, 0x10000, 0x10000, 2 }, { NULL, 0, 0, 0, 0 } };

/* the order -a lists them in, a group per line. a mask with several names is one choice among them */
static const char *const st_show[4][32] = {
    { "parenb", "parodd", "cmspar", "cs", "hupcl", "cstopb", "cread", "clocal", "crtscts", NULL },
    { "ignbrk", "brkint", "ignpar", "parmrk", "inpck", "istrip", "inlcr", "igncr", "icrnl", "ixon", "ixoff", "iuclc", "ixany", "imaxbel", "iutf8", NULL },
    { "opost", "olcuc", "ocrnl", "onlcr", "onocr", "onlret", "ofill", "ofdel", "nl", "cr", "tab", "bs", "vt", "ff", NULL },
    { "isig", "icanon", "iexten", "echo", "echoe", "echok", "echonl", "noflsh", "xcase", "tostop", "echoprt", "echoctl", "echoke", "flusho", "extproc", NULL } };

static const struct { const char *name; int idx; unsigned char def; } st_chars[] = {
    { "intr", 0, 3 }, { "quit", 1, 28 }, { "erase", 2, 127 }, { "kill", 3, 21 }, { "eof", 4, 4 }, { "eol", 11, 0 }, { "eol2", 16, 0 }, { "swtch", 7, 0 },
    { "start", 8, 17 }, { "stop", 9, 19 }, { "susp", 10, 26 }, { "rprnt", 12, 18 }, { "werase", 14, 23 }, { "lnext", 15, 22 }, { "discard", 13, 15 },
    { NULL, 0, 0 } };

static const struct { unsigned code; long speed; } st_speeds[] = { { 0, 0 }, { 1, 50 }, { 2, 75 }, { 3, 110 }, { 4, 134 }, { 5, 150 }, { 6, 200 }, { 7, 300 },
    { 8, 600 }, { 9, 1200 }, { 10, 1800 }, { 11, 2400 }, { 12, 4800 }, { 13, 9600 }, { 14, 19200 }, { 15, 38400 }, { 0x1001, 57600 }, { 0x1002, 115200 },
    { 0x1003, 230400 }, { 0x1004, 460800 }, { 0x1005, 500000 }, { 0x1006, 576000 }, { 0x1007, 921600 }, { 0x1008, 1000000 }, { 0x1009, 1152000 },
    { 0x100a, 1500000 }, { 0x100b, 2000000 }, { 0x100c, 2500000 }, { 0x100d, 3000000 }, { 0x100e, 3500000 }, { 0x100f, 4000000 }, { 0, -1 } };

static int st_col, st_max = 80;

static void st_wrap(const char *fmt, ...)
{
    char buf[200];
    va_list ap;
    int n;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    n = strlen(buf);
    if (st_col > 0) {
        if (st_col + n + 1 >= st_max) { putchar('\n'); st_col = 0; }
        else { putchar(' '); st_col++; }
    }
    fputs(buf, stdout);
    st_col += n;
}

static void st_nl(void) { if (st_col) putchar('\n'); st_col = 0; }

static unsigned *st_field(struct ktermios *t, int type) { return type == SM_I ? &t->iflag : type == SM_O ? &t->oflag : type == SM_C ? &t->cflag : &t->lflag; }

static const char *st_char(unsigned char c, char *buf)
{
    char *p = buf;
    if (!c) return "<undef>";
    if (c >= 128) { *p++ = 'M'; *p++ = '-'; c -= 128; }
    if (c < 32) { *p++ = '^'; *p++ = c + 64; }
    else if (c == 127) { *p++ = '^'; *p++ = '?'; }
    else *p++ = c;
    *p = 0;
    return buf;
}

static void st_norm(struct ktermios *t)
{
    int j;
    if (t->cflag & 0x100f0000u) return;
    for (j = 0; st_speeds[j].speed >= 0; j++)
        if (st_speeds[j].speed == (long)t->ispeed) { t->cflag |= (st_speeds[j].code & 0xf) << 16 | (st_speeds[j].code & 0x1000) << 16; return; }
    t->cflag |= 0x10000000u;
}

static int st_find(const char *name)
{
    int i;
    for (i = 0; st_modes[i].name; i++) if (!strcmp(st_modes[i].name, name)) return i;
    return -1;
}

static int st_on(const struct ktermios *t, const struct stmode *m)
{
    unsigned v = m->type == SM_I ? t->iflag : m->type == SM_O ? t->oflag : m->type == SM_C ? t->cflag : t->lflag;
    return (v & m->mask) == m->bits;
}

static void st_set(struct ktermios *t, const char *name, int on)
{
    int i = st_find(name);
    unsigned *f;
    if (i < 0) return;
    f = st_field(t, st_modes[i].type);
    if (on) *f = (*f & ~st_modes[i].mask) | st_modes[i].bits;
    else *f &= ~st_modes[i].mask;
}

static void st_sane(struct ktermios *t)
{
    int i;
    for (i = 0; st_modes[i].name; i++) {
        if (st_modes[i].sane == 1) st_set(t, st_modes[i].name, 1);
        else if (st_modes[i].sane == 2) st_set(t, st_modes[i].name, 0);
    }
    for (i = 0; st_chars[i].name; i++) t->cc[st_chars[i].idx] = st_chars[i].def;
    t->cc[6] = 1; t->cc[5] = 0;
}

static void st_print(const struct ktermios *t, int all, int ws_rows, int ws_cols, int havews)
{
    int g, i;
    long ibaud = t->ispeed, obaud = t->ospeed;
    char cb[8];
    st_col = 0;
    {
        const char *c = getenv("COLUMNS");
        char *e;
        long v = c ? strtol(c, &e, 10) : 0;
        st_max = c && *c && !*e && v > 0 ? (int)v : 80;
    }
    if (ibaud && ibaud != obaud) { st_wrap("ispeed %ld baud;", ibaud); st_wrap("ospeed %ld baud;", obaud); }
    else st_wrap("speed %ld baud;", obaud);
    if (all && havews) { st_wrap("rows %d;", ws_rows); st_wrap("columns %d;", ws_cols); }
    st_wrap("line = %d;", t->line);
    st_nl();
    for (i = 0; st_chars[i].name; i++) {
        unsigned char c = t->cc[st_chars[i].idx];
        if (all || c != st_chars[i].def) st_wrap("%s = %s;", st_chars[i].name, st_char(c, cb));
    }
    if (all || !(t->lflag & 2)) { st_wrap("min = %d;", t->cc[6]); st_wrap("time = %d;", t->cc[5]); }
    st_nl();
    for (g = 0; g < 4; g++) {
        for (i = 0; st_show[g][i]; i++) {
            const char *n = st_show[g][i];
            int k;
            if (!strcmp(n, "cs") || !strcmp(n, "nl") || !strcmp(n, "cr") || !strcmp(n, "tab") || !strcmp(n, "bs") || !strcmp(n, "vt") || !strcmp(n, "ff")) {
                char nm[8];
                int j, best = -1;
                for (j = 0; j < 8; j++) {
                    snprintf(nm, sizeof nm, "%s%d", n, !strcmp(n, "cs") ? j + 5 : j);
                    k = st_find(nm);
                    if (k >= 0 && st_on(t, &st_modes[k])) { best = k; break; }
                }
                if (best >= 0 && (all || st_modes[best].sane != 1 ? 0 : 0)) { }
                if (best >= 0) {
                    int saneval = 0;
                    for (k = 0; st_modes[k].name; k++) if (!strncmp(st_modes[k].name, n, strlen(n)) && st_modes[k].mask == st_modes[best].mask && st_modes[k].sane == 1) saneval = k;
                    if (all || best != saneval) st_wrap("%s", st_modes[best].name);
                }
                continue;
            }
            k = st_find(n);
            if (k < 0) continue;
            {
                int on = st_on(t, &st_modes[k]);
                if (all) st_wrap("%s%s", on ? "" : "-", n);
                else if (st_modes[k].sane == 1 && !on) st_wrap("-%s", n);
                else if (st_modes[k].sane == 2 && on) st_wrap("%s", n);
            }
        }
        st_nl();
    }
}

static int st_charval(const char *s, unsigned char *out)
{
    char *e;
    if (!strcmp(s, "^-") || !strcmp(s, "undef")) { *out = 0; return 0; }
    if (s[0] == '^' && s[1] && !s[2]) { *out = s[1] == '?' ? 127 : (s[1] & 31); return 0; }
    if (s[0] && !s[1]) { *out = (unsigned char)s[0]; return 0; }
    { long v = strtol(s, &e, 0); if (*e || v < 0 || v > 255) return -1; *out = v; return 0; }
}

static int t_stty(int argc, char **argv)
{
    struct ktermios t, orig;
    int i, fd = 0, all = 0, save = 0, nset = 0, havews = 0;
    const char *dev = NULL;
    struct { unsigned short r, c, x, y; } ws = { 0, 0, 0, 0 };
    int a;
    char **sv = xmalloc((argc + 1) * sizeof *sv);
    int ns = 0;
    for (a = 1; a < argc; a++) {
        const char *s = argv[a];
        if (!strcmp(s, "-a") || !strcmp(s, "--all")) all = 1;
        else if (!strcmp(s, "-g") || !strcmp(s, "--save")) save = 1;
        else if (!strcmp(s, "-F") || !strcmp(s, "--file")) { if (a + 1 >= argc) { say("option requires an argument -- 'F'"); usage_error(); } dev = argv[++a]; }
        else if (!strncmp(s, "--file=", 7)) dev = s + 7;
        else if (!strncmp(s, "-F", 2) && s[2]) dev = s + 2;
        else if (!strcmp(s, "--help")) { print_usage(); return 0; }
        else if (!strcmp(s, "--version")) { printf("stty (rifle) " VERSION "\n"); return 0; }
        else sv[ns++] = argv[a];
    }
    if (dev) { fd = open(dev, O_RDONLY | O_NONBLOCK); if (fd < 0) { perr("%s", dev); return 1; } }
    if (ioctl(fd, 0x802c542a, &t) < 0) { say("%s: %s", dev ? dev : "'standard input'", strerror(errno)); return 1; }
    st_norm(&t);
    orig = t;
    if (ioctl(fd, TIOCGWINSZ, &ws) == 0) havews = 1;
    if ((all || save) && ns) die(1, "when specifying an output style, modes may not be set");
    if (all && save) die(1, "the options for verbose and stty-readable output styles are\nmutually exclusive");
    if (save) {
        int k;
        printf("%x:%x:%x:%x", t.iflag, t.oflag, t.cflag, t.lflag);
        for (k = 0; k < 32; k++) printf(":%x", k < 19 ? t.cc[k] : 0);
        putchar('\n');
        return finish_stdout() ? 1 : 0;
    }
    if (!ns) { st_print(&t, all, ws.r, ws.c, havews); return finish_stdout() ? 1 : 0; }
    for (i = 0; i < ns; i++) {
        const char *s = sv[i];
        int neg = s[0] == '-' && s[1], k;
        const char *name = neg ? s + 1 : s;
        char *e;
        if (!strcmp(s, "size")) { if (!havews) die(1, "%s: %s", dev ? dev : "standard input", strerror(ENOTTY)); printf("%d %d\n", ws.r, ws.c); continue; }
        if (!strcmp(s, "speed")) { printf("%u\n", t.ospeed); continue; }
        if (!strcmp(s, "sane")) { st_sane(&t); nset = 1; continue; }
        if (!strcmp(name, "raw") || !strcmp(name, "cooked")) {
            int raw = (!strcmp(name, "raw")) != neg;
            static const char *const off[] = { "ignbrk", "brkint", "ignpar", "parmrk", "inpck", "istrip", "inlcr", "igncr", "icrnl", "ixon", "ixoff", "icanon", "opost", "isig", "iuclc", "ixany", "imaxbel", "xcase", NULL };
            static const char *const on[] = { "brkint", "ignpar", "istrip", "icrnl", "ixon", "opost", "isig", "icanon", NULL };
            int j;
            if (raw) { for (j = 0; off[j]; j++) st_set(&t, off[j], 0); t.cc[6] = 1; t.cc[5] = 0; }
            else { for (j = 0; on[j]; j++) st_set(&t, on[j], 1); t.cc[4] = 4; t.cc[11] = 0; }
            nset = 1; continue;
        }
        if (!strcmp(name, "cbreak")) { st_set(&t, "icanon", neg); nset = 1; continue; }
        if (!strcmp(name, "evenp") || !strcmp(name, "parity")) { if (neg) { st_set(&t, "parenb", 0); st_set(&t, "cs8", 1); } else { st_set(&t, "parenb", 1); st_set(&t, "parodd", 0); st_set(&t, "cs7", 1); } nset = 1; continue; }
        if (!strcmp(name, "oddp")) { if (neg) { st_set(&t, "parenb", 0); st_set(&t, "cs8", 1); } else { st_set(&t, "parenb", 1); st_set(&t, "parodd", 1); st_set(&t, "cs7", 1); } nset = 1; continue; }
        if (!strcmp(name, "pass8")) { if (neg) { st_set(&t, "parenb", 1); st_set(&t, "istrip", 1); st_set(&t, "cs7", 1); } else { st_set(&t, "parenb", 0); st_set(&t, "istrip", 0); st_set(&t, "cs8", 1); } nset = 1; continue; }
        if (!strcmp(name, "litout")) { if (neg) { st_set(&t, "parenb", 1); st_set(&t, "istrip", 1); st_set(&t, "opost", 1); st_set(&t, "cs7", 1); } else { st_set(&t, "parenb", 0); st_set(&t, "istrip", 0); st_set(&t, "opost", 0); st_set(&t, "cs8", 1); } nset = 1; continue; }
        if (!strcmp(name, "nl")) { if (neg) { st_set(&t, "icrnl", 1); st_set(&t, "inlcr", 0); st_set(&t, "igncr", 0); st_set(&t, "onlcr", 1); st_set(&t, "ocrnl", 0); st_set(&t, "onlret", 0); } else { st_set(&t, "icrnl", 0); st_set(&t, "onlcr", 0); } nset = 1; continue; }
        if (!strcmp(s, "ek")) { t.cc[2] = 127; t.cc[3] = 21; nset = 1; continue; }
        if (!strcmp(name, "crt")) { st_set(&t, "echoe", 1); st_set(&t, "echoctl", 1); st_set(&t, "echoke", 1); nset = 1; continue; }
        if (!strcmp(s, "dec")) { st_set(&t, "echoe", 1); st_set(&t, "echoctl", 1); st_set(&t, "echoke", 1); st_set(&t, "ixany", 0); t.cc[0] = 3; t.cc[2] = 127; t.cc[3] = 21; nset = 1; continue; }
        if (!strcmp(name, "decctlq")) { st_set(&t, "ixany", neg); nset = 1; continue; }
        if (!strcmp(name, "tabs")) { if (neg) st_set(&t, "tab3", 1); else st_set(&t, "tab0", 1); nset = 1; continue; }
        if (!strcmp(name, "lcase") || !strcmp(name, "LCASE")) { st_set(&t, "xcase", !neg); st_set(&t, "iuclc", !neg); st_set(&t, "olcuc", !neg); nset = 1; continue; }
        if ((k = st_find(name)) >= 0 && (!neg || st_modes[k].mask != st_modes[k].bits || st_modes[k].type == SM_C || 1)) {
            if (neg && (!strncmp(name, "cs", 2) || !strncmp(name, "nl", 2) || !strncmp(name, "cr", 2) || !strncmp(name, "tab", 3) || !strncmp(name, "bs", 2) || !strncmp(name, "vt", 2) || !strncmp(name, "ff", 2)) && isdigit((unsigned char)name[strlen(name) - 1]))
                { say("invalid argument '%s'", s); usage_error(); }
            st_set(&t, name, !neg);
            nset = 1;
            continue;
        }
        if (!neg) {
            int j, ch = -1;
            for (j = 0; st_chars[j].name; j++) if (!strcmp(st_chars[j].name, s)) ch = st_chars[j].idx;
            if (ch >= 0 || !strcmp(s, "min") || !strcmp(s, "time")) {
                unsigned char v;
                if (i + 1 >= ns) { say("missing argument to '%s'", s); usage_error(); }
                i++;
                if (ch < 0) { long n = strtol(sv[i], &e, 0); if (*e || n < 0 || n > 255) die(1, "invalid integer argument: '%s'", sv[i]); v = n; ch = s[1] == 'i' && s[0] == 'm' ? 6 : 5; if (!strcmp(s, "min")) ch = 6; else ch = 5; }
                else if (st_charval(sv[i], &v) < 0) die(1, "invalid integer argument: '%s'", sv[i]);
                t.cc[ch] = v; nset = 1; continue;
            }
            if (!strcmp(s, "rows") || !strcmp(s, "cols") || !strcmp(s, "columns")) {
                long n;
                if (i + 1 >= ns) { say("missing argument to '%s'", s); usage_error(); }
                n = strtol(sv[++i], &e, 0);
                if (*e || n < 0) die(1, "invalid integer argument: '%s'", sv[i]);
                if (s[0] == 'r') ws.r = n; else ws.c = n;
                ioctl(fd, TIOCSWINSZ, &ws);
                continue;
            }
            if (!strcmp(s, "line")) {
                long n;
                if (i + 1 >= ns) { say("missing argument to '%s'", s); usage_error(); }
                n = strtol(sv[++i], &e, 0);
                if (*e || n < 0 || n > 255) die(1, "invalid integer argument: '%s'", sv[i]);
                t.line = n; nset = 1; continue;
            }
            if (!strcmp(s, "ispeed") || !strcmp(s, "ospeed") || (isdigit((unsigned char)s[0]) && !strchr(s, ':'))) {
                const char *v = isdigit((unsigned char)s[0]) ? s : (i + 1 < ns ? sv[++i] : NULL);
                int j, found = -1;
                long sp;
                if (!v) { say("missing argument to '%s'", s); usage_error(); }
                sp = strtol(v, &e, 10);
                if (*e) die(1, "invalid %s speed '%s'", !strcmp(s, "ispeed") ? "input" : !strcmp(s, "ospeed") ? "output" : "output", v);
                for (j = 0; st_speeds[j].speed >= 0; j++) if (st_speeds[j].speed == sp) found = j;
                {
                    unsigned code = found >= 0 ? st_speeds[found].code : 0x1000;
                    int setin = strcmp(s, "ospeed"), setout = strcmp(s, "ispeed");
                    if (setout) { t.cflag = (t.cflag & ~0x100fu) | code; t.ospeed = sp; }
                    if (setin) { t.cflag = (t.cflag & ~0x100f0000u) | (code & 0xf) << 16 | (code & 0x1000) << 16; t.ispeed = sp; }
                }
                nset = 1; continue;
            }
            if (strchr(s, ':')) {
                unsigned long v4[4];
                int n = 0, k2, j2;
                char *p = (char *)s;
                unsigned long cc[32];
                for (j2 = 0; j2 < 4; j2++) {
                    char *e2;
                    v4[j2] = strtoul(p, &e2, 16);
                    if (e2 == p || (j2 < 3 && *e2 != ':')) { say("invalid argument '%s'", s); usage_error(); }
                    p = e2;
                    if (j2 < 3) p++;
                }
                for (k2 = 0; k2 < 32 && *p == ':'; k2++) { cc[k2] = strtoul(p + 1, &p, 16); n++; }
                if (n != 32 || *p) { say("invalid argument '%s'", s); usage_error(); }
                t.iflag = v4[0]; t.oflag = v4[1]; t.cflag = v4[2]; t.lflag = v4[3];
                for (k2 = 0; k2 < 19 && k2 < n; k2++) t.cc[k2] = cc[k2];
                nset = 1; continue;
            }
        }
        { say("invalid argument '%s'", s); usage_error(); }
    }
    if (nset && memcmp(&t, &orig, sizeof t) != 0) {
        struct ktermios back;
        if (ioctl(fd, 0x402c542b, &t) < 0) { say("%s: %s", dev ? dev : "'standard input'", strerror(errno)); return 1; }
        if (ioctl(fd, 0x802c542a, &back) < 0 || (st_norm(&back), 0) || back.iflag != t.iflag || back.oflag != t.oflag || (back.cflag & ~0xf0000000u) != (t.cflag & ~0xf0000000u) || back.lflag != t.lflag || memcmp(back.cc, t.cc, 19))
            die(1, "%s: unable to perform all requested operations", dev ? dev : "'standard input'");
    }
    return finish_stdout() ? 1 : 0;
}

/* ---- pr ---- */

struct prfile { char **ln; size_t n; const char *name; time_t mtime; };

static int pr_cols = 1, pr_across, pr_ctl, pr_double, pr_ff, pr_join, pr_merge, pr_nohead, pr_number, pr_numw = 5, pr_ctlv, pr_offset, pr_plen = 66,
    pr_pwidth = 72, pr_trunc, pr_expand, pr_ecnt = 8, pr_ichar, pr_iwidth = 8, pr_sepset, pr_ssep, pr_wset;
static char pr_echar = '\t', pr_nsep = '\t';
static const char *pr_sepstr, *pr_header, *pr_datefmt = "%Y-%m-%d %H:%M";
static long pr_first = 1, pr_last = 0, pr_nstart = 1;

static void pr_read(struct prfile *f, int fd)
{
    char *buf;
    size_t len, i, start = 0, cap = 0;
    f->n = 0; f->ln = NULL;
    if (read_all(fd, &buf, &len) < 0) return;
    for (i = 0; i <= len; i++) {
        if (i == len ? i > start : buf[i] == '\n') {
            if (f->n == cap) { cap = cap ? cap * 2 : 64; f->ln = xrealloc(f->ln, cap * sizeof *f->ln); }
            f->ln[f->n] = xmalloc(i - start + 1);
            memcpy(f->ln[f->n], buf + start, i - start);
            f->ln[f->n][i - start] = 0;
            f->n++;
            start = i + 1;
        }
    }
}

static int pr_dispw(const char *s, int col)
{
    for (; *s; s++) col = *s == '\t' ? col + 8 - col % 8 : col + 1;
    return col;
}

/* the text of one line as it will be shown: -e tabs expanded, controls made visible */
static char *pr_text(const char *s)
{
    size_t cap = strlen(s) * 4 + 16, o = 0;
    char *out = xmalloc(cap);
    int col = 0;
    for (; *s; s++) {
        unsigned char c = *s;
        if (o + 8 > cap) { cap *= 2; out = xrealloc(out, cap); }
        if (pr_expand && (c == (unsigned char)pr_echar || c == '\t')) { int w = pr_ecnt - col % pr_ecnt; while (w--) { out[o++] = ' '; col++; } continue; }
        if (pr_ctl && c < 32 && c != '\t') { out[o++] = '^'; out[o++] = c + 64; col += 2; continue; }
        if (pr_ctl && c == 127) { out[o++] = '^'; out[o++] = '?'; col += 2; continue; }
        if ((pr_ctl || pr_ctlv) && c >= 128) { o += sprintf(out + o, "\\%03o", c); col += 4; continue; }
        if (pr_ctlv && c < 32 && c != '\t') { o += sprintf(out + o, "\\%03o", c); col += 4; continue; }
        out[o++] = c;
        col = c == '\t' ? col + 8 - col % 8 : col + 1;
    }
    out[o] = 0;
    return out;
}

static void pr_pad(char **buf, size_t *o, size_t *cap, int from, int to)
{
    while (*o + (size_t)(to - from) + 8 > *cap) { *cap = *cap * 2 + 64; *buf = xrealloc(*buf, *cap); }
    if (!pr_sepset) while (from / 8 < to / 8) { (*buf)[(*o)++] = '\t'; from = (from / 8 + 1) * 8; }
    while (from < to) { (*buf)[(*o)++] = ' '; from++; }
}

static void pr_compress(char *line)
{
    char *out = xmalloc(strlen(line) + 1), *p = line, *o = out;
    int col = 0;
    while (*p) {
        if (*p == ' ') {
            const char *q = p;
            int c2 = col;
            while (*q == ' ') { q++; c2++; }
            while (col / pr_iwidth < c2 / pr_iwidth) {
                int next = (col / pr_iwidth + 1) * pr_iwidth;
                if (next > c2) break;
                if (next - col < 2) break;
                *o++ = pr_ichar;
                col = next;
            }
            while (col < c2) { *o++ = ' '; col++; }
            p = (char *)q;
        } else { *o++ = *p; col = *p == '\t' ? col + 8 - col % 8 : col + 1; p++; }
    }
    *o = 0;
    strcpy(line, out);
    free(out);
}

static void pr_header_lines(const char *hdr, time_t mt, long page)
{
    char date[128], pg[32], line[1024];
    int avail, hl = strlen(hdr), lhs, rhs, i;
    struct tm *tm = localtime(&mt);
    strftime(date, sizeof date, pr_datefmt, tm);
    snprintf(pg, sizeof pg, "Page %ld", page);
    avail = pr_pwidth - (int)strlen(date) - (int)strlen(pg);
    lhs = (avail - hl) / 2;
    if (lhs < 1) lhs = 1;
    rhs = avail - hl - lhs;
    if (rhs < 1) rhs = 1;
    snprintf(line, sizeof line, "%s%*s%s%*s%s", date, lhs, "", hdr, rhs, "", pg);
    for (i = 0; i < pr_offset; i++) putchar(' ');
    putchar('\n');
    putchar('\n');
    for (i = 0; i < pr_offset; i++) putchar(' ');
    puts(line);
    putchar('\n');
    putchar('\n');
}

/* the numbered, cut-to-fit text of one cell. tabstart says whether a tab after the number stays a tab */
static char *pr_cell(const char *s, long num, int limit, int keeptab)
{
    char *t = pr_text(s), *r;
    size_t cap = strlen(t) + 64;
    int o = 0;
    r = xmalloc(cap);
    if (num >= 0) {
        o = sprintf(r, "%*ld", pr_numw, num);
        if (pr_nsep == '\t' && !keeptab) { int w = 8 - pr_numw % 8; while (w--) r[o++] = ' '; }
        else r[o++] = pr_nsep;
    }
    snprintf(r + o, cap - o, "%s", t);
    free(t);
    if (limit > 0) {
        int col = 0;
        char *p = r;
        for (; *p; p++) {
            int nc = *p == '\t' ? col + 8 - col % 8 : col + 1;
            if (nc > limit) { *p = 0; break; }
            col = nc;
        }
    }
    return r;
}

static int t_pr(int argc, char **argv)
{
    static const struct opt lo[] = { { "across", 0, 'a' }, { "show-control-characters", 0, 'c' }, { "double-space", 0, 'd' }, { "date-format", 1, 'D' },
        { "expand-tabs", 2, 'e' }, { "form-feed", 0, 'F' }, { "header", 1, 'h' }, { "output-tabs", 2, 'i' }, { "join-lines", 0, 'J' }, { "length", 1, 'l' },
        { "merge", 0, 'm' }, { "number-lines", 2, 'n' }, { "first-line-number", 1, 'N' }, { "indent", 1, 'o' }, { "no-file-warnings", 0, 'r' },
        { "separator", 2, 's' }, { "sep-string", 2, 'S' }, { "omit-header", 0, 't' }, { "omit-pagination", 0, 'T' }, { "show-nonprinting", 0, 'v' },
        { "width", 1, 'w' }, { "page-width", 1, 'W' }, { "columns", 1, 1000 }, { NULL, 0, 0 } };
    int c, i, nf = 0, lastdig = 0, hdrset = 0, ncolsarg = 0;
    struct prfile *files;
    unsigned long v;
    opts_reset();
    while ((c = getopts(argc, argv, "0123456789acdD:e::fFh:i::Jl:mn::N:o:rs::S::tTvw:W:", lo))) {
        if (c >= '0' && c <= '9') { pr_cols = lastdig ? pr_cols * 10 + (c - '0') : c - '0'; lastdig = 1; ncolsarg = 1; continue; }
        lastdig = 0;
        switch (c) {
        case 1000: if (!parse_ulong(optarg, &v) || !v) die(1, "invalid number of columns: '%s'", optarg); pr_cols = v; ncolsarg = 1; break;
        case 'a': pr_across = 1; break; case 'c': pr_ctl = 1; break; case 'd': pr_double = 1; break; case 'D': pr_datefmt = optarg; break;
        case 'e': pr_expand = 1; if (optarg && *optarg) { if (!isdigit((unsigned char)optarg[0])) { pr_echar = optarg[0]; optarg++; } if (*optarg) pr_ecnt = atoi(optarg); } break;
        case 'f': case 'F': pr_ff = 1; break; case 'h': pr_header = optarg; hdrset = 1; break;
        case 'i': pr_ichar = '\t'; if (optarg && *optarg) { if (!isdigit((unsigned char)optarg[0])) { pr_ichar = optarg[0]; optarg++; } if (*optarg) pr_iwidth = atoi(optarg); } break;
        case 'J': pr_join = 1; break;
        case 'l': if (!parse_ulong(optarg, &v) || !v) die(1, "'-l PAGE_LENGTH' invalid number of lines: '%s': Numerical result out of range", optarg); pr_plen = v; break;
        case 'm': pr_merge = 1; break;
        case 'n': pr_number = 1; if (optarg && *optarg) { if (!isdigit((unsigned char)optarg[0])) { pr_nsep = optarg[0]; optarg++; } if (*optarg) pr_numw = atoi(optarg); } break;
        case 'N': { char *e; pr_nstart = strtol(optarg, &e, 10); if (*e) die(1, "invalid line number field width: '%s'", optarg); break; }
        case 'o': if (!parse_ulong(optarg, &v)) die(1, "'-o MARGIN' invalid line offset: '%s'", optarg); pr_offset = v; break;
        case 's': pr_sepset = 1; pr_sepstr = optarg && *optarg ? optarg : "\t"; break;
        case 'S': pr_ssep = 1; pr_sepstr = optarg && *optarg ? optarg : " "; break;
        case 't': pr_nohead = 1; break; case 'T': pr_nohead = 1; break; case 'v': pr_ctlv = 1; break;
        case 'w': if (!parse_ulong(optarg, &v) || !v) die(1, "'-w PAGE_WIDTH' invalid number of characters: '%s': Numerical result out of range", optarg); pr_pwidth = v; pr_wset = 1; break;
        case 'W': if (!parse_ulong(optarg, &v) || !v) die(1, "'-W PAGE_WIDTH' invalid number of characters: '%s': Numerical result out of range", optarg); pr_pwidth = v; pr_trunc = 1; pr_wset = 1; break;
        default: break;
        }
    }
    if (pr_merge && ncolsarg && pr_cols > 1) die(1, "cannot specify number of columns when printing in parallel");
    if (pr_merge && pr_across) die(1, "cannot specify both printing across and printing in parallel");
    files = xmalloc((nops + 2) * sizeof *files);
    for (i = 0; i < nops; i++) {
        if (ops[i][0] == '+') {
            char *e;
            pr_first = strtol(ops[i] + 1, &e, 10);
            if (*e == ':') pr_last = strtol(e + 1, &e, 10);
            if (*e || pr_first < 1) die(1, "invalid page range '%s'", ops[i]);
            continue;
        }
        {
            int fd = open_input(ops[i]);
            struct stat st;
            if (fd < 0) { say("%s: %s", ops[i], strerror(errno)); return 1; }
            files[nf].name = ops[i];
            files[nf].mtime = !strcmp(ops[i], "-") || fstat(fd, &st) < 0 || !S_ISREG(st.st_mode) ? time(NULL) : st.st_mtime;
            pr_read(&files[nf], fd);
            if (fd) close(fd);
            nf++;
        }
    }
    if (!nf) {
        files[0].name = "-"; files[0].mtime = time(NULL);
        pr_read(&files[0], 0);
        nf = 1;
    }
    {
        int hdr_lines = pr_nohead || pr_plen <= 10 ? 0 : 5, body = hdr_lines ? pr_plen - 10 : pr_plen;
        int ncol = pr_merge ? nf : pr_cols, width, sepw = (pr_ssep || pr_sepset) ? (int)strlen(pr_sepstr) : 0;
        int fi, nrun = pr_merge ? 1 : nf;
        long page_no;
        if (ncol < 1) ncol = 1;
        width = (pr_pwidth - sepw * (ncol - 1)) / ncol;
        if (pr_double) body = (body + 1) / 2;
        for (fi = 0; fi < nrun; fi++) {
            struct prfile *f = &files[fi];
            long pos = 0, total = pr_merge ? 0 : (long)f->n, line_no = pr_nstart;
            int npages = 0;
            size_t j;
            if (pr_merge) { for (j = 0; j < (size_t)nf; j++) if ((long)files[j].n > total) total = files[j].n; }
            if (!total) { if (pr_first > 1) say("starting page number %ld exceeds page count 1", pr_first); continue; }
            {
                long per = ncol > 1 && !pr_merge ? (long)body * ncol : body;
                npages = (total + per - 1) / per;
                if (pr_first > npages) { say("starting page number %ld exceeds page count %d", pr_first, npages); }
            }
            for (page_no = 1; pos < total; page_no++) {
                int cnt, cc, r, heights[64];
                long chunk, per;
                char **rows;
                int nrows = 0, show = page_no >= pr_first && (!pr_last || page_no <= pr_last);
                per = ncol > 1 && !pr_merge ? (long)body * ncol : body;
                chunk = total - pos < per ? total - pos : per;
                cnt = pr_merge || ncol == 1 ? (int)chunk : pr_across ? (int)((chunk + ncol - 1) / ncol) : (int)(chunk / ncol + (chunk % ncol ? 1 : 0));
                if (ncol <= 64) for (cc = 0; cc < ncol; cc++) heights[cc] = (int)(chunk / ncol) + (cc < chunk % ncol);
                rows = xmalloc((body + 1) * sizeof *rows);
                for (r = 0; r < cnt; r++) {
                    char *buf = xmalloc(256);
                    size_t o = 0, cap = 256;
                    int curcol = pr_offset;
                    buf[0] = 0;
                    for (cc = 0; cc < ncol; cc++) {
                        long idx = -1;
                        const char *src = NULL;
                        long num = -1;
                        char *cell;
                        int target = pr_offset + cc * (width + sepw), keeptab = cc == 0 || pr_across || pr_merge;
                        if (pr_merge) { idx = pos + r; if (idx < (long)files[cc].n) { src = files[cc].ln[idx]; num = pr_number && cc == 0 ? line_no + r : -1; } }
                        else if (ncol == 1) { idx = pos + r; src = f->ln[idx]; num = pr_number ? line_no + r : -1; }
                        else if (pr_across) { idx = pos + (long)r * ncol + cc; if (idx < pos + chunk) { src = f->ln[idx]; num = pr_number ? line_no + (idx - pos) : -1; } }
                        else {
                            long start = 0, k;
                            for (k = 0; k < cc; k++) start += heights[k];
                            if (r < heights[cc]) { idx = pos + start + r; src = f->ln[idx]; num = pr_number ? line_no + (idx - pos) : -1; }
                        }
                        if (!src) {
                            if (pr_merge) src = "";
                            else continue;
                        }
                        cell = pr_cell(src, num, ncol > 1 && !pr_join && !pr_sepset && !(pr_ssep && cc == ncol - 1) ? width - (pr_ssep ? 0 : 1) : (ncol == 1 && pr_trunc && !pr_join ? pr_pwidth : 0), keeptab);
                        if (cc > 0) {
                            if (pr_join) { size_t sl = strlen(pr_sepstr ? pr_sepstr : "\t"); const char *sp = pr_sepstr ? pr_sepstr : "\t"; while (o + sl + 1 > cap) { cap *= 2; buf = xrealloc(buf, cap); } memcpy(buf + o, sp, sl); o += sl; curcol = pr_dispw(sp, curcol); }
                            else if (pr_sepset) { size_t sl = strlen(pr_sepstr); while (o + sl + 1 > cap) { cap *= 2; buf = xrealloc(buf, cap); } memcpy(buf + o, pr_sepstr, sl); o += sl; curcol += sl; }
                            else if (pr_ssep) { size_t sl = strlen(pr_sepstr); pr_pad(&buf, &o, &cap, curcol, target - sepw); while (o + sl + 1 > cap) { cap *= 2; buf = xrealloc(buf, cap); } memcpy(buf + o, pr_sepstr, sl); o += sl; curcol = target; }
                            else { pr_pad(&buf, &o, &cap, curcol, target); curcol = target; }
                        }
                        {
                            size_t cl = strlen(cell);
                            while (o + cl + 1 > cap) { cap *= 2; buf = xrealloc(buf, cap); }
                            memcpy(buf + o, cell, cl);
                            o += cl;
                            buf[o] = 0;
                            curcol = pr_dispw(cell, curcol);
                        }
                        free(cell);
                    }
                    buf[o] = 0;
                    if (pr_ichar) pr_compress(buf);
                    rows[nrows++] = buf;
                }
                if (show) {
                    int printed = 0;
                    if (hdr_lines) pr_header_lines(pr_merge && !hdrset ? "" : hdrset ? pr_header : (!strcmp(f->name, "-") ? "" : f->name), pr_merge ? time(NULL) : f->mtime, page_no);
                    for (r = 0; r < nrows; r++) {
                        int k;
                        for (k = 0; k < pr_offset; k++) putchar(' ');
                        fputs(rows[r], stdout);
                        putchar('\n');
                        printed++;
                        if (pr_double) { putchar('\n'); printed++; }
                    }
                    if (hdr_lines) {
                        if (pr_ff) putchar('\f');
                        else { int full = pr_double ? body * 2 : body; for (; printed < full; printed++) putchar('\n'); for (r = 0; r < 5; r++) putchar('\n'); }
                    }
                }
                for (r = 0; r < nrows; r++) free(rows[r]);
                free(rows);
                pos += chunk;
                line_no += chunk;
            }
        }
    }
    return finish_stdout() ? 1 : 0;
}

/* ---- fmt ---- */

struct fword { char *text; int len, space, period, final, punct, paren, nspace; long best; int brk, line_len; };

static int fm_width = 75, fm_goal, fm_crown, fm_tagged, fm_split, fm_uniform, fm_tabs;
static const char *fm_prefix = "";
static int fm_plen;

#define FM_SQR(n) ((long)(n) * (long)(n))
#define FM_EQUIV(n) FM_SQR(n)
#define FM_SHORT(n) FM_EQUIV((n) * 10)
#define FM_RAGGED(n) (FM_SHORT(n) / 2)
#define FM_LINE FM_EQUIV(70)
#define FM_WIDOW(n) (FM_EQUIV(200) / ((n) + 2))
#define FM_ORPHAN(n) (FM_EQUIV(150) / ((n) + 2))
#define FM_SENTENCE FM_EQUIV(50)
#define FM_NOBREAK FM_EQUIV(600)
#define FM_PUNCT FM_EQUIV(40)
#define FM_PAREN FM_EQUIV(40)

static long fm_base_cost(struct fword *w, struct fword *first)
{
    long cost = FM_LINE;
    if (w > first) {
        if (w[-1].period) {
            if (w[-1].final) cost -= FM_SENTENCE;
            else cost += FM_NOBREAK;
        } else if (w[-1].punct) cost -= FM_PUNCT;
        else if (w > first + 1 && w[-2].final) cost += FM_WIDOW(w[-1].len);
    }
    if (w->paren) cost -= FM_PAREN;
    else if (w->final) cost += FM_ORPHAN(w->len);
    return cost;
}

static void fm_put_space(int *col, int n)
{
    int target = *col + n;
    if (fm_tabs) {
        int tab = target / 8 * 8;
        if (*col + 1 < tab) while (*col < tab) { putchar('\t'); *col = (*col / 8 + 1) * 8; }
    }
    while (*col < target) { putchar(' '); (*col)++; }
}

static void fm_para(struct fword *w, int n, int first_indent, int other_indent, int pfx_indent)
{
    int i, width = fm_width - fm_plen + 1, goal = fm_goal - fm_plen, col;
    long *bestc = xmalloc((n + 1) * sizeof *bestc);
    int *nb = xmalloc((n + 1) * sizeof *nb), *ll = xmalloc((n + 1) * sizeof *ll);
    int start;
    if (n == 0) { free(bestc); free(nb); free(ll); return; }
    bestc[n] = 0; nb[n] = n; ll[n] = 0;
    for (start = n - 1; start >= 0; start--) {
        long best = (long)(~0UL >> 1);
        int len = start == 0 ? first_indent : other_indent, k = start;
        len += w[k].len;
        do {
            int next = k + 1;
            long wc;
            if (next == n) wc = 0 + bestc[next];
            else {
                wc = FM_SHORT(goal - len);
                if (nb[next] != n) wc += FM_RAGGED(len - ll[next]);
                wc += bestc[next];
            }
            if (wc < best) { best = wc; nb[start] = next; ll[start] = len; }
            if (next == n) break;
            len += w[k].space + w[next].len;
            k = next;
        } while (len < width);
        bestc[start] = best + fm_base_cost(&w[start], w);
    }
        col = 0;
    for (i = 0; i < n; ) {
        int j, ind = i == 0 ? first_indent : other_indent;
        col = 0;
        fm_put_space(&col, pfx_indent);
        fputs(fm_prefix, stdout);
        col += fm_plen;
        fm_put_space(&col, ind);
        for (j = i; j < nb[i]; j++) {
            fputs(w[j].text, stdout);
            col += w[j].len;
            if (j + 1 < nb[i]) fm_put_space(&col, w[j].space);
        }
        putchar('\n');
        i = nb[i];
    }
    free(bestc); free(nb); free(ll);
}

static int fm_indent(const char *s, int *chars)
{
    int col = 0, i = 0;
    for (; s[i] == ' ' || s[i] == '\t'; i++) { if (s[i] == '\t') { fm_tabs = 1; col = col / 8 * 8 + 8; } else col++; }
    *chars = i;
    return col;
}

static int t_fmt(int argc, char **argv)
{
    static const struct opt lo[] = { { "crown-margin", 0, 'c' }, { "tagged-paragraph", 0, 't' }, { "split-only", 0, 's' }, { "uniform-spacing", 0, 'u' },
        { "prefix", 1, 'p' }, { "width", 1, 'w' }, { "goal", 1, 'g' }, { NULL, 0, 0 } };
    int c, i, goalset = 0, bad = 0, lastdig = 0, wd = 0;
    unsigned long v;
    opts_reset();
    while ((c = getopts(argc, argv, "0123456789ctsup:w:g:", lo))) {
        if (c >= '0' && c <= '9') { wd = lastdig ? wd * 10 + c - '0' : c - '0'; lastdig = 1; fm_width = wd; continue; }
        lastdig = 0;
        switch (c) {
        case 'c': fm_crown = 1; break; case 't': fm_tagged = 1; break; case 's': fm_split = 1; break; case 'u': fm_uniform = 1; break;
        case 'p': fm_prefix = optarg; fm_plen = strlen(optarg); break;
        case 'w': if (!parse_ulong(optarg, &v)) die(1, "invalid width: '%s'", optarg); fm_width = v; break;
        case 'g': if (!parse_ulong(optarg, &v)) die(1, "invalid width: '%s'", optarg); fm_goal = v; goalset = 1; break;
        default: break;
        }
    }
    if (!goalset) fm_goal = fm_width * 187 / 200;
    else if (fm_goal > fm_width) die(1, "invalid width: '%d': Value too large for defined data type", fm_goal);
    if (fm_goal > fm_width) fm_goal = fm_width;
    if (!nops) ops[nops++] = "-";
    for (i = 0; i < nops; i++) {
        FILE *f = !strcmp(ops[i], "-") ? stdin : fopen(ops[i], "r");
        char *line = NULL;
        size_t cap = 0;
        ssize_t n;
        struct fword *w = NULL;
        int wcol0 = 0, nw = 0, cw = 0, first_indent = 0, other_indent = 0, nlines = 0, pindent = 0;
        if (!f) { perr("cannot open '%s' for reading", ops[i]); bad = 1; continue; }
        for (;;) {
            char *p;
            int ch, ind, blank, matched = 1, end = 0;
            n = getline(&line, &cap, f);
            if (n < 0) end = 1;
            else {
                if (n && line[n - 1] == '\n') line[--n] = 0;
                p = line;
                if (fm_plen) { matched = !strncmp(p, fm_prefix, fm_plen); if (matched) p += fm_plen; }
                ind = fm_indent(p, &ch);
                blank = matched && !p[ch];
            }
            if (end || !matched || blank) {
                if (nw) { if (fm_tagged && nlines == 1) other_indent = first_indent ? 0 : 3; fm_para(w, nw, first_indent, other_indent, pindent); nw = 0; nlines = 0; }
                if (end) break;
                if (!matched) puts(line); else putchar('\n');
                continue;
            }
            if (nw) {
                int cont = 1;
                if (fm_split) cont = 0;
                else if (fm_crown || fm_tagged) {
                    if (nlines == 1) { if (fm_tagged && ind == first_indent) cont = 0; else other_indent = ind; }
                    else if (ind != other_indent) cont = 0;
                } else if (ind != first_indent) cont = 0;
                if (!cont) { if (fm_tagged && nlines == 1) other_indent = first_indent ? 0 : 3; fm_para(w, nw, first_indent, other_indent, pindent); nw = 0; nlines = 0; }
            }
            if (!nw) { first_indent = other_indent = ind; pindent = 0; nlines = 0; }
            nlines++;
            p += ch;
            wcol0 = ind;
            while (*p) {
                char *s = p;
                int sp = 0, len, wcol;
                struct fword *x;
                while (*p && *p != ' ' && *p != '\t') p++;
                len = p - s;
                wcol = (wcol0 += len);
                while (*p == ' ' || *p == '\t') { if (*p == '\t') { fm_tabs = 1; sp += 8 - (wcol + sp) % 8; } else sp++; p++; }
                wcol0 += sp;
                if (nw == cw) { cw = cw ? cw * 2 : 64; w = xrealloc(w, cw * sizeof *w); }
                x = &w[nw++];
                memset(x, 0, sizeof *x);
                x->text = xmalloc(len + 1); memcpy(x->text, s, len); x->text[len] = 0;
                x->len = len;
                {
                    int k = len - 1;
                    while (k > 0 && strchr("\")']", s[k])) k--;
                    x->period = strchr(".?!", s[k]) != NULL;
                    x->punct = !x->period && ispunct((unsigned char)s[len - 1]);
                    x->paren = strchr("([{", s[0]) != NULL;
                }
                if (!*p) { x->space = 1; x->final = x->period; if (x->period) x->space = 2; }
                else { x->space = sp; x->final = x->period && sp > 1; }
                if (fm_uniform) x->space = x->final ? 2 : 1;
            }
            if (n >= 0 && nw) { }
        }
        if (f != stdin) fclose(f);
    }
    return finish_stdout() ? 1 : bad;
}

/* ---- cmp and diff ---- */

static void cmp_ch(unsigned char c, char *o)
{
    int i = 0;
    if (c >= 128) { o[i++] = 'M'; o[i++] = '-'; c -= 128; }
    if (c < 32) { o[i++] = '^'; o[i++] = c + 64; } else if (c == 127) { o[i++] = '^'; o[i++] = '?'; } else o[i++] = c;
    o[i] = 0;
}

static int t_cmp(int argc, char **argv)
{
    static const struct opt lo[] = { { "print-bytes", 0, 'b' }, { "ignore-initial", 1, 'i' }, { "verbose", 0, 'l' }, { "bytes", 1, 'n' }, { "quiet", 0, 's' }, { "silent", 0, 's' }, { NULL, 0, 0 } };
    int c, pb = 0, verbose = 0, quiet = 0, fa, fb, differ = 0, width = 1;
    unsigned long skip1 = 0, skip2 = 0, limit = ~0UL, v, line = 1, t;
    char *ba, *bb, c1[8], c2[8];
    size_t la, lb, i, n;
    usage_status = 2;
    opts_reset();
    while ((c = getopts(argc, argv, "bi:ln:s", lo))) {
        switch (c) {
        case 'b': pb = 1; break; case 'l': verbose = 1; break; case 's': quiet = 1; break;
        case 'i': { char *e; skip1 = strtoul(optarg, &e, 10); skip2 = skip1; if (*e == ':') skip2 = strtoul(e + 1, &e, 10); if (*e) die(2, "invalid --ignore-initial value '%s'", optarg); break; }
        case 'n': if (!parse_ulong(optarg, &v)) die(2, "invalid --bytes value '%s'", optarg); limit = v; break;
        default: break;
        }
    }
    if (nops < 2) { if (!nops) missing_operand(); say("missing operand after '%s'", ops[0]); usage_error(); }
    if (nops > 2) extra_operand(ops[2]);
    if (!strcmp(ops[0], "-") && !strcmp(ops[1], "-")) return 0;
    fa = open_input(ops[0]);
    if (fa < 0) { if (!quiet) perr("%s", ops[0]); return 2; }
    fb = open_input(ops[1]);
    if (fb < 0) { if (!quiet) perr("%s", ops[1]); return 2; }
    if (read_all(fa, &ba, &la) < 0 || read_all(fb, &bb, &lb) < 0) { if (!quiet) perr("read error"); return 2; }
    if (skip1 > la) skip1 = la;
    if (skip2 > lb) skip2 = lb;
    ba += skip1; la -= skip1; bb += skip2; lb -= skip2;
    n = la < lb ? la : lb;
    if (n > limit) n = limit;
    for (t = n; t >= 10; t /= 10) width++;
    for (i = 0; i < n; i++) {
        if (ba[i] != bb[i]) {
            if (!verbose) {
                if (!quiet) {
                    printf("%s %s differ: %s %lu, line %lu", ops[0], ops[1], pb ? "byte" : "char", (unsigned long)i + 1, line);
                    if (pb) { cmp_ch(ba[i], c1); cmp_ch(bb[i], c2); printf(" is %3o %s %3o %s", (unsigned char)ba[i], c1, (unsigned char)bb[i], c2); }
                    putchar('\n');
                }
                return finish_stdout() ? 2 : 1;
            }
            differ = 1;
            if (pb) { cmp_ch(ba[i], c1); cmp_ch(bb[i], c2); printf("%*lu %3o %-4s %3o %s", width, (unsigned long)i + 1, (unsigned char)ba[i], c1, (unsigned char)bb[i], c2); }
            else printf("%*lu %3o %3o", width, (unsigned long)i + 1, (unsigned char)ba[i], (unsigned char)bb[i]);
            putchar('\n');
        }
        if (ba[i] == '\n') line++;
    }
    if (n == limit && limit != ~0UL) return finish_stdout() ? 2 : differ;
    if (la != lb) {
        const char *sh = la < lb ? ops[0] : ops[1];
        if (!quiet) {
            if (!n) fprintf(stderr, "cmp: EOF on '%s' which is empty\n", sh);
            else if (verbose) fprintf(stderr, "cmp: EOF on '%s' after byte %lu\n", sh, (unsigned long)n);
            else fprintf(stderr, "cmp: EOF on '%s' after byte %lu, line %lu\n", sh, (unsigned long)n, line - 1);
        }
        finish_stdout();
        return 1;
    }
    return finish_stdout() ? 2 : differ;
}

struct dline { const char *s; size_t len; int nonl; };
struct dfile { struct dline *l; long n; char *buf; int binary; };
struct dchg { long as, an, bs, bn; };

static int df_fold, df_ws, df_blank, df_ctx = 3, df_mode, df_brief, df_same, df_rec, df_newf, df_text;
static const char *df_lab[2];
static const char *df_cmdline, *df_hdr_a, *df_hdr_b;
static char **df_excl;
static int df_nexcl;

static int df_read(const char *path, struct dfile *f)
{
    int fd;
    size_t len, i, st = 0;
    long cap = 0;
    f->l = NULL; f->n = 0; f->binary = 0;
    fd = open_input(path);
    if (fd < 0) return -1;
    if (read_all(fd, &f->buf, &len) < 0) { if (fd) close(fd); return -1; }
    if (fd) close(fd);
    for (i = 0; i < len && i < 8192; i++) if (!f->buf[i]) { f->binary = 1; break; }
    for (i = 0; i < len; i++) {
        if (f->buf[i] == '\n') {
            if (f->n == cap) { cap = cap ? cap * 2 : 128; f->l = xrealloc(f->l, cap * sizeof *f->l); }
            f->l[f->n].s = f->buf + st; f->l[f->n].len = i - st; f->l[f->n].nonl = 0; f->n++;
            st = i + 1;
        }
    }
    if (st < len) {
        if (f->n == cap) { cap = cap ? cap * 2 : 128; f->l = xrealloc(f->l, cap * sizeof *f->l); }
        f->l[f->n].s = f->buf + st; f->l[f->n].len = len - st; f->l[f->n].nonl = 1; f->n++;
    }
    return 0;
}

static char *df_key(const struct dline *l)
{
    char *k = xmalloc(l->len + 2);
    size_t i, o = 0;
    int sp = 0;
    for (i = 0; i < l->len; i++) {
        unsigned char c = l->s[i];
        if (df_ws && (c == ' ' || c == '\t' || c == '\r' || c == '\v' || c == '\f')) continue;
        if (df_blank && (c == ' ' || c == '\t')) { if (!sp) k[o++] = ' '; sp = 1; continue; }
        sp = 0;
        k[o++] = df_fold ? tolower(c) : c;
    }
    if (df_blank && o && k[o - 1] == ' ') o--;
    k[o++] = l->nonl && !df_ws && !df_blank ? 1 : 2;
    k[o] = 0;
    return k;
}

struct dkey { char *k; long idx; };
static int df_kcmp(const void *a, const void *b) { return strcmp(((const struct dkey *)a)->k, ((const struct dkey *)b)->k); }

/* ids[i] equal for equal lines; returns edit flags */
static void df_edit(struct dfile *a, struct dfile *b, char **da, char **ib)
{
    long n = a->n, m = b->n, i, id = 0, s, e, N, M, D = 0, d, k, x, y, off;
    int *ia = xmalloc((n + 1) * sizeof(int)), *ibb = xmalloc((m + 1) * sizeof(int)), **trace, *V;
    struct dkey *ks = xmalloc((n + m + 1) * sizeof *ks);
    char *dd = xmalloc(n + 1), *ii = xmalloc(m + 1);
    memset(dd, 0, n + 1); memset(ii, 0, m + 1);
    for (i = 0; i < n; i++) { ks[i].k = df_key(&a->l[i]); ks[i].idx = i; }
    for (i = 0; i < m; i++) { ks[n + i].k = df_key(&b->l[i]); ks[n + i].idx = n + i; }
    qsort(ks, n + m, sizeof *ks, df_kcmp);
    for (i = 0; i < n + m; i++) {
        if (i && strcmp(ks[i].k, ks[i - 1].k)) id++;
        if (ks[i].idx < n) ia[ks[i].idx] = id; else ibb[ks[i].idx - n] = id;
    }
    for (s = 0; s < n && s < m && ia[s] == ibb[s]; s++) ;
    for (e = 0; e < n - s && e < m - s && ia[n - 1 - e] == ibb[m - 1 - e]; e++) ;
    N = n - s - e; M = m - s - e;
    if (N || M) {
        int *A = ia + s, *B = ibb + s;
        long max = N + M, found = 0;
        off = max;
        V = xmalloc((2 * max + 2) * sizeof(int));
        trace = xmalloc((max + 2) * sizeof *trace);
        V[off + 1] = 0;
        for (d = 0; d <= max && !found; d++) {
            trace[d] = xmalloc((2 * d + 3) * sizeof(int));
            for (k = -d; k <= d; k += 2) {
                if (k == -d || (k != d && V[off + k - 1] < V[off + k + 1])) x = V[off + k + 1]; else x = V[off + k - 1] + 1;
                y = x - k;
                while (x < N && y < M && A[x] == B[y]) { x++; y++; }
                V[off + k] = x;
                if (x >= N && y >= M) { found = 1; D = d; break; }
            }
            for (k = -d; k <= d; k++) trace[d][k + d] = V[off + k];
        }
        x = N; y = M;
        for (d = D; d > 0; d--) {
            int *pv = trace[d - 1];
            long pk, px, py;
            k = x - y;
            if (k == -d || (k != d && pv[k - 1 + d - 1] < pv[k + 1 + d - 1])) pk = k + 1; else pk = k - 1;
            px = pv[pk + d - 1]; py = px - pk;
            if (pk == k + 1) ii[s + py] = 1; else dd[s + px] = 1;
            x = px; y = py;
        }
    }
    *da = dd; *ib = ii;
}

static void df_print(struct dfile *f, long i, const char *pre)
{
    fputs(pre, stdout);
    fwrite(f->l[i].s, 1, f->l[i].len, stdout);
    putchar('\n');
    if (f->l[i].nonl) puts("\\ No newline at end of file");
}

static void df_stamp(const char *path, const char *lab, const char *pre)
{
    struct stat st;
    char tb[64], tz[16];
    time_t t;
    struct tm *tm;
    if (lab) { printf("%s %s\n", pre, lab); return; }
    if (pre[0] == '*' || pre[0] == '-' && pre[1] == 'C') {
        if (stat(path, &st) < 0) { printf("%s %s\n", pre, path); return; }
        t = st.st_mtime; tm = localtime(&t);
        strftime(tb, sizeof tb, "%a %b %e %H:%M:%S %Y", tm);
        printf("%s %s\t%s\n", pre[0] == '*' ? "***" : "---", path, tb);
        return;
    }
    if (stat(path, &st) < 0) { printf("%s %s\n", pre, path); return; }
    t = st.st_mtime; tm = localtime(&t);
    strftime(tb, sizeof tb, "%Y-%m-%d %H:%M:%S", tm);
    strftime(tz, sizeof tz, "%z", tm);
    if (!strcmp(tz, "+0000")) tz[0] = '-';
    printf("%s %s\t%s.%09lu %s\n", pre, path, tb, (unsigned long)st.st_mtime_nsec, tz);
}

static void df_range(long first, long len, char *out)
{
    if (len == 1) sprintf(out, "%ld", first + 1);
    else if (len == 0) sprintf(out, "%ld,0", first);
    else sprintf(out, "%ld,%ld", first + 1, first + len);
}

static int df_files(const char *pa, const char *pb, const char *la, const char *lb)
{
    struct dfile a, b;
    char *da, *ib;
    struct dchg *ch = NULL;
    long nch = 0, cap = 0, i, j, g;
    int ra = 0, rb = 0;
    if (pa) ra = df_read(pa, &a); else { a.l = NULL; a.n = 0; a.binary = 0; }
    if (pb) rb = df_read(pb, &b); else { b.l = NULL; b.n = 0; b.binary = 0; }
    if (ra < 0) { perr("%s", pa); return 2; }
    if (rb < 0) { perr("%s", pb); return 2; }
    if ((a.binary || b.binary) && !df_text) {
        if (a.n == b.n && a.n >= 0) {
            long k; int same = 1;
            if (a.n == b.n) { for (k = 0; k < a.n && same; k++) same = a.l[k].len == b.l[k].len && !memcmp(a.l[k].s, b.l[k].s, a.l[k].len) && a.l[k].nonl == b.l[k].nonl; }
            else same = 0;
            if (same) { if (df_same) printf("Files %s and %s are identical\n", la, lb); return 0; }
        }
        if (df_hdr_a && !df_brief) { printf("diff%s %s %s\n", df_cmdline, df_hdr_a, df_hdr_b); df_hdr_a = NULL; }
        printf(df_brief ? "Files %s and %s differ\n" : "Binary files %s and %s differ\n", la, lb);
        return 1;
    }
    df_edit(&a, &b, &da, &ib);
    if (df_hdr_a) { int any = 0; for (i = 0; i < a.n; i++) if (da[i]) any = 1; for (i = 0; i < b.n; i++) if (ib[i]) any = 1; if (any && !df_brief) { printf("diff%s %s %s\n", df_cmdline, df_hdr_a, df_hdr_b); df_hdr_a = NULL; } }
    for (i = 0, j = 0; i < a.n || j < b.n; ) {
        if (i < a.n && da[i]) {
            long as = i, bs = j;
            while (i < a.n && da[i]) i++;
            while (j < b.n && ib[j]) j++;
            if (nch == cap) { cap = cap ? cap * 2 : 16; ch = xrealloc(ch, cap * sizeof *ch); }
            ch[nch].as = as; ch[nch].an = i - as; ch[nch].bs = bs; ch[nch].bn = j - bs; nch++;
        } else if (j < b.n && ib[j]) {
            long bs = j, as = i;
            while (j < b.n && ib[j]) j++;
            if (nch == cap) { cap = cap ? cap * 2 : 16; ch = xrealloc(ch, cap * sizeof *ch); }
            ch[nch].as = as; ch[nch].an = 0; ch[nch].bs = bs; ch[nch].bn = j - bs; nch++;
        } else { i++; j++; }
    }
    if (!nch) { if (df_same) printf("Files %s and %s are identical\n", la, lb); return 0; }
    if (df_brief) { printf("Files %s and %s differ\n", la, lb); return 1; }
    if (df_mode == 'u' || df_mode == 'c') {
        int u = df_mode == 'u';
        df_stamp(pa ? pa : "/dev/null", df_lab[0], u ? "---" : "***");
        df_stamp(pb ? pb : "/dev/null", df_lab[1], u ? "+++" : "-C-");
        for (g = 0; g < nch; ) {
            long h = g, af, al, bf, bl, pos, k;
            while (h + 1 < nch && ch[h + 1].as - (ch[h].as + ch[h].an) <= 2 * df_ctx) h++;
            af = ch[g].as - df_ctx; if (af < 0) af = 0;
            al = ch[h].as + ch[h].an + df_ctx; if (al > a.n) al = a.n;
            bf = ch[g].bs - (ch[g].as - af);
            bl = ch[h].bs + ch[h].bn + (al - (ch[h].as + ch[h].an));
            if (u) {
                char ra_[48], rb_[48];
                long an_ = al - af, bn_ = bl - bf;
                if (an_ == 1) sprintf(ra_, "%ld", af + 1); else sprintf(ra_, "%ld,%ld", an_ ? af + 1 : af, an_);
                if (bn_ == 1) sprintf(rb_, "%ld", bf + 1); else sprintf(rb_, "%ld,%ld", bn_ ? bf + 1 : bf, bn_);
                printf("@@ -%s +%s @@\n", ra_, rb_);
                pos = af;
                for (k = g; k <= h; k++) {
                    long x;
                    for (x = pos; x < ch[k].as; x++) df_print(&a, x, " ");
                    for (x = 0; x < ch[k].an; x++) df_print(&a, ch[k].as + x, "-");
                    for (x = 0; x < ch[k].bn; x++) df_print(&b, ch[k].bs + x, "+");
                    pos = ch[k].as + ch[k].an;
                }
                for (; pos < al; pos++) df_print(&a, pos, " ");
            } else {
                int hasa = 0, hasb = 0;
                char r1[48], r2[48];
                long x;
                for (k = g; k <= h; k++) { if (ch[k].an) hasa = 1; if (ch[k].bn) hasb = 1; }
                puts("***************");
                if (al - af == 0) sprintf(r1, "%ld", af); else if (al - af == 1) sprintf(r1, "%ld", af + 1); else sprintf(r1, "%ld,%ld", af + 1, al);
                printf("*** %s ****\n", r1);
                if (hasa) {
                    pos = af;
                    for (k = g; k <= h; k++) {
                        for (x = pos; x < ch[k].as; x++) df_print(&a, x, "  ");
                        for (x = 0; x < ch[k].an; x++) df_print(&a, ch[k].as + x, ch[k].bn ? "! " : "- ");
                        pos = ch[k].as + ch[k].an;
                    }
                    for (; pos < al; pos++) df_print(&a, pos, "  ");
                }
                if (bl - bf == 0) sprintf(r2, "%ld", bf); else if (bl - bf == 1) sprintf(r2, "%ld", bf + 1); else sprintf(r2, "%ld,%ld", bf + 1, bl);
                printf("--- %s ----\n", r2);
                if (hasb) {
                    pos = af;
                    for (k = g; k <= h; k++) {
                        for (x = pos; x < ch[k].as; x++) df_print(&a, x, "  ");
                        for (x = 0; x < ch[k].bn; x++) df_print(&b, ch[k].bs + x, ch[k].an ? "! " : "+ ");
                        pos = ch[k].as + ch[k].an;
                    }
                    for (; pos < al; pos++) df_print(&a, pos, "  ");
                }
            }
            g = h + 1;
        }
        return 1;
    }
    for (g = 0; g < nch; g++) {
        char r1[48], r2[48];
        long x;
        if (ch[g].an) df_range(ch[g].as, ch[g].an, r1); else sprintf(r1, "%ld", ch[g].as);
        if (ch[g].bn) df_range(ch[g].bs, ch[g].bn, r2); else sprintf(r2, "%ld", ch[g].bs);
        printf("%s%c%s\n", r1, !ch[g].an ? 'a' : !ch[g].bn ? 'd' : 'c', r2);
        for (x = 0; x < ch[g].an; x++) df_print(&a, ch[g].as + x, "< ");
        if (ch[g].an && ch[g].bn) puts("---");
        for (x = 0; x < ch[g].bn; x++) df_print(&b, ch[g].bs + x, "> ");
    }
    return 1;
}

static int df_name_cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static int df_excluded(const char *name)
{
    int i;
    for (i = 0; i < df_nexcl; i++) if (glob_match(df_excl[i], name)) return 1;
    return 0;
}

static char **df_list(const char *dir, int *n)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    char **v = NULL;
    int cap = 0;
    *n = 0;
    if (!d) return NULL;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || df_excluded(e->d_name)) continue;
        if (*n == cap) { cap = cap ? cap * 2 : 32; v = xrealloc(v, cap * sizeof *v); }
        v[(*n)++] = xstrdup(e->d_name);
    }
    closedir(d);
    qsort(v, *n, sizeof *v, df_name_cmp);
    return v;
}

static char *df_join(const char *d, const char *n)
{
    size_t dl = strlen(d);
    char *r = xmalloc(dl + strlen(n) + 2);
    sprintf(r, "%s%s%s", d, dl && d[dl - 1] == '/' ? "" : "/", n);
    return r;
}



static int df_pair(const char *pa, const char *pb, int top)
{
    struct stat sa, sb;
    int ea = pa ? stat(pa, &sa) : -1, eb = pb ? stat(pb, &sb) : -1, r = 0;
    if (pa && ea < 0 && !df_newf) { perr("%s", pa); return 2; }
    if (pb && eb < 0 && !df_newf) { perr("%s", pb); return 2; }
    if (ea == 0 && eb == 0 && S_ISDIR(sa.st_mode) && S_ISDIR(sb.st_mode)) {
        int na, nb, i = 0, j = 0;
        char **va = df_list(pa, &na), **vb = df_list(pb, &nb);
        while (i < na || j < nb) {
            int c = i >= na ? 1 : j >= nb ? -1 : strcmp(va[i], vb[j]);
            char *x = NULL, *y = NULL;
            int rr;
            if (c < 0 && !df_newf) { printf("Only in %s: %s\n", pa, va[i]); r = r < 1 ? 1 : r; i++; continue; }
            if (c > 0 && !df_newf) { printf("Only in %s: %s\n", pb, vb[j]); r = r < 1 ? 1 : r; j++; continue; }
            if (c <= 0) x = df_join(pa, va[i]);
            if (c >= 0) y = df_join(pb, vb[j]);
            {
                struct stat t;
                int isdir = (x && stat(x, &t) == 0 && S_ISDIR(t.st_mode)) || (y && stat(y, &t) == 0 && S_ISDIR(t.st_mode));
                if (isdir && !df_rec) { printf("Common subdirectories: %s and %s\n", x, y); rr = 0; }
                else {
                    if (!isdir) { df_hdr_a = x ? x : df_join(pa, vb[j]); df_hdr_b = y ? y : df_join(pb, va[i]); }
                    rr = df_pair(x ? x : NULL, y ? y : NULL, 0);
                    df_hdr_a = NULL;
                }
                if (!x || !y) { }
            }
            if (rr > r) r = rr;
            if (c <= 0) i++;
            if (c >= 0) j++;
        }
        return r;
    }
    if (ea == 0 && S_ISDIR(sa.st_mode) && !(eb == 0 && S_ISDIR(sb.st_mode))) {
        if (eb == 0 && pb) { char *base = strrchr(pb, '/'); (void)base; }
        if (eb < 0 && df_newf) { if (!df_rec) return 2; }
        { const char *bn = strrchr(pb ? pb : "", '/'); char *np = df_join(pa, bn ? bn + 1 : pb); return df_pair(np, pb, 0); }
    }
    if (eb == 0 && S_ISDIR(sb.st_mode) && !(ea == 0 && S_ISDIR(sa.st_mode))) {
        const char *bn = strrchr(pa ? pa : "", '/'); char *np = df_join(pb, bn ? bn + 1 : pa);
        return df_pair(pa, np, 0);
    }
    if (ea == 0 && eb == 0 && S_ISREG(sa.st_mode) && S_ISREG(sb.st_mode) && sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino) {
        if (df_same) printf("Files %s and %s are identical\n", pa, pb);
        return 0;
    }
    (void)top;
    return df_files(ea == 0 ? pa : NULL, eb == 0 ? pb : NULL, pa ? pa : "/dev/null", pb ? pb : "/dev/null");
}

static int t_diff(int argc, char **argv)
{
    static const struct opt lo[] = { { "brief", 0, 'q' }, { "report-identical-files", 0, 's' }, { "recursive", 0, 'r' }, { "new-file", 0, 'N' }, { "text", 0, 'a' },
        { "ignore-case", 0, 'i' }, { "ignore-all-space", 0, 'w' }, { "ignore-space-change", 0, 'b' }, { "ignore-blank-lines", 0, 'B' }, { "unified", 2, 'U' },
        { "context", 2, 'C' }, { "label", 1, 1000 }, { "exclude", 1, 'x' }, { "show-c-function", 0, 'p' }, { "expand-tabs", 0, 't' }, { "initial-tab", 0, 'T' },
        { "normal", 0, 1001 }, { NULL, 0, 0 } };
    int c, i, r, nl = 0;
    unsigned long v;
    static char cl[512];
    usage_status = 2;
    opts_reset();
    while ((c = getopts(argc, argv, "qsrNaiwbBu::c::U:C:x:ptTy", lo))) {
        switch (c) {
        case 'q': df_brief = 1; break; case 's': df_same = 1; break; case 'r': df_rec = 1; break; case 'N': df_newf = 1; break; case 'a': df_text = 1; break;
        case 'i': df_fold = 1; break; case 'w': df_ws = 1; break; case 'b': df_blank = 1; break; case 'B': break;
        case 'u': df_mode = 'u'; if (optarg && parse_ulong(optarg, &v)) df_ctx = v; break;
        case 'c': df_mode = 'c'; if (optarg && parse_ulong(optarg, &v)) df_ctx = v; break;
        case 'U': if (!parse_ulong(optarg, &v)) die(2, "invalid context length '%s'", optarg); df_mode = 'u'; df_ctx = v; break;
        case 'C': if (!parse_ulong(optarg, &v)) die(2, "invalid context length '%s'", optarg); df_mode = 'c'; df_ctx = v; break;
        case 'x': df_excl = xrealloc(df_excl, (df_nexcl + 1) * sizeof *df_excl); df_excl[df_nexcl++] = optarg; break;
        case 1000: if (nl < 2) df_lab[nl++] = optarg; break;
        case 1001: df_mode = 0; break;
        default: break;
        }
    }
    if (nops < 2) { if (!nops) { say("missing operand after '%s'", argv[argc - 1]); } else say("missing operand after '%s'", ops[0]); usage_error(); }
    if (nops > 2) extra_operand(ops[2]);
    for (i = 1; i < argc; i++) {
        int isop = 0, k;
        for (k = 0; k < nops; k++) if (argv[i] == ops[k]) isop = 1;
        if (!isop) { strcat(cl, " "); strncat(cl, argv[i], 60); }
    }
    df_cmdline = cl;
    r = df_pair(ops[0], ops[1], 1);
    if (finish_stdout()) return 2;
    return r;
}

/* ---- which ---- */
static int t_which(int argc, char **argv)
{
    static const struct opt lo[] = { { "all", 0, 'a' }, { NULL, 0, 0 } };
    int c, all = 0, i, bad = 0;
    const char *path;
    char buf[PATH_MAX];
    opts_reset();
    while ((c = getopts(argc, argv, "a", lo))) if (c == 'a') all = 1;
    if (!nops) return 1;
    path = getenv("PATH");
    if (!path || !*path) path = "/usr/bin:/bin";
    for (i = 0; i < nops; i++) {
        int found = 0;
        if (strchr(ops[i], '/')) {
            if (!access(ops[i], X_OK)) { puts(ops[i]); found = 1; }
        } else {
            char *ps = xstrdup(path), *dir, *nx;
            for (dir = ps; dir; dir = nx) {
                nx = strchr(dir, ':');
                if (nx) *nx++ = 0;
                snprintf(buf, sizeof buf, "%s/%s", *dir ? dir : ".", ops[i]);
                if (!access(buf, X_OK)) { puts(buf); found = 1; if (!all) break; }
            }
            free(ps);
        }
        if (!found) bad = 1;
    }
    return finish_stdout() ? 2 : bad;
}

/* ---- rev ---- */
static int rev_file(FILE *f, const char *name)
{
    char *line = NULL;
    size_t cap = 0;
    ssize_t n;
    while ((n = getline(&line, &cap, f)) > 0) {
        ssize_t j;
        int nl = line[n - 1] == '\n';
        if (nl) n--;
        for (j = n - 1; j >= 0; j--) putchar(line[j]);
        if (nl) putchar('\n');
    }
    free(line);
    if (ferror(f)) { perr("%s: read error", name); return 1; }
    return 0;
}
static int t_rev(int argc, char **argv)
{
    int i, rc = 0;
    opts_reset();
    while (getopts(argc, argv, "", NULL)) ;
    if (!nops) rc = rev_file(stdin, "standard input");
    else for (i = 0; i < nops; i++) {
        FILE *f = strcmp(ops[i], "-") ? fopen(ops[i], "r") : stdin;
        if (!f) { perr("%s: %s", ops[i], strerror(errno)); rc = 1; continue; }
        if (rev_file(f, ops[i])) rc = 1;
        if (f != stdin) fclose(f);
    }
    return finish_stdout() ? 1 : rc;
}

/* ---- strings ---- */
static void strings_file(FILE *f, int min, const char *name, int pfn)
{
    int c, n = 0;
    size_t cap = 256;
    char *b = xmalloc(cap);
    for (;;) {
        c = getc(f);
        if (c == '\t' || (c >= 0x20 && c < 0x7f)) {
            if ((size_t)n + 1 >= cap) b = xrealloc(b, cap *= 2);
            b[n++] = c;
            continue;
        }
        if (n >= min) { b[n] = 0; if (pfn) printf("%s: ", name); puts(b); }
        n = 0;
        if (c == EOF) break;
    }
    free(b);
}
static int t_strings(int argc, char **argv)
{
    static const struct opt lo[] = { { "bytes", 1, 'n' }, { "print-file-name", 0, 'f' }, { NULL, 0, 0 } };
    int c, min = 4, pfn = 0, i, rc = 0;
    opts_reset();
    while ((c = getopts(argc, argv, "n:f", lo)))
        switch (c) {
        case 'n': min = atoi(optarg); if (min < 1) die(1, "invalid minimum string length '%s'", optarg); break;
        case 'f': pfn = 1; break;
        }
    if (!nops) strings_file(stdin, min, "{standard input}", pfn);
    else for (i = 0; i < nops; i++) {
        FILE *f = strcmp(ops[i], "-") ? fopen(ops[i], "rb") : stdin;
        if (!f) { perr("'%s': %s", ops[i], strerror(errno)); rc = 1; continue; }
        strings_file(f, min, ops[i], pfn);
        if (f != stdin) fclose(f);
    }
    return finish_stdout() ? 1 : rc;
}

/* ---- clear ---- */
static int t_clear(int argc, char **argv)
{
    opts_reset();
    while (getopts(argc, argv, "", NULL)) ;
    fputs("\033[3J\033[H\033[2J", stdout);
    return finish_stdout() ? 1 : 0;
}

/* ---- free ---- */
static long meminfo_kb(const char *buf, const char *key)
{
    const char *p = strstr(buf, key);
    return p ? atol(p + strlen(key)) : 0;
}
static int t_free(int argc, char **argv)
{
    static const struct opt lo[] = { { "human", 0, 'h' }, { "kibi", 0, 'k' }, { "mebi", 0, 'm' }, { "gibi", 0, 'g' }, { "total", 0, 't' }, { NULL, 0, 0 } };
    static const char *const u[] = { "B", "K", "M", "G", "T" };
    int c, human = 0, want_t = 0, fd, i;
    long div = 1024;   /* meminfo is in kB; mebibytes by default, the number people read */
    char buf[8192];
    long total, mfree, avail, buffers, cached, srecl, shmem, used, bc, stotal, sfree;
    struct row { const char *name; long v[6]; int n; } rows[2];
    long mv[6], sv[6];
    int r;
    opts_reset();
    while ((c = getopts(argc, argv, "hkmgt", lo)))
        switch (c) {
        case 'h': human = 1; break;
        case 'k': div = 1; break;
        case 'm': div = 1024; break;
        case 'g': div = 1024L * 1024; break;
        case 't': want_t = 1; break;
        }
    if ((fd = open("/proc/meminfo", O_RDONLY)) < 0) die(1, "/proc/meminfo: %s", strerror(errno));
    i = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (i <= 0) die(1, "cannot read /proc/meminfo");
    buf[i] = 0;
    total = meminfo_kb(buf, "MemTotal:");
    mfree = meminfo_kb(buf, "MemFree:");
    avail = meminfo_kb(buf, "MemAvailable:");
    buffers = meminfo_kb(buf, "Buffers:");
    cached = meminfo_kb(buf, "Cached:");
    srecl = meminfo_kb(buf, "SReclaimable:");
    shmem = meminfo_kb(buf, "Shmem:");
    stotal = meminfo_kb(buf, "SwapTotal:");
    sfree = meminfo_kb(buf, "SwapFree:");
    bc = buffers + cached + srecl;
    used = total - mfree - bc;
    if (used < 0) used = total - mfree;
    printf("%15s%12s%12s%12s%12s%12s\n", "total", "used", "free", "shared", "buff/cache", "available");
    mv[0] = total; mv[1] = used; mv[2] = mfree; mv[3] = shmem; mv[4] = bc; mv[5] = avail;
    sv[0] = stotal; sv[1] = stotal - sfree; sv[2] = sfree; sv[3] = sv[4] = sv[5] = 0;
    rows[0].name = "Mem:"; memcpy(rows[0].v, mv, sizeof mv); rows[0].n = 6;
    rows[1].name = "Swap:"; memcpy(rows[1].v, sv, sizeof sv); rows[1].n = 3;
    for (r = 0; r < 2; r++) {
        printf("%-7s", rows[r].name);
        for (i = 0; i < rows[r].n; i++) {
            long kb = rows[r].v[i];
            if (human) {
                double d = kb * 1024.0;
                int k = 0;
                while (d >= 1024 && k < 4) { d /= 1024; k++; }
                printf("%11.1f%s", d, u[k]);
            } else
                printf("%12ld", kb / div);
        }
        putchar('\n');
    }
    if (want_t)
        printf("%-7s%12ld%12ld%12ld\n", "Total:", (total + stotal) / div, (used + stotal - sfree) / div, (mfree + sfree) / div);
    return finish_stdout() ? 1 : 0;
}

/* ---- cal ---- */
static int cal_dow(int y, int m, int d)   /* Sakamoto: 0 is Sunday */
{
    static const int t[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3) y--;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}
static int t_cal(int argc, char **argv)
{
    static const char *const mon[] = { "January", "February", "March", "April", "May", "June",
        "July", "August", "September", "October", "November", "December" };
    int days[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int c, y, m, d, first, len, col, pad;
    time_t now;
    struct tm *tm;
    char head[32];
    opts_reset();
    while ((c = getopts(argc, argv, "", NULL))) ;
    now = time(NULL);
    tm = localtime(&now);
    y = tm->tm_year + 1900;
    m = tm->tm_mon + 1;
    d = tm->tm_mday;
    if (nops >= 2) { m = atoi(ops[0]); y = atoi(ops[1]); d = 0; }
    else if (nops == 1) { y = atoi(ops[0]); d = 0; }
    if (m < 1 || m > 12) m = tm->tm_mon + 1;
    if (!(y % 4) && (y % 100 || !(y % 400))) days[1] = 29;
    len = days[m - 1];
    first = cal_dow(y, m, 1);
    snprintf(head, sizeof head, "%s %d", mon[m - 1], y);
    pad = (20 - (int)strlen(head)) / 2;
    printf("%*s%s\n", pad, "", head);
    fputs("Su Mo Tu We Th Fr Sa\n", stdout);
    for (col = 0; col < first; col++) fputs("   ", stdout);
    for (c = 1; c <= len; c++) {
        if (c == d) printf("\033[7m%2d\033[0m ", c); else printf("%2d ", c);
        if (++col == 7 && c != len) { putchar('\n'); col = 0; }
    }
    putchar('\n');
    return finish_stdout() ? 1 : 0;
}

/* ---- tree ---- */
static long tree_dirs, tree_files;
static int tree_all, tree_donly, tree_max;
static int tree_cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static void tree_walk(const char *path, const char *prefix, int depth)
{
    DIR *dp = opendir(path);
    struct dirent *e;
    char **names = NULL;
    int n = 0, i;
    if (!dp) { printf("%s [error opening dir]\n", path); return; }
    while ((e = readdir(dp))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (!tree_all && e->d_name[0] == '.') continue;
        names = xrealloc(names, (n + 1) * sizeof *names);
        names[n++] = xstrdup(e->d_name);
    }
    closedir(dp);
    qsort(names, n, sizeof *names, tree_cmp);
    for (i = 0; i < n; i++) {
        char *full = xmalloc(strlen(path) + strlen(names[i]) + 2);
        struct stat st;
        int isdir, last = i == n - 1;
        sprintf(full, "%s/%s", path, names[i]);
        isdir = lstat(full, &st) == 0 && S_ISDIR(st.st_mode);
        if (!tree_donly || isdir) {
            printf("%s%s%s\n", prefix, last ? "\\-- " : "|-- ", names[i]);
            if (isdir) tree_dirs++; else tree_files++;
        }
        if (isdir && (!tree_max || depth < tree_max)) {
            char *np = xmalloc(strlen(prefix) + 5);
            sprintf(np, "%s%s", prefix, last ? "    " : "|   ");
            tree_walk(full, np, depth + 1);
            free(np);
        }
        free(full); free(names[i]);
    }
    free(names);
}
static int t_tree(int argc, char **argv)
{
    static const struct opt lo[] = { { "all", 0, 'a' }, { NULL, 0, 0 } };
    int c, i;
    opts_reset();
    tree_all = tree_donly = tree_max = 0;
    tree_dirs = tree_files = 0;
    while ((c = getopts(argc, argv, "adL:", lo)))
        switch (c) {
        case 'a': tree_all = 1; break;
        case 'd': tree_donly = 1; break;
        case 'L': tree_max = atoi(optarg); if (tree_max < 1) die(1, "invalid level, must be greater than 0"); break;
        }
    if (!nops) { puts("."); tree_walk(".", "", 1); }
    else for (i = 0; i < nops; i++) { puts(ops[i]); tree_walk(ops[i], "", 1); }
    printf("\n%ld director%s, %ld file%s\n", tree_dirs, tree_dirs == 1 ? "y" : "ies", tree_files, tree_files == 1 ? "" : "s");
    return finish_stdout() ? 1 : 0;
}

/* ---- setsid usleep nologin mountpoint flock uuidgen ---- */

static int t_setsid(int argc, char **argv)
{
    int i = 1, ctty = 0, wait_f = 0, j;
    for (; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "--help")) { print_usage(); return 0; }
        if (!strcmp(a, "--version")) { printf("setsid (rifle) " VERSION "\n"); return 0; }
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        for (j = 1; a[j]; j++) {
            if (a[j] == 'c') ctty = 1;
            else if (a[j] == 'w') wait_f = 1;
            else die(1, "invalid option -- '%c'", a[j]);
        }
    }
    if (i >= argc) missing_operand();
    if (getpgrp() == getpid()) {
        pid_t p = fork();
        if (p < 0) die(1, "fork: %s", strerror(errno));
        if (p > 0) {
            int ws;
            if (wait_f && waitpid(p, &ws, 0) == p) return WIFEXITED(ws) ? WEXITSTATUS(ws) : 128;
            return 0;
        }
    }
    setsid();
    if (ctty) ioctl(0, TIOCSCTTY, 0);
    execvp(argv[i], argv + i);
    die(127, "%s: %s", argv[i], strerror(errno));
}

static int t_usleep(int argc, char **argv)
{
    unsigned long us;
    struct timespec ts;
    if (argc == 2 && !strcmp(argv[1], "--help")) { print_usage(); return 0; }
    if (argc == 2 && !strcmp(argv[1], "--version")) { printf("usleep (rifle) " VERSION "\n"); return 0; }
    if (argc != 2) { say("missing operand"); usage_error(); }
    if (!parse_ulong(argv[1], &us)) die(1, "invalid number '%s'", argv[1]);
    ts.tv_sec = us / 1000000;
    ts.tv_nsec = (us % 1000000) * 1000;
    while (nanosleep(&ts, &ts) < 0 && errno == EINTR) ;
    return 0;
}

static int t_nologin(int argc, char **argv)
{
    (void)argc; (void)argv;
    puts("This account is not available.");
    return 1;
}

static int t_mountpoint(int argc, char **argv)
{
    static const struct opt lo[] = { { "quiet", 0, 'q' }, { NULL, 0, 0 } };
    int c, quiet = 0, dev = 0, fs = 0, ismp;
    struct stat st, pst;
    char parent[PATH_MAX];
    opts_reset();
    while ((c = getopts(argc, argv, "qdx", lo)))
        switch (c) { case 'q': quiet = 1; break; case 'd': dev = 1; break; case 'x': fs = 1; break; }
    if (!nops) missing_operand();
    if (nops > 1) extra_operand(ops[1]);
    if (stat(ops[0], &st) < 0) { if (!quiet) perr("%s", ops[0]); return 1; }
    if (fs) {
        if (!S_ISBLK(st.st_mode)) { if (!quiet) say("%s: not a block device", ops[0]); return 1; }
        printf("%u:%u\n", major(st.st_rdev), minor(st.st_rdev));
        return finish_stdout() ? 1 : 0;
    }
    if (!S_ISDIR(st.st_mode)) { if (!quiet) say("%s: not a directory", ops[0]); return 1; }
    snprintf(parent, sizeof parent, "%s/..", ops[0]);
    if (stat(parent, &pst) < 0) { if (!quiet) perr("%s", parent); return 1; }
    ismp = st.st_dev != pst.st_dev || st.st_ino == pst.st_ino;
    if (dev) { printf("%u:%u\n", major(st.st_dev), minor(st.st_dev)); return finish_stdout() ? 1 : !ismp; }
    if (!quiet) printf("%s is %sa mountpoint\n", ops[0], ismp ? "" : "not ");
    return finish_stdout() ? 1 : !ismp;
}

static int t_flock(int argc, char **argv)
{
    int i = 1, j, mode = LOCK_EX, nb = 0, fd, st = 0;
    char *end;
    long fdnum;
    for (; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "--help")) { print_usage(); return 0; }
        if (!strcmp(a, "--version")) { printf("flock (rifle) " VERSION "\n"); return 0; }
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        for (j = 1; a[j]; j++)
            switch (a[j]) {
            case 's': mode = LOCK_SH; break;
            case 'x': case 'e': mode = LOCK_EX; break;
            case 'u': mode = LOCK_UN; break;
            case 'n': case 'w': nb = LOCK_NB; break;
            default: die(1, "invalid option -- '%c'", a[j]);
            }
    }
    if (i >= argc) missing_operand();
    fdnum = strtol(argv[i], &end, 10);
    if (argv[i][0] && *end == 0) fd = (int)fdnum;
    else {
        fd = open(argv[i], O_RDWR | O_CREAT, 0600);
        if (fd < 0) fd = open(argv[i], O_RDONLY | O_CREAT, 0600);
        if (fd < 0) die(1, "%s: %s", argv[i], strerror(errno));
    }
    i++;
    if (flock(fd, mode | nb) < 0) {
        if (nb && (errno == EWOULDBLOCK || errno == EAGAIN)) return 1;
        die(1, "flock: %s", strerror(errno));
    }
    if (i >= argc) return 0;
    {
        pid_t p = fork();
        int ws;
        if (p < 0) die(1, "fork: %s", strerror(errno));
        if (p == 0) {
            if (!strcmp(argv[i], "-c") && i + 1 < argc) execlp("sh", "sh", "-c", argv[i + 1], (char *)0);
            else execvp(argv[i], argv + i);
            _exit(127);
        }
        waitpid(p, &ws, 0);
        st = WIFEXITED(ws) ? WEXITSTATUS(ws) : 128;
    }
    return st;
}

static int t_uuidgen(int argc, char **argv)
{
    unsigned char b[16];
    int fd, i, r = 0;
    if (argc == 2 && !strcmp(argv[1], "--help")) { print_usage(); return 0; }
    if (argc == 2 && !strcmp(argv[1], "--version")) { printf("uuidgen (rifle) " VERSION "\n"); return 0; }
    fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0) die(1, "/dev/urandom: %s", strerror(errno));
    while (r < 16) { int n = read(fd, b + r, 16 - r); if (n <= 0) die(1, "/dev/urandom: short read"); r += n; }
    close(fd);
    b[6] = (b[6] & 0x0f) | 0x40;
    b[8] = (b[8] & 0x3f) | 0x80;
    for (i = 0; i < 16; i++) {
        printf("%02x", b[i]);
        if (i == 3 || i == 5 || i == 7 || i == 9) putchar('-');
    }
    putchar('\n');
    return finish_stdout() ? 1 : 0;
}

/* ---- dos2unix unix2dos mesg reset cttyhack chvt deallocvt eject ---- */

/* these ioctl numbers are the same on every Linux arch rifle builds for */
#define RF_VT_ACTIVATE    0x5606
#define RF_VT_WAITACTIVE  0x5607
#define RF_VT_DISALLOCATE 0x5608
#define RF_CDROMEJECT     0x5309

static int crlf_convert(int fd, int tod, int out)
{
    char *in, *o; size_t len, n = 0, i;
    if (read_all(fd, &in, &len) < 0) return -1;
    o = xmalloc(len * 2 + 1);
    for (i = 0; i < len; i++) {
        char c = in[i];
        if (c == '\r') continue;          /* drop every CR, then re-add for dos */
        if (tod && c == '\n') o[n++] = '\r';
        o[n++] = c;
    }
    free(in);
    { int r = write_all(out, o, n); free(o); return r; }
}

static int t_dos2unix(int argc, char **argv)
{
    int tod = prog[0] == 'u', i = 1, st = 0;
    for (; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "--help")) { print_usage(); return 0; }
        if (!strcmp(a, "--version")) { printf("%s (rifle) " VERSION "\n", prog); return 0; }
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || !a[1]) break;
        if (!strcmp(a, "-u")) tod = 0;
        else if (!strcmp(a, "-d")) tod = 1;
        else die(1, "invalid option '%s'", a);
    }
    if (i >= argc) {
        if (crlf_convert(0, tod, 1) < 0) { perr("standard input"); return 1; }
        return finish_stdout() ? 1 : 0;
    }
    for (; i < argc; i++) {
        struct stat sb;
        char tmp[PATH_MAX];
        int fd = open(argv[i], O_RDONLY), tf;
        if (fd < 0) { perr("%s", argv[i]); st = 1; continue; }
        snprintf(tmp, sizeof tmp, "%s.XXXXXX", argv[i]);
        tf = mkstemp(tmp);
        if (tf < 0) { perr("%s", argv[i]); close(fd); st = 1; continue; }
        if (!fstat(fd, &sb)) fchmod(tf, sb.st_mode & 07777);
        if (crlf_convert(fd, tod, tf) < 0) { perr("%s", argv[i]); close(fd); close(tf); unlink(tmp); st = 1; continue; }
        close(fd); close(tf);
        if (rename(tmp, argv[i]) < 0) { perr("%s", argv[i]); unlink(tmp); st = 1; }
    }
    return st;
}

static int t_mesg(int argc, char **argv)
{
    char *name;
    struct stat st;
    int yes;
    if (argc >= 2 && !strcmp(argv[1], "--help")) { print_usage(); return 0; }
    name = isatty(2) ? ttyname(2) : isatty(1) ? ttyname(1) : isatty(0) ? ttyname(0) : NULL;
    if (!name) { say("not a tty"); return 2; }
    if (stat(name, &st) < 0) { perr("%s", name); return 2; }
    yes = (st.st_mode & S_IWGRP) != 0;
    if (argc < 2) {
        printf("is %s\n", yes ? "y" : "n");
        return finish_stdout() ? 2 : !yes;
    }
    if (!strcmp(argv[1], "y")) { if (chmod(name, (st.st_mode | S_IWGRP) & 07777) < 0) { perr("%s", name); return 2; } return 0; }
    if (!strcmp(argv[1], "n")) { if (chmod(name, st.st_mode & ~(S_IWGRP | S_IWOTH) & 07777) < 0) { perr("%s", name); return 2; } return 0; }
    say("invalid argument '%s'", argv[1]);
    usage_error();
}

static int t_reset(int argc, char **argv)
{
    struct termios t;
    (void)argc; (void)argv;
    if (isatty(0) && !tcgetattr(0, &t)) {
        t.c_iflag |= ICRNL | BRKINT;
        t.c_iflag &= ~(IGNBRK | INLCR | IGNCR | IXOFF);
        t.c_oflag |= OPOST | ONLCR;
        t.c_lflag |= ISIG | ICANON | ECHO;
        t.c_lflag &= ~ECHONL;
        t.c_cc[VMIN] = 1;
        t.c_cc[VTIME] = 0;
        tcsetattr(0, TCSANOW, &t);
    }
    write_all(1, "\033c", 2);          /* RIS: reset the terminal */
    return 0;
}

static int t_cttyhack(int argc, char **argv)
{
    char *name;
    int fd;
    if (argc < 2) { say("missing command"); usage_error(); }
    name = isatty(0) ? ttyname(0) : NULL;
    setsid();
    fd = name ? open(name, O_RDWR) : -1;
    if (fd < 0) fd = open("/dev/console", O_RDWR);
    if (fd >= 0) { ioctl(fd, TIOCSCTTY, (void *)1); if (fd > 2) close(fd); }
    execvp(argv[1], argv + 1);
    die(127, "%s: %s", argv[1], strerror(errno));
}

static int vt_master(void)
{
    int fd = open("/dev/tty", O_RDWR);
    if (fd < 0) fd = open("/dev/tty0", O_RDWR);
    if (fd < 0) fd = open("/dev/console", O_RDWR);
    return fd;
}

static int t_chvt(int argc, char **argv)
{
    unsigned long n;
    int fd;
    if (argc != 2) { say("need a single VT number"); usage_error(); }
    if (!parse_ulong(argv[1], &n)) die(1, "invalid VT number '%s'", argv[1]);
    if ((fd = vt_master()) < 0) die(1, "cannot open console: %s", strerror(errno));
    if (ioctl(fd, RF_VT_ACTIVATE, (void *)(long)n) < 0) die(1, "VT_ACTIVATE: %s", strerror(errno));
    if (ioctl(fd, RF_VT_WAITACTIVE, (void *)(long)n) < 0) die(1, "VT_WAITACTIVE: %s", strerror(errno));
    close(fd);
    return 0;
}

static int t_deallocvt(int argc, char **argv)
{
    int fd, i, st = 0;
    if ((fd = vt_master()) < 0) die(1, "cannot open console: %s", strerror(errno));
    if (argc < 2) { if (ioctl(fd, RF_VT_DISALLOCATE, 0) < 0) { perr("VT_DISALLOCATE"); st = 1; } }
    else for (i = 1; i < argc; i++) {
        unsigned long n;
        if (!parse_ulong(argv[i], &n)) { say("invalid VT '%s'", argv[i]); st = 1; continue; }
        if (ioctl(fd, RF_VT_DISALLOCATE, (void *)(long)n) < 0) { perr("VT %lu", n); st = 1; }
    }
    close(fd);
    return st;
}

static int t_eject(int argc, char **argv)
{
    const char *dev = "/dev/cdrom";
    int fd, i, e;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--help")) { print_usage(); return 0; }
        if (argv[i][0] != '-') dev = argv[i];
    }
    if ((fd = open(dev, O_RDONLY | O_NONBLOCK)) < 0) die(1, "%s: %s", dev, strerror(errno));
    if (ioctl(fd, RF_CDROMEJECT, 0) < 0) { e = errno; close(fd); die(1, "%s: %s", dev, strerror(e)); }
    close(fd);
    return 0;
}

/* ---- pidof pgrep pkill killall pwdx pmap ---- */

static int proc_slurp(int pid, const char *file, char *buf, int sz)
{
    char path[64];
    int fd, n;
    snprintf(path, sizeof path, "/proc/%d/%s", pid, file);
    if ((fd = open(path, O_RDONLY)) < 0) return -1;
    n = read(fd, buf, sz - 1);
    close(fd);
    if (n < 0) n = 0;
    buf[n] = 0;
    return n;
}

static void proc_comm(int pid, char *buf, int sz)
{
    int n = proc_slurp(pid, "comm", buf, sz);
    if (n > 0 && buf[n - 1] == '\n') buf[n - 1] = 0;
    else if (n <= 0) {      /* Noel's linprocfs has the name in stat only: PID (NAME) S ... */
        char st[1024], *a, *b;
        buf[0] = 0;
        if (proc_slurp(pid, "stat", st, sizeof st) <= 0) return;
        if (!(a = strchr(st, '(')) || !(b = strrchr(st, ')'))) return;
        *b = 0;
        strncpy(buf, a + 1, sz - 1); buf[sz - 1] = 0;
        /* the name is the link's target: a rifle tool goes by its argv[0] */
        if (!strcmp(buf, "rifle") && proc_slurp(pid, "cmdline", st, sizeof st) > 0) {
            a = strrchr(st, '/'); a = a ? a + 1 : st;
            if (*a == '-') a++;
            if (*a) { strncpy(buf, a, sz - 1); buf[sz - 1] = 0; }
        }
    }
}

/* cmdline with NULs turned to spaces; falls back to comm for kernel threads */
static void proc_cmdline(int pid, char *buf, int sz, const char *comm)
{
    int n = proc_slurp(pid, "cmdline", buf, sz), k;
    if (n <= 0) { strncpy(buf, comm, sz - 1); buf[sz - 1] = 0; return; }
    for (k = 0; k < n - 1; k++) if (!buf[k]) buf[k] = ' ';
}

static int t_pidof(int argc, char **argv)
{
    int i = 1, single = 0, first = 1, found = 0, omit = -1, self = getpid();
    DIR *d;
    struct dirent *e;
    for (; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "--help")) { print_usage(); return 0; }
        else if (!strcmp(a, "-s")) single = 1;
        else if (!strcmp(a, "-x")) ;
        else if (!strcmp(a, "-o")) { if (++i < argc) omit = atoi(argv[i]); }
        else if (!strncmp(a, "-o", 2)) omit = atoi(a + 2);
        else if (a[0] == '-' && a[1]) ;
        else break;
    }
    if (i >= argc) return 1;
    if (!(d = opendir("/proc"))) die(1, "/proc: %s", strerror(errno));
    while ((e = readdir(d))) {
        int pid, j, match = 0;
        char comm[256], cmd[1024], *base;
        if (!isdigit((unsigned char)e->d_name[0])) continue;
        pid = atoi(e->d_name);
        if (pid == omit || pid == self) continue;
        proc_comm(pid, comm, sizeof comm);
        proc_cmdline(pid, cmd, sizeof cmd, comm);
        base = strrchr(cmd, '/'); base = base ? base + 1 : cmd;
        for (j = i; j < argc; j++) {
            char *w = argv[j], *wb = strrchr(w, '/');
            if (wb) w = wb + 1;
            if ((comm[0] && !strcmp(comm, w)) || !strcmp(base, w)) { match = 1; break; }
        }
        if (match) { printf(first ? "%d" : " %d", pid); first = 0; found = 1; if (single) break; }
    }
    closedir(d);
    if (found) putchar('\n');
    return finish_stdout() ? 1 : !found;
}

/* shared matcher for pgrep/pkill: returns matching pids via a callback flag */
static int proc_match(int argc, char **argv, int start, int full, int exact, int inv, const char *pat,
                      void (*hit)(int pid, const char *comm, void *ctx), void *ctx)
{
    DIR *d;
    struct dirent *e;
    int self = getpid(), found = 0;
    (void)argc; (void)argv; (void)start;
    if (!(d = opendir("/proc"))) die(1, "/proc: %s", strerror(errno));
    while ((e = readdir(d))) {
        int pid, m;
        char comm[256], cmd[1024], *hay;
        if (!isdigit((unsigned char)e->d_name[0])) continue;
        pid = atoi(e->d_name);
        if (pid == self) continue;
        proc_comm(pid, comm, sizeof comm);
        if (full) { proc_cmdline(pid, cmd, sizeof cmd, comm); hay = cmd; } else hay = comm;
        if (!hay[0]) continue;
        m = exact ? !strcmp(hay, pat) : (strstr(hay, pat) != NULL);
        if (inv) m = !m;
        if (m) { hit(pid, comm, ctx); found = 1; }
    }
    closedir(d);
    return found;
}

struct pg_ctx { int list, count, n; };
static void pg_hit(int pid, const char *comm, void *v)
{
    struct pg_ctx *c = v;
    c->n++;
    if (c->count) return;
    if (c->list) printf("%d %s\n", pid, comm);
    else printf("%d\n", pid);
}

static int t_pgrep(int argc, char **argv)
{
    int i = 1, full = 0, exact = 0, inv = 0;
    struct pg_ctx c = { 0, 0, 0 };
    for (; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "--help")) { print_usage(); return 0; }
        else if (!strcmp(a, "-l")) c.list = 1;
        else if (!strcmp(a, "-f")) full = 1;
        else if (!strcmp(a, "-x")) exact = 1;
        else if (!strcmp(a, "-v")) inv = 1;
        else if (!strcmp(a, "-c")) c.count = 1;
        else if (a[0] == '-' && a[1]) ;
        else break;
    }
    if (i >= argc) { say("no matching criteria specified"); usage_error(); }
    proc_match(argc, argv, i, full, exact, inv, argv[i], pg_hit, &c);
    if (c.count) printf("%d\n", c.n);
    return finish_stdout() ? 1 : (c.n ? 0 : 1);
}

struct pk_ctx { int sig, n; };
static void pk_hit(int pid, const char *comm, void *v)
{
    struct pk_ctx *c = v;
    (void)comm;
    if (kill(pid, c->sig) == 0) c->n++;
}

static int t_pkill(int argc, char **argv)
{
    int i = 1, full = 0, exact = 0, inv = 0;
    struct pk_ctx c = { SIGTERM, 0 };
    for (; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "--help")) { print_usage(); return 0; }
        else if (!strcmp(a, "-f")) full = 1;
        else if (!strcmp(a, "-x")) exact = 1;
        else if (!strcmp(a, "-v")) inv = 1;
        else if (a[0] == '-' && a[1]) { int s = sig_number(a + 1); if (s >= 0) c.sig = s; }
        else break;
    }
    if (i >= argc) { say("no matching criteria specified"); usage_error(); }
    proc_match(argc, argv, i, full, exact, inv, argv[i], pk_hit, &c);
    return c.n ? 0 : 1;
}

static int t_killall(int argc, char **argv)
{
    int i = 1, sig = SIGTERM, quiet = 0, st = 1, k;
    DIR *d;
    struct dirent *e;
    int self = getpid();
    for (; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "--help")) { print_usage(); return 0; }
        else if (!strcmp(a, "-q")) quiet = 1;
        else if (!strcmp(a, "-l")) { for (k = 1; k < NSIGNAMES; k++) printf("%s%s", signames[k], k % 16 ? " " : "\n"); putchar('\n'); return 0; }
        else if (a[0] == '-' && a[1]) { int s = sig_number(a + 1); if (s >= 0) sig = s; else die(1, "unknown signal '%s'", a + 1); }
        else break;
    }
    if (i >= argc) { say("missing process name"); usage_error(); }
    if (!(d = opendir("/proc"))) die(1, "/proc: %s", strerror(errno));
    while ((e = readdir(d))) {
        int pid, j;
        char comm[256];
        if (!isdigit((unsigned char)e->d_name[0])) continue;
        pid = atoi(e->d_name);
        if (pid == self) continue;
        proc_comm(pid, comm, sizeof comm);
        for (j = i; j < argc; j++) if (comm[0] && !strcmp(comm, argv[j])) { if (kill(pid, sig) == 0) st = 0; break; }
    }
    closedir(d);
    if (st && !quiet) say("%s: no process found", argv[i]);
    return st;
}

static int t_pwdx(int argc, char **argv)
{
    int i, st = 0;
    if (argc < 2) { say("missing PID"); usage_error(); }
    for (i = 1; i < argc; i++) {
        char path[64], cwd[PATH_MAX];
        ssize_t n;
        if (!strcmp(argv[i], "--help")) { print_usage(); return 0; }
        snprintf(path, sizeof path, "/proc/%s/cwd", argv[i]);
        n = readlink(path, cwd, sizeof cwd - 1);
        if (n < 0) { printf("%s: %s\n", argv[i], strerror(errno)); st = 1; }
        else { cwd[n] = 0; printf("%s: %s\n", argv[i], cwd); }
    }
    return finish_stdout() ? 1 : st;
}

static int t_pmap(int argc, char **argv)
{
    int i, st = 0;
    if (argc < 2) { say("missing PID"); usage_error(); }
    for (i = 1; i < argc; i++) {
        char path[64], *buf;
        size_t len, off = 0;
        unsigned long total = 0;
        int fd;
        if (!strcmp(argv[i], "--help")) { print_usage(); return 0; }
        snprintf(path, sizeof path, "/proc/%s/maps", argv[i]);
        if ((fd = open(path, O_RDONLY)) < 0) { printf("%s: %s\n", argv[i], strerror(errno)); st = 1; continue; }
        if (read_all(fd, &buf, &len) < 0) { close(fd); st = 1; continue; }
        close(fd);
        printf("%s:\n", argv[i]);
        while (off < len) {
            char *nl = memchr(buf + off, '\n', len - off), line[400], perms[8], name[256];
            int ll = nl ? (int)(nl - (buf + off)) : (int)(len - off);
            unsigned long start, end;
            if (ll > (int)sizeof line - 1) ll = sizeof line - 1;
            memcpy(line, buf + off, ll); line[ll] = 0;
            perms[0] = name[0] = 0;
            if (sscanf(line, "%lx-%lx %7s %*x %*s %*u %255[^\n]", &start, &end, perms, name) >= 3) {
                unsigned long k = (end - start) / 1024;
                char *nm = name;
                while (*nm == ' ') nm++;
                total += k;
                printf("%016lx %6luK %s %s\n", start, k, perms, nm);
            }
            if (!nl) break;
            off += ll + 1;
        }
        printf("total %luK\n", total);
        free(buf);
    }
    return finish_stdout() ? 1 : st;
}

/* ---- xxd hexdump hd ---- */

static int hex_read(int argc, char **argv, int idx, char **buf, size_t *len)
{
    int fd = (idx < argc && strcmp(argv[idx], "-")) ? open(argv[idx], O_RDONLY) : 0;
    if (fd < 0) { perr("%s", argv[idx]); return -1; }
    if (read_all(fd, buf, len) < 0) { if (fd) close(fd); perr("read error"); return -1; }
    if (fd) close(fd);
    return 0;
}

static void xxd_dump(const unsigned char *b, size_t len, unsigned long base, int cols, int group)
{
    size_t i, j;
    if (cols <= 0) cols = 16;
    if (group <= 0) group = 2;
    for (i = 0; i < len; i += cols) {
        printf("%08lx:", base + i);
        for (j = 0; j < (size_t)cols; j++) {
            if (j % group == 0) putchar(' ');
            if (i + j < len) printf("%02x", b[i + j]); else printf("  ");
        }
        printf("  ");
        for (j = 0; j < (size_t)cols && i + j < len; j++) {
            unsigned char c = b[i + j];
            putchar(c >= 32 && c < 127 ? c : '.');
        }
        putchar('\n');
    }
}

static void hex_canonical(const unsigned char *b, size_t len, unsigned long base)
{
    size_t i, j;
    for (i = 0; i < len; i += 16) {
        printf("%08lx ", base + i);
        for (j = 0; j < 16; j++) {
            if (j == 8) putchar(' ');
            if (i + j < len) printf(" %02x", b[i + j]); else printf("   ");
        }
        printf("  |");
        for (j = 0; j < 16 && i + j < len; j++) {
            unsigned char c = b[i + j];
            putchar(c >= 32 && c < 127 ? c : '.');
        }
        printf("|\n");
    }
    printf("%08lx\n", base + len);
}

static int t_xxd(int argc, char **argv)
{
    int i = 1, plain = 0, cols = 0, group = 2;
    unsigned long seek = 0, length = (unsigned long)-1;
    char *buf;
    size_t len, n;
    unsigned char *p;
    for (; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "--help")) { print_usage(); return 0; }
        else if (!strcmp(a, "-p")) plain = 1;
        else if (!strcmp(a, "-c") && i + 1 < argc) cols = atoi(argv[++i]);
        else if (!strcmp(a, "-g") && i + 1 < argc) group = atoi(argv[++i]);
        else if (!strcmp(a, "-l") && i + 1 < argc) length = strtoul(argv[++i], 0, 0);
        else if (!strcmp(a, "-s") && i + 1 < argc) seek = strtoul(argv[++i], 0, 0);
        else if (a[0] == '-' && a[1]) die(1, "unknown option '%s'", a);
        else break;
    }
    if (hex_read(argc, argv, i, &buf, &len) < 0) return 1;
    if (seek > len) seek = len;
    p = (unsigned char *)buf + seek;
    n = len - seek;
    if (n > length) n = length;
    if (plain) {
        size_t j;
        for (j = 0; j < n; j++) { printf("%02x", p[j]); if ((j + 1) % 30 == 0) putchar('\n'); }
        if (n % 30) putchar('\n');
    } else xxd_dump(p, n, seek, cols, group);
    free(buf);
    return finish_stdout() ? 1 : 0;
}

static int t_hexdump(int argc, char **argv)
{
    int i = 1, canon = prog[0] == 'h' && prog[1] == 'd' && !prog[2];
    unsigned long seek = 0, length = (unsigned long)-1;
    char *buf;
    size_t len, n;
    unsigned char *p;
    for (; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "--help")) { print_usage(); return 0; }
        else if (!strcmp(a, "-C")) canon = 1;
        else if (!strcmp(a, "-v")) ;
        else if (!strcmp(a, "-n") && i + 1 < argc) length = strtoul(argv[++i], 0, 0);
        else if (!strcmp(a, "-s") && i + 1 < argc) seek = strtoul(argv[++i], 0, 0);
        else if (a[0] == '-' && a[1]) die(1, "unknown option '%s'", a);
        else break;
    }
    if (hex_read(argc, argv, i, &buf, &len) < 0) return 1;
    if (seek > len) seek = len;
    p = (unsigned char *)buf + seek;
    n = len - seek;
    if (n > length) n = length;
    if (canon) hex_canonical(p, n, seek);
    else {
        size_t j, k;
        for (j = 0; j < n; j += 16) {
            printf("%07lx", seek + j);
            for (k = 0; k < 16 && j + k < n; k += 2)
                printf(" %04x", (unsigned)(p[j + k] | (j + k + 1 < n ? p[j + k + 1] << 8 : 0)));
            putchar('\n');
        }
        printf("%07lx\n", seek + n);
    }
    free(buf);
    return finish_stdout() ? 1 : 0;
}

/* ---- watch uuencode uudecode ---- */

static int t_watch(int argc, char **argv)
{
    int i = 1, notitle = 0, k;
    double interval = 2.0;
    char cmd[4096];
    size_t o = 0;
    for (; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "--help")) { print_usage(); return 0; }
        else if (!strcmp(a, "-n") && i + 1 < argc) interval = atof(argv[++i]);
        else if (!strncmp(a, "-n", 2) && a[2]) interval = atof(a + 2);
        else if (!strcmp(a, "-t")) notitle = 1;
        else if (a[0] == '-' && a[1] && strcmp(a, "-x")) ;
        else break;
    }
    if (i >= argc) { say("missing command"); usage_error(); }
    cmd[0] = 0;
    for (k = i; k < argc && o < sizeof cmd - 1; k++) {
        int w = snprintf(cmd + o, sizeof cmd - o, "%s%s", k > i ? " " : "", argv[k]);
        if (w > 0) o += w;
    }
    for (;;) {
        struct timespec ts;
        printf("\033[H\033[2J");
        if (!notitle) printf("Every %.1fs: %s\n\n", interval, cmd);
        fflush(stdout);
        system(cmd);
        ts.tv_sec = (long)interval;
        ts.tv_nsec = (long)((interval - (double)ts.tv_sec) * 1e9);
        if (!ts.tv_sec && !ts.tv_nsec) ts.tv_nsec = 100000000;
        nanosleep(&ts, 0);
    }
    return 0;
}

#define UU_ENC(c) ((char)(((c) & 077) ? (((c) & 077) + ' ') : '`'))
#define UU_DEC(c) (((c) - ' ') & 077)
static const char rf_b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static int b64val(int c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static int t_uuencode(int argc, char **argv)
{
    int i = 1, b64 = 0, infd = 0;
    const char *name;
    char *in;
    size_t len, p;
    for (; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "--help")) { print_usage(); return 0; }
        else if (!strcmp(a, "-m")) b64 = 1;
        else if (a[0] == '-' && a[1]) ;
        else break;
    }
    if (i >= argc) { say("missing name"); usage_error(); }
    if (argc - i >= 2) {
        if ((infd = open(argv[i], O_RDONLY)) < 0) die(1, "%s: %s", argv[i], strerror(errno));
        name = argv[i + 1];
    } else name = argv[i];
    if (read_all(infd, &in, &len) < 0) die(1, "read error");
    if (infd) close(infd);
    if (b64) {
        printf("begin-base64 644 %s\n", name);
        for (p = 0; p < len; p += 3) {
            unsigned b0 = (unsigned char)in[p], b1 = p + 1 < len ? (unsigned char)in[p + 1] : 0, b2 = p + 2 < len ? (unsigned char)in[p + 2] : 0;
            putchar(rf_b64[b0 >> 2]);
            putchar(rf_b64[((b0 & 3) << 4) | (b1 >> 4)]);
            putchar(p + 1 < len ? rf_b64[((b1 & 15) << 2) | (b2 >> 6)] : '=');
            putchar(p + 2 < len ? rf_b64[b2 & 63] : '=');
            if ((p + 3) % 57 == 0) putchar('\n');
        }
        if (len % 57) putchar('\n');
        printf("====\n");
    } else {
        printf("begin 644 %s\n", name);
        for (p = 0; p < len; p += 45) {
            size_t ll = len - p, q;
            if (ll > 45) ll = 45;
            putchar(UU_ENC((int)ll));
            for (q = 0; q < ll; q += 3) {
                unsigned b0 = (unsigned char)in[p + q], b1 = q + 1 < ll ? (unsigned char)in[p + q + 1] : 0, b2 = q + 2 < ll ? (unsigned char)in[p + q + 2] : 0;
                putchar(UU_ENC(b0 >> 2));
                putchar(UU_ENC((b0 << 4) | (b1 >> 4)));
                putchar(UU_ENC((b1 << 2) | (b2 >> 6)));
                putchar(UU_ENC(b2));
            }
            putchar('\n');
        }
        putchar(UU_ENC(0));
        putchar('\n');
        printf("end\n");
    }
    free(in);
    return finish_stdout() ? 1 : 0;
}

static int t_uudecode(int argc, char **argv)
{
    int i = 1, infd = 0, outfd = -1, b64 = 0;
    const char *out = NULL, *name = NULL;
    char *in, line[320];
    size_t len, off = 0;
    for (; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "--help")) { print_usage(); return 0; }
        else if (!strcmp(a, "-o") && i + 1 < argc) out = argv[++i];
        else if (a[0] == '-' && a[1]) ;
        else break;
    }
    if (i < argc && (infd = open(argv[i], O_RDONLY)) < 0) die(1, "%s: %s", argv[i], strerror(errno));
    if (read_all(infd, &in, &len) < 0) die(1, "read error");
    if (infd) close(infd);
    while (off < len) {
        char *nl = memchr(in + off, '\n', len - off), *target;
        size_t full = nl ? (size_t)(nl - (in + off)) : len - off, cl = full < sizeof line - 1 ? full : sizeof line - 1;
        memcpy(line, in + off, cl);
        line[cl] = 0;
        off += full + (nl ? 1 : 0);
        if (outfd < 0) {                       /* still looking for the begin line */
            char *sp;
            if (!strncmp(line, "begin-base64 ", 13)) { b64 = 1; sp = strchr(line + 13, ' '); name = sp ? sp + 1 : line + 13; }
            else if (!strncmp(line, "begin ", 6)) { b64 = 0; sp = strchr(line + 6, ' '); name = sp ? sp + 1 : line + 6; }
            else continue;
            target = (char *)(out ? out : name);
            if (!strcmp(target, "-") || !strcmp(target, "/dev/stdout")) outfd = 1;
            else if ((outfd = open(target, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0) die(1, "%s: %s", target, strerror(errno));
            continue;
        }
        if (b64) {
            int acc = 0, nb = 0;
            char *s;
            if (!strncmp(line, "====", 4)) break;
            for (s = line; *s; s++) {
                int v;
                if (*s == '=') break;
                if ((v = b64val((unsigned char)*s)) < 0) continue;
                acc = (acc << 6) | v;
                if ((nb += 6) >= 8) { unsigned char o8 = (acc >> (nb -= 8)) & 0xff; if (write(outfd, &o8, 1) < 0) break; }
            }
        } else {
            int ln, produced = 0;
            char *s = line + 1;
            if (!strcmp(line, "end")) break;
            if (!line[0]) continue;
            ln = UU_DEC(line[0]);
            while (produced < ln && s[0] && s[1] && s[2] && s[3]) {
                int c0 = UU_DEC(s[0]), c1 = UU_DEC(s[1]), c2 = UU_DEC(s[2]), c3 = UU_DEC(s[3]);
                unsigned char o0 = (c0 << 2) | (c1 >> 4), o1 = (c1 << 4) | (c2 >> 2), o2 = (c2 << 6) | c3;
                if (produced++ < ln) write(outfd, &o0, 1);
                if (produced++ < ln) write(outfd, &o1, 1);
                if (produced++ < ln) write(outfd, &o2, 1);
                s += 4;
            }
        }
    }
    free(in);
    if (outfd < 0) die(1, "no begin line found");
    if (outfd > 1) close(outfd);
    return 0;
}

/* ---- the table and main ---- */

struct applet { const char *name; int (*fn)(int, char **); const char *usage; const char *about; };
static const struct applet *find_applet(const char *name);

/* ==== make ==== */
/* make: GNU make's language and behaviour on c.h, one file. explicit, pattern, static pattern and suffix rules,
 * the built-in rules, recursive and simple variables, target-specific variables, the functions, conditionals,
 * define, include, -j. links as make and gmake. */


static const char *mk_prog = "make";
static int mk_makelevel;

/* ---- strings ---- */

static void *mk_xmalloc(size_t n) { void *p = malloc(n ? n : 1); if (!p) { fprintf(stderr, "%s: out of memory\n", mk_prog); exit(2); } return p; }
static void *mk_xrealloc(void *p, size_t n) { p = realloc(p, n ? n : 1); if (!p) { fprintf(stderr, "%s: out of memory\n", mk_prog); exit(2); } return p; }
static char *mk_xstrndup(const char *s, size_t n) { char *d = mk_xmalloc(n + 1); memcpy(d, s, n); d[n] = 0; return d; }
static char *mk_xstrdup(const char *s) { return mk_xstrndup(s, strlen(s)); }

struct mk_buf { char *s; size_t n, cap; };
static void mk_b_grow(struct mk_buf *b, size_t more) { if (b->n + more + 1 > b->cap) { b->cap = (b->n + more + 1) * 2 + 64; b->s = mk_xrealloc(b->s, b->cap); } }
static void mk_b_addn(struct mk_buf *b, const char *s, size_t n) { mk_b_grow(b, n); memcpy(b->s + b->n, s, n); b->n += n; b->s[b->n] = 0; }
static void mk_b_adds(struct mk_buf *b, const char *s) { mk_b_addn(b, s, strlen(s)); }
static void mk_b_addc(struct mk_buf *b, int c) { mk_b_grow(b, 1); b->s[b->n++] = (char)c; b->s[b->n] = 0; }
static char *mk_b_str(struct mk_buf *b) { if (!b->s) { mk_b_grow(b, 0); b->s[0] = 0; } return b->s; }
static char *mk_b_take(struct mk_buf *b) { char *s = mk_b_str(b); b->s = NULL; b->n = b->cap = 0; return s; }

static int mk_is_space(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r'; }
static const char *mk_skip_ws(const char *s) { while (mk_is_space((unsigned char)*s)) s++; return s; }
/* the next word of s: *p moves past it; NULL at the end */
static const char *mk_next_word(const char **p, size_t *len)
{
    const char *s = mk_skip_ws(*p), *e;
    if (!*s) { *p = s; return NULL; }
    for (e = s; *e && !mk_is_space((unsigned char)*e); e++) ;
    *len = e - s; *p = e;
    return s;
}
static char *mk_strip(const char *s)
{
    const char *e;
    s = mk_skip_ws(s);
    e = s + strlen(s);
    while (e > s && mk_is_space((unsigned char)e[-1])) e--;
    return mk_xstrndup(s, e - s);
}
struct mk_words { char **v; int n; };
static void mk_w_add(struct mk_words *w, char *s) { w->v = mk_xrealloc(w->v, (w->n + 2) * sizeof *w->v); w->v[w->n++] = s; w->v[w->n] = NULL; }
static void mk_w_split(struct mk_words *w, const char *s) { size_t l; const char *p = s, *mk_x; while ((mk_x = mk_next_word(&p, &l))) mk_w_add(w, mk_xstrndup(mk_x, l)); }
static void mk_w_free(struct mk_words *w) { int i; for (i = 0; i < w->n; i++) free(w->v[i]); free(w->v); w->v = NULL; w->n = 0; }

/* ---- messages ---- */

static const char *mk_cur_file;   /* where the text being read or run comes from, for messages */
static int mk_cur_line;
static char mk_prefix_buf[64];
static const char *mk_pfx(void)
{
    if (mk_makelevel) snprintf(mk_prefix_buf, sizeof mk_prefix_buf, "%s[%d]", mk_prog, mk_makelevel);
    else snprintf(mk_prefix_buf, sizeof mk_prefix_buf, "%s", mk_prog);
    return mk_prefix_buf;
}
static void mk_at_exit_dir(void);
static __attribute__((noreturn)) void mk_fatal_at(const char *file, int line, const char *fmt, ...)
{
    va_list ap;
    fflush(stdout);
    if (file) fprintf(stderr, "%s:%d: *** ", file, line); else fprintf(stderr, "%s: *** ", mk_pfx());
    va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
    fprintf(stderr, ".  Stop.\n");
    mk_at_exit_dir();
    exit(2);
}
#define mk_fatal(...) mk_fatal_at(mk_cur_file, mk_cur_line, __VA_ARGS__)
static void mk_warn_at(const char *file, int line, const char *fmt, ...)
{
    va_list ap;
    fflush(stdout);
    if (file) fprintf(stderr, "%s:%d: ", file, line); else fprintf(stderr, "%s: ", mk_pfx());
    va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
    fputc('\n', stderr);
}

/* ---- variables ---- */

enum { mk_F_RECURSIVE, mk_F_SIMPLE };
enum { mk_O_DEFAULT, mk_O_ENV, mk_O_FILE, mk_O_ENV_OVERRIDE, mk_O_CMDLINE, mk_O_OVERRIDE, mk_O_AUTOMATIC };
static const char *const mk_origin_names[] = { "default", "environment", "file", "environment override", "command line", "override", "automatic" };
struct mk_var { struct mk_var *next; char *name, *value; int flavor, origin, exported, expanding, append; const char *file; int line; };
struct mk_vtab { struct mk_var *b[256]; };
struct mk_scope { struct mk_scope *up; struct mk_vtab *t; };
static struct mk_vtab mk_globals;
static struct mk_scope *mk_scope;    /* automatic and target-specific variables, around the globals */
static int mk_env_overrides, mk_export_all;

static unsigned mk_hash(const char *s, size_t n) { unsigned h = 5381; while (n--) h = h * 33 + (unsigned char)*s++; return h; }
static struct mk_var *mk_vt_find(struct mk_vtab *t, const char *name, size_t n)
{
    struct mk_var *v;
    for (v = t->b[mk_hash(name, n) & 255]; v; v = v->next) if (!strncmp(v->name, name, n) && !v->name[n]) return v;
    return NULL;
}
static struct mk_var *mk_vt_make(struct mk_vtab *t, const char *name, size_t n)
{
    struct mk_var *v = mk_vt_find(t, name, n);
    unsigned h;
    if (v) return v;
    v = mk_xmalloc(sizeof *v); memset(v, 0, sizeof *v);
    v->name = mk_xstrndup(name, n); v->value = mk_xstrdup("");
    h = mk_hash(name, n) & 255; v->next = t->b[h]; t->b[h] = v;
    v->exported = -1;   /* not said either way */
    return v;
}
/* the variable a name means here, and the scope it was found in (NULL: the globals) */
static struct mk_var *mk_lookup(const char *name, size_t n, struct mk_scope **where)
{
    struct mk_scope *s;
    struct mk_var *v;
    for (s = mk_scope; s; s = s->up) if ((v = mk_vt_find(s->t, name, n))) { if (where) *where = s; return v; }
    if (where) *where = NULL;
    return mk_vt_find(&mk_globals, name, n);
}
static void mk_set_var(struct mk_vtab *t, const char *name, const char *value, int flavor, int origin)
{
    struct mk_var *v = mk_vt_make(t, name, strlen(name));
    free(v->value);
    v->value = mk_xstrdup(value);
    v->flavor = flavor; v->origin = origin;
}

static void mk_expand_into(struct mk_buf *out, const char *s);
static char *mk_expand(const char *s) { struct mk_buf b = { 0 }; mk_expand_into(&b, s); return mk_b_take(&b); }

static void mk_var_value_into(struct mk_buf *out, struct mk_var *v, struct mk_scope *where)
{
    if (v->append) {   /* target-specific +=: what is outside, then this */
        struct mk_scope *save = mk_scope;
        struct mk_var *o;
        struct mk_scope *w2;
        mk_scope = where ? where->up : NULL;
        o = mk_lookup(v->name, strlen(v->name), &w2);
        if (o) { size_t before = out->n; mk_var_value_into(out, o, w2); if (out->n > before && *v->value) mk_b_addc(out, ' '); }
        mk_scope = save;
    }
    if (v->flavor == mk_F_SIMPLE) { mk_b_adds(out, v->value); return; }
    if (v->expanding) mk_fatal_at(v->file ? v->file : mk_cur_file, v->file ? v->line : mk_cur_line, "Recursive variable '%s' references itself (eventually)", v->name);
    v->expanding = 1;
    mk_expand_into(out, v->value);
    v->expanding = 0;
}
static char *mk_var_value(const char *name)
{
    struct mk_scope *w;
    struct mk_var *v = mk_lookup(name, strlen(name), &w);
    struct mk_buf b = { 0 };
    if (v) mk_var_value_into(&b, v, w);
    return mk_b_take(&b);
}

/* ---- the functions ---- */

/* does word match pattern (one %, or none), and the stem */
static int mk_pmatch(const char *pat, size_t pl, const char *w, size_t wl, const char **stem, size_t *sl)
{
    const char *pc = memchr(pat, '%', pl);
    if (!pc) return pl == wl && !memcmp(pat, w, wl);
    {
        size_t pre = pc - pat, suf = pl - pre - 1;
        if (wl < pre + suf || memcmp(w, pat, pre) || memcmp(w + wl - suf, pc + 1, suf)) return 0;
        if (stem) { *stem = w + pre; *sl = wl - pre - suf; }
        return 1;
    }
}
/* patsubst for one word: pattern and replacement may use % (and \% for a plain %, kept simple here) */
static void mk_patsubst_word(struct mk_buf *out, const char *pat, const char *rep, const char *w, size_t wl)
{
    const char *stem;
    size_t sl;
    if (!mk_pmatch(pat, strlen(pat), w, wl, &stem, &sl)) { mk_b_addn(out, w, wl); return; }
    if (!strchr(pat, '%')) { mk_b_adds(out, rep); return; }
    {
        const char *rc = strchr(rep, '%');
        if (!rc) { mk_b_adds(out, rep); return; }
        mk_b_addn(out, rep, rc - rep);
        mk_b_addn(out, stem, sl);
        mk_b_adds(out, rc + 1);
    }
}
static void mk_patsubst_list(struct mk_buf *out, const char *pat, const char *rep, const char *text)
{
    const char *p = text, *w;
    size_t l;
    int first = 1;
    while ((w = mk_next_word(&p, &l))) {
        if (!first) mk_b_addc(out, ' ');
        first = 0;
        mk_patsubst_word(out, pat, rep, w, l);
    }
}

static int mk_str_cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static void mk_join_words(struct mk_buf *out, struct mk_words *w)
{
    int i;
    for (i = 0; i < w->n; i++) { if (i) mk_b_addc(out, ' '); mk_b_adds(out, w->v[i]); }
}
static char *mk_shell_output(const char *mk_cmd, int *status);
static void mk_eval_text(const char *text, const char *file, int line);
static int mk_file_exists(const char *path) { struct stat st; return stat(path, &st) == 0; }

/* the arguments of a function, split at top-level commas; the last one keeps its commas past nmax */
static void mk_split_args(const char *s, size_t n, int nmax, struct mk_words *w)
{
    size_t i, start = 0;
    int depth = 0;
    for (i = 0; i < n; i++) {
        char c = s[i];
        if (c == '(' || c == '{') depth++;
        else if (c == ')' || c == '}') depth--;
        else if (c == ',' && !depth && (nmax <= 0 || w->n < nmax - 1)) { mk_w_add(w, mk_xstrndup(s + start, i - start)); start = i + 1; }
    }
    mk_w_add(w, mk_xstrndup(s + start, n - start));
}
static char *mk_x(const char *s) { return mk_expand(s); }

static int mk_func_call(struct mk_buf *out, const char *name, size_t nl, const char *args, size_t al);

static const char *const mk_fnames[] = { "subst", "patsubst", "strip", "findstring", "filter", "filter-out", "sort", "word",
    "wordlist", "words", "firstword", "lastword", "dir", "notdir", "suffix", "basename", "addsuffix", "addprefix", "join",
    "wildcard", "realpath", "abspath", "if", "or", "and", "foreach", "call", "value", "eval", "origin", "flavor", "shell",
    "error", "warning", "info", "file", NULL };
static int mk_is_func(const char *s, size_t n)
{
    int i;
    for (i = 0; mk_fnames[i]; i++) if (strlen(mk_fnames[i]) == n && !strncmp(mk_fnames[i], s, n)) return 1;
    return 0;
}

static int mk_func_call(struct mk_buf *out, const char *name, size_t nl, const char *args, size_t al)
{
    struct mk_words a = { 0 };
    char fn[32];
    if (nl >= sizeof fn) return 0;
    memcpy(fn, name, nl); fn[nl] = 0;
#define mk_IS(s) (!strcmp(fn, s))
#define mk_ARGS(n) mk_split_args(args, al, n, &a)
    if (mk_IS("if")) {
        char *c;
        mk_ARGS(3);
        c = mk_x(a.v[0]);
        { char *t = mk_strip(c); free(c); c = t; }
        if (*c) { char *r = mk_x(a.v[1]); mk_b_adds(out, r); free(r); }
        else if (a.n > 2) { char *r = mk_x(a.v[2]); mk_b_adds(out, r); free(r); }
        free(c);
    } else if (mk_IS("or") || mk_IS("and")) {
        int i, isor = mk_IS("or");
        char *r = NULL;
        mk_ARGS(0);
        for (i = 0; i < a.n; i++) {
            char *t = mk_x(a.v[i]), *s = mk_strip(t);
            free(t);
            free(r); r = s;
            if (isor ? *s != 0 : *s == 0) break;
        }
        if (r && (isor ? *r : 1)) mk_b_adds(out, r);
        free(r);
    } else if (mk_IS("foreach")) {
        char *vn, *list;
        const char *p, *w;
        size_t l;
        int first = 1;
        struct mk_vtab t;
        struct mk_scope sc;
        mk_ARGS(3);
        if (a.n < 3) mk_fatal("insufficient number of arguments (%d) to function 'foreach'", a.n);
        vn = mk_x(a.v[0]); { char *s = mk_strip(vn); free(vn); vn = s; }
        list = mk_x(a.v[1]);
        memset(&t, 0, sizeof t);
        sc.up = mk_scope; sc.t = &t;
        mk_scope = &sc;
        for (p = list; (w = mk_next_word(&p, &l));) {
            char *val = mk_xstrndup(w, l), *r;
            mk_set_var(&t, vn, val, mk_F_SIMPLE, mk_O_AUTOMATIC);
            free(val);
            r = mk_x(a.v[2]);
            if (!first && *r) mk_b_addc(out, ' ');
            if (*r) first = 0;
            mk_b_adds(out, r);
            free(r);
        }
        mk_scope = sc.up;
        free(vn); free(list);
    } else if (mk_IS("call")) {
        char *vn;
        struct mk_vtab t;
        struct mk_scope sc;
        struct mk_var *v;
        int i;
        mk_ARGS(0);
        vn = mk_x(a.v[0]); { char *s = mk_strip(vn); free(vn); vn = s; }
        memset(&t, 0, sizeof t);
        for (i = 0; i < 100; i++) {
            char num[16];
            char *val = i < a.n ? (i ? mk_x(a.v[i]) : mk_xstrdup(vn)) : mk_xstrdup("");
            sprintf(num, "%d", i);
            mk_set_var(&t, num, val, mk_F_SIMPLE, mk_O_AUTOMATIC);
            free(val);
            if (i >= a.n && i > 9) break;
        }
        sc.up = mk_scope; sc.t = &t;
        mk_scope = &sc;
        v = mk_lookup(vn, strlen(vn), NULL);
        if (v) {
            if (v->flavor == mk_F_SIMPLE) mk_b_adds(out, v->value);
            else if (mk_is_func(vn, strlen(vn))) {   /* $(call builtin,...) */
                struct mk_buf bb = { 0 };
                int k;
                for (k = 1; k < a.n; k++) { if (k > 1) mk_b_addc(&bb, ','); mk_b_adds(&bb, a.v[k]); }
                mk_func_call(out, vn, strlen(vn), mk_b_str(&bb), bb.n);
                free(bb.s);
            } else { v->expanding = 0; mk_expand_into(out, v->value); }
        } else if (mk_is_func(vn, strlen(vn))) {
            struct mk_buf bb = { 0 };
            int k;
            for (k = 1; k < a.n; k++) { char *e = mk_x(a.v[k]); if (k > 1) mk_b_addc(&bb, ','); mk_b_adds(&bb, e); free(e); }
            mk_func_call(out, vn, strlen(vn), mk_b_str(&bb), bb.n);
            free(bb.s);
        }
        mk_scope = sc.up;
        free(vn);
    } else {
        /* every other function takes its arguments expanded */
        int nmax = mk_IS("subst") || mk_IS("patsubst") ? 3 : mk_IS("word") || mk_IS("wordlist") ? 3 : mk_IS("filter") || mk_IS("filter-out") || mk_IS("findstring")
            || mk_IS("addsuffix") || mk_IS("addprefix") || mk_IS("join") ? 2 : mk_IS("error") || mk_IS("warning") || mk_IS("info") || mk_IS("shell") || mk_IS("strip")
            || mk_IS("value") || mk_IS("origin") || mk_IS("flavor") || mk_IS("eval") || mk_IS("wildcard") || mk_IS("realpath") || mk_IS("abspath") ? 1 : mk_IS("file") ? 2 : 0;
        int i;
        mk_ARGS(nmax);
        if (mk_IS("value") || mk_IS("origin") || mk_IS("flavor")) {
            char *vn = mk_x(a.v[0]), *s = mk_strip(vn);
            struct mk_var *v = mk_lookup(s, strlen(s), NULL);
            free(vn);
            if (mk_IS("value")) { if (v) mk_b_adds(out, v->value); }
            else if (mk_IS("origin")) {
                if (!v) mk_b_adds(out, "undefined");
                else mk_b_adds(out, mk_origin_names[v->origin == mk_O_FILE && mk_env_overrides ? mk_O_FILE : v->origin]);
            } else mk_b_adds(out, !v ? "undefined" : v->flavor == mk_F_SIMPLE ? "simple" : "recursive");
            free(s);
            mk_w_free(&a);
            return 1;
        }
        for (i = 0; i < a.n; i++) { char *e = mk_x(a.v[i]); free(a.v[i]); a.v[i] = e; }
        if (mk_IS("subst")) {
            const char *from, *to, *t, *f;
            if (a.n < 3) mk_fatal("insufficient number of arguments (%d) to function 'subst'", a.n);
            from = a.v[0]; to = a.v[1]; t = a.v[2];
            if (!*from) { mk_b_adds(out, t); mk_b_adds(out, to); }
            else { while ((f = strstr(t, from))) { mk_b_addn(out, t, f - t); mk_b_adds(out, to); t = f + strlen(from); } mk_b_adds(out, t); }
        } else if (mk_IS("patsubst")) {
            char *p0, *r0;
            if (a.n < 3) mk_fatal("insufficient number of arguments (%d) to function 'patsubst'", a.n);
            p0 = mk_strip(a.v[0]); r0 = mk_strip(a.v[1]);
            mk_patsubst_list(out, p0, r0, a.v[2]);
            free(p0); free(r0);
        } else if (mk_IS("strip")) {
            const char *p = a.v[0], *w; size_t l; int first = 1;
            while ((w = mk_next_word(&p, &l))) { if (!first) mk_b_addc(out, ' '); first = 0; mk_b_addn(out, w, l); }
        } else if (mk_IS("findstring")) {
            if (a.n > 1 && strstr(a.v[1], a.v[0])) mk_b_adds(out, a.v[0]);
        } else if (mk_IS("filter") || mk_IS("filter-out")) {
            struct mk_words pats = { 0 };
            const char *p, *w;
            size_t l;
            int first = 1, out_ = mk_IS("filter-out");
            if (a.n < 2) { mk_w_free(&a); return 1; }
            mk_w_split(&pats, a.v[0]);
            for (p = a.v[1]; (w = mk_next_word(&p, &l));) {
                int m = 0, k;
                for (k = 0; k < pats.n && !m; k++) m = mk_pmatch(pats.v[k], strlen(pats.v[k]), w, l, NULL, NULL);
                if (m != out_) { if (!first) mk_b_addc(out, ' '); first = 0; mk_b_addn(out, w, l); }
            }
            mk_w_free(&pats);
        } else if (mk_IS("sort")) {
            struct mk_words w = { 0 };
            int k, n = 0;
            mk_w_split(&w, a.v[0]);
            if (w.n) qsort(w.v, w.n, sizeof *w.v, mk_str_cmp);
            for (k = 0; k < w.n; k++) if (!k || strcmp(w.v[k], w.v[k - 1])) { if (n++) mk_b_addc(out, ' '); mk_b_adds(out, w.v[k]); }
            mk_w_free(&w);
        } else if (mk_IS("word") || mk_IS("wordlist")) {
            struct mk_words w = { 0 };
            long s, e;
            int k;
            if (mk_IS("word")) {
                if (a.n < 2) mk_fatal("insufficient number of arguments (%d) to function 'word'", a.n);
                s = strtol(a.v[0], NULL, 10);
                if (s <= 0) mk_fatal("first argument to 'word' function must be greater than 0");
                mk_w_split(&w, a.v[1]);
                if (s <= w.n) mk_b_adds(out, w.v[s - 1]);
            } else {
                if (a.n < 3) mk_fatal("insufficient number of arguments (%d) to function 'wordlist'", a.n);
                s = strtol(a.v[0], NULL, 10); e = strtol(a.v[1], NULL, 10);
                if (s <= 0) mk_fatal("invalid first argument to 'wordlist' function: '%s'", a.v[0]);
                mk_w_split(&w, a.v[2]);
                for (k = (int)s; k <= e && k <= w.n; k++) { if (k > s) mk_b_addc(out, ' '); mk_b_adds(out, w.v[k - 1]); }
            }
            mk_w_free(&w);
        } else if (mk_IS("words")) {
            struct mk_words w = { 0 };
            char n[16];
            mk_w_split(&w, a.v[0]);
            sprintf(n, "%d", w.n); mk_b_adds(out, n);
            mk_w_free(&w);
        } else if (mk_IS("firstword") || mk_IS("lastword")) {
            struct mk_words w = { 0 };
            mk_w_split(&w, a.v[0]);
            if (w.n) mk_b_adds(out, mk_IS("firstword") ? w.v[0] : w.v[w.n - 1]);
            mk_w_free(&w);
        } else if (mk_IS("dir") || mk_IS("notdir") || mk_IS("suffix") || mk_IS("basename")) {
            const char *p = a.v[0], *w;
            size_t l;
            int first = 1;
            while ((w = mk_next_word(&p, &l))) {
                const char *sl = NULL, *dot = NULL, *q;
                for (q = w; q < w + l; q++) { if (*q == '/') { sl = q; dot = NULL; } else if (*q == '.') dot = q; }
                if (mk_IS("suffix") && !dot) continue;
                if (!first) mk_b_addc(out, ' ');
                first = 0;
                if (mk_IS("dir")) { if (sl) mk_b_addn(out, w, sl - w + 1); else mk_b_adds(out, "./"); }
                else if (mk_IS("notdir")) { if (sl) mk_b_addn(out, sl + 1, w + l - sl - 1); else mk_b_addn(out, w, l); }
                else if (mk_IS("suffix")) mk_b_addn(out, dot, w + l - dot);
                else mk_b_addn(out, w, dot ? (size_t)(dot - w) : l);
            }
        } else if (mk_IS("addsuffix") || mk_IS("addprefix")) {
            const char *p, *w;
            size_t l;
            int first = 1, suf = mk_IS("addsuffix");
            if (a.n < 2) { mk_w_free(&a); return 1; }
            for (p = a.v[1]; (w = mk_next_word(&p, &l));) {
                if (!first) mk_b_addc(out, ' ');
                first = 0;
                if (!suf) mk_b_adds(out, a.v[0]);
                mk_b_addn(out, w, l);
                if (suf) mk_b_adds(out, a.v[0]);
            }
        } else if (mk_IS("join")) {
            struct mk_words x1 = { 0 }, x2 = { 0 };
            int k, n;
            mk_w_split(&x1, a.v[0]);
            if (a.n > 1) mk_w_split(&x2, a.v[1]);
            n = x1.n > x2.n ? x1.n : x2.n;
            for (k = 0; k < n; k++) { if (k) mk_b_addc(out, ' '); if (k < x1.n) mk_b_adds(out, x1.v[k]); if (k < x2.n) mk_b_adds(out, x2.v[k]); }
            mk_w_free(&x1); mk_w_free(&x2);
        } else if (mk_IS("wildcard")) {
            const char *p = a.v[0], *w;
            size_t l;
            struct mk_words all = { 0 };
            int k;
            while ((w = mk_next_word(&p, &l))) {
                char *pat = mk_xstrndup(w, l);
                glob_t g;
                memset(&g, 0, sizeof g);
                if (strpbrk(pat, "*?[")) {
                    if (!glob(pat, 0, NULL, &g)) for (k = 0; k < (int)g.gl_pathc; k++) mk_w_add(&all, mk_xstrdup(g.gl_pathv[k]));
                    for (k = 0; k < (int)g.gl_pathc; k++) free(g.gl_pathv[k]);
                    free(g.gl_pathv);
                } else if (mk_file_exists(pat)) mk_w_add(&all, mk_xstrdup(pat));
                free(pat);
            }
            for (k = 0; k < all.n; k++) { if (k) mk_b_addc(out, ' '); mk_b_adds(out, all.v[k]); }
            mk_w_free(&all);
        } else if (mk_IS("realpath") || mk_IS("abspath")) {
            const char *p = a.v[0], *w;
            size_t l;
            int first = 1, real = mk_IS("realpath");
            char cwd[PATH_MAX];
            if (!getcwd(cwd, sizeof cwd)) strcpy(cwd, "/");
            while ((w = mk_next_word(&p, &l))) {
                char in[PATH_MAX * 2], res[PATH_MAX];
                char *path = mk_xstrndup(w, l);
                if (path[0] == '/') snprintf(in, sizeof in, "%s", path); else snprintf(in, sizeof in, "%s/%s", cwd, path);
                if (real) {
                    /* links resolved: readlink each component */
                    struct mk_buf r = { 0 };
                    const char *q = in;
                    int ok = 1, loops = 0;
                    char *work = mk_xstrdup(in);
                    mk_b_adds(&r, "");
                    q = work;
                    while (*q) {
                        const char *e;
                        char comp[PATH_MAX], lnk[PATH_MAX];
                        ssize_t n;
                        while (*q == '/') q++;
                        if (!*q) break;
                        e = strchr(q, '/'); if (!e) e = q + strlen(q);
                        snprintf(comp, sizeof comp, "%.*s", (int)(e - q), q);
                        q = e;
                        if (!strcmp(comp, ".")) continue;
                        if (!strcmp(comp, "..")) { while (r.n && r.s[r.n - 1] != '/') r.n--; if (r.n) r.n--; r.s[r.n] = 0; continue; }
                        mk_b_addc(&r, '/'); mk_b_adds(&r, comp);
                        n = readlink(r.s, lnk, sizeof lnk - 1);
                        if (n >= 0) {
                            char *rest = mk_xstrdup(q), *nw;
                            lnk[n] = 0;
                            if (++loops > 40) { ok = 0; free(rest); break; }
                            while (r.n && r.s[r.n - 1] != '/') r.n--;
                            if (r.n) r.n--;
                            r.s[r.n] = 0;
                            if (lnk[0] == '/') r.n = 0, r.s[0] = 0;
                            nw = mk_xmalloc(strlen(lnk) + strlen(rest) + 2);
                            sprintf(nw, "%s%s", lnk, rest);
                            free(work); free(rest);
                            work = nw; q = work;
                            if (lnk[0] != '/') { /* relative to where the link is */ }
                        } else if (errno != EINVAL) { ok = ok && mk_file_exists(r.s); }
                    }
                    if (ok && mk_file_exists(r.n ? r.s : "/")) { if (!first) mk_b_addc(out, ' '); first = 0; mk_b_adds(out, r.n ? r.s : "/"); }
                    free(work); free(r.s);
                } else {
                    struct mk_buf r = { 0 };
                    const char *q = in;
                    while (*q) {
                        const char *e;
                        while (*q == '/') q++;
                        if (!*q) break;
                        e = strchr(q, '/'); if (!e) e = q + strlen(q);
                        if (e - q == 1 && *q == '.') ;
                        else if (e - q == 2 && q[0] == '.' && q[1] == '.') { while (r.n && r.s[r.n - 1] != '/') r.n--; if (r.n) r.n--; if (r.s) r.s[r.n] = 0; }
                        else { mk_b_addc(&r, '/'); mk_b_addn(&r, q, e - q); }
                        q = e;
                    }
                    snprintf(res, sizeof res, "%s", r.n ? r.s : "/");
                    if (!first) mk_b_addc(out, ' ');
                    first = 0;
                    mk_b_adds(out, res);
                    free(r.s);
                }
                free(path);
            }
        } else if (mk_IS("eval")) {
            mk_eval_text(a.v[0], mk_cur_file, mk_cur_line);
        } else if (mk_IS("shell")) {
            int st;
            char *o = mk_shell_output(a.v[0], &st), num[16];
            mk_b_adds(out, o);
            free(o);
            sprintf(num, "%d", st);
            mk_set_var(&mk_globals, ".SHELLSTATUS", num, mk_F_SIMPLE, mk_O_OVERRIDE);
        } else if (mk_IS("error")) {
            mk_fatal("%s", a.v[0]);
        } else if (mk_IS("warning")) {
            mk_warn_at(mk_cur_file, mk_cur_line, "%s", a.v[0]);
        } else if (mk_IS("info")) {
            fflush(stderr);
            printf("%s\n", a.v[0]); fflush(stdout);
        } else if (mk_IS("file")) {
            char *spec = mk_strip(a.v[0]);
            const char *fname = spec;
            int app = 0;
            if (spec[0] == '>') { fname++; if (*fname == '>') { app = 1; fname++; } fname = mk_skip_ws(fname); }
            else if (spec[0] == '<') {
                int fd;
                fname = mk_skip_ws(spec + 1);
                if ((fd = open(fname, O_RDONLY | O_CLOEXEC)) >= 0) {
                    char tmp[4096];
                    ssize_t n;
                    size_t before = out->n;
                    while ((n = read(fd, tmp, sizeof tmp)) > 0) mk_b_addn(out, tmp, n);
                    close(fd);
                    if (out->n > before && out->s[out->n - 1] == '\n') out->s[--out->n] = 0;
                }
                free(spec); mk_w_free(&a);
                return 1;
            } else mk_fatal("file: invalid file operation: %s", spec);
            {
                int fd = open(fname, O_WRONLY | O_CREAT | O_CLOEXEC | (app ? O_APPEND : O_TRUNC), 0666);
                if (fd < 0) mk_fatal("open: %s: %s", fname, strerror(errno));
                if (a.n > 1) { write(fd, a.v[1], strlen(a.v[1])); if (!*a.v[1] || a.v[1][strlen(a.v[1]) - 1] != '\n') write(fd, "\n", 1); }
                close(fd);
            }
            free(spec);
        }
    }
    mk_w_free(&a);
    return 1;
#undef mk_IS
#undef mk_ARGS
}

/* $(name) ${name} $x $(name:a=b) $(function args) */
static void mk_expand_into(struct mk_buf *out, const char *s)
{
    while (*s) {
        const char *d = strchr(s, '$');
        if (!d) { mk_b_adds(out, s); return; }
        mk_b_addn(out, s, d - s);
        s = d + 1;
        if (!*s) return;
        if (*s == '$') { mk_b_addc(out, '$'); s++; continue; }
        if (*s == '(' || *s == '{') {
            char open = *s, close = open == '(' ? ')' : '}';
            const char *b = s + 1, *e;
            int depth = 1;
            for (e = b; *e; e++) {
                if (*e == open) depth++;
                else if (*e == close && !--depth) break;
            }
            if (!*e) mk_fatal("unterminated variable reference");
            s = e + 1;
            {
                /* a function? its name, then a space */
                size_t nl = 0;
                while (b + nl < e && !mk_is_space((unsigned char)b[nl]) && b[nl] != '$' && b[nl] != ':' && b[nl] != open) nl++;
                if (b + nl < e && mk_is_space((unsigned char)b[nl]) && mk_is_func(b, nl)) {
                    const char *args = b + nl;
                    while (args < e && mk_is_space((unsigned char)*args)) args++;
                    mk_func_call(out, b, nl, args, e - args);
                    continue;
                }
            }
            {
                /* a variable; the name may hold references, and :a=b substitutes */
                char *inner = mk_xstrndup(b, e - b), *name, *colon = NULL;
                int depth2 = 0;
                char *q;
                for (q = inner; *q; q++) {
                    if (*q == '(' || *q == '{') depth2++;
                    else if (*q == ')' || *q == '}') depth2--;
                    else if (*q == ':' && !depth2) { colon = q; break; }
                }
                if (colon) {
                    char *eq;
                    depth2 = 0;
                    for (eq = colon + 1; *eq; eq++) {
                        if (*eq == '(' || *eq == '{') depth2++;
                        else if (*eq == ')' || *eq == '}') depth2--;
                        else if (*eq == '=' && !depth2) break;
                    }
                    if (*eq == '=') {
                        char *vn, *from, *to, *val;
                        *colon = 0; *eq = 0;
                        vn = mk_expand(inner); from = mk_expand(colon + 1); to = mk_expand(eq + 1);
                        val = mk_var_value(vn);
                        if (strchr(from, '%')) mk_patsubst_list(out, from, to, val);
                        else {
                            /* .c=.o: a suffix of each word */
                            const char *p = val, *w;
                            size_t l, fl = strlen(from);
                            int first = 1;
                            while ((w = mk_next_word(&p, &l))) {
                                if (!first) mk_b_addc(out, ' ');
                                first = 0;
                                if (l >= fl && !memcmp(w + l - fl, from, fl)) { mk_b_addn(out, w, l - fl); mk_b_adds(out, to); }
                                else mk_b_addn(out, w, l);
                            }
                        }
                        free(vn); free(from); free(to); free(val); free(inner);
                        continue;
                    }
                }
                name = mk_expand(inner);
                {
                    struct mk_scope *w;
                    struct mk_var *v = mk_lookup(name, strlen(name), &w);
                    if (v) mk_var_value_into(out, v, w);
                    else if ((name[0] == '@' || name[0] == '<' || name[0] == '^' || name[0] == '+' || name[0] == '?' || name[0] == '*' || name[0] == '%' || name[0] == '|')
                             && (name[1] == 'D' || name[1] == 'F') && !name[2]) {
                        /* $(@D) $(@F) ... */
                        char base[2] = { name[0], 0 };
                        char *val = mk_var_value(base);
                        const char *p = val, *wd;
                        size_t l;
                        int first = 1;
                        while ((wd = mk_next_word(&p, &l))) {
                            const char *sl = NULL, *qq;
                            for (qq = wd; qq < wd + l; qq++) if (*qq == '/') sl = qq;
                            if (!first) mk_b_addc(out, ' ');
                            first = 0;
                            if (name[1] == 'D') { if (sl) mk_b_addn(out, wd, sl == wd ? 1 : (size_t)(sl - wd)); else mk_b_addc(out, '.'); }
                            else { if (sl) mk_b_addn(out, sl + 1, wd + l - sl - 1); else mk_b_addn(out, wd, l); }
                        }
                        free(val);
                    }
                }
                free(name); free(inner);
            }
            continue;
        }
        {   /* one character */
            struct mk_scope *w;
            struct mk_var *v = mk_lookup(s, 1, &w);
            if (v) mk_var_value_into(out, v, w);
            s++;
        }
    }
}

/* ---- targets and rules ---- */

struct mk_rline { char *text; const char *file; int line; };
struct mk_recipe { struct mk_rline *v; int n; const char *file; int line; };
struct mk_tvar { char *name, *value; int op, override_; };
struct mk_dep { struct mk_dep *next; struct mk_target *t; int order_only, rule; };
static int mk_cur_rule;   /* which rule line a prerequisite came from */
struct mk_target {
    struct mk_target *hnext;
    char *name;
    struct mk_dep *deps;
    struct mk_recipe *mk_recipe;
    struct mk_tvar *tvars; int ntvars;
    int phony, silent, ignore, precious, is_target, mentioned, double_colon;
    /* while making */
    int resolved, state, remade, exists, ran, failed_dep, implicit, recipe_rule, intermediate;
    struct mk_dep *alldeps;
    struct mk_recipe *use;
    char *stem;
    struct timespec mtime;
    struct mk_target *more;        /* the next :: rule of the same name */
};
enum { mk_S_NEW, mk_S_VISITING, mk_S_READY, mk_S_RUNNING, mk_S_DONE, mk_S_FAILED };
static struct mk_target *mk_ttab[1024];
static struct mk_target *mk_target_find(const char *name)
{
    struct mk_target *t;
    for (t = mk_ttab[mk_hash(name, strlen(name)) & 1023]; t; t = t->hnext) if (!strcmp(t->name, name)) return t;
    return NULL;
}
static struct mk_target *mk_target_get(const char *name)
{
    struct mk_target *t = mk_target_find(name);
    unsigned h;
    if (t) return t;
    t = mk_xmalloc(sizeof *t); memset(t, 0, sizeof *t);
    t->name = mk_xstrdup(name);
    h = mk_hash(name, strlen(name)) & 1023; t->hnext = mk_ttab[h]; mk_ttab[h] = t;
    return t;
}
/* the target a rule line is about: every :: rule after the first has one of its own, chained to the first */
static struct mk_target *mk_rule_target(const char *name, int dbl)
{
    struct mk_target *t = mk_target_get(name), *m;
    if (!dbl) return t;
    if (!t->double_colon) { t->double_colon = 1; return t; }
    m = mk_xmalloc(sizeof *m); memset(m, 0, sizeof *m);
    m->name = t->name; m->double_colon = 1;
    while (t->more) t = t->more;
    return t->more = m;
}
static void mk_add_dep(struct mk_target *t, struct mk_target *d, int oo)
{
    struct mk_dep **p, *n;
    for (p = &t->deps; *p; p = &(*p)->next) ;
    n = mk_xmalloc(sizeof *n); n->t = d; n->order_only = oo; n->next = NULL; n->rule = mk_cur_rule;
    *p = n;
    d->mentioned = 1;
}

struct mk_prule { char *mk_target; struct mk_words prereqs, orderonly; struct mk_recipe *mk_recipe; int builtin; };
static struct mk_prule *mk_prules;
static int mk_nprules;
static struct mk_words mk_suffixes;
static char *mk_default_goal;
static int mk_all_silent, mk_all_ignore, mk_not_parallel, mk_delete_on_error, mk_posix_mode;

static void mk_add_prule(const char *mk_target, struct mk_words *pre, struct mk_words *oo, struct mk_recipe *r, int builtin)
{
    int i;
    /* the same target and prerequisites: the newer one replaces it */
    for (i = 0; i < mk_nprules; i++) {
        struct mk_prule *p = &mk_prules[i];
        int k;
        if (strcmp(p->mk_target, mk_target) || p->prereqs.n != pre->n) continue;
        for (k = 0; k < pre->n; k++) if (strcmp(p->prereqs.v[k], pre->v[k])) break;
        if (k < pre->n) continue;
        if (!r) { memmove(mk_prules + i, mk_prules + i + 1, (mk_nprules - i - 1) * sizeof *mk_prules); mk_nprules--; return; }   /* no recipe: cancels it */
        p->mk_recipe = r; p->builtin = builtin;
        return;
    }
    if (!r) return;
    mk_prules = mk_xrealloc(mk_prules, (mk_nprules + 1) * sizeof *mk_prules);
    mk_prules[mk_nprules].mk_target = mk_xstrdup(mk_target);
    mk_prules[mk_nprules].prereqs = *pre; memset(pre, 0, sizeof *pre);
    mk_prules[mk_nprules].orderonly = *oo; memset(oo, 0, sizeof *oo);
    mk_prules[mk_nprules].mk_recipe = r;
    mk_prules[mk_nprules].builtin = builtin;
    mk_nprules++;
}

/* .POSIX: what POSIX says the defaults are, and sh -e for recipes */
static void mk_posix_defaults(void)
{
    static const char *const d[] = { "CC", "c99", "CFLAGS", "-O1", "FC", "fort77", "FFLAGS", "-O1", "SCCSFLAGS", "", "SCCSGETFLAGS", "-s", NULL };
    int i;
    for (i = 0; d[i]; i += 2) {
        struct mk_var *v = mk_vt_find(&mk_globals, d[i], strlen(d[i]));
        if (!v || v->origin == mk_O_DEFAULT) mk_set_var(&mk_globals, d[i], d[i + 1], mk_F_RECURSIVE, mk_O_DEFAULT);
    }
    {
        struct mk_var *v = mk_vt_find(&mk_globals, ".SHELLFLAGS", 11);
        if (!v || v->origin == mk_O_DEFAULT) mk_set_var(&mk_globals, ".SHELLFLAGS", "-ec", mk_F_RECURSIVE, mk_O_DEFAULT);
    }
}

/* ---- reading makefiles ---- */

struct mk_cond { int mk_active, done, else_seen; };
#define mk_MAXCOND 64
struct mk_reader {
    const char *file;
    const char *p, *end;
    int line;
    struct mk_cond cs[mk_MAXCOND]; int nc;
    struct mk_target **cur; int ncur;    /* the targets of the rule whose recipe follows */
    struct mk_recipe *cur_recipe;
    int cur_is_pattern; char **cur_patterns; int ncur_patterns;
    int mk_cur_rule;
};
static struct mk_words mk_makefile_list;
static void mk_read_file(const char *path, int must, int quiet_missing);

static int mk_active(struct mk_reader *r) { int i; for (i = 0; i < r->nc; i++) if (!r->cs[i].mk_active) return 0; return 1; }

/* a logical line: continuations joined. recipe lines keep their backslash-newlines for the shell */
static char *mk_next_line(struct mk_reader *r, int *start_line, int *is_recipe)
{
    struct mk_buf b = { 0 };
    int mk_recipe;
    if (r->p >= r->end) return NULL;
    *start_line = r->line;
    mk_recipe = *r->p == '\t';
    *is_recipe = mk_recipe;
    for (;;) {
        const char *e = memchr(r->p, '\n', r->end - r->p);
        size_t n;
        int bs = 0;
        if (!e) e = r->end;
        n = e - r->p;
        { const char *q = e; while (q > r->p && q[-1] == '\\') { bs++; q--; } }
        r->line++;
        if (bs % 2 == 1) {
            if (mk_recipe) { mk_b_addn(&b, r->p, n); mk_b_addc(&b, '\n'); }
            else {
                /* backslash-newline and the blanks around it become one space (in .POSIX, the blanks before it stay) */
                size_t k = n - 1;
                if (!mk_posix_mode) while (k > 0 && (r->p[k - 1] == ' ' || r->p[k - 1] == '\t')) k--;
                mk_b_addn(&b, r->p, k);
                mk_b_addc(&b, ' ');
            }
            r->p = e < r->end ? e + 1 : e;
            if (r->p >= r->end) break;
            if (mk_recipe) { if (*r->p == '\t') r->p++; }
            else while (r->p < r->end && (*r->p == ' ' || *r->p == '\t')) r->p++;
            continue;
        }
        mk_b_addn(&b, r->p, n);
        r->p = e < r->end ? e + 1 : e;
        break;
    }
    return mk_b_take(&b);
}
/* a # that is not \# ends the line, outside recipes */
static void mk_cut_comment(char *s)
{
    char *p, *w;
    for (p = s, w = s; *p; p++) {
        if (*p == '\\' && p[1] == '#') { *w++ = '#'; p++; continue; }
        if (*p == '#') break;
        *w++ = *p;
    }
    *w = 0;
}
static int mk_word_is(const char *s, const char *kw, const char **rest)
{
    size_t l = strlen(kw);
    if (strncmp(s, kw, l) || (s[l] && !mk_is_space((unsigned char)s[l]) && s[l] != '(')) return 0;
    if (rest) *rest = mk_skip_ws(s + l);
    return 1;
}

/* ifeq (a,b) ifeq "a" "b" ... */
static int mk_cond_eval(const char *kind, const char *args)
{
    if (!strcmp(kind, "ifdef") || !strcmp(kind, "ifndef")) {
        char *n = mk_expand(args), *s = mk_strip(n);
        struct mk_var *v = mk_lookup(s, strlen(s), NULL);
        int def = v && v->value[0];
        free(n); free(s);
        return !strcmp(kind, "ifdef") ? def : !def;
    }
    {
        char *a1, *a2, *e1, *e2;
        int eq;
        const char *p = args;
        if (*p == '(') {
            int depth = 0;
            const char *q, *comma = NULL, *end = NULL;
            for (q = p + 1; *q; q++) {
                if (*q == '(' || *q == '{') depth++;
                else if ((*q == ')' || *q == '}') && depth) depth--;
                else if (*q == ',' && !depth && !comma) comma = q;
                else if (*q == ')' && !depth) { end = q; break; }
            }
            if (!comma || !end) mk_fatal("invalid syntax in conditional");
            a1 = mk_xstrndup(p + 1, comma - p - 1);
            a2 = mk_xstrndup(comma + 1, end - comma - 1);
            { char *t = a1; size_t l = strlen(t); while (l && mk_is_space((unsigned char)t[l - 1])) t[--l] = 0; }
            { char *t = mk_strip(a2); free(a2); a2 = t; }
        } else if (*p == '"' || *p == '\'') {
            const char *q = strchr(p + 1, *p), *r2;
            if (!q) mk_fatal("invalid syntax in conditional");
            a1 = mk_xstrndup(p + 1, q - p - 1);
            r2 = mk_skip_ws(q + 1);
            if (*r2 != '"' && *r2 != '\'') mk_fatal("invalid syntax in conditional");
            q = strchr(r2 + 1, *r2);
            if (!q) mk_fatal("invalid syntax in conditional");
            a2 = mk_xstrndup(r2 + 1, q - r2 - 1);
        } else mk_fatal("invalid syntax in conditional");
        e1 = mk_expand(a1); e2 = mk_expand(a2);
        eq = !strcmp(e1, e2);
        free(a1); free(a2); free(e1); free(e2);
        return !strcmp(kind, "ifeq") ? eq : !eq;
    }
}

static int mk_find_op(const char *s, const char **opstart, int *op)
{
    /* the first : or = outside references; = may come after :: : + ? ! */
    const char *p;
    int depth = 0;
    for (p = s; *p; p++) {
        if (*p == '$' && (p[1] == '(' || p[1] == '{')) { depth++; p++; continue; }
        if (depth && (*p == '(' || *p == '{')) { depth++; continue; }
        if (depth && (*p == ')' || *p == '}')) { depth--; continue; }
        if (depth) continue;
        if (*p == '=') {
            if (p > s && (p[-1] == '+' || p[-1] == '?' || p[-1] == '!')) { *opstart = p - 1; *op = p[-1]; return 1; }
            *opstart = p; *op = '='; return 1;
        }
        if (*p == ':') {
            if (p[1] == '=') { *opstart = p; *op = ':'; return 1; }
            if (p[1] == ':' && p[2] == '=') { *opstart = p; *op = ':'; return 1; }
            if (p[1] == ':' && p[2] == ':' && p[3] == '=') { *opstart = p; *op = ':'; return 1; }
            *opstart = p; *op = 'r';   /* a rule */
            return 1;
        }
    }
    return 0;
}
static int mk_op_len(const char *opstart, int op)
{
    if (op == '=') return 1;
    if (op == ':') return opstart[1] == '=' ? 2 : opstart[2] == '=' ? 3 : 4;
    return 2;
}

/* NAME op value, in the globals (or a target's list) */
static void mk_assign(const char *name, int op, const char *value, int origin, int override_, int export_)
{
    struct mk_var *v = mk_vt_find(&mk_globals, name, strlen(name));
    if (v && !override_) {
        if (v->origin == mk_O_CMDLINE && origin == mk_O_FILE) return;
        if (v->origin == mk_O_OVERRIDE && origin != mk_O_OVERRIDE) return;
        if ((v->origin == mk_O_ENV_OVERRIDE || (v->origin == mk_O_ENV && mk_env_overrides)) && origin == mk_O_FILE) return;
    }
    if (override_) origin = mk_O_OVERRIDE;
    if (op == '?' && v) return;
    if (op == '+' && v) {
        struct mk_buf b = { 0 };
        mk_b_adds(&b, v->value);
        if (v->flavor == mk_F_SIMPLE) { char *e = mk_expand(value); if (*v->value && *e) mk_b_addc(&b, ' '); mk_b_adds(&b, e); free(e); }
        else { if (*v->value && *value) mk_b_addc(&b, ' '); mk_b_adds(&b, value); }
        free(v->value); v->value = mk_b_take(&b);
        if (origin > v->origin || v->origin == mk_O_DEFAULT) v->origin = origin;
        if (export_) v->exported = 1;
        return;
    }
    v = mk_vt_make(&mk_globals, name, strlen(name));
    v->file = mk_cur_file; v->line = mk_cur_line;
    free(v->value);
    if (op == ':') { v->value = mk_expand(value); v->flavor = mk_F_SIMPLE; }
    else if (op == '!') { int st; char *c = mk_expand(value); v->value = mk_shell_output(c, &st); free(c); v->flavor = mk_F_RECURSIVE; }
    else { v->value = mk_xstrdup(value); v->flavor = mk_F_RECURSIVE; }
    v->origin = origin;
    if (export_) v->exported = 1;
}

static struct mk_recipe *mk_recipe_new(const char *file, int line) { struct mk_recipe *r = mk_xmalloc(sizeof *r); memset(r, 0, sizeof *r); r->file = file; r->line = line; return r; }
static void mk_recipe_add(struct mk_recipe *r, const char *text, const char *file, int line)
{
    if (!r->n) r->line = line;
    r->v = mk_xrealloc(r->v, (r->n + 1) * sizeof *r->v);
    r->v[r->n].text = mk_xstrdup(text); r->v[r->n].file = file; r->v[r->n].line = line;
    r->n++;
}

static int mk_is_special(const char *n) { return n[0] == '.' && isupper((unsigned char)n[1]); }

/* targets : prerequisites [| order-only] [; recipe]   and   targets : VAR = value */
static void mk_rule_line(struct mk_reader *r, char *line, const char *colon, int line_no)
{
    char *tpart = mk_xstrndup(line, colon - line), *tx, *rest;
    const char *after = colon + 1, *semi;
    int dbl = 0, i;
    struct mk_words targets = { 0 };
    char *recipe_text = NULL;
    if (*after == ':') { dbl = 1; after++; }
    tx = mk_expand(tpart);
    mk_w_split(&targets, tx);
    free(tx); free(tpart);
    /* ; starts a recipe on the same line */
    {
        const char *p;
        int depth = 0;
        semi = NULL;
        for (p = after; *p; p++) {
            if (*p == '$' && (p[1] == '(' || p[1] == '{')) { depth++; p++; }
            else if (depth && (*p == ')' || *p == '}')) depth--;
            else if (!depth && *p == ';') { semi = p; break; }
        }
    }
    rest = semi ? mk_xstrndup(after, semi - after) : mk_xstrdup(after);
    if (semi) recipe_text = mk_xstrdup(semi + 1);
    r->ncur = 0; r->cur_recipe = NULL; r->cur_is_pattern = 0;
    mk_cur_rule++;
    if (!targets.n) {
        if (*mk_skip_ws(rest) || recipe_text) mk_fatal_at(r->file, line_no, "missing target pattern");
        free(rest); free(recipe_text);
        return;
    }
    {   /* a target-specific variable? */
        const char *ops;
        int op;
        char *rc = mk_xstrdup(rest);
        mk_cut_comment(rc);
        if (mk_find_op(rc, &ops, &op) && op != 'r' && !recipe_text) {
            char *nm = mk_xstrndup(rc, ops - rc), *val, *nmx, *nms;
            int ovr = 0;
            const char *vp = ops + mk_op_len(ops, op);
            nmx = mk_expand(nm);
            nms = mk_strip(nmx);
            if (mk_word_is(nms, "override", NULL)) { char *t = mk_strip(nms + 8); free(nms); nms = t; ovr = 1; }
            if (mk_word_is(nms, "export", NULL)) { char *t = mk_strip(nms + 6); free(nms); nms = t; }
            if (mk_word_is(nms, "private", NULL)) { char *t = mk_strip(nms + 7); free(nms); nms = t; }
            val = mk_xstrdup(mk_skip_ws(vp));
            { size_t l = strlen(val); while (l && mk_is_space((unsigned char)val[l - 1])) val[--l] = 0; }
            if (op == ':') { char *e = mk_expand(val); free(val); val = e; }
            for (i = 0; i < targets.n; i++) {
                if (strchr(targets.v[i], '%')) continue;   /* pattern-specific: not supported, ignored */
                struct mk_target *t = mk_target_get(targets.v[i]);
                t->tvars = mk_xrealloc(t->tvars, (t->ntvars + 1) * sizeof *t->tvars);
                t->tvars[t->ntvars].name = mk_xstrdup(nms);
                t->tvars[t->ntvars].value = mk_xstrdup(val);
                t->tvars[t->ntvars].op = op;
                t->tvars[t->ntvars].override_ = ovr;
                t->ntvars++;
            }
            free(nm); free(nmx); free(nms); free(val); free(rc); free(rest);
            mk_w_free(&targets);
            return;
        }
        free(rc);
    }
    mk_cut_comment(rest);
    {
        char *pre_x = NULL, *oo_x = NULL, *bar, *pat_part = NULL;
        struct mk_words pre = { 0 }, oo = { 0 };
        /* static pattern: targets : target-pattern : prereq-patterns */
        {
            const char *ops;
            int op;
            if (mk_find_op(rest, &ops, &op) && op == 'r') {
                pat_part = mk_xstrndup(rest, ops - rest);
                { char *t = mk_xstrdup(ops + 1); free(rest); rest = t; }
            }
        }
        bar = NULL;
        { char *p; int depth = 0; for (p = rest; *p; p++) { if (*p == '$' && (p[1] == '(' || p[1] == '{')) { depth++; p++; } else if (depth && (*p == ')' || *p == '}')) depth--; else if (!depth && *p == '|') { bar = p; break; } } }
        if (bar) { *bar = 0; oo_x = mk_expand(bar + 1); }
        pre_x = mk_expand(rest);
        mk_w_split(&pre, pre_x);
        if (oo_x) mk_w_split(&oo, oo_x);
        free(pre_x); free(oo_x);
        if (pat_part) {
            char *px = mk_expand(pat_part), *tp = mk_strip(px);
            free(px);
            r->cur = mk_xrealloc(r->cur, targets.n * sizeof *r->cur);
            r->ncur = 0;
            r->cur_recipe = mk_recipe_new(r->file, line_no);
            for (i = 0; i < targets.n; i++) {
                const char *stem;
                size_t sl;
                struct mk_target *t;
                int k;
                if (!mk_pmatch(tp, strlen(tp), targets.v[i], strlen(targets.v[i]), &stem, &sl)) {
                    mk_warn_at(r->file, line_no, "target '%s' doesn't match the target pattern", targets.v[i]);
                    continue;
                }
                t = mk_rule_target(targets.v[i], dbl);
                t->is_target = 1;
                for (k = 0; k < pre.n; k++) {
                    struct mk_buf bb = { 0 };
                    char *st = mk_xstrndup(stem, sl);
                    const char *pc = strchr(pre.v[k], '%');
                    if (pc) { mk_b_addn(&bb, pre.v[k], pc - pre.v[k]); mk_b_adds(&bb, st); mk_b_adds(&bb, pc + 1); } else mk_b_adds(&bb, pre.v[k]);
                    mk_add_dep(t, mk_target_get(mk_b_str(&bb)), 0);
                    free(bb.s); free(st);
                }
                for (k = 0; k < oo.n; k++) mk_add_dep(t, mk_target_get(oo.v[k]), 1);
                t->stem = mk_xstrndup(stem, sl);
                if (t->mk_recipe && t->mk_recipe->n) { mk_warn_at(r->file, line_no, "warning: overriding recipe for target '%s'", t->name); mk_warn_at(t->mk_recipe->file, t->mk_recipe->line, "warning: ignoring old recipe for target '%s'", t->name); }
                t->mk_recipe = r->cur_recipe;
                r->cur[r->ncur++] = t;
            }
            if (recipe_text) mk_recipe_add(r->cur_recipe, mk_skip_ws(recipe_text), r->file, line_no);
            free(tp); free(pat_part); free(rest); free(recipe_text);
            mk_w_free(&targets); mk_w_free(&pre); mk_w_free(&oo);
            return;
        }
        /* a pattern rule */
        if (strchr(targets.v[0], '%')) {
            struct mk_recipe *rc = mk_recipe_new(r->file, line_no);
            if (recipe_text) mk_recipe_add(rc, mk_skip_ws(recipe_text), r->file, line_no);
            r->cur_is_pattern = 1;
            r->cur_patterns = mk_xrealloc(r->cur_patterns, targets.n * sizeof *r->cur_patterns);
            r->ncur_patterns = 0;
            for (i = 0; i < targets.n; i++) {
                struct mk_words p2 = { 0 }, o2 = { 0 };
                int k;
                for (k = 0; k < pre.n; k++) mk_w_add(&p2, mk_xstrdup(pre.v[k]));
                for (k = 0; k < oo.n; k++) mk_w_add(&o2, mk_xstrdup(oo.v[k]));
                mk_add_prule(targets.v[i], &p2, &o2, rc, 0);
            }
            r->cur_recipe = rc;
            free(rest); free(recipe_text);
            mk_w_free(&targets); mk_w_free(&pre); mk_w_free(&oo);
            return;
        }
        r->cur = mk_xrealloc(r->cur, targets.n * sizeof *r->cur);
        r->ncur = 0;
        r->cur_recipe = mk_recipe_new(r->file, line_no);
        if (recipe_text) mk_recipe_add(r->cur_recipe, mk_skip_ws(recipe_text), r->file, line_no);
        for (i = 0; i < targets.n; i++) {
            struct mk_target *t = mk_rule_target(targets.v[i], dbl);
            int k;
            const char *n = t->name;
            if (!strcmp(n, ".PHONY")) { for (k = 0; k < pre.n; k++) mk_target_get(pre.v[k])->phony = 1; continue; }
            if (!strcmp(n, ".SILENT")) { if (!pre.n) mk_all_silent = 1; for (k = 0; k < pre.n; k++) mk_target_get(pre.v[k])->silent = 1; continue; }
            if (!strcmp(n, ".IGNORE")) { if (!pre.n) mk_all_ignore = 1; for (k = 0; k < pre.n; k++) mk_target_get(pre.v[k])->ignore = 1; continue; }
            if (!strcmp(n, ".PRECIOUS") || !strcmp(n, ".SECONDARY")) { for (k = 0; k < pre.n; k++) mk_target_get(pre.v[k])->precious = 1; continue; }
            if (!strcmp(n, ".SUFFIXES")) { if (!pre.n && !recipe_text) mk_w_free(&mk_suffixes); for (k = 0; k < pre.n; k++) mk_w_add(&mk_suffixes, mk_xstrdup(pre.v[k])); continue; }
            if (!strcmp(n, ".NOTPARALLEL")) { mk_not_parallel = 1; continue; }
            if (!strcmp(n, ".DELETE_ON_ERROR")) { mk_delete_on_error = 1; continue; }
            if (!strcmp(n, ".POSIX")) { mk_posix_mode = 1; mk_posix_defaults(); continue; }
            if (!strcmp(n, ".EXPORT_ALL_VARIABLES")) { mk_export_all = 1; continue; }
            if (!strcmp(n, ".INTERMEDIATE") || !strcmp(n, ".SECONDEXPANSION") || !strcmp(n, ".ONESHELL") || !strcmp(n, ".LOW_RESOLUTION_TIME") || !strcmp(n, ".NOTINTERMEDIATE")) continue;
            t->is_target = 1;
            for (k = 0; k < pre.n; k++) mk_add_dep(t, mk_target_get(pre.v[k]), 0);
            for (k = 0; k < oo.n; k++) mk_add_dep(t, mk_target_get(oo.v[k]), 1);
            if (!mk_default_goal && (!mk_is_special(n) || strchr(n, '/')) && n[0] != '.') mk_default_goal = mk_xstrdup(n);
            else if (!mk_default_goal && n[0] == '.' && strchr(n, '/')) mk_default_goal = mk_xstrdup(n);
            r->cur[r->ncur++] = t;
        }
        r->mk_cur_rule = mk_cur_rule;
        if (r->ncur == 0) r->cur_recipe = NULL;
        else if (recipe_text) {
            /* a recipe given here replaces an older one (with a warning) */
            for (i = 0; i < r->ncur; i++) {
                struct mk_target *t = r->cur[i];
                if (t->mk_recipe && t->mk_recipe->n && !t->double_colon) {
                    mk_warn_at(r->file, line_no, "warning: overriding recipe for target '%s'", t->name);
                    mk_warn_at(t->mk_recipe->file, t->mk_recipe->line, "warning: ignoring old recipe for target '%s'", t->name);
                }
                t->mk_recipe = r->cur_recipe;
                t->recipe_rule = mk_cur_rule;
            }
        }
        free(rest); free(recipe_text);
        mk_w_free(&targets); mk_w_free(&pre); mk_w_free(&oo);
    }
}

static void mk_read_text(struct mk_reader *r)
{
    char *line;
    int ln, mk_recipe;
    while ((line = mk_next_line(r, &ln, &mk_recipe))) {
        char *s;
        const char *rest;
        mk_cur_file = r->file; mk_cur_line = ln;
        /* a recipe line, after a rule */
        if (mk_recipe && (r->cur_recipe || r->ncur) && mk_active(r)) {
            if (r->cur_recipe) {
                mk_recipe_add(r->cur_recipe, line + 1, r->file, ln);
                if (!r->cur_is_pattern) {
                    int i;
                    for (i = 0; i < r->ncur; i++) if (r->cur[i]->mk_recipe != r->cur_recipe) {
                        if (r->cur[i]->mk_recipe && r->cur[i]->mk_recipe->n && !r->cur[i]->double_colon) {
                            mk_warn_at(r->file, ln, "warning: overriding recipe for target '%s'", r->cur[i]->name);
                            mk_warn_at(r->cur[i]->mk_recipe->file, r->cur[i]->mk_recipe->line, "warning: ignoring old recipe for target '%s'", r->cur[i]->name);
                        }
                        r->cur[i]->mk_recipe = r->cur_recipe;
                        r->cur[i]->recipe_rule = r->mk_cur_rule;
                    }
                }
            }
            free(line);
            continue;
        }
        if (mk_recipe && mk_active(r)) {
            /* a tab line outside a rule: blank or a comment is fine, anything else is an error */
            char *t = mk_xstrdup(line);
            mk_cut_comment(t);
            if (*mk_skip_ws(t)) { free(t); mk_fatal_at(r->file, ln, "recipe commences before first target"); }
            free(t); free(line);
            continue;
        }
        s = line;
        mk_cut_comment(s);
        rest = mk_skip_ws(s);
        if (!*rest) { free(line); continue; }
        /* conditionals, even where nothing is read */
        {
            const char *a;
            const char *kinds[] = { "ifeq", "ifneq", "ifdef", "ifndef" };
            int k, handled = 0;
            for (k = 0; k < 4; k++) if (mk_word_is(rest, kinds[k], &a)) {
                if (r->nc >= mk_MAXCOND) mk_fatal("too many nested conditionals");
                r->cs[r->nc].else_seen = 0;
                if (mk_active(r)) { int v = mk_cond_eval(kinds[k], a); r->cs[r->nc].mk_active = v; r->cs[r->nc].done = v; }
                else { r->cs[r->nc].mk_active = 0; r->cs[r->nc].done = 1; }
                r->nc++;
                handled = 1;
                break;
            }
            if (handled) { free(line); continue; }
            if (mk_word_is(rest, "else", &a)) {
                struct mk_cond *c;
                if (!r->nc) mk_fatal_at(r->file, ln, "extraneous 'else'");
                c = &r->cs[r->nc - 1];
                if (c->else_seen) mk_fatal_at(r->file, ln, "only one 'else' per conditional");
                if (!*a) { c->else_seen = 1; c->mk_active = !c->done; c->done = 1; }
                else {
                    /* else ifeq ... */
                    int outer;
                    for (k = 0; k < 4; k++) if (mk_word_is(a, kinds[k], &rest)) break;
                    if (k == 4) mk_fatal_at(r->file, ln, "extraneous text after 'else' directive");
                    r->nc--; outer = mk_active(r); r->nc++;
                    if (c->done || !outer) c->mk_active = 0;
                    else { c->mk_active = mk_cond_eval(kinds[k], rest); c->done = c->mk_active; }
                }
                free(line);
                continue;
            }
            if (mk_word_is(rest, "endif", NULL)) {
                if (!r->nc) mk_fatal_at(r->file, ln, "extraneous 'endif'");
                r->nc--;
                free(line);
                continue;
            }
        }
        if (!mk_active(r)) {
            /* a define in a branch not taken: skip to its endef */
            if (mk_word_is(rest, "define", NULL) || (mk_word_is(rest, "override", &rest) && mk_word_is(rest, "define", NULL))) {
                int depth = 1, l2, rc2;
                char *m;
                while (depth && (m = mk_next_line(r, &l2, &rc2))) {
                    const char *q = mk_skip_ws(m);
                    if (mk_word_is(q, "define", NULL)) depth++;
                    else if (mk_word_is(q, "endef", NULL)) depth--;
                    free(m);
                }
            }
            free(line);
            continue;
        }
        r->ncur = 0; r->cur_recipe = NULL; r->cur_is_pattern = 0;
        {
            const char *a;
            int override_ = 0, export_ = 0, unexport = 0;
            /* include */
            if (mk_word_is(rest, "include", &a) || mk_word_is(rest, "-include", &a) || mk_word_is(rest, "sinclude", &a)) {
                int must = rest[0] == 'i';
                char *files = mk_expand(a);
                struct mk_words w = { 0 };
                int i;
                mk_w_split(&w, files);
                for (i = 0; i < w.n; i++) {
                    glob_t g;
                    memset(&g, 0, sizeof g);
                    if (strpbrk(w.v[i], "*?[") && !glob(w.v[i], 0, NULL, &g)) {
                        size_t k;
                        for (k = 0; k < g.gl_pathc; k++) mk_read_file(g.gl_pathv[k], must, 0);
                    } else mk_read_file(w.v[i], must, !must);
                }
                mk_w_free(&w); free(files); free(line);
                mk_cur_file = r->file;
                continue;
            }
            if (mk_word_is(rest, "vpath", NULL)) { free(line); continue; }
            for (;;) {
                if (mk_word_is(rest, "override", &a)) { override_ = 1; rest = a; continue; }
                if (mk_word_is(rest, "export", &a)) { export_ = 1; rest = a; continue; }
                if (mk_word_is(rest, "unexport", &a)) { unexport = 1; rest = a; continue; }
                if (mk_word_is(rest, "private", &a)) { rest = a; continue; }
                break;
            }
            if (mk_word_is(rest, "undefine", &a)) {
                char *n = mk_expand(a), *nm = mk_strip(n);
                struct mk_var *v = mk_vt_find(&mk_globals, nm, strlen(nm));
                if (v && (override_ || v->origin != mk_O_CMDLINE)) { free(v->value); v->value = mk_xstrdup(""); v->origin = mk_O_FILE; }
                if (v) {   /* gone: unlink it */
                    struct mk_var **pp;
                    for (pp = &mk_globals.b[mk_hash(nm, strlen(nm)) & 255]; *pp; pp = &(*pp)->next) if (*pp == v) { *pp = v->next; break; }
                }
                free(n); free(nm); free(line);
                continue;
            }
            if (mk_word_is(rest, "define", &a)) {
                /* define NAME [op] ... endef */
                char *head = mk_xstrdup(a), *nm, *opp;
                int op = '=', depth = 1, l2, rc2;
                struct mk_buf val = { 0 };
                char *m;
                size_t hl = strlen(head);
                while (hl && mk_is_space((unsigned char)head[hl - 1])) head[--hl] = 0;
                if (hl >= 3 && !strcmp(head + hl - 3, "::=")) { op = ':'; head[hl - 3] = 0; }
                else if (hl >= 2 && head[hl - 1] == '=' && strchr(":+?!", head[hl - 2])) { op = head[hl - 2]; head[hl - 2] = 0; }
                else if (hl >= 1 && head[hl - 1] == '=') { op = '='; head[hl - 1] = 0; }
                opp = mk_expand(head); nm = mk_strip(opp); free(opp);
                while ((m = mk_next_line(r, &l2, &rc2))) {
                    const char *q = mk_skip_ws(m);
                    if (mk_word_is(q, "define", NULL)) depth++;
                    else if (mk_word_is(q, "endef", NULL) && !--depth) { free(m); break; }
                    if (val.n || val.s) mk_b_addc(&val, '\n');
                    mk_b_adds(&val, m);
                    free(m);
                }
                if (depth) mk_fatal_at(r->file, ln, "missing 'endef', unterminated 'define'");
                mk_assign(nm, op, mk_b_str(&val), mk_O_FILE, override_, export_);
                free(val.s); free(nm); free(head); free(line);
                continue;
            }
            {
                const char *ops;
                int op;
                if (mk_find_op(rest, &ops, &op)) {
                    if (op == 'r') {
                        if (export_ || unexport || override_) {
                            /* export A B: just names, no rule */
                        } else { mk_rule_line(r, (char *)rest, ops, ln); free(line); continue; }
                    } else {
                        char *nm = mk_xstrndup(rest, ops - rest), *nx, *ns, *val;
                        const char *vp = mk_skip_ws(ops + mk_op_len(ops, op));
                        nx = mk_expand(nm); ns = mk_strip(nx);
                        val = mk_xstrdup(vp);
                        if (!*ns) mk_fatal_at(r->file, ln, "empty variable name");
                        mk_assign(ns, op, val, mk_O_FILE, override_, export_);
                        if (unexport) { struct mk_var *v = mk_vt_find(&mk_globals, ns, strlen(ns)); if (v) v->exported = 0; }
                        free(nm); free(nx); free(ns); free(val); free(line);
                        continue;
                    }
                }
            }
            if (export_ || unexport) {
                char *n = mk_expand(rest);
                struct mk_words w = { 0 };
                int i;
                mk_w_split(&w, n);
                if (!w.n) mk_export_all = export_;
                for (i = 0; i < w.n; i++) { struct mk_var *v = mk_vt_make(&mk_globals, w.v[i], strlen(w.v[i])); v->exported = export_ ? 1 : 0; if (!mk_vt_find(&mk_globals, w.v[i], strlen(w.v[i]))) v->origin = mk_O_FILE; }
                mk_w_free(&w); free(n); free(line);
                continue;
            }
            {
                /* a line that is only a reference, like $(eval ...) or $(info ...) */
                char *e = mk_expand(rest), *es = mk_strip(e);
                if (*es) {
                    /* the expansion may have made a rule */
                    const char *ops;
                    int op;
                    if (mk_find_op(es, &ops, &op)) {
                        if (op == 'r') mk_rule_line(r, es, ops, ln);
                        else mk_assign(mk_strip(mk_xstrndup(es, ops - es)), op, mk_skip_ws(ops + mk_op_len(ops, op)), mk_O_FILE, 0, 0);
                    } else mk_fatal_at(r->file, ln, "missing separator");
                }
                free(e); free(es); free(line);
            }
        }
    }
    if (r->nc) mk_fatal_at(r->file, r->line, "missing 'endif'");
}

static void mk_read_buf(const char *file, const char *text, size_t len)
{
    struct mk_reader r;
    memset(&r, 0, sizeof r);
    r.file = file; r.p = text; r.end = text + len; r.line = 1;
    mk_read_text(&r);
}
static void mk_eval_text(const char *text, const char *file, int line)
{
    const char *sf = mk_cur_file;
    int sl = mk_cur_line;
    mk_read_buf(file ? file : "(eval)", text, strlen(text));
    mk_cur_file = sf; mk_cur_line = sl;
}
/* includes that were not there: make tries to make them, then reads everything again */
struct mk_missing { char *path, *file; int line, must; };
static struct mk_missing *mk_missing;
static int mk_nmissing;
static void mk_read_file(const char *path, int must, int quiet_missing)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    struct mk_buf b = { 0 };
    char tmp[8192];
    ssize_t n;
    char *name;
    (void)quiet_missing;
    if (fd < 0) {
        mk_missing = mk_xrealloc(mk_missing, (mk_nmissing + 1) * sizeof *mk_missing);
        mk_missing[mk_nmissing].path = mk_xstrdup(path);
        mk_missing[mk_nmissing].file = mk_xstrdup(mk_cur_file ? mk_cur_file : "");
        mk_missing[mk_nmissing].line = mk_cur_line;
        mk_missing[mk_nmissing].must = must;
        mk_nmissing++;
        return;
    }
    while ((n = read(fd, tmp, sizeof tmp)) > 0) mk_b_addn(&b, tmp, n);
    close(fd);
    name = mk_xstrdup(path);
    mk_w_add(&mk_makefile_list, mk_xstrdup(path));
    {
        struct mk_buf ml = { 0 };
        struct mk_var *v = mk_vt_find(&mk_globals, "MAKEFILE_LIST", 13);
        if (v && *v->value) { mk_b_adds(&ml, v->value); mk_b_addc(&ml, ' '); }
        mk_b_adds(&ml, path);
        mk_set_var(&mk_globals, "MAKEFILE_LIST", mk_b_str(&ml), mk_F_SIMPLE, mk_O_FILE);
        free(ml.s);
    }
    mk_read_buf(name, mk_b_str(&b), b.n);
    free(b.s);
}

/* ---- running ---- */

static int mk_jobs_max = 1, mk_jobs_running, mk_keep_going, mk_dry_run, mk_silent_flag, mk_ignore_flag, mk_always_make, mk_question, mk_touch_flag;
static int mk_stop_starting, mk_any_error, mk_print_dir, mk_no_builtin_rules, mk_no_builtin_vars, mk_restarts;
static char *mk_shell_path = "/bin/sh", *mk_shell_flags = "-c";
static char mk_start_dir[PATH_MAX], mk_made_dir[PATH_MAX];
static struct mk_words mk_cmdline_vars, mk_include_dirs;
static char **mk_initial_env;

static void mk_at_exit_dir(void)
{
    static int done;
    if (mk_print_dir && !done) { done = 1; fflush(stdout); printf("%s: Leaving directory '%s'\n", mk_pfx(), mk_made_dir); fflush(stdout); }
}

static int mk_ts_newer(struct timespec a, struct timespec b) { return a.tv_sec > b.tv_sec || (a.tv_sec == b.tv_sec && a.tv_nsec > b.tv_nsec); }
static void mk_restat(struct mk_target *t)
{
    struct stat st;
    if (stat(t->name, &st) == 0) { t->exists = 1; t->mtime.tv_sec = st.st_mtime; t->mtime.tv_nsec = st.st_mtime_nsec; }
    else { t->exists = 0; t->mtime.tv_sec = t->mtime.tv_nsec = 0; }
}

static int mk_valid_env_name(const char *s) { if (!*s || isdigit((unsigned char)*s)) return 0; for (; *s; s++) if (!(isalnum((unsigned char)*s) || *s == '_')) return 0; return 1; }
static char *mk_makeflags_value(void);
/* the environment of a command: what make got, with the variables it exports */
static char **mk_child_env(void)
{
    struct mk_words e = { 0 };
    char **ep;
    int i;
    for (ep = mk_initial_env; ep && *ep; ep++) {
        char *eq = strchr(*ep, '=');
        size_t l = eq ? (size_t)(eq - *ep) : strlen(*ep);
        struct mk_var *v = eq ? mk_vt_find(&mk_globals, *ep, l) : NULL;
        if (v) continue;   /* make has it: decided below */
        if (!strncmp(*ep, "MAKEFLAGS=", 10) || !strncmp(*ep, "MAKELEVEL=", 10)) continue;
        mk_w_add(&e, mk_xstrdup(*ep));
    }
    for (i = 0; i < 256; i++) {
        struct mk_var *v;
        for (v = mk_globals.b[i]; v; v = v->next) {
            int ex = v->exported;
            char *val;
            struct mk_buf b = { 0 };
            if (ex < 0) ex = v->origin == mk_O_ENV || v->origin == mk_O_ENV_OVERRIDE || v->origin == mk_O_CMDLINE || (mk_export_all && v->origin != mk_O_DEFAULT && v->origin != mk_O_AUTOMATIC);
            if (!ex || !mk_valid_env_name(v->name) || !strcmp(v->name, "MAKEFLAGS") || !strcmp(v->name, "MAKELEVEL")) continue;
            if (!strcmp(v->name, "SHELL") && v->origin != mk_O_ENV) continue;
            val = mk_var_value(v->name);
            mk_b_adds(&b, v->name); mk_b_addc(&b, '='); mk_b_adds(&b, val);
            mk_w_add(&e, mk_b_take(&b));
            free(val);
        }
    }
    {
        char lvl[32], *mf = mk_makeflags_value(), *s;
        sprintf(lvl, "MAKELEVEL=%d", mk_makelevel + 1);
        mk_w_add(&e, mk_xstrdup(lvl));
        s = mk_xmalloc(strlen(mf) + 11);
        sprintf(s, "MAKEFLAGS=%s", mf);
        mk_w_add(&e, s);
        free(mf);
    }
    if (!e.v) mk_w_add(&e, NULL), e.n = 0;
    return e.v;
}
static void mk_free_env(char **e) { int i; for (i = 0; e[i]; i++) free(e[i]); free(e); }

static char *mk_shell_output(const char *mk_cmd, int *status)
{
    int p[2], st;
    pid_t pid;
    struct mk_buf b = { 0 };
    char tmp[4096], **env;
    ssize_t n;
    *status = 127;
    if (pipe(p) < 0) return mk_xstrdup("");
    env = mk_child_env();
    fflush(stdout); fflush(stderr);
    pid = fork();
    if (pid == 0) {
        char *av[] = { mk_shell_path, "-c", (char *)mk_cmd, NULL };
        close(p[0]);
        if (p[1] != 1) { dup2(p[1], 1); close(p[1]); }
        execve(mk_shell_path, av, env);
        _exit(127);
    }
    close(p[1]);
    mk_free_env(env);
    while ((n = read(p[0], tmp, sizeof tmp)) > 0 || (n < 0 && errno == EINTR)) if (n > 0) mk_b_addn(&b, tmp, n);
    close(p[0]);
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) ;
    *status = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
    {
        char *s = mk_b_str(&b);
        size_t i, l = b.n;
        if (l && s[l - 1] == '\n') { l--; if (l && s[l - 1] == '\r') l--; }
        s[l] = 0;
        for (i = 0; i < l; i++) if (s[i] == '\n') s[i] = ' ';
        return s;
    }
}

/* ---- implicit rules ---- */

static int mk_ought_to_exist(const char *name)
{
    struct mk_target *t = mk_target_find(name);
    return mk_file_exists(name) || (t && (t->is_target || t->mentioned));
}
static char *mk_subst_stem(const char *pat, const char *stem, size_t sl)
{
    const char *pc = strchr(pat, '%');
    struct mk_buf b = { 0 };
    if (!pc) return mk_xstrdup(pat);
    mk_b_addn(&b, pat, pc - pat); mk_b_addn(&b, stem, sl); mk_b_adds(&b, pc + 1);
    return mk_b_take(&b);
}
static int mk_can_make(const char *name, int depth);
static struct mk_prule *mk_find_prule(const char *name, int depth, const char **stem, size_t *sl)
{
    int pass, i;
    for (pass = 0; pass < 2; pass++) {
        struct mk_prule *best = NULL;
        const char *bs = NULL;
        size_t bl = 0;
        for (i = 0; i < mk_nprules; i++) {
            struct mk_prule *p = &mk_prules[i];
            const char *s;
            size_t l;
            int k, ok = 1;
            if (!p->mk_recipe || !p->mk_recipe->n) continue;
            if (depth > 0 && !strcmp(p->mk_target, "%")) continue;   /* match-anything rules make no intermediates */
            if (!mk_pmatch(p->mk_target, strlen(p->mk_target), name, strlen(name), &s, &l)) continue;
            if (!l && strchr(p->mk_target, '%')) continue;
            for (k = 0; k < p->prereqs.n && ok; k++) {
                char *pn = mk_subst_stem(p->prereqs.v[k], s, l);
                if (!mk_ought_to_exist(pn)) ok = pass == 1 && depth < 3 && mk_can_make(pn, depth + 1);
                free(pn);
            }
            if (!ok) continue;
            if (!best || l < bl) { best = p; bs = s; bl = l; }
        }
        if (best) { *stem = bs; *sl = bl; return best; }
    }
    return NULL;
}
static int mk_can_make(const char *name, int depth)
{
    const char *s;
    size_t l;
    struct mk_target *t = mk_target_find(name);
    if (t && t->mk_recipe && t->mk_recipe->n) return 1;
    return mk_find_prule(name, depth, &s, &l) != NULL;
}

static struct mk_target *mk_default_target;
static void mk_resolve(struct mk_target *t)
{
    struct mk_dep **tail;
    struct mk_dep *d;
    if (t->resolved) return;
    t->resolved = 1;
    mk_restat(t);
    tail = &t->alldeps;
    {   /* the prerequisites of the rule that has the recipe come first */
        int pass;
        for (pass = 0; pass < 2; pass++)
            for (d = t->deps; d; d = d->next) {
                struct mk_dep *n;
                if ((d->rule == t->recipe_rule && t->recipe_rule) != (pass == 0)) continue;
                n = mk_xmalloc(sizeof *n); *n = *d; n->next = NULL; *tail = n; tail = &n->next;
            }
    }
    if (t->mk_recipe && t->mk_recipe->n) { t->use = t->mk_recipe; return; }
    if (!t->phony) {
        const char *s;
        size_t l;
        struct mk_prule *p = mk_find_prule(t->name, 0, &s, &l);
        if (p) {
            int k;
            struct mk_dep *imp = NULL, **it = &imp;
            t->use = p->mk_recipe;
            t->stem = mk_xstrndup(s, l);
            t->implicit = 1;
            /* the implicit prerequisites come first: $< is the first of them */
            for (k = 0; k < p->prereqs.n; k++) {
                char *pn = mk_subst_stem(p->prereqs.v[k], s, l);
                struct mk_dep *n = mk_xmalloc(sizeof *n);
                n->t = mk_target_get(pn); n->order_only = 0; n->next = NULL;
                if (!n->t->is_target && !n->t->mentioned && !mk_file_exists(pn) && !n->t->resolved) n->t->intermediate = 1;
                n->t->mentioned = 1;
                *it = n; it = &n->next;
                free(pn);
            }
            for (k = 0; k < p->orderonly.n; k++) {
                char *pn = mk_subst_stem(p->orderonly.v[k], s, l);
                struct mk_dep *n = mk_xmalloc(sizeof *n);
                n->t = mk_target_get(pn); n->order_only = 1; n->next = NULL;
                *it = n; it = &n->next;
                free(pn);
            }
            *it = t->alldeps;
            t->alldeps = imp;
            return;
        }
    }
    if (t->mk_recipe) t->use = t->mk_recipe;
    else if (mk_default_target && mk_default_target->mk_recipe && mk_default_target->mk_recipe->n && !t->is_target && !t->exists) t->use = mk_default_target->mk_recipe;
}

/* ---- jobs ---- */

struct mk_job { pid_t pid; struct mk_target *t; struct timespec before; int existed; };
static struct mk_job *mk_jobs;
static int mk_njobs;

struct mk_cmd { char *text; int silent, ignore, force; const char *file; int line; };

static void mk_set_auto(struct mk_vtab *t, const char *n, const char *v) { mk_set_var(t, n, v, mk_F_SIMPLE, mk_O_AUTOMATIC); }
static void mk_auto_vars(struct mk_target *t, struct mk_vtab *av)
{
    struct mk_buf all = { 0 }, plus = { 0 }, newer = { 0 }, oo = { 0 };
    struct mk_dep *d;
    const char *first = "";
    for (d = t->alldeps; d; d = d->next) {
        if (d->order_only) { if (oo.n) mk_b_addc(&oo, ' '); mk_b_adds(&oo, d->t->name); continue; }
        if (!*first) first = d->t->name;
        if (plus.n) mk_b_addc(&plus, ' ');
        mk_b_adds(&plus, d->t->name);
        {   /* $^ and $? without repeats */
            struct mk_dep *e;
            int seen = 0;
            for (e = t->alldeps; e != d; e = e->next) if (!e->order_only && e->t == d->t) seen = 1;
            if (seen) continue;
            if (all.n) mk_b_addc(&all, ' ');
            mk_b_adds(&all, d->t->name);
        }
        if (!t->exists || d->t->remade || mk_ts_newer(d->t->mtime, t->mtime)) { if (newer.n) mk_b_addc(&newer, ' '); mk_b_adds(&newer, d->t->name); }
    }
    mk_set_auto(av, "@", t->name);
    mk_set_auto(av, "<", first);
    mk_set_auto(av, "^", mk_b_str(&all));
    mk_set_auto(av, "+", mk_b_str(&plus));
    mk_set_auto(av, "?", mk_b_str(&newer));
    mk_set_auto(av, "|", mk_b_str(&oo));
    if (t->stem) mk_set_auto(av, "*", t->stem);
    else {
        /* an explicit rule: the name less a known suffix */
        const char *dot = strrchr(t->name, '.');
        int i, found = 0;
        if (dot) for (i = 0; i < mk_suffixes.n; i++) if (!strcmp(mk_suffixes.v[i], dot)) found = 1;
        if (found) { char *s = mk_xstrndup(t->name, dot - t->name); mk_set_auto(av, "*", s); free(s); }
        else mk_set_auto(av, "*", "");
    }
    free(all.s); free(plus.s); free(newer.s); free(oo.s);
}
/* the target-specific variables of t, in a table of their own */
static void mk_target_vars(struct mk_target *t, struct mk_vtab *tv)
{
    int i;
    for (i = 0; i < t->ntvars; i++) {
        struct mk_tvar *v = &t->tvars[i];
        struct mk_var *g = mk_vt_find(&mk_globals, v->name, strlen(v->name));
        struct mk_var *n;
        if (g && g->origin == mk_O_CMDLINE && !v->override_) continue;
        if (v->op == '?' && (g || mk_vt_find(tv, v->name, strlen(v->name)))) continue;
        if (v->op == '+') {
            struct mk_var *own = mk_vt_find(tv, v->name, strlen(v->name));
            if (own) {
                struct mk_buf b = { 0 };
                mk_b_adds(&b, own->value);
                if (*own->value && *v->value) mk_b_addc(&b, ' ');
                mk_b_adds(&b, v->value);
                free(own->value); own->value = mk_b_take(&b);
                continue;
            }
            n = mk_vt_make(tv, v->name, strlen(v->name));
            free(n->value); n->value = mk_xstrdup(v->value);
            n->flavor = g ? g->flavor : mk_F_RECURSIVE; n->origin = mk_O_FILE; n->append = 1;
            continue;
        }
        n = mk_vt_make(tv, v->name, strlen(v->name));
        free(n->value); n->value = mk_xstrdup(v->value);
        n->flavor = v->op == ':' ? mk_F_SIMPLE : mk_F_RECURSIVE; n->origin = mk_O_FILE; n->append = 0;
        if (v->op == '!') { int st; char *o = mk_shell_output(v->value, &st); free(n->value); n->value = o; }
    }
}

static const char *mk_sig_desc(int s)
{
    switch (s) {
    case SIGINT: return "Interrupt"; case SIGTERM: return "Terminated"; case SIGKILL: return "Killed"; case SIGSEGV: return "Segmentation fault";
    case SIGABRT: return "Aborted"; case SIGPIPE: return "Broken pipe"; case SIGHUP: return "Hangup"; case SIGBUS: return "Bus error"; case SIGFPE: return "Floating point exception";
    }
    return "Signal";
}

static void mk_start_job(struct mk_target *t)
{
    struct mk_vtab av, tv;
    struct mk_scope s1, s2;
    struct mk_cmd *cmds;
    int n = t->use->n, i, any_real = 0, nc = 0;
    char **env;
    pid_t pid;
    memset(&av, 0, sizeof av); memset(&tv, 0, sizeof tv);
    mk_auto_vars(t, &av);
    mk_target_vars(t, &tv);
    s2.up = NULL; s2.t = &tv;
    s1.up = &s2; s1.t = &av;
    mk_scope = &s1;
    cmds = NULL;
    for (i = 0; i < n; i++) {
        struct mk_rline *rl = &t->use->v[i];
        char *e, *p;
        int sil = 0, ign = 0, frc = 0;
        mk_cur_file = rl->file; mk_cur_line = rl->line;
        frc = strstr(rl->text, "$(MAKE)") || strstr(rl->text, "${MAKE}");
        e = mk_expand(rl->text);
        for (p = e;; p++) {
            if (*p == '@') sil = 1;
            else if (*p == '-') ign = 1;
            else if (*p == '+') frc = 1;
            else if (*p != ' ' && *p != '\t') break;
        }
        for (;;) {
            /* a newline not after a backslash starts another command */
            char *nl = p;
            while ((nl = strchr(nl, '\n')) && nl > p && nl[-1] == '\\') nl++;
            cmds = mk_xrealloc(cmds, (nc + 1) * sizeof *cmds);
            cmds[nc].text = nl ? mk_xstrndup(p, nl - p) : mk_xstrdup(p);
            cmds[nc].silent = sil || mk_silent_flag || mk_all_silent || t->silent;
            cmds[nc].ignore = ign || mk_ignore_flag || mk_all_ignore || t->ignore;
            cmds[nc].force = frc;
            cmds[nc].file = rl->file; cmds[nc].line = rl->line;
            nc++;
            if (!mk_dry_run || frc) any_real = 1;
            if (!nl) break;
            for (p = nl + 1;; p++) {
                if (*p == '@') sil = 1;
                else if (*p == '-') ign = 1;
                else if (*p == '+') frc = 1;
                else if (*p != ' ' && *p != '\t') break;
            }
        }
        free(e);
    }
    n = nc;
    env = mk_child_env();
    mk_scope = NULL;
    t->ran = 1;
    if (!any_real) {
        /* -n: only say them */
        for (i = 0; i < n; i++) if (*cmds[i].text) printf("%s\n", cmds[i].text);
        fflush(stdout);
        t->state = mk_S_DONE; t->remade = 1;
        for (i = 0; i < n; i++) free(cmds[i].text);
        free(cmds); mk_free_env(env);
        return;
    }
    fflush(stdout); fflush(stderr);
    pid = fork();
    if (pid < 0) mk_fatal_at(NULL, 0, "fork: %s", strerror(errno));
    if (pid == 0) {
        for (i = 0; i < n; i++) {
            int st;
            pid_t c;
            const char *txt = cmds[i].text;
            if (!*txt) continue;
            if (!cmds[i].silent || mk_dry_run) { printf("%s\n", txt); fflush(stdout); }
            if (mk_dry_run && !cmds[i].force) continue;
            c = fork();
            if (c == 0) {
                char *av2[] = { mk_shell_path, mk_shell_flags, (char *)txt, NULL };
                signal(SIGINT, SIG_DFL);
                execve(mk_shell_path, av2, env);
                fprintf(stderr, "%s: %s: %s\n", mk_pfx(), mk_shell_path, strerror(errno));
                _exit(127);
            }
            while (waitpid(c, &st, 0) < 0 && errno == EINTR) ;
            if (WIFEXITED(st) && WEXITSTATUS(st) == 0) continue;
            fflush(stdout);
            if (WIFSIGNALED(st)) {
                fprintf(stderr, "%s: *** [%s:%d: %s] %s\n", mk_pfx(), cmds[i].file, cmds[i].line, t->name, mk_sig_desc(WTERMSIG(st)));
                _exit(3);
            }
            if (cmds[i].ignore) { fprintf(stderr, "%s: [%s:%d: %s] Error %d (ignored)\n", mk_pfx(), cmds[i].file, cmds[i].line, t->name, WEXITSTATUS(st)); continue; }
            fprintf(stderr, "%s: *** [%s:%d: %s] Error %d\n", mk_pfx(), cmds[i].file, cmds[i].line, t->name, WEXITSTATUS(st));
            _exit(2);
        }
        fflush(stdout);
        _exit(0);
    }
    mk_jobs = mk_xrealloc(mk_jobs, (mk_njobs + 1) * sizeof *mk_jobs);
    mk_jobs[mk_njobs].pid = pid; mk_jobs[mk_njobs].t = t; mk_jobs[mk_njobs].before = t->mtime; mk_jobs[mk_njobs].existed = t->exists;
    mk_njobs++;
    mk_jobs_running++;
    t->state = mk_S_RUNNING;
    for (i = 0; i < n; i++) free(cmds[i].text);
    free(cmds); mk_free_env(env);
}

static void mk_job_done(int k, int st)
{
    struct mk_job j = mk_jobs[k];
    struct mk_target *t = j.t;
    mk_jobs[k] = mk_jobs[--mk_njobs];
    mk_jobs_running--;
    mk_restat(t);
    t->remade = 1;
    if (WIFEXITED(st) && WEXITSTATUS(st) == 0) { t->state = mk_S_DONE; return; }
    t->state = mk_S_FAILED;
    mk_any_error = 1;
    if ((mk_delete_on_error || (WIFEXITED(st) && WEXITSTATUS(st) == 3)) && !t->phony && !t->precious && t->exists && (!j.existed || mk_ts_newer(t->mtime, j.before))) {
        fprintf(stderr, "%s: *** Deleting file '%s'\n", mk_pfx(), t->name);
        unlink(t->name);
    }
    if (!mk_keep_going) {
        if (!mk_stop_starting && mk_jobs_running) fprintf(stderr, "%s: *** Waiting for unfinished jobs....\n", mk_pfx());
        mk_stop_starting = 1;
    }
}
static void mk_wait_one(void)
{
    int st, k;
    pid_t pid = waitpid(-1, &st, 0);
    if (pid < 0) return;
    for (k = 0; k < mk_njobs; k++) if (mk_jobs[k].pid == pid) { mk_job_done(k, st); return; }
}

/* ---- deciding ---- */

static int mk_consider(struct mk_target *t, struct mk_target *parent);
static int mk_consider_rule(struct mk_target *t, struct mk_target *parent)
{
    struct mk_dep *d;
    int pending = 0, failed = 0, need;
    if (t->state == mk_S_DONE || t->state == mk_S_FAILED || t->state == mk_S_RUNNING) return t->state;
    if (t->state == mk_S_VISITING) {
        if (parent && !parent->failed_dep) { fprintf(stderr, "%s: Circular %s <- %s dependency dropped.\n", mk_pfx(), parent->name, t->name); parent->failed_dep = 2; }
        return mk_S_DONE;
    }
    mk_resolve(t);
    if (!t->use && !t->is_target && !t->alldeps && !t->exists && !t->phony) {
        fflush(stdout);
        if (mk_keep_going) {
            if (parent) fprintf(stderr, "%s: *** No rule to make target '%s', needed by '%s'.\n", mk_pfx(), t->name, parent->name);
            else fprintf(stderr, "%s: *** No rule to make target '%s'.\n", mk_pfx(), t->name);
            mk_any_error = 1;
            t->state = mk_S_FAILED;
            return mk_S_FAILED;
        }
        while (mk_jobs_running) mk_wait_one();
        if (parent) mk_fatal_at(NULL, 0, "No rule to make target '%s', needed by '%s'", t->name, parent->name);
        mk_fatal_at(NULL, 0, "No rule to make target '%s'", t->name);
    }
    t->state = mk_S_VISITING;
    for (d = t->alldeps; d; d = d->next) {
        int s = mk_consider(d->t, t);
        if (s == mk_S_FAILED) { failed = 1; if (!mk_keep_going) break; }
        else if (s != mk_S_DONE) pending = 1;
        if (mk_stop_starting && !mk_keep_going) { pending = 1; }
    }
    t->state = mk_S_READY;
    if (failed) { t->state = mk_S_FAILED; return mk_S_FAILED; }
    if (pending) return mk_S_READY;
    need = mk_always_make || t->phony || !t->exists || (t->double_colon && !t->alldeps);
    for (d = t->alldeps; d && !need; d = d->next) {
        if (d->order_only) continue;
        if (d->t->remade && (!d->t->exists || mk_ts_newer(d->t->mtime, t->mtime) || !t->exists)) need = 1;
        else if (d->t->exists && mk_ts_newer(d->t->mtime, t->mtime)) need = 1;
        else if (!d->t->exists && d->t->remade) need = 1;
    }
    if (!need) { t->state = mk_S_DONE; return mk_S_DONE; }
    if (mk_question) { mk_any_error = 1; t->state = mk_S_DONE; t->remade = 1; return mk_S_DONE; }
    if (!t->use || !t->use->n) {   /* nothing to run: it counts as made, so what needs it is made too */
        t->state = mk_S_DONE;
        t->remade = 1;
        return mk_S_DONE;
    }
    if (mk_touch_flag && !t->phony) {
        int fd;
        printf("touch %s\n", t->name);
        fd = open(t->name, O_WRONLY | O_CREAT, 0666);
        if (fd >= 0) { utimensat(-1, t->name, NULL, 0); close(fd); }
        mk_restat(t); t->remade = 1; t->state = mk_S_DONE; t->ran = 1;
        return mk_S_DONE;
    }
    if (mk_stop_starting) return mk_S_READY;
    if (mk_jobs_running >= mk_jobs_max || (mk_not_parallel && mk_jobs_running)) return mk_S_READY;
    mk_start_job(t);
    return t->state;
}
/* t, and its other :: rules one after another */
static int mk_consider(struct mk_target *t, struct mk_target *parent)
{
    struct mk_target *m;
    int s = mk_consider_rule(t, parent);
    if (t->state == mk_S_VISITING) return s;
    for (m = t->more; m && s == mk_S_DONE; m = m->more) {
        int had = m->remade;
        m->phony = t->phony; m->silent = t->silent; m->ignore = t->ignore; m->precious = t->precious;
        m->tvars = t->tvars; m->ntvars = t->ntvars;
        s = mk_consider_rule(m, parent);
        if (m->state == mk_S_VISITING) return s;
        if (m->ran) t->ran = 1;
        if (m->remade && (!had || !t->remade)) { t->remade = 1; mk_restat(t); }
    }
    return s;
}
static int mk_ran_under(struct mk_target *t, int depth)
{
    struct mk_dep *d;
    if (t->ran) return 1;
    if (depth > 200) return 0;
    for (d = t->alldeps; d; d = d->next) if (mk_ran_under(d->t, depth + 1)) return 1;
    return t->more ? mk_ran_under(t->more, depth) : 0;
}

/* make the goals; quiet: no "up to date" talk (for included makefiles) */
static void mk_make_goals(struct mk_words *goals, int quiet)
{
    int i, *told = mk_xmalloc((goals->n + 1) * sizeof *told);
    memset(told, 0, (goals->n + 1) * sizeof *told);
    for (;;) {
        int all = 1;
        for (i = 0; i < goals->n; i++) {
            struct mk_target *g = mk_target_get(goals->v[i]);
            int s = mk_consider(g, NULL);
            if (s == mk_S_DONE || s == mk_S_FAILED) {
                if (!told[i] && !quiet) {
                    told[i] = 1;
                    if (s == mk_S_DONE && !mk_ran_under(g, 0) && !mk_question) {
                        if (g->use && g->use->n && !g->phony) printf("%s: '%s' is up to date.\n", mk_pfx(), g->name);
                        else printf("%s: Nothing to be done for '%s'.\n", mk_pfx(), g->name);
                        fflush(stdout);
                    }
                    if (s == mk_S_FAILED && mk_keep_going) { fflush(stdout); fprintf(stderr, "%s: Target '%s' not remade because of errors.\n", mk_pfx(), g->name); }
                }
                continue;
            }
            all = 0;
            if (mk_stop_starting && !mk_keep_going) break;
        }
        if (all && !mk_jobs_running) break;
        if (!mk_jobs_running) break;
        mk_wait_one();
    }
    while (mk_jobs_running) mk_wait_one();
    free(told);
    {   /* intermediate files made on the way go again */
        struct mk_buf rm = { 0 };
        int i2;
        for (i2 = 0; i2 < 1024; i2++) {
            struct mk_target *t;
            for (t = mk_ttab[i2]; t; t = t->hnext)
                if (t->intermediate && t->remade && t->exists && !t->precious && !mk_dry_run) {
                    if (rm.n) mk_b_addc(&rm, ' ');
                    mk_b_adds(&rm, t->name);
                    unlink(t->name);
                }
        }
        if (rm.n && !mk_silent_flag) { printf("rm %s\n", rm.s); fflush(stdout); }
        free(rm.s);
    }
}

/* ---- built in ---- */

static void mk_builtin_vars(void)
{
    static const char *const v[] = {
        "CC", "cc", "CXX", "c++", "CPP", "$(CC) -E", "AR", "ar", "ARFLAGS", "-rv", "AS", "as", "RM", "rm -f", "LEX", "lex", "YACC", "yacc",
        "LD", "ld", "OUTPUT_OPTION", "-o $@", "COMPILE.c", "$(CC) $(CFLAGS) $(CPPFLAGS) $(TARGET_ARCH) -c",
        "LINK.c", "$(CC) $(CFLAGS) $(CPPFLAGS) $(LDFLAGS) $(TARGET_ARCH)", "LINK.o", "$(CC) $(LDFLAGS) $(TARGET_ARCH)",
        "COMPILE.cc", "$(CXX) $(CXXFLAGS) $(CPPFLAGS) $(TARGET_ARCH) -c", "LINK.cc", "$(CXX) $(CXXFLAGS) $(CPPFLAGS) $(LDFLAGS) $(TARGET_ARCH)",
        "COMPILE.cpp", "$(COMPILE.cc)", "LINK.cpp", "$(LINK.cc)", "COMPILE.s", "$(AS) $(ASFLAGS) $(TARGET_MACH)",
        "COMPILE.S", "$(CC) $(ASFLAGS) $(CPPFLAGS) $(TARGET_MACH) -c", "PREPROCESS.S", "$(CC) -E $(CPPFLAGS)",
        "LINK.s", "$(CC) $(ASFLAGS) $(LDFLAGS) $(TARGET_MACH)", "LINK.S", "$(CC) $(ASFLAGS) $(CPPFLAGS) $(LDFLAGS) $(TARGET_MACH)",
        "YACC.y", "$(YACC) $(YFLAGS)", "LEX.l", "$(LEX) $(LFLAGS) -t", NULL };
    int i;
    for (i = 0; v[i]; i += 2) mk_set_var(&mk_globals, v[i], v[i + 1], mk_F_RECURSIVE, mk_O_DEFAULT);
}
static void mk_builtin_rules(void)
{
    static const char *const r[] = {
        "%.o", "%.c", "$(COMPILE.c) $(OUTPUT_OPTION) $<",
        "%.o", "%.cc", "$(COMPILE.cc) $(OUTPUT_OPTION) $<",
        "%.o", "%.cpp", "$(COMPILE.cpp) $(OUTPUT_OPTION) $<",
        "%.o", "%.C", "$(COMPILE.cc) $(OUTPUT_OPTION) $<",
        "%.o", "%.s", "$(COMPILE.s) -o $@ $<",
        "%.o", "%.S", "$(COMPILE.S) -o $@ $<",
        "%", "%.o", "$(LINK.o) $^ $(LOADLIBES) $(LDLIBS) -o $@",
        "%", "%.c", "$(LINK.c) $^ $(LOADLIBES) $(LDLIBS) -o $@",
        "%", "%.cc", "$(LINK.cc) $^ $(LOADLIBES) $(LDLIBS) -o $@",
        "%", "%.cpp", "$(LINK.cpp) $^ $(LOADLIBES) $(LDLIBS) -o $@",
        "%", "%.sh", "cat $< >$@\n\tchmod a+x $@",
        "%.c", "%.y", "$(YACC.y) $<\n\tmv -f y.tab.c $@",
        "%.c", "%.l", "@$(RM) $@\n\t$(LEX.l) $< > $@",
        NULL };
    int i;
    for (i = 0; r[i]; i += 3) {
        struct mk_words pre = { 0 }, oo = { 0 };
        struct mk_recipe *rc = mk_recipe_new("(built-in)", 0);
        const char *s = r[i + 2], *nl;
        while ((nl = strstr(s, "\n\t"))) { char *l = mk_xstrndup(s, nl - s); mk_recipe_add(rc, l, "(built-in)", 0); free(l); s = nl + 2; }
        mk_recipe_add(rc, s, "(built-in)", 0);
        mk_w_add(&pre, mk_xstrdup(r[i + 1]));
        /* a rule of the makefile for the same pattern wins */
        {
            int k, have = 0;
            for (k = 0; k < mk_nprules; k++) if (!strcmp(mk_prules[k].mk_target, r[i]) && mk_prules[k].prereqs.n == 1 && !strcmp(mk_prules[k].prereqs.v[0], r[i + 1])) have = 1;
            if (have) { mk_w_free(&pre); continue; }
        }
        mk_prules = mk_xrealloc(mk_prules, (mk_nprules + 1) * sizeof *mk_prules);
        mk_prules[mk_nprules].mk_target = mk_xstrdup(r[i]);
        mk_prules[mk_nprules].prereqs = pre;
        mk_prules[mk_nprules].orderonly = oo;
        mk_prules[mk_nprules].mk_recipe = rc;
        mk_prules[mk_nprules].builtin = 1;
        mk_nprules++;
    }
}
static const char *const default_suffixes = ".out .a .ln .o .c .cc .C .cpp .p .f .F .m .r .y .l .ym .yl .s .S .mod .sym .def .h .info .dvi .tex .texinfo .texi .txinfo .w .ch .web .sh .elc .el";

/* .c.o: becomes %.o: %.c, .c: becomes %: %.c */
static void mk_convert_suffix_rules(void)
{
    int i;
    for (i = 0; i < 1024; i++) {
        struct mk_target *t;
        for (t = mk_ttab[i]; t; t = t->hnext) {
            int a, b;
            if (!t->is_target || t->name[0] != '.' || t->deps) continue;
            for (a = 0; a < mk_suffixes.n; a++) {
                size_t la = strlen(mk_suffixes.v[a]);
                if (strncmp(t->name, mk_suffixes.v[a], la)) continue;
                if (!t->name[la]) {
                    struct mk_words pre = { 0 }, oo = { 0 };
                    char *p = mk_xmalloc(la + 2);
                    sprintf(p, "%%%s", mk_suffixes.v[a]);
                    mk_w_add(&pre, p);
                    mk_add_prule("%", &pre, &oo, t->mk_recipe ? t->mk_recipe : mk_recipe_new("", 0), 0);
                    t->is_target = 0;
                    break;
                }
                for (b = 0; b < mk_suffixes.n; b++) {
                    if (strcmp(t->name + la, mk_suffixes.v[b])) continue;
                    {
                        struct mk_words pre = { 0 }, oo = { 0 };
                        char *tp = mk_xmalloc(strlen(mk_suffixes.v[b]) + 2), *pp = mk_xmalloc(la + 2);
                        sprintf(tp, "%%%s", mk_suffixes.v[b]);
                        sprintf(pp, "%%%s", mk_suffixes.v[a]);
                        mk_w_add(&pre, pp);
                        mk_add_prule(tp, &pre, &oo, t->mk_recipe ? t->mk_recipe : mk_recipe_new("", 0), 0);
                        free(tp);
                        t->is_target = 0;
                    }
                    break;
                }
                if (!t->is_target) break;
            }
        }
    }
}

/* ---- MAKEFLAGS ---- */

static char *mk_makeflags_value(void)
{
    struct mk_buf b = { 0 };
    int i;
    if (mk_keep_going) mk_b_addc(&b, 'k');
    if (mk_silent_flag) mk_b_addc(&b, 's');
    if (mk_dry_run) mk_b_addc(&b, 'n');
    if (mk_ignore_flag) mk_b_addc(&b, 'i');
    if (mk_always_make) mk_b_addc(&b, 'B');
    if (mk_env_overrides) mk_b_addc(&b, 'e');
    if (mk_no_builtin_rules) mk_b_addc(&b, 'r');
    if (mk_no_builtin_vars) mk_b_addc(&b, 'R');
    if (mk_question) mk_b_addc(&b, 'q');
    if (mk_touch_flag) mk_b_addc(&b, 't');
    if (mk_cmdline_vars.n) {
        mk_b_adds(&b, b.n ? " -- " : " -- ");
        for (i = 0; i < mk_cmdline_vars.n; i++) {
            const char *s;
            if (i) mk_b_addc(&b, ' ');
            for (s = mk_cmdline_vars.v[i]; *s; s++) { if (*s == ' ' || *s == '\\') mk_b_addc(&b, '\\'); mk_b_addc(&b, *s); }
        }
    }
    return mk_b_take(&b);
}

static int mk_flag_letter(int c)
{
    switch (c) {
    case 'k': mk_keep_going = 1; return 1; case 'S': mk_keep_going = 0; return 1; case 's': mk_silent_flag = 1; return 1;
    case 'n': mk_dry_run = 1; return 1; case 'i': mk_ignore_flag = 1; return 1; case 'B': mk_always_make = 1; return 1;
    case 'e': mk_env_overrides = 1; return 1; case 'r': mk_no_builtin_rules = 1; return 1; case 'R': mk_no_builtin_vars = 1; mk_no_builtin_rules = 1; return 1;
    case 'q': mk_question = 1; return 1; case 't': mk_touch_flag = 1; return 1; case 'w': mk_print_dir = 1; return 1;
    }
    return 0;
}
static void mk_cmdline_assign(const char *a)
{
    const char *ops;
    int op;
    char *n, *ns;
    if (!mk_find_op(a, &ops, &op) || op == 'r') return;
    n = mk_xstrndup(a, ops - a); ns = mk_strip(n);
    {
        struct mk_var *v = mk_vt_find(&mk_globals, ns, strlen(ns));
        const char *val = ops + mk_op_len(ops, op);
        if (v && v->origin == mk_O_CMDLINE) { free(v->value); v->value = mk_xstrdup(""); v->origin = mk_O_DEFAULT; }
        mk_assign(ns, op == 'r' ? '=' : op, val, mk_O_CMDLINE, 0, 1);
        v = mk_vt_find(&mk_globals, ns, strlen(ns));
        if (v) { v->origin = mk_O_CMDLINE; v->exported = -1; }
    }
    free(n); free(ns);
}
/* MAKEFLAGS from a make above: letters, options, then -- VAR=value */
static void mk_read_makeflags(const char *mf, struct mk_words *vars)
{
    struct mk_words w = { 0 };
    const char *p = mf;
    int i, after = 0, first = 1;
    /* split at spaces not escaped */
    while (*p) {
        struct mk_buf b = { 0 };
        while (*p == ' ') p++;
        if (!*p) break;
        while (*p && *p != ' ') { if (*p == '\\' && p[1]) p++; mk_b_addc(&b, *p++); }
        mk_w_add(&w, mk_b_take(&b));
    }
    for (i = 0; i < w.n; i++) {
        const char *a = w.v[i];
        if (after) { mk_w_add(vars, mk_xstrdup(a)); continue; }
        if (!strcmp(a, "--")) { after = 1; continue; }
        if (strchr(a, '=') && a[0] != '-') { mk_w_add(vars, mk_xstrdup(a)); continue; }
        if (a[0] == '-' && a[1] == '-') { if (!strcmp(a, "--no-print-directory")) mk_print_dir = -1; continue; }
        if (a[0] == '-') { const char *c; for (c = a + 1; *c; c++) { if (*c == 'j' || *c == 'l') break; mk_flag_letter(*c); } continue; }
        if (first) { const char *c; for (c = a; *c; c++) mk_flag_letter(*c); }
        first = 0;
    }
    mk_w_free(&w);
}

static __attribute__((noreturn)) void mk_usage(int st)
{
    fprintf(st ? stderr : stdout, "Usage: %s [options] [target] ...\n"
        "  -B, --always-make          make every target\n"
        "  -C DIR, --directory=DIR    change to DIR first\n"
        "  -e, --environment-overrides\n"
        "  -f FILE, --file=FILE       read FILE as the makefile\n"
        "  -i, --ignore-errors        -I DIR  look for included makefiles in DIR\n"
        "  -j [N], --jobs[=N]         N jobs at once; no N, no limit\n"
        "  -k, --keep-going           go on with what does not depend on what failed\n"
        "  -n, --just-print, --dry-run    print the recipes, run nothing\n"
        "  -q, --question             -r, --no-builtin-rules   -R, --no-builtin-variables\n"
        "  -s, --silent, --quiet      -t, --touch   -w, --print-directory   --no-print-directory\n"
        "  -v, --version\n", mk_prog);
    exit(st);
}

static int t_make(int argc, char **argv)
{
    struct mk_words files = { 0 }, goals = { 0 }, dirs = { 0 }, mfvars = { 0 };
    const char *mf;
    char *s;
    int i, no_print = 0;
    mk_initial_env = environ;
    {
        const char *b = strrchr(argv[0], '/');
        mk_prog = b ? b + 1 : argv[0];
    }
    if ((s = getenv("MAKELEVEL"))) mk_makelevel = atoi(s);
    if ((s = getenv("MAKE_RESTARTS"))) mk_restarts = atoi(s);
    if (!getcwd(mk_start_dir, sizeof mk_start_dir)) strcpy(mk_start_dir, ".");
    if ((mf = getenv("MAKEFLAGS"))) mk_read_makeflags(mf, &mfvars);
    if (mk_print_dir < 0) { no_print = 1; mk_print_dir = 0; }
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] == '-' && a[1] == '-') {
            const char *eq = strchr(a, '=');
            size_t l = eq ? (size_t)(eq - a) : strlen(a);
            const char *val = eq ? eq + 1 : NULL;
#define mk_LONG(n) (l == strlen(n) && !strncmp(a, n, l))
            if (!a[2]) { for (i++; i < argc; i++) { if (strchr(argv[i], '=')) mk_w_add(&mk_cmdline_vars, mk_xstrdup(argv[i])); else mk_w_add(&goals, mk_xstrdup(argv[i])); } break; }
            if (mk_LONG("--file") || mk_LONG("--makefile")) { if (!val && i + 1 < argc) val = argv[++i]; if (!val) mk_usage(2); mk_w_add(&files, mk_xstrdup(val)); }
            else if (mk_LONG("--directory")) { if (!val && i + 1 < argc) val = argv[++i]; if (!val) mk_usage(2); mk_w_add(&dirs, mk_xstrdup(val)); }
            else if (mk_LONG("--jobs")) { if (!val && i + 1 < argc && isdigit((unsigned char)argv[i + 1][0])) val = argv[++i]; mk_jobs_max = val ? atoi(val) : 9999; if (mk_jobs_max < 1) mk_jobs_max = 1; }
            else if (mk_LONG("--keep-going")) mk_keep_going = 1;
            else if (mk_LONG("--silent") || mk_LONG("--quiet")) mk_silent_flag = 1;
            else if (mk_LONG("--just-print") || mk_LONG("--dry-run") || mk_LONG("--recon")) mk_dry_run = 1;
            else if (mk_LONG("--always-make")) mk_always_make = 1;
            else if (mk_LONG("--ignore-errors")) mk_ignore_flag = 1;
            else if (mk_LONG("--environment-overrides")) mk_env_overrides = 1;
            else if (mk_LONG("--no-builtin-rules")) mk_no_builtin_rules = 1;
            else if (mk_LONG("--no-builtin-variables")) mk_no_builtin_vars = mk_no_builtin_rules = 1;
            else if (mk_LONG("--question")) mk_question = 1;
            else if (mk_LONG("--touch")) mk_touch_flag = 1;
            else if (mk_LONG("--print-directory")) mk_print_dir = 1;
            else if (mk_LONG("--no-print-directory")) no_print = 1;
            else if (mk_LONG("--include-dir")) { if (!val && i + 1 < argc) val = argv[++i]; if (val) mk_w_add(&mk_include_dirs, mk_xstrdup(val)); }
            else if (mk_LONG("--version")) { printf("GNU Make 4.4.1 compatible: %s (rifle) %s\n", mk_prog, VERSION); return 0; }
            else if (mk_LONG("--help")) mk_usage(0);
            else if (mk_LONG("--warn-undefined-variables") || mk_LONG("--no-keep-going") || mk_LONG("--stop") || mk_LONG("--output-sync") || mk_LONG("--load-average") || mk_LONG("--max-load")) ;
            else { fprintf(stderr, "%s: unrecognized option '%s'\n", mk_prog, a); mk_usage(2); }
#undef mk_LONG
            continue;
        }
        if (a[0] == '-' && a[1]) {
            const char *c;
            for (c = a + 1; *c; c++) {
                if (*c == 'f' || *c == 'C' || *c == 'I' || *c == 'o' || *c == 'W') {
                    const char *val = c[1] ? c + 1 : (i + 1 < argc ? argv[++i] : NULL);
                    if (!val) { fprintf(stderr, "%s: option requires an argument -- '%c'\n", mk_prog, *c); mk_usage(2); }
                    if (*c == 'f') mk_w_add(&files, mk_xstrdup(val));
                    else if (*c == 'C') mk_w_add(&dirs, mk_xstrdup(val));
                    else if (*c == 'I') mk_w_add(&mk_include_dirs, mk_xstrdup(val));
                    break;
                }
                if (*c == 'j') {
                    if (isdigit((unsigned char)c[1])) { mk_jobs_max = atoi(c + 1); break; }
                    if (!c[1] && i + 1 < argc && isdigit((unsigned char)argv[i + 1][0])) { mk_jobs_max = atoi(argv[++i]); break; }
                    mk_jobs_max = 9999;
                    continue;
                }
                if (*c == 'l') { if (!c[1] && i + 1 < argc && isdigit((unsigned char)argv[i + 1][0])) i++; break; }
                if (*c == 'v') { printf("GNU Make 4.4.1 compatible: %s (rifle) %s\n", mk_prog, VERSION); return 0; }
                if (*c == 'h') mk_usage(0);
                if (*c == 'O' || *c == 'd' || *c == 'p') continue;
                if (!mk_flag_letter(*c)) { fprintf(stderr, "%s: invalid option -- '%c'\n", mk_prog, *c); mk_usage(2); }
            }
            continue;
        }
        if (strchr(a, '=') && (isalpha((unsigned char)a[0]) || a[0] == '_' || a[0] == '.' || a[0] == '$')) { mk_w_add(&mk_cmdline_vars, mk_xstrdup(a)); continue; }
        mk_w_add(&goals, mk_xstrdup(a));
    }
    if (mk_jobs_max < 1) mk_jobs_max = 1;
    for (i = 0; i < dirs.n; i++) if (chdir(dirs.v[i]) < 0) { fprintf(stderr, "%s: *** %s: %s.  Stop.\n", mk_prog, dirs.v[i], strerror(errno)); return 2; }
    if ((dirs.n || mk_makelevel > 0) && !no_print && !mk_silent_flag) mk_print_dir = 1;
    if (no_print) mk_print_dir = 0;
    if (!getcwd(mk_made_dir, sizeof mk_made_dir)) strcpy(mk_made_dir, ".");
    if (mk_print_dir) { printf("%s: Entering directory '%s'\n", mk_pfx(), mk_made_dir); fflush(stdout); }

    /* the variables: built in, the environment, the command line */
    if (!mk_no_builtin_vars) mk_builtin_vars();
    {
        char **ep;
        for (ep = environ; ep && *ep; ep++) {
            char *eq = strchr(*ep, '=');
            if (!eq || eq == *ep) continue;
            if (!strncmp(*ep, "SHELL=", 6) || !strncmp(*ep, "MAKEFLAGS=", 10) || !strncmp(*ep, "MAKELEVEL=", 10) || !strncmp(*ep, "MAKE_RESTARTS=", 14)) continue;
            {
                char *n = mk_xstrndup(*ep, eq - *ep);
                mk_set_var(&mk_globals, n, eq + 1, mk_F_RECURSIVE, mk_env_overrides ? mk_O_ENV_OVERRIDE : mk_O_ENV);
                free(n);
            }
        }
    }
    mk_set_var(&mk_globals, "MAKE", argv[0], mk_F_RECURSIVE, mk_O_DEFAULT);
    mk_set_var(&mk_globals, "MAKE_COMMAND", argv[0], mk_F_RECURSIVE, mk_O_DEFAULT);
    mk_set_var(&mk_globals, "MAKE_VERSION", "4.4.1", mk_F_SIMPLE, mk_O_DEFAULT);
    mk_set_var(&mk_globals, "CURDIR", mk_made_dir, mk_F_SIMPLE, mk_O_FILE);
    mk_set_var(&mk_globals, "SHELL", "/bin/sh", mk_F_RECURSIVE, mk_O_DEFAULT);
    mk_set_var(&mk_globals, ".SHELLFLAGS", "-c", mk_F_RECURSIVE, mk_O_DEFAULT);
    mk_set_var(&mk_globals, ".DEFAULT_GOAL", "", mk_F_RECURSIVE, mk_O_FILE);
    { char lvl[16]; sprintf(lvl, "%d", mk_makelevel); mk_set_var(&mk_globals, "MAKELEVEL", lvl, mk_F_SIMPLE, mk_O_ENV); }
    {
        struct mk_buf b = { 0 };
        mk_join_words(&b, &goals);
        mk_set_var(&mk_globals, "MAKECMDGOALS", mk_b_str(&b), mk_F_SIMPLE, mk_O_DEFAULT);
        free(b.s);
    }
    mk_w_split(&mk_suffixes, default_suffixes);
    for (i = 0; i < mfvars.n; i++) {
        int k, dup = 0;
        for (k = 0; k < mk_cmdline_vars.n; k++) { size_t l = strcspn(mfvars.v[i], ":+?!="); if (!strncmp(mk_cmdline_vars.v[k], mfvars.v[i], l) && strchr(":+?!=", mk_cmdline_vars.v[k][l])) dup = 1; }
        if (!dup) { struct mk_words t = mk_cmdline_vars; (void)t; }
        if (!dup) { mk_w_add(&mk_cmdline_vars, mk_xstrdup(mfvars.v[i])); }
    }
    for (i = 0; i < mk_cmdline_vars.n; i++) mk_cmdline_assign(mk_cmdline_vars.v[i]);
    {
        char *mfv = mk_makeflags_value();
        mk_set_var(&mk_globals, "MAKEFLAGS", mfv, mk_F_RECURSIVE, mk_O_FILE);
        free(mfv);
    }

    /* the makefiles */
    if (files.n) {
        for (i = 0; i < files.n; i++) {
            const char *f = files.v[i];
            if (!strcmp(f, "-")) {
                struct mk_buf b = { 0 };
                char tmp[4096];
                ssize_t n;
                while ((n = read(0, tmp, sizeof tmp)) > 0) mk_b_addn(&b, tmp, n);
                mk_read_buf("-", mk_b_str(&b), b.n);
                continue;
            }
            if (!mk_file_exists(f)) {
                fprintf(stderr, "%s: %s: %s\n", mk_prog, f, strerror(ENOENT));
                mk_cur_file = NULL;
                mk_fatal_at(NULL, 0, "No rule to make target '%s'", f);
            }
            mk_read_file(f, 1, 0);
        }
    } else {
        static const char *const names[] = { "GNUmakefile", "makefile", "Makefile", NULL };
        for (i = 0; names[i]; i++) if (mk_file_exists(names[i])) { mk_read_file(names[i], 1, 0); break; }
        if (!names[i] && !goals.n) { fflush(stdout); fprintf(stderr, "%s: *** No targets specified and no makefile found.  Stop.\n", mk_pfx()); mk_at_exit_dir(); return 2; }
    }
    mk_cur_file = NULL; mk_cur_line = 0;
    {
        struct mk_var *v = mk_vt_find(&mk_globals, "SHELL", 5);
        if (v && v->origin == mk_O_FILE) { char *sh = mk_var_value("SHELL"); mk_shell_path = sh; }
    }
    {
        char *f = mk_var_value(".SHELLFLAGS"), *fs = mk_strip(f);
        if (*fs) mk_shell_flags = fs; else free(fs);
        free(f);
    }
    mk_convert_suffix_rules();
    if (!mk_no_builtin_rules) mk_builtin_rules();
    mk_default_target = mk_target_find(".DEFAULT");

    /* missing included makefiles: make them if there is a way, then start again */
    if (mk_nmissing) {
        struct mk_words inc = { 0 };
        int k;
        for (k = 0; k < mk_nmissing; k++) {
            /* -I directories and the usual ones are searched first */
            int found = 0, d;
            const char *std[] = { "/usr/local/include", "/usr/include", NULL };
            if (mk_missing[k].path[0] != '/') {
                for (d = 0; d < mk_include_dirs.n && !found; d++) {
                    char p[PATH_MAX];
                    snprintf(p, sizeof p, "%s/%s", mk_include_dirs.v[d], mk_missing[k].path);
                    if (mk_file_exists(p)) { mk_read_file(p, 1, 0); found = 1; }
                }
                for (d = 0; std[d] && !found && mk_missing[k].must; d++) {
                    char p[PATH_MAX];
                    snprintf(p, sizeof p, "%s/%s", std[d], mk_missing[k].path);
                    if (mk_file_exists(p)) { mk_read_file(p, 1, 0); found = 1; }
                }
            }
            if (found) continue;
            if (mk_can_make(mk_missing[k].path, 0)) mk_w_add(&inc, mk_xstrdup(mk_missing[k].path));
            else if (mk_missing[k].must) {
                fflush(stdout);
                fprintf(stderr, "%s:%d: %s: %s\n", mk_missing[k].file, mk_missing[k].line, mk_missing[k].path, strerror(ENOENT));
                mk_fatal_at(NULL, 0, "No rule to make target '%s'", mk_missing[k].path);
            }
        }
        if (inc.n && mk_restarts < 10) {
            mk_make_goals(&inc, 1);
            if (mk_any_error) { mk_at_exit_dir(); return 2; }
            {
                char n[16];
                sprintf(n, "%d", mk_restarts + 1);
                setenv("MAKE_RESTARTS", n, 1);
                if (mk_print_dir) { char lv[16]; sprintf(lv, "%d", mk_makelevel); setenv("MAKELEVEL", lv, 1); }
                if (chdir(mk_start_dir) < 0) return 2;
                fflush(stdout);
                {
                    char self[PATH_MAX];
                    ssize_t l = selfexe(self, sizeof self);
                    if (l > 0) { self[l] = 0; execv(self, argv); }
                }
                fprintf(stderr, "%s: cannot restart: %s\n", mk_prog, strerror(errno));
                return 2;
            }
        }
    }

    if (!goals.n) {
        char *dg = mk_var_value(".DEFAULT_GOAL");
        char *dgs = mk_strip(dg);
        if (*dgs) mk_w_split(&goals, dgs);
        else if (mk_default_goal) mk_w_add(&goals, mk_xstrdup(mk_default_goal));
        free(dg); free(dgs);
        if (!goals.n) { fflush(stdout); fprintf(stderr, "%s: *** No targets.  Stop.\n", mk_pfx()); mk_at_exit_dir(); return 2; }
    }
    signal(SIGPIPE, SIG_DFL);
    mk_make_goals(&goals, 0);
    mk_at_exit_dir();
    if (mk_question && mk_any_error) return 1;
    return mk_any_error ? 2 : 0;
}

/* ==== doas ==== */
/* doas: run a command as another user, as OpenBSD's doas does, on c.h. setuid root, so it is kept small and
 * on its own, not in rifle. the rules are in /etc/doas.conf and the .conf files in /etc/doas.d (doas.conf(5)); the passwords
 * are checked against /etc/shadow here: yescrypt, SHA-512 and SHA-256 crypt, bcrypt. */

#ifndef da_DOAS_CONF
#define da_DOAS_CONF "/etc/doas.conf"
#endif
#ifndef da_DOAS_CONFD
#define da_DOAS_CONFD "/etc/doas.d"
#endif
#ifndef da_DOAS_SHADOW
#ifdef __FreeBSD__
#define da_DOAS_SHADOW "/etc/master.passwd"
#else
#define da_DOAS_SHADOW "/etc/shadow"
#endif
#endif
#ifndef da_DOAS_TSDIR
#define da_DOAS_TSDIR "/run/doas"
#endif
#ifndef da_DOAS_LOG
#define da_DOAS_LOG "/dev/log"
#endif
#define da_DOAS_PERSIST_SECS 300
#define da_DOAS_SAFEPATH "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin"

/* ---- password hashes: $y$ yescrypt, $6$ and $5$ SHA-crypt, $2b$ bcrypt ---- */

typedef unsigned int da_u32;
typedef unsigned long long da_u64;

static void da_wipe(void *p, size_t n) { volatile unsigned char *v = p; while (n--) *v++ = 0; }

/* SHA-256 */
struct da_sha256 { da_u32 h[8]; da_u64 len; unsigned char buf[64]; size_t n; };
static const da_u32 da_k256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
    0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
    0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
    0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
#define da_ROR32(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
static void da_sha256_block(struct da_sha256 *c, const unsigned char *p)
{
    da_u32 w[64], a, b, cc, d, e, f, g, h, t1, t2;
    int i;
    for (i = 0; i < 16; i++) w[i] = (da_u32)p[4 * i] << 24 | (da_u32)p[4 * i + 1] << 16 | (da_u32)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (; i < 64; i++) {
        da_u32 s0 = da_ROR32(w[i - 15], 7) ^ da_ROR32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        da_u32 s1 = da_ROR32(w[i - 2], 17) ^ da_ROR32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = c->h[0]; b = c->h[1]; cc = c->h[2]; d = c->h[3]; e = c->h[4]; f = c->h[5]; g = c->h[6]; h = c->h[7];
    for (i = 0; i < 64; i++) {
        t1 = h + (da_ROR32(e, 6) ^ da_ROR32(e, 11) ^ da_ROR32(e, 25)) + ((e & f) ^ (~e & g)) + da_k256[i] + w[i];
        t2 = (da_ROR32(a, 2) ^ da_ROR32(a, 13) ^ da_ROR32(a, 22)) + ((a & b) ^ (a & cc) ^ (b & cc));
        h = g; g = f; f = e; e = d + t1; d = cc; cc = b; b = a; a = t1 + t2;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d; c->h[4] += e; c->h[5] += f; c->h[6] += g; c->h[7] += h;
}
static void da_sha256_init(struct da_sha256 *c)
{
    static const da_u32 iv[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    memcpy(c->h, iv, sizeof iv); c->len = 0; c->n = 0;
}
static void da_sha256_update(struct da_sha256 *c, const void *data, size_t n)
{
    const unsigned char *p = data;
    c->len += n;
    while (n) {
        size_t k = 64 - c->n < n ? 64 - c->n : n;
        memcpy(c->buf + c->n, p, k); c->n += k; p += k; n -= k;
        if (c->n == 64) { da_sha256_block(c, c->buf); c->n = 0; }
    }
}
static void da_sha256_final(struct da_sha256 *c, unsigned char out[32])
{
    da_u64 bits = c->len * 8;
    unsigned char pad = 0x80, z = 0, lb[8];
    int i;
    da_sha256_update(c, &pad, 1);
    while (c->n != 56) da_sha256_update(c, &z, 1);
    for (i = 0; i < 8; i++) lb[i] = (unsigned char)(bits >> (56 - 8 * i));
    da_sha256_update(c, lb, 8);
    for (i = 0; i < 8; i++) { out[4 * i] = c->h[i] >> 24; out[4 * i + 1] = c->h[i] >> 16; out[4 * i + 2] = c->h[i] >> 8; out[4 * i + 3] = c->h[i]; }
    da_wipe(c, sizeof *c);
}
static void da_sha256_buf(const void *in, size_t n, unsigned char out[32]) { struct da_sha256 c; da_sha256_init(&c); da_sha256_update(&c, in, n); da_sha256_final(&c, out); }

/* SHA-512 */
struct da_sha512 { da_u64 h[8]; da_u64 len; unsigned char buf[128]; size_t n; };
static const da_u64 da_k512[80] = {
    0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL, 0xe9b5dba58189dbbcULL, 0x3956c25bf348b538ULL,
    0x59f111f1b605d019ULL, 0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL, 0xd807aa98a3030242ULL, 0x12835b0145706fbeULL,
    0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL, 0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL,
    0xc19bf174cf692694ULL, 0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL, 0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL,
    0x2de92c6f592b0275ULL, 0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL, 0x983e5152ee66dfabULL,
    0xa831c66d2db43210ULL, 0xb00327c898fb213fULL, 0xbf597fc7beef0ee4ULL, 0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL,
    0x06ca6351e003826fULL, 0x142929670a0e6e70ULL, 0x27b70a8546d22ffcULL, 0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL,
    0x53380d139d95b3dfULL, 0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL, 0x92722c851482353bULL,
    0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL, 0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL, 0xd192e819d6ef5218ULL,
    0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL, 0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL,
    0x2748774cdf8eeb99ULL, 0x34b0bcb5e19b48a8ULL, 0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL, 0x5b9cca4f7763e373ULL,
    0x682e6ff3d6b2b8a3ULL, 0x748f82ee5defb2fcULL, 0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL, 0xc67178f2e372532bULL, 0xca273eceea26619cULL,
    0xd186b8c721c0c207ULL, 0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL, 0x06f067aa72176fbaULL, 0x0a637dc5a2c898a6ULL,
    0x113f9804bef90daeULL, 0x1b710b35131c471bULL, 0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL,
    0x431d67c49c100d4cULL, 0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL, 0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL };
#define da_ROR64(x, n) (((x) >> (n)) | ((x) << (64 - (n))))
static void da_sha512_block(struct da_sha512 *c, const unsigned char *p)
{
    da_u64 w[80], a, b, cc, d, e, f, g, h, t1, t2;
    int i, j;
    for (i = 0; i < 16; i++) { w[i] = 0; for (j = 0; j < 8; j++) w[i] = w[i] << 8 | p[8 * i + j]; }
    for (; i < 80; i++) {
        da_u64 s0 = da_ROR64(w[i - 15], 1) ^ da_ROR64(w[i - 15], 8) ^ (w[i - 15] >> 7);
        da_u64 s1 = da_ROR64(w[i - 2], 19) ^ da_ROR64(w[i - 2], 61) ^ (w[i - 2] >> 6);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = c->h[0]; b = c->h[1]; cc = c->h[2]; d = c->h[3]; e = c->h[4]; f = c->h[5]; g = c->h[6]; h = c->h[7];
    for (i = 0; i < 80; i++) {
        t1 = h + (da_ROR64(e, 14) ^ da_ROR64(e, 18) ^ da_ROR64(e, 41)) + ((e & f) ^ (~e & g)) + da_k512[i] + w[i];
        t2 = (da_ROR64(a, 28) ^ da_ROR64(a, 34) ^ da_ROR64(a, 39)) + ((a & b) ^ (a & cc) ^ (b & cc));
        h = g; g = f; f = e; e = d + t1; d = cc; cc = b; b = a; a = t1 + t2;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d; c->h[4] += e; c->h[5] += f; c->h[6] += g; c->h[7] += h;
}
static void da_sha512_init(struct da_sha512 *c)
{
    static const da_u64 iv[8] = { 0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
        0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL, 0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL };
    memcpy(c->h, iv, sizeof iv); c->len = 0; c->n = 0;
}
static void da_sha512_update(struct da_sha512 *c, const void *data, size_t n)
{
    const unsigned char *p = data;
    c->len += n;
    while (n) {
        size_t k = 128 - c->n < n ? 128 - c->n : n;
        memcpy(c->buf + c->n, p, k); c->n += k; p += k; n -= k;
        if (c->n == 128) { da_sha512_block(c, c->buf); c->n = 0; }
    }
}
static void da_sha512_final(struct da_sha512 *c, unsigned char out[64])
{
    da_u64 bits = c->len * 8;
    unsigned char pad = 0x80, z = 0, lb[16] = { 0 };
    int i, j;
    da_sha512_update(c, &pad, 1);
    while (c->n != 112) da_sha512_update(c, &z, 1);
    for (i = 0; i < 8; i++) lb[8 + i] = (unsigned char)(bits >> (56 - 8 * i));
    da_sha512_update(c, lb, 16);
    for (i = 0; i < 8; i++) for (j = 0; j < 8; j++) out[8 * i + j] = (unsigned char)(c->h[i] >> (56 - 8 * j));
    da_wipe(c, sizeof *c);
}

/* HMAC-SHA256 and PBKDF2-HMAC-SHA256 */
static void da_hmac256(const void *key, size_t kl, const void *msg, size_t ml, unsigned char out[32])
{
    unsigned char k[64], ipad[64], opad[64], ih[32];
    struct da_sha256 c;
    int i;
    memset(k, 0, 64);
    if (kl > 64) da_sha256_buf(key, kl, k); else memcpy(k, key, kl);
    for (i = 0; i < 64; i++) { ipad[i] = k[i] ^ 0x36; opad[i] = k[i] ^ 0x5c; }
    da_sha256_init(&c); da_sha256_update(&c, ipad, 64); da_sha256_update(&c, msg, ml); da_sha256_final(&c, ih);
    da_sha256_init(&c); da_sha256_update(&c, opad, 64); da_sha256_update(&c, ih, 32); da_sha256_final(&c, out);
    da_wipe(k, 64); da_wipe(ipad, 64); da_wipe(opad, 64); da_wipe(ih, 32);
}
static void da_pbkdf2_256(const void *pw, size_t pl, const void *salt, size_t sl, da_u64 iter, unsigned char *out, size_t ol)
{
    unsigned char k[64], ipad[64], opad[64], u[32], t[32];
    struct da_sha256 ci, co, c;
    da_u32 blk;
    size_t i, n;
    da_u64 it;
    memset(k, 0, 64);
    if (pl > 64) da_sha256_buf(pw, pl, k); else memcpy(k, pw, pl);
    for (i = 0; i < 64; i++) { ipad[i] = k[i] ^ 0x36; opad[i] = k[i] ^ 0x5c; }
    da_sha256_init(&ci); da_sha256_update(&ci, ipad, 64);
    da_sha256_init(&co); da_sha256_update(&co, opad, 64);
    for (blk = 1; ol; blk++) {
        unsigned char be[4] = { blk >> 24, blk >> 16, blk >> 8, blk };
        c = ci; da_sha256_update(&c, salt, sl); da_sha256_update(&c, be, 4); da_sha256_final(&c, u);
        c = co; da_sha256_update(&c, u, 32); da_sha256_final(&c, u);
        memcpy(t, u, 32);
        for (it = 1; it < iter; it++) {
            c = ci; da_sha256_update(&c, u, 32); da_sha256_final(&c, u);
            c = co; da_sha256_update(&c, u, 32); da_sha256_final(&c, u);
            for (i = 0; i < 32; i++) t[i] ^= u[i];
        }
        n = ol < 32 ? ol : 32;
        memcpy(out, t, n); out += n; ol -= n;
    }
    da_wipe(k, 64); da_wipe(ipad, 64); da_wipe(opad, 64); da_wipe(u, 32); da_wipe(t, 32); da_wipe(&ci, sizeof ci); da_wipe(&co, sizeof co);
}

static const char da_itoa64[] = "./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
static int da_atoi64(int c)
{
    const char *p = c ? strchr(da_itoa64, c) : NULL;
    return p ? (int)(p - da_itoa64) : 64;
}

/* SHA-crypt, $5$ and $6$ (Drepper) */
static void da_b64_24(char **p, unsigned b2, unsigned b1, unsigned b0, int n)
{
    da_u32 w = (b2 << 16) | (b1 << 8) | b0;
    while (n-- > 0) { *(*p)++ = da_itoa64[w & 63]; w >>= 6; }
}
static char *da_sha_crypt(const char *key, const char *setting, char *out, size_t outsz)
{
    int is512 = setting[1] == '6', hl = is512 ? 64 : 32, i;
    const char *s = setting + 3, *salt;
    unsigned long rounds = 5000;
    int custom = 0;
    size_t kl = strlen(key), sl, cnt;
    unsigned char A[64], B[64], DP[64], DS[64], *P, *S;
    char *o;
    union { struct da_sha256 a; struct da_sha512 b; } c;
#define da_H_INIT() (is512 ? da_sha512_init(&c.b) : da_sha256_init(&c.a))
#define da_H_UP(p, n) (is512 ? da_sha512_update(&c.b, p, n) : da_sha256_update(&c.a, p, n))
#define da_H_FIN(o) (is512 ? da_sha512_final(&c.b, o) : da_sha256_final(&c.a, o))
    if (!strncmp(s, "rounds=", 7)) {
        char *e;
        unsigned long r = strtoul(s + 7, &e, 10);
        if (*e != '$' || e == s + 7) return NULL;
        rounds = r < 1000 ? 1000 : r > 999999999 ? 999999999 : r;
        custom = 1;
        s = e + 1;
    }
    salt = s;
    for (sl = 0; sl < 16 && salt[sl] && salt[sl] != '$'; sl++) ;
    da_H_INIT(); da_H_UP(key, kl); da_H_UP(salt, sl); da_H_UP(key, kl); da_H_FIN(B);
    da_H_INIT(); da_H_UP(key, kl); da_H_UP(salt, sl);
    for (cnt = kl; cnt > (size_t)hl; cnt -= hl) da_H_UP(B, hl);
    da_H_UP(B, cnt);
    for (cnt = kl; cnt; cnt >>= 1) { if (cnt & 1) da_H_UP(B, hl); else da_H_UP(key, kl); }
    da_H_FIN(A);
    da_H_INIT(); for (cnt = 0; cnt < kl; cnt++) da_H_UP(key, kl); da_H_FIN(DP);
    P = malloc(kl + 1);
    for (cnt = 0; cnt + hl <= kl; cnt += hl) memcpy(P + cnt, DP, hl);
    memcpy(P + cnt, DP, kl - cnt);
    da_H_INIT(); for (cnt = 0; cnt < 16u + A[0]; cnt++) da_H_UP(salt, sl); da_H_FIN(DS);
    S = malloc(sl + 1);
    memcpy(S, DS, sl);
    for (cnt = 0; cnt < rounds; cnt++) {
        da_H_INIT();
        if (cnt & 1) da_H_UP(P, kl); else da_H_UP(A, hl);
        if (cnt % 3) da_H_UP(S, sl);
        if (cnt % 7) da_H_UP(P, kl);
        if (cnt & 1) da_H_UP(A, hl); else da_H_UP(P, kl);
        da_H_FIN(A);
    }
    if (outsz < 140) { free(P); free(S); return NULL; }
    o = out + sprintf(out, "$%c$", setting[1]);
    if (custom) o += sprintf(o, "rounds=%lu$", rounds);
    memcpy(o, salt, sl); o += sl; *o++ = '$';
    if (is512) {
        for (i = 0; i < 21; i++) {
            int a = i, b = i + 21, d = i + 42;
            if (i % 3 == 0) da_b64_24(&o, A[a], A[b], A[d], 4);
            else if (i % 3 == 1) da_b64_24(&o, A[b], A[d], A[a], 4);
            else da_b64_24(&o, A[d], A[a], A[b], 4);
        }
        da_b64_24(&o, 0, 0, A[63], 2);
    } else {
        for (i = 0; i < 10; i++) {
            int a = i, b = i + 10, d = i + 20;
            if (i % 3 == 0) da_b64_24(&o, A[a], A[b], A[d], 4);
            else if (i % 3 == 1) da_b64_24(&o, A[d], A[a], A[b], 4);
            else da_b64_24(&o, A[b], A[d], A[a], 4);
        }
        da_b64_24(&o, 0, A[31], A[30], 3);
    }
    *o = 0;
    da_wipe(A, 64); da_wipe(B, 64); da_wipe(DP, 64); da_wipe(DS, 64); da_wipe(P, kl); da_wipe(S, sl); da_wipe(&c, sizeof c);
    free(P); free(S);
    return out;
#undef da_H_INIT
#undef da_H_UP
#undef da_H_FIN
}

/* yescrypt, as libxcrypt makes $y$ hashes: the reference algorithm, pwxform with 12 KiB S-boxes */
#define da_PWXsimple 2
#define da_PWXgather 4
#define da_PWXrounds 6
#define da_Swidth 8
#define da_PWXbytes (da_PWXgather * da_PWXsimple * 8)
#define da_PWXwords (da_PWXbytes / 4)
#define da_Sbytes (3 * (1 << da_Swidth) * da_PWXsimple * 8)
#define da_Swords (da_Sbytes / 4)
#define da_Smask (((1 << da_Swidth) - 1) * da_PWXsimple * 8)
#define da_YESCRYPT_RW 0x002
#define da_YESCRYPT_ROUNDS_6 0x004
#define da_YESCRYPT_GATHER_4 0x010
#define da_YESCRYPT_SIMPLE_2 0x020
#define da_YESCRYPT_SBOX_12K 0x080
#define da_YESCRYPT_RW_FLAVOR_MASK 0x3fc
#define da_YESCRYPT_PREHASH 0x10000000

struct da_pwx { da_u32 (*S0)[2], (*S1)[2], (*S2)[2]; size_t w; };

static void da_salsa20(da_u32 B[16], da_u32 rounds)
{
    da_u32 x[16];
    size_t i;
    for (i = 0; i < 16; i++) x[i * 5 % 16] = B[i];   /* the reference keeps blocks SIMD-shuffled */
#define da_R(a, b) (((a) << (b)) | ((a) >> (32 - (b))))
    for (i = 0; i < rounds; i += 2) {
        x[4] ^= da_R(x[0] + x[12], 7); x[8] ^= da_R(x[4] + x[0], 9); x[12] ^= da_R(x[8] + x[4], 13); x[0] ^= da_R(x[12] + x[8], 18);
        x[9] ^= da_R(x[5] + x[1], 7); x[13] ^= da_R(x[9] + x[5], 9); x[1] ^= da_R(x[13] + x[9], 13); x[5] ^= da_R(x[1] + x[13], 18);
        x[14] ^= da_R(x[10] + x[6], 7); x[2] ^= da_R(x[14] + x[10], 9); x[6] ^= da_R(x[2] + x[14], 13); x[10] ^= da_R(x[6] + x[2], 18);
        x[3] ^= da_R(x[15] + x[11], 7); x[7] ^= da_R(x[3] + x[15], 9); x[11] ^= da_R(x[7] + x[3], 13); x[15] ^= da_R(x[11] + x[7], 18);
        x[1] ^= da_R(x[0] + x[3], 7); x[2] ^= da_R(x[1] + x[0], 9); x[3] ^= da_R(x[2] + x[1], 13); x[0] ^= da_R(x[3] + x[2], 18);
        x[6] ^= da_R(x[5] + x[4], 7); x[7] ^= da_R(x[6] + x[5], 9); x[4] ^= da_R(x[7] + x[6], 13); x[5] ^= da_R(x[4] + x[7], 18);
        x[11] ^= da_R(x[10] + x[9], 7); x[8] ^= da_R(x[11] + x[10], 9); x[9] ^= da_R(x[8] + x[11], 13); x[10] ^= da_R(x[9] + x[8], 18);
        x[12] ^= da_R(x[15] + x[14], 7); x[13] ^= da_R(x[12] + x[15], 9); x[14] ^= da_R(x[13] + x[12], 13); x[15] ^= da_R(x[14] + x[13], 18);
    }
#undef da_R
    for (i = 0; i < 16; i++) B[i] += x[i * 5 % 16];
}
static void da_blkcpy(da_u32 *d, const da_u32 *s, size_t n) { memcpy(d, s, n * 4); }
static void da_blkxor(da_u32 *d, const da_u32 *s, size_t n) { while (n--) *d++ ^= *s++; }
static void da_blockmix_salsa8(da_u32 *B, da_u32 *Y, size_t r)
{
    da_u32 X[16];
    size_t i;
    da_blkcpy(X, &B[(2 * r - 1) * 16], 16);
    for (i = 0; i < 2 * r; i++) { da_blkxor(X, &B[i * 16], 16); da_salsa20(X, 8); da_blkcpy(&Y[i * 16], X, 16); }
    for (i = 0; i < r; i++) da_blkcpy(&B[i * 16], &Y[(i * 2) * 16], 16);
    for (i = 0; i < r; i++) da_blkcpy(&B[(i + r) * 16], &Y[(i * 2 + 1) * 16], 16);
}
static void da_pwxform(da_u32 *B, struct da_pwx *ctx)
{
    da_u32 (*X)[da_PWXsimple][2] = (da_u32 (*)[da_PWXsimple][2])B;
    da_u32 (*S0)[2] = ctx->S0, (*S1)[2] = ctx->S1, (*S2)[2] = ctx->S2;
    size_t w = ctx->w, i, j, k;
    for (i = 0; i < da_PWXrounds; i++)
        for (j = 0; j < da_PWXgather; j++) {
            da_u32 xl = X[j][0][0], xh = X[j][0][1];
            da_u32 (*p0)[2] = S0 + (xl & da_Smask) / sizeof(*S0);
            da_u32 (*p1)[2] = S1 + (xh & da_Smask) / sizeof(*S1);
            for (k = 0; k < da_PWXsimple; k++) {
                da_u64 x, s0 = ((da_u64)p0[k][1] << 32) + p0[k][0], s1 = ((da_u64)p1[k][1] << 32) + p1[k][0];
                xl = X[j][k][0]; xh = X[j][k][1];
                x = (da_u64)xh * xl;
                x += s0;
                x ^= s1;
                X[j][k][0] = (da_u32)x; X[j][k][1] = (da_u32)(x >> 32);
                if (i != 0 && i != da_PWXrounds - 1) { S2[w][0] = (da_u32)x; S2[w][1] = (da_u32)(x >> 32); w++; }
            }
        }
    ctx->S0 = S2; ctx->S1 = S0; ctx->S2 = S1;
    ctx->w = w & ((1 << da_Swidth) * da_PWXsimple - 1);
}
static void da_blockmix_pwxform(da_u32 *B, size_t r, struct da_pwx *ctx)
{
    da_u32 X[da_PWXwords];
    size_t r1 = 128 * r / da_PWXbytes, i;
    da_blkcpy(X, &B[(r1 - 1) * da_PWXwords], da_PWXwords);
    for (i = 0; i < r1; i++) {
        if (r1 > 1) da_blkxor(X, &B[i * da_PWXwords], da_PWXwords);
        da_pwxform(X, ctx);
        da_blkcpy(&B[i * da_PWXwords], X, da_PWXwords);
    }
    i = (r1 - 1) * da_PWXbytes / 64;
    da_salsa20(&B[i * 16], 2);
    for (i++; i < 2 * r; i++) { da_blkxor(&B[i * 16], &B[(i - 1) * 16], 16); da_salsa20(&B[i * 16], 2); }
}
static da_u64 da_integerify(const da_u32 *B, size_t r) { const da_u32 *X = &B[(2 * r - 1) * 16]; return ((da_u64)X[13] << 32) + X[0]; }
static da_u64 da_p2floor(da_u64 x) { da_u64 y; while ((y = x & (x - 1))) x = y; return x; }
static da_u64 da_wrap(da_u64 x, da_u64 i) { da_u64 n = da_p2floor(i); return (x & (n - 1)) + (i - n); }
static void da_blockmix(da_u32 *X, da_u32 *Y, size_t r, struct da_pwx *ctx) { if (ctx) da_blockmix_pwxform(X, r, ctx); else da_blockmix_salsa8(X, Y, r); }
static void da_smix1(da_u32 *B, size_t r, da_u64 N, int rw, da_u32 *V, da_u32 *XY, struct da_pwx *ctx)
{
    size_t s = 32 * r, k, i2;
    da_u32 *X = XY, *Y = &XY[s];
    da_u64 i, j;
    for (k = 0; k < 2 * r; k++) for (i2 = 0; i2 < 16; i2++) X[k * 16 + i2] = B[k * 16 + (i2 * 5 % 16)];
    for (i = 0; i < N; i++) {
        da_blkcpy(&V[i * s], X, s);
        if (rw && i > 1) { j = da_wrap(da_integerify(X, r), i); da_blkxor(X, &V[j * s], s); }
        da_blockmix(X, Y, r, ctx);
    }
    for (k = 0; k < 2 * r; k++) for (i2 = 0; i2 < 16; i2++) B[k * 16 + (i2 * 5 % 16)] = X[k * 16 + i2];
}
static void da_smix2(da_u32 *B, size_t r, da_u64 N, da_u64 Nloop, int rw, da_u32 *V, da_u32 *XY, struct da_pwx *ctx)
{
    size_t s = 32 * r, k, i2;
    da_u32 *X = XY, *Y = &XY[s];
    da_u64 i, j;
    if (!Nloop) return;
    for (k = 0; k < 2 * r; k++) for (i2 = 0; i2 < 16; i2++) X[k * 16 + i2] = B[k * 16 + (i2 * 5 % 16)];
    for (i = 0; i < Nloop; i++) {
        j = da_integerify(X, r) & (N - 1);
        da_blkxor(X, &V[j * s], s);
        if (rw) da_blkcpy(&V[j * s], X, s);
        da_blockmix(X, Y, r, ctx);
    }
    for (k = 0; k < 2 * r; k++) for (i2 = 0; i2 < 16; i2++) B[k * 16 + (i2 * 5 % 16)] = X[k * 16 + i2];
}
static int da_yescrypt_body(const unsigned char *pw, size_t pl, const unsigned char *salt, size_t sl, da_u32 flags, da_u64 N, da_u32 r, da_u32 p,
    da_u32 t, unsigned char *out, size_t outlen)
{
    size_t s = 32 * r, Bsz = (size_t)128 * r * p;
    da_u32 *V, *B, *XY, *S, i;
    struct da_pwx *ctx;
    da_u32 sha[8];
    unsigned char dk[32];
    da_u64 Nchunk, Nloop_all, Nloop_rw, Vchunk;
    if (N < 2 || (N & (N - 1)) || !r || !p || (da_u64)r * p >= (1u << 30) || N > ((da_u64)1 << 32) / r) return -1;
    V = malloc((size_t)128 * r * N); B = malloc(Bsz); XY = malloc((size_t)256 * r); S = malloc((size_t)da_Sbytes * p); ctx = malloc(p * sizeof *ctx);
    if (!V || !B || !XY || !S || !ctx) { free(V); free(B); free(XY); free(S); free(ctx); return -1; }
    da_hmac256((flags & da_YESCRYPT_PREHASH) ? "yescrypt-prehash" : "yescrypt", (flags & da_YESCRYPT_PREHASH) ? 16 : 8, pw, pl, (unsigned char *)sha);
    pw = (unsigned char *)sha; pl = sizeof sha;
    da_pbkdf2_256(pw, pl, salt, sl, 1, (unsigned char *)B, Bsz);
    memcpy(sha, B, sizeof sha);
    /* smix */
    Nchunk = N / p;
    Nloop_all = Nchunk;
    if (t <= 1) { if (t) Nloop_all *= 2; Nloop_all = (Nloop_all + 2) / 3; } else Nloop_all *= t - 1;
    Nloop_rw = Nloop_all / p;
    Nchunk &= ~(da_u64)1;
    Nloop_all++; Nloop_all &= ~(da_u64)1;
    Nloop_rw++; Nloop_rw &= ~(da_u64)1;
    for (i = 0, Vchunk = 0; i < p; i++, Vchunk += Nchunk) {
        da_u64 Np = (i < p - 1) ? Nchunk : (N - Vchunk);
        da_u32 *Bp = &B[s * i], *Vp = &V[s * Vchunk], *Sp = &S[(size_t)i * da_Swords];
        da_smix1(Bp, 1, da_Sbytes / 128, 0, Sp, XY, NULL);
        ctx[i].S2 = (da_u32 (*)[2])Sp;
        ctx[i].S1 = ctx[i].S2 + (1 << da_Swidth) * da_PWXsimple;
        ctx[i].S0 = ctx[i].S1 + (1 << da_Swidth) * da_PWXsimple;
        ctx[i].w = 0;
        if (i == 0) da_hmac256(Bp + (s - 16), 64, sha, 32, (unsigned char *)sha);
        da_smix1(Bp, r, Np, 1, Vp, XY, &ctx[i]);
        da_smix2(Bp, r, da_p2floor(Np), Nloop_rw, 1, Vp, XY, &ctx[i]);
    }
    for (i = 0; i < p; i++) da_smix2(&B[s * i], r, N, Nloop_all - Nloop_rw, 0, V, XY, &ctx[i]);
    da_pbkdf2_256(sha, sizeof sha, B, Bsz, 1, outlen < 32 ? dk : out, outlen < 32 ? 32 : outlen);
    if (outlen < 32) memcpy(out, dk, outlen);
    if (!(flags & da_YESCRYPT_PREHASH)) {
        unsigned char ck[32];
        da_hmac256(out, 32, "Client Key", 10, ck);
        da_sha256_buf(ck, 32, dk);
        memcpy(out, dk, outlen < 32 ? outlen : 32);
        da_wipe(ck, 32);
    }
    da_wipe(V, (size_t)128 * r * N); da_wipe(B, Bsz); da_wipe(XY, (size_t)256 * r); da_wipe(S, (size_t)da_Sbytes * p); da_wipe(sha, sizeof sha); da_wipe(dk, 32);
    free(V); free(B); free(XY); free(S); free(ctx);
    return 0;
}
static int da_yescrypt_kdf(const unsigned char *pw, size_t pl, const unsigned char *salt, size_t sl, da_u32 flags, da_u64 N, da_u32 r, da_u32 p,
    da_u32 t, unsigned char *out, size_t outlen)
{
    unsigned char dk[32];
    if ((flags & da_YESCRYPT_RW) && p >= 1 && N / p >= 0x100 && N / p * r >= 0x20000) {
        if (da_yescrypt_body(pw, pl, salt, sl, flags | da_YESCRYPT_PREHASH, N >> 6, r, p, 0, dk, sizeof dk)) return -1;
        pw = dk; pl = sizeof dk;
    }
    if (da_yescrypt_body(pw, pl, salt, sl, flags, N, r, p, t, out, outlen)) return -1;
    da_wipe(dk, sizeof dk);
    return 0;
}
static const char *da_dec64_u32(da_u32 *dst, const char *src, da_u32 min)
{
    da_u32 start = 0, end = 47, chars = 1, bits = 0, c;
    c = da_atoi64((unsigned char)*src++);
    if (c > 63) return NULL;
    *dst = min;
    while (c > end) {
        *dst += (end + 1 - start) << bits;
        start = end + 1;
        end = start + (62 - end) / 2;
        chars++;
        bits += 6;
    }
    *dst += (c - start) << bits;
    while (--chars) {
        c = da_atoi64((unsigned char)*src++);
        if (c > 63) return NULL;
        bits -= 6;
        *dst += c << bits;
    }
    return src;
}
static int da_dec64_bytes(unsigned char *dst, size_t *dstlen, const char *src, size_t srclen)
{
    size_t pos = 0;
    while (srclen) {
        da_u32 value = 0, bits = 0;
        while (srclen) {
            da_u32 c = da_atoi64((unsigned char)*src);
            if (c > 63) return -1;
            src++; srclen--;
            value |= c << bits;
            bits += 6;
            if (bits >= 24) break;
        }
        if (bits < 12) return -1;
        while (bits >= 8) {
            if (pos >= *dstlen) return -1;
            dst[pos++] = (unsigned char)value;
            value >>= 8;
            bits -= 8;
        }
        if (value) return -1;
    }
    *dstlen = pos;
    return 0;
}
static char *da_yescrypt_crypt(const char *key, const char *setting, char *out, size_t outsz)
{
    const char *s = setting + 3, *saltstr, *saltend;
    da_u32 flavor, nlog2, r, p = 1, t = 0, flags;
    unsigned char salt[64], hash[32];
    size_t sl = sizeof salt, i;
    char *o;
    if (!(s = da_dec64_u32(&flavor, s, 0))) return NULL;
    if (flavor < da_YESCRYPT_RW) flags = flavor;
    else if (flavor <= da_YESCRYPT_RW + (da_YESCRYPT_RW_FLAVOR_MASK >> 2)) flags = da_YESCRYPT_RW + ((flavor - da_YESCRYPT_RW) << 2);
    else return NULL;
    if (flags != (da_YESCRYPT_RW | da_YESCRYPT_ROUNDS_6 | da_YESCRYPT_GATHER_4 | da_YESCRYPT_SIMPLE_2 | da_YESCRYPT_SBOX_12K)) return NULL;
    if (!(s = da_dec64_u32(&nlog2, s, 1)) || nlog2 > 31) return NULL;
    if (!(s = da_dec64_u32(&r, s, 1))) return NULL;
    if (*s && *s != '$') {
        da_u32 have = da_atoi64((unsigned char)*s++);
        if (have > 63) return NULL;
        if (have & 1) { if (!(s = da_dec64_u32(&p, s, 2))) return NULL; }
        if (have & 2) { if (!(s = da_dec64_u32(&t, s, 1))) return NULL; }
        if (have & ~3u) return NULL;   /* upgrades and ROMs: not in $y$ hashes made for logins */
    }
    if (*s++ != '$') return NULL;
    saltstr = s;
    saltend = strchr(saltstr, '$');
    if (!saltend) saltend = saltstr + strlen(saltstr);
    if (da_dec64_bytes(salt, &sl, saltstr, saltend - saltstr)) return NULL;
    if (da_yescrypt_kdf((const unsigned char *)key, strlen(key), salt, sl, flags, (da_u64)1 << nlog2, r, p, t, hash, sizeof hash)) return NULL;
    if (outsz < (size_t)(saltend - setting) + 1 + 44) return NULL;
    memcpy(out, setting, saltend - setting);
    o = out + (saltend - setting);
    *o++ = '$';
    for (i = 0; i < sizeof hash;) {
        da_u32 value = 0, bits = 0;
        do { value |= (da_u32)hash[i++] << bits; bits += 8; } while (bits < 24 && i < sizeof hash);
        for (; bits > 0; bits = bits > 6 ? bits - 6 : 0) { *o++ = da_itoa64[value & 63]; value >>= 6; }
    }
    *o = 0;
    da_wipe(hash, sizeof hash);
    return out;
}

/* bcrypt, $2a$ $2b$ $2y$ */
/* the initial state of Blowfish: the hex digits of pi after the point, P then the four S-boxes */
static const uint32_t da_bf_init[1042] = {
    0x243f6a88, 0x85a308d3, 0x13198a2e, 0x03707344, 0xa4093822, 0x299f31d0,
    0x082efa98, 0xec4e6c89, 0x452821e6, 0x38d01377, 0xbe5466cf, 0x34e90c6c,
    0xc0ac29b7, 0xc97c50dd, 0x3f84d5b5, 0xb5470917, 0x9216d5d9, 0x8979fb1b,
    0xd1310ba6, 0x98dfb5ac, 0x2ffd72db, 0xd01adfb7, 0xb8e1afed, 0x6a267e96,
    0xba7c9045, 0xf12c7f99, 0x24a19947, 0xb3916cf7, 0x0801f2e2, 0x858efc16,
    0x636920d8, 0x71574e69, 0xa458fea3, 0xf4933d7e, 0x0d95748f, 0x728eb658,
    0x718bcd58, 0x82154aee, 0x7b54a41d, 0xc25a59b5, 0x9c30d539, 0x2af26013,
    0xc5d1b023, 0x286085f0, 0xca417918, 0xb8db38ef, 0x8e79dcb0, 0x603a180e,
    0x6c9e0e8b, 0xb01e8a3e, 0xd71577c1, 0xbd314b27, 0x78af2fda, 0x55605c60,
    0xe65525f3, 0xaa55ab94, 0x57489862, 0x63e81440, 0x55ca396a, 0x2aab10b6,
    0xb4cc5c34, 0x1141e8ce, 0xa15486af, 0x7c72e993, 0xb3ee1411, 0x636fbc2a,
    0x2ba9c55d, 0x741831f6, 0xce5c3e16, 0x9b87931e, 0xafd6ba33, 0x6c24cf5c,
    0x7a325381, 0x28958677, 0x3b8f4898, 0x6b4bb9af, 0xc4bfe81b, 0x66282193,
    0x61d809cc, 0xfb21a991, 0x487cac60, 0x5dec8032, 0xef845d5d, 0xe98575b1,
    0xdc262302, 0xeb651b88, 0x23893e81, 0xd396acc5, 0x0f6d6ff3, 0x83f44239,
    0x2e0b4482, 0xa4842004, 0x69c8f04a, 0x9e1f9b5e, 0x21c66842, 0xf6e96c9a,
    0x670c9c61, 0xabd388f0, 0x6a51a0d2, 0xd8542f68, 0x960fa728, 0xab5133a3,
    0x6eef0b6c, 0x137a3be4, 0xba3bf050, 0x7efb2a98, 0xa1f1651d, 0x39af0176,
    0x66ca593e, 0x82430e88, 0x8cee8619, 0x456f9fb4, 0x7d84a5c3, 0x3b8b5ebe,
    0xe06f75d8, 0x85c12073, 0x401a449f, 0x56c16aa6, 0x4ed3aa62, 0x363f7706,
    0x1bfedf72, 0x429b023d, 0x37d0d724, 0xd00a1248, 0xdb0fead3, 0x49f1c09b,
    0x075372c9, 0x80991b7b, 0x25d479d8, 0xf6e8def7, 0xe3fe501a, 0xb6794c3b,
    0x976ce0bd, 0x04c006ba, 0xc1a94fb6, 0x409f60c4, 0x5e5c9ec2, 0x196a2463,
    0x68fb6faf, 0x3e6c53b5, 0x1339b2eb, 0x3b52ec6f, 0x6dfc511f, 0x9b30952c,
    0xcc814544, 0xaf5ebd09, 0xbee3d004, 0xde334afd, 0x660f2807, 0x192e4bb3,
    0xc0cba857, 0x45c8740f, 0xd20b5f39, 0xb9d3fbdb, 0x5579c0bd, 0x1a60320a,
    0xd6a100c6, 0x402c7279, 0x679f25fe, 0xfb1fa3cc, 0x8ea5e9f8, 0xdb3222f8,
    0x3c7516df, 0xfd616b15, 0x2f501ec8, 0xad0552ab, 0x323db5fa, 0xfd238760,
    0x53317b48, 0x3e00df82, 0x9e5c57bb, 0xca6f8ca0, 0x1a87562e, 0xdf1769db,
    0xd542a8f6, 0x287effc3, 0xac6732c6, 0x8c4f5573, 0x695b27b0, 0xbbca58c8,
    0xe1ffa35d, 0xb8f011a0, 0x10fa3d98, 0xfd2183b8, 0x4afcb56c, 0x2dd1d35b,
    0x9a53e479, 0xb6f84565, 0xd28e49bc, 0x4bfb9790, 0xe1ddf2da, 0xa4cb7e33,
    0x62fb1341, 0xcee4c6e8, 0xef20cada, 0x36774c01, 0xd07e9efe, 0x2bf11fb4,
    0x95dbda4d, 0xae909198, 0xeaad8e71, 0x6b93d5a0, 0xd08ed1d0, 0xafc725e0,
    0x8e3c5b2f, 0x8e7594b7, 0x8ff6e2fb, 0xf2122b64, 0x8888b812, 0x900df01c,
    0x4fad5ea0, 0x688fc31c, 0xd1cff191, 0xb3a8c1ad, 0x2f2f2218, 0xbe0e1777,
    0xea752dfe, 0x8b021fa1, 0xe5a0cc0f, 0xb56f74e8, 0x18acf3d6, 0xce89e299,
    0xb4a84fe0, 0xfd13e0b7, 0x7cc43b81, 0xd2ada8d9, 0x165fa266, 0x80957705,
    0x93cc7314, 0x211a1477, 0xe6ad2065, 0x77b5fa86, 0xc75442f5, 0xfb9d35cf,
    0xebcdaf0c, 0x7b3e89a0, 0xd6411bd3, 0xae1e7e49, 0x00250e2d, 0x2071b35e,
    0x226800bb, 0x57b8e0af, 0x2464369b, 0xf009b91e, 0x5563911d, 0x59dfa6aa,
    0x78c14389, 0xd95a537f, 0x207d5ba2, 0x02e5b9c5, 0x83260376, 0x6295cfa9,
    0x11c81968, 0x4e734a41, 0xb3472dca, 0x7b14a94a, 0x1b510052, 0x9a532915,
    0xd60f573f, 0xbc9bc6e4, 0x2b60a476, 0x81e67400, 0x08ba6fb5, 0x571be91f,
    0xf296ec6b, 0x2a0dd915, 0xb6636521, 0xe7b9f9b6, 0xff34052e, 0xc5855664,
    0x53b02d5d, 0xa99f8fa1, 0x08ba4799, 0x6e85076a, 0x4b7a70e9, 0xb5b32944,
    0xdb75092e, 0xc4192623, 0xad6ea6b0, 0x49a7df7d, 0x9cee60b8, 0x8fedb266,
    0xecaa8c71, 0x699a17ff, 0x5664526c, 0xc2b19ee1, 0x193602a5, 0x75094c29,
    0xa0591340, 0xe4183a3e, 0x3f54989a, 0x5b429d65, 0x6b8fe4d6, 0x99f73fd6,
    0xa1d29c07, 0xefe830f5, 0x4d2d38e6, 0xf0255dc1, 0x4cdd2086, 0x8470eb26,
    0x6382e9c6, 0x021ecc5e, 0x09686b3f, 0x3ebaefc9, 0x3c971814, 0x6b6a70a1,
    0x687f3584, 0x52a0e286, 0xb79c5305, 0xaa500737, 0x3e07841c, 0x7fdeae5c,
    0x8e7d44ec, 0x5716f2b8, 0xb03ada37, 0xf0500c0d, 0xf01c1f04, 0x0200b3ff,
    0xae0cf51a, 0x3cb574b2, 0x25837a58, 0xdc0921bd, 0xd19113f9, 0x7ca92ff6,
    0x94324773, 0x22f54701, 0x3ae5e581, 0x37c2dadc, 0xc8b57634, 0x9af3dda7,
    0xa9446146, 0x0fd0030e, 0xecc8c73e, 0xa4751e41, 0xe238cd99, 0x3bea0e2f,
    0x3280bba1, 0x183eb331, 0x4e548b38, 0x4f6db908, 0x6f420d03, 0xf60a04bf,
    0x2cb81290, 0x24977c79, 0x5679b072, 0xbcaf89af, 0xde9a771f, 0xd9930810,
    0xb38bae12, 0xdccf3f2e, 0x5512721f, 0x2e6b7124, 0x501adde6, 0x9f84cd87,
    0x7a584718, 0x7408da17, 0xbc9f9abc, 0xe94b7d8c, 0xec7aec3a, 0xdb851dfa,
    0x63094366, 0xc464c3d2, 0xef1c1847, 0x3215d908, 0xdd433b37, 0x24c2ba16,
    0x12a14d43, 0x2a65c451, 0x50940002, 0x133ae4dd, 0x71dff89e, 0x10314e55,
    0x81ac77d6, 0x5f11199b, 0x043556f1, 0xd7a3c76b, 0x3c11183b, 0x5924a509,
    0xf28fe6ed, 0x97f1fbfa, 0x9ebabf2c, 0x1e153c6e, 0x86e34570, 0xeae96fb1,
    0x860e5e0a, 0x5a3e2ab3, 0x771fe71c, 0x4e3d06fa, 0x2965dcb9, 0x99e71d0f,
    0x803e89d6, 0x5266c825, 0x2e4cc978, 0x9c10b36a, 0xc6150eba, 0x94e2ea78,
    0xa5fc3c53, 0x1e0a2df4, 0xf2f74ea7, 0x361d2b3d, 0x1939260f, 0x19c27960,
    0x5223a708, 0xf71312b6, 0xebadfe6e, 0xeac31f66, 0xe3bc4595, 0xa67bc883,
    0xb17f37d1, 0x018cff28, 0xc332ddef, 0xbe6c5aa5, 0x65582185, 0x68ab9802,
    0xeecea50f, 0xdb2f953b, 0x2aef7dad, 0x5b6e2f84, 0x1521b628, 0x29076170,
    0xecdd4775, 0x619f1510, 0x13cca830, 0xeb61bd96, 0x0334fe1e, 0xaa0363cf,
    0xb5735c90, 0x4c70a239, 0xd59e9e0b, 0xcbaade14, 0xeecc86bc, 0x60622ca7,
    0x9cab5cab, 0xb2f3846e, 0x648b1eaf, 0x19bdf0ca, 0xa02369b9, 0x655abb50,
    0x40685a32, 0x3c2ab4b3, 0x319ee9d5, 0xc021b8f7, 0x9b540b19, 0x875fa099,
    0x95f7997e, 0x623d7da8, 0xf837889a, 0x97e32d77, 0x11ed935f, 0x16681281,
    0x0e358829, 0xc7e61fd6, 0x96dedfa1, 0x7858ba99, 0x57f584a5, 0x1b227263,
    0x9b83c3ff, 0x1ac24696, 0xcdb30aeb, 0x532e3054, 0x8fd948e4, 0x6dbc3128,
    0x58ebf2ef, 0x34c6ffea, 0xfe28ed61, 0xee7c3c73, 0x5d4a14d9, 0xe864b7e3,
    0x42105d14, 0x203e13e0, 0x45eee2b6, 0xa3aaabea, 0xdb6c4f15, 0xfacb4fd0,
    0xc742f442, 0xef6abbb5, 0x654f3b1d, 0x41cd2105, 0xd81e799e, 0x86854dc7,
    0xe44b476a, 0x3d816250, 0xcf62a1f2, 0x5b8d2646, 0xfc8883a0, 0xc1c7b6a3,
    0x7f1524c3, 0x69cb7492, 0x47848a0b, 0x5692b285, 0x095bbf00, 0xad19489d,
    0x1462b174, 0x23820e00, 0x58428d2a, 0x0c55f5ea, 0x1dadf43e, 0x233f7061,
    0x3372f092, 0x8d937e41, 0xd65fecf1, 0x6c223bdb, 0x7cde3759, 0xcbee7460,
    0x4085f2a7, 0xce77326e, 0xa6078084, 0x19f8509e, 0xe8efd855, 0x61d99735,
    0xa969a7aa, 0xc50c06c2, 0x5a04abfc, 0x800bcadc, 0x9e447a2e, 0xc3453484,
    0xfdd56705, 0x0e1e9ec9, 0xdb73dbd3, 0x105588cd, 0x675fda79, 0xe3674340,
    0xc5c43465, 0x713e38d8, 0x3d28f89e, 0xf16dff20, 0x153e21e7, 0x8fb03d4a,
    0xe6e39f2b, 0xdb83adf7, 0xe93d5a68, 0x948140f7, 0xf64c261c, 0x94692934,
    0x411520f7, 0x7602d4f7, 0xbcf46b2e, 0xd4a20068, 0xd4082471, 0x3320f46a,
    0x43b7d4b7, 0x500061af, 0x1e39f62e, 0x97244546, 0x14214f74, 0xbf8b8840,
    0x4d95fc1d, 0x96b591af, 0x70f4ddd3, 0x66a02f45, 0xbfbc09ec, 0x03bd9785,
    0x7fac6dd0, 0x31cb8504, 0x96eb27b3, 0x55fd3941, 0xda2547e6, 0xabca0a9a,
    0x28507825, 0x530429f4, 0x0a2c86da, 0xe9b66dfb, 0x68dc1462, 0xd7486900,
    0x680ec0a4, 0x27a18dee, 0x4f3ffea2, 0xe887ad8c, 0xb58ce006, 0x7af4d6b6,
    0xaace1e7c, 0xd3375fec, 0xce78a399, 0x406b2a42, 0x20fe9e35, 0xd9f385b9,
    0xee39d7ab, 0x3b124e8b, 0x1dc9faf7, 0x4b6d1856, 0x26a36631, 0xeae397b2,
    0x3a6efa74, 0xdd5b4332, 0x6841e7f7, 0xca7820fb, 0xfb0af54e, 0xd8feb397,
    0x454056ac, 0xba489527, 0x55533a3a, 0x20838d87, 0xfe6ba9b7, 0xd096954b,
    0x55a867bc, 0xa1159a58, 0xcca92963, 0x99e1db33, 0xa62a4a56, 0x3f3125f9,
    0x5ef47e1c, 0x9029317c, 0xfdf8e802, 0x04272f70, 0x80bb155c, 0x05282ce3,
    0x95c11548, 0xe4c66d22, 0x48c1133f, 0xc70f86dc, 0x07f9c9ee, 0x41041f0f,
    0x404779a4, 0x5d886e17, 0x325f51eb, 0xd59bc0d1, 0xf2bcc18f, 0x41113564,
    0x257b7834, 0x602a9c60, 0xdff8e8a3, 0x1f636c1b, 0x0e12b4c2, 0x02e1329e,
    0xaf664fd1, 0xcad18115, 0x6b2395e0, 0x333e92e1, 0x3b240b62, 0xeebeb922,
    0x85b2a20e, 0xe6ba0d99, 0xde720c8c, 0x2da2f728, 0xd0127845, 0x95b794fd,
    0x647d0862, 0xe7ccf5f0, 0x5449a36f, 0x877d48fa, 0xc39dfd27, 0xf33e8d1e,
    0x0a476341, 0x992eff74, 0x3a6f6eab, 0xf4f8fd37, 0xa812dc60, 0xa1ebddf8,
    0x991be14c, 0xdb6e6b0d, 0xc67b5510, 0x6d672c37, 0x2765d43b, 0xdcd0e804,
    0xf1290dc7, 0xcc00ffa3, 0xb5390f92, 0x690fed0b, 0x667b9ffb, 0xcedb7d9c,
    0xa091cf0b, 0xd9155ea3, 0xbb132f88, 0x515bad24, 0x7b9479bf, 0x763bd6eb,
    0x37392eb3, 0xcc115979, 0x8026e297, 0xf42e312d, 0x6842ada7, 0xc66a2b3b,
    0x12754ccc, 0x782ef11c, 0x6a124237, 0xb79251e7, 0x06a1bbe6, 0x4bfb6350,
    0x1a6b1018, 0x11caedfa, 0x3d25bdd8, 0xe2e1c3c9, 0x44421659, 0x0a121386,
    0xd90cec6e, 0xd5abea2a, 0x64af674e, 0xda86a85f, 0xbebfe988, 0x64e4c3fe,
    0x9dbc8057, 0xf0f7c086, 0x60787bf8, 0x6003604d, 0xd1fd8346, 0xf6381fb0,
    0x7745ae04, 0xd736fccc, 0x83426b33, 0xf01eab71, 0xb0804187, 0x3c005e5f,
    0x77a057be, 0xbde8ae24, 0x55464299, 0xbf582e61, 0x4e58f48f, 0xf2ddfda2,
    0xf474ef38, 0x8789bdc2, 0x5366f9c3, 0xc8b38e74, 0xb475f255, 0x46fcd9b9,
    0x7aeb2661, 0x8b1ddf84, 0x846a0e79, 0x915f95e2, 0x466e598e, 0x20b45770,
    0x8cd55591, 0xc902de4c, 0xb90bace1, 0xbb8205d0, 0x11a86248, 0x7574a99e,
    0xb77f19b6, 0xe0a9dc09, 0x662d09a1, 0xc4324633, 0xe85a1f02, 0x09f0be8c,
    0x4a99a025, 0x1d6efe10, 0x1ab93d1d, 0x0ba5a4df, 0xa186f20f, 0x2868f169,
    0xdcb7da83, 0x573906fe, 0xa1e2ce9b, 0x4fcd7f52, 0x50115e01, 0xa70683fa,
    0xa002b5c4, 0x0de6d027, 0x9af88c27, 0x773f8641, 0xc3604c06, 0x61a806b5,
    0xf0177a28, 0xc0f586e0, 0x006058aa, 0x30dc7d62, 0x11e69ed7, 0x2338ea63,
    0x53c2dd94, 0xc2c21634, 0xbbcbee56, 0x90bcb6de, 0xebfc7da1, 0xce591d76,
    0x6f05e409, 0x4b7c0188, 0x39720a3d, 0x7c927c24, 0x86e3725f, 0x724d9db9,
    0x1ac15bb4, 0xd39eb8fc, 0xed545578, 0x08fca5b5, 0xd83d7cd3, 0x4dad0fc4,
    0x1e50ef5e, 0xb161e6f8, 0xa28514d9, 0x6c51133c, 0x6fd5c7e7, 0x56e14ec4,
    0x362abfce, 0xddc6c837, 0xd79a3234, 0x92638212, 0x670efa8e, 0x406000e0,
    0x3a39ce37, 0xd3faf5cf, 0xabc27737, 0x5ac52d1b, 0x5cb0679e, 0x4fa33742,
    0xd3822740, 0x99bc9bbe, 0xd5118e9d, 0xbf0f7315, 0xd62d1c7e, 0xc700c47b,
    0xb78c1b6b, 0x21a19045, 0xb26eb1be, 0x6a366eb4, 0x5748ab2f, 0xbc946e79,
    0xc6a376d2, 0x6549c2c8, 0x530ff8ee, 0x468dde7d, 0xd5730a1d, 0x4cd04dc6,
    0x2939bbdb, 0xa9ba4650, 0xac9526e8, 0xbe5ee304, 0xa1fad5f0, 0x6a2d519a,
    0x63ef8ce2, 0x9a86ee22, 0xc089c2b8, 0x43242ef6, 0xa51e03aa, 0x9cf2d0a4,
    0x83c061ba, 0x9be96a4d, 0x8fe51550, 0xba645bd6, 0x2826a2f9, 0xa73a3ae1,
    0x4ba99586, 0xef5562e9, 0xc72fefd3, 0xf752f7da, 0x3f046f69, 0x77fa0a59,
    0x80e4a915, 0x87b08601, 0x9b09e6ad, 0x3b3ee593, 0xe990fd5a, 0x9e34d797,
    0x2cf0b7d9, 0x022b8b51, 0x96d5ac3a, 0x017da67d, 0xd1cf3ed6, 0x7c7d2d28,
    0x1f9f25cf, 0xadf2b89b, 0x5ad6b472, 0x5a88f54c, 0xe029ac71, 0xe019a5e6,
    0x47b0acfd, 0xed93fa9b, 0xe8d3c48d, 0x283b57cc, 0xf8d56629, 0x79132e28,
    0x785f0191, 0xed756055, 0xf7960e44, 0xe3d35e8c, 0x15056dd4, 0x88f46dba,
    0x03a16125, 0x0564f0bd, 0xc3eb9e15, 0x3c9057a2, 0x97271aec, 0xa93a072a,
    0x1b3f6d9b, 0x1e6321f5, 0xf59c66fb, 0x26dcf319, 0x7533d928, 0xb155fdf5,
    0x03563482, 0x8aba3cbb, 0x28517711, 0xc20ad9f8, 0xabcc5167, 0xccad925f,
    0x4de81751, 0x3830dc8e, 0x379d5862, 0x9320f991, 0xea7a90c2, 0xfb3e7bce,
    0x5121ce64, 0x774fbe32, 0xa8b6e37e, 0xc3293d46, 0x48de5369, 0x6413e680,
    0xa2ae0810, 0xdd6db224, 0x69852dfd, 0x09072166, 0xb39a460a, 0x6445c0dd,
    0x586cdecf, 0x1c20c8ae, 0x5bbef7dd, 0x1b588d40, 0xccd2017f, 0x6bb4e3bb,
    0xdda26a7e, 0x3a59ff45, 0x3e350a44, 0xbcb4cdd5, 0x72eacea8, 0xfa6484bb,
    0x8d6612ae, 0xbf3c6f47, 0xd29be463, 0x542f5d9e, 0xaec2771b, 0xf64e6370,
    0x740e0d8d, 0xe75b1357, 0xf8721671, 0xaf537d5d, 0x4040cb08, 0x4eb4e2cc,
    0x34d2466a, 0x0115af84, 0xe1b00428, 0x95983a1d, 0x06b89fb4, 0xce6ea048,
    0x6f3f3b82, 0x3520ab82, 0x011a1d4b, 0x277227f8, 0x611560b1, 0xe7933fdc,
    0xbb3a792b, 0x344525bd, 0xa08839e1, 0x51ce794b, 0x2f32c9b7, 0xa01fbac9,
    0xe01cc87e, 0xbcc7d1f6, 0xcf0111c3, 0xa1e8aac7, 0x1a908749, 0xd44fbd9a,
    0xd0dadecb, 0xd50ada38, 0x0339c32a, 0xc6913667, 0x8df9317c, 0xe0b12b4f,
    0xf79e59b7, 0x43f5bb3a, 0xf2d519ff, 0x27d9459c, 0xbf97222c, 0x15e6fc2a,
    0x0f91fc71, 0x9b941525, 0xfae59361, 0xceb69ceb, 0xc2a86459, 0x12baa8d1,
    0xb6c1075e, 0xe3056a0c, 0x10d25065, 0xcb03a442, 0xe0ec6e0e, 0x1698db3b,
    0x4c98a0be, 0x3278e964, 0x9f1f9532, 0xe0d392df, 0xd3a0342b, 0x8971f21e,
    0x1b0a7441, 0x4ba3348c, 0xc5be7120, 0xc37632d8, 0xdf359f8d, 0x9b992f2e,
    0xe60b6f47, 0x0fe3f11d, 0xe54cda54, 0x1edad891, 0xce6279cf, 0xcd3e7e6f,
    0x1618b166, 0xfd2c1d05, 0x848fd2c5, 0xf6fb2299, 0xf523f357, 0xa6327623,
    0x93a83531, 0x56cccd02, 0xacf08162, 0x5a75ebb5, 0x6e163697, 0x88d273cc,
    0xde966292, 0x81b949d0, 0x4c50901b, 0x71c65614, 0xe6c6c7bd, 0x327a140a,
    0x45e1d006, 0xc3f27b9a, 0xc9aa53fd, 0x62a80f00, 0xbb25bfe2, 0x35bdd2f6,
    0x71126905, 0xb2040222, 0xb6cbcf7c, 0xcd769c2b, 0x53113ec0, 0x1640e3d3,
    0x38abbd60, 0x2547adf0, 0xba38209c, 0xf746ce76, 0x77afa1c5, 0x20756060,
    0x85cbfe4e, 0x8ae88dd8, 0x7aaaf9b0, 0x4cf9aa7e, 0x1948c25c, 0x02fb8a8c,
    0x01c36ae4, 0xd6ebe1f9, 0x90d4f869, 0xa65cdea0, 0x3f09252d, 0xc208e69f,
    0xb74e6132, 0xce77e25b, 0x578fdfe3, 0x3ac372e6,
};
struct da_bf { da_u32 P[18], S[4][256]; };
#define da_BF_F(c, x) ((((c)->S[0][(x) >> 24] + (c)->S[1][((x) >> 16) & 0xff]) ^ (c)->S[2][((x) >> 8) & 0xff]) + (c)->S[3][(x) & 0xff])
static void da_bf_enc(struct da_bf *c, da_u32 *xl, da_u32 *xr)
{
    da_u32 L = *xl, da_R = *xr, t;
    int i;
    for (i = 0; i < 16; i++) { L ^= c->P[i]; da_R ^= da_BF_F(c, L); t = L; L = da_R; da_R = t; }
    t = L; L = da_R; da_R = t;
    da_R ^= c->P[16]; L ^= c->P[17];
    *xl = L; *xr = da_R;
}
static da_u32 da_bf_word(const unsigned char *d, size_t n, size_t *j)
{
    da_u32 t = 0;
    int i;
    for (i = 0; i < 4; i++, (*j)++) { if (*j >= n) *j = 0; t = (t << 8) | d[*j]; }
    return t;
}
static void da_bf_expand(struct da_bf *c, const unsigned char *data, size_t dn, const unsigned char *key, size_t kn)
{
    size_t j = 0;
    da_u32 l = 0, r = 0;
    int i, k;
    for (i = 0; i < 18; i++) c->P[i] ^= da_bf_word(key, kn, &j);
    j = 0;
    for (i = 0; i < 18; i += 2) {
        if (data) { l ^= da_bf_word(data, dn, &j); r ^= da_bf_word(data, dn, &j); }
        da_bf_enc(c, &l, &r); c->P[i] = l; c->P[i + 1] = r;
    }
    for (i = 0; i < 4; i++)
        for (k = 0; k < 256; k += 2) {
            if (data) { l ^= da_bf_word(data, dn, &j); r ^= da_bf_word(data, dn, &j); }
            da_bf_enc(c, &l, &r); c->S[i][k] = l; c->S[i][k + 1] = r;
        }
}
static const char da_bf_b64[] = "./ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
static void da_bf_encode(char *o, const unsigned char *p, size_t n)
{
    const unsigned char *e = p + n;
    while (p < e) {
        unsigned c1 = *p++, c2;
        *o++ = da_bf_b64[c1 >> 2];
        c1 = (c1 & 3) << 4;
        if (p >= e) { *o++ = da_bf_b64[c1]; break; }
        c2 = *p++;
        *o++ = da_bf_b64[c1 | (c2 >> 4)];
        c1 = (c2 & 0x0f) << 2;
        if (p >= e) { *o++ = da_bf_b64[c1]; break; }
        c2 = *p++;
        *o++ = da_bf_b64[c1 | (c2 >> 6)];
        *o++ = da_bf_b64[c2 & 0x3f];
    }
    *o = 0;
}
static int da_bf_val(int c) { const char *p = c ? strchr(da_bf_b64, c) : NULL; return p ? (int)(p - da_bf_b64) : -1; }
static int da_bf_decode(unsigned char *d, size_t n, const char *s)
{
    size_t k = 0;
    while (k < n) {
        int c1 = da_bf_val((unsigned char)s[0]), c2 = da_bf_val((unsigned char)s[1]), c3, c4;
        if (c1 < 0 || c2 < 0) return -1;
        d[k++] = (unsigned char)((c1 << 2) | ((c2 & 0x30) >> 4));
        if (k >= n) break;
        if ((c3 = da_bf_val((unsigned char)s[2])) < 0) return -1;
        d[k++] = (unsigned char)(((c2 & 0x0f) << 4) | ((c3 & 0x3c) >> 2));
        if (k >= n) break;
        if ((c4 = da_bf_val((unsigned char)s[3])) < 0) return -1;
        d[k++] = (unsigned char)(((c3 & 0x03) << 6) | c4);
        s += 4;
    }
    return 0;
}
static char *da_bcrypt_crypt(const char *key, const char *setting, char *out, size_t outsz)
{
    static const unsigned char magic[] = "OrpheanBeholderScryDoubt";
    unsigned char salt[16], ct[24];
    da_u32 cd[6];
    struct da_bf *c;
    size_t kl = strlen(key), j = 0;
    unsigned long rounds, k;
    int i, cost;
    char minor = setting[2];
    if (minor != 'a' && minor != 'b' && minor != 'y') return NULL;
    if (setting[3] != '$' || !isdigit((unsigned char)setting[4]) || !isdigit((unsigned char)setting[5]) || setting[6] != '$') return NULL;
    cost = (setting[4] - '0') * 10 + setting[5] - '0';
    if (cost < 4 || cost > 31 || strlen(setting + 7) < 22 || da_bf_decode(salt, 16, setting + 7)) return NULL;
    if (outsz < 61) return NULL;
    if (kl > 72) kl = 72;
    kl++;   /* with the NUL */
    c = malloc(sizeof *c);
    if (!c) return NULL;
    memcpy(c->P, da_bf_init, sizeof c->P);
    memcpy(c->S, da_bf_init + 18, sizeof c->S);
    da_bf_expand(c, salt, 16, (const unsigned char *)key, kl);
    rounds = 1UL << cost;
    for (k = 0; k < rounds; k++) {
        da_bf_expand(c, NULL, 0, (const unsigned char *)key, kl);
        da_bf_expand(c, NULL, 0, salt, 16);
    }
    for (i = 0; i < 6; i++) cd[i] = da_bf_word(magic, 24, &j);
    for (k = 0; k < 64; k++) for (i = 0; i < 6; i += 2) da_bf_enc(c, &cd[i], &cd[i + 1]);
    for (i = 0; i < 6; i++) { ct[4 * i] = cd[i] >> 24; ct[4 * i + 1] = cd[i] >> 16; ct[4 * i + 2] = cd[i] >> 8; ct[4 * i + 3] = cd[i]; }
    memcpy(out, setting, 7);
    da_bf_encode(out + 7, salt, 16);
    da_bf_encode(out + 7 + 22, ct, 23);
    da_wipe(c, sizeof *c); free(c); da_wipe(ct, sizeof ct); da_wipe(cd, sizeof cd);
    return out;
}

/* the hash of key made the way setting says; NULL for an unknown or broken setting */
static char *da_pw_crypt(const char *key, const char *setting, char *out, size_t outsz)
{
    if (setting[0] != '$' || !setting[1] || setting[2] != '$') {
        if (setting[0] == '$' && setting[1] == '2' && setting[2] && setting[3] == '$') return da_bcrypt_crypt(key, setting, out, outsz);
        return NULL;
    }
    switch (setting[1]) {
    case 'y': return da_yescrypt_crypt(key, setting, out, outsz);
    case '5': case '6': return da_sha_crypt(key, setting, out, outsz);
    }
    return NULL;
}

/* ---- doas.conf ---- */

#define da_O_NOPASS 1
#define da_O_PERSIST 2
#define da_O_KEEPENV 4
#define da_O_NOLOG 8
struct da_rule {
    int permit, opts;
    char *ident, *target, *cmd;
    char **args; int nargs, hasargs;
    char **da_env; int nenv;
    const char *file; int line;
};
static struct da_rule *da_rules;
static int da_nrules;

struct da_cfg { const char *file; const char *p, *end; int line, err; };
enum { da_T_EOF, da_T_NL, da_T_LB, da_T_RB, da_T_STR, da_T_PERMIT, da_T_DENY, da_T_AS, da_T_CMD, da_T_ARGS, da_T_NOPASS, da_T_NOLOG, da_T_PERSIST, da_T_KEEPENV, da_T_SETENV };
static const char *const da_kwords[] = { "permit", "deny", "as", "cmd", "args", "nopass", "nolog", "persist", "keepenv", "setenv" };

static void da_cfg_error(struct da_cfg *c, const char *msg)
{
    if (!c->err) fprintf(stderr, "doas: %s:%d: %s\n", c->file, c->line, msg);
    c->err = 1;
}
/* the next token, as OpenBSD's parse.y reads them: words with "quotes" and \escapes, { } and newlines */
static int da_cfg_token(struct da_cfg *c, char **str)
{
    char buf[1024];
    size_t n;
    int quotes, escape, nonkw, c0, i;
repeat:
    while (c->p < c->end && (*c->p == ' ' || *c->p == '\t')) c->p++;
    if (c->p >= c->end) return da_T_EOF;
    c0 = (unsigned char)*c->p;
    if (c0 == '\n') { c->p++; c->line++; return da_T_NL; }
    if (c0 == '{') { c->p++; return da_T_LB; }
    if (c0 == '}') { c->p++; return da_T_RB; }
    if (c0 == '#') {
        while (c->p < c->end && *c->p != '\n') c->p++;
        goto repeat;
    }
    n = 0; quotes = escape = nonkw = 0;
    for (;;) {
        int ch = c->p < c->end ? (unsigned char)*c->p : -1;
        if (ch == 0) { da_cfg_error(c, "NUL character"); c->p++; continue; }
        if (ch == '\\') {
            escape = !escape;
            c->p++;
            if (escape) continue;
        } else if (ch == '\n') {
            if (quotes) { da_cfg_error(c, "unterminated quotes"); }
            if (escape) { nonkw = 1; escape = 0; c->p++; c->line++; continue; }
            break;
        } else if (ch < 0) {
            if (escape) da_cfg_error(c, "unterminated escape");
            if (quotes) da_cfg_error(c, "unterminated quotes");
            break;
        } else if ((ch == '{' || ch == '}' || ch == '#' || ch == ' ' || ch == '\t') && !escape && !quotes) break;
        else if (ch == '"' && !escape) {
            quotes = !quotes;
            if (quotes) nonkw = 1;
            c->p++;
            continue;
        } else c->p++;
        if (n + 1 >= sizeof buf) { da_cfg_error(c, "too long line"); n = 0; }
        buf[n++] = (char)ch;
        escape = 0;
    }
    buf[n] = 0;
    if (!n && !nonkw) goto repeat;
    if (!nonkw) for (i = 0; i < 10; i++) if (!strcmp(buf, da_kwords[i])) return da_T_PERMIT + i;
    *str = strdup(buf);
    return da_T_STR;
}
static int da_cfg_parse(const char *file, const char *text, size_t len)
{
    struct da_cfg c = { file, text, text + len, 1, 0 };
    for (;;) {
        char *s = NULL;
        int t = da_cfg_token(&c, &s);
        struct da_rule r;
        if (t == da_T_EOF) break;
        if (t == da_T_NL) continue;
        memset(&r, 0, sizeof r);
        r.file = file; r.line = c.line;
        if (t == da_T_PERMIT) r.permit = 1;
        else if (t != da_T_DENY) { da_cfg_error(&c, "syntax error"); goto skip; }
        for (;;) {   /* options, then the identity */
            t = da_cfg_token(&c, &s);
            if (t == da_T_NOPASS) r.opts |= da_O_NOPASS;
            else if (t == da_T_PERSIST) r.opts |= da_O_PERSIST;
            else if (t == da_T_KEEPENV) r.opts |= da_O_KEEPENV;
            else if (t == da_T_NOLOG) r.opts |= da_O_NOLOG;
            else if (t == da_T_SETENV) {
                if (da_cfg_token(&c, &s) != da_T_LB) { da_cfg_error(&c, "syntax error"); goto skip; }
                for (;;) {
                    t = da_cfg_token(&c, &s);
                    if (t == da_T_RB) break;
                    if (t == da_T_NL) continue;
                    if (t != da_T_STR) { da_cfg_error(&c, "syntax error"); goto skip; }
                    r.da_env = realloc(r.da_env, (r.nenv + 1) * sizeof *r.da_env);
                    r.da_env[r.nenv++] = s;
                }
            } else break;
            if (!r.permit) { da_cfg_error(&c, "deny takes no options"); goto skip; }
        }
        if ((r.opts & da_O_NOPASS) && (r.opts & da_O_PERSIST)) { da_cfg_error(&c, "can't combine nopass and persist"); goto skip; }
        if (t != da_T_STR) { da_cfg_error(&c, "syntax error"); goto skip; }
        r.ident = s;
        t = da_cfg_token(&c, &s);
        if (t == da_T_AS) {
            if (da_cfg_token(&c, &s) != da_T_STR) { da_cfg_error(&c, "syntax error"); goto skip; }
            r.target = s;
            t = da_cfg_token(&c, &s);
        }
        if (t == da_T_CMD) {
            if (da_cfg_token(&c, &s) != da_T_STR) { da_cfg_error(&c, "syntax error"); goto skip; }
            r.cmd = s;
            t = da_cfg_token(&c, &s);
            if (t == da_T_ARGS) {
                r.hasargs = 1;
                while ((t = da_cfg_token(&c, &s)) == da_T_STR) { r.args = realloc(r.args, (r.nargs + 1) * sizeof *r.args); r.args[r.nargs++] = s; }
            }
        }
        if (t != da_T_NL && t != da_T_EOF) { da_cfg_error(&c, "syntax error"); goto skip; }
        da_rules = realloc(da_rules, (da_nrules + 1) * sizeof *da_rules);
        da_rules[da_nrules++] = r;
        if (t == da_T_EOF) break;
        continue;
    skip:
        while (t != da_T_NL && t != da_T_EOF) t = da_cfg_token(&c, &s);
        if (t == da_T_EOF) break;
    }
    return c.err ? -1 : 0;
}
/* a config file: owned by root:root, a regular file nobody else can write, no links */
static char *da_cfg_read(const char *path, int strict, size_t *len, int *missing)
{
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    struct stat st;
    char *buf;
    size_t n = 0, cap;
    *missing = 0;
    if (fd < 0) { if (errno == ENOENT) *missing = 1; else fprintf(stderr, "doas: %s: %s\n", path, strerror(errno)); return NULL; }
    if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode)) { fprintf(stderr, "doas: %s: not a regular file\n", path); close(fd); return NULL; }
    if (strict) {
        unsigned m = st.st_mode & 07777;
        if (st.st_uid != 0 || st.st_gid != 0) { fprintf(stderr, "doas: %s: not owned by root:root\n", path); close(fd); return NULL; }
        if (m != 0600 && m != 0640 && m != 0400 && m != 0440) { fprintf(stderr, "doas: %s: mode %04o, wants 0600 or 0640\n", path, m); close(fd); return NULL; }
    }
    if (st.st_size > 1 << 20) { fprintf(stderr, "doas: %s: too big\n", path); close(fd); return NULL; }
    cap = (size_t)st.st_size + 1;
    buf = malloc(cap);
    for (;;) {
        ssize_t r;
        if (n + 1 >= cap) { cap *= 2; buf = realloc(buf, cap); }
        r = read(fd, buf + n, cap - n - 1);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        n += r;
    }
    close(fd);
    buf[n] = 0;
    *len = n;
    return buf;
}
static int da_name_cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
/* /etc/doas.conf, then the .conf files of /etc/doas.d in order; at least one of them */
static int da_load_config(void)
{
    size_t len;
    int missing, any = 0;
    char *t = da_cfg_read(da_DOAS_CONF, 1, &len, &missing);
    if (t) { any = 1; if (da_cfg_parse(da_DOAS_CONF, t, len) < 0) return -1; }
    else if (!missing) return -1;
    {
        int dfd = open(da_DOAS_CONFD, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        struct stat st;
        if (dfd >= 0) {
            DIR *d;
            struct dirent *e;
            char **names = NULL;
            int nn = 0, i;
            if (fstat(dfd, &st) < 0 || st.st_uid != 0 || (st.st_mode & 022)) { fprintf(stderr, "doas: %s: must be root's and not writable by others\n", da_DOAS_CONFD); close(dfd); return -1; }
            close(dfd);
            if ((d = opendir(da_DOAS_CONFD))) {
                while ((e = readdir(d))) {
                    size_t l = strlen(e->d_name);
                    if (e->d_name[0] == '.' || l < 6 || strcmp(e->d_name + l - 5, ".conf")) continue;
                    names = realloc(names, (nn + 1) * sizeof *names);
                    names[nn++] = strdup(e->d_name);
                }
                closedir(d);
            }
            if (nn) qsort(names, nn, sizeof *names, da_name_cmp);
            for (i = 0; i < nn; i++) {
                char *p = malloc(strlen(da_DOAS_CONFD) + strlen(names[i]) + 2);
                sprintf(p, "%s/%s", da_DOAS_CONFD, names[i]);
                if (!(t = da_cfg_read(p, 1, &len, &missing))) { if (!missing) return -1; continue; }
                any = 1;
                if (da_cfg_parse(p, t, len) < 0) return -1;
            }
        }
    }
    if (!any) { fprintf(stderr, "doas: no %s\n", da_DOAS_CONF); return -1; }
    return 0;
}

/* ---- users and groups ---- */

struct da_user { char *name, *dir, *shell, *passwd; uid_t uid; gid_t gid; };
static int da_user_from(struct passwd *pw, struct da_user *u)
{
    if (!pw) return -1;
    u->name = strdup(pw->pw_name); u->dir = strdup(pw->pw_dir); u->shell = strdup(pw->pw_shell && *pw->pw_shell ? pw->pw_shell : "/bin/sh");
    u->passwd = strdup(pw->pw_passwd ? pw->pw_passwd : "");
    u->uid = pw->pw_uid; u->gid = pw->pw_gid;
    return 0;
}
static int da_parse_id(const char *s, unsigned long *out)
{
    char *e;
    if (!*s || !isdigit((unsigned char)*s)) return -1;
    *out = strtoul(s, &e, 10);
    return *e || *out > 0xfffffffeUL ? -1 : 0;
}
static int da_user_by(const char *s, struct da_user *u)
{
    unsigned long id;
    if (!da_user_from(getpwnam(s), u)) return 0;
    if (!da_parse_id(s, &id)) return da_user_from(getpwuid((uid_t)id), u);
    return -1;
}
/* every group with name as a member, and its own: what initgroups gives */
static gid_t *da_groups_of(const char *name, gid_t gid, int *n)
{
    size_t len;
    int missing, k;
    gid_t *g = malloc(sizeof *g);
    char *t = NULL, *line, *next;
    *n = 0;
    g[(*n)++] = gid;
    {
        int fd = open("/etc/group", O_RDONLY | O_CLOEXEC);
        struct stat st;
        (void)missing;
        if (fd >= 0 && fstat(fd, &st) == 0) {
            t = malloc((size_t)st.st_size + 1);
            len = 0;
            for (;;) { ssize_t r = read(fd, t + len, (size_t)st.st_size - len); if (r <= 0) break; len += r; if (len >= (size_t)st.st_size) break; }
            t[len] = 0;
        }
        if (fd >= 0) close(fd);
    }
    if (!t) return g;
    for (line = t; line && *line; line = next) {
        char *f[4], *mem, *m;
        int i;
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        for (i = 0, f[0] = line; i < 3; i++) { char *c = strchr(f[i], ':'); if (!c) break; *c = 0; f[i + 1] = c + 1; }
        if (i < 3) continue;
        mem = f[3];
        for (m = strtok(mem, ","); m; m = strtok(NULL, ",")) {
            if (strcmp(m, name)) continue;
            {
                unsigned long id;
                if (da_parse_id(f[2], &id)) break;
                for (k = 0; k < *n; k++) if (g[k] == (gid_t)id) break;
                if (k == *n) { g = realloc(g, (*n + 1) * sizeof *g); g[(*n)++] = (gid_t)id; }
            }
            break;
        }
    }
    free(t);
    return g;
}

/* ---- rules ---- */

static int da_ident_matches(const char *ident, uid_t uid, gid_t *groups, int ng)
{
    unsigned long id;
    int i;
    if (ident[0] == ':') {
        struct group *gr = getgrnam(ident + 1);
        gid_t want;
        if (gr) want = gr->gr_gid;
        else if (!da_parse_id(ident + 1, &id)) want = (gid_t)id;
        else return 0;
        for (i = 0; i < ng; i++) if (groups[i] == want) return 1;
        return 0;
    }
    {
        struct passwd *pw = getpwnam(ident);
        if (pw) return pw->pw_uid == uid;
        return !da_parse_id(ident, &id) && (uid_t)id == uid;
    }
}
static int da_target_matches(const char *target, uid_t t)
{
    struct passwd *pw;
    unsigned long id;
    if (!target) target = "root";
    if ((pw = getpwnam(target))) return pw->pw_uid == t;
    return !da_parse_id(target, &id) && (uid_t)id == t;
}
/* the last rule that matches decides */
static struct da_rule *da_match(uid_t uid, gid_t *groups, int ng, uid_t target, const char *cmd, char **args, int nargs)
{
    struct da_rule *last = NULL;
    int i, k;
    for (i = 0; i < da_nrules; i++) {
        struct da_rule *r = &da_rules[i];
        if (!da_ident_matches(r->ident, uid, groups, ng)) continue;
        if (!da_target_matches(r->target, target)) continue;
        if (r->cmd) {
            if (strcmp(r->cmd, cmd)) continue;
            if (r->hasargs) {
                if (r->nargs != nargs) continue;
                for (k = 0; k < nargs; k++) if (strcmp(r->args[k], args[k])) break;
                if (k < nargs) continue;
            }
        }
        last = r;
    }
    return last;
}

/* ---- log ---- */

static void da_dlog(int pri, const char *fmt, ...)
{
    char msg[1024], line[1200];
    struct sockaddr_un sa;
    va_list ap;
    int fd, n;
    va_start(ap, fmt); vsnprintf(msg, sizeof msg, fmt, ap); va_end(ap);
    n = snprintf(line, sizeof line, "<%d>doas[%d]: %s", (10 << 3) | pri, (int)getpid(), msg);   /* authpriv */
    if ((fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0)) < 0) return;
    memset(&sa, 0, sizeof sa);
    sa.sun_family = AF_UNIX;
    strcpy(sa.sun_path, da_DOAS_LOG);
    sendto(fd, line, n, 0, (struct sockaddr *)&sa, sizeof sa);
    close(fd);
}

/* ---- persist: a timestamp in /run/doas for this terminal's session ---- */

static int da_ts_name(char *out, size_t n, uid_t uid)
{
    char buf[1024], path[64], *p;
    unsigned long tty = 0;
    unsigned long long start = 0;
    pid_t sid = getsid(0);
    int fd, i;
    ssize_t r;
    /* the controlling terminal: field 7 of /proc/self/stat */
    if ((fd = open("/proc/self/stat", O_RDONLY | O_CLOEXEC)) < 0) return -1;
    r = read(fd, buf, sizeof buf - 1); close(fd);
    if (r <= 0) return -1;
    buf[r] = 0;
    if (!(p = strrchr(buf, ')'))) return -1;
    for (i = 2; i < 7 && p; i++) p = strchr(p + 1, ' ');
    if (!p) return -1;
    tty = strtoul(p + 1, NULL, 10);
    if (!tty || sid <= 0) return -1;
    /* when the session leader started, so a new session with the same number is another session */
    snprintf(path, sizeof path, "/proc/%d/stat", (int)sid);
    if ((fd = open(path, O_RDONLY | O_CLOEXEC)) < 0) return -1;
    r = read(fd, buf, sizeof buf - 1); close(fd);
    if (r <= 0) return -1;
    buf[r] = 0;
    if (!(p = strrchr(buf, ')'))) return -1;
    for (i = 2; i < 22 && p; i++) p = strchr(p + 1, ' ');
    if (!p) return -1;
    start = strtoull(p + 1, NULL, 10);
    snprintf(out, n, "%u-%lu-%d-%llu", (unsigned)uid, tty, (int)sid, start);
    return 0;
}
static int da_boot_id(char *out)
{
    int fd = open("/proc/sys/kernel/random/boot_id", O_RDONLY | O_CLOEXEC);
    ssize_t r;
    if (fd < 0) return -1;
    r = read(fd, out, 36); close(fd);
    if (r != 36) return -1;
    out[36] = 0;
    return 0;
}
static long long da_boottime(void) { struct timespec ts; if (clock_gettime(CLOCK_BOOTTIME, &ts) < 0) return -1; return ts.tv_sec; }
static int da_ts_dir(void)
{
    struct stat st;
    int fd;
    if (mkdir(da_DOAS_TSDIR, 0700) < 0 && errno != EEXIST) return -1;
    if ((fd = open(da_DOAS_TSDIR, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)) < 0) return -1;
    if (fstat(fd, &st) < 0 || st.st_uid != 0 || (st.st_mode & 077)) { close(fd); return -1; }
    return fd;
}
static int da_ts_valid(uid_t uid)
{
    char name[128], b[96], id[37];
    int dfd, fd, ok = 0;
    struct stat st;
    if (da_ts_name(name, sizeof name, uid) < 0 || da_boot_id(id) < 0 || (dfd = da_ts_dir()) < 0) return 0;
    fd = openat(dfd, name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    close(dfd);
    if (fd < 0) return 0;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == 0 && !(st.st_mode & 077)) {
        ssize_t r = read(fd, b, sizeof b - 1);
        if (r > 37) {
            long long t, now = da_boottime();
            b[r] = 0;
            t = strtoll(b + 37, NULL, 10);
            if (!strncmp(b, id, 36) && b[36] == ' ' && now >= t && now - t < da_DOAS_PERSIST_SECS) ok = 1;
        }
    }
    close(fd);
    return ok;
}
static void da_ts_set(uid_t uid)
{
    char name[128], tmp[160], id[37], b[96];
    int dfd, fd, n;
    if (da_ts_name(name, sizeof name, uid) < 0 || da_boot_id(id) < 0 || (dfd = da_ts_dir()) < 0) return;
    snprintf(tmp, sizeof tmp, ".%s.%d", name, (int)getpid());
    fd = openat(dfd, tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd >= 0) {
        n = snprintf(b, sizeof b, "%s %lld\n", id, da_boottime());
        if (write(fd, b, n) == n && renameat(dfd, tmp, dfd, name) == 0) ;
        else unlinkat(dfd, tmp, 0);
        close(fd);
    }
    close(dfd);
}
static void da_ts_clear(uid_t uid)
{
    char name[128];
    int dfd;
    if (da_ts_name(name, sizeof name, uid) < 0 || (dfd = da_ts_dir()) < 0) return;
    unlinkat(dfd, name, 0);
    close(dfd);
}

/* ---- the password ---- */

static volatile int da_got_sig;
static void da_on_sig(int s) { da_got_sig = s; }
static char *da_read_password(const char *prompt)
{
    struct termios old, t;
    struct sigaction sa, o[5];
    static const int sigs[5] = { SIGINT, SIGHUP, SIGQUIT, SIGTERM, SIGTSTP };
    char *buf = malloc(1024);
    size_t n = 0;
    int fd = open("/dev/tty", O_RDWR | O_NOCTTY | O_CLOEXEC), i, echo_off = 0;
    if (fd < 0) { free(buf); return NULL; }
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = da_on_sig;
    for (i = 0; i < 5; i++) sigaction(sigs[i], &sa, &o[i]);
    if (tcgetattr(fd, &old) == 0) { t = old; t.c_lflag &= ~(ECHO | ECHONL); t.c_lflag |= ICANON; tcsetattr(fd, TCSAFLUSH, &t); echo_off = 1; }
    write(fd, prompt, strlen(prompt));
    for (;;) {
        char c;
        ssize_t r = read(fd, &c, 1);
        if (r < 0 && errno == EINTR && !da_got_sig) continue;
        if (r <= 0 || da_got_sig || c == '\n' || c == '\r') break;
        if (n < 1023) buf[n++] = c;
    }
    buf[n] = 0;
    if (echo_off) tcsetattr(fd, TCSAFLUSH, &old);
    write(fd, "\n", 1);
    close(fd);
    for (i = 0; i < 5; i++) sigaction(sigs[i], &o[i], NULL);
    if (da_got_sig) { da_wipe(buf, 1024); free(buf); kill(getpid(), da_got_sig); _exit(1); }
    return buf;
}
/* the hash of the user's password: /etc/shadow, or passwd when there is none */
static char *da_stored_hash(struct da_user *u)
{
    int fd = open(da_DOAS_SHADOW, O_RDONLY | O_CLOEXEC);
    char *res = NULL;
    if (fd >= 0) {
        struct stat st;
        if (fstat(fd, &st) == 0 && st.st_size < (1 << 24)) {
            char *t = malloc((size_t)st.st_size + 1), *line, *next;
            size_t len = 0;
            for (;;) { ssize_t r = read(fd, t + len, (size_t)st.st_size - len); if (r <= 0) break; len += r; if (len >= (size_t)st.st_size) break; }
            t[len] = 0;
            for (line = t; line && *line; line = next) {
                char *c1, *c2;
                next = strchr(line, '\n');
                if (next) *next++ = 0;
                if (!(c1 = strchr(line, ':'))) continue;
                *c1 = 0;
                if (strcmp(line, u->name)) continue;
                if ((c2 = strchr(c1 + 1, ':'))) *c2 = 0;
                res = strdup(c1 + 1);
                break;
            }
            da_wipe(t, len); free(t);
        }
        close(fd);
    }
    if (!res && u->passwd[0] == '$') res = strdup(u->passwd);
    return res;
}
static int da_authenticate(struct da_user *u)
{
    char prompt[160], host[65], out[256], *pw, *hash, *h;
    int ok = 0;
    size_t a, b, i;
    unsigned char diff = 0;
    if (gethostname(host, sizeof host) < 0) strcpy(host, "?");
    host[sizeof host - 1] = 0;
    host[strcspn(host, ".")] = 0;
    snprintf(prompt, sizeof prompt, "doas (%.32s@%.32s) password: ", u->name, host);
    if (!(pw = da_read_password(prompt))) return -1;
    hash = da_stored_hash(u);
    /* a locked account (! or *), or no password at all: no way in */
    if (hash && hash[0] == '$' && (h = da_pw_crypt(pw, hash, out, sizeof out))) {
        a = strlen(h); b = strlen(hash);
        diff = a != b;
        for (i = 0; i < a && i < b; i++) diff |= (unsigned char)(h[i] ^ hash[i]);
        ok = !diff;
    }
    da_wipe(pw, strlen(pw)); free(pw);
    da_wipe(out, sizeof out);
    if (hash) { da_wipe(hash, strlen(hash)); free(hash); }
    return ok;
}

/* ---- the environment of the command ---- */

struct da_env { char **v; int n; };
static void da_env_set(struct da_env *e, const char *name, const char *val)
{
    size_t l = strlen(name);
    int i;
    char *s;
    if (!val) return;
    s = malloc(l + strlen(val) + 2);
    sprintf(s, "%s=%s", name, val);
    for (i = 0; i < e->n; i++) if (!strncmp(e->v[i], name, l) && e->v[i][l] == '=') { e->v[i] = s; return; }
    e->v = realloc(e->v, (e->n + 2) * sizeof *e->v);
    e->v[e->n++] = s; e->v[e->n] = NULL;
}
static void da_env_unset(struct da_env *e, const char *name)
{
    size_t l = strlen(name);
    int i;
    for (i = 0; i < e->n; i++) if (!strncmp(e->v[i], name, l) && e->v[i][l] == '=') { e->v[i] = e->v[--e->n]; e->v[e->n] = NULL; return; }
}
static char **da_make_env(struct da_rule *r, struct da_user *me, struct da_user *t, const char *userpath)
{
    struct da_env e = { NULL, 0 };
    static const char *const keep[] = { "DISPLAY", "WAYLAND_DISPLAY", "TERM", NULL };
    int i;
    e.v = calloc(1, sizeof *e.v);
    if (r->opts & da_O_KEEPENV) {
        for (i = 0; environ[i]; i++) {
            char *eq = strchr(environ[i], '=');
            if (eq) { char *n = strndup(environ[i], eq - environ[i]); da_env_set(&e, n, eq + 1); free(n); }
        }
    }
    for (i = 0; keep[i]; i++) da_env_set(&e, keep[i], getenv(keep[i]));
    /* a rule limited to one command gets the safe PATH: the user's could run their programs as the target */
    if (r->cmd) da_env_set(&e, "PATH", da_DOAS_SAFEPATH);
    else da_env_set(&e, "PATH", userpath && *userpath ? userpath : da_DOAS_SAFEPATH);
    da_env_set(&e, "DOAS_USER", me->name);
    da_env_set(&e, "HOME", t->dir);
    da_env_set(&e, "LOGNAME", t->name);
    da_env_set(&e, "USER", t->name);
    da_env_set(&e, "SHELL", t->shell);
    for (i = 0; i < r->nenv; i++) {
        const char *s = r->da_env[i], *eq = strchr(s, '=');
        if (s[0] == '-') { da_env_unset(&e, s + 1); continue; }
        if (!eq) { da_env_set(&e, s, getenv(s)); if (!getenv(s)) da_env_unset(&e, s); continue; }
        {
            char *name = strndup(s, eq - s);
            const char *val = eq + 1;
            if (val[0] == '$') { val = getenv(val + 1); if (!val) { da_env_unset(&e, name); free(name); continue; } }
            da_env_set(&e, name, val);
            free(name);
        }
    }
    return e.v;
}

/* ---- main ---- */

static __attribute__((noreturn)) void da_usage(void)
{
    fprintf(stderr, "usage: doas [-Lns] [-C config] [-u user] command [arg ...]\n");
    exit(1);
}
static int da_find_exec(const char *cmd, const char *path, char *out, size_t n)
{
    const char *p, *e;
    if (strchr(cmd, '/')) { snprintf(out, n, "%s", cmd); return 0; }
    for (p = path;; p = e + 1) {
        struct stat st;
        e = strchr(p, ':'); if (!e) e = p + strlen(p);
        if (e > p) {
            snprintf(out, n, "%.*s/%s", (int)(e - p), p, cmd);
            if (stat(out, &st) == 0 && S_ISREG(st.st_mode) && access(out, X_OK) == 0) return 0;
        }
        if (!*e) break;
    }
    return -1;
}

static int t_doas(int argc, char **argv)
{
    const char *conf = NULL, *target_name = "root", *userpath;
    int sflag = 0, nflag = 0, Lflag = 0, i, ng, nargs;
    uid_t uid = getuid();
    gid_t gid = getgid(), groups[256], *tgroups;
    struct da_user me, target;
    struct da_rule *r;
    char **cmdargv, path[4096], cwd[4096];
    char *shargv[2];
    mode_t mask;

    /* 0, 1 and 2 open: nothing of ours may land on them */
    for (i = 0; i < 3; i++) if (fcntl(i, F_GETFD, 0) < 0) { int fd = open("/dev/null", O_RDWR); if (fd != i) _exit(1); }

    for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        const char *a = argv[i] + 1;
        if (!strcmp(argv[i], "--")) { i++; break; }
        for (; *a; a++) {
            switch (*a) {
            case 'C': case 'u': {
                const char *v = a[1] ? a + 1 : (i + 1 < argc ? argv[++i] : NULL);
                if (!v) da_usage();
                if (*a == 'C') conf = v; else target_name = v;
                goto nextarg;
            }
            case 'L': Lflag = 1; break;
            case 'n': nflag = 1; break;
            case 's': sflag = 1; break;
            default: da_usage();
            }
        }
    nextarg:;
    }
    cmdargv = argv + i;
    nargs = argc - i;

    if (conf && (sflag || Lflag || nflag)) da_usage();
    if (conf) {
        /* only check: as the user, so this reads nothing the user could not */
        size_t len;
        int missing;
        char *t;
        if (setresgid(gid, gid, gid) < 0 || setresuid(uid, uid, uid) < 0) { fprintf(stderr, "doas: cannot drop privileges\n"); return 1; }
        if (!(t = da_cfg_read(conf, 0, &len, &missing))) { if (missing) fprintf(stderr, "doas: %s: %s\n", conf, strerror(ENOENT)); return 1; }
        if (da_cfg_parse(conf, t, len) < 0) return 1;
        if (!nargs) return 0;
        if (da_user_by(target_name, &target) < 0) { fprintf(stderr, "doas: unknown user %s\n", target_name); return 1; }
        ng = getgroups(255, groups);
        if (ng < 0) ng = 0;
        groups[ng++] = gid;
        r = da_match(uid, groups, ng, target.uid, cmdargv[0], cmdargv + 1, nargs - 1);
        if (r && r->permit) { printf("permit%s\n", (r->opts & da_O_NOPASS) ? " nopass" : ""); return 0; }
        printf("deny\n");
        return 1;
    }

    if (geteuid() != 0) { fprintf(stderr, "doas: not installed setuid root\n"); return 1; }
    if (setresgid(-1, 0, -1) < 0) { fprintf(stderr, "doas: cannot take group root\n"); return 1; }   /* what we make is root:root */
    if (da_user_from(getpwuid(uid), &me) < 0) { fprintf(stderr, "doas: who are you?\n"); return 1; }
    if (Lflag) { if (nargs || sflag) da_usage(); da_ts_clear(uid); return 0; }
    if (sflag) {
        const char *sh = getenv("SHELL");
        if (nargs) da_usage();
        shargv[0] = (char *)(sh && *sh ? sh : me.shell); shargv[1] = NULL;
        cmdargv = shargv; nargs = 1;
    }
    if (!nargs) da_usage();
    if (da_user_by(target_name, &target) < 0) { fprintf(stderr, "doas: unknown user %s\n", target_name); return 1; }
    if (da_load_config() < 0) return 1;

    ng = getgroups(255, groups);
    if (ng < 0) ng = 0;
    groups[ng++] = gid;
    r = da_match(uid, groups, ng, target.uid, cmdargv[0], cmdargv + 1, nargs - 1);
    if (!r || !r->permit) {
        da_dlog(5, "command not permitted for %s: %s", me.name, cmdargv[0]);
        fprintf(stderr, "doas: Operation not permitted\n");
        return 1;
    }
    if (!(r->opts & da_O_NOPASS)) {
        int persisted = (r->opts & da_O_PERSIST) && da_ts_valid(uid);
        if (!persisted) {
            if (nflag) { fprintf(stderr, "doas: Authentication required\n"); return 1; }
            int a = da_authenticate(&me);
            if (a < 0) { fprintf(stderr, "doas: a tty is required\n"); return 1; }
            if (!a) {
                da_dlog(5, "failed auth for %s", me.name);
                sleep(2);
                fprintf(stderr, "doas: Authentication failed\n");
                return 1;
            }
            if (r->opts & da_O_PERSIST) da_ts_set(uid);
        }
    }
    userpath = getenv("PATH");
    {
        char **envp = da_make_env(r, &me, &target, userpath);
        const char *lookpath = r->cmd ? da_DOAS_SAFEPATH : (userpath && *userpath ? userpath : da_DOAS_SAFEPATH);
        if (!getcwd(cwd, sizeof cwd)) strcpy(cwd, "(failed)");
        if (!(r->opts & da_O_NOLOG)) {
            char line[512];
            size_t k = 0;
            int a;
            line[0] = 0;
            for (a = 0; a < nargs && k < sizeof line - 2; a++) k += snprintf(line + k, sizeof line - k, "%s%s", a ? " " : "", cmdargv[a]);
            da_dlog(6, "%s ran command %s as %s from %s", me.name, line, target.name, cwd);
        }
        /* become the target: groups, then the group, then the user, and check it took */
        tgroups = da_groups_of(target.name, target.gid, &ng);
        if (setgroups(ng, tgroups) < 0 || setresgid(target.gid, target.gid, target.gid) < 0 || setresuid(target.uid, target.uid, target.uid) < 0) {
            fprintf(stderr, "doas: cannot become %s: %s\n", target.name, strerror(errno));
            return 1;
        }
        if ((uid_t)getuid() != target.uid || (uid_t)geteuid() != target.uid || (gid_t)getgid() != target.gid || (gid_t)getegid() != target.gid) { fprintf(stderr, "doas: cannot become %s\n", target.name); return 1; }
        if (target.uid != 0 && (setresuid(0, 0, 0) == 0)) { fprintf(stderr, "doas: privileges were not dropped\n"); return 1; }
        mask = umask(0); umask(mask);
        if (da_find_exec(cmdargv[0], lookpath, path, sizeof path) < 0) { fprintf(stderr, "doas: %s: command not found\n", cmdargv[0]); return 1; }
        execve(path, cmdargv, envp);
        fprintf(stderr, "doas: %s: %s\n", cmdargv[0], strerror(errno));
        return errno == ENOENT ? 127 : 126;
    }
}

/* ==== sh: the shell ==== */
/* a POSIX shell in rifle. words are kept as their source text in the tree and expanded when they run, the way the
 * standard describes it: tilde, parameters, command substitution and arithmetic, then field splitting, pathnames and
 * quote removal. the tools of rifle run without an exec when PATH finds rifle itself; echo, printf, test, true and
 * false run in the shell's own process. not installed as sh by rifle --install: link it by hand to try it. */

/* ---- strings ---- */

struct shbuf { char *s; size_t n, cap; };
static void sb_grow(struct shbuf *b, size_t more)
{
    if (b->n + more + 1 > b->cap) { b->cap = (b->n + more + 1) * 2 + 32; b->s = xrealloc(b->s, b->cap); }
}
static void sb_addn(struct shbuf *b, const char *s, size_t n) { sb_grow(b, n); memcpy(b->s + b->n, s, n); b->n += n; b->s[b->n] = 0; }
static void sb_adds(struct shbuf *b, const char *s) { sb_addn(b, s, strlen(s)); }
static void sb_addc(struct shbuf *b, int c) { sb_grow(b, 1); b->s[b->n++] = (char)c; b->s[b->n] = 0; }
static char *sb_str(struct shbuf *b) { if (!b->s) { b->s = xmalloc(1); b->s[0] = 0; b->cap = 1; } return b->s; }
static char *sb_take(struct shbuf *b) { char *s = sb_str(b); b->s = NULL; b->n = b->cap = 0; return s; }
static char *xstrndup(const char *s, size_t n) { char *d = xmalloc(n + 1); memcpy(d, s, n); d[n] = 0; return d; }
static void sb_addq(struct shbuf *b, const char *s)    /* s in single quotes, for set, export -p, alias and trap */
{
    sb_addc(b, '\'');
    for (; *s; s++) { if (*s == '\'') sb_adds(b, "'\\''"); else sb_addc(b, *s); }
    sb_addc(b, '\'');
}

/* ---- the shell's state ---- */

#define V_EXPORT 1
#define V_RO 2
struct var { struct var *next; char *name; char *val; int flags; };   /* val NULL: unset, kept for its flags */
static struct var *sh_vars[128];
static char **sh_pos;                  /* $1... */
static int sh_npos;
static char *sh_arg0 = "sh";
static int sh_status;                  /* $? */
static long sh_lastbg;                 /* $! */
static int sh_interactive, sh_login, sh_inchild, sh_rootpid;
static int sh_funcdepth, sh_loopdepth, sh_dotdepth, sh_noerrexit;
enum { SKIP_NONE, SKIP_BREAK, SKIP_CONT, SKIP_RET };
static int sh_skip, sh_skipn;
static int sh_cmdsubst_status;
static const char *sh_name = "sh";     /* for messages */
static int sh_lineno;
static char *sh_curtext;               /* the command being run, for jobs */
static struct stat sh_self;            /* rifle itself: a command that turns out to be it runs without an exec */
static char sh_selfpath[PATH_MAX];

/* options: the letters of $- */
static const char sh_optletters[] = "aCefhimnuvxb";
static const char *const sh_optnames[] = { "allexport", "noclobber", "errexit", "noglob", "hashall", "interactive", "monitor",
    "noexec", "nounset", "verbose", "xtrace", "notify" };
static int sh_opt[16];
enum { O_a, O_C, O_e, O_f, O_h, O_i, O_m, O_n, O_u, O_v, O_x, O_b };
static int sh_pipefail, sh_ignoreeof;

static void sh_err(const char *fmt, ...)
{
    va_list ap;
    fflush(stdout);
    if (sh_interactive || !sh_lineno) fprintf(stderr, "%s: ", sh_name);
    else fprintf(stderr, "%s: line %d: ", sh_name, sh_lineno);
    va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
}

static __attribute__((noreturn)) void sh_exit(int st);
static __attribute__((noreturn)) void sh_abort(int st);

/* ---- variables ---- */

static unsigned sh_hash(const char *s, size_t n) { unsigned h = 5381; while (n--) h = h * 33 + (unsigned char)*s++; return h % 128; }
static int sh_isname(const char *s, size_t n)
{
    size_t i;
    if (!n || !(isalpha((unsigned char)s[0]) || s[0] == '_')) return 0;
    for (i = 1; i < n; i++) if (!(isalnum((unsigned char)s[i]) || s[i] == '_')) return 0;
    return 1;
}
static size_t sh_namelen(const char *s) { size_t n = 0; if (!(isalpha((unsigned char)*s) || *s == '_')) return 0; while (isalnum((unsigned char)s[n]) || s[n] == '_') n++; return n; }
static struct var *var_lookup(const char *name, size_t n)
{
    struct var *v;
    for (v = sh_vars[sh_hash(name, n)]; v; v = v->next) if (!strncmp(v->name, name, n) && !v->name[n]) return v;
    return NULL;
}
static const char *var_get(const char *name) { struct var *v = var_lookup(name, strlen(name)); return v ? v->val : NULL; }
static struct var *var_make(const char *name, size_t n)
{
    struct var *v = var_lookup(name, n);
    unsigned h;
    if (v) return v;
    v = xmalloc(sizeof *v);
    v->name = xstrndup(name, n); v->val = NULL; v->flags = 0;
    h = sh_hash(name, n); v->next = sh_vars[h]; sh_vars[h] = v;
    return v;
}
static int sh_getopts_pos;
static int var_set(const char *name, const char *val, int flags)
{
    struct var *v = var_make(name, strlen(name));
    if (v->flags & V_RO) { sh_err("%s: readonly variable", name); return -1; }
    if (val != v->val) { free(v->val); v->val = val ? xstrdup(val) : NULL; }
    v->flags |= flags;
    if (sh_opt[O_a]) v->flags |= V_EXPORT;
    if (!strcmp(name, "OPTIND")) sh_getopts_pos = 0;
    return 0;
}
static int var_unset(const char *name)
{
    struct var *v = var_lookup(name, strlen(name));
    if (!v) return 0;
    if (v->flags & V_RO) { sh_err("%s: readonly variable", name); return -1; }
    free(v->val); v->val = NULL; v->flags = 0;
    return 0;
}
static int var_cmp(const void *a, const void *b) { return strcmp((*(struct var *const *)a)->name, (*(struct var *const *)b)->name); }
static struct var **var_sorted(int *np)
{
    struct var **a = NULL, *v;
    int n = 0, i;
    for (i = 0; i < 128; i++) for (v = sh_vars[i]; v; v = v->next) { a = xrealloc(a, (n + 1) * sizeof *a); a[n++] = v; }
    qsort(a, n, sizeof *a, var_cmp);
    *np = n;
    return a;
}
/* the environment of a command: exported variables, then the ones given in front of it */
static char **var_environ(char **extra, int nextra)
{
    char **env = NULL;
    int n = 0, i, j;
    struct var *v;
    for (i = 0; i < 128; i++)
        for (v = sh_vars[i]; v; v = v->next) {
            if (!(v->flags & V_EXPORT) || !v->val) continue;
            for (j = 0; j < nextra; j++) { size_t l = strcspn(extra[j], "="); if (!strncmp(extra[j], v->name, l) && !v->name[l]) break; }
            if (j < nextra) continue;
            env = xrealloc(env, (n + 2) * sizeof *env);
            env[n] = xmalloc(strlen(v->name) + strlen(v->val) + 2);
            sprintf(env[n++], "%s=%s", v->name, v->val);
        }
    env = xrealloc(env, (n + nextra + 1) * sizeof *env);
    for (j = 0; j < nextra; j++) env[n++] = extra[j];
    env[n] = NULL;
    return env;
}

/* local variables of the running functions, put back when they return */
struct saved { struct saved *next; char *name; char *val; int flags; };
struct frame { struct frame *up; struct saved *locals; };
static struct frame *sh_frame;
static void var_local(const char *name)
{
    struct saved *s;
    struct var *v;
    for (s = sh_frame->locals; s; s = s->next) if (!strcmp(s->name, name)) return;
    v = var_make(name, strlen(name));
    s = xmalloc(sizeof *s);
    s->name = xstrdup(name); s->val = v->val ? xstrdup(v->val) : NULL; s->flags = v->flags;
    s->next = sh_frame->locals; sh_frame->locals = s;
    free(v->val); v->val = NULL;
}
static void frame_pop(void)
{
    struct frame *f = sh_frame;
    struct saved *s, *n;
    for (s = f->locals; s; s = n) {
        struct var *v = var_make(s->name, strlen(s->name));
        n = s->next;
        free(v->val); v->val = s->val; v->flags = s->flags;
        free(s->name); free(s);
    }
    sh_frame = f->up;
    free(f);
}

/* ---- the tree ---- */

enum { N_CMD, N_PIPE, N_AND, N_OR, N_SEQ, N_BG, N_NOT, N_SUB, N_GROUP, N_IF, N_WHILE, N_UNTIL, N_FOR, N_CASE, N_FUNC };
enum { R_IN, R_OUT, R_APP, R_CLOB, R_RW, R_DUPIN, R_DUPOUT, R_HERE };
struct redir { struct redir *next; int fd, op, quoted, strip; char *word; char *body; };
struct citem { struct citem *next; char **pats; int npats; struct node *body; int fall; };
struct node {
    int type, line;
    struct arena *arena;
    struct node *a, *b, *c;
    char **argv; int argc;             /* the words of a command; for: the list, argc -1 for "$@" */
    char **asg; int nasg;              /* NAME=value in front of a command */
    struct redir *redir;
    struct node **kids; int nkids;     /* a pipeline */
    char *name;                        /* for, case, a function */
    struct citem *items;
};
/* what one parse allocates, freed together once its commands have run; kept when a function lives in it */
struct arena { void **p; size_t n, cap; int keep, dead; };   /* keep: functions and calls using it */
static struct arena *sh_arena;
static void *parena_add(void *p)
{
    struct arena *a = sh_arena;
    if (!a) return p;
    if (a->n == a->cap) { a->cap = a->cap * 2 + 64; a->p = xrealloc(a->p, a->cap * sizeof *a->p); }
    a->p[a->n++] = p;
    return p;
}
static void *pmalloc(size_t n) { return parena_add(xmalloc(n)); }
static char *pstrndup(const char *s, size_t n) { return parena_add(xstrndup(s, n)); }
static void *prealloc(void *old, size_t n)
{
    void *p;
    size_t i;
    if (!old) return pmalloc(n);
    p = xrealloc(old, n);
    if (sh_arena) for (i = sh_arena->n; i-- > 0;) if (sh_arena->p[i] == old) { sh_arena->p[i] = p; break; }
    return p;
}
static struct arena *arena_new(void) { struct arena *a = xmalloc(sizeof *a); memset(a, 0, sizeof *a); return a; }
static void arena_release(struct arena *a)
{
    size_t i;
    for (i = 0; i < a->n; i++) free(a->p[i]);
    free(a->p);
    free(a);
}
static void arena_free(struct arena *a) { if (!a) return; a->dead = 1; if (!a->keep) arena_release(a); }
static void arena_ref(struct arena *a) { if (a) a->keep++; }
static void arena_unref(struct arena *a) { if (a && !--a->keep && a->dead) arena_release(a); }
static struct node *node_new(int type, int line) { struct node *n = pmalloc(sizeof *n); memset(n, 0, sizeof *n); n->type = type; n->line = line; n->arena = sh_arena; return n; }

struct func { struct func *next; char *name; struct node *body; struct arena *arena; };
static struct func *sh_funcs;
static struct func *func_find(const char *name) { struct func *f; for (f = sh_funcs; f; f = f->next) if (!strcmp(f->name, name)) return f; return NULL; }

struct alias { struct alias *next; char *name, *val; };
static struct alias *sh_aliases;
static struct alias *alias_find(const char *name, size_t n) { struct alias *a; for (a = sh_aliases; a; a = a->next) if (!strncmp(a->name, name, n) && !a->name[n]) return a; return NULL; }

/* ---- the lexer ---- */

enum { T_EOF, T_NL, T_WORD, T_IONUM, T_AND, T_OR, T_DSEMI, T_SEMIAND, T_SEMI, T_AMP, T_PIPE, T_LP, T_RP,
       T_LT, T_GT, T_DGT, T_DLT, T_DLTDASH, T_LTAND, T_GTAND, T_LTGT, T_CLOB };
struct lex {
    char *buf; size_t len, pos;
    int line, tok, tq, have, tline;
    size_t ts, te;
    int hiteof;                        /* ran into the end of the text: more input might complete it */
    struct redir *hd[64]; int nhd;     /* here-documents whose bodies come after the next newline */
    struct { char *name; size_t s, e; } act[32]; int nact;   /* aliases being read, so one does not expand itself */
    int alias_next, noalias;
    jmp_buf jb; char err[160];
    int depth;
};

static void lx_fail(struct lex *lx, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt); vsnprintf(lx->err, sizeof lx->err, fmt, ap); va_end(ap);
    longjmp(lx->jb, 1);
}
static int lx_at(struct lex *lx, size_t i) { if (i >= lx->len) { lx->hiteof = 1; return -1; } return (unsigned char)lx->buf[i]; }

static void lx_heredocs(struct lex *lx);
static void lx_cmdsubst(struct lex *lx);

/* skips over what follows a $ in a word or in double quotes */
static void lx_dollar(struct lex *lx, int indq);
static void lx_dq(struct lex *lx)       /* at the opening " */
{
    int c;
    lx->pos++;
    for (;;) {
        c = lx_at(lx, lx->pos);
        if (c < 0) lx_fail(lx, "unterminated quoted string");
        if (c == '"') { lx->pos++; return; }
        if (c == '\\') { if (lx_at(lx, lx->pos + 1) == '\n') lx->line++; lx->pos += 2; continue; }
        if (c == '$') { lx_dollar(lx, 1); continue; }
        if (c == '`') {
            lx->pos++;
            for (;;) {
                c = lx_at(lx, lx->pos);
                if (c < 0) lx_fail(lx, "unterminated `");
                if (c == '\\') { lx->pos += 2; continue; }
                if (c == '\n') lx->line++;
                lx->pos++;
                if (c == '`') break;
            }
            continue;
        }
        if (c == '\n') lx->line++;
        lx->pos++;
    }
}
static void lx_dollar(struct lex *lx, int indq)
{
    int c = lx_at(lx, lx->pos + 1);
    if (c == '(') {
        if (lx_at(lx, lx->pos + 2) == '(') {
            /* $(( )): arithmetic, unless the parentheses do not close as )) */
            size_t save = lx->pos;
            int depth = 0, line = lx->line;
            lx->pos += 3;
            for (;;) {
                c = lx_at(lx, lx->pos);
                if (c < 0) lx_fail(lx, "unterminated arithmetic expansion");
                if (c == '(') depth++;
                else if (c == ')') {
                    if (!depth) {
                        if (lx_at(lx, lx->pos + 1) == ')') { lx->pos += 2; return; }
                        break;
                    }
                    depth--;
                } else if (c == '\n') lx->line++;
                else if (c == '\'') break;
                else if (c == '"') { lx_dq(lx); continue; }
                else if (c == '$' && ((c = lx_at(lx, lx->pos + 1)) == '(' || c == '{')) { lx_dollar(lx, 1); continue; }
                else if (c == '`') {
                    lx->pos++;
                    while ((c = lx_at(lx, lx->pos)) != '`') { if (c < 0) lx_fail(lx, "unterminated `"); if (c == '\\') lx->pos++; lx->pos++; }
                }
                lx->pos++;
            }
            lx->pos = save; lx->line = line; lx->hiteof = 0;
        }
        lx->pos += 2;
        lx_cmdsubst(lx);
        return;
    }
    if (c == '{') {
        lx->pos += 2;
        for (;;) {
            c = lx_at(lx, lx->pos);
            if (c < 0) lx_fail(lx, "unterminated ${");
            if (c == '}') { lx->pos++; return; }
            if (c == '\\') { lx->pos += 2; continue; }
            if (c == '\'' && !indq) {
                lx->pos++;
                while ((c = lx_at(lx, lx->pos)) != '\'') { if (c < 0) lx_fail(lx, "unterminated quoted string"); if (c == '\n') lx->line++; lx->pos++; }
                lx->pos++;
                continue;
            }
            if (c == '"') { lx_dq(lx); continue; }
            if (c == '$') { lx_dollar(lx, indq); continue; }
            if (c == '`') {
                lx->pos++;
                while ((c = lx_at(lx, lx->pos)) != '`') { if (c < 0) lx_fail(lx, "unterminated `"); if (c == '\\') lx->pos++; lx->pos++; }
                lx->pos++;
                continue;
            }
            if (c == '\n') lx->line++;
            lx->pos++;
        }
    }
    lx->pos++;
}

static int lx_ismeta(int c) { return c == ' ' || c == '\t' || c == '\n' || c == ';' || c == '&' || c == '|' || c == '(' || c == ')' || c == '<' || c == '>' || c < 0; }

static int lx_scan(struct lex *lx)
{
    int c;
    for (;;) {
        c = lx_at(lx, lx->pos);
        if (c == ' ' || c == '\t' || c == '\r') { lx->pos++; continue; }
        if (c == '\\' && lx_at(lx, lx->pos + 1) == '\n') { lx->pos += 2; lx->line++; continue; }
        if (c == '#') { while ((c = lx_at(lx, lx->pos)) >= 0 && c != '\n') lx->pos++; continue; }
        break;
    }
    lx->ts = lx->pos; lx->tq = 0; lx->tline = lx->line;
    if (c < 0) return T_EOF;
    if (c == '\n') { lx->pos++; lx->line++; lx_heredocs(lx); return T_NL; }
#define LXTWO(a, b, t) if (c == a && lx_at(lx, lx->pos + 1) == b) { lx->pos += 2; return t; }
    LXTWO('&', '&', T_AND) LXTWO('|', '|', T_OR) LXTWO(';', ';', T_DSEMI) LXTWO(';', '&', T_SEMIAND)
    LXTWO('>', '>', T_DGT) LXTWO('<', '&', T_LTAND) LXTWO('>', '&', T_GTAND) LXTWO('<', '>', T_LTGT) LXTWO('>', '|', T_CLOB)
    if (c == '<' && lx_at(lx, lx->pos + 1) == '<') {
        if (lx_at(lx, lx->pos + 2) == '-') { lx->pos += 3; return T_DLTDASH; }
        lx->pos += 2; return T_DLT;
    }
#undef LXTWO
    switch (c) {
    case ';': lx->pos++; return T_SEMI;
    case '&': lx->pos++; return T_AMP;
    case '|': lx->pos++; return T_PIPE;
    case '(': lx->pos++; return T_LP;
    case ')': lx->pos++; return T_RP;
    case '<': lx->pos++; return T_LT;
    case '>': lx->pos++; return T_GT;
    }
    /* a word */
    for (;;) {
        c = lx_at(lx, lx->pos);
        if (lx_ismeta(c)) break;
        if (c == '\\') {
            lx->tq = 1;
            if (lx_at(lx, lx->pos + 1) == '\n') lx->line++;
            lx->pos += lx_at(lx, lx->pos + 1) < 0 ? 1 : 2;
            continue;
        }
        if (c == '\'') {
            lx->tq = 1; lx->pos++;
            while ((c = lx_at(lx, lx->pos)) != '\'') { if (c < 0) lx_fail(lx, "unterminated quoted string"); if (c == '\n') lx->line++; lx->pos++; }
            lx->pos++;
            continue;
        }
        if (c == '"') { lx->tq = 1; lx_dq(lx); continue; }
        if (c == '$') { lx_dollar(lx, 0); continue; }
        if (c == '`') {
            lx->pos++;
            for (;;) {
                c = lx_at(lx, lx->pos);
                if (c < 0) lx_fail(lx, "unterminated `");
                if (c == '\\') { lx->pos += 2; continue; }
                if (c == '\n') lx->line++;
                lx->pos++;
                if (c == '`') break;
            }
            continue;
        }
        lx->pos++;
    }
    lx->te = lx->pos;
    if (!lx->tq) {
        size_t i;
        for (i = lx->ts; i < lx->te && isdigit((unsigned char)lx->buf[i]); i++) ;
        if (i == lx->te && (c == '<' || c == '>')) return T_IONUM;
    }
    return T_WORD;
}
static int peek(struct lex *lx)
{
    if (!lx->have) { lx->tok = lx_scan(lx); if (lx->tok != T_WORD && lx->tok != T_IONUM) lx->te = lx->pos; lx->have = 1; }
    return lx->tok;
}
static void next(struct lex *lx) { peek(lx); lx->have = 0; }
static char *tok_text(struct lex *lx) { return pstrndup(lx->buf + lx->ts, lx->te - lx->ts); }
static int is_kw(struct lex *lx, const char *kw) { return peek(lx) == T_WORD && !lx->tq && lx->te - lx->ts == strlen(kw) && !strncmp(lx->buf + lx->ts, kw, lx->te - lx->ts); }
static const char *const sh_keywords[] = { "if", "then", "else", "elif", "fi", "do", "done", "case", "esac", "while", "until", "for", "{", "}", "!", "in", NULL };
static int is_keyword(const char *s) { int i; for (i = 0; sh_keywords[i]; i++) if (!strcmp(s, sh_keywords[i])) return 1; return 0; }

static const char *tok_name(struct lex *lx)
{
    static char b[64];
    static const char *const names[] = { "end of file", "newline", "", "", "&&", "||", ";;", ";&", ";", "&", "|", "(", ")", "<", ">", ">>", "<<", "<<-", "<&", ">&", "<>", ">|" };
    if (lx->tok == T_WORD || lx->tok == T_IONUM) { snprintf(b, sizeof b, "%.*s", (int)(lx->te - lx->ts > 40 ? 40 : lx->te - lx->ts), lx->buf + lx->ts); return b; }
    return names[lx->tok];
}
static __attribute__((noreturn)) void unexpected(struct lex *lx)
{
    peek(lx);
    lx_fail(lx, "syntax error near unexpected token `%s'", tok_name(lx));
    for (;;) ;
}

/* here-document bodies: read after the newline that ends their command */
static void lx_heredocs(struct lex *lx)
{
    int i;
    for (i = 0; i < lx->nhd; i++) {
        struct redir *r = lx->hd[i];
        struct shbuf b = { 0 };
        const char *d = r->word;
        for (;;) {
            size_t s = lx->pos, e, ls;
            int c;
            if (s >= lx->len) { lx->hiteof = 1; break; }
            while ((c = lx_at(lx, lx->pos)) >= 0 && c != '\n') lx->pos++;
            e = lx->pos;
            if (c == '\n') { lx->pos++; lx->line++; }
            ls = s;
            if (r->strip) while (ls < e && lx->buf[ls] == '\t') ls++;
            if (e - ls == strlen(d) && !strncmp(lx->buf + ls, d, e - ls)) break;
            sb_addn(&b, lx->buf + ls, e - ls);
            if (c == '\n') sb_addc(&b, '\n');
            if (c < 0) break;
        }
        lx->hiteof = lx->hiteof || 0;
        r->body = parena_add(sb_take(&b));
    }
    lx->nhd = 0;
}

/* ---- the parser ---- */

static struct node *shp_list(struct lex *lx, int nested);
static struct node *shp_andor(struct lex *lx);
static struct node *shp_command(struct lex *lx);

static void linebreak(struct lex *lx) { while (peek(lx) == T_NL) next(lx); }

/* $( ... ): parsed here only to find its end; it is parsed again when it runs */
static void lx_cmdsubst(struct lex *lx)
{
    int have = lx->have, tok = lx->tok, tq = lx->tq, nhd = lx->nhd;
    size_t ts = lx->ts, te = lx->te;
    struct redir *hd[64];
    memcpy(hd, lx->hd, sizeof hd);
    lx->have = 0; lx->nhd = 0; lx->noalias++;
    if (++lx->depth > 200) lx_fail(lx, "too deeply nested");
    linebreak(lx);
    if (peek(lx) != T_RP) shp_list(lx, 1);
    if (peek(lx) != T_RP) { if (lx->tok == T_EOF) lx_fail(lx, "unterminated $("); unexpected(lx); }
    lx->depth--; lx->noalias--;
    lx->have = have; lx->tok = tok; lx->tq = tq; lx->ts = ts; lx->te = te;
    memcpy(lx->hd, hd, sizeof hd); lx->nhd = nhd;
}

static int at_end(struct lex *lx)
{
    static const char *const ends[] = { "then", "else", "elif", "fi", "do", "done", "esac", "}", NULL };
    int t = peek(lx), i;
    if (t == T_EOF || t == T_RP || t == T_DSEMI || t == T_SEMIAND) return 1;
    for (i = 0; ends[i]; i++) if (is_kw(lx, ends[i])) return 1;
    return 0;
}

static struct node *seq(struct node *a, struct node *b, int line)
{
    struct node *n;
    if (!a) return b;
    n = node_new(N_SEQ, line); n->a = a; n->b = b;
    return n;
}

/* a list: and-ors separated by ; & or, when nested, newlines */
static struct node *shp_list(struct lex *lx, int nested)
{
    struct node *head = NULL;
    for (;;) {
        struct node *n;
        int t;
        if (nested) linebreak(lx);
        if (at_end(lx)) break;
        if (!nested && peek(lx) == T_NL) break;
        n = shp_andor(lx);
        t = peek(lx);
        if (t == T_AMP) { struct node *b = node_new(N_BG, n->line); b->a = n; n = b; next(lx); }
        else if (t == T_SEMI) next(lx);
        else if (t == T_NL && nested) ;
        else { head = seq(head, n, n->line); break; }
        head = seq(head, n, n->line);
        if (!nested && peek(lx) == T_NL) break;
    }
    if (!head && nested) unexpected(lx);
    return head;
}

static struct node *shp_andor(struct lex *lx)
{
    struct node *n = NULL;
    int op = -1;
    for (;;) {
        struct node *p;
        int bang = 0, line = lx->line;
        while (is_kw(lx, "!")) { next(lx); bang = !bang; }
        p = shp_command(lx);
        if (peek(lx) == T_PIPE) {
            struct node *pl = node_new(N_PIPE, line);
            pl->kids = pmalloc(sizeof *pl->kids); pl->kids[0] = p; pl->nkids = 1;
            while (peek(lx) == T_PIPE) {
                next(lx); linebreak(lx);
                pl->kids = prealloc(pl->kids, (pl->nkids + 1) * sizeof *pl->kids);
                pl->kids[pl->nkids++] = shp_command(lx);
            }
            p = pl;
        }
        if (bang) { struct node *b = node_new(N_NOT, line); b->a = p; p = b; }
        if (op < 0) n = p;
        else { struct node *c = node_new(op, line); c->a = n; c->b = p; n = c; }
        if (peek(lx) == T_AND) op = N_AND;
        else if (peek(lx) == T_OR) op = N_OR;
        else return n;
        next(lx); linebreak(lx);
    }
}

static int redir_op(int t)
{
    switch (t) {
    case T_LT: return R_IN; case T_GT: return R_OUT; case T_DGT: return R_APP; case T_CLOB: return R_CLOB; case T_LTGT: return R_RW;
    case T_LTAND: return R_DUPIN; case T_GTAND: return R_DUPOUT; case T_DLT: case T_DLTDASH: return R_HERE;
    }
    return -1;
}
/* a redirection, if one is next */
static struct redir *shp_redir(struct lex *lx)
{
    struct redir *r;
    int fd = -1, t = peek(lx), op;
    if (t == T_IONUM) {
        fd = atoi(lx->buf + lx->ts);   /* digits, then < or > */
        next(lx); t = peek(lx);
        if (redir_op(t) < 0) unexpected(lx);
    }
    if ((op = redir_op(t)) < 0) return NULL;
    next(lx);
    if (peek(lx) != T_WORD) unexpected(lx);
    r = pmalloc(sizeof *r); memset(r, 0, sizeof *r);
    r->op = op;
    r->fd = fd >= 0 ? fd : (op == R_IN || op == R_DUPIN || op == R_HERE || op == R_RW) ? 0 : 1;
    r->word = tok_text(lx);
    if (op == R_HERE) {
        /* the delimiter, without its quotes; quoted, the body is not expanded */
        char *d = r->word, *w = d, *s;
        r->strip = t == T_DLTDASH;
        for (s = d; *s; s++) {
            if (*s == '\'') { r->quoted = 1; for (s++; *s && *s != '\''; s++) *w++ = *s; }
            else if (*s == '"') { r->quoted = 1; for (s++; *s && *s != '"'; s++) { if (*s == '\\' && s[1] && strchr("\\\"$`", s[1])) s++; *w++ = *s; } }
            else if (*s == '\\' && s[1]) { r->quoted = 1; *w++ = *++s; }
            else *w++ = *s;
            if (!*s) break;
        }
        *w = 0;
        if (lx->nhd >= 64) lx_fail(lx, "too many here-documents");
        lx->hd[lx->nhd++] = r;
    }
    next(lx);
    return r;
}
static void redirs_after(struct lex *lx, struct node *n)
{
    struct redir *r, **tail = &n->redir;
    while (*tail) tail = &(*tail)->next;
    while ((r = shp_redir(lx))) { *tail = r; tail = &r->next; }
}

static void want_kw(struct lex *lx, const char *kw) { if (!is_kw(lx, kw)) unexpected(lx); next(lx); }
static int is_assignment(struct lex *lx)
{
    size_t i;
    if (peek(lx) != T_WORD) return 0;
    for (i = lx->ts; i < lx->te && lx->buf[i] != '='; i++) ;
    return i < lx->te && sh_isname(lx->buf + lx->ts, i - lx->ts);
}

/* replaces the word just peeked with its alias, if it has one */
static int try_alias(struct lex *lx)
{
    struct alias *a;
    size_t n = lx->te - lx->ts, vl;
    int i;
    if (peek(lx) != T_WORD || lx->tq || !sh_aliases || lx->noalias) return 0;
    if (!(a = alias_find(lx->buf + lx->ts, n))) return 0;
    for (i = 0; i < lx->nact; i++) if (!strcmp(lx->act[i].name, a->name) && lx->ts >= lx->act[i].s && lx->ts < lx->act[i].e) return 0;
    if (lx->nact >= 32) return 0;
    vl = strlen(a->val);
    {
        char *nb = xmalloc(lx->len - n + vl + 1);
        memcpy(nb, lx->buf, lx->ts);
        memcpy(nb + lx->ts, a->val, vl);
        memcpy(nb + lx->ts + vl, lx->buf + lx->te, lx->len - lx->te);
        nb[lx->len - n + vl] = 0;
        lx->buf = nb;   /* the old one stays: whoever gave it frees it */
        lx->len = lx->len - n + vl;
    }
    for (i = 0; i < lx->nact; i++) {   /* the ranges after the word move with it */
        if (lx->act[i].s > lx->ts) lx->act[i].s += vl - n;
        if (lx->act[i].e > lx->ts) lx->act[i].e += vl - n;
    }
    lx->act[lx->nact].name = a->name; lx->act[lx->nact].s = lx->ts; lx->act[lx->nact].e = lx->ts + vl; lx->nact++;
    lx->pos = lx->ts; lx->have = 0;
    lx->alias_next = vl && (a->val[vl - 1] == ' ' || a->val[vl - 1] == '\t');
    return 1;
}

static struct node *shp_simple(struct lex *lx)
{
    struct node *n = node_new(N_CMD, lx->line);
    struct redir **rt = &n->redir, *r;
    int check_alias = 1;
    for (;;) {
        if (check_alias && try_alias(lx)) { check_alias = 0; continue; }
        if ((r = shp_redir(lx))) { *rt = r; rt = &r->next; continue; }
        if (peek(lx) != T_WORD) break;
        if (!n->argc && is_assignment(lx)) {
            n->asg = prealloc(n->asg, (n->nasg + 1) * sizeof *n->asg);
            n->asg[n->nasg++] = tok_text(lx);
            next(lx);
            continue;
        }
        if (!n->argc && !n->nasg && !n->redir && !lx->tq) {   /* a word that ends a compound command cannot start a simple one */
            static const char *const ends[] = { "then", "else", "elif", "fi", "do", "done", "esac", "}", NULL };
            int k;
            for (k = 0; ends[k]; k++) if (is_kw(lx, ends[k])) unexpected(lx);
        }
        n->argv = prealloc(n->argv, (n->argc + 2) * sizeof *n->argv);
        n->argv[n->argc++] = tok_text(lx);
        n->argv[n->argc] = NULL;
        next(lx);
        check_alias = lx->alias_next && n->argc == 1;
        lx->alias_next = 0;
        if (n->argc == 1 && !n->nasg && !n->redir && peek(lx) == T_LP) {
            /* name ( ) compound-command: a function */
            struct node *f = node_new(N_FUNC, n->line);
            next(lx);
            if (peek(lx) != T_RP) unexpected(lx);
            next(lx);
            f->name = n->argv[0];
            if (!sh_isname(f->name, strlen(f->name)) || is_keyword(f->name)) lx_fail(lx, "`%s': not a valid function name", f->name);
            linebreak(lx);
            f->a = shp_command(lx);
            if (f->a->type == N_CMD) lx_fail(lx, "syntax error: a function body must be a compound command");
            return f;
        }
    }
    if (!n->argc && !n->nasg && !n->redir) unexpected(lx);
    return n;
}

static struct node *shp_compound(struct lex *lx)
{
    struct node *n;
    int line = lx->line;
    if (peek(lx) == T_LP) {
        next(lx);
        n = node_new(N_SUB, line);
        n->a = shp_list(lx, 1);
        if (peek(lx) != T_RP) unexpected(lx);
        next(lx);
        return n;
    }
    if (is_kw(lx, "{")) {
        next(lx);
        n = node_new(N_GROUP, line);
        n->a = shp_list(lx, 1);
        want_kw(lx, "}");
        return n;
    }
    if (is_kw(lx, "if")) {
        struct node **tail;
        next(lx);
        n = node_new(N_IF, line);
        n->a = shp_list(lx, 1); want_kw(lx, "then"); n->b = shp_list(lx, 1);
        tail = &n->c;
        for (;;) {
            if (is_kw(lx, "elif")) {
                struct node *e = node_new(N_IF, lx->line);
                next(lx);
                e->a = shp_list(lx, 1); want_kw(lx, "then"); e->b = shp_list(lx, 1);
                *tail = e; tail = &e->c;
                continue;
            }
            if (is_kw(lx, "else")) { next(lx); *tail = shp_list(lx, 1); }
            want_kw(lx, "fi");
            return n;
        }
    }
    if (is_kw(lx, "while") || is_kw(lx, "until")) {
        n = node_new(is_kw(lx, "while") ? N_WHILE : N_UNTIL, line);
        next(lx);
        n->a = shp_list(lx, 1);
        want_kw(lx, "do"); n->b = shp_list(lx, 1); want_kw(lx, "done");
        return n;
    }
    if (is_kw(lx, "for")) {
        next(lx);
        n = node_new(N_FOR, line);
        if (peek(lx) != T_WORD) unexpected(lx);
        n->name = tok_text(lx);
        if (!sh_isname(n->name, strlen(n->name))) lx_fail(lx, "`%s': not a valid identifier", n->name);
        next(lx);
        n->argc = -1;
        if (peek(lx) == T_SEMI) next(lx);
        linebreak(lx);
        if (is_kw(lx, "in")) {
            next(lx);
            n->argc = 0;
            while (peek(lx) == T_WORD) {
                n->argv = prealloc(n->argv, (n->argc + 2) * sizeof *n->argv);
                n->argv[n->argc++] = tok_text(lx); n->argv[n->argc] = NULL;
                next(lx);
            }
            if (peek(lx) == T_SEMI || peek(lx) == T_NL) next(lx); else unexpected(lx);
            linebreak(lx);
        }
        want_kw(lx, "do"); n->a = shp_list(lx, 1); want_kw(lx, "done");
        return n;
    }
    if (is_kw(lx, "case")) {
        struct citem **tail;
        next(lx);
        n = node_new(N_CASE, line);
        if (peek(lx) != T_WORD) unexpected(lx);
        n->name = tok_text(lx); next(lx);
        linebreak(lx);
        want_kw(lx, "in");
        tail = &n->items;
        for (;;) {
            struct citem *it;
            linebreak(lx);
            if (is_kw(lx, "esac")) { next(lx); return n; }
            it = pmalloc(sizeof *it); memset(it, 0, sizeof *it);
            if (peek(lx) == T_LP) next(lx);
            for (;;) {
                if (peek(lx) != T_WORD) unexpected(lx);
                it->pats = prealloc(it->pats, (it->npats + 1) * sizeof *it->pats);
                it->pats[it->npats++] = tok_text(lx);
                next(lx);
                if (peek(lx) == T_PIPE) { next(lx); continue; }
                if (peek(lx) == T_RP) { next(lx); break; }
                unexpected(lx);
            }
            linebreak(lx);
            if (!at_end(lx)) it->body = shp_list(lx, 1);
            *tail = it; tail = &it->next;
            if (peek(lx) == T_DSEMI) next(lx);
            else if (peek(lx) == T_SEMIAND) { it->fall = 1; next(lx); }
            else if (is_kw(lx, "esac")) { next(lx); return n; }
            else unexpected(lx);
        }
    }
    return NULL;
}

static struct node *shp_command(struct lex *lx)
{
    struct node *n;
    if (++lx->depth > 1000) lx_fail(lx, "too deeply nested");
    n = shp_compound(lx);
    if (n) redirs_after(lx, n);
    else n = shp_simple(lx);
    lx->depth--;
    return n;
}

/* one complete command, up to a newline or the end. 0: got one (or nothing), 1: needs more text, -1: syntax error */
static int shp_complete(struct lex *lx, struct node **out, int *ended_at_eof)
{
    *out = NULL;
    lx->have = 0; lx->hiteof = 0; lx->nhd = 0; lx->nact = 0; lx->alias_next = 0; lx->depth = 0; lx->err[0] = 0;
    if (setjmp(lx->jb)) return lx->hiteof ? 1 : -1;
    *out = shp_list(lx, 0);
    *ended_at_eof = peek(lx) == T_EOF;
    if (lx->tok == T_NL) next(lx);
    else if (lx->tok != T_EOF) unexpected(lx);
    if (lx->nhd) { lx->hiteof = 1; return 1; }
    return 0;
}

/* ---- expansion ---- */

/* an expansion builds text with one flag byte for each character:
 * FQ quoted (literal in a pattern, never split), FX from an unquoted expansion (split by IFS),
 * FB a break between fields ("$@"), FM a marker that keeps an empty field ("") */
#define FQ 1
#define FX 2
#define FB 4
#define FM 8
struct xs { struct shbuf s, f; int zero; };
#define XQ 1          /* in double quotes */
#define XASG 2        /* an assignment: ~ after : too */
#define XHERE 4       /* a here-document body: only $ ` and \ are special */
#define XBRW 8        /* the word of ${name-word}: " opens quotes even inside quotes */

static void xs_add(struct xs *x, const char *p, size_t n, int fl)
{
    size_t i;
    sb_addn(&x->s, p, n);
    sb_grow(&x->f, n);
    for (i = 0; i < n; i++) x->f.s[x->f.n++] = (char)fl;
    x->f.s[x->f.n] = 0;
}
static void xs_addc(struct xs *x, int c, int fl) { char ch = (char)c; xs_add(x, &ch, 1, fl); }
static void xs_mark(struct xs *x, int fl) { xs_addc(x, 0, fl | FM); }
static void xs_value(struct xs *x, const char *s, size_t n, int fl) { xs_add(x, s, n, (fl & XQ) ? FQ : FX); }
static void xs_free(struct xs *x) { free(x->s.s); free(x->f.s); memset(x, 0, sizeof *x); }

/* the ends of $... "..." and `...` in a word, found with the lexer */
static size_t skip_with(const char *p, size_t n, size_t i, int what)
{
    struct lex lx;
    memset(&lx, 0, sizeof lx);
    struct arena *save = sh_arena;
    size_t end;
    lx.buf = (char *)p; lx.len = n; lx.pos = i; lx.line = 1; lx.noalias = 1;
    sh_arena = arena_new();
    if (setjmp(lx.jb)) end = n;
    else {
        if (what == '"') lx_dq(&lx);
        else lx_dollar(&lx, what == 'q');
        end = lx.pos;
    }
    arena_free(sh_arena);
    sh_arena = save;
    return end;
}
static size_t skip_bq(const char *p, size_t n, size_t i)
{
    size_t j = i + 1;
    while (j < n && p[j] != '`') { if (p[j] == '\\') j++; j++; }
    return j < n ? j + 1 : n;
}

static void expand_raw(struct xs *x, const char *p, size_t n, int fl);
static char *sh_cmdsubst(const char *text, size_t n);
static long arith_eval(const char *s);

static size_t tilde(struct xs *x, const char *p, size_t n, size_t i, int fl)
{
    size_t j = i + 1;
    const char *home = NULL;
    char name[256];
    while (j < n && p[j] != '/' && !((fl & XASG) && p[j] == ':')) {
        if (strchr("\\'\"$`", p[j])) { xs_addc(x, '~', 0); return i + 1; }
        j++;
    }
    if (j - i - 1 >= sizeof name) { xs_addc(x, '~', 0); return i + 1; }
    memcpy(name, p + i + 1, j - i - 1); name[j - i - 1] = 0;
    if (!name[0]) home = var_get("HOME");
    else { struct passwd *pw = getpwnam(name); if (pw) home = pw->pw_dir; }
    if (!home) { xs_addc(x, '~', 0); return i + 1; }
    xs_add(x, home, strlen(home), FQ);
    return j;
}

static char sh_numbuf[64];
static char *sh_optstring(void)
{
    static char b[20];
    int i, k = 0;
    for (i = 0; sh_optletters[i]; i++) if (sh_opt[i] && sh_optletters[i] != 'n') b[k++] = sh_optletters[i];
    b[k] = 0;
    return b;
}
/* a parameter's value, or NULL when it is not set */
static const char *param_get(const char *name, size_t n)
{
    if (n == 1) {
        switch (name[0]) {
        case '?': sprintf(sh_numbuf, "%d", sh_status); return sh_numbuf;
        case '$': sprintf(sh_numbuf, "%d", sh_rootpid); return sh_numbuf;
        case '!': if (!sh_lastbg) return NULL; sprintf(sh_numbuf, "%ld", sh_lastbg); return sh_numbuf;
        case '#': sprintf(sh_numbuf, "%d", sh_npos); return sh_numbuf;
        case '-': return sh_optstring();
        case '0': return sh_arg0;
        }
    }
    if (isdigit((unsigned char)name[0])) {
        long k = strtol(name, NULL, 10);
        return k >= 1 && k <= sh_npos ? sh_pos[k - 1] : NULL;
    }
    if (n == 6 && !strncmp(name, "LINENO", 6) && !var_lookup(name, n)) { sprintf(sh_numbuf, "%d", sh_lineno); return sh_numbuf; }
    {
        struct var *v = var_lookup(name, n);
        return v ? v->val : NULL;
    }
}
static void unset_error(const char *name, size_t n)
{
    sh_err("%.*s: parameter not set", (int)n, name);
    sh_abort(127);
}

/* $@ and $* */
static void expand_at(struct xs *x, int which, int fl)
{
    int k;
    if ((fl & XQ) && which == '*') {
        const char *ifs = var_get("IFS");
        for (k = 0; k < sh_npos; k++) {
            if (k && (!ifs || *ifs)) xs_addc(x, ifs ? *ifs : ' ', FQ);
            xs_add(x, sh_pos[k], strlen(sh_pos[k]), FQ);
        }
        return;
    }
    if ((fl & XQ) && !sh_npos) { x->zero = 1; return; }
    for (k = 0; k < sh_npos; k++) {
        if (k) xs_mark(x, FB);
        xs_value(x, sh_pos[k], strlen(sh_pos[k]), fl);
        if (fl & XQ) xs_mark(x, FQ);
    }
}

static char *xs_string(struct xs *x);
static char *xs_pattern(struct xs *x);
static char *expand_str(const char *p, size_t n, int fl)
{
    struct xs x;
    char *s;
    memset(&x, 0, sizeof x);
    expand_raw(&x, p, n, fl);
    s = xs_string(&x);
    xs_free(&x);
    return s;
}
static char *expand_pat(const char *p, size_t n)
{
    struct xs x;
    char *s;
    memset(&x, 0, sizeof x);
    expand_raw(&x, p, n, XBRW);
    s = xs_pattern(&x);
    xs_free(&x);
    return s;
}

static size_t expand_brace(struct xs *x, const char *p, size_t n, size_t i, int fl)
{
    size_t e = skip_with(p, n, i, (fl & XQ) ? 'q' : '$'), j = i + 2, nl, bl;
    const char *b = p + j, *name, *val, *word;
    size_t wl;
    int len = 0, colon = 0, op = 0, at = 0;
    char *tmp = NULL;
    bl = e - 1 - j;   /* the text between ${ and } */
    if (bl > 1 && b[0] == '#') {
        /* ${#name}; ${#} alone is $#, and ${#-x} or ${#:-x} use # as the name */
        size_t k = 1;
        if (strchr("@*#?-$!0", b[1])) k = 2;
        else if (isdigit((unsigned char)b[1])) { while (k < bl && isdigit((unsigned char)b[k])) k++; }
        else k += sh_namelen(b + 1);
        if (k == bl && k > 1) { len = 1; b++; bl--; }
    }
    name = b;
    if (bl && strchr("@*#?-$!0", b[0])) nl = 1;
    else if (bl && isdigit((unsigned char)b[0])) { nl = 0; while (nl < bl && isdigit((unsigned char)b[nl])) nl++; }
    else nl = sh_namelen(b);
    if (!nl) { sh_err("${%.*s}: bad substitution", (int)bl, b); sh_abort(1); }
    word = b + nl; wl = bl - nl;
    if (wl) {
        if (word[0] == ':' && wl > 1 && strchr("-=?+", word[1])) { colon = 1; op = word[1]; word += 2; wl -= 2; }
        else if (strchr("-=?+", word[0])) { op = word[0]; word++; wl--; }
        else if (word[0] == '#' || word[0] == '%') {
            op = word[0]; word++; wl--;
            if (wl && word[0] == op) { op = op == '#' ? 'H' : 'P'; word++; wl--; }
        } else { sh_err("${%.*s}: bad substitution", (int)bl, b); sh_abort(1); }
    }
    if (len && op) { sh_err("${#%.*s}: bad substitution", (int)bl, b); sh_abort(1); }
    at = nl == 1 && (name[0] == '@' || name[0] == '*');
    if (at) {
        if (len) { sprintf(sh_numbuf, "%d", sh_npos); xs_value(x, sh_numbuf, strlen(sh_numbuf), fl); return e; }
        if (!op) { expand_at(x, name[0], fl); return e; }
        {   /* $@ with an operator: as one string */
            struct shbuf s = { 0 };
            int k;
            for (k = 0; k < sh_npos; k++) { if (k) sb_addc(&s, ' '); sb_adds(&s, sh_pos[k]); }
            tmp = sb_take(&s);
            val = sh_npos ? tmp : NULL;
        }
    } else {
        char nb[256];
        if (nl >= sizeof nb) nl = sizeof nb - 1;
        memcpy(nb, name, nl); nb[nl] = 0;
        val = param_get(nb, nl);
        if (val) val = tmp = xstrdup(val);
    }
    if (len) {
        if (!val && sh_opt[O_u]) unset_error(name, nl);
        sprintf(sh_numbuf, "%zu", val ? strlen(val) : 0);
        xs_value(x, sh_numbuf, strlen(sh_numbuf), fl);
        free(tmp);
        return e;
    }
    {
        int unset = !val || (colon && !*val);
        switch (op) {
        case 0:
            if (!val && sh_opt[O_u]) unset_error(name, nl);
            if (val) xs_value(x, val, strlen(val), fl);
            break;
        case '-':
            if (unset) expand_raw(x, word, wl, (fl & XQ) | XBRW);
            else xs_value(x, val, strlen(val), fl);
            break;
        case '+':
            if (!unset) expand_raw(x, word, wl, (fl & XQ) | XBRW);
            break;
        case '=':
            if (unset) {
                char *s = expand_str(word, wl, XBRW), nb[256];
                if (!sh_namelen(name) || nl >= sizeof nb) { sh_err("$%.*s: cannot assign in this way", (int)nl, name); sh_abort(1); }
                memcpy(nb, name, nl); nb[nl] = 0;
                if (var_set(nb, s, 0) < 0) sh_abort(1);
                xs_value(x, s, strlen(s), fl);
                free(s);
            } else xs_value(x, val, strlen(val), fl);
            break;
        case '?':
            if (unset) {
                char *s = wl ? expand_str(word, wl, XBRW) : xstrdup(val ? "parameter null" : "parameter not set");
                sh_err("%.*s: %s", (int)nl, name, s);
                sh_abort(127);
            }
            xs_value(x, val, strlen(val), fl);
            break;
        default: {   /* # ## % %%: take away the shortest or longest prefix or suffix that matches */
            char *pat, *v;
            size_t vl, k;
            if (!val) { if (sh_opt[O_u]) unset_error(name, nl); break; }
            pat = expand_pat(word, wl);
            v = xstrdup(val); vl = strlen(v);
            if (op == '#' || op == 'H') {
                for (k = op == '#' ? 0 : vl;; k += op == '#' ? 1 : -1) {
                    char c = v[k];
                    v[k] = 0;
                    if (!fnmatch(pat, v, 0)) { v[k] = c; xs_value(x, v + k, vl - k, fl); goto done; }
                    v[k] = c;
                    if (op == '#' ? k == vl : k == 0) break;
                }
            } else {
                for (k = op == '%' ? vl : 0;; k += op == '%' ? -1 : 1) {
                    if (!fnmatch(pat, v + k, 0)) { xs_value(x, v, k, fl); goto done; }
                    if (op == '%' ? k == 0 : k == vl) break;
                }
            }
            xs_value(x, v, vl, fl);
        done:
            free(pat); free(v);
        }
        }
    }
    free(tmp);
    return e;
}

/* $(( )) ends with )), past the quotes and the $( ) in it, and holds no '; otherwise it is $( ( ) ) */
static size_t arith_end(const char *p, size_t n, size_t i)
{
    size_t j = i + 3;
    int depth = 0;
    for (; j < n; j++) {
        if (p[j] == '(') depth++;
        else if (p[j] == ')') { if (!depth) return j + 1 < n && p[j + 1] == ')' ? j + 2 : 0; depth--; }
        else if (p[j] == '\'') return 0;
        else if (p[j] == '"') j = skip_with(p, n, j, '"') - 1;
        else if (p[j] == '`') j = skip_bq(p, n, j) - 1;
        else if (p[j] == '$' && j + 1 < n && (p[j + 1] == '(' || p[j + 1] == '{')) j = skip_with(p, n, j, 'q') - 1;
    }
    return 0;
}

static size_t expand_dollar(struct xs *x, const char *p, size_t n, size_t i, int fl)
{
    int c = i + 1 < n ? (unsigned char)p[i + 1] : -1;
    size_t nl;
    if (c == '(') {
        size_t e;
        if (i + 2 < n && p[i + 2] == '(' && (e = arith_end(p, n, i))) {
            char *s = expand_str(p + i + 3, e - 2 - (i + 3), XQ), *a, *b;
            long v;
            for (a = b = s; *a; a++) if (*a != '"') *b++ = *a;
            *b = 0;
            v = arith_eval(s);
            free(s);
            sprintf(sh_numbuf, "%ld", v);
            xs_value(x, sh_numbuf, strlen(sh_numbuf), fl);
            return e;
        }
        e = skip_with(p, n, i, '$');
        {
            char *out = sh_cmdsubst(p + i + 2, e - 1 - (i + 2));
            xs_value(x, out, strlen(out), fl);
            free(out);
        }
        return e;
    }
    if (c == '{') return expand_brace(x, p, n, i, fl);
    if (c == '@' || c == '*') { expand_at(x, c, fl); return i + 2; }
    if (c >= 0 && strchr("#?-$!0123456789", c)) {
        char nb[2] = { (char)c, 0 };
        const char *v = param_get(nb, 1);
        if (!v && sh_opt[O_u] && c != '!' ) unset_error(nb, 1);
        if (v) xs_value(x, v, strlen(v), fl);
        return i + 2;
    }
    if (c >= 0 && (nl = sh_namelen(p + i + 1)) && i + 1 + nl <= n) {
        const char *v;
        if (i + 1 + nl > n) nl = n - i - 1;
        v = param_get(p + i + 1, nl);
        if (!v && sh_opt[O_u]) unset_error(p + i + 1, nl);
        if (v) xs_value(x, v, strlen(v), fl);
        return i + 1 + nl;
    }
    xs_addc(x, '$', (fl & XQ) ? FQ : 0);
    return i + 1;
}

static void expand_raw(struct xs *x, const char *p, size_t n, int fl)
{
    size_t i = 0;
    int quoting = !(fl & XHERE) && (!(fl & XQ) || (fl & XBRW));
    if (!(fl & (XQ | XHERE)) && n && p[0] == '~') i = tilde(x, p, n, 0, fl);
    while (i < n) {
        int c = (unsigned char)p[i];
        if (c == '\\') {
            int d = i + 1 < n ? (unsigned char)p[i + 1] : -1;
            if (d < 0) { xs_addc(x, '\\', FQ); i++; continue; }
            if (d == '\n') { i += 2; continue; }
            if ((fl & (XQ | XHERE)) && !(d == '$' || d == '`' || d == '\\' || (d == '"' && !(fl & XHERE)) || (d == '}' && (fl & XBRW)))) {
                xs_addc(x, '\\', FQ); i++; continue;
            }
            xs_addc(x, d, FQ);
            i += 2;
            continue;
        }
        if (c == '\'' && quoting && !(fl & XQ)) {
            size_t j = i + 1;
            while (j < n && p[j] != '\'') j++;
            xs_add(x, p + i + 1, j - i - 1, FQ);
            xs_mark(x, FQ);
            i = j + 1;
            continue;
        }
        if (c == '"' && quoting) {
            size_t j = skip_with(p, n, i, '"'), before = x->s.n;
            int z = x->zero;
            x->zero = 0;
            expand_raw(x, p + i + 1, (j > i + 1 ? j - 1 : j) - (i + 1), XQ);
            if (x->s.n == before && !x->zero) xs_mark(x, FQ);
            x->zero = z;
            i = j;
            continue;
        }
        if (c == '$') { i = expand_dollar(x, p, n, i, fl); continue; }
        if (c == '`') {
            size_t j = skip_bq(p, n, i), k;
            struct shbuf t = { 0 };
            char *out;
            for (k = i + 1; k < j - 1; k++) {
                if (p[k] == '\\' && k + 1 < j - 1 && (p[k + 1] == '$' || p[k + 1] == '`' || p[k + 1] == '\\' || (p[k + 1] == '"' && (fl & XQ)))) k++;
                sb_addc(&t, p[k]);
            }
            out = sh_cmdsubst(sb_str(&t), t.n);
            xs_value(x, out, strlen(out), fl);
            free(out); free(t.s);
            i = j;
            continue;
        }
        if (c == ':' && (fl & XASG) && !(fl & XQ) && i + 1 < n && p[i + 1] == '~') { xs_addc(x, ':', 0); i = tilde(x, p, n, i + 1, fl); continue; }
        /* unquoted text in the word of ${v:+word} is split like the rest of the expansion: ${v:+-a "$v"} is two fields */
        xs_addc(x, c, (fl & (XQ | XHERE)) ? FQ : (fl & XBRW) ? FX : 0);
        i++;
    }
}

static char *xs_string(struct xs *x)
{
    struct shbuf b = { 0 };
    size_t i;
    for (i = 0; i < x->s.n; i++) {
        int f = (unsigned char)x->f.s[i];
        if (f & FB) { sb_addc(&b, ' '); continue; }
        if (f & FM) continue;
        sb_addc(&b, x->s.s[i]);
    }
    return sb_take(&b);
}
static void pat_add(struct shbuf *b, int c, int f) { if ((f & FQ) && strchr("*?[]\\", c)) sb_addc(b, '\\'); sb_addc(b, c); }
static char *xs_pattern(struct xs *x)
{
    struct shbuf b = { 0 };
    size_t i;
    for (i = 0; i < x->s.n; i++) {
        int f = (unsigned char)x->f.s[i];
        if (f & FB) { sb_addc(&b, ' '); continue; }
        if (f & FM) continue;
        pat_add(&b, (unsigned char)x->s.s[i], f);
    }
    return sb_take(&b);
}

struct words { char **v; int n; };
static void words_add(struct words *w, char *s) { w->v = xrealloc(w->v, (w->n + 2) * sizeof *w->v); w->v[w->n++] = s; w->v[w->n] = NULL; }

/* a field, then pathname expansion of it if it has an unquoted * ? or [ */
static void field_done(struct words *w, struct shbuf *t, struct shbuf *f)
{
    size_t i;
    int magic = 0;
    if (!sh_opt[O_f])
        for (i = 0; i < t->n && !magic; i++) {
            if (f->s[i] & FQ) continue;
            if (t->s[i] == '*' || t->s[i] == '?') magic = 1;
            else if (t->s[i] == '[') {   /* a bracket only counts with its ] */
                size_t k;
                for (k = i + 1; k < t->n; k++) if (t->s[k] == ']' && !(f->s[k] & FQ) && k > i + 1) { magic = 1; break; }
            }
        }
    if (magic) {
        struct shbuf p = { 0 };
        glob_t g;
        for (i = 0; i < t->n; i++) pat_add(&p, (unsigned char)t->s[i], f->s[i]);
        memset(&g, 0, sizeof g);
        if (!glob(sb_str(&p), 0, NULL, &g) && g.gl_pathc) {
            for (i = 0; i < g.gl_pathc; i++) words_add(w, g.gl_pathv[i]);
            free(g.gl_pathv);
            free(p.s);
            t->n = f->n = 0;
            return;
        }
        free(p.s);
    }
    words_add(w, xstrndup(t->n ? t->s : "", t->n));
    t->n = f->n = 0;
}
static void xs_split(struct xs *x, struct words *w)
{
    const char *ifs = var_get("IFS");
    struct shbuf t = { 0 }, f = { 0 };
    size_t i;
    int valid = 0, prev_ws = 0;
    if (!ifs) ifs = " \t\n";
    for (i = 0; i < x->s.n; i++) {
        int c = (unsigned char)x->s.s[i], fl = (unsigned char)x->f.s[i];
        if (fl & FB) { if (valid || t.n) field_done(w, &t, &f); valid = 0; prev_ws = 0; continue; }
        if (fl & FM) { valid = 1; continue; }
        if ((fl & FX) && c && strchr(ifs, c)) {
            if (c == ' ' || c == '\t' || c == '\n') {
                if (valid) { field_done(w, &t, &f); valid = 0; prev_ws = 1; }
                continue;
            }
            if (valid || !prev_ws) field_done(w, &t, &f);
            valid = 0; prev_ws = 0;
            /* white space of IFS after it belongs to this delimiter */
            while (i + 1 < x->s.n && (x->f.s[i + 1] & FX) && strchr(" \t\n", x->s.s[i + 1]) && x->s.s[i + 1] && strchr(ifs, x->s.s[i + 1])) i++;
            continue;
        }
        sb_addc(&t, c); sb_addc(&f, fl);
        valid = 1; prev_ws = 0;
    }
    if (valid) field_done(w, &t, &f);
    free(t.s); free(f.s);
}

/* the words of a command: every expansion, field splitting and pathnames */
static void expand_words(char **raw, int n, struct words *w)
{
    int i;
    for (i = 0; i < n; i++) {
        struct xs x;
        memset(&x, 0, sizeof x);
        expand_raw(&x, raw[i], strlen(raw[i]), 0);
        xs_split(&x, w);
        xs_free(&x);
    }
    if (!w->v) words_add(w, NULL), w->n = 0;
}

/* ---- arithmetic ---- */

struct ar { const char *p; int noeval, depth; };
static long ar_comma(struct ar *a);
static __attribute__((noreturn)) void ar_fail(struct ar *a, const char *msg)
{
    sh_err("arithmetic: %s (at `%s')", msg, a->p);
    sh_abort(1);
}
static void ar_ws(struct ar *a) { while (*a->p == ' ' || *a->p == '\t' || *a->p == '\n') a->p++; }
static long ar_number(struct ar *a, const char *s, const char **end)
{
    long v = 0;
    int base = 10;
    const char *q = s;
    if (*q == '0' && (q[1] == 'x' || q[1] == 'X')) { base = 16; q += 2; }
    else if (*q == '0' && isdigit((unsigned char)q[1])) { base = 8; q++; }
    else {
        const char *h = q;
        while (isdigit((unsigned char)*h)) h++;
        if (*h == '#') { base = atoi(q); q = h + 1; if (base < 2 || base > 64) ar_fail(a, "invalid base"); }
    }
    for (;; q++) {
        int c = (unsigned char)*q, d;
        if (isdigit(c)) d = c - '0';
        else if (islower(c)) d = c - 'a' + 10;
        else if (isupper(c)) d = base <= 36 ? c - 'A' + 10 : c - 'A' + 36;
        else if (c == '@') d = 62;
        else if (c == '_') d = 63;
        else break;
        if (d >= base) ar_fail(a, "value too great for base");
        v = v * base + d;
    }
    *end = q;
    return v;
}
static long ar_varval(struct ar *a, const char *name, size_t n)
{
    struct var *v = var_lookup(name, n);
    const char *s = v ? v->val : NULL;
    char *e;
    long r;
    if (!s || !*s) { if (!s && sh_opt[O_u]) unset_error(name, n); return 0; }
    r = strtol(s, &e, 0);
    while (*e == ' ' || *e == '\t') e++;
    if (!*e) return r;
    {   /* the value is an expression itself */
        struct ar b = { s, a->noeval, a->depth + 1 };
        if (b.depth > 100) ar_fail(a, "expression recursion level exceeded");
        r = ar_comma(&b);
        ar_ws(&b);
        if (*b.p) ar_fail(&b, "syntax error in expression");
        return r;
    }
}
static void ar_setvar(struct ar *a, const char *name, size_t n, long v)
{
    char nb[256], vb[32];
    if (a->noeval) return;
    if (n >= sizeof nb) n = sizeof nb - 1;
    memcpy(nb, name, n); nb[n] = 0;
    sprintf(vb, "%ld", v);
    if (var_set(nb, vb, 0) < 0) sh_abort(1);
}
static long ar_unary(struct ar *a);
static long ar_primary(struct ar *a)
{
    long v;
    size_t n;
    ar_ws(a);
    if (*a->p == '(') {
        a->p++;
        v = ar_comma(a);
        ar_ws(a);
        if (*a->p != ')') ar_fail(a, "missing `)'");
        a->p++;
        return v;
    }
    if (isdigit((unsigned char)*a->p)) { v = ar_number(a, a->p, &a->p); if (isalnum((unsigned char)*a->p) || *a->p == '_') ar_fail(a, "value too great for base"); return v; }
    if ((n = sh_namelen(a->p))) {
        const char *name = a->p;
        a->p += n;
        ar_ws(a);
        v = ar_varval(a, name, n);
        if ((a->p[0] == '+' && a->p[1] == '+') || (a->p[0] == '-' && a->p[1] == '-')) {
            ar_setvar(a, name, n, a->p[0] == '+' ? v + 1 : v - 1);
            a->p += 2;
        }
        return v;
    }
    if (!*a->p) ar_fail(a, "operand expected");
    ar_fail(a, "syntax error: operand expected");
}
static long ar_unary(struct ar *a)
{
    ar_ws(a);
    if ((a->p[0] == '+' && a->p[1] == '+') || (a->p[0] == '-' && a->p[1] == '-')) {
        int inc = a->p[0] == '+';
        size_t n;
        const char *name;
        long v;
        a->p += 2; ar_ws(a);
        if (!(n = sh_namelen(a->p))) ar_fail(a, "identifier expected after ++ or --");
        name = a->p; a->p += n;
        v = ar_varval(a, name, n) + (inc ? 1 : -1);
        ar_setvar(a, name, n, v);
        return v;
    }
    switch (*a->p) {
    case '+': a->p++; return ar_unary(a);
    case '-': a->p++; return -ar_unary(a);
    case '!': a->p++; return !ar_unary(a);
    case '~': a->p++; return ~ar_unary(a);
    }
    return ar_primary(a);
}
/* binary operators by precedence, 1 the loosest */
static int ar_binop(struct ar *a, int *len)
{
    const char *p = a->p;
    *len = 2;
    if (p[0] == '|' && p[1] == '|') return 1;
    if (p[0] == '&' && p[1] == '&') return 2;
    if ((p[0] == '=' || p[0] == '!') && p[1] == '=') return 6;
    if ((p[0] == '<' && p[1] == '<') || (p[0] == '>' && p[1] == '>')) return p[2] == '=' ? 0 : 8;
    if ((p[0] == '<' || p[0] == '>') && p[1] == '=') return 7;
    *len = 1;
    if (p[1] == '=') return 0;   /* an assignment operator, not ours */
    switch (p[0]) {
    case '|': return 3; case '^': return 4; case '&': return 5; case '<': case '>': return 7;
    case '+': case '-': return 9; case '*': case '/': case '%': return 10;
    }
    return 0;
}
static long ar_apply(struct ar *a, const char *op, int len, long l, long r)
{
    switch (op[0]) {
    case '*': return l * r;
    case '/': case '%':
        if (!r) { if (a->noeval) return 0; ar_fail(a, "division by 0"); }
        if (r == -1) return op[0] == '/' ? -l : 0;
        return op[0] == '/' ? l / r : l % r;
    case '+': return l + r;
    case '-': return l - r;
    case '<': return len == 2 ? (op[1] == '<' ? (long)((unsigned long)l << (r & 63)) : l <= r) : l < r;
    case '>': return len == 2 ? (op[1] == '>' ? l >> (r & 63) : l >= r) : l > r;
    case '=': return l == r;
    case '!': return l != r;
    case '&': return len == 2 ? (l && r) : (l & r);
    case '^': return l ^ r;
    case '|': return len == 2 ? (l || r) : (l | r);
    }
    return 0;
}
static long ar_binary(struct ar *a, int minprec)
{
    long l = ar_unary(a);
    for (;;) {
        int prec, len;
        const char *op;
        long r;
        ar_ws(a);
        prec = ar_binop(a, &len);
        if (!prec || prec < minprec) return l;
        op = a->p; a->p += len;
        if (prec == 1 || prec == 2) {
            int skip = prec == 1 ? l != 0 : l == 0;
            a->noeval += skip;
            r = ar_binary(a, prec + 1);
            a->noeval -= skip;
            l = prec == 1 ? (l || r) : (l && r);
            continue;
        }
        r = ar_binary(a, prec + 1);
        l = ar_apply(a, op, len, l, r);
    }
}
static long ar_assign(struct ar *a);
static long ar_cond(struct ar *a)
{
    long c = ar_binary(a, 1), x, y;
    ar_ws(a);
    if (*a->p != '?') return c;
    a->p++;
    a->noeval += !c; x = ar_assign(a); a->noeval -= !c;
    ar_ws(a);
    if (*a->p != ':') ar_fail(a, "`:' expected for conditional expression");
    a->p++;
    a->noeval += !!c; y = ar_assign(a); a->noeval -= !!c;
    return c ? x : y;
}
static long ar_assign(struct ar *a)
{
    const char *save, *name;
    size_t n;
    ar_ws(a);
    save = a->p;
    if ((n = sh_namelen(a->p))) {
        const char *q = a->p + n, *op;
        int ol = 0;
        name = a->p;
        while (*q == ' ' || *q == '\t') q++;
        op = q;
        if (q[0] == '=' && q[1] != '=') ol = 1;
        else if (strchr("+-*/%&^|", q[0]) && q[0] && q[1] == '=') ol = 2;
        else if ((q[0] == '<' || q[0] == '>') && q[1] == q[0] && q[2] == '=') ol = 3;
        if (ol) {
            long r, v;
            a->p = q + ol;
            r = ar_assign(a);
            if (ol == 1) v = r;
            else { char o[3] = { op[0], ol == 3 ? op[1] : 0, 0 }; v = ar_apply(a, o, ol - 1, ar_varval(a, name, n), r); }
            ar_setvar(a, name, n, v);
            return v;
        }
    }
    a->p = save;
    return ar_cond(a);
}
static long ar_comma(struct ar *a)
{
    long v = ar_assign(a);
    for (;;) {
        ar_ws(a);
        if (*a->p != ',') return v;
        a->p++;
        v = ar_assign(a);
    }
}
static long arith_eval(const char *s)
{
    struct ar a = { s, 0, 0 };
    long v;
    ar_ws(&a);
    if (!*a.p) return 0;
    v = ar_comma(&a);
    ar_ws(&a);
    if (*a.p) ar_fail(&a, "syntax error in expression");
    return v;
}

/* ---- traps and signals ---- */

static char *sh_trap[NSIG];                /* NULL: none, "": ignored */
static volatile int sh_pending[NSIG], sh_anypending;
static int sh_ign_entry[NSIG];             /* ignored when the shell started: stays so (non-interactive) */
static int sh_intrap;
static void sh_onsig(int s) { sh_pending[s] = 1; sh_anypending = 1; }
static void sig_set(int s, sighandler_t h)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = h;
    sa.sa_flags = 0;   /* no restart: a wait or a read sees the signal */
    sigaction(s, &sa, NULL);
}
static int sh_eval(const char *text, size_t len);
static void run_traps(void)
{
    int s;
    if (!sh_anypending || sh_intrap) return;
    sh_anypending = 0;
    for (s = 1; s < NSIG; s++) {
        if (!sh_pending[s]) continue;
        sh_pending[s] = 0;
        if (sh_trap[s] && *sh_trap[s]) {
            int st = sh_status, sk = sh_skip;
            char *t = xstrdup(sh_trap[s]);
            sh_intrap++;
            sh_skip = 0;
            sh_eval(t, strlen(t));
            sh_intrap--;
            free(t);
            if (!sh_skip) sh_skip = sk;
            sh_status = st;
        } else if (s == SIGINT && sh_interactive) {
            sh_abort(130);
        }
    }
}

/* ---- the job table ---- */

#define J_RUN 0
#define J_STOP 1
#define J_DONE 2
struct job { int id, n, state, changed, notified, bg; pid_t pgid, *pids; int *st, *done; char *cmd; };
static struct job **sh_jobs;
static int sh_njobs, sh_curjob, sh_prevjob;
static int sh_ttyfd = -1;
static pid_t sh_pgid;
static struct termios sh_tmodes;

static struct job *job_new(void)
{
    struct job *j;
    int i, id = 1;
    for (i = 0; i < sh_njobs; i++) if (sh_jobs[i]->id >= id) id = sh_jobs[i]->id + 1;
    j = xmalloc(sizeof *j); memset(j, 0, sizeof *j);
    j->id = id;
    j->cmd = xstrdup(sh_curtext ? sh_curtext : "");
    sh_jobs = xrealloc(sh_jobs, (sh_njobs + 1) * sizeof *sh_jobs);
    sh_jobs[sh_njobs++] = j;
    return j;
}
static void job_add(struct job *j, pid_t pid)
{
    j->pids = xrealloc(j->pids, (j->n + 1) * sizeof *j->pids);
    j->st = xrealloc(j->st, (j->n + 1) * sizeof *j->st);
    j->done = xrealloc(j->done, (j->n + 1) * sizeof *j->done);
    j->pids[j->n] = pid; j->st[j->n] = 0; j->done[j->n] = 0; j->n++;
}
static void job_free(struct job *j)
{
    int i;
    for (i = 0; i < sh_njobs; i++) if (sh_jobs[i] == j) { memmove(sh_jobs + i, sh_jobs + i + 1, (sh_njobs - i - 1) * sizeof *sh_jobs); sh_njobs--; break; }
    if (sh_curjob == j->id) { sh_curjob = sh_prevjob; sh_prevjob = 0; }
    if (sh_prevjob == j->id) sh_prevjob = 0;
    free(j->pids); free(j->st); free(j->done); free(j->cmd); free(j);
}
static void job_state(struct job *j)
{
    int i, run = 0, stop = 0, old = j->state;
    for (i = 0; i < j->n; i++) {
        if (j->done[i] == 1) continue;
        if (j->done[i] == 2) stop = 1; else run = 1;
    }
    j->state = run ? J_RUN : stop ? J_STOP : J_DONE;
    if (j->state != old) j->changed = 1;
}
static void job_record(pid_t pid, int st)
{
    int i, k;
    for (i = 0; i < sh_njobs; i++) {
        struct job *j = sh_jobs[i];
        for (k = 0; k < j->n; k++) {
            if (j->pids[k] != pid) continue;
            if (WIFSTOPPED(st)) j->done[k] = 2;
            else if (WIFCONTINUED(st)) j->done[k] = 0;
            else { j->done[k] = 1; j->st[k] = st; }
            job_state(j);
            return;
        }
    }
}
static int wait_status(int st) { return WIFEXITED(st) ? WEXITSTATUS(st) : WIFSIGNALED(st) ? 128 + WTERMSIG(st) : WIFSTOPPED(st) ? 128 + WSTOPSIG(st) : 0; }
static int job_status(struct job *j)
{
    int k, r = 0;
    if (!j->n) return 0;
    if (j->state == J_STOP) { for (k = j->n - 1; k >= 0; k--) if (j->done[k] == 2) return 128 + SIGTSTP; }
    r = wait_status(j->st[j->n - 1]);
    if (sh_pipefail) for (k = j->n - 1; k >= 0; k--) if (wait_status(j->st[k])) { r = wait_status(j->st[k]); break; }
    return r;
}
/* waits for one more child; 0 when there are none */
static int reap(int block)
{
    int st;
    pid_t pid = waitpid(-1, &st, (block ? 0 : WNOHANG) | (sh_opt[O_m] ? WUNTRACED | WCONTINUED : 0));
    if (pid > 0) { job_record(pid, st); return 1; }
    if (pid < 0 && errno == EINTR) return -1;
    return 0;
}
static void reap_all(void) { while (reap(0) > 0) ; }
static const char *job_statestr(struct job *j, char *b)
{
    if (j->state == J_RUN) return "Running";
    if (j->state == J_STOP) return "Stopped";
    {
        int st = j->st[j->n - 1];
        if (WIFSIGNALED(st)) { const char *n = sig_name(WTERMSIG(st), b); snprintf(b, 32, "%s", n ? n : "Killed"); return b; }
        if (WEXITSTATUS(st)) { snprintf(b, 32, "Exit %d", WEXITSTATUS(st)); return b; }
    }
    return "Done";
}
static void job_print(struct job *j, int pids)
{
    char b[48];
    int mark = j->id == sh_curjob ? '+' : j->id == sh_prevjob ? '-' : ' ';
    if (pids) printf("[%d]%c %d %-22s%s\n", j->id, mark, (int)j->pids[0], job_statestr(j, b), j->cmd);
    else printf("[%d]%c  %-24s%s\n", j->id, mark, job_statestr(j, b), j->cmd);
}
/* before a prompt: tell what finished */
static void jobs_notify(void)
{
    int i;
    reap_all();
    for (i = 0; i < sh_njobs; i++) {
        struct job *j = sh_jobs[i];
        if (j->state == J_DONE) { if (sh_interactive) { job_print(j, 0); fflush(stdout); } job_free(j); i--; }
        else if (j->changed && j->state == J_STOP) { j->changed = 0; }
    }
}
static int job_waitfg(struct job *j)
{
    int st;
    while (j->state == J_RUN) {
        int r = reap(1);
        if (!r) { int k; for (k = 0; k < j->n; k++) if (!j->done[k]) j->done[k] = 1; job_state(j); }
    }
    st = job_status(j);
    if (sh_opt[O_m] && sh_ttyfd >= 0) {
        tcsetpgrp(sh_ttyfd, sh_pgid);
        if (j->state == J_STOP) { tcgetattr(sh_ttyfd, &sh_tmodes); }
        tcsetattr(sh_ttyfd, TCSADRAIN, &sh_tmodes);
    }
    if (j->state == J_STOP) {
        sh_prevjob = sh_curjob != j->id ? sh_curjob : sh_prevjob; sh_curjob = j->id;
        fputc('\n', stderr);
        job_print(j, 0); fflush(stdout);
        j->changed = 0;
    } else {
        if (sh_interactive && j->n && WIFSIGNALED(j->st[j->n - 1])) {
            int s = WTERMSIG(j->st[j->n - 1]);
            if (s == SIGINT) fputc('\n', stderr);
            else if (s != SIGPIPE) { char b[32]; const char *n = sig_name(s, b); fprintf(stderr, "%s\n", n ? n : "Killed"); }
        }
        job_free(j);
    }
    return st;
}

/* ---- processes ---- */

static void sh_child_init(int bg)
{
    int s;
    sh_inchild = 1;
    for (s = 1; s < NSIG; s++) {
        if (sh_trap[s] && *sh_trap[s]) { free(sh_trap[s]); sh_trap[s] = NULL; signal(s, SIG_DFL); }
        else if (!sh_trap[s] && !sh_ign_entry[s] && (s == SIGINT || s == SIGQUIT || s == SIGTERM || s == SIGTSTP || s == SIGTTIN || s == SIGTTOU || s == SIGCHLD))
            signal(s, SIG_DFL);
        sh_pending[s] = 0;
    }
    sh_anypending = 0;
    if (sh_trap[0]) { free(sh_trap[0]); sh_trap[0] = NULL; }
    if (bg && !sh_opt[O_m]) {
        if (!sh_trap[SIGINT]) signal(SIGINT, SIG_IGN);
        if (!sh_trap[SIGQUIT]) signal(SIGQUIT, SIG_IGN);
        { int fd = open("/dev/null", O_RDONLY); if (fd > 0) { dup2(fd, 0); close(fd); } }
    }
    sh_interactive = 0;
    sh_opt[O_m] = 0;
    {   /* a subshell still lists the background jobs, as jobs | ... expects; the rest are not its business */
        int i;
        for (i = 0; i < sh_njobs; i++) if (!sh_jobs[i]->bg) { job_free(sh_jobs[i]); i--; }
    }
    if (sh_ttyfd >= 0) { close(sh_ttyfd); sh_ttyfd = -1; }
}
static pid_t sh_fork(struct job *j, int fg)
{
    pid_t pid;
    fflush(stdout); fflush(stderr);
    pid = fork();
    if (pid < 0) { sh_err("fork: %s", strerror(errno)); return -1; }
    if (!pid) {
        if (sh_opt[O_m] && j) {
            pid_t pg = j->pgid ? j->pgid : getpid();
            setpgid(0, pg);
            if (fg && sh_ttyfd >= 0) tcsetpgrp(sh_ttyfd, pg);
        }
        sh_child_init(!fg);
        return 0;
    }
    if (j) {
        if (sh_opt[O_m]) { if (!j->pgid) j->pgid = pid; setpgid(pid, j->pgid); }
        else if (!j->pgid) j->pgid = pid;
        job_add(j, pid);
    }
    return pid;
}
static __attribute__((noreturn)) void child_exit(int st) { if (sh_trap[0]) sh_exit(st); fflush(stdout); fflush(stderr); _exit(st & 255); }

/* ---- redirections ---- */

struct rsave { struct rsave *up; int fd[16], saved[16], n; };
static struct rsave *sh_rsaves;

static void rsave_fd(struct rsave *s, int fd)
{
    int i;
    if (!s) return;
    for (i = 0; i < s->n; i++) if (s->fd[i] == fd) return;
    if (s->n >= 16) return;
    s->fd[s->n] = fd;
    s->saved[s->n] = fcntl(fd, F_DUPFD_CLOEXEC, 10);
    s->n++;
}
static int heredoc_fd(const char *text)
{
    int p[2];
    size_t n = strlen(text);
    if (pipe(p) < 0) return -1;
    if (n <= 65536) { write_all(p[1], text, n); close(p[1]); return p[0]; }
    fflush(stdout); fflush(stderr);
    if (!fork()) { close(p[0]); write_all(p[1], text, n); _exit(0); }
    close(p[1]);
    return p[0];
}
static int redir_do(struct redir *r, struct rsave *s)
{
    for (; r; r = r->next) {
        int fd = r->fd, nfd = -1;
        char *w = NULL;
        if (fd <= 2) { fflush(stdout); fflush(stderr); }
        if (r->op == R_HERE) {
            char *body = r->quoted ? xstrdup(r->body ? r->body : "") : expand_str(r->body ? r->body : "", r->body ? strlen(r->body) : 0, XHERE);
            rsave_fd(s, fd);
            nfd = heredoc_fd(body);
            free(body);
            if (nfd < 0) { sh_err("cannot make a here-document: %s", strerror(errno)); return -1; }
        } else {
            w = expand_str(r->word, strlen(r->word), 0);
            if (r->op == R_DUPIN || r->op == R_DUPOUT) {
                if (!strcmp(w, "-")) { rsave_fd(s, fd); close(fd); free(w); continue; }
                {
                    char *e;
                    long src = strtol(w, &e, 10);
                    if (!*w || *e || src < 0) { sh_err("%s: ambiguous redirect", w); free(w); return -1; }
                    if (fcntl((int)src, F_GETFD, 0) < 0) { sh_err("%ld: %s", src, strerror(EBADF)); free(w); return -1; }
                    rsave_fd(s, fd);
                    if (src != fd && dup2((int)src, fd) < 0) { sh_err("%ld: %s", src, strerror(errno)); free(w); return -1; }
                    free(w);
                    continue;
                }
            }
            rsave_fd(s, fd);
            switch (r->op) {
            case R_IN: nfd = open(w, O_RDONLY); break;
            case R_APP: nfd = open(w, O_WRONLY | O_CREAT | O_APPEND, 0666); break;
            case R_RW: nfd = open(w, O_RDWR | O_CREAT, 0666); break;
            case R_OUT:
                if (sh_opt[O_C]) {
                    struct stat st;
                    nfd = open(w, O_WRONLY | O_CREAT | O_EXCL, 0666);
                    if (nfd < 0 && errno == EEXIST) {
                        if (stat(w, &st) == 0 && !S_ISREG(st.st_mode)) nfd = open(w, O_WRONLY);
                        else { sh_err("%s: cannot overwrite existing file", w); free(w); return -1; }
                    }
                    break;
                }
                /* fall through */
            case R_CLOB: nfd = open(w, O_WRONLY | O_CREAT | O_TRUNC, 0666); break;
            }
            if (nfd < 0) { sh_err("%s: %s", w, strerror(errno)); free(w); return -1; }
            free(w);
        }
        if (nfd != fd) { dup2(nfd, fd); close(nfd); }
        fcntl(fd, F_SETFD, 0);
    }
    return 0;
}
static void redir_pop(void)
{
    struct rsave *s = sh_rsaves;
    int i;
    fflush(stdout); fflush(stderr);
    for (i = s->n - 1; i >= 0; i--) {
        if (s->saved[i] >= 0) { dup2(s->saved[i], s->fd[i]); close(s->saved[i]); }
        else close(s->fd[i]);
    }
    sh_rsaves = s->up;
    free(s);
}
static int redir_push(struct redir *r)
{
    struct rsave *s = xmalloc(sizeof *s);
    s->n = 0; s->up = sh_rsaves; sh_rsaves = s;
    if (redir_do(r, s) < 0) { redir_pop(); return -1; }
    return 0;
}

/* ---- running ---- */

#define EV_EXIT 1       /* the last thing this process does: a command may exec in its place */
static int run(struct node *n, int fl);

struct sh_builtin { const char *name; int (*fn)(int, char **); int special; };
static const struct sh_builtin *builtin_find(const char *name);

static int path_search(const char *name, char *out, size_t sz)
{
    const char *path = var_get("PATH"), *p, *e;
    int found_noexec = 0;
    if (!path) path = "/usr/local/bin:/usr/bin:/bin";
    for (p = path;; p = e + 1) {
        struct stat st;
        e = strchr(p, ':');
        if (!e) e = p + strlen(p);
        if (e == p) snprintf(out, sz, "%s", name);
        else snprintf(out, sz, "%.*s/%s", (int)(e - p), p, name);
        if (stat(out, &st) == 0 && S_ISREG(st.st_mode)) {
            if (access(out, X_OK) == 0) return 0;
            found_noexec = 1;
        }
        if (!*e) break;
    }
    return found_noexec ? -2 : -1;
}

int main(int argc, char **argv);
static __attribute__((noreturn)) void exec_external(char **argv, char **env)
{
    char path[PATH_MAX];
    int e;
    struct stat st;
    if (strchr(argv[0], '/')) snprintf(path, sizeof path, "%s", argv[0]);
    else {
        int r = path_search(argv[0], path, sizeof path);
        if (r == -1) { sh_err("%s: not found", argv[0]); child_exit(127); }
        if (r == -2) { sh_err("%s: Permission denied", argv[0]); child_exit(126); }
    }
    /* one of rifle's tools: run it here, no exec */
    if (sh_self.st_ino && stat(path, &st) == 0 && st.st_ino == sh_self.st_ino && st.st_dev == sh_self.st_dev) {
        const char *b = base_of(argv[0]);
        if (strcmp(b, "sh") && strcmp(b, "rifle") && find_applet(b)) {
            int argc = 0, s;
            while (argv[argc]) argc++;
            environ = env;
            for (s = 1; s < NSIG; s++) if (s != SIGKILL && s != SIGSTOP && !sh_ign_entry[s]) signal(s, SIG_DFL);
            optind = 1;
            status = 0;
            child_exit(main(argc, argv));
        }
    }
    execve(path, argv, env);
    e = errno;
    if (e == ENOEXEC) {
        /* no #!: a script for this shell */
        int argc = 0;
        char **nv;
        while (argv[argc]) argc++;
        nv = xmalloc((argc + 2) * sizeof *nv);
        nv[0] = "sh"; nv[1] = path;
        memcpy(nv + 2, argv + 1, argc * sizeof *nv);
        execve(sh_selfpath, nv, env);
        e = errno;
    }
    if (e == ENOENT && !strchr(argv[0], '/')) sh_err("%s: not found", argv[0]);
    else sh_err("%s: %s", argv[0], strerror(e));
    child_exit(e == ENOENT ? 127 : 126);
}

/* set -x */
static int sh_needsquote(const char *s)
{
    if (!*s) return 1;
    for (; *s; s++) if (!(isalnum((unsigned char)*s) || strchr("_./:=@%+,-", *s))) return 1;
    return 0;
}
static void trace(char **asg, int nasg, char **argv, int argc)
{
    const char *ps4 = var_get("PS4");
    char *p = ps4 ? expand_str(ps4, strlen(ps4), XQ) : xstrdup("+ ");
    struct shbuf b = { 0 };
    int i;
    sb_adds(&b, p);
    free(p);
    for (i = 0; i < nasg; i++) {
        size_t l = strcspn(asg[i], "=");
        if (i) sb_addc(&b, ' ');
        sb_addn(&b, asg[i], l + 1);
        if (sh_needsquote(asg[i] + l + 1) && asg[i][l + 1]) sb_addq(&b, asg[i] + l + 1); else sb_adds(&b, asg[i] + l + 1);
    }
    for (i = 0; i < argc; i++) {
        if (i || nasg) sb_addc(&b, ' ');
        if (sh_needsquote(argv[i])) sb_addq(&b, argv[i]); else sb_adds(&b, argv[i]);
    }
    sb_addc(&b, '\n');
    fflush(stdout);
    write_all(2, b.s, b.n);
    free(b.s);
}

/* the assignments in front of a command, made for good or until it is done */
struct tsave { char *name, *val; int flags, existed; };
static int assign_all(char **asg, int n, struct tsave **save)
{
    int i;
    if (save) *save = xmalloc((n + 1) * sizeof **save);
    for (i = 0; i < n; i++) {
        char *eq = strchr(asg[i], '='), nb[256];
        size_t l = eq - asg[i];
        if (l >= sizeof nb) l = sizeof nb - 1;
        memcpy(nb, asg[i], l); nb[l] = 0;
        if (save) {
            struct var *v = var_lookup(nb, l);
            (*save)[i].name = xstrdup(nb);
            (*save)[i].existed = v != NULL;
            (*save)[i].val = v && v->val ? xstrdup(v->val) : NULL;
            (*save)[i].flags = v ? v->flags : 0;
        }
        if (var_set(nb, eq + 1, save ? V_EXPORT : 0) < 0) return -1;
    }
    return 0;
}
static void assign_restore(struct tsave *s, int n)
{
    int i;
    for (i = n - 1; i >= 0; i--) {
        struct var *v = var_make(s[i].name, strlen(s[i].name));
        free(v->val);
        v->val = s[i].val; v->flags = s[i].flags;
        free(s[i].name);
    }
    free(s);
}

static int run_applet_inproc(const char *name, int argc, char **argv)
{
    const struct applet *a = find_applet(name);
    jmp_buf jb;
    volatile int rc;
    const char *sp = prog, *su = tool_usage, *sa = tool_about;
    int ss = status;
    prog = a->name; tool_usage = a->usage; tool_about = a->about; status = 0; optind = 1;
    clearerr(stdout);
    if (!(rc = setjmp(jb))) { inproc_jmp = &jb; rc = a->fn(argc, argv) + 1; }
    inproc_jmp = NULL;
    rc--;
    if (fflush(stdout) == EOF || ferror(stdout)) { if (errno != EPIPE) say("write error: %s", strerror(errno ? errno : EIO)); if (!rc) rc = 1; }
    clearerr(stdout);
    prog = sp; tool_usage = su; tool_about = sa; status = ss;
    return rc;
}

struct frame_pos { char **pos; int npos; };
static int call_func(struct func *f, int argc, char **argv)
{
    struct frame *fr = xmalloc(sizeof *fr);
    char **savepos = sh_pos;
    int savenpos = sh_npos, saveloop = sh_loopdepth, st, i;
    fr->up = sh_frame; fr->locals = NULL;
    sh_frame = fr;
    sh_pos = xmalloc((argc + 1) * sizeof *sh_pos);
    for (i = 1; i < argc; i++) sh_pos[i - 1] = xstrdup(argv[i]);
    sh_pos[argc - 1] = NULL;
    sh_npos = argc - 1;
    if (++sh_funcdepth > 1000) { sh_err("%s: maximum function nesting level exceeded", f->name); sh_funcdepth--; sh_abort(2); }
    sh_loopdepth = 0;
    {   /* the body stays while it runs, even if the function is defined again or unset */
        struct arena *ar = f->arena;
        struct node *body = f->body;
        arena_ref(ar);
        st = run(body, 0);
        arena_unref(ar);
    }
    if (sh_skip == SKIP_RET) { sh_skip = 0; st = sh_status; }
    sh_funcdepth--;
    sh_loopdepth = saveloop;
    for (i = 0; i < sh_npos; i++) free(sh_pos[i]);
    free(sh_pos);
    sh_pos = savepos; sh_npos = savenpos;
    frame_pop();
    return st;
}

static char **sh_cur_asg;   /* exec needs them for its environment */
static int sh_cur_nasg;

#define RS_NOFUNC 1
static int run_simple(struct words *w, char **asg, int nasg, struct redir *redir, int fl, int how)
{
    const char *name = w->v[0];
    const struct sh_builtin *b = strchr(name, '/') ? NULL : builtin_find(name);
    struct func *f = (b && b->special) || (how & RS_NOFUNC) || strchr(name, '/') ? NULL : func_find(name);
    int st;
    if (b && b->special) {
        if (!strcmp(name, "exec") && w->n == 1) {
            if (redir_do(redir, NULL) < 0) { if (!sh_interactive) sh_exit(1); return 1; }
            if (assign_all(asg, nasg, NULL) < 0) { if (!sh_interactive) sh_exit(1); return 1; }
            return 0;
        }
        if (redir_push(redir) < 0) { if (!sh_interactive) sh_exit(1); return 1; }
        if (assign_all(asg, nasg, NULL) < 0) { redir_pop(); if (!sh_interactive) sh_exit(1); return 1; }
        sh_cur_asg = asg; sh_cur_nasg = nasg;
        st = b->fn(w->n, w->v);
        fflush(stdout); fflush(stderr);
        redir_pop();
        return st;
    }
    if (f) {
        if (redir_push(redir) < 0) return 1;
        if (assign_all(asg, nasg, NULL) < 0) { redir_pop(); return 1; }
        st = call_func(f, w->n, w->v);
        redir_pop();
        return st;
    }
    if (b) {
        struct tsave *ts;
        if (redir_push(redir) < 0) return 1;
        if (assign_all(asg, nasg, &ts) < 0) { assign_restore(ts, nasg); redir_pop(); return 1; }
        sh_cur_asg = asg; sh_cur_nasg = nasg;
        st = b->fn(w->n, w->v);
        fflush(stdout); fflush(stderr);
        assign_restore(ts, nasg);
        redir_pop();
        return st;
    }
    if ((fl & EV_EXIT) && !sh_trap[0]) {
        if (redir_do(redir, NULL) < 0) child_exit(1);
        exec_external(w->v, var_environ(asg, nasg));
    }
    {
        struct job *j = job_new();
        pid_t pid = sh_fork(j, 1);
        if (pid < 0) { job_free(j); return 2; }
        if (!pid) {
            if (redir_do(redir, NULL) < 0) child_exit(1);
            exec_external(w->v, var_environ(asg, nasg));
        }
        return job_waitfg(j);
    }
}

static int is_decl(const char *s) { return !strcmp(s, "export") || !strcmp(s, "readonly") || !strcmp(s, "local"); }
static int run_cmd(struct node *n, int fl)
{
    struct words w = { 0 };
    char **asg = NULL;
    int i, st, decl = 0;
    sh_lineno = n->line;
    sh_cmdsubst_status = 0;
    for (i = 0; i < n->argc; i++) {
        /* export, readonly and local take NAME=value as an assignment: no splitting */
        if (i > 0 && decl) {
            const char *r = n->argv[i];
            size_t l = sh_namelen(r);
            if (l && r[l] == '=') { words_add(&w, expand_str(r, strlen(r), XASG)); continue; }
        }
        expand_words(n->argv + i, 1, &w);
        if (i == 0 && w.n && is_decl(w.v[0])) decl = 1;
    }
    if (!w.v) { words_add(&w, NULL); w.n = 0; }
    if (n->nasg) {
        struct tsave *ts = xmalloc(n->nasg * sizeof *ts);
        asg = xmalloc((n->nasg + 1) * sizeof *asg);
        for (i = 0; i < n->nasg; i++) {
            const char *a = n->asg[i], *eq = strchr(a, '=');
            char *v = expand_str(eq + 1, strlen(eq + 1), XASG);
            struct var *vr = var_make(a, eq - a);
            asg[i] = xmalloc((eq - a) + strlen(v) + 2);
            sprintf(asg[i], "%.*s=%s", (int)(eq - a), a, v);
            ts[i].name = xstrndup(a, eq - a); ts[i].val = vr->val ? xstrdup(vr->val) : NULL; ts[i].flags = vr->flags;
            if (!(vr->flags & V_RO)) { free(vr->val); vr->val = v; } else free(v);
        }
        asg[n->nasg] = NULL;
        assign_restore(ts, n->nasg);   /* put back: what happens to them depends on the command */
    }
    if (sh_opt[O_x] && (w.n || n->nasg)) trace(asg, n->nasg, w.v, w.n);
    if (!w.n) {
        st = sh_cmdsubst_status;
        if (assign_all(asg, n->nasg, NULL) < 0) { st = 1; if (!sh_interactive) sh_exit(127); }
        if (n->redir) { if (redir_push(n->redir) < 0) st = 1; else redir_pop(); }
    } else st = run_simple(&w, asg, n->nasg, n->redir, fl, 0);
    for (i = 0; i < w.n; i++) free(w.v[i]);
    free(w.v);
    for (i = 0; i < n->nasg; i++) free(asg[i]);
    free(asg);
    return st;
}

static int run_pipe(struct node *n)
{
    struct job *j = job_new();
    int in = -1, i, p[2];
    for (i = 0; i < n->nkids; i++) {
        pid_t pid;
        if (i < n->nkids - 1 && pipe(p) < 0) { sh_err("pipe: %s", strerror(errno)); break; }
        pid = sh_fork(j, 1);
        if (!pid) {
            if (in >= 0) { dup2(in, 0); close(in); }
            if (i < n->nkids - 1) { close(p[0]); if (p[1] != 1) { dup2(p[1], 1); close(p[1]); } }
            child_exit(run(n->kids[i], EV_EXIT));
        }
        if (in >= 0) close(in);
        if (i < n->nkids - 1) { close(p[1]); in = p[0]; }
        if (pid < 0) break;
    }
    if (in >= 0) close(in);
    return job_waitfg(j);
}

static void loop_skip(int *stop)
{
    if (sh_skip == SKIP_BREAK) { if (--sh_skipn <= 0) sh_skip = 0; *stop = 1; }
    else if (sh_skip == SKIP_CONT) { if (--sh_skipn <= 0) sh_skip = 0; else *stop = 1; }
    else if (sh_skip) *stop = 1;
}

static int case_match(struct node *n)
{
    char *word = expand_str(n->name, strlen(n->name), 0);
    struct citem *it;
    int st = 0, fall = 0;
    for (it = n->items; it; it = it->next) {
        int i, m = fall;
        for (i = 0; !m && i < it->npats; i++) {
            char *p = expand_pat(it->pats[i], strlen(it->pats[i]));
            m = !fnmatch(p, word, 0);
            free(p);
        }
        if (!m) continue;
        st = it->body ? run(it->body, 0) : 0;
        if (sh_skip || !it->fall) break;
        fall = 1;
    }
    free(word);
    return st;
}

static int run_inner(struct node *n, int fl)
{
    int st = 0, stop = 0;
    switch (n->type) {
    case N_CMD:
        st = run_cmd(n, fl);
        if (st && sh_opt[O_e] && !sh_noerrexit) { sh_status = st; sh_exit(st); }
        return st;
    case N_PIPE:
        st = run_pipe(n);
        if (st && sh_opt[O_e] && !sh_noerrexit) { sh_status = st; sh_exit(st); }
        return st;
    case N_SEQ:
        run(n->a, 0);
        if (sh_skip) return sh_status;
        return run(n->b, fl);
    case N_AND: case N_OR:
        sh_noerrexit++;
        st = run(n->a, 0);
        sh_noerrexit--;
        if (sh_skip) return st;
        if ((st == 0) == (n->type == N_AND)) st = run(n->b, fl);
        return st;
    case N_NOT:
        sh_noerrexit++;
        st = run(n->a, 0);
        sh_noerrexit--;
        return !st;
    case N_BG: {
        struct job *j = job_new();
        j->bg = 1;
        pid_t pid = sh_fork(j, 0);
        if (!pid) child_exit(run(n->a, EV_EXIT));
        if (pid < 0) { job_free(j); return 2; }
        sh_lastbg = pid;
        if (sh_interactive) { fprintf(stderr, "[%d] %d\n", j->id, (int)pid); }
        sh_prevjob = sh_curjob; sh_curjob = j->id;
        return 0;
    }
    case N_SUB:
        if (fl & EV_EXIT) {
            if (n->redir && redir_do(n->redir, NULL) < 0) child_exit(1);
            child_exit(run(n->a, EV_EXIT));
        }
        {
            struct job *j = job_new();
            pid_t pid = sh_fork(j, 1);
            if (!pid) {
                if (n->redir && redir_do(n->redir, NULL) < 0) child_exit(1);
                child_exit(run(n->a, EV_EXIT));
            }
            if (pid < 0) { job_free(j); return 2; }
            st = job_waitfg(j);
        }
        if (st && sh_opt[O_e] && !sh_noerrexit) { sh_status = st; sh_exit(st); }
        return st;
    case N_GROUP:
        return run(n->a, fl);
    case N_IF:
        sh_noerrexit++;
        st = run(n->a, 0);
        sh_noerrexit--;
        if (sh_skip) return st;
        if (!st) return run(n->b, fl);
        if (n->c) return run(n->c, fl);
        return 0;
    case N_WHILE: case N_UNTIL:
        sh_loopdepth++;
        for (;;) {
            int c;
            sh_noerrexit++;
            c = run(n->a, 0);
            sh_noerrexit--;
            loop_skip(&stop);
            if (stop) break;
            if ((c == 0) != (n->type == N_WHILE)) break;
            st = run(n->b, 0);
            loop_skip(&stop);
            if (stop) break;
        }
        sh_loopdepth--;
        return st;
    case N_FOR: {
        struct words w = { 0 };
        int i;
        if (n->argc < 0) { for (i = 0; i < sh_npos; i++) words_add(&w, xstrdup(sh_pos[i])); }
        else expand_words(n->argv, n->argc, &w);
        sh_loopdepth++;
        for (i = 0; i < w.n; i++) {
            if (var_set(n->name, w.v[i], 0) < 0) { st = 1; break; }
            st = run(n->a, 0);
            loop_skip(&stop);
            if (stop) break;
        }
        sh_loopdepth--;
        for (i = 0; i < w.n; i++) free(w.v[i]);
        free(w.v);
        return st;
    }
    case N_CASE:
        return case_match(n);
    case N_FUNC: {
        struct func *f = func_find(n->name);
        if (!f) { f = xmalloc(sizeof *f); f->name = xstrdup(n->name); f->arena = NULL; f->next = sh_funcs; sh_funcs = f; }
        arena_ref(n->arena);
        arena_unref(f->arena);
        f->body = n->a; f->arena = n->arena;
        return 0;
    }
    }
    return 0;
}

static int run(struct node *n, int fl)
{
    int st;
    if (!n) return sh_status = 0;
    if (sh_anypending) run_traps();
    if (sh_skip) return sh_status;
    if (n->redir && n->type != N_CMD && n->type != N_SUB) {
        if (redir_push(n->redir) < 0) return sh_status = 1;
        st = run_inner(n, fl & ~EV_EXIT);
        redir_pop();
    } else st = run_inner(n, fl);
    sh_status = st;
    if (sh_anypending) run_traps();
    return st;
}

/* ---- command substitution ---- */

static char *sh_cmdsubst(const char *text, size_t n)
{
    int p[2], st;
    pid_t pid;
    struct shbuf out = { 0 };
    char buf[4096];
    if (pipe(p) < 0) { sh_err("pipe: %s", strerror(errno)); return xstrdup(""); }
    fflush(stdout); fflush(stderr);
    pid = fork();
    if (pid < 0) { close(p[0]); close(p[1]); sh_err("fork: %s", strerror(errno)); return xstrdup(""); }
    if (!pid) {
        close(p[0]);
        if (p[1] != 1) { dup2(p[1], 1); close(p[1]); }
        sh_child_init(0);
        sh_eval(text, n);
        sh_exit(sh_status);
    }
    close(p[1]);
    for (;;) {
        ssize_t r = read(p[0], buf, sizeof buf);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        sb_addn(&out, buf, r);
    }
    close(p[0]);
    while (waitpid(pid, &st, 0) < 0) if (errno != EINTR) { st = 0; break; }
    sh_cmdsubst_status = sh_status = wait_status(st);
    {   /* NULs go, trailing newlines go */
        char *s = sb_str(&out), *d = s;
        size_t i;
        for (i = 0; i < out.n; i++) if (s[i]) *d++ = s[i];
        while (d > s && d[-1] == '\n') d--;
        *d = 0;
        return s;
    }
}

/* ---- reading and running text ---- */

static void sh_syntax(struct lex *lx)
{
    if (sh_interactive) fprintf(stderr, "%s: %s\n", sh_name, lx->err[0] ? lx->err : "syntax error");
    else fprintf(stderr, "%s: line %d: %s\n", sh_name, lx->line, lx->err[0] ? lx->err : "syntax error");
}
/* every complete command of a text, one after the other: -c, eval, ., a script file, traps */
static int sh_eval(const char *text, size_t len)
{
    struct lex lx;
    int st = 0;
    memset(&lx, 0, sizeof lx);
    lx.buf = xstrndup(text, len); lx.len = len; lx.line = 1;
    for (;;) {
        struct node *nd;
        int eof = 0, r;
        size_t start = lx.pos;
        struct arena *save = sh_arena, *ar = arena_new();
        sh_arena = ar;
        r = shp_complete(&lx, &nd, &eof);
        sh_arena = save;
        if (r == 1 && lx.tok == T_EOF && !lx.nhd && !lx.err[0]) r = 0;
        if (r == 1 && lx.nhd) r = 0;   /* a here-document to the end of the text */
        if (r) {
            if (r == 1 && !lx.err[0]) snprintf(lx.err, sizeof lx.err, "syntax error: unexpected end of file");
            sh_syntax(&lx);
            arena_free(ar);
            st = sh_status = 2;
            if (!sh_interactive) sh_exit(2);
            break;
        }
        if (sh_opt[O_v]) { fprintf(stderr, "%.*s", (int)(lx.pos - start), lx.buf + start); fflush(stderr); }
        if (nd && !sh_opt[O_n]) {
            char *save = sh_curtext;
            size_t e = lx.pos;
            while (e > start && (lx.buf[e - 1] == '\n' || lx.buf[e - 1] == ' ')) e--;
            sh_curtext = xstrndup(lx.buf + start, e - start);
            st = run(nd, 0);
            free(sh_curtext);
            sh_curtext = save;
        }
        arena_free(ar);
        if (sh_skip || eof || lx.pos >= lx.len) break;
    }
    free(lx.buf);
    return st;
}

static char *read_file(const char *path, size_t *len)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    struct shbuf b = { 0 };
    char buf[8192];
    if (fd < 0) return NULL;
    for (;;) {
        ssize_t r = read(fd, buf, sizeof buf);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        sb_addn(&b, buf, r);
    }
    close(fd);
    *len = b.n;
    return sb_str(&b);
}

/* ---- builtins ---- */

static int b_true(int argc, char **argv) { return 0; }
static int b_false(int argc, char **argv) { return 1; }
static int b_echo(int argc, char **argv) { return run_applet_inproc("echo", argc, argv); }
static int b_printf(int argc, char **argv) { return run_applet_inproc("printf", argc, argv); }
static int b_test(int argc, char **argv) { return run_applet_inproc(argv[0][0] == '[' ? "[" : "test", argc, argv); }

/* the path with . and .. taken out, the way cd -L sees it */
static char *canon_path(const char *p)
{
    struct shbuf b = { 0 };
    const char *s = p;
    while (*s) {
        const char *e;
        size_t n;
        while (*s == '/') s++;
        if (!*s) break;
        e = strchr(s, '/'); if (!e) e = s + strlen(s);
        n = e - s;
        if (n == 1 && s[0] == '.') ;
        else if (n == 2 && s[0] == '.' && s[1] == '.') { while (b.n && b.s[b.n - 1] != '/') b.n--; if (b.n) b.n--; b.s[b.n] = 0; }
        else { sb_addc(&b, '/'); sb_addn(&b, s, n); }
        s = e;
    }
    if (!b.n) sb_addc(&b, '/');
    return sb_take(&b);
}
static int b_cd(int argc, char **argv)
{
    int i = 1, phys = 0, print = 0;
    const char *dir;
    char *target = NULL, cwd[PATH_MAX];
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        if (!strcmp(argv[i], "--")) { i++; break; }
        if (!strcmp(argv[i], "-P")) phys = 1;
        else if (!strcmp(argv[i], "-L")) phys = 0;
        else if (!strcmp(argv[i], "-")) break;
        else { sh_err("cd: %s: invalid option", argv[i]); return 2; }
    }
    if (i < argc - 1) { sh_err("cd: too many arguments"); return 1; }
    dir = i < argc ? argv[i] : var_get("HOME");
    if (!dir) { sh_err("cd: HOME not set"); return 1; }
    if (!strcmp(dir, "-")) { dir = var_get("OLDPWD"); if (!dir) { sh_err("cd: OLDPWD not set"); return 1; } print = 1; }
    if (!*dir) dir = ".";
    if (dir[0] != '/' && strncmp(dir, "./", 2) && strncmp(dir, "../", 3) && strcmp(dir, ".") && strcmp(dir, "..")) {
        const char *cdp = var_get("CDPATH"), *p, *e;
        if (cdp) for (p = cdp;; p = e + 1) {
            struct stat st;
            char cand[PATH_MAX];
            e = strchr(p, ':'); if (!e) e = p + strlen(p);
            if (e == p) snprintf(cand, sizeof cand, "%s", dir);
            else snprintf(cand, sizeof cand, "%.*s/%s", (int)(e - p), p, dir);
            if (stat(cand, &st) == 0 && S_ISDIR(st.st_mode)) { target = xstrdup(cand); if (e != p) print = 1; break; }
            if (!*e) break;
        }
    }
    if (!target) target = xstrdup(dir);
    if (!phys) {
        const char *pwd = var_get("PWD");
        char *full;
        if (target[0] == '/') full = canon_path(target);
        else {
            char *j = xmalloc(strlen(pwd ? pwd : "/") + strlen(target) + 2);
            sprintf(j, "%s/%s", pwd && pwd[0] == '/' ? pwd : (getcwd(cwd, sizeof cwd) ? cwd : "/"), target);
            full = canon_path(j);
            free(j);
        }
        if (chdir(full) == 0) {
            var_set("OLDPWD", pwd ? pwd : "", 0);
            var_set("PWD", full, 0);
            if (print) printf("%s\n", full);
            free(full); free(target);
            return 0;
        }
        free(full);
    }
    if (chdir(target) < 0) { sh_err("cd: %s: %s", dir, strerror(errno)); free(target); return 1; }
    free(target);
    {
        const char *pwd = var_get("PWD");
        var_set("OLDPWD", pwd ? pwd : "", 0);
    }
    if (getcwd(cwd, sizeof cwd)) var_set("PWD", cwd, 0);
    if (print) printf("%s\n", var_get("PWD"));
    return 0;
}
static int b_pwd(int argc, char **argv)
{
    char cwd[PATH_MAX];
    const char *pwd = var_get("PWD");
    int phys = argc > 1 && !strcmp(argv[argc - 1], "-P");
    if (!phys && pwd && pwd[0] == '/') {
        struct stat a, b;
        if (stat(pwd, &a) == 0 && stat(".", &b) == 0 && a.st_ino == b.st_ino && a.st_dev == b.st_dev) { printf("%s\n", pwd); return 0; }
    }
    if (!getcwd(cwd, sizeof cwd)) { sh_err("pwd: %s", strerror(errno)); return 1; }
    printf("%s\n", cwd);
    return 0;
}

static void print_var(const char *prefix, struct var *v)
{
    struct shbuf b = { 0 };
    sb_adds(&b, prefix);
    sb_adds(&b, v->name);
    if (v->val) { sb_addc(&b, '='); sb_addq(&b, v->val); }
    puts(b.s);
    free(b.s);
}
static int b_export(int argc, char **argv)
{
    int ro = argv[0][0] == 'r', i = 1, st = 0, flag = ro ? V_RO : V_EXPORT;
    if (i < argc && !strcmp(argv[i], "-p")) i++;
    if (i < argc && !strcmp(argv[i], "--")) i++;
    if (i >= argc) {
        int n, k;
        struct var **all = var_sorted(&n);
        for (k = 0; k < n; k++) if (all[k]->flags & flag) print_var(ro ? "readonly " : "export ", all[k]);
        free(all);
        return 0;
    }
    for (; i < argc; i++) {
        char *eq = strchr(argv[i], '=');
        size_t l = eq ? (size_t)(eq - argv[i]) : strlen(argv[i]);
        if (!sh_isname(argv[i], l)) { sh_err("%s: `%s': not a valid identifier", argv[0], argv[i]); st = 1; continue; }
        if (eq) {
            char *name = xstrndup(argv[i], l);
            if (var_set(name, eq + 1, flag) < 0) st = 1;
            free(name);
        } else var_make(argv[i], l)->flags |= flag;
    }
    return st;
}
static int b_unset(int argc, char **argv)
{
    int i = 1, fn = 0, st = 0;
    for (; i < argc && argv[i][0] == '-'; i++) {
        if (!strcmp(argv[i], "-f")) fn = 1;
        else if (!strcmp(argv[i], "-v")) fn = 0;
        else if (!strcmp(argv[i], "--")) { i++; break; }
        else { sh_err("unset: %s: invalid option", argv[i]); return 2; }
    }
    for (; i < argc; i++) {
        if (fn) {
            struct func **p;
            for (p = &sh_funcs; *p; p = &(*p)->next) if (!strcmp((*p)->name, argv[i])) { struct func *d = *p; *p = d->next; arena_unref(d->arena); free(d->name); free(d); break; }
            continue;
        }
        if (!sh_isname(argv[i], strlen(argv[i]))) { sh_err("unset: `%s': not a valid identifier", argv[i]); st = 1; continue; }
        if (var_unset(argv[i]) < 0) st = 1;
        else if (!var_lookup(argv[i], strlen(argv[i]))) {
            /* no variable: a function of that name goes, as in other shells */
            struct func **p;
            for (p = &sh_funcs; *p; p = &(*p)->next) if (!strcmp((*p)->name, argv[i])) { struct func *d = *p; *p = d->next; arena_unref(d->arena); free(d->name); free(d); break; }
        }
    }
    return st;
}
static void set_positional(char **v, int n)
{
    int i;
    char **np = xmalloc((n + 1) * sizeof *np);
    for (i = 0; i < n; i++) np[i] = xstrdup(v[i]);
    np[n] = NULL;
    for (i = 0; i < sh_npos; i++) free(sh_pos[i]);
    free(sh_pos);
    sh_pos = np; sh_npos = n;
}
static int set_option(const char *name, int on)
{
    int i;
    if (!strcmp(name, "pipefail")) { sh_pipefail = on; return 0; }
    if (!strcmp(name, "ignoreeof")) { sh_ignoreeof = on; return 0; }
    if (!strcmp(name, "vi") || !strcmp(name, "emacs") || !strcmp(name, "posix") || !strcmp(name, "nolog")) return 0;
    for (i = 0; sh_optletters[i]; i++) if (!strcmp(sh_optnames[i], name)) { if (i != O_i) sh_opt[i] = on; return 0; }
    return -1;
}
static int set_letter(int c, int on)
{
    const char *p = strchr(sh_optletters, c);
    if (!p || c == 'i') return -1;
    sh_opt[p - sh_optletters] = on;
    return 0;
}
static int b_set(int argc, char **argv)
{
    int i = 1;
    if (argc == 1) {
        int n, k;
        struct var **all = var_sorted(&n);
        for (k = 0; k < n; k++) {
            if (!all[k]->val) continue;
            if (sh_needsquote(all[k]->val)) { struct shbuf b = { 0 }; sb_adds(&b, all[k]->name); sb_addc(&b, '='); sb_addq(&b, all[k]->val); puts(b.s); free(b.s); }
            else printf("%s=%s\n", all[k]->name, all[k]->val);
        }
        free(all);
        return 0;
    }
    for (; i < argc && (argv[i][0] == '-' || argv[i][0] == '+'); i++) {
        const char *a = argv[i];
        int on = a[0] == '-', k;
        if (!strcmp(a, "--")) { set_positional(argv + i + 1, argc - i - 1); return 0; }
        if (!strcmp(a, "-")) { sh_opt[O_x] = sh_opt[O_v] = 0; if (i + 1 < argc) set_positional(argv + i + 1, argc - i - 1); return 0; }
        if (!a[1]) break;
        for (k = 1; a[k]; k++) {
            if (a[k] == 'o') {
                if (i + 1 >= argc) {
                    int m;
                    for (m = 0; sh_optletters[m]; m++) {
                        if (m == O_i) continue;
                        if (on) printf("%-15s\t%s\n", sh_optnames[m], sh_opt[m] ? "on" : "off");
                        else printf("set %co %s\n", sh_opt[m] ? '-' : '+', sh_optnames[m]);
                    }
                    if (on) printf("%-15s\t%s\n", "pipefail", sh_pipefail ? "on" : "off");
                    else printf("set %co pipefail\n", sh_pipefail ? '-' : '+');
                    return 0;
                }
                if (set_option(argv[++i], on) < 0) { sh_err("set: %s: invalid option name", argv[i]); return 2; }
                continue;
            }
            if (set_letter(a[k], on) < 0) { sh_err("set: %c%c: invalid option", a[0], a[k]); return 2; }
        }
    }
    if (i < argc) set_positional(argv + i, argc - i);
    return 0;
}
static int b_shift(int argc, char **argv)
{
    long n = 1;
    int i;
    if (argc > 1) { char *e; n = strtol(argv[1], &e, 10); if (*e || n < 0) { sh_err("shift: %s: numeric argument required", argv[1]); return 2; } }
    if (n > sh_npos) { sh_err("shift: %ld: shift count out of range", n); return 1; }
    for (i = 0; i < n; i++) free(sh_pos[i]);
    memmove(sh_pos, sh_pos + n, (sh_npos - n + 1) * sizeof *sh_pos);
    sh_npos -= n;
    return 0;
}
static int num_arg(const char *name, const char *s, long *out)
{
    char *e;
    *out = strtol(s, &e, 10);
    if (!*s || *e) { sh_err("%s: %s: numeric argument required", name, s); return -1; }
    return 0;
}
static int b_exit(int argc, char **argv)
{
    long n = sh_status;
    if (argc > 1 && num_arg("exit", argv[1], &n) < 0) n = 2;
    if (sh_interactive && sh_njobs && !sh_inchild) {
        int i;
        for (i = 0; i < sh_njobs; i++) if (sh_jobs[i]->state == J_STOP) { static int warned; if (!warned++) { fprintf(stderr, "There are stopped jobs.\n"); return 1; } break; }
    }
    sh_exit((int)n);
}
static int b_return(int argc, char **argv)
{
    long n = sh_status;
    if (argc > 1 && num_arg("return", argv[1], &n) < 0) n = 2;
    if (!sh_funcdepth && !sh_dotdepth) { sh_err("return: can only `return' from a function or sourced script"); return 1; }
    sh_skip = SKIP_RET;
    return sh_status = (int)(n & 255);
}
static int b_break(int argc, char **argv)
{
    long n = 1;
    if (argc > 1 && (num_arg(argv[0], argv[1], &n) < 0 || n < 1)) { if (n < 1) sh_err("%s: %s: loop count out of range", argv[0], argv[1]); return 1; }
    if (!sh_loopdepth) return 0;
    if (n > sh_loopdepth) n = sh_loopdepth;
    sh_skip = argv[0][0] == 'b' ? SKIP_BREAK : SKIP_CONT;
    sh_skipn = (int)n;
    return 0;
}
static int b_eval(int argc, char **argv)
{
    struct shbuf b = { 0 };
    int i, st;
    for (i = 1; i < argc; i++) { if (i > 1) sb_addc(&b, ' '); sb_adds(&b, argv[i]); }
    st = b.n ? sh_eval(b.s, b.n) : 0;
    free(b.s);
    return st;
}
static int b_exec(int argc, char **argv)
{
    int i = 1;
    if (i < argc && !strcmp(argv[i], "--")) i++;
    if (i >= argc) return 0;
    if (sh_opt[O_m] && sh_ttyfd >= 0) tcsetattr(sh_ttyfd, TCSADRAIN, &sh_tmodes);
    {
        int s;
        for (s = 1; s < NSIG; s++) if (sh_trap[s] && *sh_trap[s]) signal(s, SIG_DFL);
        if (sh_interactive) for (s = 1; s < NSIG; s++) if (!sh_trap[s] && (s == SIGINT || s == SIGQUIT || s == SIGTERM || s == SIGTSTP || s == SIGTTIN || s == SIGTTOU)) signal(s, SIG_DFL);
    }
    exec_external(argv + i, var_environ(sh_cur_asg, sh_cur_nasg));
}
static int b_dot(int argc, char **argv)
{
    char path[PATH_MAX], *text, **savepos = NULL;
    size_t len;
    int st, savenpos = 0, i = 1;
    if (i < argc && !strcmp(argv[i], "--")) i++;
    if (i >= argc) { sh_err(".: filename argument required"); return 2; }
    if (strchr(argv[i], '/')) snprintf(path, sizeof path, "%s", argv[i]);
    else {
        const char *pth = var_get("PATH"), *p, *e;
        struct stat st2;
        path[0] = 0;
        if (pth) for (p = pth;; p = e + 1) {
            e = strchr(p, ':'); if (!e) e = p + strlen(p);
            if (e == p) snprintf(path, sizeof path, "%s", argv[i]); else snprintf(path, sizeof path, "%.*s/%s", (int)(e - p), p, argv[i]);
            if (stat(path, &st2) == 0 && S_ISREG(st2.st_mode)) break;
            path[0] = 0;
            if (!*e) break;
        }
        if (!path[0]) snprintf(path, sizeof path, "%s", argv[i]);
    }
    if (!(text = read_file(path, &len))) {
        sh_err("%s: %s", argv[i], strerror(errno));
        if (!sh_interactive) sh_exit(1);
        return 1;
    }
    if (i + 1 < argc) { savepos = sh_pos; savenpos = sh_npos; sh_pos = NULL; sh_npos = 0; set_positional(argv + i + 1, argc - i - 1); }
    sh_dotdepth++;
    {
        int line = sh_lineno;
        st = sh_eval(text, len);
        sh_lineno = line;
    }
    sh_dotdepth--;
    if (sh_skip == SKIP_RET) { sh_skip = 0; st = sh_status; }
    if (savepos) { set_positional(NULL, 0); free(sh_pos); sh_pos = savepos; sh_npos = savenpos; }
    free(text);
    return st;
}

static int b_read(int argc, char **argv)
{
    int i = 1, raw = 0, silent = 0, nchars = -1, delim = '\n', st = 0, gotany = 0;
    const char *prompt = NULL;
    struct shbuf line = { 0 }, esc = { 0 };
    struct termios old;
    int restore = 0;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        for (a++; *a; a++) {
            if (*a == 'r') raw = 1;
            else if (*a == 's') silent = 1;
            else if (*a == 'p' || *a == 'd' || *a == 'n') {
                const char *v = a[1] ? a + 1 : (i + 1 < argc ? argv[++i] : NULL);
                if (!v) { sh_err("read: -%c: option requires an argument", *a); return 2; }
                if (*a == 'p') prompt = v; else if (*a == 'd') delim = (unsigned char)v[0]; else nchars = atoi(v);
                break;
            } else { sh_err("read: -%c: invalid option", *a); return 2; }
        }
    }
    for (int k = i; k < argc; k++) if (!sh_isname(argv[k], strlen(argv[k]))) { sh_err("read: `%s': not a valid identifier", argv[k]); return 1; }
    if (prompt && isatty(0)) { fputs(prompt, stderr); fflush(stderr); }
    if (silent && isatty(0) && tcgetattr(0, &old) == 0) { struct termios t = old; t.c_lflag &= ~ECHO; tcsetattr(0, TCSANOW, &t); restore = 1; }
    for (;;) {
        char c;
        ssize_t r;
        if (nchars >= 0 && (int)line.n >= nchars) break;
        r = read(0, &c, 1);
        if (r < 0 && errno == EINTR) { if (sh_anypending) { run_traps(); } continue; }
        if (r <= 0) { st = 1; break; }
        gotany = 1;
        if (!raw && c == '\\') {
            r = read(0, &c, 1);
            if (r <= 0) { st = 1; break; }
            if (c == '\n') { if (prompt && isatty(0)) { const char *ps2 = var_get("PS2"); fputs(ps2 ? ps2 : "> ", stderr); } continue; }
            sb_addc(&line, c); sb_addc(&esc, 1);
            continue;
        }
        if ((unsigned char)c == delim) break;
        sb_addc(&line, c); sb_addc(&esc, 0);
    }
    if (restore) { tcsetattr(0, TCSANOW, &old); if (silent) fputc('\n', stderr); }
    (void)gotany;
    if (i >= argc) {
        var_set("REPLY", sb_str(&line), 0);
    } else {
        const char *ifs = var_get("IFS");
        size_t p = 0, n = line.n;
        char *s = sb_str(&line), *e = sb_str(&esc);
        int k;
        if (!ifs) ifs = " \t\n";
#define ISWS(j) (!e[j] && strchr(" \t\n", s[j]) && strchr(ifs, s[j]) && s[j])
#define ISIFS(j) (!e[j] && s[j] && strchr(ifs, s[j]))
        while (p < n && ISWS(p)) p++;
        for (k = i; k < argc; k++) {
            struct shbuf v = { 0 };
            if (k == argc - 1) {
                size_t end = n;
                while (end > p && ISWS(end - 1)) end--;
                sb_addn(&v, s + p, end - p);
                /* one delimiter of IFS that is not white space at the very end goes too */
                if (v.n && end > p && ISIFS(end - 1) && !ISWS(end - 1)) {
                    size_t q;
                    int other = 0;
                    for (q = p; q < end - 1; q++) if (ISIFS(q)) { other = 1; break; }
                    if (!other) v.n--, v.s[v.n] = 0;
                }
                p = n;
            } else {
                while (p < n && !ISIFS(p)) sb_addc(&v, s[p++]);
                if (p < n) {
                    while (p < n && ISWS(p)) p++;
                    if (p < n && ISIFS(p)) { p++; while (p < n && ISWS(p)) p++; }
                }
            }
            if (var_set(argv[k], sb_str(&v), 0) < 0) st = 2;
            free(v.s);
        }
#undef ISWS
#undef ISIFS
    }
    free(line.s); free(esc.s);
    return st;
}

static void trap_print(int s)
{
    char b[32];
    struct shbuf q = { 0 };
    const char *n = s ? sig_name(s, b) : "EXIT";
    sb_addq(&q, sh_trap[s]);
    printf("trap -- %s %s\n", q.s, n ? n : "?");
    free(q.s);
}
static int b_trap(int argc, char **argv)
{
    int i = 1, st = 0, s;
    const char *action;
    if (i < argc && !strcmp(argv[i], "--")) i++;
    if (i < argc && (!strcmp(argv[i], "-l"))) {
        char b[32];
        for (s = 1; s < 65; s++) { const char *n = sig_name(s, b); if (n) printf("%2d) SIG%s\n", s, n); }
        return 0;
    }
    if (i < argc && !strcmp(argv[i], "-p")) i++;
    if (i >= argc) { for (s = 0; s < NSIG; s++) if (sh_trap[s]) trap_print(s); return 0; }
    action = argv[i];
    if (i + 1 == argc || (sig_number(argv[i]) >= 0 && isdigit((unsigned char)argv[i][0]))) action = "-";
    else i++;
    for (; i < argc; i++) {
        s = sig_number(argv[i]);
        if (s < 0 || s >= NSIG || s == SIGKILL || s == SIGSTOP) { sh_err("trap: %s: invalid signal specification", argv[i]); st = 1; continue; }
        if (s && sh_ign_entry[s] && !sh_interactive) continue;
        free(sh_trap[s]);
        if (!strcmp(action, "-")) {
            sh_trap[s] = NULL;
            if (s) {
                if (sh_interactive && (s == SIGINT)) sig_set(s, sh_onsig);
                else if (sh_interactive && (s == SIGQUIT || s == SIGTERM || s == SIGTSTP || s == SIGTTIN || s == SIGTTOU)) signal(s, SIG_IGN);
                else signal(s, SIG_DFL);
            }
            continue;
        }
        sh_trap[s] = xstrdup(action);
        if (s) { if (*action) sig_set(s, sh_onsig); else signal(s, SIG_IGN); }
    }
    return st;
}

static int b_umask(int argc, char **argv)
{
    int i = 1, sym = 0;
    mode_t m = umask(0);
    umask(m);
    if (i < argc && !strcmp(argv[i], "-S")) { sym = 1; i++; }
    if (i >= argc) {
        if (sym) {
            mode_t p = ~m & 0777;
            int w;
            const char *who = "ugo";
            for (w = 0; w < 3; w++) {
                int sh = 6 - 3 * w;
                printf("%c=%s%s%s%s", who[w], (p >> sh) & 4 ? "r" : "", (p >> sh) & 2 ? "w" : "", (p >> sh) & 1 ? "x" : "", w < 2 ? "," : "\n");
            }
        } else printf("%04o\n", (unsigned)m);
        return 0;
    }
    if (isdigit((unsigned char)argv[i][0])) {
        char *e;
        long v = strtol(argv[i], &e, 8);
        if (*e || v < 0 || v > 0777) { sh_err("umask: %s: octal number out of range", argv[i]); return 1; }
        umask((mode_t)v);
        return 0;
    }
    {   /* u=rwx,g+w,o-r: on the permissions, which are what the mask leaves */
        mode_t p = ~m & 0777;
        const char *s = argv[i];
        while (*s) {
            mode_t who = 0, bits = 0;
            int op;
            for (; *s && strchr("ugoa", *s); s++) who |= *s == 'u' ? 0700 : *s == 'g' ? 070 : *s == 'o' ? 07 : 0777;
            if (!who) who = 0777;
            if (!*s || !strchr("+-=", *s)) { sh_err("umask: %s: invalid symbolic mode", argv[i]); return 1; }
            op = *s++;
            for (; *s && strchr("rwx", *s); s++) bits |= *s == 'r' ? 0444 : *s == 'w' ? 0222 : 0111;
            bits &= who;
            if (op == '+') p |= bits; else if (op == '-') p &= ~bits; else p = (p & ~who) | bits;
            if (*s == ',') s++;
            else if (*s) { sh_err("umask: %s: invalid symbolic mode", argv[i]); return 1; }
        }
        umask(~p & 0777);
    }
    return 0;
}

static struct job *job_find(const char *spec, int quiet)
{
    int i;
    if (!spec || !strcmp(spec, "%") || !strcmp(spec, "%%") || !strcmp(spec, "%+")) {
        for (i = 0; i < sh_njobs; i++) if (sh_jobs[i]->id == sh_curjob) return sh_jobs[i];
        if (sh_njobs) return sh_jobs[sh_njobs - 1];
    } else if (!strcmp(spec, "%-")) {
        for (i = 0; i < sh_njobs; i++) if (sh_jobs[i]->id == sh_prevjob) return sh_jobs[i];
    } else if (spec[0] == '%' && isdigit((unsigned char)spec[1])) {
        int id = atoi(spec + 1);
        for (i = 0; i < sh_njobs; i++) if (sh_jobs[i]->id == id) return sh_jobs[i];
    } else if (spec[0] == '%' && spec[1] == '?') {
        for (i = 0; i < sh_njobs; i++) if (strstr(sh_jobs[i]->cmd, spec + 2)) return sh_jobs[i];
    } else if (spec[0] == '%') {
        for (i = 0; i < sh_njobs; i++) if (!strncmp(sh_jobs[i]->cmd, spec + 1, strlen(spec + 1))) return sh_jobs[i];
    } else {
        pid_t pid = atoi(spec);
        int k;
        for (i = 0; i < sh_njobs; i++) for (k = 0; k < sh_jobs[i]->n; k++) if (sh_jobs[i]->pids[k] == pid) return sh_jobs[i];
    }
    if (!quiet) sh_err("%s: no such job", spec ? spec : "current");
    return NULL;
}
static int b_jobs(int argc, char **argv)
{
    int i, pids = 0, only = 0;
    reap_all();
    for (i = 1; i < argc && argv[i][0] == '-'; i++) { if (strchr(argv[i], 'l')) pids = 1; if (strchr(argv[i], 'p')) only = 1; }
    for (i = 0; i < sh_njobs; i++) {
        struct job *j = sh_jobs[i];
        if (only) printf("%d\n", (int)j->pgid);
        else job_print(j, pids);
        if (j->state == J_DONE) { job_free(j); i--; }
    }
    return 0;
}
static int b_fg(int argc, char **argv)
{
    struct job *j;
    int fg = argv[0][0] == 'f';
    if (!sh_opt[O_m]) { sh_err("%s: no job control", argv[0]); return 1; }
    if (!(j = job_find(argc > 1 ? argv[1] : NULL, 0))) return 1;
    if (j->state == J_DONE) { sh_err("%s: job has terminated", argv[0]); return 1; }
    if (fg) {
        int k;
        {   /* the command without its & */
            size_t l = strlen(j->cmd);
            while (l && (j->cmd[l - 1] == '&' || j->cmd[l - 1] == ' ')) l--;
            printf("%.*s\n", (int)l, j->cmd); fflush(stdout);
        }
        tcsetpgrp(sh_ttyfd, j->pgid);
        kill(-j->pgid, SIGCONT);
        for (k = 0; k < j->n; k++) if (j->done[k] == 2) j->done[k] = 0;
        job_state(j);
        return job_waitfg(j);
    }
    kill(-j->pgid, SIGCONT);
    {
        int k;
        for (k = 0; k < j->n; k++) if (j->done[k] == 2) j->done[k] = 0;
        job_state(j);
    }
    printf("[%d]%c %s &\n", j->id, j->id == sh_curjob ? '+' : ' ', j->cmd);
    return 0;
}
static int b_wait(int argc, char **argv)
{
    int i, st = 0;
    if (argc < 2) {
        for (;;) {
            int any = 0, k;
            for (k = 0; k < sh_njobs; k++) if (sh_jobs[k]->state == J_RUN) any = 1;
            if (!any) break;
            {
                int r = reap(1);
                if (r < 0 && sh_anypending) { int s; for (s = 1; s < NSIG; s++) if (sh_pending[s]) return 128 + s; }
                if (!r) break;
            }
        }
        for (i = 0; i < sh_njobs; i++) if (sh_jobs[i]->state == J_DONE) { job_free(sh_jobs[i]); i--; }
        return 0;
    }
    for (i = 1; i < argc; i++) {
        struct job *j = job_find(argv[i], 1);
        if (!j) { if (argv[i][0] == '%') sh_err("wait: %s: no such job", argv[i]); st = 127; continue; }
        while (j->state == J_RUN) {
            int r = reap(1);
            if (r < 0 && sh_anypending) { int s; for (s = 1; s < NSIG; s++) if (sh_pending[s]) return 128 + s; }
            if (!r) break;
        }
        if (argv[i][0] != '%') {
            int k;
            pid_t pid = atoi(argv[i]);
            for (k = 0; k < j->n; k++) if (j->pids[k] == pid) st = wait_status(j->st[k]);
        } else st = job_status(j);
        if (j->state == J_DONE) job_free(j);
    }
    return st;
}
static int b_kill(int argc, char **argv)
{
    int sig = SIGTERM, i = 1, st = 0;
    char b[32];
    if (i < argc && !strcmp(argv[i], "-l")) {
        if (i + 1 < argc) {
            for (i++; i < argc; i++) {
                int n = atoi(argv[i]);
                const char *nm;
                if (isdigit((unsigned char)argv[i][0])) { if (n > 128) n -= 128; nm = sig_name(n, b); if (nm) puts(nm); else { sh_err("kill: %s: invalid signal specification", argv[i]); st = 1; } }
                else { n = sig_number(argv[i]); if (n < 0) { sh_err("kill: %s: invalid signal specification", argv[i]); st = 1; } else printf("%d\n", n); }
            }
            return st;
        }
        for (i = 1; i < 32; i++) { const char *nm = sig_name(i, b); printf("%s%c", nm ? nm : "?", i % 8 && i < 31 ? ' ' : '\n'); }
        return 0;
    }
    if (i < argc && !strcmp(argv[i], "-s")) {
        if (i + 1 >= argc || (sig = sig_number(argv[i + 1])) < 0) { sh_err("kill: %s: invalid signal specification", i + 1 < argc ? argv[i + 1] : ""); return 1; }
        i += 2;
    } else if (i < argc && argv[i][0] == '-' && argv[i][1] && strcmp(argv[i], "--")) {
        const char *s = argv[i] + 1;
        if (s[0] == 'n' && !s[1] && i + 1 < argc) s = argv[++i];
        if ((sig = sig_number(s)) < 0) { sh_err("kill: %s: invalid signal specification", s); return 1; }
        i++;
    }
    if (i < argc && !strcmp(argv[i], "--")) i++;
    if (i >= argc) { sh_err("kill: usage: kill [-s sigspec | -n signum | -sigspec] pid | jobspec ... or kill -l [sigspec]"); return 2; }
    for (; i < argc; i++) {
        if (argv[i][0] == '%') {
            struct job *j = job_find(argv[i], 0);
            if (!j) { st = 1; continue; }
            if (kill(sh_opt[O_m] ? -j->pgid : j->pids[j->n - 1], sig) < 0) { sh_err("kill: (%d) - %s", (int)j->pgid, strerror(errno)); st = 1; }
            else if (sig == SIGTERM || sig == SIGHUP) { if (j->state == J_STOP) kill(sh_opt[O_m] ? -j->pgid : j->pids[0], SIGCONT); }
            continue;
        }
        {
            char *e;
            long pid = strtol(argv[i], &e, 10);
            if (!*argv[i] || *e) { sh_err("kill: %s: arguments must be process or job IDs", argv[i]); st = 1; continue; }
            if (kill((pid_t)pid, sig) < 0) { sh_err("kill: (%ld) - %s", pid, strerror(errno)); st = 1; }
        }
    }
    return st;
}

static int describe(const char *name, int how)   /* how: 'v' command -v, 'V' command -V and type */
{
    struct alias *a = alias_find(name, strlen(name));
    const struct sh_builtin *b;
    char path[PATH_MAX];
    if (a) {
        struct shbuf q = { 0 };
        sb_addq(&q, a->val);
        if (how == 'v') printf("alias %s=%s\n", name, q.s); else printf("%s is aliased to `%s'\n", name, a->val);
        free(q.s);
        return 0;
    }
    if (is_keyword(name)) { if (how == 'v') puts(name); else printf("%s is a shell keyword\n", name); return 0; }
    b = builtin_find(name);
    if (b && b->special) { if (how == 'v') puts(name); else printf("%s is a special shell builtin\n", name); return 0; }
    if (func_find(name)) { if (how == 'v') puts(name); else printf("%s is a function\n", name); return 0; }
    if (b) { if (how == 'v') puts(name); else printf("%s is a shell builtin\n", name); return 0; }
    if (strchr(name, '/')) {
        if (access(name, X_OK) == 0) { if (how == 'v') puts(name); else printf("%s is %s\n", name, name); return 0; }
    } else if (path_search(name, path, sizeof path) == 0) {
        if (how == 'v') puts(path); else printf("%s is %s\n", name, path);
        return 0;
    }
    if (how != 'v') sh_err("%s: %s: not found", how == 't' ? "type" : "command", name);
    return 1;
}
static int b_type(int argc, char **argv)
{
    int i = 1, st = 0;
    if (i < argc && !strcmp(argv[i], "--")) i++;
    for (; i < argc; i++) if (describe(argv[i], 't')) st = 1;
    return st;
}
static int b_command(int argc, char **argv)
{
    int i = 1, how = 0, std = 0;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        const char *a = argv[i] + 1;
        if (!strcmp(argv[i], "--")) { i++; break; }
        for (; *a; a++) {
            if (*a == 'v') how = 'v'; else if (*a == 'V') how = 'V'; else if (*a == 'p') std = 1;
            else { sh_err("command: -%c: invalid option", *a); return 2; }
        }
    }
    if (i >= argc) return 0;
    if (how) {
        int st = 0;
        for (; i < argc; i++) if (describe(argv[i], how)) st = 1;
        return st;
    }
    {
        struct words w = { argv + i, argc - i };
        char *savepath = NULL;
        int st;
        if (std) { const char *p = var_get("PATH"); savepath = p ? xstrdup(p) : NULL; var_set("PATH", "/usr/bin:/bin:/usr/sbin:/sbin", 0); }
        st = run_simple(&w, NULL, 0, NULL, 0, RS_NOFUNC);
        if (std) { if (savepath) var_set("PATH", savepath, 0); else var_unset("PATH"); free(savepath); }
        return st;
    }
}
static int b_getopts(int argc, char **argv)
{
    const char *opts, *name, *arg;
    char **args, c[2] = { 0, 0 }, num[16];
    int nargs, ind, silent;
    const char *o;
    const char *oi;
    if (argc < 3) { sh_err("getopts: usage: getopts optstring name [arg ...]"); return 2; }
    opts = argv[1]; name = argv[2];
    if (argc > 3) { args = argv + 3; nargs = argc - 3; } else { args = sh_pos; nargs = sh_npos; }
    oi = var_get("OPTIND");
    ind = oi ? atoi(oi) : 1;
    if (ind < 1) ind = 1;
    silent = opts[0] == ':';
    if (silent) opts++;
#define SET_IND(v) do { int p_ = sh_getopts_pos; sprintf(num, "%d", (v)); var_set("OPTIND", num, 0); sh_getopts_pos = p_; } while (0)
    if (ind > nargs) { var_set(name, "?", 0); var_unset("OPTARG"); sh_getopts_pos = 0; return 1; }
    arg = args[ind - 1];
    if (!sh_getopts_pos) {
        if (arg[0] != '-' || !arg[1]) { var_set(name, "?", 0); var_unset("OPTARG"); return 1; }
        if (!strcmp(arg, "--")) { SET_IND(ind + 1); var_set(name, "?", 0); var_unset("OPTARG"); return 1; }
        sh_getopts_pos = 1;
    }
    c[0] = arg[sh_getopts_pos++];
    o = c[0] != ':' ? strchr(opts, c[0]) : NULL;
    if (!o) {
        if (silent) { var_set("OPTARG", c, 0); }
        else { fflush(stdout); fprintf(stderr, "%s: illegal option -- %c\n", sh_arg0, c[0]); var_unset("OPTARG"); }
        var_set(name, "?", 0);
    } else if (o[1] == ':') {
        if (arg[sh_getopts_pos]) { var_set("OPTARG", arg + sh_getopts_pos, 0); sh_getopts_pos = 0; SET_IND(ind + 1); var_set(name, c, 0); return 0; }
        if (ind < nargs) { var_set("OPTARG", args[ind], 0); sh_getopts_pos = 0; SET_IND(ind + 2); var_set(name, c, 0); return 0; }
        sh_getopts_pos = 0; SET_IND(ind + 1);
        if (silent) { var_set(name, ":", 0); var_set("OPTARG", c, 0); }
        else { fflush(stdout); fprintf(stderr, "%s: option requires an argument -- %c\n", sh_arg0, c[0]); var_set(name, "?", 0); var_unset("OPTARG"); }
        return 0;
    } else { var_unset("OPTARG"); var_set(name, c, 0); }
    if (!arg[sh_getopts_pos]) { sh_getopts_pos = 0; SET_IND(ind + 1); }
#undef SET_IND
    return 0;
}
static int alias_cmp(const void *a, const void *b) { return strcmp((*(struct alias *const *)a)->name, (*(struct alias *const *)b)->name); }
static void alias_print(struct alias *a) { struct shbuf q = { 0 }; sb_addq(&q, a->val); printf("%s=%s\n", a->name, q.s); free(q.s); }
static int b_alias(int argc, char **argv)
{
    int i = 1, st = 0;
    if (i < argc && !strcmp(argv[i], "-p")) i++;
    if (i >= argc) {
        struct alias *a, **v = NULL;
        int n = 0, k;
        for (a = sh_aliases; a; a = a->next) { v = xrealloc(v, (n + 1) * sizeof *v); v[n++] = a; }
        if (n) qsort(v, n, sizeof *v, alias_cmp);
        for (k = 0; k < n; k++) alias_print(v[k]);
        free(v);
        return 0;
    }
    for (; i < argc; i++) {
        char *eq = strchr(argv[i], '=');
        struct alias *a;
        if (!eq) { a = alias_find(argv[i], strlen(argv[i])); if (a) alias_print(a); else { sh_err("alias: %s: not found", argv[i]); st = 1; } continue; }
        a = alias_find(argv[i], eq - argv[i]);
        if (!a) { a = xmalloc(sizeof *a); a->name = xstrndup(argv[i], eq - argv[i]); a->val = NULL; a->next = sh_aliases; sh_aliases = a; }
        free(a->val);
        a->val = xstrdup(eq + 1);
    }
    return st;
}
static int b_unalias(int argc, char **argv)
{
    int i = 1, st = 0;
    if (i < argc && !strcmp(argv[i], "-a")) { sh_aliases = NULL; return 0; }
    for (; i < argc; i++) {
        struct alias **p;
        for (p = &sh_aliases; *p; p = &(*p)->next) if (!strcmp((*p)->name, argv[i])) break;
        if (*p) *p = (*p)->next; else { sh_err("unalias: %s: not found", argv[i]); st = 1; }
    }
    return st;
}
static int b_local(int argc, char **argv)
{
    int i, st = 0;
    if (!sh_frame) { sh_err("local: can only be used in a function"); return 1; }
    for (i = 1; i < argc; i++) {
        char *eq = strchr(argv[i], '='), *name = eq ? xstrndup(argv[i], eq - argv[i]) : xstrdup(argv[i]);
        if (!sh_isname(name, strlen(name))) { sh_err("local: `%s': not a valid identifier", argv[i]); st = 1; free(name); continue; }
        var_local(name);
        if (eq && var_set(name, eq + 1, 0) < 0) st = 1;
        free(name);
    }
    return st;
}
static int b_hash(int argc, char **argv)
{
    int i, st = 0;
    char path[PATH_MAX];
    for (i = 1; i < argc; i++) {
        if (argv[i][0] == '-') continue;
        if (!builtin_find(argv[i]) && path_search(argv[i], path, sizeof path)) { sh_err("hash: %s: not found", argv[i]); st = 1; }
    }
    return st;
}
static int b_times(int argc, char **argv)
{
    struct tms t;
    long hz = sysconf(_SC_CLK_TCK);
    if (hz <= 0) hz = 100;
    times(&t);
#define TM(v) (int)((v) / hz / 60), (double)((v) % (hz * 60)) / hz
    printf("%dm%.3fs %dm%.3fs\n%dm%.3fs %dm%.3fs\n", TM(t.tms_utime), TM(t.tms_stime), TM(t.tms_cutime), TM(t.tms_cstime));
#undef TM
    return 0;
}
static int b_ulimit(int argc, char **argv)
{
    static const struct { int c, res, unit; const char *desc; } lim[] = {
        { 'c', RLIMIT_CORE, 512, "core file size (blocks)" }, { 'd', RLIMIT_DATA, 1024, "data seg size (kbytes)" },
        { 'f', RLIMIT_FSIZE, 512, "file size (blocks)" }, { 'l', 8, 1024, "max locked memory (kbytes)" },
        { 'm', 5, 1024, "max memory size (kbytes)" }, { 'n', RLIMIT_NOFILE, 1, "open files" },
        { 's', RLIMIT_STACK, 1024, "stack size (kbytes)" }, { 't', RLIMIT_CPU, 1, "cpu time (seconds)" },
        { 'u', 6, 1, "max user processes" }, { 'v', RLIMIT_AS, 1024, "virtual memory (kbytes)" },
    };
    int i = 1, hard = 0, soft = 0, all = 0, k, which = 5;   /* -f by default */
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        const char *a;
        for (a = argv[i] + 1; *a; a++) {
            if (*a == 'H') hard = 1;
            else if (*a == 'S') soft = 1;
            else if (*a == 'a') all = 1;
            else {
                for (k = 0; k < 10; k++) if (lim[k].c == *a) break;
                if (k == 10) { sh_err("ulimit: -%c: invalid option", *a); return 2; }
                which = k;
            }
        }
    }
    if (!hard && !soft) soft = 1;
    if (all) {
        for (k = 0; k < 10; k++) {
            struct rlimit r;
            unsigned long v;
            getrlimit(lim[k].res, &r);
            v = hard ? r.rlim_max : r.rlim_cur;
            if (v == RLIM_INFINITY) printf("%-32s(-%c) unlimited\n", lim[k].desc, lim[k].c);
            else printf("%-32s(-%c) %lu\n", lim[k].desc, lim[k].c, v / lim[k].unit);
        }
        return 0;
    }
    {
        struct rlimit r;
        getrlimit(lim[which].res, &r);
        if (i >= argc) {
            unsigned long v = hard && !soft ? r.rlim_max : r.rlim_cur;
            if (v == RLIM_INFINITY) puts("unlimited"); else printf("%lu\n", v / lim[which].unit);
            return 0;
        }
        {
            unsigned long v;
            if (!strcmp(argv[i], "unlimited")) v = RLIM_INFINITY;
            else { char *e; v = strtoul(argv[i], &e, 10); if (*e) { sh_err("ulimit: %s: invalid number", argv[i]); return 1; } v *= lim[which].unit; }
            if (hard) r.rlim_max = v;
            if (soft) r.rlim_cur = v;
            if (setrlimit(lim[which].res, &r) < 0) { sh_err("ulimit: %s", strerror(errno)); return 1; }
        }
    }
    return 0;
}

static const struct sh_builtin sh_builtins[] = {
    { ".", b_dot, 1 }, { ":", b_true, 1 }, { "[", b_test, 0 }, { "alias", b_alias, 0 }, { "bg", b_fg, 0 },
    { "break", b_break, 1 }, { "cd", b_cd, 0 }, { "command", b_command, 0 }, { "continue", b_break, 1 },
    { "echo", b_echo, 0 }, { "eval", b_eval, 1 }, { "exec", b_exec, 1 }, { "exit", b_exit, 1 }, { "export", b_export, 1 },
    { "false", b_false, 0 }, { "fg", b_fg, 0 }, { "getopts", b_getopts, 0 }, { "hash", b_hash, 0 }, { "jobs", b_jobs, 0 },
    { "kill", b_kill, 0 }, { "local", b_local, 0 }, { "printf", b_printf, 0 }, { "pwd", b_pwd, 0 }, { "read", b_read, 0 },
    { "readonly", b_export, 1 }, { "return", b_return, 1 }, { "set", b_set, 1 }, { "shift", b_shift, 1 }, { "test", b_test, 0 },
    { "times", b_times, 1 }, { "trap", b_trap, 1 }, { "true", b_true, 0 }, { "type", b_type, 0 }, { "ulimit", b_ulimit, 0 },
    { "umask", b_umask, 0 }, { "unalias", b_unalias, 0 }, { "unset", b_unset, 1 }, { "wait", b_wait, 0 },
};
static const struct sh_builtin *builtin_find(const char *name)
{
    size_t i;
    for (i = 0; i < sizeof sh_builtins / sizeof sh_builtins[0]; i++) if (!strcmp(sh_builtins[i].name, name)) return &sh_builtins[i];
    return NULL;
}

/* ---- the line editor ---- */

static char **sh_hist;
static int sh_nhist;
static void hist_add(const char *line)
{
    size_t n = strlen(line);
    const char *hf;
    while (n && line[n - 1] == '\n') n--;
    if (!n) return;
    if (sh_nhist && strlen(sh_hist[sh_nhist - 1]) == n && !strncmp(sh_hist[sh_nhist - 1], line, n)) return;
    if (sh_nhist >= 1000) { free(sh_hist[0]); memmove(sh_hist, sh_hist + 1, --sh_nhist * sizeof *sh_hist); }
    sh_hist = xrealloc(sh_hist, (sh_nhist + 1) * sizeof *sh_hist);
    sh_hist[sh_nhist++] = xstrndup(line, n);
    if ((hf = var_get("HISTFILE")) && *hf && !strchr(sh_hist[sh_nhist - 1], '\n')) {
        int fd = open(hf, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
        if (fd >= 0) { write_all(fd, line, n); write_all(fd, "\n", 1); close(fd); }
    }
}
static void hist_load(void)
{
    const char *hf = var_get("HISTFILE");
    char *t, *s, *e;
    size_t len;
    if (!hf || !*hf || !(t = read_file(hf, &len))) return;
    for (s = t; *s; s = e + 1) {
        e = strchr(s, '\n');
        if (!e) e = s + strlen(s);
        if (e > s) {
            if (sh_nhist >= 1000) { free(sh_hist[0]); memmove(sh_hist, sh_hist + 1, --sh_nhist * sizeof *sh_hist); }
            sh_hist = xrealloc(sh_hist, (sh_nhist + 1) * sizeof *sh_hist);
            sh_hist[sh_nhist++] = xstrndup(s, e - s);
        }
        if (!*e) break;
    }
    free(t);
}

/* the prompt: parameters expanded, ! the history number, and \u \h \w \W \$ as in bash */
static char *sh_prompt(const char *ps)
{
    struct shbuf b = { 0 };
    char *e, *s;
    int u = sh_opt[O_u];
    if (!ps) return xstrdup("");
    sh_opt[O_u] = 0;
    e = expand_str(ps, strlen(ps), XQ);
    sh_opt[O_u] = u;
    for (s = e; *s; s++) {
        if (*s == '!') { if (s[1] == '!') { sb_addc(&b, '!'); s++; } else { char n[16]; sprintf(n, "%d", sh_nhist + 1); sb_adds(&b, n); } continue; }
        if (*s == '\\' && s[1]) {
            char h[256], cwd[PATH_MAX];
            const char *pwd = var_get("PWD"), *home = var_get("HOME");
            s++;
            switch (*s) {
            case 'u': { struct passwd *pw = getpwuid(geteuid()); sb_adds(&b, pw ? pw->pw_name : "?"); break; }
            case 'h': case 'H': if (gethostname(h, sizeof h) == 0) { h[sizeof h - 1] = 0; if (*s == 'h') h[strcspn(h, ".")] = 0; sb_adds(&b, h); } break;
            case 'w': case 'W':
                if (!pwd) pwd = getcwd(cwd, sizeof cwd) ? cwd : "?";
                if (*s == 'W' && strcmp(pwd, "/")) { const char *sl = strrchr(pwd, '/'); if (home && !strcmp(pwd, home)) sb_addc(&b, '~'); else sb_adds(&b, sl ? sl + 1 : pwd); }
                else if (home && *home && !strncmp(pwd, home, strlen(home)) && (pwd[strlen(home)] == '/' || !pwd[strlen(home)])) { sb_addc(&b, '~'); sb_adds(&b, pwd + strlen(home)); }
                else sb_adds(&b, pwd);
                break;
            case '$': sb_addc(&b, geteuid() ? '$' : '#'); break;
            case 'n': sb_addc(&b, '\n'); break;
            case 'e': sb_addc(&b, 27); break;
            case 'a': sb_addc(&b, 7); break;
            case '[': sb_addc(&b, 1); break;   /* \[ \]: what is between takes no room */
            case ']': sb_addc(&b, 2); break;
            case '\\': sb_addc(&b, '\\'); break;
            default: sb_addc(&b, '\\'); sb_addc(&b, *s);
            }
            continue;
        }
        sb_addc(&b, *s);
    }
    free(e);
    return sb_take(&b);
}

struct editor { struct shbuf line; size_t cur; const char *prompt; int lastkey_tab; };
static void out2(const char *s, size_t n) { write_all(2, s, n); }
static size_t ed_width(const char *s, size_t n)   /* columns: escapes and \[ \] take none, UTF-8 counts once */
{
    size_t w = 0, i;
    int hidden = 0;
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == 1) { hidden = 1; continue; }
        if (c == 2) { hidden = 0; continue; }
        if (hidden) continue;
        if (c == 27) { i++; if (i < n && s[i] == '[') { while (i + 1 < n && !isalpha((unsigned char)s[i + 1])) i++; i++; } continue; }
        if ((c & 0xc0) == 0x80 || c < 32) continue;
        w++;
    }
    return w;
}
static void ed_redraw(struct editor *e)
{
    struct shbuf b = { 0 };
    const char *pl = strrchr(e->prompt, '\n');
    size_t back, i;
    pl = pl ? pl + 1 : e->prompt;
    sb_adds(&b, "\r");
    for (i = 0; pl[i]; i++) if (pl[i] != 1 && pl[i] != 2) sb_addc(&b, pl[i]);
    sb_addn(&b, e->line.s ? e->line.s : "", e->line.n);
    sb_adds(&b, "\033[K");
    back = ed_width(e->line.s ? e->line.s + e->cur : "", e->line.n - e->cur);
    if (back) { char m[32]; sprintf(m, "\033[%zuD", back); sb_adds(&b, m); }
    out2(b.s, b.n);
    free(b.s);
}
static size_t ed_prev(struct editor *e, size_t i) { if (!i) return 0; i--; while (i && ((unsigned char)e->line.s[i] & 0xc0) == 0x80) i--; return i; }
static size_t ed_next(struct editor *e, size_t i) { if (i >= e->line.n) return i; i++; while (i < e->line.n && ((unsigned char)e->line.s[i] & 0xc0) == 0x80) i++; return i; }
static void ed_delete(struct editor *e, size_t a, size_t b)
{
    memmove(e->line.s + a, e->line.s + b, e->line.n - b + 1);
    e->line.n -= b - a;
    if (e->cur > b) e->cur -= b - a; else if (e->cur > a) e->cur = a;
}
static void ed_insert(struct editor *e, const char *s, size_t n)
{
    sb_grow(&e->line, n);
    memmove(e->line.s + e->cur + n, e->line.s + e->cur, e->line.n - e->cur + 1);
    memcpy(e->line.s + e->cur, s, n);
    e->line.n += n; e->cur += n;
}
static void ed_set(struct editor *e, const char *s)
{
    e->line.n = 0;
    sb_adds(&e->line, s);
    e->cur = e->line.n;
}

/* Tab: complete the word before the cursor: a command for the first word, a file name otherwise */
static int str_cmp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static void ed_complete(struct editor *e)
{
    size_t ws = e->cur, i, plen;
    char *word, *dir, *base;
    const char *slash;
    struct words m = { 0 };
    int first;
    while (ws && !strchr(" \t;|&<>(", e->line.s[ws - 1])) ws--;
    for (i = ws; i && (e->line.s[i - 1] == ' ' || e->line.s[i - 1] == '\t'); i--) ;
    first = !i || strchr(";|&(", e->line.s[i - 1]);
    word = xstrndup(e->line.s + ws, e->cur - ws);
    slash = strrchr(word, '/');
    if (first && !slash) {
        const char *path = var_get("PATH"), *p, *q;
        struct func *f;
        size_t k;
        base = word; plen = strlen(base);
        for (k = 0; k < sizeof sh_builtins / sizeof sh_builtins[0]; k++) if (!strncmp(sh_builtins[k].name, base, plen)) words_add(&m, xstrdup(sh_builtins[k].name));
        for (f = sh_funcs; f; f = f->next) if (!strncmp(f->name, base, plen)) words_add(&m, xstrdup(f->name));
        if (path) for (p = path;; p = q + 1) {
            DIR *d;
            struct dirent *de;
            char dn[PATH_MAX];
            q = strchr(p, ':'); if (!q) q = p + strlen(p);
            snprintf(dn, sizeof dn, "%.*s", (int)(q - p), p);
            if ((d = opendir(*dn ? dn : "."))) {
                while ((de = readdir(d))) if (de->d_name[0] != '.' && !strncmp(de->d_name, base, plen)) words_add(&m, xstrdup(de->d_name));
                closedir(d);
            }
            if (!*q) break;
        }
        dir = xstrdup("");
    } else {
        DIR *d;
        struct dirent *de;
        char dn[PATH_MAX];
        dir = slash ? xstrndup(word, slash - word + 1) : xstrdup("");
        base = slash ? (char *)slash + 1 : word;
        plen = strlen(base);
        if (dir[0] == '~' && (dir[1] == '/' || !dir[1]) && var_get("HOME")) snprintf(dn, sizeof dn, "%s%s", var_get("HOME"), dir + 1);
        else snprintf(dn, sizeof dn, "%s", *dir ? dir : ".");
        if ((d = opendir(dn))) {
            while ((de = readdir(d))) {
                if (de->d_name[0] == '.' && base[0] != '.') continue;
                if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
                if (!strncmp(de->d_name, base, plen)) {
                    char full[PATH_MAX * 2];
                    struct stat st;
                    snprintf(full, sizeof full, "%s/%s", dn, de->d_name);
                    if (stat(full, &st) == 0 && S_ISDIR(st.st_mode)) { char *n = xmalloc(strlen(de->d_name) + 2); sprintf(n, "%s/", de->d_name); words_add(&m, n); }
                    else words_add(&m, xstrdup(de->d_name));
                }
            }
            closedir(d);
        }
    }
    if (m.n) {
        size_t common;
        int k, uniq = 0;
        qsort(m.v, m.n, sizeof *m.v, str_cmp);
        for (k = 0; k < m.n; k++) if (!k || strcmp(m.v[k], m.v[k - 1])) m.v[uniq++] = m.v[k];
        m.n = uniq;
        common = strlen(m.v[0]);
        for (k = 1; k < m.n; k++) { size_t c = 0; while (c < common && m.v[k][c] == m.v[0][c]) c++; common = c; }
        if (common > plen) {
            ed_insert(e, m.v[0] + plen, common - plen);
            if (m.n == 1 && m.v[0][common - 1] != '/') ed_insert(e, " ", 1);
        } else if (m.n == 1) {
            if (m.v[0][common - 1] != '/') ed_insert(e, " ", 1);
        } else if (e->lastkey_tab) {
            struct shbuf b = { 0 };
            sb_adds(&b, "\r\n");
            for (k = 0; k < m.n && k < 200; k++) { sb_adds(&b, m.v[k]); sb_adds(&b, k + 1 < m.n ? "  " : ""); }
            if (m.n > 200) sb_adds(&b, " ...");
            sb_adds(&b, "\r\n");
            out2(b.s, b.n);
            free(b.s);
            out2(e->prompt, strlen(e->prompt));
        } else out2("\a", 1);
    } else out2("\a", 1);
    for (int k = 0; k < m.n; k++) free(m.v[k]);
    free(m.v); free(word); free(dir);
}

/* one line from the terminal into out, with its newline. -1 at the end of input */
static int ed_read(const char *prompt, struct shbuf *out)
{
    struct termios old, raw;
    struct editor e;
    int hi = sh_nhist, rc = 0;
    char *saved = NULL;
    if (tcgetattr(0, &old) < 0) {
        /* not a terminal after all: plain reading */
        char c;
        out2(prompt, strlen(prompt));
        for (;;) { ssize_t r = read(0, &c, 1); if (r < 0 && errno == EINTR) continue; if (r <= 0) return out->n ? 0 : -1; sb_addc(out, c); if (c == '\n') return 0; }
    }
    raw = old;
    raw.c_lflag &= ~(ICANON | ECHO | ISIG | IEXTEN);
    raw.c_iflag &= ~(IXON | ICRNL);
    raw.c_cc[VMIN] = 1; raw.c_cc[VTIME] = 0;
    tcsetattr(0, TCSADRAIN, &raw);
    memset(&e, 0, sizeof e);
    sb_str(&e.line);
    e.prompt = prompt;
    {
        struct shbuf p = { 0 };
        const char *s;
        for (s = prompt; *s; s++) if (*s != 1 && *s != 2) sb_addc(&p, *s);
        out2(sb_str(&p), p.n);
        free(p.s);
    }
    for (;;) {
        unsigned char c;
        ssize_t r = read(0, &c, 1);
        int tab = 0;
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) { rc = e.line.n ? 0 : -1; if (!e.line.n) break; c = '\n'; }
        if (c == '\r' || c == '\n') { out2("\r\n", 2); break; }
        if (c == 3) { out2("^C\r\n", 4); e.line.n = 0; rc = -2; break; }
        if (c == 4) {
            if (!e.line.n) { rc = -1; break; }
            if (e.cur < e.line.n) ed_delete(&e, e.cur, ed_next(&e, e.cur));
        } else if (c == 127 || c == 8) { if (e.cur) ed_delete(&e, ed_prev(&e, e.cur), e.cur); }
        else if (c == 1) e.cur = 0;
        else if (c == 5) e.cur = e.line.n;
        else if (c == 2) e.cur = ed_prev(&e, e.cur);
        else if (c == 6) e.cur = ed_next(&e, e.cur);
        else if (c == 11) { e.line.n = e.cur; e.line.s[e.cur] = 0; }
        else if (c == 21) ed_delete(&e, 0, e.cur);
        else if (c == 23) { size_t a = e.cur; while (a && e.line.s[a - 1] == ' ') a--; while (a && e.line.s[a - 1] != ' ') a--; ed_delete(&e, a, e.cur); }
        else if (c == 12) { out2("\033[H\033[2J", 7); out2(prompt, strlen(prompt)); }
        else if (c == 9) { ed_complete(&e); tab = 1; }
        else if (c == 16 || c == 14) goto hist;
        else if (c == 27) {
            unsigned char s[4];
            if (read(0, s, 1) != 1) continue;
            if (s[0] != '[' && s[0] != 'O') {
                if (s[0] == 'b' || s[0] == 'f') {   /* Alt+b, Alt+f: a word back, forward */
                    if (s[0] == 'b') { while (e.cur && e.line.s[e.cur - 1] == ' ') e.cur--; while (e.cur && e.line.s[e.cur - 1] != ' ') e.cur--; }
                    else { while (e.cur < e.line.n && e.line.s[e.cur] == ' ') e.cur++; while (e.cur < e.line.n && e.line.s[e.cur] != ' ') e.cur++; }
                }
                ed_redraw(&e);
                continue;
            }
            if (read(0, s + 1, 1) != 1) continue;
            if (isdigit(s[1])) {
                if (read(0, s + 2, 1) != 1) continue;
                if (s[2] == '~') {
                    if (s[1] == '3' && e.cur < e.line.n) ed_delete(&e, e.cur, ed_next(&e, e.cur));
                    else if (s[1] == '1' || s[1] == '7') e.cur = 0;
                    else if (s[1] == '4' || s[1] == '8') e.cur = e.line.n;
                } else if (s[2] == ';') { unsigned char t[2]; if (read(0, t, 2) != 2) continue; }
            } else switch (s[1]) {
                case 'A': c = 16; goto hist;
                case 'B': c = 14; goto hist;
                case 'C': e.cur = ed_next(&e, e.cur); break;
                case 'D': e.cur = ed_prev(&e, e.cur); break;
                case 'H': e.cur = 0; break;
                case 'F': e.cur = e.line.n; break;
            }
        } else if (c >= 32 || c >= 0x80) { char ch = (char)c; ed_insert(&e, &ch, 1); }
        e.lastkey_tab = tab;
        ed_redraw(&e);
        continue;
    hist:
        if (c == 16 && hi > 0) {
            if (hi == sh_nhist) { free(saved); saved = xstrndup(e.line.s, e.line.n); }
            ed_set(&e, sh_hist[--hi]);
        } else if (c == 14 && hi < sh_nhist) {
            hi++;
            ed_set(&e, hi == sh_nhist ? (saved ? saved : "") : sh_hist[hi]);
        }
        e.lastkey_tab = 0;
        ed_redraw(&e);
    }
    tcsetattr(0, TCSADRAIN, &old);
    free(saved);
    if (rc == 0) { sb_addn(out, e.line.s, e.line.n); sb_addc(out, '\n'); }
    free(e.line.s);
    return rc;
}

/* ---- the shell's main loop: commands from a terminal or a pipe, one line at a time ---- */

static jmp_buf sh_top;
static int sh_top_set;

static __attribute__((noreturn)) void sh_exit(int st)
{
    static int exiting;
    if (!exiting && sh_trap[0]) {
        char *t = sh_trap[0];
        exiting = 1;
        sh_trap[0] = NULL;
        sh_status = st;
        sh_skip = 0;
        sh_eval(t, strlen(t));
    }
    exiting = 1;
    if (sh_opt[O_m] && sh_ttyfd >= 0 && !sh_inchild) tcsetattr(sh_ttyfd, TCSADRAIN, &sh_tmodes);
    fflush(stdout); fflush(stderr);
    exit(st & 255);
}
static __attribute__((noreturn)) void sh_abort(int st)
{
    sh_status = st;
    if (sh_interactive && sh_top_set && !sh_inchild) longjmp(sh_top, 1);
    sh_exit(st);
}

static int src_line(int fd, int inter, const char *ps, struct shbuf *out)
{
    if (inter) {
        char *p = sh_prompt(ps);
        int r = ed_read(p, out);
        free(p);
        return r;
    }
    for (;;) {   /* a byte at a time, so the commands that read stdin get the rest */
        char c;
        ssize_t r = read(fd, &c, 1);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return out->n ? 0 : -1;
        sb_addc(out, c);
        if (c == '\n') return 0;
    }
}

static void sh_loop(int fd)
{
    struct shbuf acc = { 0 };
    int eofs = 0;
    for (;;) {
        struct lex lx;
        struct node *nd = NULL;
        struct arena *ar = NULL;
        int r, eof = 0, srceof = 0;
        if (sh_interactive) {
            if (setjmp(sh_top)) {
                /* back from an error: put the descriptors, the functions and the loops back */
                while (sh_rsaves) redir_pop();
                while (sh_frame) frame_pop();
                sh_funcdepth = sh_loopdepth = sh_dotdepth = sh_noerrexit = sh_intrap = 0;
                sh_skip = 0;
                inproc_jmp = NULL;
                acc.n = 0;
                if (sh_ttyfd >= 0) { tcsetpgrp(sh_ttyfd, sh_pgid); tcsetattr(sh_ttyfd, TCSADRAIN, &sh_tmodes); }
            }
            sh_top_set = 1;
            jobs_notify();
        }
        if (!acc.n) {
            r = src_line(fd, sh_interactive, var_get("PS1"), &acc);
            if (r == -2) { sh_status = 130; continue; }
            if (r < 0) {
                if (sh_interactive && sh_ignoreeof && ++eofs < 10) { fputs("Use \"exit\" to leave the shell.\n", stderr); continue; }
                if (sh_interactive) fputs("exit\n", stderr);
                break;
            }
            if (sh_opt[O_v]) { write_all(2, acc.s, acc.n); }
        }
        for (;;) {
            memset(&lx, 0, sizeof lx);
            lx.buf = xstrndup(acc.s, acc.n); lx.len = acc.n; lx.line = sh_lineno ? sh_lineno : 1;
            arena_free(ar);
            ar = sh_arena = arena_new();
            r = shp_complete(&lx, &nd, &eof);
            sh_arena = NULL;
            if (r == 0 && !(eof && !srceof)) break;
            if (r < 0) break;
            if (srceof) { if (r == 1 && !lx.err[0]) r = 0; break; }
            {
                struct shbuf more = { 0 };
                int rr = src_line(fd, sh_interactive, var_get("PS2"), &more);
                if (rr == -2) { r = -3; free(more.s); break; }
                if (rr < 0) srceof = 1;
                else { sb_addn(&acc, more.s, more.n); if (sh_opt[O_v]) write_all(2, more.s, more.n); }
                free(more.s);
                free(lx.buf);
            }
        }
        if (r == -3) { arena_free(ar); acc.n = 0; sh_status = 130; continue; }
        if (r) {
            if (r == 1 && !lx.err[0]) snprintf(lx.err, sizeof lx.err, "syntax error: unexpected end of file");
            sh_syntax(&lx);
            arena_free(ar);
            sh_status = 2;
            acc.n = 0;
            if (!sh_interactive) sh_exit(2);
            if (srceof) break;
            continue;
        }
        if (sh_interactive) { char *t = xstrndup(lx.buf, lx.pos); hist_add(t); free(t); }
        {
            size_t used = lx.pos;
            char *rest = xstrndup(lx.buf + used, lx.len - used);
            char *text = xstrndup(lx.buf, used);
            size_t e = strlen(text);
            while (e && (text[e - 1] == '\n' || text[e - 1] == ' ')) text[--e] = 0;
            sh_lineno = lx.line;
            acc.n = 0;
            sb_adds(&acc, rest);
            free(rest);
            if (nd && !sh_opt[O_n]) {
                sh_curtext = text;
                eofs = 0;
                run(nd, 0);
                sh_curtext = NULL;
                sh_skip = 0;
            }
            free(text);
        }
        arena_free(ar);
        free(lx.buf);
        if (srceof && !acc.n) break;
    }
    free(acc.s);
}

static int t_sh(int argc, char **argv)
{
    int i = 1, force_s = 0, force_i = 0, k;
    const char *cmd = NULL, *script = NULL;
    char **ep;
    if (argc == 2 && !strcmp(argv[1], "--help")) {
        puts("Usage: sh [-abCefhimnuvx] [-o option] [-c command [name [arg]...] | -s [arg]... | file [arg]...]\n"
             "A POSIX shell. -c runs command, -s reads standard input, -i is interactive, -l a login shell.");
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--version")) { puts("sh (rifle) " VERSION); return 0; }
    if (argv[0][0] == '-' || sh_login) sh_login = 1;
    for (; i < argc && (argv[i][0] == '-' || argv[i][0] == '+') && argv[i][1]; i++) {
        const char *a = argv[i];
        int on = a[0] == '-';
        if (!strcmp(a, "--")) { i++; break; }
        if (!strcmp(a, "--login")) { sh_login = 1; continue; }
        if (!strcmp(a, "--posix") || !strcmp(a, "--norc") || !strcmp(a, "--noprofile")) continue;
        for (k = 1; a[k]; k++) {
            if (a[k] == 'c') cmd = "";
            else if (a[k] == 's') force_s = 1;
            else if (a[k] == 'i') force_i = on;
            else if (a[k] == 'l') sh_login = 1;
            else if (a[k] == 'o') {
                if (i + 1 >= argc) { sh_err("-o: option requires an argument"); return 2; }
                if (set_option(argv[++i], on) < 0) { sh_err("%s: invalid option name", argv[i]); return 2; }
            } else if (set_letter(a[k], on) < 0) { sh_err("%c%c: invalid option", a[0], a[k]); return 2; }
        }
    }
    if (cmd) {
        if (i >= argc) { sh_err("-c: option requires an argument"); return 2; }
        cmd = argv[i++];
        if (i < argc) sh_arg0 = argv[i++];
    } else if (!force_s && i < argc) {
        script = argv[i++];
        sh_arg0 = (char *)script;
    } else if (argv[0][0] == '-') sh_arg0 = argv[0];
    set_positional(argv + i, argc - i);

    /* the environment, and the variables a shell always has */
    for (ep = environ; ep && *ep; ep++) {
        char *eq = strchr(*ep, '=');
        if (eq && sh_isname(*ep, eq - *ep)) {
            struct var *v = var_make(*ep, eq - *ep);
            free(v->val); v->val = xstrdup(eq + 1); v->flags |= V_EXPORT;
        }
    }
    var_set("IFS", " \t\n", 0);
    if (!var_get("PS1")) var_set("PS1", geteuid() ? "$ " : "# ", 0);
    if (!var_get("PS2")) var_set("PS2", "> ", 0);
    if (!var_get("PS4")) var_set("PS4", "+ ", 0);
    var_set("OPTIND", "1", 0);
    sprintf(sh_numbuf, "%d", (int)getppid());
    var_set("PPID", sh_numbuf, 0);
    {
        const char *pwd = var_get("PWD");
        char cwd[PATH_MAX];
        struct stat a, b;
        if (!(pwd && pwd[0] == '/' && stat(pwd, &a) == 0 && stat(".", &b) == 0 && a.st_ino == b.st_ino && a.st_dev == b.st_dev))
            if (getcwd(cwd, sizeof cwd)) var_set("PWD", cwd, V_EXPORT);
    }
    sh_rootpid = getpid();
    {
        ssize_t n = selfexe(sh_selfpath, sizeof sh_selfpath);
        if (n > 0) { sh_selfpath[n] = 0; if (stat(sh_selfpath, &sh_self) < 0) memset(&sh_self, 0, sizeof sh_self); }
        else snprintf(sh_selfpath, sizeof sh_selfpath, "/bin/sh");
    }
    {
        int s;
        for (s = 1; s < NSIG; s++) {
            struct sigaction old;
            if (sigaction(s, NULL, &old) == 0 && old.sa_handler == SIG_IGN) sh_ign_entry[s] = 1;
        }
    }
    sh_interactive = force_i || (!cmd && !script && isatty(0) && isatty(2));
    sh_opt[O_i] = sh_interactive;
    if (sh_interactive) {
        sh_opt[O_m] = 1;
        sh_ign_entry[SIGINT] = sh_ign_entry[SIGQUIT] = sh_ign_entry[SIGTERM] = 0;
        sh_ttyfd = fcntl(2, F_DUPFD_CLOEXEC, 10);
        if (sh_ttyfd >= 0 && isatty(sh_ttyfd)) {
            pid_t pg;
            while ((pg = tcgetpgrp(sh_ttyfd)) >= 0 && pg != getpgrp()) kill(-getpgrp(), SIGTTIN);
            signal(SIGTTOU, SIG_IGN); signal(SIGTTIN, SIG_IGN); signal(SIGTSTP, SIG_IGN);
            setpgid(0, 0);
            sh_pgid = getpid();
            tcsetpgrp(sh_ttyfd, sh_pgid);
            tcgetattr(sh_ttyfd, &sh_tmodes);
        } else { sh_opt[O_m] = 0; if (sh_ttyfd >= 0) close(sh_ttyfd); sh_ttyfd = -1; }
        signal(SIGQUIT, SIG_IGN);
        signal(SIGTERM, SIG_IGN);
        sig_set(SIGINT, sh_onsig);
        sh_name = "sh";
    } else sh_name = cmd ? "sh" : script ? script : "sh";
    if (sh_login) {
        size_t len;
        char *t;
        const char *home = var_get("HOME");
        if ((t = read_file("/etc/profile", &len))) { sh_dotdepth++; sh_eval(t, len); sh_dotdepth--; sh_skip = 0; free(t); }
        if (home) {
            char p[PATH_MAX];
            snprintf(p, sizeof p, "%s/.profile", home);
            if ((t = read_file(p, &len))) { sh_dotdepth++; sh_eval(t, len); sh_dotdepth--; sh_skip = 0; free(t); }
        }
    }
    if (sh_interactive) {
        const char *env = var_get("ENV");
        if (env && *env) {
            char *f = expand_str(env, strlen(env), XQ), *t;
            size_t len;
            if ((t = read_file(f, &len))) { sh_dotdepth++; sh_eval(t, len); sh_dotdepth--; sh_skip = 0; free(t); }
            free(f);
        }
        hist_load();
    }
    if (cmd) sh_eval(cmd, strlen(cmd));
    else if (script) {
        size_t len;
        char *t = read_file(script, &len);
        if (!t) { sh_err("%s: %s", script, strerror(errno)); return errno == ENOENT ? 127 : 126; }
        sh_name = script;
        sh_eval(t, len);
    } else sh_loop(0);
    sh_exit(sh_status);
}


/* ---- Noel's own system calls: faraday, foobar, why ---- */
#define FOOBAR_PASS "/etc/chamesle/foobar"

#ifdef __FreeBSD__
static long noel_setint(const char *name, int v)
{
    return sys6(SYS___sysctlbyname, (long)name, strlen(name), 0, 0, (long)&v, sizeof v);
}
#endif

static int t_faraday(int argc, char **argv)
{
#ifdef __FreeBSD__
    static const char *const modes[] = { "off", "on", "status" };
    long r;
    int m;

    if (argc != 2) die(2, "usage: faraday on|off|status");
    for (m = 0; m < 3 && strcmp(argv[1], modes[m]); m++)
        ;
    if (m == 3) die(2, "'%s': not on, off or status", argv[1]);
    if ((r = sys1(SYS_chamesle_faraday, m)) < 0) { errno = -r; perr("%s", argv[1]); return 1; }
    printf("faraday %s\n", r ? "on" : "off");
    return 0;
#else
    (void)argc; (void)argv;
    die(1, "needs the Noel kernel");
#endif
}

static int t_why(int argc, char **argv)
{
#ifdef __FreeBSD__
    char buf[1024];
    long n;
    int i, fd, bad = 0;

    if (argc < 2) die(2, "usage: why FILE...");
    for (i = 1; i < argc; i++) {
        if ((fd = open(argv[i], O_RDONLY | O_NONBLOCK)) < 0) { perr("%s", argv[i]); bad = 1; continue; }
        n = sys3(SYS_chamesle_origin, fd, buf, sizeof buf);
        close(fd);
        if (n < 0) { errno = -n; perr("%s", argv[i]); bad = 1; continue; }
        if (argc > 2) printf("%s:\n", argv[i]);
        fputs(buf, stdout);
        if (!strstr(buf, "lineage=")) puts("lineage=unknown (made before Noel recorded it)");
    }
    return bad;
#else
    (void)argc; (void)argv;
    die(1, "needs the Noel kernel");
#endif
}

/* One line from stdin, without the echo if it is a terminal. */
static void foobar_read(const char *prompt, char *buf, size_t n, int hide)
{
    struct termios t, old;
    size_t len = 0;
    char c;
    int tty = hide && tcgetattr(0, &old) == 0;

    fputs(prompt, stderr);
    if (tty) { t = old; t.c_lflag &= ~ECHO; tcsetattr(0, TCSANOW, &t); }
    while (read(0, &c, 1) == 1 && c != '\n')
        if (len + 1 < n) buf[len++] = c;
    buf[len] = 0;
    if (tty) { tcsetattr(0, TCSANOW, &old); fputc('\n', stderr); }
}

static void foobar_hash(const char *salt, const char *pass, char *hex)
{
    unsigned char d[32];
    struct hash h;
    int i;

    hash_init(&h, A_SHA256);
    hash_add(&h, salt, strlen(salt));
    hash_add(&h, pass, strlen(pass));
    hash_end(&h, d);
    for (i = 0; i < 32; i++) sprintf(hex + 2 * i, "%02x", d[i]);
}

static int foobar_set(void)
{
    unsigned char r[16];
    char salt[33], hex[65], a[256], b[256], line[128];
    int i, fd;

    foobar_read("new foobar password: ", a, sizeof a, 1);
    foobar_read("again: ", b, sizeof b, 1);
    if (!*a || strcmp(a, b)) die(1, "the passwords are empty or not the same");
    if (getrandom(r, sizeof r, 0) != (ssize_t)sizeof r) die(1, "no random numbers");
    for (i = 0; i < 16; i++) sprintf(salt + 2 * i, "%02x", r[i]);
    foobar_hash(salt, a, hex);
    memset(a, 0, sizeof a);
    memset(b, 0, sizeof b);
    mkdir("/etc/chamesle", 0755);
    if ((fd = open(FOOBAR_PASS, O_WRONLY | O_CREAT | O_TRUNC, 0600)) < 0) { perr("%s", FOOBAR_PASS); return 1; }
    snprintf(line, sizeof line, "%s %s\n", salt, hex);
    if (write(fd, line, strlen(line)) != (ssize_t)strlen(line)) { perr("%s", FOOBAR_PASS); close(fd); return 1; }
    close(fd);
    return 0;
}

/*
 * Emergency wipe: three questions, the password, then the kernel arms and
 * wipes. --dry-run sets kern.chamesle.foobar_dryrun first: nothing is touched.
 */
static int t_foobar(int argc, char **argv)
{
    static const char *const ask[] = {
        "foobar wipes every disk and powers off at once. go on? [y/N] ",
        "nothing on any disk survives, not even the system. sure? [y/N] ",
        "last chance. wipe everything now? [y/N] ",
    };
    char line[256], salt[64], want[65], hex[65], ans[16];
    int i, dry = 0;

    if (argc == 2 && !strcmp(argv[1], "--set")) return foobar_set();
    if (argc == 2 && !strcmp(argv[1], "--dry-run")) dry = 1;
    else if (argc != 1) die(2, "usage: foobar [--dry-run | --set]");
#ifndef __FreeBSD__
    (void)ask; (void)line; (void)salt; (void)want; (void)hex; (void)ans; (void)i; (void)dry;
    die(1, "needs the Noel kernel");
#else
    long n;
    unsigned diff = 0;
    int fd;

    if (geteuid() != 0) die(1, "only root can do that");
    if ((fd = open(FOOBAR_PASS, O_RDONLY)) < 0) die(1, "no password: run foobar --set first");
    n = read(fd, line, sizeof line - 1);
    close(fd);
    if (n <= 0 || (line[n] = 0, sscanf(line, "%63s %64s", salt, want)) != 2 || strlen(want) != 64)
        die(1, "%s is not 'salt hash'", FOOBAR_PASS);

    for (i = 0; i < 3; i++) {
        foobar_read(ask[i], ans, sizeof ans, 0);
        if (strcmp(ans, "y") && strcmp(ans, "Y")) { fputs("foobar: not done\n", stderr); return 1; }
    }
    foobar_read("password: ", line, sizeof line, 1);
    foobar_hash(salt, line, hex);
    memset(line, 0, sizeof line);
    for (i = 0; i < 64; i++) diff |= (unsigned char)(hex[i] ^ want[i]);
    if (diff) { fputs("foobar: wrong password, not done\n", stderr); return 1; }

    if (dry && noel_setint("kern.chamesle.foobar_dryrun", 1) < 0) die(1, "cannot set foobar_dryrun");
    if (noel_setint("kern.chamesle.foobar_armed", 1) < 0) die(1, "cannot arm the kernel");
    n = sys1(SYS_chamesle_foobar, 0x666f6f62);     /* "foob"; a real run never returns */
    if (n < 0) { errno = -n; perr("chamesle_foobar"); return 1; }
    puts("foobar: dry run, nothing wiped (the kernel log lists the disks)");
    return 0;
#endif
}

static const struct applet applets[] = {
    { "[", t_test, "EXPRESSION ]", "Check file types and compare values." },
    { "arch", t_uname, "[OPTION]...", "Print the machine hardware name." },
    { "base32", t_base, "[OPTION]... [FILE]", "Base32 encode or decode FILE." },
    { "basenc", t_basenc, "[OPTION]... [FILE]", "Encode or decode FILE with one of several encodings." },
    { "base64", t_base, "[OPTION]... [FILE]", "Base64 encode or decode FILE." },
    { "basename", t_basename, "NAME [SUFFIX] | OPTION... NAME...", "Print NAME without any leading directory components, and SUFFIX if it ends the name." },
    { "cal", t_cal, "[[MONTH] YEAR]", "Print a calendar for the month." },
    { "cat", t_cat, "[OPTION]... [FILE]...", "Concatenate FILE(s) to standard output." },
    { "chcon", t_chcon, "[OPTION]... CONTEXT FILE...", "Change the SELinux security context of each FILE to CONTEXT." },
    { "chgrp", t_chown, "[OPTION]... GROUP FILE...", "Change the group of each FILE to GROUP." },
    { "chmod", t_chmod, "[OPTION]... MODE[,MODE]... FILE...", "Change the mode of each FILE to MODE." },
    { "chown", t_chown, "[OPTION]... [OWNER][:[GROUP]] FILE...", "Change the owner and/or group of each FILE." },
    { "chroot", t_chroot, "[OPTION] NEWROOT [COMMAND [ARG]...]", "Run COMMAND with root directory set to NEWROOT." },
    { "chvt", t_chvt, "N", "Switch to virtual terminal N." },
    { "cksum", t_cksum, "[OPTION]... [FILE]...", "Print CRC checksum and byte counts of each FILE." },
    { "cttyhack", t_cttyhack, "PROGRAM [ARG]...", "Give PROGRAM a controlling terminal, then run it." },
    { "clear", t_clear, "", "Clear the terminal screen." },
    { "comm", t_comm, "[OPTION]... FILE1 FILE2", "Compare sorted files FILE1 and FILE2 line by line." },
    { "cp", t_cp, "[OPTION]... SOURCE... DEST", "Copy SOURCE to DEST, or several SOURCEs to a DIRECTORY." },
    { "cut", t_cut, "OPTION... [FILE]...", "Print selected parts of lines from each FILE." },
    { "date", t_date, "[OPTION]... [+FORMAT]", "Print the system date and time." },
    { "dd", t_dd, "[OPERAND]...", "Copy a file, converting and formatting according to the operands." },
    { "deallocvt", t_deallocvt, "[N]...", "Free unused virtual terminals, or the given ones." },
    { "df", t_df, "[OPTION]... [FILE]...", "Show information about the file system on which each FILE resides." },
    { "doas", t_doas, "[-Lns] [-C config] [-u user] command [arg]...", "Run a command as another user; installed setuid root as a copy named doas." },
    { "make", t_make, "[OPTION]... [TARGET]...", "Make targets from the rules of a makefile, as GNU make does." },
    { "gmake", t_make, "[OPTION]... [TARGET]...", "Make targets from the rules of a makefile, as GNU make does." },
    { "sh", t_sh, "[-abCefhimnuvx] [-o option] [-c command | -s | file] [arg]...", "A POSIX shell; not installed as sh by --install." },
    { "shred", t_shred, "[OPTION]... FILE...", "Overwrite a file repeatedly to hide its contents, and optionally delete it." },
    { "csplit", t_csplit, "[OPTION]... FILE PATTERN...", "Split FILE into context-determined pieces." },
    { "numfmt", t_numfmt, "[OPTION]... [NUMBER]...", "Reformat numbers, scaling them to or from SI and IEC units." },
    { "dircolors", t_dircolors, "[OPTION]... [FILE]", "Output commands to set the LS_COLORS environment variable." },
    { "stty", t_stty, "[-F DEVICE] [--file=DEVICE] [SETTING]...", "Print or change terminal characteristics." },
    { "pr", t_pr, "[OPTION]... [FILE]...", "Paginate or columnate FILE(s) for printing." },
    { "fmt", t_fmt, "[-WIDTH] [OPTION]... [FILE]...", "Reformat each paragraph in the FILE(s), writing to standard output." },
    { "cmp", t_cmp, "[OPTION]... FILE1 [FILE2 [SKIP1 [SKIP2]]]", "Compare two files byte by byte." },
    { "diff", t_diff, "[OPTION]... FILES", "Compare FILES line by line." },
    { "dir", t_dir, "[OPTION]... [FILE]...", "List directory contents in columns, with C-style escapes." },
    { "dirname", t_dirname, "[OPTION] NAME...", "Print NAME with its last component removed." },
    { "dos2unix", t_dos2unix, "[-ud] [FILE]...", "Convert CRLF line endings to LF." },
    { "du", t_du, "[OPTION]... [FILE]...", "Summarize device usage of the set of FILEs, recursively for directories." },
    { "echo", t_echo, "[-neE] [STRING]...", "Print the STRINGs, separated by spaces." },
    { "eject", t_eject, "[DEVICE]", "Eject removable media." },
    { "egrep", t_grep, "[OPTION]... PATTERNS [FILE]...", "Search for PATTERNS in each FILE." },
    { "env", t_env, "[OPTION]... [-] [NAME=VALUE]... [COMMAND [ARG]...]", "Run COMMAND in a changed environment, or print the environment." },
    { "expand", t_expand, "[OPTION]... [FILE]...", "Convert tabs in each FILE to spaces." },
    { "expr", t_expr, "EXPRESSION", "Print the value of EXPRESSION to standard output." },
    { "factor", t_factor, "[NUMBER]...", "Print the prime factors of each NUMBER." },
    { "false", t_true, "", "Do nothing, unsuccessfully." },
    { "faraday", t_faraday, "on|off|status", "Turn every network interface off and refuse new USB devices (Noel)." },
    { "fgrep", t_grep, "[OPTION]... PATTERNS [FILE]...", "Search for PATTERNS in each FILE." },
    { "find", t_find, "[-H] [-L] [-P] [PATH...] [EXPRESSION]", "Search for files in a directory hierarchy." },
    { "flock", t_flock, "[-sxun] FILE|FD [COMMAND...]", "Hold a lock on FILE while COMMAND runs." },
    { "fold", t_fold, "[OPTION]... [FILE]...", "Wrap each input line to fit in a given width." },
    { "foobar", t_foobar, "[--dry-run | --set]", "Wipe every disk and power off, after three questions and a password (Noel)." },
    { "free", t_free, "[-hkmgt]", "Show how much memory and swap is used and free." },
    { "grep", t_grep, "[OPTION]... PATTERNS [FILE]...", "Search for PATTERNS in each FILE." },
    { "groups", t_id, "[OPTION]... [USERNAME]...", "Print the groups a user is in." },
    { "hd", t_hexdump, "[FILE]", "Dump FILE as hex and ASCII (like hexdump -C)." },
    { "head", t_head, "[OPTION]... [FILE]...", "Print the first 10 lines of each FILE." },
    { "hexdump", t_hexdump, "[-C] [-n LEN] [-s SKIP] [FILE]", "Dump FILE in hexadecimal." },
    { "hostid", t_hostid, "", "Print the numeric identifier of this machine." },
    { "hostname", t_hostname, "[NAME]", "Print the name of this machine, or set it to NAME." },
    { "net", t_net, "[IF [up|down|ADDR/N|del ADDR]] | route GW|- | dhcp [dry] IF | wlan DEV | scan IF | join IF SSID | test", "Show or set interfaces, addresses and the default route; dhcp; scan and join wpa2 networks." },
    { "id", t_id, "[OPTION]... [USER]", "Print user and group information for the specified USER, or for the current user." },
    { "install", t_install, "[OPTION]... SOURCE... DIRECTORY", "Copy files and set attributes." },
    { "joey", cmd_joey, "FILE", "Edit FILE." },
    { "join", t_join, "[OPTION]... FILE1 FILE2", "For each pair of input lines with identical join fields, write a line to standard output." },
    { "kill", t_kill, "[-s SIGNAL | -SIGNAL] PID...", "Send a signal to processes, or list the signal names with -l." },
    { "killall", t_killall, "[-SIGNAL] [-ql] NAME...", "Send a signal to all processes with the given name." },
    { "link", t_link, "FILE1 FILE2", "Make a hard link named FILE2 to FILE1." },
    { "ln", t_ln, "[OPTION]... TARGET [LINK_NAME]", "Make links between files." },
    { "logname", t_logname, "", "Print the name of the user who logged in." },
    { "ls", t_ls, "[OPTION]... [FILE]...", "List information about the FILEs (the current directory by default)." },
    { "b2sum", t_digest, "[OPTION]... [FILE]...", "Print or check BLAKE2b (512-bit) checksums." },
    { "md5sum", t_digest, "[OPTION]... [FILE]...", "Print or check MD5 (128-bit) checksums." },
    { "mesg", t_mesg, "[y|n]", "Control write access to your terminal." },
    { "mkdir", t_mkdir, "[OPTION]... DIRECTORY...", "Create the DIRECTORY(ies), if they do not already exist." },
    { "mkfifo", t_mkfifo, "[OPTION]... NAME...", "Create named pipes (FIFOs) with the given NAMEs." },
    { "mknod", t_mknod, "[OPTION]... NAME TYPE [MAJOR MINOR]", "Create the special file NAME of the given TYPE." },
    { "mktemp", t_mktemp, "[OPTION]... [TEMPLATE]", "Create a temporary file or directory and print its name." },
    { "mountpoint", t_mountpoint, "[-q] [-dx] DIR", "Check whether DIR is a mount point." },
    { "mv", t_mv, "[OPTION]... SOURCE... DEST", "Rename SOURCE to DEST, or move SOURCEs to a DIRECTORY." },
    { "nice", t_nice, "[OPTION] [COMMAND [ARG]...]", "Run COMMAND with an adjusted niceness." },
    { "nl", t_nl, "[OPTION]... [FILE]", "Number the lines of FILE." },
    { "nohup", t_nohup, "COMMAND [ARG]...", "Run COMMAND, ignoring hangup signals." },
    { "nologin", t_nologin, "", "Politely refuse a login." },
    { "nproc", t_nproc, "[OPTION]...", "Print the number of processing units available." },
    { "od", t_od, "[OPTION]... [FILE]...", "Write an unambiguous representation, octal bytes by default, of FILE to standard output." },
    { "paste", t_paste, "[OPTION]... [FILE]...", "Merge lines of files side by side." },
    { "pathchk", t_pathchk, "[OPTION]... NAME...", "Check whether file names are valid or portable." },
    { "pgrep", t_pgrep, "[-lfxvc] PATTERN", "Print the IDs of processes whose name matches PATTERN." },
    { "pidof", t_pidof, "[-s] [-o PID] NAME...", "Print the IDs of running processes with the given name." },
    { "peek", t_peek, "[FILE]...", "Show FILEs a screen at a time." },
    { "pinky", t_pinky, "[OPTION]... [USER]...", "Print brief information about logged-in users." },
    { "pkill", t_pkill, "[-SIGNAL] [-fxv] PATTERN", "Signal processes whose name matches PATTERN." },
    { "pmap", t_pmap, "PID...", "Print the memory map of a process." },
    { "printenv", t_printenv, "[OPTION]... [VARIABLE]...", "Print the values of the given environment VARIABLEs, or all of them." },
    { "printf", t_printf, "FORMAT [ARGUMENT]...", "Print ARGUMENT(s) according to FORMAT." },
    { "ptx", cmd_ptx, "[FILE]", "Make a permuted index." },
    { "pwd", t_pwd, "[OPTION]...", "Print the name of the current working directory." },
    { "pwdx", t_pwdx, "PID...", "Print the working directory of a process." },
    { "readlink", t_readlink, "[OPTION]... FILE...", "Print the value of a symbolic link, or a file's canonical name." },
    { "realpath", t_realpath, "[OPTION]... FILE...", "Print the resolved absolute file name." },
    { "reset", t_reset, "", "Reset the terminal to a sane state." },
    { "rev", t_rev, "[FILE]...", "Reverse the characters of each line." },
    { "rm", t_rm, "[OPTION]... [FILE]...", "Remove (unlink) the FILE(s)." },
    { "rmdir", t_rmdir, "[OPTION]... DIRECTORY...", "Remove the DIRECTORY(ies), if they are empty." },
    { "runcon", t_runcon, "CONTEXT COMMAND [ARG]...", "Run COMMAND with a SELinux security context." },
    { "sed", t_sed, "[OPTION]... {script-only-if-no-other-script} [input-file]...", "Edit streams of text, line by line." },
    { "seq", t_seq, "[OPTION]... [FIRST [INCREMENT]] LAST", "Print numbers from FIRST to LAST in steps of INCREMENT." },
    { "setsid", t_setsid, "[-cw] PROGRAM [ARG]...", "Run PROGRAM in a new session." },
    { "sha1sum", t_digest, "[OPTION]... [FILE]...", "Print or check SHA1 (160-bit) checksums." },
    { "sha224sum", t_digest, "[OPTION]... [FILE]...", "Print or check SHA224 (224-bit) checksums." },
    { "sha256sum", t_digest, "[OPTION]... [FILE]...", "Print or check SHA256 (256-bit) checksums." },
    { "sha384sum", t_digest, "[OPTION]... [FILE]...", "Print or check SHA384 (384-bit) checksums." },
    { "sha512sum", t_digest, "[OPTION]... [FILE]...", "Print or check SHA512 (512-bit) checksums." },
    { "shuf", t_shuf, "[OPTION]... [FILE]", "Write a random permutation of the input lines to standard output." },
    { "sleep", t_sleep, "NUMBER[SUFFIX]...", "Pause for NUMBER seconds. SUFFIX may be s, m, h or d." },
    { "sort", t_sort, "[OPTION]... [FILE]...", "Write the sorted concatenation of all FILEs to standard output." },
    { "split", t_split, "[OPTION]... [FILE [PREFIX]]", "Output pieces of FILE to PREFIXaa, PREFIXab, ..." },
    { "stat", t_stat, "[OPTION]... FILE...", "Display file or file system status." },
    { "stdbuf", t_stdbuf, "OPTION... COMMAND", "Run COMMAND with modified buffering for its standard streams." },
    { "strings", t_strings, "[-f] [-n MIN] [FILE]...", "Print the printable strings in FILE(s)." },
    { "sum", t_cksum, "[OPTION]... [FILE]...", "Print checksum and block counts for each FILE." },
    { "sync", t_sync, "[OPTION] [FILE]...", "Flush file system buffers." },
    { "tac", t_tac, "[OPTION]... [FILE]...", "Print each FILE last line first." },
    { "tail", t_tail, "[OPTION]... [FILE]...", "Print the last 10 lines of each FILE." },
    { "tee", t_tee, "[OPTION]... [FILE]...", "Copy standard input to each FILE, and also to standard output." },
    { "test", t_test, "EXPRESSION", "Check file types and compare values." },
    { "timeout", t_timeout, "[OPTION] DURATION COMMAND [ARG]...", "Start COMMAND, and kill it if still running after DURATION." },
    { "touch", t_touch, "[OPTION]... FILE...", "Update the access and modification times of each FILE." },
    { "tr", t_tr, "[OPTION]... SET1 [SET2]", "Translate, squeeze, and/or delete characters from standard input." },
    { "tree", t_tree, "[-ad] [-L LEVEL] [DIR]...", "List the contents of a directory as a tree." },
    { "true", t_true, "", "Do nothing, successfully." },
    { "truncate", t_truncate, "OPTION... FILE...", "Shrink or extend the size of each FILE to the specified size." },
    { "tsort", t_tsort, "[OPTION] [FILE]", "Write totally ordered list consistent with the partial ordering in FILE." },
    { "tty", t_tty, "[OPTION]...", "Print the file name of the terminal connected to standard input." },
    { "uname", t_uname, "[OPTION]...", "Print system information." },
    { "unexpand", t_expand, "[OPTION]... [FILE]...", "Convert spaces in each FILE to tabs." },
    { "uniq", t_uniq, "[OPTION]... [INPUT [OUTPUT]]", "Filter adjacent matching lines." },
    { "unix2dos", t_dos2unix, "[-ud] [FILE]...", "Convert LF line endings to CRLF." },
    { "unlink", t_unlink, "FILE", "Remove FILE with the unlink call." },
    { "uptime", t_uptime, "[OPTION]... [FILE]", "Tell how long the system has been running." },
    { "users", t_users, "[FILE]", "Print the user names of users currently logged in." },
    { "usleep", t_usleep, "MICROSECONDS", "Sleep for some number of microseconds." },
    { "uudecode", t_uudecode, "[-o OUTFILE] [FILE]", "Decode a file encoded with uuencode." },
    { "uuencode", t_uuencode, "[-m] [FILE] NAME", "Encode a file for safe transmission as text." },
    { "uuidgen", t_uuidgen, "", "Print a new random (version 4) UUID." },
    { "vdir", t_dir, "[OPTION]... [FILE]...", "List directory contents in long format, with C-style escapes." },
    { "watch", t_watch, "[-n SEC] [-t] COMMAND...", "Run COMMAND repeatedly, showing its output." },
    { "wc", t_wc, "[OPTION]... [FILE]...", "Print newline, word, and byte counts for each FILE." },
    { "which", t_which, "[-a] NAME...", "Show the full path of a command, the way the shell would find it." },
    { "who", t_who, "[OPTION]... [FILE] [am i]", "Print information about users who are currently logged in." },
    { "whoami", t_whoami, "", "Print the user name for the current effective user ID." },
    { "why", t_why, "FILE...", "Tell what FILE is and which processes made it (Noel)." },
    { "xargs", t_xargs, "[OPTION]... COMMAND [INITIAL-ARGS]...", "Build and execute command lines from standard input." },
    { "xxd", t_xxd, "[-p] [-c COLS] [-s SEEK] [-l LEN] [FILE]", "Make a hex dump, or plain hex with -p." },
    { "yes", t_yes, "[STRING]...", "Repeatedly output a line with all specified STRING(s), or 'y'." },
};
#define NAPPLETS ((int)(sizeof applets / sizeof applets[0]))

static const struct applet *find_applet(const char *name)
{
    int i;
    for (i = 0; i < NAPPLETS; i++) if (!strcmp(applets[i].name, name)) return &applets[i];
    return NULL;
}

/* rifle --install DIR: a link to this program for every tool, relative if it lives in DIR too */
static int install_links(const char *dir)
{
    char exe[PATH_MAX], target[PATH_MAX], link_path[PATH_MAX], *slash;
    ssize_t n = selfexe(exe, sizeof exe);
    int i, st = 0;
    if (n < 0) { perr("cannot find myself"); return 1; }
    exe[n] = 0;
    slash = strrchr(exe, '/');
    {
        char want[PATH_MAX];
        realpath(dir, want);
        if (slash && (size_t)(slash - exe) == strlen(want) && !strncmp(exe, want, slash - exe)) snprintf(target, sizeof target, "%s", slash + 1);
        else snprintf(target, sizeof target, "%s", exe);
    }
    for (i = 0; i < NAPPLETS; i++) {
        if (!strcmp(applets[i].name, "sh")) continue;   /* the shell is linked by hand until it replaces the system's */
        if (!strcmp(applets[i].name, "doas")) continue; /* doas is a setuid copy, not a link to this */
        snprintf(link_path, sizeof link_path, "%s/%s", dir, applets[i].name);
        unlink(link_path);
        if (symlink(target, link_path) < 0) { perr("cannot make '%s'", link_path); st = 1; }
    }
    return st;
}

#ifdef __FreeBSD__
/* the path the kernel ran, AT_EXECPATH after the environment: su and login give a shell a name of theirs */
static const char *exec_name(void)
{
    char **e = environ;
    long *x;
    while (*e) e++;
    for (x = (long *)(e + 1); x[0]; x += 2) if (x[0] == 15) return base_of((char *)x[1]);
    return "";
}
#endif

int main(int argc, char **argv)
{
    const char *name = base_of(argv[0]);
    const struct applet *a;
    int rc;
    {   /* run setuid (the copy installed as doas): under any other name, be the user again before anything */
        uid_t ru = getuid();
        gid_t rg = getgid();
        if ((geteuid() != ru || getegid() != rg) && strcmp(name, "doas")) {
            if (setresgid(rg, rg, rg) < 0 || setresuid(ru, ru, ru) < 0 || geteuid() != ru || getegid() != rg) {
                write(2, "rifle: cannot drop privileges\n", 30);
                _exit(1);
            }
        }
    }
    if (!strcmp(name, "rifle")) {
        /* run as itself, not through a link: a few things of its own, and "rifle tool args" for trying one out */
        if (argc >= 2 && !strcmp(argv[1], "--list")) { int i; for (i = 0; i < NAPPLETS; i++) puts(applets[i].name); return finish_stdout(); }
        if (argc >= 3 && !strcmp(argv[1], "--install")) return install_links(argv[2]);
        if (argc >= 2 && !strcmp(argv[1], "--version")) { puts("rifle " VERSION); return finish_stdout(); }
        if (argc < 2 || !strcmp(argv[1], "--help")) {
            puts("rifle " VERSION ": coreutils in one program. cat, ls and the rest are links to it.\n"
                 "  rifle --install DIR    make the links in DIR\n"
                 "  rifle --list           the tools in here");
            return finish_stdout();
        }
        argv++; argc--;
        name = base_of(argv[0]);
    }
    if (name[0] == '-' && !strcmp(name + 1, "sh")) { sh_login = 1; name++; }   /* -sh: a login shell */
    a = find_applet(name);
#ifdef __FreeBSD__
    if (!a && !strcmp(exec_name(), "sh")) { sh_login = name[0] == '-'; a = find_applet("sh"); }
#endif
    if (!a) { prog = name; die(127, "not a tool in rifle"); }
    prog = a->name; tool_usage = a->usage; tool_about = a->about;
    argv[0] = (char *)a->name;
    rc = a->fn(argc, argv);
    if (finish_stdout()) rc = rc ? rc : 1;
    return rc;
}
