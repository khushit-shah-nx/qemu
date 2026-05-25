/*
 * ARM named CPU model definitions.
 *
 * Each model is defined as an array of MODEL_PROP macro, listing only
 * the properties that DIFFER from the parent model.
 *
 * At realisation the parent chain is walked root-first and
 * every level's props are applied via QOM, so the leaf's values
 * naturally override its ancestors.
 *
 * Hierarchy:
 *
 *   non-zero-defaults-v1           Known non-zero default ID reg field values
 *     arm-v8_4-a-v1                ARMv8.4-A architectural mandate
 *       neoverse-v1-v1             Neoverse V1 (TRM 102649)
 *         graviton3-v1             AWS Graviton3
 *       arm-v9_0-a-v1              ARMv9.0-A architectural deltas
 *         neoverse-v2-v1           Neoverse V2 (TRM 102375)
 *           grace-v1               NVIDIA Grace
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "system/kvm.h"
#include "cpu.h"
#include "internals.h"
#include "kvm_arm.h"
#include "arm-cpu-models.h"
#include "cpu-idregs.h"

#define MODEL_PROP_FIELD_STR  str
#define MODEL_PROP_FIELD_BOOL b
#define MODEL_PROP_FIELD_NUM  num

#define MODEL_PROP(_name, _type, _value) \
    { .name = (_name), .type = ARM_MODEL_PROP_##_type, \
      .u.MODEL_PROP_FIELD_##_type = (_value) }

#define MODEL_PROP_END  { .name = NULL }

/*
 * These fields should be populated with some non-zero default values.
 */
static const ArmModelPropValue non_zero_defaults_v1_props[] = {
    /* ID_AA64PFR0_EL1 */
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_EL0", NUM, 0b0001),
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_EL1", NUM, 0b0001),
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_FP", NUM, 0b1111),
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_AdvSIMD", NUM, 0b1111),

    /* ID_AA64PFR1_EL1 */
    MODEL_PROP("SYSREG_ID_AA64PFR1_EL1_MTE_frac", NUM, 0b1111),

    /* ID_AA64MMFR0_EL1 */
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran64", NUM, 0b1111),
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran4", NUM, 0b1111),
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran16_2", NUM, 0b0001),
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran64_2", NUM, 0b0001),
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran4_2", NUM, 0b0001),

    /* ID_AA64DFR0_EL1 */
    MODEL_PROP("SYSREG_ID_AA64DFR0_EL1_DebugVer", NUM, 0x6),
    MODEL_PROP("SYSREG_ID_AA64DFR0_EL1_DoubleLock", NUM, 0b1111),

    /* CTR_EL0 */
    MODEL_PROP("SYSREG_CTR_EL0_L1Ip", NUM, 0b10),
    MODEL_PROP("SYSREG_CTR_EL0_RES1_31", NUM, 1),

    /* ID_AA64MMFR4_EL1 */
    MODEL_PROP("SYSREG_ID_AA64MMFR4_EL1_E2H0", NUM, 0b1111),

    MODEL_PROP_END,
};

static const ArmModelPropValue armv8_4_a_v1_props[] = {
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_CRC32", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_Atomic", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_HPDS", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_LO", NUM, 1),

    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_DPB", NUM, 1),

    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_RAS", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64PFR1_EL1_RAS_frac", NUM, 0),

    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_PAN", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_UAO", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_CnP", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_IESB", NUM, 1),

    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_DIT", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64DFR0_EL1_DebugVer", NUM, 9),
    MODEL_PROP("SYSREG_ID_AA64DFR0_EL1_PMUVer", NUM, 5),
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_TS", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_LRCPC", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_AT", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_IDS", NUM, 1),
    /* KVM zeroes out these field when MTE is not enabled. */
    MODEL_PROP("SYSREG_ID_AA64PFR1_EL1_MTE_frac", NUM, 0),
    MODEL_PROP_END,
};

