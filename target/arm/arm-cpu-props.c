/*
 * ARM CPU feature property definitions.
 *
 * Maps ID-register fields described in cpu-idregs.inc.h to user-facing
 * QOM properties.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qapi/visitor.h"
#include "qemu/typedefs.h"
#include "qom/object.h"
#include "cpu.h"
#include "cpu-features.h"
#include "arm-cpu-props.h"
#include "cpu-idregs.h"
#include "arm-cpu-models.h"
#include "qobject/qlist.h"


#define ARM_SINGLE_FIELD_PROP(prop_name, _type, reg, fld) \
    { .name = (prop_name), .type = ARM_PROP_##_type, \
      .u.field = ARM_FIELD_IDX(reg, fld) }

#define ARM_SINGLE_FIELD_PROP_GS(prop_name, _type, reg, fld, _get, _set) \
    { .name = (prop_name), .type = ARM_PROP_##_type, \
      .u.field = ARM_FIELD_IDX(reg, fld),            \
      .get = _get,                                   \
      .set = _set }

#define ARM_FRAC_PROP(prop_name, base_reg, base_fld, frac_reg, frac_fld, valid_vals) \
    { .name = (prop_name), .type = ARM_PROP_FRACTIONAL,                  \
      .u.frac.base_field = ARM_FIELD_IDX(base_reg, base_fld),            \
      .u.frac.frac_field = ARM_FIELD_IDX(frac_reg, frac_fld),            \
      .u.frac.vals = valid_vals }

#define ARM_FRAC_PROP_GS(prop_name, b_reg, b_fld, f_reg, f_fld, valid_vals, _get, _set) \
      { .name = (prop_name), .type = ARM_PROP_FRACTIONAL,                 \
        .u.frac.base_field = ARM_FIELD_IDX(b_reg, b_fld),                 \
        .u.frac.frac_field = ARM_FIELD_IDX(f_reg, f_fld),                 \
        .u.frac.vals = valid_vals,                                        \
        .get = _get,                                                      \
        .set = _set }

#define ARM_COMPOSITE_PROP(prop_name, sub_props, _get)                   \
    { .name = (prop_name), .type = ARM_PROP_COMPOSITE,                   \
      .u.comp_sub_props = sub_props,                                      \
      .get = _get }

#define ARM_COMPOSITE_PROP_GS(prop_name, sub_props, _get, _set)          \
    { .name = (prop_name), .type = ARM_PROP_COMPOSITE,                   \
      .u.comp_sub_props = sub_props,                                     \
      .get = _get,                                                       \
      .set = _set }

#define ARM_CUSTOM_PROP(prop_name, _custom_type, _get, _set, _reset, _gsv) \
    { .name = (prop_name), .type = ARM_PROP_CUSTOM,                      \
      .u.custom_type = (_custom_type),                                   \
      .get = _get,                                                       \
      .set = _set,                                                       \
      .reset = _reset,                                                   \
      .get_supported_values = _gsv }

static void arm_composite_set_internal(ARMCPU *cpu,
                                       const ArmCpuPropDesc *p,
                                       bool val,
                                       const char *name,
                                       Error **errp);

static void pauth_set(ARMCPU *cpu, Visitor *v, const char *name, Error **errp)
{
    bool val;
    ERRP_GUARD();

    if (!visit_type_bool(v, name, &val, errp)) {
        return;
    }

    arm_composite_set_internal(cpu, arm_find_prop(name), val, name, errp);
    if (*errp) {
        error_prepend(errp, "Property '%s': ", name);
        return;
    }

    cpu->prop_pauth = val;
}

/*
 * Bank index in cpu->ccsidr[]: (level - 1) * 2 | InD.
 */
#define CACHE_BANK(level, is_icache) (((level) - 1) * 2 | !!(is_icache))

/*
 * CCSIDR_EL1 field accessors. The legacy and CCIDX encodings live at
 * different bit positions; KVM forces legacy encodings, so use that.
 */
static void ccsidr_sets_get(ARMCPU *cpu, int level, bool is_icache,
                            Visitor *v, const char *name, Error **errp)
{
    uint64_t r = cpu->ccsidr[CACHE_BANK(level, is_icache)];
    uint64_t val = FIELD_EX64(r, CCSIDR_EL1, NUMSETS) + 1;

    if (val == 1) {
        val = 0;
    }

    visit_type_uint64(v, name, &val, errp);
}

static void ccsidr_sets_set(ARMCPU *cpu, int level, bool is_icache,
                            Visitor *v, const char *name, Error **errp)
{
    uint64_t val;
    uint64_t *r;

    if (!visit_type_uint64(v, name, &val, errp)) {
        return;
    }
    r = &cpu->ccsidr[CACHE_BANK(level, is_icache)];

    assert(val > 0);

    *r = FIELD_DP64(*r, CCSIDR_EL1, NUMSETS, val - 1);
}

static uint64_t ccsidr_sets_get_max(const ARMISARegisters *host_isar)
{
    return 1ULL << R_CCSIDR_EL1_NUMSETS_LENGTH;
}

static uint64_t ccsidr_associativity_get_max(const ARMISARegisters *host_isar)
{
    return 1ULL << R_CCSIDR_EL1_ASSOCIATIVITY_LENGTH;
}

static uint64_t ccsidr_linesize_get_max(const ARMISARegisters *host_isar)
{
    return 1ULL << (((1U << R_CCSIDR_EL1_LINESIZE_LENGTH) - 1) + 4); /* 2048 bytes */
}

static uint64_t ccsidr_linesize_get_min(const ARMISARegisters *host_isar)
{
    uint64_t host_IMinLine;
    uint64_t host_DMinLine;

    arm_idreg_field_read(host_isar, ARM_FIELD_CTR_EL0_IMINLINE, &host_IMinLine);
    arm_idreg_field_read(host_isar, ARM_FIELD_CTR_EL0_DMINLINE, &host_DMinLine);

    /*
     * ccsidr_linesize_{get,set} are in unit of bytes.
     * CTR_EL0.{IminLine,DminLine} is represented as log2(bytes / 4)
     */
    return 1ULL << (MAX(host_IMinLine, host_DMinLine) + 2);
}

static void ccsidr_sets_get_supported_values(const ArmCpuPropDesc *prop,
                                             const ARMISARegisters *host_isar,
                                             QList *out)
{
    qlist_append_str(out, g_strdup_printf("0-%" PRIu64,
                                                        ccsidr_sets_get_max(host_isar)));
}

static void ccsidr_associativity_get(ARMCPU *cpu, int level, bool is_icache,
                                     Visitor *v, const char *name,
                                     Error **errp)
{
    uint64_t r = cpu->ccsidr[CACHE_BANK(level, is_icache)];
    uint64_t val = FIELD_EX64(r, CCSIDR_EL1, ASSOCIATIVITY) + 1;

    visit_type_uint64(v, name, &val, errp);
}

static void ccsidr_associativity_set(ARMCPU *cpu, int level, bool is_icache,
                                     Visitor *v, const char *name,
                                     Error **errp)
{
    uint64_t val;
    uint64_t *r;

    if (!visit_type_uint64(v, name, &val, errp)) {
        return;
    }
    r = &cpu->ccsidr[CACHE_BANK(level, is_icache)];

    assert(val > 0);

    *r = FIELD_DP64(*r, CCSIDR_EL1, ASSOCIATIVITY, val - 1);
}

