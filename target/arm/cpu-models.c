/*
 * ARM named CPU models.
 *
 * Each model is defined as an array of MODEL_PROP macros, listing only
 * the properties that DIFFER from the parent model.
 *
 * Initialization starts with a zeroed idregs[] array.
 *
 * During initialization, the parent chain is walked root-first and every
 * level's properties are applied via QOM, so the leaf's values naturally
 * override its ancestors.
 *
 * Assumptions:
 *     - All named CPU model properties are idempotent.
 *
 * Current Hierarchy:
 * arm-v9.0-a-v1
 *   neoverse-v2-v1 (r0p0)
 *     neoverse-v2-v2 (r0p1)
 *       graviton4-v1
 *     grace-v1
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "system/kvm.h"
#include "cpu.h"
#include "internals.h"
#include "kvm_arm.h"
#include "cpu-idregs.h"
#include "cpu-models.h"

#define MODEL_PROP_FIELD_STR  str
#define MODEL_PROP_FIELD_BOOL b
#define MODEL_PROP_FIELD_NUM  num

#define MODEL_PROP(_name, _type, _value) \
    { .name = (_name), .type = ARM_MODEL_PROP_##_type, \
      .u.MODEL_PROP_FIELD_##_type = (_value) }

#define MODEL_PROP_END  { .name = NULL }

/* Maximum parent-chain depth for named CPU models. */
#define ARM_NAMED_CPU_MODEL_MAX_DEPTH 16

/* Arm-v9.0-a mandatory features. */
static const ArmModelPropValue arm_v9_0_a_v1_props[] = {
    /* ID_AA64PFR0_EL1 */
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_EL0", NUM, 1), /* only FEAT_AA64EL0 (Armv9.0) */
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_EL1", NUM, 1), /* only FEAT_AA64EL1 (Armv9.0) */
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_RAS", NUM, 1), /* FEAT_RAS (Armv8.2) */
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_DIT", NUM, 1), /* FEAT_DIT (Armv8.4) */
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_CSV2", NUM, 1), /* FEAT_CSV2 (Armv8.5) */
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_CSV3", NUM, 1), /* FEAT_CSV3 (Armv8.5) */
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_FP", NUM, 1), /* FEAT_FP16 */
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_AdvSIMD", NUM, 1), /* FEAT_FP16 */

    /* ID_AA64PFR1_EL1 */
    /* KVM zeroes out these field when MTE is not enabled. */
    MODEL_PROP("SYSREG_ID_AA64PFR1_EL1_MTE_frac", NUM, 0),
    MODEL_PROP("SYSREG_ID_AA64PFR1_EL1_BT", NUM, 1), /* FEAT_BTI (Armv8.5) */

    /* ID_AA64MMFR0_EL1 */
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran64", NUM, 0xF), /* not mandatory */
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran4", NUM, 0), /* 4K granular support */
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran16_2", NUM, 1), /* not mandatory */
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran64_2", NUM, 1), /* not mandatory */
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran4_2", NUM, 1), /* not mandatory */

    /* ID_AA64DFR0_EL1 */
    MODEL_PROP("SYSREG_ID_AA64DFR0_EL1_DebugVer", NUM, 9), /* FEAT_Debugv8p4 (Armv8.4) */
    MODEL_PROP("SYSREG_ID_AA64DFR0_EL1_DoubleLock", NUM, 0xF), /* not implemented */
    /* no PMU for named models */
    MODEL_PROP("SYSREG_ID_AA64DFR0_EL1_PMUVer", NUM, 0),

    /* CTR_EL0 */
    MODEL_PROP("SYSREG_CTR_EL0_L1Ip", NUM, 2), /* FEAT_IVIPT: VIPT cache impl. */

    /* ID_AA64MMFR4_EL1 */
    MODEL_PROP("SYSREG_ID_AA64MMFR4_EL1_E2H0", NUM, 0xF), /* FEAT_E2H0 not mandatory */

    /* ID_AA64ISAR0_EL1 */
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_CRC32", NUM, 1), /* FEAT_CRC32 (Armv8.1) */
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_Atomic", NUM, 2), /* FEAT_LSE (Armv8.1) */
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_TS", NUM, 2), /* FEAT_FlagM2 (Armv9.0 & FP) */
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_TLB", NUM, 2), /* FEAT_TLBIRANGE (Armv8.4) */
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_RDM", NUM, 1), /* FEAT_RDM (Armv9.0 & FP) */
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_DP", NUM, 1), /* FEAT_DotProd (Armv9.0 & FP) */
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_FHM", NUM, 1), /* FEAT_FHM (Armv9.0 & FP) */

    /* ID_AA64ISAR1_EL1 */
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_LRCPC", NUM, 2), /* FEAT_LRCPC2 (Armv8.4) */
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_FRINTTS", NUM, 1), /* FEAT_FRINTTS (v9.0 & FP) */
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_FCMA", NUM, 1), /* FEAT_FCMA (Armv9.0 & FP) */
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_JSCVT", NUM, 1), /* FEAT_JSCVT (Armv9.0 & FP) */
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_DPB", NUM, 2), /* FEAT_DPB2 (Armv8.5) */
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_SB", NUM, 1), /* FEAT_SB (Armv8.5) */
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_SPECRES", NUM, 1), /* FEAT_SPECRES (Armv8.5) */
    /*
     * FEAT_PAuth is mandated by Armv8.3 but is excluded here as reference
     * core can choose to implement any PAuth algorithm (APA/API/APA3).
     */

    /* ID_AA64MMFR1_EL1 */
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_HPDS", NUM, 1), /* FEAT_HPDS (Armv8.1) */
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_LO", NUM, 1), /* FEAT_LOR (Armv8.1) */
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_PAN", NUM, 2), /* FEAT_PAN2 (Armv8.2) */

    /* ID_AA64MMFR2_EL1 */
    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_UAO", NUM, 1), /* FEAT_UAO (Armv8.2) */
    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_CnP", NUM, 1), /* FEAT_TTCNP (Armv8.2) */
    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_TTL", NUM, 1), /* FEAT_TTL (Armv8.4) */
    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_AT", NUM, 1), /* FEAT_LSE2 (Armv8.4) */
    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_IDS", NUM, 1), /* FEAT_IDST (Armv8.4) */
    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_E0PD", NUM, 1), /* FEAT_E0PD (Armv8.5) */

    MODEL_PROP_END,
};