static const ArmModelPropValue neoverse_v1_v1_props[] = {
    MODEL_PROP("SYSREG_MIDR_EL1_Implementer", NUM, 0x41),
    MODEL_PROP("SYSREG_MIDR_EL1_Variant", NUM, 0x1),
    MODEL_PROP("SYSREG_MIDR_EL1_Architecture", NUM, 0xF),
    MODEL_PROP("SYSREG_MIDR_EL1_PartNum", NUM, 0xD40),
    MODEL_PROP("SYSREG_MIDR_EL1_Revision", NUM, 0x1),

    MODEL_PROP("SYSREG_ID_AA64DFR0_EL1_BRPs", NUM, 0x5),
    MODEL_PROP("SYSREG_ID_AA64DFR0_EL1_WRPs", NUM, 0x3),
    MODEL_PROP("SYSREG_ID_AA64DFR0_EL1_CTX_CMPs", NUM, 0x1),
    MODEL_PROP("SYSREG_ID_AA64DFR0_EL1_DoubleLock", NUM, 0xF),

    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_RDM", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_DP", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_FHM", NUM, 1),

    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_DPB", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_JSCVT", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_FCMA", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_BF16", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_DGH", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_I8MM", NUM, 1),

    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_FP", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_AdvSIMD", NUM, 1),

    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_RAS", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64PFR1_EL1_RAS_frac", NUM, 0),

    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_CSV2", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64PFR1_EL1_CSV2_frac", NUM, 0),

    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_CSV3", NUM, 1),

    MODEL_PROP("SYSREG_ID_AA64PFR1_EL1_SSBS", NUM, 2),

    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_PARange", NUM, 5),
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_ASIDBits", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_BigEnd", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_SNSMem", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran4", NUM, 0),
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran16", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran64", NUM, 0),
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran4_2", NUM, 0),
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran16_2", NUM, 0),
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran64_2", NUM, 0),
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_HAFDBS", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_VMIDBits", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_VH", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_HPDS", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_XNX", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_SpecSEI", NUM, 0),

    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_FWB", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_BBM", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_EVT", NUM, 2),

    MODEL_PROP("SYSREG_ID_AA64MMFR4_EL1_E2H0", NUM, 0),

    MODEL_PROP("SYSREG_CTR_EL0_IminLine", NUM, 4),
    MODEL_PROP("SYSREG_CTR_EL0_L1Ip", NUM, 3),
    MODEL_PROP("SYSREG_CTR_EL0_DminLine", NUM, 4),
    MODEL_PROP("SYSREG_CTR_EL0_ERG", NUM, 4),
    MODEL_PROP("SYSREG_CTR_EL0_CWG", NUM, 4),

    MODEL_PROP("SYSREG_DCZID_EL0_BS", NUM, 0x4),

    /* pauth */
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_APA", NUM, 3),
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_GPA", NUM, 1),

    /* sve */
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_SVE", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ZFR0_EL1_BF16", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ZFR0_EL1_I8MM", NUM, 1),
    MODEL_PROP("sve128", BOOL, true),

    MODEL_PROP_END,
};

static const ArmModelPropValue graviton3_v1_props[] = {
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_AES", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_SHA1", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_SHA2", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_SHA3", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_SM3", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_SM4", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_RNDR", NUM, 1),

    MODEL_PROP("SYSREG_CTR_EL0_IDC", NUM, 1),
    MODEL_PROP("SYSREG_CTR_EL0_DIC", NUM, 1),

    MODEL_PROP("SYSREG_REVIDR_EL1_VAL", NUM, 1),

    MODEL_PROP_END,
};

static const ArmModelPropValue armv9_0_a_v1_props[] = {
    MODEL_PROP("SYSREG_ID_AA64PFR1_EL1_BT", NUM, 1),

    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_CSV2", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64PFR1_EL1_CSV2_frac", NUM, 0),

    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_CSV3", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_DPB", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_E0PD", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_SB", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_SPECRES", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64PFR1_EL1_SSBS", NUM, 2),

    MODEL_PROP("SYSREG_ID_AA64DFR0_EL1_DoubleLock", NUM, 0xF),
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_FP", NUM, 0),
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_AdvSIMD", NUM, 0),
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_TS", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_FRINTTS", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_RDM", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_DP", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_FHM", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_FCMA", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_JSCVT", NUM, 1),

    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_SVE", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_SEL2", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_VH", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_XNX", NUM, 1),

    MODEL_PROP_END,
};