static void ccsidr_associativity_get_supported_values(const ArmCpuPropDesc *prop,
                                                      const ARMISARegisters *host_isar,
                                                      QList *out)
{
    qlist_append_str(out, g_strdup_printf("0-%" PRIu64,
        ccsidr_associativity_get_max(host_isar)));
}

static void ccsidr_linesize_get(ARMCPU *cpu, int level, bool is_icache,
                                Visitor *v, const char *name, Error **errp)
{
    uint64_t r = cpu->ccsidr[CACHE_BANK(level, is_icache)];
    uint64_t enc = FIELD_EX64(r, CCSIDR_EL1, LINESIZE);
    uint64_t val = 1ULL << (enc + 4);
    visit_type_uint64(v, name, &val, errp);
}

static void ccsidr_linesize_set(ARMCPU *cpu, int level, bool is_icache,
                                Visitor *v, const char *name, Error **errp)
{
    uint64_t val;
    uint64_t enc;
    uint64_t *r;

    if (!visit_type_uint64(v, name, &val, errp)) {
        return;
    }
    /* Linesize is encoded as log2(bytes) - 4. */
    enc = ctz64(val) - 4;
    r = &cpu->ccsidr[CACHE_BANK(level, is_icache)];
    *r = FIELD_DP64(*r, CCSIDR_EL1, LINESIZE, enc);
}

static void ccsidr_linesize_get_supported_values(const ArmCpuPropDesc *prop,
                                                  const ARMISARegisters *host_isar,
                                                  QList *out)
{
    qlist_append_str(out, g_strdup_printf("%" PRIu64 "-%" PRIu64,
                                        ccsidr_linesize_get_min(host_isar),
                                        ccsidr_linesize_get_max(host_isar)));
}

static void ccsidr_sets_reset(ARMCPU *cpu, int level, bool is_icache)
{
    uint64_t *r = &cpu->ccsidr[CACHE_BANK(level, is_icache)];
    *r = FIELD_DP64(*r, CCSIDR_EL1, NUMSETS, 0);
}

static void ccsidr_associativity_reset(ARMCPU *cpu, int level, bool is_icache)
{
    uint64_t *r = &cpu->ccsidr[CACHE_BANK(level, is_icache)];
    *r = FIELD_DP64(*r, CCSIDR_EL1, ASSOCIATIVITY, 0);
}

static void ccsidr_linesize_reset(ARMCPU *cpu, int level, bool is_icache)
{
    uint64_t *r = &cpu->ccsidr[CACHE_BANK(level, is_icache)];
    *r = FIELD_DP64(*r, CCSIDR_EL1, LINESIZE, 0);
}

/*
 * Generate the per-prop  ccsidr_*_{get,set,reset}.
 */
#define CACHE_PROP_FNS(NAME, LVL, IC, FIELD)                                \
    static void cache_##NAME##_##FIELD##_get(ARMCPU *cpu, Visitor *v,       \
                                             const char *name, Error **errp)\
    { ccsidr_##FIELD##_get(cpu, (LVL), (IC), v, name, errp); }              \
    static void cache_##NAME##_##FIELD##_set(ARMCPU *cpu, Visitor *v,       \
                                             const char *name, Error **errp)\
    { ccsidr_##FIELD##_set(cpu, (LVL), (IC), v, name, errp); }              \
    static void cache_##NAME##_##FIELD##_reset(ARMCPU *cpu,                 \
                                               const char *name,            \
                                               Error **errp)                \
    { ccsidr_##FIELD##_reset(cpu, (LVL), (IC)); }                           \
    static void cache_##NAME##_##FIELD##_get_supported_values(              \
        const ArmCpuPropDesc *prop,                                         \
        const ARMISARegisters *host_isar,                                   \
        QList *out)                                                         \
    {                                                                       \
        ccsidr_##FIELD##_get_supported_values(prop, host_isar, out);        \
    }

#define CACHE_PROP_FNS_ALL(NAME, LVL, IC) \
    CACHE_PROP_FNS(NAME, LVL, IC, sets)   \
    CACHE_PROP_FNS(NAME, LVL, IC, associativity) \
    CACHE_PROP_FNS(NAME, LVL, IC, linesize)

CACHE_PROP_FNS_ALL(lvl1_dcache, 1, false)
CACHE_PROP_FNS_ALL(lvl1_icache, 1, true)
CACHE_PROP_FNS_ALL(lvl2,        2, false)
CACHE_PROP_FNS_ALL(lvl3,        3, false)

const ArmFracVal csv2_frac_vals[] = {
    { "0.0", 0, 0 },
    { "1.0", 1, 0 },
    { "1.1", 1, 1 },
    { "1.2", 1, 2 },
    { "2.0", 2, 0 },
    { "3.0", 3, 0 },
    { NULL }
};

const ArmFracVal mpam_frac_vals[] = {
    { "0.0", 0, 0 },
    { "0.1", 0, 1 },
    { "1.0", 1, 0 },
    { "1.1", 1, 1 },
    { NULL }
};

const ArmFracVal ras_frac_vals[] = {
    { "0.0", 0, 0 },
    { "1.0", 1, 0 },
    { "1.1", 1, 1 },
    { "1.1_base", 2, 0 },
    { "2.0", 3, 0 },
    { NULL }
};

const ArmFracVal nv_frac_vals[] = {
    { "0.0", 0, 0 },
    { "nv2_only", 0, 1 }, /* KVM: MMFR2 always cleared */
    { "1.0", 1, 0 },
    { "2.0", 2, 0 },
    { "2.0_only", 2, 1 },
    { "2.1", 2, 2 },
    { NULL }
};

