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

/* Maximum inheritance depth for named CPU models. */
#define ARM_NAMED_CPU_MODEL_MAX_DEPTH 16

/*
 * Most of Arm ARM's mandated Armv9.0 features.
 *
 * PAuth and one usable granularity size is not implemented even though
 * mandated as they should be decision of the core to choose the
 * specific implementation.
 *
 * Fields/Features that are not mandatory, but has a non-zero
 * "not-implemented" value needs to be set here with their
 * "not-implemented" value, as we do not want to expose those features.
 * Such fields are commented with "not mandatory" in the code.
 */
static const ArmModelPropValue arm_v9_0_a_v1_props[] = {
    /* ID_AA64PFR0_EL1 */
    /* only FEAT_AA64EL0 (Armv9.0) */
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_EL0", NUM, 1),
    /* only FEAT_AA64EL1 (Armv9.0) */
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_EL1", NUM, 1),
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_RAS", NUM, 1), /* FEAT_RAS (Armv8.2) */
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_DIT", NUM, 1), /* FEAT_DIT (Armv8.4) */
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_CSV2", NUM, 1), /* FEAT_CSV2 (Armv8.5) */
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_CSV3", NUM, 1), /* FEAT_CSV3 (Armv8.5) */
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_FP", NUM, 1), /* FEAT_FP16 */
    MODEL_PROP("SYSREG_ID_AA64PFR0_EL1_AdvSIMD", NUM, 1), /* FEAT_FP16 */

    /* ID_AA64PFR1_EL1 */
    MODEL_PROP("SYSREG_ID_AA64PFR1_EL1_BT", NUM, 1), /* FEAT_BTI (Armv8.5) */

    /* ID_AA64MMFR0_EL1 */
    /*
     * Although any one Granularity size should be implemented, it is
     * really the cores's choice to choose one.
     */
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran64", NUM, 0xF), /* not mandatory */
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran4", NUM, 0xF), /* not mandatory */
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran16_2", NUM, 1), /* not mandatory */
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran64_2", NUM, 1), /* not mandatory */
    MODEL_PROP("SYSREG_ID_AA64MMFR0_EL1_TGran4_2", NUM, 1), /* not mandatory */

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

    /* ID_AA64MMFR4_EL1 */
    /* RES0 on hardware, arm-v9.0 predates ID_AA64MMFR4_EL1 */

    /* ID_AA64DFR0_EL1 */
    MODEL_PROP("SYSREG_ID_AA64DFR0_EL1_DebugVer", NUM, 9), /* FEAT_Debugv8p4 (Armv8.4) */
    MODEL_PROP("SYSREG_ID_AA64DFR0_EL1_DoubleLock", NUM, 0xF), /* not implemented */

    /* CTR_EL0 */
    /* FEAT_IVIPT: VIPT cache impl. (Armv8.0) */
    MODEL_PROP("SYSREG_CTR_EL0_L1Ip", NUM, 2),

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

    MODEL_PROP("SYSREG_MIDR_EL1_Architecture", NUM, 0xF), /* probe ID regs. */

    MODEL_PROP_END,
};

static const ArmNamedCpuModel arm_cpu_models[] = {
    {"arm-v9.0-a-v1", NULL, arm_v9_0_a_v1_props},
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
    /*
     * Parent chain collected leaf-first:
     *   chain[0]         = the child model being realized
     *   chain[1..]       = parents it derives from (increasing ancestry)
     *   chain[depth - 1] = root ancestor
     *
     * Properties are applied root-first below so leaf values override
     * ancestors.
     */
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
        g_assert(parent);
        cur = parent;
    }

    while (depth--) {
        arm_apply_model_props(obj, chain[depth]->props, errp);
        if (*errp) {
            return;
        }
    }
}

static void reset_idregs_props(ARMCPU *cpu)
{
    Object *obj = OBJECT(cpu);
    ObjectProperty *prop;
    ObjectPropertyIterator iter;

    object_property_iter_init(&iter, obj);
    while ((prop = object_property_iter_next(&iter))) {
        const char *name = prop->name;
        ARM64SysRegField *field = prop->opaque;
        uint64_t reset_value = 0;

        if (!g_str_has_prefix(name, "SYSREG_")) {
            continue;
        }

        g_assert(field);

        if (field->arch_value_ranges) {
            /*
             * Pick any architecturally valid value; the named CPU model
             * will override every non-zero default.
             */
            reset_value = field->arch_value_ranges[0].lo;
        }
        object_property_set_uint(obj, name, reset_value, &error_abort);
    }
}


static void arm_named_cpu_initfn(Object *obj)
{
    ARMCPU *cpu = ARM_CPU(obj);
    Error *err = NULL;
    ARMCPUClass *acc = ARM_CPU_GET_CLASS(obj);
    const ArmNamedCpuModel *model = arm_find_model(acc->info->name);

    if (!model) {
        error_setg(&err, "'%s' CPU model entry not found",
                   acc->info->name);
        goto out;
    }

    if (!kvm_enabled()) {
        error_setg(&err, "'%s' CPU model requires KVM (-accel kvm)",
                   acc->info->name);
        goto out;
    }

    kvm_arm_set_cpu_features_from_host(cpu);
    if (!arm_feature(&cpu->env, ARM_FEATURE_AARCH64)) {
        error_setg(&err, "'%s' CPU model requires AArch64 host",
                   acc->info->name);
        goto out;
    }

    kvm_arm_set_cpreg_mig_tolerances(cpu);

    /* 1.a Add all ID reg properties */
    aarch64_add_idreg_properties(obj);

    /* 1.b Reset ID regs */
    reset_idregs_props(cpu);

    /* 2. Add sveNNNN and SYSREG_ properties */
    aarch64_add_sve_properties(obj);
    object_property_del(obj, "sve"); /* Don't need the 'sve' prop */

    /* Disable PMU for named CPU models. */
    unset_feature(&cpu->env, ARM_FEATURE_PMU);
    cpu->has_pmu = false;

    /* 3. Realize the model chain. */
    arm_realize_model_chain(obj, model, &err);

out:
    if (err) {
        /* properly report error at realize time. */
        error_propagate(&cpu->host_cpu_probe_err, err);
    }

    return;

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