/* Neoverse V2 CPU model (TRM 102375, r0p0), inherits from arm-v9.0-a-v1. */
static const ArmModelPropValue neoverse_v2_v1_props[] = {
    /* MIDR_EL1 */
    MODEL_PROP("SYSREG_MIDR_EL1_Implementer", NUM, 0x41), /* ARM */
    MODEL_PROP("SYSREG_MIDR_EL1_Variant", NUM, 0x0), /* r0p0*/
    MODEL_PROP("SYSREG_MIDR_EL1_Architecture", NUM, 0xF),
    MODEL_PROP("SYSREG_MIDR_EL1_Revision", NUM, 0x0), /* r0p0 */
    MODEL_PROP("SYSREG_MIDR_EL1_PartNum", NUM, 0xD4F), /* Neoverse V2 */

    /* ID_AA64PFR0_EL1 */
    /* Neoverse V2 implements CSV2.2 but CSV2 is capped to 1.0 by KVM */
    /* AMU and MPAM are not supported by KVM */
    /* SEL2 is left not implemented for non-virtualized VM */
    /* EL2 and EL3 are not implemented for non-virtualized VM */
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_SVE", NUM, 1), /* FEAT_SVE */
    MODEL_PROP("sve128", BOOL, true),
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_RAS", NUM, 2), /* override; FEAT_RASv1p1 */

    /* ID_AA64PFR1_EL1 */
    MODEL_PROP("SYSREG_ID_AA64PFR1_EL1_SSBS", NUM, 2), /* FEAT_SSBS2 */

    /* ID_AA64ZFR0_EL1 */
    MODEL_PROP("SYSREG_ID_AA64ZFR0_EL1_I8MM", NUM, 1), /* FEAT_I8MM */
    MODEL_PROP("SYSREG_ID_AA64ZFR0_EL1_BF16", NUM, 1), /* FEAT_BF16 */
    MODEL_PROP("SYSREG_ID_AA64ZFR0_EL1_BitPerm", NUM, 1), /* FEAT_SVE_BitPerm */
    MODEL_PROP("SYSREG_ID_AA64ZFR0_EL1_SVEver", NUM, 1), /* FEAT_SVE2 */
    /* Other ID_AA64ZFR0_EL1 fields are SoC opt-ins */

    /* ID_AA64DFR0_EL1 */
    /* KVM does not virtualize FEAT_TRBE, FEAT_TRF, or FEAT_SPE. */
    MODEL_PROP("SYSREG_ID_AA64DFR0_EL1_CTX_CMPs", NUM, 1), /* 2 context-aware BPs */
    MODEL_PROP("SYSREG_ID_AA64DFR0_EL1_WRPs", NUM, 3), /* 4 watchpoints */
    MODEL_PROP("SYSREG_ID_AA64DFR0_EL1_BRPs", NUM, 5), /* 6 breakpoints */

    /* ID_AA64ISAR0_EL1 */
    /* Many fields are SoC opt-ins; no mandatory overrides from Armv9.0-a-v1 */

    /* ID_AA64ISAR1_EL1 */
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_I8MM", NUM, 1), /* FEAT_I8MM */
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_DGH", NUM, 1), /* FEAT_DGH */
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_BF16", NUM, 1), /* FEAT_BF16 */
    /* FEAT_PAuth2, QARMA5 is implemented */
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_GPA", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_APA", NUM, 5),

    /* ID_AA64MMFR0_EL1 */
    /* Keep stage-2 translations unimplemented for non-virtualized guests */
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran64", NUM, 0), /* supported */
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran16", NUM, 1), /* supported */
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_SNSMem", NUM, 1), /* supported */
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_BigEnd", NUM, 1), /* supported */
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_ASIDBits", NUM, 2), /* 16 bits ASID */
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_PARange", NUM, 5), /* 48 bits PA Range */

    /* ID_AA64MMFR1_EL1 */
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_XNX", NUM, 1), /* FEAT_XNX */
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_PAN", NUM, 3), /* override; FEAT_PAN3 */
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_VMIDBits", NUM, 2), /* 16 bits */
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_HAFDBS", NUM, 2), /* FEAT_HAFDBS */
    /*
     * VHE is not needed for non-virtualized guests, but KVM does not
     * support writing to it.
     */
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_VH", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_HPDS", NUM, 2), /* override; FEAT_HPDS */

    /* ID_AA64MMFR2_EL1 */
    /*
     * FEAT_EVT, FEAT_S2FWB not needed for non-virtualized guests, but KVM
     * does not support writing to them.
     */
    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_EVT", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_BBM", NUM, 2), /* FEAT_BBM2 */
    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_FWB", NUM, 1), /* FEAT_S2FWB */
    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_ST", NUM, 1), /* FEAT_TTST */
    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_IESB", NUM, 1), /* FEAT_IESB */
    /* FEAT_CCIDX not virtualized by KVM */
    /* FEAT_NV not presented for non-virtualized guests */

    /* ID_AA64MMFR4_EL1 */
    MODEL_PROP("SYSREG_ID_AA64MMFR4_EL1_E2H0", NUM, 0), /* override; FEAT_E2H0 */

    /* CTR_EL0 */
    MODEL_PROP("SYSREG_CTR_EL0_IDC", NUM, 1),
    MODEL_PROP("SYSREG_CTR_EL0_CWG", NUM, 4), /* Cache-writeback granule */
    MODEL_PROP("SYSREG_CTR_EL0_ERG", NUM, 4),
    MODEL_PROP("SYSREG_CTR_EL0_DminLine", NUM, 4), /* 64 bytes */
    MODEL_PROP("SYSREG_CTR_EL0_IminLine", NUM, 4), /* 64 bytes */
    MODEL_PROP("SYSREG_CTR_EL0_L1Ip", NUM, 3), /* PIPT */

    /* DCZID_EL0 */
    MODEL_PROP("SYSREG_DCZID_EL0_BS", NUM, 4), /* 64 bytes */

    MODEL_PROP_END
};