const ArmCpuPropDesc arm_cpu_props[] = {
    ARM_SINGLE_FIELD_PROP("feat_AES", STRING, ID_AA64ISAR0, AES),
    ARM_SINGLE_FIELD_PROP("feat_SHA1", STRING, ID_AA64ISAR0, SHA1),
    ARM_SINGLE_FIELD_PROP("feat_SHA2", STRING, ID_AA64ISAR0, SHA2),
    ARM_SINGLE_FIELD_PROP("feat_CRC32", STRING, ID_AA64ISAR0, CRC32),
    ARM_SINGLE_FIELD_PROP("feat_ATOMIC", STRING, ID_AA64ISAR0, ATOMIC),
    ARM_SINGLE_FIELD_PROP("feat_RDM", STRING, ID_AA64ISAR0, RDM),
    ARM_SINGLE_FIELD_PROP("feat_SHA3", STRING, ID_AA64ISAR0, SHA3),
    ARM_SINGLE_FIELD_PROP("feat_SM3", STRING, ID_AA64ISAR0, SM3),
    ARM_SINGLE_FIELD_PROP("feat_SM4", STRING, ID_AA64ISAR0, SM4),
    ARM_SINGLE_FIELD_PROP("feat_DP", STRING, ID_AA64ISAR0, DP),
    ARM_SINGLE_FIELD_PROP("feat_FHM", STRING, ID_AA64ISAR0, FHM),
    ARM_SINGLE_FIELD_PROP("feat_TS", STRING, ID_AA64ISAR0, TS),
    ARM_SINGLE_FIELD_PROP("feat_TLB", STRING, ID_AA64ISAR0, TLB),
    ARM_SINGLE_FIELD_PROP("feat_RNDR", STRING, ID_AA64ISAR0, RNDR),

    ARM_SINGLE_FIELD_PROP("feat_DPB", STRING, ID_AA64ISAR1, DPB),
    ARM_SINGLE_FIELD_PROP("hw_prop_APA", STRING, ID_AA64ISAR1, APA),
    ARM_SINGLE_FIELD_PROP("hw_prop_API", STRING, ID_AA64ISAR1, API),
    ARM_SINGLE_FIELD_PROP("feat_JSCVT", STRING, ID_AA64ISAR1, JSCVT),
    ARM_SINGLE_FIELD_PROP("feat_FCMA", STRING, ID_AA64ISAR1, FCMA),
    ARM_SINGLE_FIELD_PROP("feat_LRCPC", STRING, ID_AA64ISAR1, LRCPC),
    ARM_SINGLE_FIELD_PROP("hw_prop_GPA", STRING, ID_AA64ISAR1, GPA),
    ARM_SINGLE_FIELD_PROP("hw_prop_GPI", STRING, ID_AA64ISAR1, GPI),
    ARM_SINGLE_FIELD_PROP("feat_FRINTTS", STRING, ID_AA64ISAR1, FRINTTS),
    ARM_SINGLE_FIELD_PROP("feat_SB", STRING, ID_AA64ISAR1, SB),
    ARM_SINGLE_FIELD_PROP("feat_SPECRES", STRING, ID_AA64ISAR1, SPECRES),
    ARM_SINGLE_FIELD_PROP("feat_BF16", STRING, ID_AA64ISAR1, BF16),
    ARM_SINGLE_FIELD_PROP("feat_DGH", STRING, ID_AA64ISAR1, DGH),
    ARM_SINGLE_FIELD_PROP("feat_I8MM", STRING, ID_AA64ISAR1, I8MM),
    ARM_SINGLE_FIELD_PROP("feat_XS", STRING, ID_AA64ISAR1, XS),
    ARM_SINGLE_FIELD_PROP("feat_LS64", STRING, ID_AA64ISAR1, LS64),

    ARM_SINGLE_FIELD_PROP("feat_WFXT", STRING, ID_AA64ISAR2, WFXT),
    ARM_SINGLE_FIELD_PROP("feat_RPRES", STRING, ID_AA64ISAR2, RPRES),
    ARM_SINGLE_FIELD_PROP("hw_prop_GPA3", STRING, ID_AA64ISAR2, GPA3),
    ARM_SINGLE_FIELD_PROP("hw_prop_APA3", STRING, ID_AA64ISAR2, APA3),
    ARM_SINGLE_FIELD_PROP("feat_MOPS", STRING, ID_AA64ISAR2, MOPS),
    ARM_SINGLE_FIELD_PROP("feat_BC", STRING, ID_AA64ISAR2, BC),
    ARM_SINGLE_FIELD_PROP("feat_CLRBHB", STRING, ID_AA64ISAR2, CLRBHB),
    ARM_SINGLE_FIELD_PROP("feat_RPRFM", STRING, ID_AA64ISAR2, RPRFM),
    ARM_SINGLE_FIELD_PROP("feat_CSSC", STRING, ID_AA64ISAR2, CSSC),
    ARM_SINGLE_FIELD_PROP("feat_LUT", STRING, ID_AA64ISAR2, LUT),

    ARM_SINGLE_FIELD_PROP("feat_FAMINMAX", STRING, ID_AA64ISAR3, FAMINMAX),
    ARM_SINGLE_FIELD_PROP("feat_LSFE", STRING, ID_AA64ISAR3, LSFE),
    ARM_SINGLE_FIELD_PROP("feat_FPRCVT", STRING, ID_AA64ISAR3, FPRCVT),

    ARM_SINGLE_FIELD_PROP("el0_mode", STRING, ID_AA64PFR0, EL0),
    ARM_SINGLE_FIELD_PROP("el1_mode", STRING, ID_AA64PFR0, EL1),
    ARM_SINGLE_FIELD_PROP("el2_mode", STRING, ID_AA64PFR0, EL2),
    ARM_SINGLE_FIELD_PROP("el3_mode", STRING, ID_AA64PFR0, EL3),
    ARM_SINGLE_FIELD_PROP("feat_FP", STRING, ID_AA64PFR0, FP),
    ARM_SINGLE_FIELD_PROP("feat_AdvSIMD", STRING, ID_AA64PFR0, ADVSIMD),
    ARM_SINGLE_FIELD_PROP("feat_SVE", STRING, ID_AA64PFR0, SVE),
    ARM_SINGLE_FIELD_PROP("feat_SEL2", STRING, ID_AA64PFR0, SEL2),
    ARM_SINGLE_FIELD_PROP("feat_AMU", STRING, ID_AA64PFR0, AMU),
    ARM_SINGLE_FIELD_PROP("feat_DIT", STRING, ID_AA64PFR0, DIT),
    ARM_SINGLE_FIELD_PROP("feat_CSV3", STRING, ID_AA64PFR0, CSV3),

    ARM_SINGLE_FIELD_PROP("feat_BT", STRING, ID_AA64PFR1, BT),
    ARM_SINGLE_FIELD_PROP("feat_SSBS", STRING, ID_AA64PFR1, SSBS),
    ARM_SINGLE_FIELD_PROP("feat_MTE", STRING, ID_AA64PFR1, MTE),
    ARM_SINGLE_FIELD_PROP("feat_NMI", STRING, ID_AA64PFR1, NMI),
    ARM_SINGLE_FIELD_PROP("feat_MTE_FRAC", STRING, ID_AA64PFR1, MTE_FRAC),
    ARM_SINGLE_FIELD_PROP("feat_GCS", STRING, ID_AA64PFR1, GCS),
    ARM_SINGLE_FIELD_PROP("feat_DF2", STRING, ID_AA64PFR1, DF2),

    ARM_SINGLE_FIELD_PROP("feat_MTESTOREONLY", STRING, ID_AA64PFR2, MTESTOREONLY),
    ARM_SINGLE_FIELD_PROP("feat_MTEFAR", STRING, ID_AA64PFR2, MTEFAR),
    ARM_SINGLE_FIELD_PROP("feat_FPMR", STRING, ID_AA64PFR2, FPMR),

    ARM_SINGLE_FIELD_PROP("hw_prop_PARANGE", STRING, ID_AA64MMFR0, PARANGE),
    ARM_SINGLE_FIELD_PROP("hw_prop_ASIDBITS", STRING, ID_AA64MMFR0, ASIDBITS),
    ARM_SINGLE_FIELD_PROP("feat_BIGEND", STRING, ID_AA64MMFR0, BIGEND),
    ARM_SINGLE_FIELD_PROP("feat_SNSMEM", STRING, ID_AA64MMFR0, SNSMEM),
    ARM_SINGLE_FIELD_PROP("feat_BIGENDEL0", STRING, ID_AA64MMFR0, BIGENDEL0),
    ARM_SINGLE_FIELD_PROP("hw_prop_TGRAN16", STRING, ID_AA64MMFR0, TGRAN16),
    ARM_SINGLE_FIELD_PROP("hw_prop_TGRAN64", STRING, ID_AA64MMFR0, TGRAN64),
    ARM_SINGLE_FIELD_PROP("hw_prop_TGRAN4", STRING, ID_AA64MMFR0, TGRAN4),
    ARM_SINGLE_FIELD_PROP("hw_prop_TGRAN16_2", STRING, ID_AA64MMFR0, TGRAN16_2),
    ARM_SINGLE_FIELD_PROP("hw_prop_TGRAN64_2", STRING, ID_AA64MMFR0, TGRAN64_2),
    ARM_SINGLE_FIELD_PROP("hw_prop_TGRAN4_2", STRING, ID_AA64MMFR0, TGRAN4_2),
    ARM_SINGLE_FIELD_PROP("feat_EXS", STRING, ID_AA64MMFR0, EXS),
    ARM_SINGLE_FIELD_PROP("feat_FGT", STRING, ID_AA64MMFR0, FGT),
    ARM_SINGLE_FIELD_PROP("feat_ECV", STRING, ID_AA64MMFR0, ECV),

    ARM_SINGLE_FIELD_PROP("feat_HAFDBS", STRING, ID_AA64MMFR1, HAFDBS),
    ARM_SINGLE_FIELD_PROP("hw_prop_VMIDBITS", STRING, ID_AA64MMFR1, VMIDBITS),
    ARM_SINGLE_FIELD_PROP("feat_VH", STRING, ID_AA64MMFR1, VH),
    ARM_SINGLE_FIELD_PROP("feat_HPDS", STRING, ID_AA64MMFR1, HPDS),
    ARM_SINGLE_FIELD_PROP("feat_LO", STRING, ID_AA64MMFR1, LO),
    ARM_SINGLE_FIELD_PROP("feat_PAN", STRING, ID_AA64MMFR1, PAN),
    ARM_SINGLE_FIELD_PROP("feat_SpecSEI", STRING, ID_AA64MMFR1, SPECSEI),
    ARM_SINGLE_FIELD_PROP("feat_XNX", STRING, ID_AA64MMFR1, XNX),
    ARM_SINGLE_FIELD_PROP("feat_TWED", STRING, ID_AA64MMFR1, TWED),
    ARM_SINGLE_FIELD_PROP("feat_ETS", STRING, ID_AA64MMFR1, ETS),
    ARM_SINGLE_FIELD_PROP("feat_HCX", STRING, ID_AA64MMFR1, HCX),
    ARM_SINGLE_FIELD_PROP("feat_AFP", STRING, ID_AA64MMFR1, AFP),
    ARM_SINGLE_FIELD_PROP("feat_TIDCP1", STRING, ID_AA64MMFR1, TIDCP1),
    ARM_SINGLE_FIELD_PROP("feat_ECBHB", STRING, ID_AA64MMFR1, ECBHB),

    ARM_SINGLE_FIELD_PROP("feat_CNP", STRING, ID_AA64MMFR2, CNP),
    ARM_SINGLE_FIELD_PROP("feat_UAO", STRING, ID_AA64MMFR2, UAO),
    ARM_SINGLE_FIELD_PROP("feat_LSM", STRING, ID_AA64MMFR2, LSM),
    ARM_SINGLE_FIELD_PROP("feat_IESB", STRING, ID_AA64MMFR2, IESB),
    ARM_SINGLE_FIELD_PROP("hw_prop_VARANGE", STRING, ID_AA64MMFR2, VARANGE),
    ARM_SINGLE_FIELD_PROP("hw_prop_CCIDX", STRING, ID_AA64MMFR2, CCIDX),
    ARM_SINGLE_FIELD_PROP("hw_prop_ST", STRING, ID_AA64MMFR2, ST),
    ARM_SINGLE_FIELD_PROP("feat_AT", STRING, ID_AA64MMFR2, AT),
    ARM_SINGLE_FIELD_PROP("hw_prop_IDS", STRING, ID_AA64MMFR2, IDS),
    ARM_SINGLE_FIELD_PROP("hw_prop_FWB", STRING, ID_AA64MMFR2, FWB),
    ARM_SINGLE_FIELD_PROP("feat_TTL", STRING, ID_AA64MMFR2, TTL),
    ARM_SINGLE_FIELD_PROP("feat_BBM", STRING, ID_AA64MMFR2, BBM),
    ARM_SINGLE_FIELD_PROP("feat_EVT", STRING, ID_AA64MMFR2, EVT),
    ARM_SINGLE_FIELD_PROP("feat_E0PD", STRING, ID_AA64MMFR2, E0PD),

    ARM_SINGLE_FIELD_PROP("feat_TCRX", STRING, ID_AA64MMFR3, TCRX),
    ARM_SINGLE_FIELD_PROP("feat_SCTLRX", STRING, ID_AA64MMFR3, SCTLRX),
    ARM_SINGLE_FIELD_PROP("feat_S1PIE", STRING, ID_AA64MMFR3, S1PIE),
    ARM_SINGLE_FIELD_PROP("feat_S1POE", STRING, ID_AA64MMFR3, S1POE),

    ARM_SINGLE_FIELD_PROP("feat_E2H0", STRING, ID_AA64MMFR4, E2H0),

    ARM_SINGLE_FIELD_PROP("feat_DBG", STRING, ID_AA64DFR0, DEBUGVER),
    ARM_SINGLE_FIELD_PROP("feat_PMU", STRING, ID_AA64DFR0, PMUVER),
    ARM_SINGLE_FIELD_PROP("hw_prop_BRPS", NUMERIC, ID_AA64DFR0, BRPS),
    ARM_SINGLE_FIELD_PROP("hw_prop_WRPs", NUMERIC, ID_AA64DFR0, WRPS),
    ARM_SINGLE_FIELD_PROP("hw_prop_CTX_CMPs", NUMERIC, ID_AA64DFR0, CTX_CMPS),
    ARM_SINGLE_FIELD_PROP("hw_prop_PMSVer", STRING, ID_AA64DFR0, PMSVER),
    ARM_SINGLE_FIELD_PROP("feat_DoubleLock", STRING, ID_AA64DFR0, DOUBLELOCK),

    ARM_SINGLE_FIELD_PROP("hw_prop_SVEVer", STRING, ID_AA64ZFR0, SVEVER),
    ARM_SINGLE_FIELD_PROP("feat_SVE_AES", STRING, ID_AA64ZFR0, AES),
    ARM_SINGLE_FIELD_PROP("feat_SVE_ELTPERM", STRING, ID_AA64ZFR0, ELTPERM),
    ARM_SINGLE_FIELD_PROP("feat_SVE_BITPERM", STRING, ID_AA64ZFR0, BITPERM),
    ARM_SINGLE_FIELD_PROP("feat_SVE_BFLOAT16", STRING, ID_AA64ZFR0, BFLOAT16),
    ARM_SINGLE_FIELD_PROP("feat_SVE_B16B16", STRING, ID_AA64ZFR0, B16B16),
    ARM_SINGLE_FIELD_PROP("feat_SVE_SHA3", STRING, ID_AA64ZFR0, SHA3),
    ARM_SINGLE_FIELD_PROP("feat_SVE_SM4", STRING, ID_AA64ZFR0, SM4),
    ARM_SINGLE_FIELD_PROP("feat_SVE_I8MM", STRING, ID_AA64ZFR0, I8MM),
    ARM_SINGLE_FIELD_PROP("feat_SVE_F16MM", STRING, ID_AA64ZFR0, F16MM),
    ARM_SINGLE_FIELD_PROP("feat_SVE_F32MM", STRING, ID_AA64ZFR0, F32MM),
    ARM_SINGLE_FIELD_PROP("feat_SVE_F64MM", STRING, ID_AA64ZFR0, F64MM),

    ARM_SINGLE_FIELD_PROP("feat_F8E5M2", BOOLEAN, ID_AA64FPFR0, F8E5M2),
    ARM_SINGLE_FIELD_PROP("feat_F8E4M3", BOOLEAN, ID_AA64FPFR0, F8E4M3),
    ARM_SINGLE_FIELD_PROP("feat_F8MM4", BOOLEAN, ID_AA64FPFR0, F8MM4),
    ARM_SINGLE_FIELD_PROP("feat_F8MM8", BOOLEAN, ID_AA64FPFR0, F8MM8),
    ARM_SINGLE_FIELD_PROP("feat_F8DP2", BOOLEAN, ID_AA64FPFR0, F8DP2),
    ARM_SINGLE_FIELD_PROP("feat_F8DP4", BOOLEAN, ID_AA64FPFR0, F8DP4),
    ARM_SINGLE_FIELD_PROP("feat_F8FMA", BOOLEAN, ID_AA64FPFR0, F8FMA),
    ARM_SINGLE_FIELD_PROP("feat_F8CVT", BOOLEAN, ID_AA64FPFR0, F8CVT),

    ARM_SINGLE_FIELD_PROP("hw_prop_IMInline", NUMERIC, CTR_EL0, IMINLINE),
    ARM_SINGLE_FIELD_PROP("hw_prop_L1IP", STRING, CTR_EL0, L1IP),
    ARM_SINGLE_FIELD_PROP("hw_prop_DMInline", NUMERIC, CTR_EL0, DMINLINE),
    ARM_SINGLE_FIELD_PROP("hw_prop_ERG", NUMERIC, CTR_EL0, ERG),
    ARM_SINGLE_FIELD_PROP("hw_prop_CWG", NUMERIC, CTR_EL0, CWG),
    ARM_SINGLE_FIELD_PROP("hw_prop_IDC", BOOLEAN, CTR_EL0, IDC),
    ARM_SINGLE_FIELD_PROP("hw_prop_DIC", BOOLEAN, CTR_EL0, DIC),
    ARM_SINGLE_FIELD_PROP("hw_prop_BS", NUMERIC, DCZID_EL0, BS),
    ARM_SINGLE_FIELD_PROP("hw_prop_DZP", BOOLEAN, DCZID_EL0, DZP),

    ARM_SINGLE_FIELD_PROP("cpu_revision", NUMERIC, MIDR, REVISION),
    ARM_SINGLE_FIELD_PROP("cpu_partnum", NUMERIC, MIDR, PARTNUM),
    ARM_SINGLE_FIELD_PROP("cpu_architecture", NUMERIC, MIDR, ARCHITECTURE),
    ARM_SINGLE_FIELD_PROP("cpu_variant", NUMERIC, MIDR, VARIANT),
    ARM_SINGLE_FIELD_PROP("cpu_implementer", NUMERIC, MIDR, IMPLEMENTER),
    ARM_SINGLE_FIELD_PROP("cpu_revidr", NUMERIC, REVIDR, VAL),
    ARM_SINGLE_FIELD_PROP("cpu_aidr", NUMERIC, AIDR, VAL),

    ARM_SINGLE_FIELD_PROP("cache_lvl1_type", STRING, CLIDR_EL1, CTYPE1),
    ARM_SINGLE_FIELD_PROP("cache_lvl2_type", STRING, CLIDR_EL1, CTYPE2),
    ARM_SINGLE_FIELD_PROP("cache_lvl3_type", STRING, CLIDR_EL1, CTYPE3),
    ARM_SINGLE_FIELD_PROP("cache_louis", NUMERIC, CLIDR_EL1, LOUIS),
    ARM_SINGLE_FIELD_PROP("cache_loc", NUMERIC, CLIDR_EL1, LOC),
    ARM_SINGLE_FIELD_PROP("cache_louu", NUMERIC, CLIDR_EL1, LOUU),
    ARM_SINGLE_FIELD_PROP("cache_icb_type", STRING, CLIDR_EL1, ICB),
    ARM_SINGLE_FIELD_PROP("cache_ttypen", NUMERIC, CLIDR_EL1, TTYPEN),

    ARM_CUSTOM_PROP("cache_lvl1_icache_sets", "number",
                    cache_lvl1_icache_sets_get,
                    cache_lvl1_icache_sets_set,
                    cache_lvl1_icache_sets_reset,
                    cache_lvl1_icache_sets_get_supported_values),
    ARM_CUSTOM_PROP("cache_lvl1_dcache_sets", "number",
                    cache_lvl1_dcache_sets_get,
                    cache_lvl1_dcache_sets_set,
                    cache_lvl1_dcache_sets_reset,
                    cache_lvl1_dcache_sets_get_supported_values),
    ARM_CUSTOM_PROP("cache_lvl2_sets", "number",
                    cache_lvl2_sets_get,
                    cache_lvl2_sets_set,
                    cache_lvl2_sets_reset,
                    cache_lvl2_sets_get_supported_values),
    ARM_CUSTOM_PROP("cache_lvl3_sets", "number",
                    cache_lvl3_sets_get,
                    cache_lvl3_sets_set,
                    cache_lvl3_sets_reset,
                    cache_lvl3_sets_get_supported_values),

    ARM_CUSTOM_PROP("cache_lvl1_icache_associativity", "number",
                    cache_lvl1_icache_associativity_get,
                    cache_lvl1_icache_associativity_set,
                    cache_lvl1_icache_associativity_reset,
                    cache_lvl1_icache_associativity_get_supported_values),
    ARM_CUSTOM_PROP("cache_lvl1_dcache_associativity", "number",
                    cache_lvl1_dcache_associativity_get,
                    cache_lvl1_dcache_associativity_set,
                    cache_lvl1_dcache_associativity_reset,
                    cache_lvl1_dcache_associativity_get_supported_values),
    ARM_CUSTOM_PROP("cache_lvl2_associativity", "number",
                    cache_lvl2_associativity_get,
                    cache_lvl2_associativity_set,
                    cache_lvl2_associativity_reset,
                    cache_lvl2_associativity_get_supported_values),
    ARM_CUSTOM_PROP("cache_lvl3_associativity", "number",
                    cache_lvl3_associativity_get,
                    cache_lvl3_associativity_set,
                    cache_lvl3_associativity_reset,
                    cache_lvl3_associativity_get_supported_values),

    ARM_CUSTOM_PROP("cache_lvl1_icache_linesize", "number",
                    cache_lvl1_icache_linesize_get,
                    cache_lvl1_icache_linesize_set,
                    cache_lvl1_icache_linesize_reset,
                    cache_lvl1_icache_linesize_get_supported_values),
    ARM_CUSTOM_PROP("cache_lvl1_dcache_linesize", "number",
                    cache_lvl1_dcache_linesize_get,
                    cache_lvl1_dcache_linesize_set,
                    cache_lvl1_dcache_linesize_reset,
                    cache_lvl1_dcache_linesize_get_supported_values),
    ARM_CUSTOM_PROP("cache_lvl2_linesize", "number",
                    cache_lvl2_linesize_get,
                    cache_lvl2_linesize_set,
                    cache_lvl2_linesize_reset,
                    cache_lvl2_linesize_get_supported_values),
    ARM_CUSTOM_PROP("cache_lvl3_linesize", "number",
                    cache_lvl3_linesize_get,
                    cache_lvl3_linesize_set,
                    cache_lvl3_linesize_reset,
                    cache_lvl3_linesize_get_supported_values),

    /* Fractional properties */
    ARM_FRAC_PROP("feat_CSV2", ID_AA64PFR0, CSV2, ID_AA64PFR1, CSV2_FRAC, csv2_frac_vals),
    ARM_FRAC_PROP("feat_MPAM", ID_AA64PFR0, MPAM, ID_AA64PFR1, MPAM_FRAC, mpam_frac_vals),
    ARM_FRAC_PROP("feat_RAS", ID_AA64PFR0, RAS, ID_AA64PFR1, RAS_FRAC, ras_frac_vals),
    ARM_FRAC_PROP("feat_NV", ID_AA64MMFR2, NV, ID_AA64MMFR4, NV_FRAC, nv_frac_vals),
    { .name = NULL }
};