static const ArmModelPropValue neoverse_v2_v1_props[] = {
    MODEL_PROP("SYSREG_MIDR_EL1_Implementer", NUM, 0x41),
    MODEL_PROP("SYSREG_MIDR_EL1_Variant", NUM, 0x0),
    MODEL_PROP("SYSREG_MIDR_EL1_Architecture", NUM, 0xF),
    MODEL_PROP("SYSREG_MIDR_EL1_PartNum", NUM, 0xD4F),
    MODEL_PROP("SYSREG_MIDR_EL1_Revision", NUM, 0x2),

    MODEL_PROP("SYSREG_ID_AA64DFR0_EL1_BRPs", NUM, 0x5),
    MODEL_PROP("SYSREG_ID_AA64DFR0_EL1_WRPs", NUM, 0x3),
    MODEL_PROP("SYSREG_ID_AA64DFR0_EL1_CTX_CMPs", NUM, 0x1),
    MODEL_PROP("SYSREG_ID_AA64DFR0_EL1_PMUVer", NUM, 6),

    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_TLB", NUM, 2),

    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_BF16", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_DGH", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_I8MM", NUM, 1),

    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_FP", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_AdvSIMD", NUM, 1),

    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_RAS", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64PFR1_EL1_RAS_frac", NUM, 0),

    /*
     * V2 silicon may report CSV2=2 (FEAT_CSV2_2) per TRM page 392, but
     * KVM clamps the guest-visible limit to 1.
     */
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_CSV2", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64PFR1_EL1_CSV2_frac", NUM, 0),

    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_PARange", NUM, 5),
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_ASIDBits", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_BigEnd", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_SNSMem", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran16", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran64", NUM, 0),
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran4", NUM, 0),
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran16_2", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran64_2", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran4_2", NUM, 2),

    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_HAFDBS", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_VMIDBits", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_HPDS", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_PAN", NUM, 3),
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_ECBHB", NUM, 0),
    MODEL_PROP("SYSREG_ID_AA64MMFR1_EL1_SpecSEI", NUM, 0),

    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_FWB", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_ST", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_TTL", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_BBM", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64MMFR2_EL1_EVT", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64MMFR4_EL1_E2H0", NUM, 0),

    MODEL_PROP("SYSREG_CTR_EL0_IminLine", NUM, 4),
    MODEL_PROP("SYSREG_CTR_EL0_L1Ip", NUM, 3),
    MODEL_PROP("SYSREG_CTR_EL0_DminLine", NUM, 4),
    MODEL_PROP("SYSREG_CTR_EL0_ERG", NUM, 4),
    MODEL_PROP("SYSREG_CTR_EL0_CWG", NUM, 4),

    MODEL_PROP("SYSREG_DCZID_EL0_BS", NUM, 0x4),

    /* pauth */
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_APA", NUM, 5),
    MODEL_PROP("SYSREG_ID_AA64ISAR1_EL1_GPA", NUM, 1),

    /* sve */
    MODEL_PROP("SYSREG_ID_AA64ZFR0_EL1_SVEver", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ZFR0_EL1_BF16", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ZFR0_EL1_BitPerm", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ZFR0_EL1_I8MM", NUM, 1),
    MODEL_PROP("sve128", BOOL, true),

    MODEL_PROP_END,
};


static const ArmModelPropValue grace_v1_props[] = {
    MODEL_PROP("SYSREG_MIDR_EL1_Revision", NUM, 0x0),

    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_AES", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_SHA1", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_SHA2", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_SHA3", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_SM3", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ISAR0_EL1_SM4", NUM, 1),

    MODEL_PROP("SYSREG_CTR_EL0_IDC", NUM, 1),
    MODEL_PROP("SYSREG_CTR_EL0_DIC", NUM, 1),

    MODEL_PROP("SYSREG_REVIDR_EL1_VAL", NUM, 1),

    /* sve crypto (base sve inherited from neoverse-v2) */
    MODEL_PROP("SYSREG_ID_AA64ZFR0_EL1_AES", NUM, 2),
    MODEL_PROP("SYSREG_ID_AA64ZFR0_EL1_SHA3", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64ZFR0_EL1_SM4", NUM, 1),

    MODEL_PROP_END,
};