/* Neoverse V2 CPU model (TRM 102375, r0p1), inherits from neoverse-v2-v1. */
static const ArmModelPropValue neoverse_v2_v2_props[] = {
    /* MIDR_EL1 */
    MODEL_PROP("SYSREG_MIDR_EL1_Revision", NUM, 0x1), /* r0p1 */

    /* ID_AA64MMFR1_EL1 */
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_ECBHB", NUM, 1), /* FEAT_ECBHB */

    MODEL_PROP_END,
};

/* Based on neoverse-v2-v1, with opt-in cryptographic features. */
static const ArmModelPropValue grace_v1_props[] = {
    /* ID_AA64ISAR0_EL1 */
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_SM4", NUM, 1), /* FEAT_SM4 */
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_SM3", NUM, 1), /* FEAT_SM3 */
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_SHA3", NUM, 1), /* FEAT_SHA3 */
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_SHA2", NUM, 2), /* FEAT_SHA256 */
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_SHA1", NUM, 1), /* FEAT_SHA1 */
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_AES", NUM, 2), /* FEAT_PMULL */

    /* ID_AA64ZFR0_EL1 */
    MODEL_PROP("SYSREG_ID_AA64ZFR0_EL1_AES", NUM, 2), /* FEAT_SVE_PMULL128 */
    MODEL_PROP("SYSREG_ID_AA64ZFR0_EL1_SHA3", NUM, 1), /* FEAT_SVE_SHA3 */
    MODEL_PROP("SYSREG_ID_AA64ZFR0_EL1_SM4", NUM, 1), /* FEAT_SVE_SM4 */

    /* CTR_EL0 */
    MODEL_PROP("SYSREG_CTR_EL0_DIC", NUM, 1),

    MODEL_PROP_END,
};

