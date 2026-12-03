/*
 * Copyright (C) 2026 sofa7320
 * SPDX-License-Identifier: GPL-3.0-only
 */

/*
 * ets2_coach_hook - automatic in-memory branch patch for ETS2 1.62.x
 *
 * Purpose
 * -------
 * Euro Truck Simulator 2 (with the official coach DLC) fails the current
 * transport job when the player's bus has overturned.  The decision is
 * compiled into eurotrucks2.exe inside the player_bus_job update function:
 *
 *     mov  rax, [global + 0x31B0]
 *     mov  rcx, [rax + 0x18]              ; player vehicle object
 *     cmp  byte ptr [rcx + 0x470], 0     ; "overturned" flag
 *     je   skip                           ; not overturned -> skip
 *     ... build two strings ...
 *     call <job failure / fade screen>
 *   skip:
 *
 * Changing the conditional jump (0x74) into an unconditional jump (0xEB)
 * keeps every other game system untouched while the overturned flag is
 * ignored for the purpose of failing the job.
 *
 * This DLL applies that one-byte change to the *running process image*
 * only.  The file on disk is never modified.  It is loaded automatically by
 * the game's supported SDK plugin mechanism:
 *
 *     <game>\bin\win_x64\plugins\<this dll>
 *
 * The game enumerates that directory, calls LoadLibrary, resolves
 * scs_telemetry_init/scs_telemetry_shutdown and keeps the plugin.
 *
 * Safety rules implemented here
 * -----------------------------
 *  - never patch any process whose main module is not eurotrucks2.exe;
 *  - locate the branch by *semantics* (unique string reference + validated
 *    failure block), not by a hard-coded address;
 *  - verify the exact 9-byte signature when the build is known;
 *  - require exactly one validated candidate; abort otherwise;
 *  - if the branch is already unconditional, do nothing;
 *  - patch only the single branch byte, restore the original page
 *    protection, flush the instruction cache;
 *  - log every decision next to the DLL.
 *
 * Build: see build.ps1 (zig cc or MSVC).
 */

#include <windows.h>
#include <stdint.h>

#define HOOK_VERSION "1.0.1"

#if defined(ETS2_COACH_HOOK_NORMAL_OVERTURN)
#define HOOK_VARIANT "normal-overturn"
#else
#define HOOK_VARIANT "overturn-unchanged"
#endif

#ifndef _WIN32
#error "This project only supports Windows."
#endif

#define HOOK_EXPORT __declspec(dllexport)

/* ------------------------------------------------------------------ */
/* result type (shared with the offline test harness)                  */
/* ------------------------------------------------------------------ */

enum hook_state {
    HS_NOT_RUN = 0,
    HS_PATCHED = 1,
    HS_ALREADY = 2,
    HS_STRING_NOT_FOUND = 3,
    HS_REF_NOT_FOUND = 4,
    HS_AMBIGUOUS = 5,
    HS_BAD_IMAGE = 6,
    HS_PATCH_FAILED = 7,
    HS_BAD_HOST = 8,
    HS_DISABLED = 9
};

typedef struct hook_result_s {
    uint32_t state;
    uint32_t mode;            /* 1 = exact signature, 2 = semantic-only   */
    uint64_t image_base;
    uint32_t image_size;
    uint32_t timestamp;       /* PE TimeDateStamp of the game image        */
    uint32_t string_rva;      /* "@@bus_job_bus_overturned_text@@"         */
    uint32_t fade_rva;        /* "@@bus_job_failed_overturned_fade_text@@" */
    uint32_t lea_rva;         /* lea of the overturned string              */
    uint32_t cmp_rva;         /* cmp byte ptr [reg+disp], 0                */
    uint32_t branch_rva;      /* the je/jmp                                */
    uint32_t branch_len;      /* 2 (short) or 6 (near)                     */
    int32_t  struct_disp;     /* displacement used by the cmp              */
    uint32_t je_target_rva;   /* where je jumps over the failure block     */
    uint32_t orig_byte;       /* original branch opcode (0x74 / 0x0F / EB) */
    uint32_t new_byte;        /* new branch opcode (0xEB / 0xE9)           */
    uint32_t exact_hits;      /* occurrences of the 9-byte exact pattern   */
    uint32_t refs;            /* lea references to the overturned string   */
} hook_result;

/* Physics-side patches for the "normal overturn" variant.  These are
 * deliberately independent: if one anchor disappears in a future build,
 * the other two are still applied and the log shows a partial result. */
enum patch_state {
    PS_NOT_RUN = 0,
    PS_PATCHED = 1,
    PS_ALREADY = 2,
    PS_NOT_FOUND = 3,
    PS_AMBIGUOUS = 4,
    PS_PATCH_FAILED = 5
};

enum physics_state {
    PHYS_NOT_RUN = 0,
    PHYS_ALL = 1,
    PHYS_PARTIAL = 2,
    PHYS_NONE = 3
};

typedef struct patch_result_s {
    uint32_t state;
    uint32_t rva;
    uint32_t orig;
    uint32_t new_value;
} patch_result;

typedef struct physics_result_s {
    uint32_t state;
    patch_result b1; /* init assist: mov dl,1 -> mov dl,0 */
    patch_result b2; /* per-frame bus righting force: jne -> jmp */
    patch_result b3; /* g_suspension_auto_reset gate: je -> jmp */
} physics_result;

/* The 9-byte known-good pattern for ETS2 1.62.3.3:
 *   80 B9 70 04 00 00 00   cmp byte ptr [rcx+0x470], 0
 *   74 27                  je  +0x27
 */
static const uint8_t k_exact_sig[9] = {
    0x80, 0xB9, 0x70, 0x04, 0x00, 0x00, 0x00, 0x74, 0x27
};

static const char k_overturn_string[] = "@@bus_job_bus_overturned_text@@";
static const char k_fade_string[] = "@@bus_job_failed_overturned_fade_text@@";

/* ------------------------------------------------------------------ */
/* "normal overturn" physics anchors (ETS2 1.62.3.3)                  */
/* ------------------------------------------------------------------ */