static const char *pauth_sub_props[] = {
    "hw_prop_APA", "hw_prop_API", "hw_prop_APA3",
    "hw_prop_GPA", "hw_prop_GPI", "hw_prop_GPA3",
    NULL
};

static const char *sve_sub_props[] = {
    "feat_SVE", "hw_prop_SVEVer", "feat_SVE_AES",
    "feat_SVE_ELTPERM", "feat_SVE_BITPERM",
    "feat_SVE_BFLOAT16", "feat_SVE_B16B16",
    "feat_SVE_SHA3", "feat_SVE_SM4", "feat_SVE_I8MM",
    "feat_SVE_F16MM", "feat_SVE_F32MM", "feat_SVE_F64MM",
    /* QEMU vector-length toggles */
    "sve128", "sve256", "sve384", "sve512",
    "sve640", "sve768", "sve896", "sve1024",
    "sve1152", "sve1280", "sve1408", "sve1536",
    "sve1664", "sve1792", "sve1920", "sve2048",
    NULL
};

static const char *expose_cache_sub_props[] = {
    "cache_lvl1_icache_sets", "cache_lvl1_dcache_sets",
    "cache_lvl1_icache_associativity", "cache_lvl1_dcache_associativity",
    "cache_lvl1_icache_linesize", "cache_lvl1_dcache_linesize",
    "cache_lvl1_type",
    "cache_lvl2_sets", "cache_lvl2_associativity",
    "cache_lvl2_linesize", "cache_lvl2_type",
    "cache_lvl3_sets", "cache_lvl3_associativity",
    "cache_lvl3_linesize", "cache_lvl3_type",

    "cache_icb_type", "cache_ttypen",
    "cache_louis", "cache_loc", "cache_louu",
    NULL
};