static const ArmNamedCpuModel arm_cpu_models[] = {
    {
        .name   = "non-zero-defaults-v1",
        .parent = NULL,
        .props  = non_zero_defaults_v1_props,
    },
    {
        .name   = "arm-v8_4-a-v1",
        .parent = "non-zero-defaults-v1",
        .props  = armv8_4_a_v1_props,
    },
    {
        .name   = "neoverse-v1-v1",
        .parent = "arm-v8_4-a-v1",
        .props  = neoverse_v1_v1_props,
    },
    {
        .name   = "graviton3-v1",
        .parent = "neoverse-v1-v1",
        .props  = graviton3_v1_props,
    },
    {
        .name   = "arm-v9_0-a-v1",
        .parent = "arm-v8_4-a-v1",
        .props  = armv9_0_a_v1_props,
    },
    {
        .name   = "neoverse-v2-v1",
        .parent = "arm-v9_0-a-v1",
        .props  = neoverse_v2_v1_props,
    },
    {
        .name   = "grace-v1",
        .parent = "neoverse-v2-v1",
        .props  = grace_v1_props,
    },
};

static ARMCPUInfo arm_named_cpu_infos[ARRAY_SIZE(arm_cpu_models)];
const ArmNamedCpuModel *arm_find_model(const char *name)
{
    size_t i;
    for (i = 0; i < ARRAY_SIZE(arm_cpu_models); i++) {
        if (g_str_equal(arm_cpu_models[i].name, name)) {
            return &arm_cpu_models[i];
        }
    }
    return NULL;
}

static void arm_apply_model_props(Object *obj, const ArmModelPropValue *props,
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

static void arm_realize_model_chain(Object *obj, const ArmNamedCpuModel *model,
                                    Error **errp)
{
    const ArmNamedCpuModel *cur, *parent;
    const ArmNamedCpuModel *chain[ARRAY_SIZE(arm_cpu_models)];
    size_t depth = 0;
    for (cur = model; cur; ) {
        if (depth >= ARRAY_SIZE(chain)) {
            error_setg(errp, "model '%s': parent chain too deep "
                       "(possible cycle)", model->name);
            return;
        }
        chain[depth++] = cur;

        if (!cur->parent) {
            break;
        }
        parent = arm_find_model(cur->parent);
        if (!parent) {
            error_setg(errp, "model '%s': unknown parent '%s'",
                       cur->name, cur->parent);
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

static void arm_named_cpu_initfn(Object *obj)
{
    ARMCPU *cpu = ARM_CPU(obj);
    ARMCPUClass *acc = ARM_CPU_GET_CLASS(obj);
    const ArmNamedCpuModel *model = arm_find_model(acc->info->name);
    if (!model) {
        error_report("'%s' CPU model entry not found)",
                     acc->info->name);
        return;
    }

    if (!kvm_enabled()) {
        error_report("'%s' CPU model requires KVM (-accel kvm)",
                     acc->info->name);
        return;
    }

    /*
     * Start with the host view without EL2.
     * If nested virt is needed user must provide values for all the
     * blockers.
     */
    kvm_arm_set_cpu_features_from_host(cpu, false);
    if (!arm_feature(&cpu->env, ARM_FEATURE_AARCH64)) {
        return;
    }

    /* 1. Reset ID regs to 0 */
    memset(cpu->isar.idregs, 0, sizeof(cpu->isar.idregs));

    /* 2. Add sveNNNN and SYSREG_ properties */
    aarch64_add_sve_properties(obj);
    aarch64_add_idregs_properties(obj);

    /* 3. Realize the model chain. */
    arm_realize_model_chain(obj, model, &error_abort);
}

void arm_cpu_class_check_missing_features(ARMCPUClass *acc, strList **blockers)
{
    Error *err = NULL;
    Object *obj = object_new_with_class(OBJECT_CLASS(acc));
    ARMCPU *cpu = ARM_CPU(obj);

    const ARMISARegisters *host_isar;

    if (!kvm_enabled() || !arm_find_model(acc->info->name)) {
        goto out;
    }

    /* Use the host view without EL2 to calculate blockers. */
    host_isar = kvm_arm_get_host_isar(false);

    if (cpu_isar_feature(aa64_sve, cpu)) {
        arm_cpu_sve_finalize(cpu, &err);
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

    aarch64_idregs_get_blockers(cpu, host_isar, blockers);
out:
    object_unref(obj);
}

void arm_register_named_cpu_models(void)
{
    size_t i;
    for (i = 0; i < ARRAY_SIZE(arm_cpu_models); i++) {
        arm_named_cpu_infos[i].name = arm_cpu_models[i].name;
        arm_named_cpu_infos[i].initfn = arm_named_cpu_initfn;
        arm_cpu_register(&arm_named_cpu_infos[i]);
    }
}

type_init(arm_register_named_cpu_models)