/* Based on neoverse-v2-v2, with opt-in cryptographic features and RNDR. */
static const ArmModelPropValue graviton4_v1_props[] = {
    /* ID_AA64ISAR0_EL1 */
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_RNDR", NUM, 1), /* FEAT_RNDR */
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_SHA3", NUM, 1), /* FEAT_SHA3 */
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_SHA2", NUM, 2), /* FEAT_SHA256 */
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_SHA1", NUM, 1), /* FEAT_SHA1 */
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_AES", NUM, 2), /* FEAT_PMULL */

    /* ID_AA64ZFR0_EL1 */
    MODEL_PROP("SYSREG_ID_AA64ZFR0_EL1_AES", NUM, 2), /* FEAT_SVE_PMULL128 */
    MODEL_PROP("SYSREG_ID_AA64ZFR0_EL1_SHA3", NUM, 1), /* FEAT_SVE_SHA3 */

    /* CTR_EL0 */
    MODEL_PROP("SYSREG_CTR_EL0_DIC", NUM, 1),

    MODEL_PROP_END,
};

static const ArmNamedCpuModel arm_cpu_models[] = {
    {"arm-v9.0-a-v1", NULL, arm_v9_0_a_v1_props},
    {"neoverse-v2-v1", "arm-v9.0-a-v1", neoverse_v2_v1_props},
    {"neoverse-v2-v2", "neoverse-v2-v1", neoverse_v2_v2_props},
    {"graviton4-v1", "neoverse-v2-v2", graviton4_v1_props},
    {"grace-v1", "neoverse-v2-v1", grace_v1_props},
    {NULL, NULL, NULL}
};

const ArmNamedCpuModel *arm_find_model(const char *name)
{
    for (size_t i = 0; i < ARRAY_SIZE(arm_cpu_models); i++) {
        if (!arm_cpu_models[i].name) {
            break;
        }

        if (g_str_equal(arm_cpu_models[i].name, name)) {
            return &arm_cpu_models[i];
        }
    }
    return NULL;
}