static void pauth_get(ARMCPU *cpu, Visitor *v, const char *name, Error **errp)
{
    uint64_t apa, api, apa3;
    bool pauth = false;

    arm_idreg_field_read(&cpu->isar, ARM_FIELD_IDX(ID_AA64ISAR1, APA),  &apa);
    arm_idreg_field_read(&cpu->isar, ARM_FIELD_IDX(ID_AA64ISAR1, API),  &api);
    arm_idreg_field_read(&cpu->isar, ARM_FIELD_IDX(ID_AA64ISAR2, APA3), &apa3);

    pauth = apa != 0 || api != 0 || apa3 != 0;

    visit_type_bool(v, name, &pauth, errp);
}

static void sve_get(ARMCPU *cpu, Visitor *v, const char *name, Error **errp)
{
    uint64_t sve;
    bool sve_enabled = false;

    arm_idreg_field_read(&cpu->isar, ARM_FIELD_IDX(ID_AA64PFR0, SVE), &sve);
    sve_enabled = sve != 0;
    visit_type_bool(v, name, &sve_enabled, errp);
}

static void expose_cache_get(ARMCPU *cpu, Visitor *v, const char *name, Error **errp)
{
    visit_type_bool(v, name, &cpu->cache_exposed, errp);
}

static void expose_cache_set(ARMCPU *cpu, Visitor *v, const char *name,
                             Error **errp)
{
    bool val;

    ERRP_GUARD();

    if (!visit_type_bool(v, name, &val, errp)) {
        return;
    }

    arm_composite_set_internal(cpu, arm_find_prop(name), val, name, errp);
    if (*errp) {
        error_prepend(errp, "Property '%s': ", name);
    }

    cpu->cache_exposed = val;
}