#if defined(ETS2_COACH_HOOK_NORMAL_OVERTURN) || defined(ETS2_HOOK_TEST)

typedef struct phys_wild_range_s {
    uint32_t off;
    uint32_t len;
} phys_wild_range;

/* B1: vehicle init, bus/heavy branch:
 *   48 B8 <bus_token> 48 3B F0 74 09 48 81 FE <heavy_token> 75 13
 *   49 8B 46 18 B2 01 ... FF 90 A8 01 00 00
 * Patch the byte after B2 (1 -> 0).  The 0x01 is wildcarded so the pattern
 * still matches after our own patch (idempotency).
 */
static const uint8_t k_phys_b1[43] = {
    0x48, 0xB8, 0xDD, 0x51, 0x9D, 0xCA, 0x88, 0x01, 0x00, 0x00,
    0x48, 0x3B, 0xF0, 0x74, 0x09,
    0x48, 0x81, 0xFE, 0x7D, 0x82, 0xD2, 0x03,
    0x75, 0x13,
    0x49, 0x8B, 0x46, 0x18,
    0xB2, 0x01,
    0x48, 0x8B, 0x48, 0x30,
    0x48, 0x8B, 0x01,
    0xFF, 0x90, 0xA8, 0x01, 0x00, 0x00
};
static const phys_wild_range k_phys_b1_wild[] = { { 0x1D, 1 } };

/* B2: per-frame bus righting force:
 *   48 B8 <bus_token> 48 39 87 58 02 00 00 0F 85 <rel32>
 * Wildcard the 6-byte near jcc so the pattern matches after E9+rel32+90.
 */
static const uint8_t k_phys_b2[23] = {
    0x48, 0xB8, 0xDD, 0x51, 0x9D, 0xCA, 0x88, 0x01, 0x00, 0x00,
    0x48, 0x39, 0x87, 0x58, 0x02, 0x00, 0x00,
    0x0F, 0x85, 0x18, 0x01, 0x00, 0x00
};
static const phys_wild_range k_phys_b2_wild[] = { { 0x11, 6 } };

/* B3: g_suspension_auto_reset gate:
 *   48 8D 0D <cvar> E8 <getter> 85 C0 74 <rel8>
 *   F3 0F 10 83 F0 02 00 00
 * Wildcard RIP-relative operands and the short je itself.
 */
static const uint8_t k_phys_b3[24] = {
    0x48, 0x8D, 0x0D, 0x76, 0xC4, 0x55, 0x02,
    0xE8, 0x51, 0xF2, 0x97, 0xFF,
    0x85, 0xC0, 0x74, 0x27,
    0xF3, 0x0F, 0x10, 0x83, 0xF0, 0x02, 0x00, 0x00
};
static const phys_wild_range k_phys_b3_wild[] = {
    { 0x03, 4 }, { 0x09, 4 }, { 0x0E, 2 }
};

#endif /* normal-overturn physics anchors */

/* ------------------------------------------------------------------ */
/* small freestanding helpers (no CRT dependency in the hot path)      */
/* ------------------------------------------------------------------ */

static void hook_memzero(void *dst, size_t n)
{
    uint8_t *p = (uint8_t *)dst;
    while (n--) {
        *p++ = 0;
    }
}

static int hook_memcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;
    while (n--) {
        if (*pa != *pb) {
            return (int)*pa - (int)*pb;
        }
        ++pa;
        ++pb;
    }
    return 0;
}

static size_t hook_strlen(const char *s)
{
    size_t n = 0;
    while (s[n]) {
        ++n;
    }
    return n;
}

/* ------------------------------------------------------------------ */
/* PE helpers                                                          */
/* ------------------------------------------------------------------ */

static uint32_t section_size(const IMAGE_SECTION_HEADER *s)
{
    if (s->Misc.VirtualSize) {
        return s->Misc.VirtualSize;
    }
    return s->SizeOfRawData;
}

static int image_headers(BYTE *base, IMAGE_NT_HEADERS64 **nt_out)
{
    IMAGE_DOS_HEADER *dos;
    IMAGE_NT_HEADERS64 *nt;

    if (!base) {
        return 0;
    }
    dos = (IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        return 0;
    }
    if (dos->e_lfanew <= 0 || dos->e_lfanew > 0x100000) {
        return 0;
    }
    nt = (IMAGE_NT_HEADERS64 *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        return 0;
    }
    if (nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64) {
        return 0;
    }
    if (nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        return 0;
    }
    if (nt->FileHeader.NumberOfSections == 0 || nt->FileHeader.NumberOfSections > 96) {
        return 0;
    }
    if (nt->OptionalHeader.SizeOfImage < 0x1000 ||
        nt->OptionalHeader.SizeOfImage > 0x80000000u) {
        return 0;
    }
    if ((uintptr_t)IMAGE_FIRST_SECTION(nt) + (size_t)nt->FileHeader.NumberOfSections * sizeof(IMAGE_SECTION_HEADER)
        > (uintptr_t)(base + nt->OptionalHeader.SizeOfImage)) {
        return 0;
    }
    *nt_out = nt;
    return 1;
}

/* Is [rva, rva+len) inside one section? */
static const IMAGE_SECTION_HEADER *section_for_rva(IMAGE_NT_HEADERS64 *nt, uint32_t rva, uint32_t len)
{
    IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    uint32_t i;

    if (rva + len < rva) {
        return 0;
    }
    for (i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        uint32_t vsize = section_size(&s[i]);
        if (rva >= s[i].VirtualAddress &&
            (uint64_t)rva + len <= (uint64_t)s[i].VirtualAddress + vsize) {
            return &s[i];
        }
    }
    return 0;
}

