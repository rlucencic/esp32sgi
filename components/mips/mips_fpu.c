/*
 * The R3010 floating point accelerator on coprocessor 1, from [R30xx]
 * chapter 8 and Appendix A: single and double IEEE 754 in 16 register pairs
 * (a double's low word in the even register), FCR0 (Imp/Rev), FCR31 (C,
 * UnImp, Cause, Enables, Flags, RM); MIPS I's operations (ADD, SUB, MUL,
 * DIV, ABS, MOV, NEG, CVT.S/D/W, C.cond).
 *
 * What the hardware computes, the host computes in the same format under
 * the same rounding mode (C99 <fenv.h>; volatile operands so the compiler
 * can't fold or move them across the mode change), its exception flags
 * read back. What the R3010 leaves to software ([R30xx] ch. 8: "the
 * unimplemented trap whenever an operation should produce any IEEE
 * exception or exceptional result other than inexact and overflow"; it
 * neither accepts nor produces denormalized numbers or NaNs; converting an
 * out-of-range value to an integer) sets UnImp: the destination is left
 * alone and the interrupt raised for the kernel's emulator. Overflow and
 * inexact it handles: the rounded result (an infinity or the largest
 * number by the rounding mode), Cause, and a trap instead when enabled.
 *
 * Its exceptions are an interrupt (the IP12's Int0): taken at once while
 * enabled, EPC then at the instruction so the emulator can redo it
 * ([R30xx] ch. 8), else pending until software clears FCR31's Cause.
 */
#include <fenv.h>
#include <math.h>
#include <string.h>
#include "mips_internal.h"

/* (GCC ignores "#pragma STDC FENV_ACCESS": built with -frounding-math, and
   the operands volatile) */

#define FS(i)       (((i) >> 11) & 31)
#define FT(i)       (((i) >> 16) & 31)
#define FD(i)       (((i) >> 6) & 31)

/* FCR31's exception bits (in Cause at 12, Enables at 7, Flags at 2) */
enum { X_I = 1, X_U = 2, X_O = 4, X_Z = 8, X_V = 16 };

#define FCR31_WRITABLE  0x0083FFFFu

/* Late-result counts ([R30xx] table 13.1) */
enum { LAT_ADD = 1, LAT_MUL_S = 3, LAT_MUL_D = 4, LAT_DIV_S = 11, LAT_DIV_D = 18, LAT_CVT = 1, LAT_CVT_W = 2 };

void mips_fpu_update_line(mips_t *m)
{
    uint32_t cause = (m->fcr31 >> 12) & 31, enables = (m->fcr31 >> 7) & 31;
    m->fpu_line = ((cause & enables) || (m->fcr31 & MIPS_FCR31_UNIMP)) ? 1 : 0;
}

/* The interrupt now if it's enabled: EPC at this instruction */
static void signal(mips_t *m)
{
    mips_fpu_update_line(m);
    uint32_t bit = 0x400u << (m->model.fpu_irq & 7);
    if (m->fpu_line && (m->status & MIPS_SR_IEC) && (m->status & bit)) {
        mips_exception(m, MIPS_EXC_INT, false);
    }
}

static void unimplemented(mips_t *m, uint32_t exc)
{
    m->fcr31 = (m->fcr31 & ~MIPS_FCR31_CAUSE) | MIPS_FCR31_UNIMP | (exc & 31) << 12;
    signal(m);
}

/* ---- Values ---- */

static inline float f32(uint32_t w)
{
    float f;
    memcpy(&f, &w, 4);
    return f;
}

static inline uint32_t w32(float f)
{
    uint32_t w;
    memcpy(&w, &f, 4);
    return w;
}

static inline uint64_t get64(const mips_t *m, int r)
{
    return (uint64_t)m->fpr[r | 1] << 32 | m->fpr[r & ~1];
}

static inline void set64(mips_t *m, int r, uint64_t v)
{
    m->fpr[r & ~1] = (uint32_t)v;
    m->fpr[r | 1] = (uint32_t)(v >> 32);
}

static inline double f64(uint64_t w)
{
    double d;
    memcpy(&d, &w, 8);
    return d;
}

static inline uint64_t w64(double d)
{
    uint64_t w;
    memcpy(&w, &d, 8);
    return w;
}

/* Operands the R3010 won't take: NaNs and denormalized numbers */
static inline bool bad_s(uint32_t w)
{
    uint32_t e = (w >> 23) & 0xFF, f = w & 0x7FFFFF;
    return (e == 0xFF && f) || (e == 0 && f);
}

static inline bool bad_d(uint64_t w)
{
    uint32_t e = (uint32_t)(w >> 52) & 0x7FF;
    uint64_t f = w & 0xFFFFFFFFFFFFFull;
    return (e == 0x7FF && f) || (e == 0 && f);
}

static inline bool denormal_s(uint32_t w)
{
    return ((w >> 23) & 0xFF) == 0 && (w & 0x7FFFFF);
}

static inline bool denormal_d(uint64_t w)
{
    return ((w >> 52) & 0x7FF) == 0 && (w & 0xFFFFFFFFFFFFFull);
}