const ArmCpuPropDesc arm_composite_props[] = {
    ARM_COMPOSITE_PROP_GS("pauth", pauth_sub_props, pauth_get, pauth_set),
    ARM_COMPOSITE_PROP("sve", sve_sub_props, sve_get),
    ARM_COMPOSITE_PROP_GS("expose-cache", expose_cache_sub_props,
                          expose_cache_get, expose_cache_set),
    { .name = NULL }
};

const ArmCpuPropDesc *arm_find_prop(const char *name)
{
    const ArmCpuPropDesc *p;
    for (p = arm_cpu_props; p->name; p++) {
        if (g_str_equal(p->name, name)) {
            return p;
        }
    }

    for (p = arm_composite_props; p->name; p++) {
        if (g_str_equal(p->name, name)) {
            return p;
        }
    }
    return NULL;
}

static void arm_single_field_get(ARMCPU *cpu, const ArmCpuPropDesc *p,
                                 Visitor *v, const char *name, Error **errp)
{
    uint64_t value;
    char *s;
    bool b;

    arm_idreg_field_read(&cpu->isar, p->u.field, &value);

    switch (p->type) {
    case ARM_PROP_STRING: {
        s = g_strdup(arm_arch_val_name(p->u.field, value));

        if (!s) {
            error_setg(errp, "Property '%s': unknown value %" PRIu64,
                       name, value);
            return;
        }
        visit_type_str(v, name, &s, errp);
        g_free(s);
        break;
    }
    case ARM_PROP_BOOLEAN: {
        b = value != 0;
        visit_type_bool(v, name, &b, errp);
        break;
    }
    case ARM_PROP_NUMERIC:
        visit_type_uint64(v, name, &value, errp);
        break;
    default:
        g_assert_not_reached();
    }
}

