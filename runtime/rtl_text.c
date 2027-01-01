// Right-to-Left (Arabic / Hebrew) contextual shaping and bidirectional visual reordering (rtl_text.h).
#include "rtl_text.h"

#include <stdlib.h>
#include <string.h>

// ---- Unicode classification helpers
static int is_arabic_diacritic(uint32_t cp) {
    return (cp >= 0x0610 && cp <= 0x061A) ||
           (cp >= 0x064B && cp <= 0x065F) ||
           cp == 0x0670 ||
           (cp >= 0x06D6 && cp <= 0x06ED);
}

static int is_hebrew_mark(uint32_t cp) {
    return (cp >= 0x0591 && cp <= 0x05BD) || cp == 0x05BF ||
           (cp >= 0x05C1 && cp <= 0x05C2) || (cp >= 0x05C4 && cp <= 0x05C5) || cp == 0x05C7;
}

static int is_combining_mark(uint32_t cp) {
    return is_arabic_diacritic(cp) || is_hebrew_mark(cp) || (cp >= 0x0300 && cp <= 0x036F);
}

static int is_arabic_char(uint32_t cp) {
    return (cp >= 0x0600 && cp <= 0x06FF) ||
           (cp >= 0x0750 && cp <= 0x077F) ||
           (cp >= 0x08A0 && cp <= 0x08FF) ||
           (cp >= 0xFB50 && cp <= 0xFDFF) ||
           (cp >= 0xFE70 && cp <= 0xFEFF);
}

static int is_hebrew_char(uint32_t cp) {
    return (cp >= 0x0590 && cp <= 0x05FF) || (cp >= 0xFB1D && cp <= 0xFB4F);
}

static int is_rtl_strong(uint32_t cp) {
    if (is_combining_mark(cp)) return 0;
    // Arabic-Indic and Extended Arabic-Indic digits are weak/LTR numbers, not strong RTL letters
    if ((cp >= 0x0660 && cp <= 0x0669) || (cp >= 0x06F0 && cp <= 0x06F9)) return 0;
    return is_arabic_char(cp) || is_hebrew_char(cp);
}