static const int ROUND[4] = { FE_TONEAREST, FE_TOWARDZERO, FE_UPWARD, FE_DOWNWARD };

static int begin(const mips_t *m)
{
    int saved = fegetround();
    fesetround(ROUND[m->fcr31 & 3]);
    feclearexcept(FE_ALL_EXCEPT);
    return saved;
}

/* The host's exceptions since begin() as FCR31 bits; the mode restored */
static uint32_t end(int saved)
{
    int f = fetestexcept(FE_ALL_EXCEPT);
    fesetround(saved);
    return ((f & FE_INEXACT) ? X_I : 0) | ((f & FE_UNDERFLOW) ? X_U : 0) | ((f & FE_OVERFLOW) ? X_O : 0) |
           ((f & FE_DIVBYZERO) ? X_Z : 0) | ((f & FE_INVALID) ? X_V : 0);
}

/* A result: UnImp for what the R3010 leaves to software, a trap for an
 * enabled overflow or inexact, else written; false: not written
 */
static bool finish(mips_t *m, uint32_t exc)
{
    if (exc & (X_U | X_Z | X_V)) {
        unimplemented(m, exc);
        return false;
    }
    if (exc & X_O) {
        exc |= X_I;
    }
    m->fcr31 = (m->fcr31 & ~(MIPS_FCR31_CAUSE | MIPS_FCR31_UNIMP)) | exc << 12;
    if (exc & (m->fcr31 >> 7) & 31) {
        signal(m);
        return false;
    }
    m->fcr31 |= exc << 2;
    return true;
}

/* ---- Operations ---- */

static void op_s(mips_t *m, uint32_t insn)
{
    int fn = (int)(insn & 63), fs = (int)FS(insn), ft = (int)FT(insn), fd = (int)FD(insn);
    uint32_t a = m->fpr[fs], b = m->fpr[ft];
    if (fn == 6) {                      /* MOV.S: the bits, no exceptions */
        m->fpr[fd] = a;
        return;
    }
    bool two = fn <= 3 || fn >= 0x30;
    if (bad_s(a) || (two && bad_s(b))) {
        unimplemented(m, 0);
        return;
    }
    volatile float x = f32(a), y = f32(b);
    switch (fn) {
    case 0: case 1: case 2: case 3: {   /* ADD, SUB, MUL, DIV */
        int saved = begin(m);
        volatile float r = fn == 0 ? x + y : fn == 1 ? x - y : fn == 2 ? x * y : x / y;
        uint32_t exc = end(saved);
        uint32_t w = w32(r);
        if (denormal_s(w)) {
            exc |= X_U;
        }
        m->fpu_ready = m->clk + (fn == 2 ? LAT_MUL_S : fn == 3 ? LAT_DIV_S : LAT_ADD);
        if (finish(m, exc)) {
            m->fpr[fd] = w;
        }
        return;
    }
    case 5:                             /* ABS */
        if (finish(m, 0)) {
            m->fpr[fd] = a & 0x7FFFFFFFu;
        }
        return;
    case 7:                             /* NEG */
        if (finish(m, 0)) {
            m->fpr[fd] = a ^ 0x80000000u;
        }
        return;
    case 0x21: {                        /* CVT.D.S: exact */
        double d = x;
        if (finish(m, 0)) {
            set64(m, fd, w64(d));
        }
        m->fpu_ready = m->clk + LAT_CVT;
        return;
    }
    case 0x24: {                        /* CVT.W.S */
        int saved = begin(m);
        volatile float r = nearbyintf(x);
        uint32_t exc = end(saved) & X_I;
        if (r != x) {
            exc |= X_I;
        }
        m->fpu_ready = m->clk + LAT_CVT;
        if (!(r >= -2147483648.0f && r < 2147483648.0f)) {
            unimplemented(m, X_V);      /* (out of range: the emulator's) */
            return;
        }
        if (finish(m, exc)) {
            m->fpr[fd] = (uint32_t)(int32_t)r;
        }
        return;
    }
    default:
        if (fn >= 0x30) {               /* C.cond.S: operands ordered here (no NaNs get this far) */
            bool lt = x < y, eq = x == y;
            bool c = ((fn & 4) && lt) || ((fn & 2) && eq);
            m->fcr31 = (m->fcr31 & ~(MIPS_FCR31_CAUSE | MIPS_FCR31_UNIMP | MIPS_FCR31_C)) |
                       (c ? MIPS_FCR31_C : 0);
            return;
        }
        unimplemented(m, 0);            /* CVT.S.S and the unassigned functions */
        return;
    }
}