static int rva_is_exec(IMAGE_NT_HEADERS64 *nt, uint32_t rva, uint32_t len)
{
    const IMAGE_SECTION_HEADER *s = section_for_rva(nt, rva, len);
    if (!s) {
        return 0;
    }
    return (s->Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0;
}

/* ------------------------------------------------------------------ */
/* signature / string / reference scanners                             */
/* ------------------------------------------------------------------ */

static uint32_t count_exact_sig(BYTE *base, IMAGE_NT_HEADERS64 *nt)
{
    IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    uint32_t total = 0;
    uint32_t i;

    for (i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        uint32_t vsize = section_size(&s[i]);
        uint32_t j;
        if (!(s[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) || vsize < sizeof(k_exact_sig)) {
            continue;
        }
        for (j = 0; j + sizeof(k_exact_sig) <= vsize; ++j) {
            if (hook_memcmp(base + s[i].VirtualAddress + j, k_exact_sig, sizeof(k_exact_sig)) == 0) {
                ++total;
            }
        }
    }
    return total;
}

/* find an ASCIIZ string in any mapped section, return its RVA or 0 */
static uint32_t find_ascii(BYTE *base, IMAGE_NT_HEADERS64 *nt, const char *text)
{
    IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    size_t len = hook_strlen(text) + 1; /* incl. terminator */
    uint32_t i;

    for (i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        uint32_t vsize = section_size(&s[i]);
        uint32_t j;
        if (vsize < len) {
            continue;
        }
        for (j = 0; j + len <= vsize; ++j) {
            if (hook_memcmp(base + s[i].VirtualAddress + j, text, len) == 0) {
                return s[i].VirtualAddress + j;
            }
        }
    }
    return 0;
}

/* collect REX.W lea <reg>, [rip+disp32] references to target_rva */
static uint32_t find_lea_refs(BYTE *base, IMAGE_NT_HEADERS64 *nt, uint32_t target_rva,
                              uint32_t *out_rvas, uint32_t max_out, uint32_t *found)
{
    IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    uint32_t count = 0;
    uint32_t i;

    *found = 0;
    for (i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        uint32_t vsize = section_size(&s[i]);
        uint32_t j;
        uint32_t sec_rva = s[i].VirtualAddress;

        if (!(s[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) || vsize < 7) {
            continue;
        }
        for (j = 0; j + 7 <= vsize; ++j) {
            BYTE *p = base + sec_rva + j;
            uint8_t b0 = p[0];
            uint8_t modrm;
            int32_t disp;
            int64_t dst;

            if ((b0 & 0xF8) != 0x48 || p[1] != 0x8D) {
                continue; /* REX.W + LEA */
            }
            modrm = p[2];
            if ((modrm & 0xC7) != 0x05) {
                continue; /* mod=00, rm=101 -> RIP-relative */
            }
            disp = *(const int32_t *)(p + 3);
            dst = (int64_t)sec_rva + (int64_t)j + 7 + (int64_t)disp;
            if (dst < 0 || (uint64_t)dst > 0xFFFFFFFFull) {
                continue;
            }
            if ((uint32_t)dst != target_rva) {
                continue;
            }
            ++*found;
            if (count < max_out) {
                out_rvas[count] = sec_rva + j;
            }
            ++count;
        }
    }
    return count;
}

/* ------------------------------------------------------------------ */
/* "normal overturn" physics patch helpers                             */
/* ------------------------------------------------------------------ */

#if defined(ETS2_COACH_HOOK_NORMAL_OVERTURN) || defined(ETS2_HOOK_TEST)

static int phys_is_wild(uint32_t off, const phys_wild_range *wild, uint32_t nwild)
{
    uint32_t i;
    for (i = 0; i < nwild; ++i) {
        if (off >= wild[i].off && off < wild[i].off + wild[i].len) {
            return 1;
        }
    }
    return 0;
}

static uint32_t find_phys_pattern(BYTE *base, IMAGE_NT_HEADERS64 *nt,
                                  const uint8_t *pat, uint32_t len,
                                  const phys_wild_range *wild, uint32_t nwild,
                                  uint32_t *out_rva)
{
    IMAGE_SECTION_HEADER *s = IMAGE_FIRST_SECTION(nt);
    uint32_t count = 0;
    uint32_t first = 0;
    uint32_t i;

    *out_rva = 0;
    for (i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        uint32_t vsize = section_size(&s[i]);
        uint32_t j;

        if (!(s[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) || vsize < len) {
            continue;
        }
        for (j = 0; j + len <= vsize; ++j) {
            BYTE *p = base + s[i].VirtualAddress + j;
            uint32_t k;
            for (k = 0; k < len; ++k) {
                if (phys_is_wild(k, wild, nwild)) {
                    continue;
                }
                if (p[k] != pat[k]) {
                    break;
                }
            }
            if (k == len) {
                if (count == 0) {
                    first = s[i].VirtualAddress + j;
                }
                ++count;
                if (count > 1) {
                    *out_rva = first;
                    return count;
                }
            }
        }
    }
    *out_rva = first;
    return count;
}

static int patch_phys_bytes(BYTE *base, uint32_t rva,
                            const uint8_t *expect, const uint8_t *repl, uint32_t len)
{
    BYTE *p = base + rva;
    DWORD old_prot = 0;
    DWORD tmp_prot = 0;
    uint32_t i;

    if (hook_memcmp(p, expect, len) != 0) {
        return 0;
    }
    if (!VirtualProtect(p, len, PAGE_EXECUTE_READWRITE, &old_prot)) {
        return 0;
    }
    for (i = 0; i < len; ++i) {
        p[i] = repl[i];
    }
    FlushInstructionCache(GetCurrentProcess(), p, len);
    VirtualProtect(p, len, old_prot, &tmp_prot);
    return 1;
}

/* Turn a near jne (0F 85 rel32) into a near jmp (E9 rel32 + NOP). */
static int patch_phys_near_jne_to_jmp(BYTE *base, uint32_t rva)
{
    BYTE *p = base + rva;
    int32_t rel;
    int64_t target;
    int32_t new_rel;
    uint8_t repl[6];
    DWORD old_prot = 0;
    DWORD tmp_prot = 0;
    uint32_t i;

    if (p[0] != 0x0F || p[1] != 0x85) {
        return 0;
    }
    rel = *(const int32_t *)(p + 2);
    target = (int64_t)rva + 6 + (int64_t)rel;
    new_rel = (int32_t)(target - ((int64_t)rva + 5));
    repl[0] = 0xE9;
    repl[1] = (uint8_t)(new_rel & 0xFF);
    repl[2] = (uint8_t)((new_rel >> 8) & 0xFF);
    repl[3] = (uint8_t)((new_rel >> 16) & 0xFF);
    repl[4] = (uint8_t)((new_rel >> 24) & 0xFF);
    repl[5] = 0x90;

    if (!VirtualProtect(p, 6, PAGE_EXECUTE_READWRITE, &old_prot)) {
        return 0;
    }
    for (i = 0; i < 6; ++i) {
        p[i] = repl[i];
    }
    FlushInstructionCache(GetCurrentProcess(), p, 6);
    VirtualProtect(p, 6, old_prot, &tmp_prot);
    return 1;
}

static void apply_physics_core(BYTE *base, physics_result *pr)
{
    IMAGE_NT_HEADERS64 *nt = 0;
    uint32_t rva = 0;
    uint32_t hits = 0;
    uint32_t good = 0;

    hook_memzero(pr, sizeof(*pr));
    if (!image_headers(base, &nt)) {
        pr->state = PHYS_NONE;
        return;
    }

    /* B1: vehicle init assist (bus/heavy) -- mov dl,1 -> mov dl,0. */
    hits = find_phys_pattern(base, nt, k_phys_b1, sizeof(k_phys_b1),
                             k_phys_b1_wild, 1, &rva);
    if (hits == 1) {
        pr->b1.rva = rva + 0x1D;
        pr->b1.orig = base[rva + 0x1D];
        if (base[rva + 0x1C] == 0xB2 && base[rva + 0x1D] == 0x00) {
            pr->b1.state = PS_ALREADY;
            pr->b1.new_value = 0;
        } else if (base[rva + 0x1C] == 0xB2 && base[rva + 0x1D] == 0x01) {
            static const uint8_t one[1] = { 0x01 };
            static const uint8_t zero[1] = { 0x00 };
            if (patch_phys_bytes(base, rva + 0x1D, one, zero, 1)) {
                pr->b1.state = PS_PATCHED;
                pr->b1.new_value = 0;
            } else {
                pr->b1.state = PS_PATCH_FAILED;
            }
        } else {
            pr->b1.state = PS_NOT_FOUND;
        }
    } else {
        pr->b1.state = hits ? PS_AMBIGUOUS : PS_NOT_FOUND;
    }

    /* B2: per-frame righting force for suspension_class bus. */
    hits = find_phys_pattern(base, nt, k_phys_b2, sizeof(k_phys_b2),
                             k_phys_b2_wild, 1, &rva);
    if (hits == 1) {
        pr->b2.rva = rva + 0x11;
        pr->b2.orig = base[rva + 0x11];
        if (base[rva + 0x11] == 0xE9 && base[rva + 0x16] == 0x90) {
            pr->b2.state = PS_ALREADY;
            pr->b2.new_value = 0xE9;
        } else if (base[rva + 0x11] == 0x0F && base[rva + 0x12] == 0x85) {
            if (patch_phys_near_jne_to_jmp(base, rva + 0x11)) {
                pr->b2.state = PS_PATCHED;
                pr->b2.new_value = 0xE9;
            } else {
                pr->b2.state = PS_PATCH_FAILED;
            }
        } else {
            pr->b2.state = PS_NOT_FOUND;
        }
    } else {
        pr->b2.state = hits ? PS_AMBIGUOUS : PS_NOT_FOUND;
    }

    /* B3: g_suspension_auto_reset gate -- je skip -> jmp skip. */
    hits = find_phys_pattern(base, nt, k_phys_b3, sizeof(k_phys_b3),
                             k_phys_b3_wild, 3, &rva);
    if (hits == 1) {
        pr->b3.rva = rva + 0x0E;
        pr->b3.orig = base[rva + 0x0E];
        if (base[rva + 0x0E] == 0xEB) {
            pr->b3.state = PS_ALREADY;
            pr->b3.new_value = 0xEB;
        } else if (base[rva + 0x0E] == 0x74) {
            static const uint8_t je[1] = { 0x74 };
            static const uint8_t jmp[1] = { 0xEB };
            if (patch_phys_bytes(base, rva + 0x0E, je, jmp, 1)) {
                pr->b3.state = PS_PATCHED;
                pr->b3.new_value = 0xEB;
            } else {
                pr->b3.state = PS_PATCH_FAILED;
            }
        } else {
            pr->b3.state = PS_NOT_FOUND;
        }
    } else {
        pr->b3.state = hits ? PS_AMBIGUOUS : PS_NOT_FOUND;
    }

    if (pr->b1.state == PS_PATCHED || pr->b1.state == PS_ALREADY) ++good;
    if (pr->b2.state == PS_PATCHED || pr->b2.state == PS_ALREADY) ++good;
    if (pr->b3.state == PS_PATCHED || pr->b3.state == PS_ALREADY) ++good;
    pr->state = (good == 3) ? PHYS_ALL : (good ? PHYS_PARTIAL : PHYS_NONE);
}

#endif /* normal-overturn physics helpers */

/* ------------------------------------------------------------------ */
/* semantic validation of one lea candidate                            */
/* ------------------------------------------------------------------ */

static int is_call_ending_at(BYTE *base, uint32_t from, uint32_t to)
{
    uint32_t i;

    if (to < from || to - from > 0x100) {
        return 0;
    }
    for (i = from; i + 5 <= to; ++i) {
        if (base[i] == 0xE8 && i + 5 == to) {
            return 1;
        }
    }
    return 0;
}

static int block_refs_string(BYTE *base, uint32_t from, uint32_t to, uint32_t target_rva)
{
    uint32_t i;

    if (to < from || to - from > 0x100) {
        return 0;
    }
    for (i = from; i + 7 <= to; ++i) {
        BYTE *p = base + i;
        if ((p[0] & 0xF8) == 0x48 && p[1] == 0x8D && (p[2] & 0xC7) == 0x05) {
            int32_t disp = *(const int32_t *)(p + 3);
            int64_t dst = (int64_t)i + 7 + (int64_t)disp;
            if (dst == (int64_t)target_rva) {
                return 1;
            }
        }
    }
    return 0;
}

/*
 * Given the RVA of a lea that loads the overturned string, validate the
 * complete known failure branch around it.  Fills r on success.
 */
static int validate_candidate(BYTE *base, IMAGE_NT_HEADERS64 *nt, uint32_t lea_rva,
                              uint32_t fade_rva, hook_result *r)
{
    uint32_t branch_rva;
    uint32_t branch_len;
    uint32_t cmp_rva;
    int64_t je_target;
    const uint8_t *cmp;

    if (lea_rva < 9) {
        return 0;
    }
    /* cmp byte ptr [reg+disp32], 0 immediately precedes the branch:
     *   80 /7 ib  with mod=10 -> 7 bytes
     */
    cmp_rva = lea_rva - 7; /* default for short je (2 bytes) */
    if (!rva_is_exec(nt, lea_rva, 7)) {
        return 0;
    }

    if (base[lea_rva - 2] == 0x74 || base[lea_rva - 2] == 0xEB) {
        /* short je (0x74) or already-patched short jmp (0xEB) */
        branch_rva = lea_rva - 2;
        branch_len = 2;
        cmp_rva = branch_rva - 7;
    } else if (lea_rva >= 6 && base[lea_rva - 6] == 0x0F && base[lea_rva - 5] == 0x84) {
        /* near je rel32 (0F 84 xx xx xx xx) */
        branch_rva = lea_rva - 6;
        branch_len = 6;
        cmp_rva = branch_rva - 7;
    } else if (lea_rva >= 6 && base[lea_rva - 6] == 0xE9 && base[lea_rva - 1] == 0x90) {
        /* already-patched near branch: E9 rel32 + 0x90, same 6 bytes */
        branch_rva = lea_rva - 6;
        branch_len = 6;
        cmp_rva = branch_rva - 7;
    } else {
        return 0;
    }
    if (!rva_is_exec(nt, cmp_rva, 7) || !rva_is_exec(nt, branch_rva, branch_len)) {
        return 0;
    }

    cmp = base + cmp_rva;
    if (cmp[0] != 0x80) {
        return 0;
    }
    if ((cmp[1] >> 6) != 2 || ((cmp[1] >> 3) & 7) != 7) {
        return 0; /* cmp r/m8, imm8 with disp32 */
    }
    if (cmp[6] != 0x00) {
        return 0;
    }

    if (branch_len == 2) {
        int8_t rel = (int8_t)base[branch_rva + 1];
        je_target = (int64_t)branch_rva + 2 + rel;
    } else if (base[branch_rva] == 0x0F) {
        int32_t rel = *(const int32_t *)(base + branch_rva + 2);
        je_target = (int64_t)branch_rva + 6 + rel;
    } else {
        /* already-patched near form: E9 rel32 + 0x90 */
        int32_t rel = *(const int32_t *)(base + branch_rva + 1);
        je_target = (int64_t)branch_rva + 5 + rel;
    }
    if (je_target <= (int64_t)lea_rva + 7 ||
        je_target >= (int64_t)lea_rva + 0x100 ||
        (uint64_t)je_target >= nt->OptionalHeader.SizeOfImage) {
        return 0;
    }
    if (!rva_is_exec(nt, (uint32_t)je_target, 1)) {
        return 0;
    }
    /* the failure block between the branch and its target must end with a
     * call, and must reference the fade string when that string exists */
    if (!is_call_ending_at(base, lea_rva + 7, (uint32_t)je_target)) {
        return 0;
    }
    if (fade_rva && !block_refs_string(base, lea_rva + 7, (uint32_t)je_target, fade_rva)) {
        return 0;
    }

    r->cmp_rva = cmp_rva;
    r->branch_rva = branch_rva;
    r->branch_len = branch_len;
    r->struct_disp = *(const int32_t *)(cmp + 2);
    r->je_target_rva = (uint32_t)je_target;
    r->lea_rva = lea_rva;
    r->orig_byte = base[branch_rva];
    return 1;
}

/* ------------------------------------------------------------------ */
/* core: locate and patch inside a loaded PE image                     */
/* ------------------------------------------------------------------ */

static int apply_core(BYTE *base, hook_result *r)
{
    IMAGE_NT_HEADERS64 *nt = 0;
    uint32_t string_rva;
    uint32_t fade_rva;
    uint32_t refs[8];
    uint32_t ref_count;
    uint32_t refs_total = 0;
    uint32_t i;
    uint32_t valid = 0;
    hook_result cand;

    hook_memzero(r, sizeof(*r));
    r->image_base = (uint64_t)(uintptr_t)base;

    if (!image_headers(base, &nt)) {
        r->state = HS_BAD_IMAGE;
        return r->state;
    }
    r->image_size = nt->OptionalHeader.SizeOfImage;
    r->timestamp = nt->FileHeader.TimeDateStamp;

    string_rva = find_ascii(base, nt, k_overturn_string);
    if (!string_rva) {
        r->state = HS_STRING_NOT_FOUND;
        return r->state;
    }
    r->string_rva = string_rva;
    fade_rva = find_ascii(base, nt, k_fade_string);
    r->fade_rva = fade_rva;

    ref_count = find_lea_refs(base, nt, string_rva, refs, 8, &refs_total);
    r->refs = refs_total;
    if (!ref_count) {
        r->state = HS_REF_NOT_FOUND;
        return r->state;
    }

    /* Validate every distinct reference; exactly one must qualify. */
    for (i = 0; i < ref_count && i < 8; ++i) {
        hook_memzero(&cand, sizeof(cand));
        if (validate_candidate(base, nt, refs[i], fade_rva, &cand)) {
            if (valid == 0) {
                *r = cand;
                r->state = 0;
                r->mode = 1;
                r->image_base = (uint64_t)(uintptr_t)base;
                r->image_size = nt->OptionalHeader.SizeOfImage;
                r->timestamp = nt->FileHeader.TimeDateStamp;
                r->string_rva = string_rva;
                r->fade_rva = fade_rva;
                r->refs = refs_total;
                valid = 1;
            } else {
                /* more than one structural candidate -> refuse */
                r->state = HS_AMBIGUOUS;
                return r->state;
            }
        }
    }
    if (!valid) {
        r->state = HS_REF_NOT_FOUND;
        return r->state;
    }

    r->exact_hits = count_exact_sig(base, nt);
    if (!(r->exact_hits == 1 &&
          hook_memcmp(base + r->cmp_rva, k_exact_sig, sizeof(k_exact_sig)) == 0)) {
        r->mode = 2; /* semantic match on an unknown build */
    }

    /* already patched (by us, another tool, or on disk)? */
    if (r->branch_len == 2 && base[r->branch_rva] == 0xEB) {
        r->state = HS_ALREADY;
        r->orig_byte = 0xEB;
        return r->state;
    }
    if (r->branch_len == 6 && base[r->branch_rva] == 0xE9) {
        r->state = HS_ALREADY;
        r->orig_byte = 0xE9;
        return r->state;
    }

    {
        DWORD old_prot = 0;
        DWORD tmp_prot = 0;
        BYTE *p = base + r->branch_rva;
        int ok;

        ok = VirtualProtect(p, r->branch_len, PAGE_EXECUTE_READWRITE, &old_prot);
        if (!ok) {
            r->state = HS_PATCH_FAILED;
            return r->state;
        }

        if (r->branch_len == 2) {
            p[0] = 0xEB; /* jmp rel8, displacement unchanged */
            r->new_byte = 0xEB;
        } else {
            int32_t new_rel = (int32_t)((int64_t)r->je_target_rva - (int64_t)(r->branch_rva + 5));
            p[0] = 0xE9;
            *(int32_t *)(p + 1) = new_rel;
            p[5] = 0x90; /* pad the 6th byte of the old near je */
            r->new_byte = 0xE9;
        }
        FlushInstructionCache(GetCurrentProcess(), p, r->branch_len);
        VirtualProtect(p, r->branch_len, old_prot, &tmp_prot);

        r->state = HS_PATCHED;
    }
    return r->state;
}

/* ------------------------------------------------------------------ */
/* logging                                                             */
/* ------------------------------------------------------------------ */

static WCHAR g_dll_path[MAX_PATH * 4];
static WCHAR g_log_path[MAX_PATH * 4];
static WCHAR g_off_path[MAX_PATH * 4];
static WCHAR g_host_path[MAX_PATH * 4];
static int g_log_ready;
static hook_result g_hr;
static physics_result g_phys;
static volatile LONG g_lock;

static char *str_append(char *dst, char *end, const char *src)
{
    while (*src && dst < end) {
        *dst++ = *src++;
    }
    if (dst < end) {
        *dst = 0;
    }
    return dst;
}

static char *str_append_w(char *dst, char *end, const WCHAR *src)
{
    while (*src && dst < end) {
        WCHAR c = *src++;
        *dst++ = (c < 0x80) ? (char)c : '?';
    }
    if (dst < end) {
        *dst = 0;
    }
    return dst;
}

static char *str_append_hex(char *dst, char *end, uint64_t v)
{
    char tmp[20];
    int n = 0;
    const char *hex = "0123456789ABCDEF";
    if (v == 0) {
        tmp[n++] = '0';
    }
    while (v) {
        tmp[n++] = hex[(unsigned)(v & 0xF)];
        v >>= 4;
    }
    while (n-- && dst < end) {
        *dst++ = tmp[n];
    }
    if (dst < end) {
        *dst = 0;
    }
    return dst;
}

static char *str_append_dec(char *dst, char *end, uint64_t v)
{
    char tmp[24];
    int n = 0;
    if (v == 0) {
        tmp[n++] = '0';
    }
    while (v) {
        tmp[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n-- && dst < end) {
        *dst++ = tmp[n];
    }
    if (dst < end) {
        *dst = 0;
    }
    return dst;
}

static void build_path_near_dll(WCHAR *dst, const WCHAR *name)
{
    WCHAR *slash = 0;
    WCHAR *p;
    const WCHAR *s;

    for (p = g_dll_path; *p; ++p) {
        if (*p == L'\\' || *p == L'/') {
            slash = p;
        }
    }
    if (!slash) {
        dst[0] = 0;
        return;
    }
    p = dst;
    s = g_dll_path;
    while (s <= slash && (size_t)(p - dst) < (sizeof(g_log_path) / sizeof(WCHAR)) - 40) {
        *p++ = *s++;
    }
    while (*name && (size_t)(p - dst) < (sizeof(g_log_path) / sizeof(WCHAR)) - 1) {
        *p++ = *name++;
    }
    *p = 0;
}

static void build_log_path(void)
{
    g_log_ready = 0;
    if (!g_dll_path[0]) {
        return;
    }
    build_path_near_dll(g_log_path, L"ets2_coach_hook.log");
    build_path_near_dll(g_off_path, L"ets2_coach_hook.off");
    g_log_ready = g_log_path[0] != 0;
}

static int kill_switch_present(void)
{
    if (!g_off_path[0]) {
        return 0;
    }
    return GetFileAttributesW(g_off_path) != INVALID_FILE_ATTRIBUTES;
}

static void log_line(const char *line)
{
    HANDLE f;
    SYSTEMTIME st;
    char buf[1024];
    char *p = buf;
    char *end = buf + sizeof(buf) - 3;
    DWORD written = 0;
    DWORD len;

    if (!g_log_ready) {
        return;
    }
    GetLocalTime(&st);
    p = str_append(p, end, "[");
    p = str_append_dec(p, end, st.wYear);
    p = str_append(p, end, "-");
    if (st.wMonth < 10) p = str_append(p, end, "0");
    p = str_append_dec(p, end, st.wMonth);
    p = str_append(p, end, "-");
    if (st.wDay < 10) p = str_append(p, end, "0");
    p = str_append_dec(p, end, st.wDay);
    p = str_append(p, end, " ");
    if (st.wHour < 10) p = str_append(p, end, "0");
    p = str_append_dec(p, end, st.wHour);
    p = str_append(p, end, ":");
    if (st.wMinute < 10) p = str_append(p, end, "0");
    p = str_append_dec(p, end, st.wMinute);
    p = str_append(p, end, ":");
    if (st.wSecond < 10) p = str_append(p, end, "0");
    p = str_append_dec(p, end, st.wSecond);
    p = str_append(p, end, "] ");
    p = str_append(p, end, line);
    p = str_append(p, end, "\r\n");

    f = CreateFileW(g_log_path, FILE_APPEND_DATA,
                    FILE_SHARE_READ | FILE_SHARE_WRITE, 0,
                    OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    if (f == INVALID_HANDLE_VALUE) {
        return;
    }
    len = (DWORD)(p - buf);
    WriteFile(f, buf, len, &written, 0);
    CloseHandle(f);
}

static const char *state_name(uint32_t state)
{
    switch (state) {
    case HS_PATCHED: return "PATCHED";
    case HS_ALREADY: return "ALREADY_PATCHED";
    case HS_STRING_NOT_FOUND: return "STRING_NOT_FOUND";
    case HS_REF_NOT_FOUND: return "REFERENCE_NOT_FOUND";
    case HS_AMBIGUOUS: return "AMBIGUOUS_REFERENCE";
    case HS_BAD_IMAGE: return "BAD_IMAGE";
    case HS_PATCH_FAILED: return "PATCH_FAILED";
    case HS_BAD_HOST: return "BAD_HOST";
    case HS_DISABLED: return "DISABLED_BY_FLAG";
    default: return "NOT_RUN";
    }
}

#if defined(ETS2_COACH_HOOK_NORMAL_OVERTURN)
static const char *patch_state_name(uint32_t state)
{
    switch (state) {
    case PS_PATCHED: return "PATCHED";
    case PS_ALREADY: return "ALREADY_PATCHED";
    case PS_NOT_FOUND: return "NOT_FOUND";
    case PS_AMBIGUOUS: return "AMBIGUOUS";
    case PS_PATCH_FAILED: return "PATCH_FAILED";
    default: return "NOT_RUN";
    }
}

static const char *physics_state_name(uint32_t state)
{
    switch (state) {
    case PHYS_ALL: return "ALL_PATCHED";
    case PHYS_PARTIAL: return "PARTIAL";
    case PHYS_NONE: return "NONE";
    default: return "NOT_RUN";
    }
}
#endif

static void log_result(const char *event, uint32_t sdk_version)
{
    char line[768];
    char *p;
    char *end = line + sizeof(line) - 1;

    if (!g_log_ready) {
        return;
    }
    p = line;
    p = str_append(p, end, "event=");
    p = str_append(p, end, event);
    p = str_append(p, end, " sdk_version=");
    p = str_append_dec(p, end, sdk_version);
    p = str_append(p, end, " version=" HOOK_VERSION);
    log_line(line);

    p = line;
    p = str_append(p, end, "variant=" HOOK_VARIANT);
    log_line(line);

    p = line;
    p = str_append(p, end, "image base=0x");
    p = str_append_hex(p, end, g_hr.image_base);
    p = str_append(p, end, " size=0x");
    p = str_append_hex(p, end, g_hr.image_size);
    p = str_append(p, end, " timestamp=0x");
    p = str_append_hex(p, end, g_hr.timestamp);
    log_line(line);

    p = line;
    p = str_append(p, end, "host=");
    p = str_append_w(p, end, g_host_path);
    log_line(line);

    p = line;
    p = str_append(p, end, "overturn_string_rva=0x");
    p = str_append_hex(p, end, g_hr.string_rva);
    p = str_append(p, end, " fade_string_rva=0x");
    p = str_append_hex(p, end, g_hr.fade_rva);
    p = str_append(p, end, " lea_refs=");
    p = str_append_dec(p, end, g_hr.refs);
    log_line(line);

    p = line;
    p = str_append(p, end, "cmp_rva=0x");
    p = str_append_hex(p, end, g_hr.cmp_rva);
    p = str_append(p, end, " struct_disp=0x");
    p = str_append_hex(p, end, (uint32_t)g_hr.struct_disp);
    p = str_append(p, end, " branch_rva=0x");
    p = str_append_hex(p, end, g_hr.branch_rva);
    p = str_append(p, end, " branch_len=");
    p = str_append_dec(p, end, g_hr.branch_len);
    log_line(line);

    p = line;
    p = str_append(p, end, "je_target_rva=0x");
    p = str_append_hex(p, end, g_hr.je_target_rva);
    p = str_append(p, end, " orig=0x");
    p = str_append_hex(p, end, g_hr.orig_byte);
    p = str_append(p, end, " new=0x");
    p = str_append_hex(p, end, g_hr.new_byte);
    p = str_append(p, end, " exact_sig_hits=");
    p = str_append_dec(p, end, g_hr.exact_hits);
    p = str_append(p, end, " mode=");
    p = str_append_dec(p, end, g_hr.mode);
    log_line(line);

    p = line;
    p = str_append(p, end, "RESULT: ");
    p = str_append(p, end, state_name(g_hr.state));
    log_line(line);

#if defined(ETS2_COACH_HOOK_NORMAL_OVERTURN)
    p = line;
    p = str_append(p, end, "physics_b1: ");
    p = str_append(p, end, patch_state_name(g_phys.b1.state));
    p = str_append(p, end, " rva=0x");
    p = str_append_hex(p, end, g_phys.b1.rva);
    p = str_append(p, end, " orig=0x");
    p = str_append_hex(p, end, g_phys.b1.orig);
    p = str_append(p, end, " new=0x");
    p = str_append_hex(p, end, g_phys.b1.new_value);
    log_line(line);

    p = line;
    p = str_append(p, end, "physics_b2: ");
    p = str_append(p, end, patch_state_name(g_phys.b2.state));
    p = str_append(p, end, " rva=0x");
    p = str_append_hex(p, end, g_phys.b2.rva);
    p = str_append(p, end, " orig=0x");
    p = str_append_hex(p, end, g_phys.b2.orig);
    p = str_append(p, end, " new=0x");
    p = str_append_hex(p, end, g_phys.b2.new_value);
    log_line(line);

    p = line;
    p = str_append(p, end, "physics_b3: ");
    p = str_append(p, end, patch_state_name(g_phys.b3.state));
    p = str_append(p, end, " rva=0x");
    p = str_append_hex(p, end, g_phys.b3.rva);
    p = str_append(p, end, " orig=0x");
    p = str_append_hex(p, end, g_phys.b3.orig);
    p = str_append(p, end, " new=0x");
    p = str_append_hex(p, end, g_phys.b3.new_value);
    log_line(line);

    p = line;
    p = str_append(p, end, "physics_result: ");
    p = str_append(p, end, physics_state_name(g_phys.state));
    log_line(line);
#endif
}

/* ------------------------------------------------------------------ */
/* host checks                                                         */
/* ------------------------------------------------------------------ */

static int name_is_game(const WCHAR *path)
{
    const WCHAR *base = path;
    const WCHAR *p;
    const WCHAR *want = L"eurotrucks2.exe";
    size_t n = 0;
    size_t want_len = 0;

    for (p = path; *p; ++p) {
        if (*p == L'\\' || *p == L'/') {
            base = p + 1;
        }
    }
    while (want[want_len]) {
        ++want_len;
    }
    while (base[n]) {
        ++n;
    }
    if (n != want_len) {
        return 0;
    }
    for (n = 0; n < want_len; ++n) {
        WCHAR a = base[n];
        WCHAR b = want[n];
        if (a >= L'A' && a <= L'Z') {
            a = (WCHAR)(a - L'A' + L'a');
        }
        if (b >= L'A' && b <= L'Z') {
            b = (WCHAR)(b - L'A' + L'a');
        }
        if (a != b) {
            return 0;
        }
    }
    return 1;
}

static int host_is_game(void)
{
    WCHAR path[MAX_PATH * 4];
    DWORD n;
    HMODULE exe = GetModuleHandleW(0);
    if (!exe) {
        return 0;
    }
    n = GetModuleFileNameW(0, path, (DWORD)(sizeof(path) / sizeof(WCHAR)));
    if (!n || n >= (DWORD)(sizeof(path) / sizeof(WCHAR))) {
        return 0;
    }
    path[n] = 0;
    return name_is_game(path);
}

static void ensure_patch(void)
{
    if (InterlockedCompareExchange(&g_lock, 1, 0) != 0) {
        while (InterlockedCompareExchange(&g_lock, 2, 2) != 2) {
            Sleep(0);
        }
        return;
    }

    hook_memzero(&g_hr, sizeof(g_hr));
    hook_memzero(&g_phys, sizeof(g_phys));
    g_host_path[0] = 0;
    {
        DWORD n = GetModuleFileNameW(0, g_host_path,
                                     (DWORD)(sizeof(g_host_path) / sizeof(WCHAR)));
        if (n >= (DWORD)(sizeof(g_host_path) / sizeof(WCHAR))) {
            g_host_path[0] = 0;
        } else {
            g_host_path[n] = 0;
        }
    }
    if (!host_is_game()) {
        g_hr.state = HS_BAD_HOST;
    } else if (kill_switch_present()) {
        g_hr.state = HS_DISABLED;
    } else {
        HMODULE exe = GetModuleHandleW(0);
        apply_core((BYTE *)exe, &g_hr);
#if defined(ETS2_COACH_HOOK_NORMAL_OVERTURN)
        /* Only add the physics patches when the job-failure bypass is
         * present; otherwise a normal overturn could still fail the job. */
        if (g_hr.state == HS_PATCHED || g_hr.state == HS_ALREADY) {
            apply_physics_core((BYTE *)exe, &g_phys);
        } else {
            g_phys.state = PHYS_NONE;
        }
#endif
    }
    InterlockedExchange(&g_lock, 2);
}

/* ------------------------------------------------------------------ */
/* DLL entry and SDK exports                                           */
/* ------------------------------------------------------------------ */

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DWORD n;
        g_dll_path[0] = 0;
        n = GetModuleFileNameW(module, g_dll_path, (DWORD)(sizeof(g_dll_path) / sizeof(WCHAR)));
        if (n && n < (DWORD)(sizeof(g_dll_path) / sizeof(WCHAR))) {
            g_dll_path[n] = 0;
        }
        DisableThreadLibraryCalls(module);
        build_log_path();
#ifndef ETS2_HOOK_TEST
        if (host_is_game()) {
            ensure_patch();
            log_result("dllmain", 0);
        } else {
            g_hr.state = HS_BAD_HOST;
        }
#endif
    }
    return TRUE;
}

/* SCS telemetry SDK plugin entry points. The game resolves these by name
 * and keeps the DLL when at least one pair is present.  We only need the
 * telemetry pair; returning SCS_RESULT_ok (0) keeps the plugin loaded. */
HOOK_EXPORT unsigned int scs_telemetry_init(unsigned int version, const void *params)
{
    (void)params;
#ifndef ETS2_HOOK_TEST
    ensure_patch();
    log_result("scs_telemetry_init", version);
#endif
    return 0;
}

HOOK_EXPORT void scs_telemetry_shutdown(void)
{
#ifndef ETS2_HOOK_TEST
    log_line("scs_telemetry_shutdown");
#endif
}

#ifdef ETS2_HOOK_TEST
/* Offline self-test: run the exact production scanner/patcher against a
 * caller-supplied, section-mapped PE image (read/write memory). */
HOOK_EXPORT uint32_t ets2_hook_test_apply(void *image, hook_result *out)
{
    hook_result r;
    apply_core((BYTE *)image, &r);
    if (out) {
        *out = r;
    }
    return r.state;
}

HOOK_EXPORT uint32_t ets2_hook_test_struct_size(void)
{
    return (uint32_t)sizeof(hook_result);
}

HOOK_EXPORT uint32_t ets2_hook_test_apply_physics(void *image, physics_result *out)
{
    physics_result r;
    apply_physics_core((BYTE *)image, &r);
    if (out) {
        *out = r;
    }
    return r.state;
}

HOOK_EXPORT uint32_t ets2_hook_test_physics_struct_size(void)
{
    return (uint32_t)sizeof(physics_result);
}
#endif