static void arm_fractional_get(ARMCPU *cpu, const ArmCpuPropDesc *p,
                               Visitor *v, const char *name, Error **errp)
{
    uint64_t base_val, frac_val;
    const ArmFracVal *val;
    char *s;

    arm_idreg_field_read(&cpu->isar, p->u.frac.base_field, &base_val);
    arm_idreg_field_read(&cpu->isar, p->u.frac.frac_field, &frac_val);

    for (val = p->u.frac.vals; val->name; val++) {
        if (val->base_val == base_val && val->frac_val == frac_val) {
            s = g_strdup(val->name);
            visit_type_str(v, name, &s, errp);
            g_free(s);
            return;
        }
    }

    error_setg(errp,
               "Property '%s': unknown fractional value %" PRIu64
               ".%" PRIu64, name, base_val, frac_val);
}

static void arm_cpu_prop_get(Object *obj, Visitor *v, const char *name,
                             void *opaque, Error **errp)
{
    ARMCPU *cpu = ARM_CPU(obj);
    const ArmCpuPropDesc *p = arm_find_prop(name);

    if (!p) {
        error_setg(errp, "Property %s not found", name);
        return;
    }

    if (p->get) {
        p->get(cpu, v, name, errp);
        return;
    }

    switch (p->type) {
    case ARM_PROP_STRING:
    case ARM_PROP_BOOLEAN:
    case ARM_PROP_NUMERIC:
        arm_single_field_get(cpu, p, v, name, errp);
        break;
    case ARM_PROP_FRACTIONAL:
        arm_fractional_get(cpu, p, v, name, errp);
        break;
    case ARM_PROP_COMPOSITE:
        /* Composite features must have a custom getter */
        g_assert_not_reached();
        break;
    case ARM_PROP_CUSTOM:
        /* Custom getter should be passed. */
        g_assert_not_reached();
        break;
    }
}

static void arm_single_field_set(ARMCPU *cpu, const ArmCpuPropDesc *p,
                                 Visitor *v, const char *name, Error **errp)
{
    uint64_t value;
    char *str = NULL;
    bool b;

    switch (p->type) {
    case ARM_PROP_STRING: {

        if (!visit_type_str(v, name, &str, errp)) {
            return;
        }
        if (!arm_arch_val_from_name(p->u.field, str, &value)) {
            error_setg(errp, "Property '%s': invalid value '%s'", name, str);
            g_free(str);
            return;
        }
        g_free(str);
        break;
    }
    case ARM_PROP_BOOLEAN: {

        if (!visit_type_bool(v, name, &b, errp)) {
            return;
        }
        value = b ? 1 : 0;
        break;
    }
    case ARM_PROP_NUMERIC:
        if (!visit_type_uint64(v, name, &value, errp)) {
            return;
        }
        break;
    default:
        g_assert_not_reached();
    }

    if (!arm_idreg_field_write(cpu, p->u.field, value, errp)) {
        error_prepend(errp, "Property '%s': ", name);
    }
}

static void arm_fractional_set(ARMCPU *cpu, const ArmCpuPropDesc *p,
                               Visitor *v, const char *name, Error **errp)
{
    char *str = NULL;
    const ArmFracVal *val;

    if (!visit_type_str(v, name, &str, errp)) {
        return;
    }

    for (val = p->u.frac.vals; val->name; val++) {
        if (g_str_equal(val->name, str)) {
            if (!arm_idreg_field_write(cpu, p->u.frac.base_field,
                                       val->base_val, errp)) {
                error_prepend(errp, "Property '%s': ", name);
                g_free(str);
                return;
            }
            if (!arm_idreg_field_write(cpu, p->u.frac.frac_field,
                                       val->frac_val, errp)) {
                error_prepend(errp, "Property '%s': ", name);
            }
            g_free(str);
            return;
        }
    }

    error_setg(errp, "Property '%s': invalid fractional value '%s'",
               name, str);
    g_free(str);
}

static void arm_prop_set_default(ARMCPU *cpu, const char *name, Error **errp)
{
    const ArmCpuPropDesc *p = arm_find_prop(name);

    if (!p) {
        /* Sub-property can be a already present cpu property like sve* */
        if (object_property_find(OBJECT(cpu), name)) {
            object_property_set_bool(OBJECT(cpu), name, false, errp);
            return;
        }

        error_setg(errp, "Property '%s': unknown sub-property", name);
        return;
    }

    if (p->reset) {
        p->reset(cpu, name, errp);
        return;
    }

    switch (p->type) {
    case ARM_PROP_STRING:
    case ARM_PROP_BOOLEAN:
    case ARM_PROP_NUMERIC:
        arm_idreg_field_reset_to_default(cpu, p->u.field);
        break;
    case ARM_PROP_FRACTIONAL:
        arm_idreg_field_reset_to_default(cpu, p->u.frac.base_field);
        arm_idreg_field_reset_to_default(cpu, p->u.frac.frac_field);
        break;
    case ARM_PROP_COMPOSITE:
        object_property_set_bool(OBJECT(cpu), p->name, false, errp);
        break;
    case ARM_PROP_CUSTOM:
        /* Custom default resetter should be implemetend. */
        g_assert_not_reached();
        break;
    default:
        g_assert_not_reached();
    }
}

static const ArmModelPropValue *
arm_model_prop_find_by_name(const ArmModelPropValue *props, const char *name)
{
    const ArmModelPropValue *pv;
    for (pv = props; pv->name; pv++) {
        if (g_str_equal(pv->name, name)) {
            return pv;
        }
    }
    return NULL;
}

static void arm_composite_set_internal(ARMCPU *cpu,
                                       const ArmCpuPropDesc *p,
                                       bool val,
                                       const char *name,
                                       Error **errp)
{
    const ArmModelPropValue *model_sub_props;
    const char **sub_props;
    ERRP_GUARD();

    model_sub_props = arm_cpu_get_composite_subprop(cpu, name);
    if (!model_sub_props) {
        error_setg(errp, "Property '%s': unknown composite feature", name);
        return;
    }

    sub_props = p->u.comp_sub_props;

    if (val) {
        for (const char **sub_prop = sub_props; *sub_prop; sub_prop++) {
            const ArmCpuPropDesc *sub_prop_desc = arm_find_prop(*sub_prop);
            const ArmModelPropValue *model_sub_prop =
                    arm_model_prop_find_by_name(model_sub_props, *sub_prop);
            if (!model_sub_prop) {
                continue;
            }
            if (sub_prop_desc) {
                assert(sub_prop_desc->type != ARM_PROP_COMPOSITE);
            }

            arm_apply_model_prop(OBJECT(cpu), model_sub_prop, errp);

            if (*errp) {
                return;
            }
        }
    } else {
        /* Disable all sub-properties */
        for (const char **sub_prop = sub_props; *sub_prop; sub_prop++) {
            const ArmCpuPropDesc *sub_prop_desc = arm_find_prop(*sub_prop);
            if (sub_prop_desc) {
                assert(sub_prop_desc->type != ARM_PROP_COMPOSITE);
            }
            arm_prop_set_default(cpu, *sub_prop, errp);

            if (*errp) {
                return;
            }
        }
    }
}

static void arm_composite_set(ARMCPU *cpu, const ArmCpuPropDesc *p,
                              Visitor *v, const char *name, Error **errp)
{
    bool val;
    ERRP_GUARD();

    if (!visit_type_bool(v, name, &val, errp)) {
        return;
    }

    arm_composite_set_internal(cpu, p, val, name, errp);

    if (*errp) {
        error_prepend(errp, "Property '%s': ", name);
        return;
    }
}