static void op_d(mips_t *m, uint32_t insn)
{
    int fn = (int)(insn & 63), fs = (int)FS(insn), ft = (int)FT(insn), fd = (int)FD(insn);
    uint64_t a = get64(m, fs), b = get64(m, ft);
    if (fn == 6) {                      /* MOV.D */
        set64(m, fd, a);
        return;
    }
    bool two = fn <= 3 || fn >= 0x30;
    if (bad_d(a) || (two && bad_d(b))) {
        unimplemented(m, 0);
        return;
    }
    volatile double x = f64(a), y = f64(b);
    switch (fn) {
    case 0: case 1: case 2: case 3: {
        int saved = begin(m);
        volatile double r = fn == 0 ? x + y : fn == 1 ? x - y : fn == 2 ? x * y : x / y;
        uint32_t exc = end(saved);
        uint64_t w = w64(r);
        if (denormal_d(w)) {
            exc |= X_U;
        }
        m->fpu_ready = m->clk + (fn == 2 ? LAT_MUL_D : fn == 3 ? LAT_DIV_D : LAT_ADD);
        if (finish(m, exc)) {
            set64(m, fd, w);
        }
        return;
    }
    case 5:
        if (finish(m, 0)) {
            set64(m, fd, a & 0x7FFFFFFFFFFFFFFFull);
        }
        return;
    case 7:
        if (finish(m, 0)) {
            set64(m, fd, a ^ 0x8000000000000000ull);
        }
        return;
    case 0x20: {                        /* CVT.S.D */
        int saved = begin(m);
        volatile float r = (float)x;
        uint32_t exc = end(saved);
        uint32_t w = w32(r);
        if (denormal_s(w)) {
            exc |= X_U;
        }
        m->fpu_ready = m->clk + LAT_CVT;
        if (finish(m, exc)) {
            m->fpr[fd] = w;
        }
        return;
    }
    case 0x24: {                        /* CVT.W.D */
        int saved = begin(m);
        volatile double r = nearbyint(x);
        uint32_t exc = end(saved) & X_I;
        if (r != x) {
            exc |= X_I;
        }
        m->fpu_ready = m->clk + LAT_CVT;
        if (!(r >= -2147483648.0 && r <= 2147483647.0)) {
            unimplemented(m, X_V);
            return;
        }
        if (finish(m, exc)) {
            m->fpr[fd] = (uint32_t)(int32_t)r;
        }
        return;
    }
    default:
        if (fn >= 0x30) {
            bool lt = x < y, eq = x == y;
            bool c = ((fn & 4) && lt) || ((fn & 2) && eq);
            m->fcr31 = (m->fcr31 & ~(MIPS_FCR31_CAUSE | MIPS_FCR31_UNIMP | MIPS_FCR31_C)) |
                       (c ? MIPS_FCR31_C : 0);
            return;
        }
        unimplemented(m, 0);
        return;
    }
}

static void op_w(mips_t *m, uint32_t insn)
{
    int fn = (int)(insn & 63), fs = (int)FS(insn), fd = (int)FD(insn);
    volatile int32_t v = (int32_t)m->fpr[fs];
    if (fn == 0x20) {                   /* CVT.S.W */
        int saved = begin(m);
        volatile float r = (float)v;
        uint32_t exc = end(saved) & X_I;
        m->fpu_ready = m->clk + LAT_CVT_W;
        if (finish(m, exc)) {
            m->fpr[fd] = w32(r);
        }
    } else if (fn == 0x21) {            /* CVT.D.W: exact */
        double r = v;
        m->fpu_ready = m->clk + LAT_CVT_W;
        if (finish(m, 0)) {
            set64(m, fd, w64(r));
        }
    } else {
        unimplemented(m, 0);
    }
}

void mips_fpu_cop1(mips_t *m, uint32_t insn)
{
    uint32_t rs = (insn >> 21) & 31, rt = FT(insn);
    int fs = (int)FS(insn);
    if (m->clk <= m->fpu_ready) {
        m->clk = m->fpu_ready + 1;      /* (interlocked) */
    }
    switch (rs) {
    case 0x00:                          /* MFC1 */
#ifdef MIPS_III
        if (m->model.mips3) {
            mips_set_reg(m, (int)rt, m->fpr[fs]);
            return;
        }
#endif
        m->nld_reg = (uint8_t)rt;
        m->nld_val = m->fpr[fs];
        return;
    case 0x02: {                        /* CFC1 */
        uint32_t v = fs == 0 ? m->model.fcr0 : fs == 31 ? m->fcr31 : 0;
#ifdef MIPS_III
        if (m->model.mips3) {
            mips_set_reg(m, (int)rt, v);
            return;
        }
#endif
        m->nld_reg = (uint8_t)rt;
        m->nld_val = v;
        return;
    }
    case 0x04:                          /* MTC1 */
        m->fpr[fs] = m->r[rt];
        return;
    case 0x06:                          /* CTC1: FCR31 (FCR0 is read only) */
        if (fs == 31) {
            /* an enabled Cause written raises the interrupt: taken after
               this instruction, as any interrupt */
            m->fcr31 = m->r[rt] & FCR31_WRITABLE;
            mips_fpu_update_line(m);
        }
        return;
    case 0x10:
        op_s(m, insn);
        return;
    case 0x11:
        op_d(m, insn);
        return;
    case 0x14:
        op_w(m, insn);
        return;
    default:
        unimplemented(m, 0);
        return;
    }
}