static int is_ltr_strong(uint32_t cp) {
    return (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') ||
           (cp >= 0x00C0 && cp <= 0x024F) || (cp >= 0x0370 && cp <= 0x052F) ||
           (cp >= 0x3040 && cp <= 0x9FFF) || (cp >= 0xAC00 && cp <= 0xD7AF);
}

static int is_digit(uint32_t cp) {
    return (cp >= '0' && cp <= '9') ||
           (cp >= 0x0660 && cp <= 0x0669) ||
           (cp >= 0x06F0 && cp <= 0x06F9);
}

static uint32_t mirror_bracket(uint32_t cp) {
    switch (cp) {
    case '(': return ')';
    case ')': return '(';
    case '[': return ']';
    case ']': return '[';
    case '{': return '}';
    case '}': return '{';
    case '<': return '>';
    case '>': return '<';
    case 0x00AB: return 0x00BB;   // « »
    case 0x00BB: return 0x00AB;
    default: return cp;
    }
}

// ---- Arabic contextual shaping table (Presentation Forms-B / A)
// Forms: {isolated, final, initial, medial}. 0 means that contextual form does not exist.
typedef struct {
    uint16_t cp;
    uint16_t iso, fin, ini, med;
} ArabicForm;

static const ArabicForm kArabicForms[] = {
    {0x0621, 0xFE80, 0,      0,      0     }, // HAMZA
    {0x0622, 0xFE81, 0xFE82, 0,      0     }, // ALEF WITH MADDA ABOVE
    {0x0623, 0xFE83, 0xFE84, 0,      0     }, // ALEF WITH HAMZA ABOVE
    {0x0624, 0xFE85, 0xFE86, 0,      0     }, // WAW WITH HAMZA ABOVE
    {0x0625, 0xFE87, 0xFE88, 0,      0     }, // ALEF WITH HAMZA BELOW
    {0x0626, 0xFE89, 0xFE8A, 0xFE8B, 0xFE8C}, // YEH WITH HAMZA ABOVE
    {0x0627, 0xFE8D, 0xFE8E, 0,      0     }, // ALEF
    {0x0628, 0xFE8F, 0xFE90, 0xFE91, 0xFE92}, // BEH
    {0x0629, 0xFE93, 0xFE94, 0,      0     }, // TEH MARBUTA
    {0x062A, 0xFE95, 0xFE96, 0xFE97, 0xFE98}, // TEH
    {0x062B, 0xFE99, 0xFE9A, 0xFE9B, 0xFE9C}, // THEH
    {0x062C, 0xFE9D, 0xFE9E, 0xFE9F, 0xFEA0}, // JEEM
    {0x062D, 0xFEA1, 0xFEA2, 0xFEA3, 0xFEA4}, // HAH
    {0x062E, 0xFEA5, 0xFEA6, 0xFEA7, 0xFEA8}, // KHAH
    {0x062F, 0xFEA9, 0xFEAA, 0,      0     }, // DAL
    {0x0630, 0xFEAB, 0xFEAC, 0,      0     }, // THAL
    {0x0631, 0xFEAD, 0xFEAE, 0,      0     }, // REH
    {0x0632, 0xFEAF, 0xFEB0, 0,      0     }, // ZAIN
    {0x0633, 0xFEB1, 0xFEB2, 0xFEB3, 0xFEB4}, // SEEN
    {0x0634, 0xFEB5, 0xFEB6, 0xFEB7, 0xFEB8}, // SHEEN
    {0x0635, 0xFEB9, 0xFEBA, 0xFEBB, 0xFEBC}, // SAD
    {0x0636, 0xFEBD, 0xFEBE, 0xFEBF, 0xFEC0}, // DAD
    {0x0637, 0xFEC1, 0xFEC2, 0xFEC3, 0xFEC4}, // TAH
    {0x0638, 0xFEC5, 0xFEC6, 0xFEC7, 0xFEC8}, // ZAH
    {0x0639, 0xFEC9, 0xFECA, 0xFECB, 0xFECC}, // AIN
    {0x063A, 0xFECD, 0xFECE, 0xFECF, 0xFED0}, // GHAIN
    {0x0640, 0x0640, 0x0640, 0x0640, 0x0640}, // TATWEEL (dual-joining)
    {0x0641, 0xFED1, 0xFED2, 0xFED3, 0xFED4}, // FEH
    {0x0642, 0xFED5, 0xFED6, 0xFED7, 0xFED8}, // QAF
    {0x0643, 0xFED9, 0xFEDA, 0xFEDB, 0xFEDC}, // KAF
    {0x0644, 0xFEDD, 0xFEDE, 0xFEDF, 0xFEE0}, // LAM
    {0x0645, 0xFEE1, 0xFEE2, 0xFEE3, 0xFEE4}, // MEEM
    {0x0646, 0xFEE5, 0xFEE6, 0xFEE7, 0xFEE8}, // NOON
    {0x0647, 0xFEE9, 0xFEEA, 0xFEEB, 0xFEEC}, // HEH
    {0x0648, 0xFEED, 0xFEEE, 0,      0     }, // WAW
    {0x0649, 0xFEEF, 0xFEF0, 0,      0     }, // ALEF MAKSURA
    {0x064A, 0xFEF1, 0xFEF2, 0xFEF3, 0xFEF4}, // YEH
    // Extended Persian/Urdu letters commonly used in Arabic packs
    {0x067E, 0xFB56, 0xFB57, 0xFB58, 0xFB59}, // PEH
    {0x0686, 0xFB7A, 0xFB7B, 0xFB7C, 0xFB7D}, // TCHEH
    {0x0698, 0xFB8A, 0xFB8B, 0,      0     }, // JEH
    {0x06A9, 0xFB8E, 0xFB8F, 0xFB90, 0xFB91}, // KEHEH
    {0x06AF, 0xFB92, 0xFB93, 0xFB94, 0xFB95}, // GAF
    {0x06CC, 0xFBFC, 0xFBFD, 0xFBFE, 0xFBFF}, // FARSI YEH
};

static const ArabicForm *arabic_form(uint32_t cp) {
    if (cp < 0x0621 || cp > 0x06CC) return NULL;
    size_t lo = 0, hi = sizeof kArabicForms / sizeof *kArabicForms;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (kArabicForms[mid].cp == cp) return &kArabicForms[mid];
        if (kArabicForms[mid].cp < cp) lo = mid + 1;
        else hi = mid;
    }
    return NULL;
}