void arm_apply_model_props(Object *obj, const ArmModelPropValue *props,
                           Error **errp)
{
    const ArmModelPropValue *pv;
    ERRP_GUARD();

    for (pv = props; pv->name; pv++) {
        switch (pv->type) {
        case ARM_MODEL_PROP_BOOL:
            object_property_set_bool(obj, pv->name, pv->u.b, errp);
            break;
        case ARM_MODEL_PROP_NUM:
            object_property_set_uint(obj, pv->name, pv->u.num, errp);
            break;
        default:
            g_assert_not_reached();
        }

        if (*errp) {
            error_prepend(errp, "property '%s': ", pv->name);
            return;
        }
    }
}

void arm_realize_model_chain(Object *obj, const ArmNamedCpuModel *model,
                             Error **errp)
{
    const ArmNamedCpuModel *cur, *parent;
    const ArmNamedCpuModel *chain[ARM_NAMED_CPU_MODEL_MAX_DEPTH];
    size_t depth = 0;

    for (cur = model; cur; ) {
        if (depth >= ARRAY_SIZE(chain)) {
            error_setg(errp, "model '%s': parent chain too deep", model->name);
            return;
        }
        chain[depth++] = cur;

        if (!cur->parent) {
            break;
        }
        parent = arm_find_model(cur->parent);
        if (!parent) {
            error_setg(errp, "model '%s': unknown parent '%s'", cur->name,
                cur->parent);
            return;
        }
        cur = parent;
    }

    while (depth--) {
        arm_apply_model_props(obj, chain[depth]->props, errp);
        if (*errp) {
            return;
        }
    }
}

static void reset_res1_fields(ARMCPU *cpu)
{
    for (size_t i = 0; i < NUM_ID_IDX; i++) {
        for (size_t j = 0; j < arm64_id_regs[i].fields_count; j++) {
            if (strcmp(arm64_id_regs[i].fields[j].name, "RES1") == 0) {
                cpu->isar.idregs[i] = deposit64(cpu->isar.idregs[i],
                    arm64_id_regs[i].fields[j].shift,
                    arm64_id_regs[i].fields[j].length,
                    MAKE_64BIT_MASK(0, arm64_id_regs[i].fields[j].length));
            }
        }
    }
}

/*
 * From ARM ARM:
 *
 *     For unused encodings in the part of the space that has op1==0 and
 *     CRm=={2-7}, direct reads that are not trapped behave as Reserved,
 *     RES0 to ensure correct behavior if the encodings are used for ID
 *     registers in the future.
 *
 * It includes every ID_AA64* register.
 *
 * For named CPU models, we can check if any of the unknown ID registers
 * that fall into this space is non-zero on the host. If so, the named CPU
 * model leaks those host features. Error out in such case.
 *
 * We cannot do the same for the remaining Feature ID space (op1==0 and
 * CRm==0, or op1=={1,3}). Unused encodings there are UNDEFINED. The
 * implemented registers in that space (MIDR_EL1, CTR_EL0, DCZID_EL0,
 * CCSIDR_EL1, ...) are identification or cache geometry.
 */
static void arm_named_cpu_zero_unknown_feature_ids(ARMCPU *cpu, Error **errp)
{
    uint32_t init_features0 = 0;
    static bool checked;
    uint32_t target;
    int fdarray[3];
    int crm, op2;
    int fd;

    if (checked) {
        return;
    }

    if (!kvm_arm_create_scratch_max_host_vcpu(fdarray, &init_features0,
                                              &target, errp)) {
        return;
    }

    fd = fdarray[2];
    for (crm = 2; crm <= 7; crm++) {
        for (op2 = 0; op2 <= 7; op2++) {
            uint64_t val = 0;
            int ret;

            if (get_sysreg_idx(ENCODE_ID_REG(3, 0, 0, crm, op2)) != -1) {
                continue;
            }

            ret = kvm_arm_read_sys_reg64(fd, &val, 3, 0, 0, crm, op2);
            if (ret) {
                continue;
            }

            /*
             * TODO: if this encoding is writable, try to write 0?
             */
            if (val) {
                error_setg(errp,
                           "unknown Feature ID register "
                           "(op0=3, op1=0, CRn=0, CRm=%d, op2=%d) "
                           "reads as 0x%" PRIx64 " on the host; named CPU "
                           "models cannot hide it",
                           crm, op2, val);
                kvm_arm_destroy_scratch_host_vcpu(fdarray);
                return;
            }
        }
    }

    kvm_arm_destroy_scratch_host_vcpu(fdarray);
    checked = true;
}