static void arm_cpu_prop_set(Object *obj, Visitor *v, const char *name,
                             void *opaque, Error **errp)
{
    ARMCPU *cpu = ARM_CPU(obj);
    const ArmCpuPropDesc *p = arm_find_prop(name);

    if (!p) {
        error_setg(errp, "Property %s not found", name);
        return;
    }

    if (p->set) {
        p->set(cpu, v, name, errp);
        return;
    }

    switch (p->type) {
    case ARM_PROP_STRING:
    case ARM_PROP_BOOLEAN:
    case ARM_PROP_NUMERIC:
        arm_single_field_set(cpu, p, v, name, errp);
        break;
    case ARM_PROP_FRACTIONAL:
        arm_fractional_set(cpu, p, v, name, errp);
        break;
    case ARM_PROP_COMPOSITE:
        arm_composite_set(cpu, p, v, name, errp);
        break;
    case ARM_PROP_CUSTOM:
        /* Custom setter should be passed. */
        g_assert_not_reached();
        break;
    }
}

void arm_add_cpu_props(Object *obj)
{
    const char *type;
    const ArmCpuPropDesc *p;

    for (p = arm_cpu_props; p->name; p++) {
        switch (p->type) {
        case ARM_PROP_STRING:
        case ARM_PROP_FRACTIONAL:
            type = "string";
            break;
        case ARM_PROP_BOOLEAN:
            type = "bool";
            break;
        case ARM_PROP_NUMERIC:
            type = "number";
            break;
        case ARM_PROP_CUSTOM:
            type = p->u.custom_type;
            break;
        default:
            g_assert_not_reached();
        }
        object_property_add(obj, p->name, type,
                            arm_cpu_prop_get, arm_cpu_prop_set,
                            NULL, NULL);
    }
}

const ArmCpuPropDesc *get_arm_cpu_props(void)
{
    return arm_cpu_props;
}

void arm_add_composite_props(Object *obj)
{
    const ArmCpuPropDesc *p;
    for (p = arm_composite_props; p->name; p++) {
        assert(p->type == ARM_PROP_COMPOSITE);

        /* Replace the QEMU bare props if present. */
        if (object_property_find(obj, p->name)) {
            object_property_del(obj, p->name);
        }

        object_property_add(obj, p->name, "bool",
                            arm_cpu_prop_get, arm_cpu_prop_set, NULL, NULL);
    }
}

const ArmCpuPropDesc *get_arm_composite_props(void)
{
    return arm_composite_props;
}

const ArmCpuPropDesc *arm_prop_for_field(ArmFieldIdx field)
{
    for (const ArmCpuPropDesc *p = arm_cpu_props; p->name; p++) {
        if (p->type != ARM_PROP_FRACTIONAL && p->u.field == field) {
            return p;
        } else if (p->type == ARM_PROP_FRACTIONAL &&
                   (p->u.frac.base_field == field
                    || p->u.frac.frac_field == field)) {
            return p;
        }
    }
    return NULL;
}

static void append_str_to_qlist(const char *name, uint64_t value, void *opaque)
{
    QList *list = opaque;
    qlist_append_str(list, name);
}

void arm_prop_append_supported_values(const ArmCpuPropDesc *prop,
                                      const ARMISARegisters *host_isar,
                                      QList *out)
{
    if (prop->get_supported_values) {
        prop->get_supported_values(prop, host_isar, out);
        return;
    }
    switch (prop->type) {
    case ARM_PROP_STRING:
        arm_field_foreach_supported_arch_val(prop->u.field, host_isar,
                                             append_str_to_qlist, out);
        break;

    case ARM_PROP_BOOLEAN: {
        uint64_t host_val;
        arm_idreg_field_read(host_isar, prop->u.field, &host_val);

        if (!arm_field_is_writable(prop->u.field)) {
            qlist_append_str(out, host_val ? "on" : "off");
        } else {
            if (arm_field_check_val_safe(prop->u.field, 0, host_isar)) {
                qlist_append_str(out, "off");
            }
            if (arm_field_check_val_safe(prop->u.field, 1, host_isar)) {
                qlist_append_str(out, "on");
            }
        }
        break;
    }

    case ARM_PROP_NUMERIC: {
        g_autofree char *range =
            arm_field_supported_numeric_range(prop->u.field, host_isar);
        qlist_append_str(out, range);
        break;
    }

    case ARM_PROP_FRACTIONAL: {
        const ArmFracVal *fv;
        uint64_t host_base_val;
        uint64_t host_frac_val;

        arm_idreg_field_read(host_isar, prop->u.frac.base_field,
                             &host_base_val);
        arm_idreg_field_read(host_isar, prop->u.frac.frac_field,
                             &host_frac_val);

        for (fv = prop->u.frac.vals; fv->name; fv++) {
            if (arm_field_check_val_safe(prop->u.frac.base_field,
                                            fv->base_val, host_isar) &&
                arm_field_check_val_safe(prop->u.frac.frac_field,
                                            fv->frac_val, host_isar) &&
                (arm_field_is_writable(prop->u.frac.base_field) ||
                 fv->base_val == host_base_val) &&
                (arm_field_is_writable(prop->u.frac.frac_field) ||
                 fv->frac_val == host_frac_val)) {
                qlist_append_str(out, fv->name);
            }
        }
        break;
    }
    case ARM_PROP_COMPOSITE: {
        /* no defaults for composites */
        break;
    }
    case ARM_PROP_CUSTOM: {
        /* no defaults for custom props */
        break;
    }
    default:
        g_assert_not_reached();
    }
}

const ArmCpuPropDesc *arm_prop_get_composite_of(const ArmCpuPropDesc *prop)
{
    for (const ArmCpuPropDesc *p = arm_composite_props; p->name; p++) {
        for (const char **sub_prop = p->u.comp_sub_props; *sub_prop; sub_prop++) {
            if (g_str_equal(*sub_prop, prop->name)) {
                return p;
            }
        }
    }

    return NULL;
}

void arm_ccsidr_get_blockers(ARMCPU *cpu,
                             const ARMISARegisters *host_isar,
                             strList **blockers)
{
    uint64_t max_linesize = ccsidr_linesize_get_max(host_isar);
    uint64_t min_linesize = ccsidr_linesize_get_min(host_isar);

    if (!cpu->cache_exposed) {
        return;
    }

    for (int level = 0; level < 3; level++) {
        for (int is_icache = 0; is_icache < 2; is_icache++) {
            uint64_t level_linesize;
            char *linesize_props;
            uint64_t ccsidr = cpu->ccsidr[CACHE_BANK(level, is_icache)];

            if (ccsidr == 0) {
                continue;
            }

            if (level == 0) {
                linesize_props = g_strdup_printf("cache_lvl%d_%s_linesize",
                    level + 1, is_icache ? "icache" : "dcache");
            } else {
                linesize_props = g_strdup_printf("cache_lvl%d_linesize",
                    level + 1);
            }

            level_linesize = object_property_get_int(OBJECT(cpu),
                           linesize_props, NULL);

            if (level_linesize > max_linesize || level_linesize < min_linesize) {
                QAPI_LIST_PREPEND(*blockers, linesize_props);
            } else {
                g_free(linesize_props);
            }
        }
    }
}