static int joins_left(uint32_t cp) {
    const ArabicForm *f = arabic_form(cp);
    return f && f->ini != 0;
}

static int joins_right(uint32_t cp) {
    const ArabicForm *f = arabic_form(cp);
    return f && f->fin != 0;
}

static uint16_t lam_alef_ligature(uint32_t alef, int prev_joins) {
    switch (alef) {
    case 0x0622: return prev_joins ? 0xFEF6 : 0xFEF5;
    case 0x0623: return prev_joins ? 0xFEF8 : 0xFEF7;
    case 0x0625: return prev_joins ? 0xFEFA : 0xFEF9;
    case 0x0627: return prev_joins ? 0xFEFC : 0xFEFB;
    default: return 0;
    }
}

// ---- UTF-8 decode / encode
static size_t utf8_decode(const char *s, uint32_t *out) {
    unsigned char c = (unsigned char)s[0];
    if (c < 0x80) { *out = c; return 1; }
    if ((c & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
        *out = ((uint32_t)(c & 0x1F) << 6) | (uint32_t)(s[1] & 0x3F);
        return 2;
    }
    if ((c & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        *out = ((uint32_t)(c & 0x0F) << 12) | ((uint32_t)(s[1] & 0x3F) << 6) | (uint32_t)(s[2] & 0x3F);
        return 3;
    }
    if ((c & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80) {
        *out = ((uint32_t)(c & 0x07) << 18) | ((uint32_t)(s[1] & 0x3F) << 12) |
               ((uint32_t)(s[2] & 0x3F) << 6) | (uint32_t)(s[3] & 0x3F);
        return 4;
    }
    *out = c;
    return 1;
}

static size_t utf8_encode(uint32_t cp, char out[4]) {
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

int rtl_has_rtl_utf8(const char *utf8) {
    if (!utf8) return 0;
    for (const char *p = utf8; *p;) {
        uint32_t cp = 0;
        p += utf8_decode(p, &cp);
        if (is_rtl_strong(cp)) return 1;
    }
    return 0;
}

int rtl_has_rtl_utf16(const uint16_t *utf16, size_t len) {
    if (!utf16) return 0;
    for (size_t i = 0; i < len; i++) {
        uint16_t ch = utf16[i];
        if (ch == 0x000E && i + 3 < len) {
            size_t payload_u16 = (utf16[i + 3] + 1u) / 2u;
            i += 3 + payload_u16;
            if (i >= len) break;
            continue;
        }
        if (is_rtl_strong(ch)) return 1;
    }
    return 0;
}

// ---- Token-based Arabic shaping + BiDi visual line reordering
// A token is either a single Unicode code point (with optional attached combining marks)
// or an opaque control sequence (MSBT 0x000E tag in UTF-16).
enum { MAX_MARKS = 4, MAX_LINE_TOKENS = 2048 };

typedef struct {
    int is_tag;            // 1 = opaque MSBT control tag slice [tag_off, tag_len)
    size_t tag_off;
    size_t tag_len;
    uint32_t cp;           // base code point (when !is_tag)
    uint32_t marks[MAX_MARKS];
    int nmarks;
    int dir;               // 0 = neutral, 1 = LTR, -1 = RTL
} Token;

static void shape_arabic_tokens(Token *toks, size_t *count_io) {
    size_t n = *count_io;
    size_t out = 0;
    int joins = 0;
    for (size_t i = 0; i < n; i++) {
        Token t = toks[i];
        // The preceding token may already hold a presentation form or a ligature.
        int prev_l = joins;
        joins = !t.is_tag && joins_left(t.cp);
        if (t.is_tag) {
            toks[out++] = t;
            continue;
        }
        const ArabicForm *f = arabic_form(t.cp);
        if (!f) {
            toks[out++] = t;
            continue;
        }
        int next_r = 0;
        if (i + 1 < n && !toks[i + 1].is_tag) next_r = joins_right(toks[i + 1].cp);

        // Lam-Alef ligature
        if (t.cp == 0x0644 && i + 1 < n && !toks[i + 1].is_tag) {
            uint16_t lig = lam_alef_ligature(toks[i + 1].cp, prev_l);
            if (lig) {
                joins = 0;
                t.cp = lig;
                // Merge combining marks from the Alef onto the ligature
                for (int m = 0; m < toks[i + 1].nmarks && t.nmarks < MAX_MARKS; m++)
                    t.marks[t.nmarks++] = toks[i + 1].marks[m];
                toks[out++] = t;
                i++;   // consume the Alef
                continue;
            }
        }

        uint16_t shaped = f->iso;
        if (prev_l && next_r && f->med) shaped = f->med;
        else if (prev_l && f->fin) shaped = f->fin;
        else if (next_r && f->ini) shaped = f->ini;
        t.cp = shaped;
        toks[out++] = t;
    }
    *count_io = out;
}

static void reorder_rtl_line(Token *toks, size_t n) {
    if (n <= 1) return;
    // 1. Classify strong direction of each token
    int has_rtl = 0;
    for (size_t i = 0; i < n; i++) {
        if (toks[i].is_tag) {
            toks[i].dir = 0;
            continue;
        }
        uint32_t cp = toks[i].cp;
        if (is_rtl_strong(cp)) {
            toks[i].dir = -1;
            has_rtl = 1;
        } else if (is_ltr_strong(cp) || is_digit(cp)) {
            toks[i].dir = 1;
        } else {
            toks[i].dir = 0;
        }
    }
    if (!has_rtl) return;

    // 2. Shape Arabic letters in logical order before visual reversal
    // (Must run before reversing! Caller calls shape_arabic_tokens first, then reorder_rtl_line.)

    // 3. Resolve neutrals between two LTR tokens (e.g. "12.34", "A-B", "HP: 50") as LTR
    for (size_t i = 0; i < n; i++) {
        if (toks[i].dir != 0) continue;
        // Find previous and next strong token
        int prev_dir = -1, next_dir = -1;
        for (size_t j = i; j-- > 0;) {
            if (toks[j].dir != 0) { prev_dir = toks[j].dir; break; }
        }
        for (size_t j = i + 1; j < n; j++) {
            if (toks[j].dir != 0) { next_dir = toks[j].dir; break; }
        }
        if (prev_dir == 1 && next_dir == 1 && !toks[i].is_tag) {
            toks[i].dir = 1;
        } else {
            toks[i].dir = -1;
        }
    }

    // 4. Mirror brackets in RTL tokens
    for (size_t i = 0; i < n; i++) {
        if (!toks[i].is_tag && toks[i].dir == -1) toks[i].cp = mirror_bracket(toks[i].cp);
    }

    // 5. Reverse the entire line (base direction = RTL)
    for (size_t i = 0; i < n / 2; i++) {
        Token tmp = toks[i];
        toks[i] = toks[n - 1 - i];
        toks[n - 1 - i] = tmp;
    }

    // 6. Reverse back each contiguous LTR run so Latin/numbers read left-to-right
    size_t i = 0;
    while (i < n) {
        if (toks[i].dir == 1) {
            size_t start = i;
            while (i < n && toks[i].dir == 1) i++;
            size_t len = i - start;
            for (size_t k = 0; k < len / 2; k++) {
                Token tmp = toks[start + k];
                toks[start + k] = toks[i - 1 - k];
                toks[i - 1 - k] = tmp;
            }
        } else {
            i++;
        }
    }
}

size_t rtl_shape_reorder_utf8(const char *in, char *out, size_t cap) {
    if (!in || !out || !cap) return 0;
    if (!rtl_has_rtl_utf8(in)) {
        size_t n = strlen(in);
        if (n >= cap) n = cap - 1;
        memcpy(out, in, n);
        out[n] = 0;
        return n;
    }

    Token *toks = calloc(MAX_LINE_TOKENS, sizeof *toks);
    if (!toks) {
        out[0] = 0;
        return 0;
    }

    size_t w = 0;
    const char *p = in;
    while (*p && w + 1 < cap) {
        // Parse one line up to '\n' or NUL
        size_t nt = 0;
        int line_rtl = 0;
        while (*p && *p != '\n') {
            uint32_t cp = 0;
            p += utf8_decode(p, &cp);
            if (is_combining_mark(cp) && nt > 0 && !toks[nt - 1].is_tag && toks[nt - 1].nmarks < MAX_MARKS) {
                toks[nt - 1].marks[toks[nt - 1].nmarks++] = cp;
                continue;
            }
            if (nt < MAX_LINE_TOKENS) {
                toks[nt] = (Token){.cp = cp};
                if (is_rtl_strong(cp)) line_rtl = 1;
                nt++;
            }
        }
        if (line_rtl) {
            shape_arabic_tokens(toks, &nt);
            reorder_rtl_line(toks, nt);
        }
        for (size_t i = 0; i < nt; i++) {
            char buf[4];
            size_t nb = utf8_encode(toks[i].cp, buf);
            if (w + nb >= cap) break;
            memcpy(out + w, buf, nb);
            w += nb;
            for (int m = 0; m < toks[i].nmarks; m++) {
                nb = utf8_encode(toks[i].marks[m], buf);
                if (w + nb >= cap) break;
                memcpy(out + w, buf, nb);
                w += nb;
            }
        }
        if (*p == '\n') {
            if (w + 1 < cap) out[w++] = '\n';
            p++;
        }
    }
    out[w] = 0;
    free(toks);
    return w;
}

size_t rtl_shape_reorder_utf16(const uint16_t *in, size_t in_len, uint16_t *out, size_t out_cap) {
    if (!in || !out || !out_cap) return 0;
    if (!rtl_has_rtl_utf16(in, in_len)) {
        size_t n = in_len < out_cap ? in_len : out_cap;
        memcpy(out, in, n * sizeof(uint16_t));
        return n;
    }

    Token *toks = calloc(MAX_LINE_TOKENS, sizeof *toks);
    if (!toks) return 0;

    size_t w = 0;
    size_t pos = 0;
    while (pos < in_len && w < out_cap) {
        size_t nt = 0;
        int line_rtl = 0;
        while (pos < in_len && in[pos] != 0x000A) {
            uint16_t ch = in[pos];
            // Preserve MSBT control tag: 0x000E <group:u16> <type:u16> <payload_bytes:u16> <payload...>
            if (ch == 0x000E && pos + 3 < in_len) {
                size_t payload_u16 = (in[pos + 3] + 1u) / 2u;
                size_t tag_len = 4 + payload_u16;
                if (pos + tag_len > in_len) tag_len = in_len - pos;
                if (nt < MAX_LINE_TOKENS) {
                    toks[nt++] = (Token){.is_tag = 1, .tag_off = pos, .tag_len = tag_len};
                }
                pos += tag_len;
                continue;
            }
            if (is_combining_mark(ch) && nt > 0 && !toks[nt - 1].is_tag && toks[nt - 1].nmarks < MAX_MARKS) {
                toks[nt - 1].marks[toks[nt - 1].nmarks++] = ch;
                pos++;
                continue;
            }
            if (nt < MAX_LINE_TOKENS) {
                toks[nt] = (Token){.cp = ch};
                if (is_rtl_strong(ch)) line_rtl = 1;
                nt++;
            }
            pos++;
        }
        if (line_rtl) {
            shape_arabic_tokens(toks, &nt);
            reorder_rtl_line(toks, nt);
        }
        for (size_t i = 0; i < nt; i++) {
            if (toks[i].is_tag) {
                size_t take = toks[i].tag_len;
                if (w + take > out_cap) take = out_cap - w;
                memcpy(out + w, in + toks[i].tag_off, take * sizeof(uint16_t));
                w += take;
            } else {
                if (w < out_cap) out[w++] = (uint16_t)toks[i].cp;
                for (int m = 0; m < toks[i].nmarks && w < out_cap; m++)
                    out[w++] = (uint16_t)toks[i].marks[m];
            }
        }
        if (pos < in_len && in[pos] == 0x000A) {
            if (w < out_cap) out[w++] = 0x000A;
            pos++;
        }
    }
    free(toks);
    return w;
}

static uint32_t read32(const uint8_t *p) {
    uint32_t value;
    memcpy(&value, p, sizeof value);
    return value;
}

// Control tags include binary payloads, sometimes with zero bytes. Keep every tag at
// its logical boundary and compact only the text between tags within this message.
static void shape_message(uint16_t *s, size_t n) {
    if (!n || n > MAX_LINE_TOKENS || s[n - 1] || !rtl_has_rtl_utf16(s, n)) return;
    uint16_t result[MAX_LINE_TOKENS];
    size_t written = 0;
    for (size_t i = 0; i < n && s[i];) {
        if (s[i] == 14 || s[i] == 15) {
            size_t tag = s[i] == 14 ? 4 : 3;
            if (tag > n - i) return;
            if (tag == 4) tag += (s[i + 3] + 1u) / 2;
            if (tag >= n - i) return;
            memcpy(result + written, s + i, tag * 2);
            written += tag;
            i += tag;
        } else {
            size_t start = i;
            while (i < n && s[i] && s[i] != 14 && s[i] != 15) {
                if (s[i] >= 0xd800 && s[i] <= 0xdfff) return;
                i++;
            }
            size_t len = rtl_shape_reorder_utf16(s + start, i - start, result + written, i - start);
            if (!len) return;
            written += len;
        }
    }
    memcpy(s, result, written * 2);
    s[written] = 0;
}

void rtl_shape_msbt(uint8_t *data, size_t size) {
    if (size < 32 || memcmp(data, "MsgStdBn", 8) || data[8] != 0xff || data[9] != 0xfe ||
        data[12] != 1 || ((uintptr_t)data & 1)) return;
    for (size_t off = 32; off + 16 <= size;) {
        size_t bytes = read32(data + off + 4);
        uint8_t *p = data + off + 16;
        if (bytes > size - off - 16) return;
        if (!memcmp(data + off, "TXT2", 4) && bytes >= 4) {
            size_t count = read32(p);
            if (count > (bytes - 4) / 4) return;
            for (size_t i = 0; i < count; i++) {
                size_t start = read32(p + 4 + 4 * i);
                size_t end = i + 1 < count ? read32(p + 8 + 4 * i) : bytes;
                if (start < 4 + count * 4 || end < start || end > bytes || ((start | end) & 1)) return;
                shape_message((uint16_t *)(p + start), (end - start) / 2);
            }
            return;
        }
        off += 16 + ((bytes + 15) & ~(size_t)15);
    }
}