static void arm_named_cpu_initfn(Object *obj)
{
    ARMCPU *cpu = ARM_CPU(obj);
    ARMCPUClass *acc = ARM_CPU_GET_CLASS(obj);
    const ArmNamedCpuModel *model = arm_find_model(acc->info->name);

    if (!model) {
        error_report("'%s' CPU model entry not found",
                     acc->info->name);
        return;
    }

    if (!kvm_enabled()) {
        error_report("'%s' CPU model requires KVM (-accel kvm)",
                     acc->info->name);
        return;
    }

    kvm_arm_set_cpu_features_from_host(cpu);
    if (!arm_feature(&cpu->env, ARM_FEATURE_AARCH64)) {
        return;
    }

    /* 1.a Reset ID regs to 0 */
    memset(cpu->isar.idregs, 0, sizeof(cpu->isar.idregs));

    /* 1.b Properly set RES1 fields. */
    reset_res1_fields(cpu);

    /* Disable PMU for named CPU models. */
    unset_feature(&cpu->env, ARM_FEATURE_PMU);
    cpu->has_pmu = false;

    /* 2. Add sveNNNN and SYSREG_ properties */
    aarch64_add_sve_properties(obj);
    aarch64_add_idregs_properties(obj);

    /* 3. Realize the model chain. */
    arm_realize_model_chain(obj, model, &error_abort);

    arm_named_cpu_zero_unknown_feature_ids(cpu, &error_abort);
}

void arm_cpu_class_check_missing_features(ARMCPUClass *acc, strList **blockers)
{
    Error *err = NULL;
    Object *obj = object_new_with_class(OBJECT_CLASS(acc));
    ARMCPU *cpu = ARM_CPU(obj);

    if (!kvm_enabled() || !arm_find_model(acc->info->name)) {
        goto out;
    }

    if (cpu_isar_feature(aa64_sve, cpu)) {
        aarch64_cpu_sve_finalize(cpu, &err);
        if (err) {
            error_free(err);
            err = NULL;
            uint32_t host_vq_map = cpu->sve_vq.supported;
            uint32_t model_vq_map = cpu->sve_vq.map;

            if ((model_vq_map & host_vq_map) != model_vq_map) {
                for (int vq = 1; vq <= ARM_MAX_VQ; vq++) {
                    uint32_t vq_bit = (1 << (vq - 1));
                    if ((model_vq_map & vq_bit) && !(host_vq_map & vq_bit)) {
                        QAPI_LIST_PREPEND(*blockers,
                            g_strdup_printf("sve%d", vq * 128));
                    }
                }
            }
        }
    }

    kvm_arm_idregs_get_blockers(cpu, kvm_arm_get_host_isar(), blockers);
out:
    object_unref(obj);
}

void arm_register_named_cpu_models(void)
{
    static ARMCPUInfo *arm_named_cpu_infos;
    size_t i, n = ARRAY_SIZE(arm_cpu_models);

    if (!n) {
        return;
    }

    arm_named_cpu_infos = g_new0(ARMCPUInfo, n);
    for (i = 0; i < n; i++) {
        if (!arm_cpu_models[i].name) {
            break;
        }

        arm_named_cpu_infos[i].name = arm_cpu_models[i].name;
        arm_named_cpu_infos[i].initfn = arm_named_cpu_initfn;
        arm_cpu_register(&arm_named_cpu_infos[i]);
    }
}

type_init(arm_register_named_cpu_models)
