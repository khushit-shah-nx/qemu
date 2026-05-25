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
 *   kvm-base-v1                    KVM-imposed quirks (chain root)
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
#include "arm-cpu-props.h"
#include "cpu-idregs.h"

#define MODEL_PROP_FIELD_STR  str
#define MODEL_PROP_FIELD_BOOL b
#define MODEL_PROP_FIELD_NUM  num

#define MODEL_PROP(_name, _type, _value) \
    { .name = (_name), .type = ARM_MODEL_PROP_##_type, \
      .u.MODEL_PROP_FIELD_##_type = (_value) }

#define MODEL_PROP_COMP(_name, _b, _sub_props) \
    { .name = (_name), .type = ARM_MODEL_PROP_COMP, \
      .u.comp.b = (_b), \
      .u.comp.sub_props = (_sub_props) }

#define MODEL_PROP_END  { .name = NULL }

/*
 * Expose a default three-level cache hierarchy.
 * No justifications on the topology or the values.
 *
 * L1: separate-i-d-cache, 4-way, 64B, 256 sets: 64KiB
 * L2: unified-cache, 8-way, 64B, 2048 sets: 1MiB
 * L3: unified-cache, 12-way, 64B, 8192 sets: 6MiB
 *
 * Louis: 1
 * Loc: 3
 * Louu: 1
 * Icb: unknown (not specified)
 * Ttypen: 0
 */
static const ArmModelPropValue default_expose_cache_props[] = {
    MODEL_PROP("cache_lvl1_type", STR, "separate-i-d-cache"),
    MODEL_PROP("cache_lvl1_icache_linesize", NUM, 64),
    MODEL_PROP("cache_lvl1_icache_associativity", NUM, 4),
    MODEL_PROP("cache_lvl1_icache_sets", NUM, 256),

    MODEL_PROP("cache_lvl1_dcache_linesize", NUM, 64),
    MODEL_PROP("cache_lvl1_dcache_associativity", NUM, 4),
    MODEL_PROP("cache_lvl1_dcache_sets", NUM, 256),

    MODEL_PROP("cache_lvl2_type", STR, "unified-cache"),
    MODEL_PROP("cache_lvl2_linesize", NUM, 64),
    MODEL_PROP("cache_lvl2_associativity", NUM, 8),
    MODEL_PROP("cache_lvl2_sets", NUM, 2048),

    MODEL_PROP("cache_lvl3_type", STR, "unified-cache"),
    MODEL_PROP("cache_lvl3_linesize", NUM, 64),
    MODEL_PROP("cache_lvl3_associativity", NUM, 12),
    MODEL_PROP("cache_lvl3_sets", NUM, 8192),

    /* Only set/way based guest operations will care about this. */
    MODEL_PROP("cache_louis", NUM, 1),
    MODEL_PROP("cache_loc", NUM, 3), /* Can we safely set to 1 for performance? */
    MODEL_PROP("cache_louu", NUM, 1),
    MODEL_PROP("cache_icb_type", STR, "unknown"),
    MODEL_PROP("cache_ttypen", NUM, 0),

    MODEL_PROP_END,
};

static const ArmModelPropValue kvm_base_v1_props[] = {
    MODEL_PROP("el0_mode", STR, "aarch64"),
    MODEL_PROP("el1_mode", STR, "aarch64"),
    MODEL_PROP("el2_mode", STR, "off"),
    MODEL_PROP("el3_mode", STR, "off"),
    MODEL_PROP("feat_AMU", STR, "off"),
    MODEL_PROP("feat_MPAM", STR, "0.0"),
    MODEL_PROP("feat_NV", STR, "0.0"),
    MODEL_PROP("feat_MTE_FRAC", STR, "async"),
    MODEL_PROP("hw_prop_CCIDX", STR, "32"),

    MODEL_PROP_COMP("expose-cache", true, default_expose_cache_props),

    MODEL_PROP_END,
};

static const ArmModelPropValue armv8_4_a_v1_props[] = {
    MODEL_PROP("feat_CRC32", STR,  "on"),
    MODEL_PROP("feat_ATOMIC", STR,  "on"),
    MODEL_PROP("feat_HPDS", STR,  "on"),
    MODEL_PROP("feat_LO", STR,  "on"),

    MODEL_PROP("feat_DPB", STR,  "on"),
    MODEL_PROP("feat_RAS", STR,  "1.0"),
    MODEL_PROP("feat_PAN", STR,  "pan2"),
    MODEL_PROP("feat_UAO", STR,  "on"),
    MODEL_PROP("feat_CNP", STR,  "on"),
    MODEL_PROP("feat_IESB", STR,  "on"),

    MODEL_PROP("feat_DIT", STR,  "on"),
    MODEL_PROP("feat_DBG", STR,  "v8p4"),
    MODEL_PROP("feat_PMU", STR,  "v3p4"),
    MODEL_PROP("feat_TS", STR,  "flagm"),
    MODEL_PROP("feat_LRCPC", STR,  "lrcpc2"),
    MODEL_PROP("feat_AT", STR,  "on"),
    MODEL_PROP("hw_prop_IDS", STR,  "0x18"),

    MODEL_PROP_END,
};

static const ArmModelPropValue neoverse_v1_v1_pauth_props[] = {
    MODEL_PROP("hw_prop_APA", STR, "pauth2"),
    MODEL_PROP("hw_prop_GPA", STR, "on"),
    MODEL_PROP_END,
};

static const ArmModelPropValue neoverse_v1_v1_sve_props[] = {
    MODEL_PROP("feat_SVE", STR, "on"),
    MODEL_PROP("feat_SVE_BFLOAT16", STR, "on"),
    MODEL_PROP("feat_SVE_I8MM", STR, "on"),
    MODEL_PROP("sve128", BOOL, true),
    MODEL_PROP_END,
};

static const ArmModelPropValue neoverse_v1_v1_props[] = {
    MODEL_PROP("cpu_implementer", NUM, 0x41),
    MODEL_PROP("cpu_variant", NUM, 0x1),
    MODEL_PROP("cpu_architecture", NUM, 0xF),
    MODEL_PROP("cpu_partnum", NUM, 0xD40),
    MODEL_PROP("cpu_revision", NUM, 0x1),

    MODEL_PROP("hw_prop_BRPS", NUM, 0x5),
    MODEL_PROP("hw_prop_WRPs", NUM, 0x3),
    MODEL_PROP("hw_prop_CTX_CMPs", NUM, 0x1),
    MODEL_PROP("feat_DoubleLock", STR, "off"),

    MODEL_PROP("feat_RDM", STR, "on"),
    MODEL_PROP("feat_DP", STR, "on"),
    MODEL_PROP("feat_FHM", STR, "on"),

    MODEL_PROP("feat_DPB", STR, "dpb2"),
    MODEL_PROP("feat_JSCVT", STR, "on"),
    MODEL_PROP("feat_FCMA", STR, "on"),
    MODEL_PROP("feat_BF16", STR, "on"),
    MODEL_PROP("feat_DGH", STR, "on"),
    MODEL_PROP("feat_I8MM", STR, "on"),

    MODEL_PROP("feat_FP", STR, "fp16"),
    MODEL_PROP("feat_AdvSIMD", STR, "fp16"),
    MODEL_PROP("feat_RAS", STR, "1.1_base"),
    MODEL_PROP("feat_CSV2", STR, "1.0"),
    MODEL_PROP("feat_CSV3", STR, "on"),

    MODEL_PROP("feat_SSBS", STR, "ssbs2"),

    MODEL_PROP("hw_prop_PARANGE", STR, "48"),
    MODEL_PROP("hw_prop_ASIDBITS", STR, "16"),
    MODEL_PROP("feat_BIGEND", STR, "on"),
    MODEL_PROP("feat_SNSMEM", STR, "on"),
    MODEL_PROP("hw_prop_TGRAN4", STR, "on"),
    MODEL_PROP("hw_prop_TGRAN16", STR, "on"),
    MODEL_PROP("hw_prop_TGRAN64", STR, "on"),
    MODEL_PROP("hw_prop_TGRAN4_2", STR, "tgran4"),
    MODEL_PROP("hw_prop_TGRAN16_2", STR, "tgran16"),
    MODEL_PROP("hw_prop_TGRAN64_2", STR, "tgran64"),

    MODEL_PROP("feat_HAFDBS", STR, "dbm"),
    MODEL_PROP("hw_prop_VMIDBITS", STR, "16"),
    MODEL_PROP("feat_VH", STR, "on"),
    MODEL_PROP("feat_HPDS", STR, "hpds2"),
    MODEL_PROP("feat_XNX", STR, "on"),
    MODEL_PROP("feat_SpecSEI", STR, "off"),

    MODEL_PROP("hw_prop_FWB", STR, "on"),
    MODEL_PROP("feat_BBM", STR, "2"),
    MODEL_PROP("feat_EVT", STR, "ttlbxs"),

    MODEL_PROP("feat_E2H0", STR, "on"),

    MODEL_PROP("hw_prop_IMInline", NUM, 4),
    MODEL_PROP("hw_prop_L1IP", STR, "pipt"),
    MODEL_PROP("hw_prop_DMInline", NUM, 4),
    MODEL_PROP("hw_prop_ERG", NUM, 4),
    MODEL_PROP("hw_prop_CWG", NUM, 4),

    MODEL_PROP("hw_prop_BS", NUM, 0x4),
    MODEL_PROP_COMP("pauth", true, neoverse_v1_v1_pauth_props),
    MODEL_PROP_COMP("sve", true, neoverse_v1_v1_sve_props),

    MODEL_PROP_END,
};

static const ArmModelPropValue graviton3_v1_props[] = {
    MODEL_PROP("feat_AES", STR, "pmull"),
    MODEL_PROP("feat_SHA1", STR, "on"),
    MODEL_PROP("feat_SHA2", STR, "sha512"),
    MODEL_PROP("feat_SHA3", STR, "on"),
    MODEL_PROP("feat_SM3", STR, "on"),
    MODEL_PROP("feat_SM4", STR, "on"),
    MODEL_PROP("feat_RNDR", STR, "on"),

    MODEL_PROP("hw_prop_IDC", BOOL, true),
    MODEL_PROP("hw_prop_DIC", BOOL, true),

    MODEL_PROP("cpu_revidr", NUM, 1),

    MODEL_PROP_END,
};

static const ArmModelPropValue armv9_0_a_v1_props[] = {
    MODEL_PROP("feat_BT", STR, "on"),
    MODEL_PROP("feat_CSV2", STR, "1.0"),
    MODEL_PROP("feat_CSV3", STR, "on"),
    MODEL_PROP("feat_DPB", STR, "dpb2"),
    MODEL_PROP("feat_E0PD", STR, "on"),
    MODEL_PROP("feat_SB", STR, "on"),
    MODEL_PROP("feat_SPECRES", STR, "on"),
    MODEL_PROP("feat_SSBS", STR, "ssbs2"),

    MODEL_PROP("feat_DoubleLock", STR, "off"),
    MODEL_PROP("feat_FP", STR, "on"),
    MODEL_PROP("feat_AdvSIMD", STR, "on"),
    MODEL_PROP("feat_TS", STR, "flagm2"),
    MODEL_PROP("feat_FRINTTS", STR, "on"),
    MODEL_PROP("feat_RDM", STR, "on"),
    MODEL_PROP("feat_DP", STR, "on"),
    MODEL_PROP("feat_FHM", STR, "on"),
    MODEL_PROP("feat_FCMA", STR, "on"),
    MODEL_PROP("feat_JSCVT", STR, "on"),

    MODEL_PROP("feat_SVE", STR, "on"),
    MODEL_PROP("feat_SEL2", STR, "on"),
    MODEL_PROP("feat_VH", STR, "on"),
    MODEL_PROP("feat_XNX", STR, "on"),

    MODEL_PROP_END,
};


static const ArmModelPropValue neoverse_v2_v1_pauth_props[] = {
    MODEL_PROP("hw_prop_APA", STR, "fpaccombine"),
    MODEL_PROP("hw_prop_GPA", STR, "on"),
    MODEL_PROP_END,
};

static const ArmModelPropValue neoverse_v2_v1_sve_props[] = {
    MODEL_PROP("feat_SVE", STR, "on"),
    MODEL_PROP("hw_prop_SVEVer", STR, "sve2"),
    MODEL_PROP("feat_SVE_BFLOAT16", STR, "on"),
    MODEL_PROP("feat_SVE_BITPERM", STR, "on"),
    MODEL_PROP("feat_SVE_I8MM", STR, "on"),
    MODEL_PROP("sve128", BOOL, true),
    MODEL_PROP_END,
};

static const ArmModelPropValue neoverse_v2_v1_props[] = {
    MODEL_PROP("cpu_implementer", NUM, 0x41),
    MODEL_PROP("cpu_variant", NUM, 0x0),
    MODEL_PROP("cpu_architecture", NUM, 0xF),
    MODEL_PROP("cpu_partnum", NUM, 0xD4F),
    MODEL_PROP("cpu_revision", NUM, 0x2),

    MODEL_PROP("hw_prop_BRPS", NUM, 0x5),
    MODEL_PROP("hw_prop_WRPs", NUM, 0x3),
    MODEL_PROP("hw_prop_CTX_CMPs", NUM, 0x1),
    MODEL_PROP("feat_PMU", STR, "v3p5"),

    MODEL_PROP("feat_TLB", STR, "range"),

    MODEL_PROP("feat_BF16", STR, "on"),
    MODEL_PROP("feat_DGH", STR, "on"),
    MODEL_PROP("feat_I8MM", STR, "on"),

    MODEL_PROP("feat_FP", STR, "fp16"),
    MODEL_PROP("feat_AdvSIMD", STR, "fp16"),
    MODEL_PROP("feat_RAS", STR, "1.1_base"),

    /*
     * V2 silicon may report CSV2=2 (FEAT_CSV2_2) per TRM page 392, but
     * KVM clamps the guest-visible limit to 1.
     */
    MODEL_PROP("feat_CSV2", STR, "1.0"),

    MODEL_PROP("hw_prop_PARANGE", STR, "48"),
    MODEL_PROP("hw_prop_ASIDBITS", STR, "16"),
    MODEL_PROP("feat_BIGEND", STR, "on"),
    MODEL_PROP("feat_SNSMEM", STR, "on"),
    MODEL_PROP("hw_prop_TGRAN16", STR, "on"),
    MODEL_PROP("hw_prop_TGRAN64", STR, "on"),
    MODEL_PROP("hw_prop_TGRAN4", STR, "on"),
    MODEL_PROP("hw_prop_TGRAN16_2", STR, "on"),
    MODEL_PROP("hw_prop_TGRAN64_2", STR, "on"),
    MODEL_PROP("hw_prop_TGRAN4_2", STR, "on"),

    MODEL_PROP("feat_HAFDBS", STR, "dbm"),
    MODEL_PROP("hw_prop_VMIDBITS", STR, "16"),
    MODEL_PROP("feat_HPDS", STR, "hpds2"),
    MODEL_PROP("feat_PAN", STR, "pan3"),
    MODEL_PROP("feat_ECBHB", STR, "off"),
    MODEL_PROP("feat_SpecSEI", STR, "off"),

    MODEL_PROP("hw_prop_FWB", STR, "on"),
    MODEL_PROP("hw_prop_ST", STR, "48_47"),
    MODEL_PROP("feat_TTL", STR, "on"),
    MODEL_PROP("feat_BBM", STR, "2"),
    MODEL_PROP("feat_EVT", STR, "ttlbxs"),
    MODEL_PROP("feat_E2H0", STR, "on"),

    MODEL_PROP("hw_prop_IMInline", NUM, 4),
    MODEL_PROP("hw_prop_L1IP", STR, "pipt"),
    MODEL_PROP("hw_prop_DMInline", NUM, 4),
    MODEL_PROP("hw_prop_ERG", NUM, 4),
    MODEL_PROP("hw_prop_CWG", NUM, 4),

    MODEL_PROP("hw_prop_BS", NUM, 0x4),
    MODEL_PROP_COMP("pauth", true, neoverse_v2_v1_pauth_props),
    MODEL_PROP_COMP("sve", true, neoverse_v2_v1_sve_props),

    MODEL_PROP_END,
};

static const ArmModelPropValue grace_v1_sve_props[] = {
    MODEL_PROP("feat_SVE", STR, "on"),
    MODEL_PROP("hw_prop_SVEVer", STR, "sve2"),
    MODEL_PROP("feat_SVE_BFLOAT16", STR, "on"),
    MODEL_PROP("feat_SVE_BITPERM", STR, "on"),
    MODEL_PROP("feat_SVE_I8MM", STR, "on"),
    MODEL_PROP("sve128", BOOL, true),

    /* Grace SVE crypto adds */
    MODEL_PROP("feat_SVE_AES", STR, "pmull128"),
    MODEL_PROP("feat_SVE_SHA3", STR, "on"),
    MODEL_PROP("feat_SVE_SM4", STR, "on"),
    MODEL_PROP_END,
};

static const ArmModelPropValue grace_v1_props[] = {
    MODEL_PROP("cpu_revision", NUM, 0x0),

    MODEL_PROP("feat_AES", STR, "pmull"),
    MODEL_PROP("feat_SHA1", STR, "on"),
    MODEL_PROP("feat_SHA2", STR, "sha512"),
    MODEL_PROP("feat_SHA3", STR, "on"),
    MODEL_PROP("feat_SM3", STR, "on"),
    MODEL_PROP("feat_SM4", STR, "on"),

    MODEL_PROP("hw_prop_IDC", BOOL, true),
    MODEL_PROP("hw_prop_DIC", BOOL, true),

    MODEL_PROP("cpu_revidr", NUM, 1),
    MODEL_PROP_COMP("sve", true, grace_v1_sve_props),

    MODEL_PROP_END,
};

static const ArmNamedCpuModel arm_cpu_models[] = {
    {
        .name   = "kvm-base-v1",
        .parent = NULL,
        .props  = kvm_base_v1_props,
    },
    {
        .name   = "arm-v8_4-a-v1",
        .parent = "kvm-base-v1",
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

static const ArmModelPropValue *find_model_prop_in_chain(const char *model_name,
                                                         const char *prop_name)
{
    const ArmNamedCpuModel *model = arm_find_model(model_name);
    if (!model) {
        return NULL;
    }

    for (const ArmModelPropValue *prop = model->props; prop->name; prop++) {
        if (g_str_equal(prop->name, prop_name)) {
            return prop;
        }
    }

    if (model->parent) {
        return find_model_prop_in_chain(model->parent, prop_name);
    }
    return NULL;
}

const ArmModelPropValue *arm_cpu_get_composite_subprop(ARMCPU *cpu,
                                                       const char *comp)
{
    const char *model_name = ARM_CPU_GET_CLASS(cpu)->info->name;

    const ArmModelPropValue *model_prop = find_model_prop_in_chain(model_name, comp);
    if (!model_prop || model_prop->type != ARM_MODEL_PROP_COMP) {
        return NULL;
    }

    return model_prop->u.comp.sub_props;
}

void arm_apply_model_prop(Object *obj, const ArmModelPropValue *prop, Error **errp)
{
    ERRP_GUARD();
    switch (prop->type) {
    case ARM_MODEL_PROP_STR:
        object_property_set_str(obj, prop->name, prop->u.str, errp);
        break;
    case ARM_MODEL_PROP_BOOL:
        object_property_set_bool(obj, prop->name, prop->u.b, errp);
        break;
    case ARM_MODEL_PROP_NUM:
        object_property_set_uint(obj, prop->name, prop->u.num, errp);
        break;
    case ARM_MODEL_PROP_COMP:
        object_property_set_bool(obj, prop->name, prop->u.comp.b, errp);
        break;
    default:
        g_assert_not_reached();
    }
    if (*errp) {
        error_prepend(errp, "property '%s': ", prop->name);
        return;
    }
}

static void arm_apply_model_props(Object *obj, const ArmModelPropValue *props,
                                  Error **errp)
{
    const ArmModelPropValue *pv;
    ERRP_GUARD();

    for (pv = props; pv->name; pv++) {
        arm_apply_model_prop(obj, pv, errp);
        if (*errp) {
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

    arm_idregs_reset_to_defaults(cpu);

    aarch64_add_sve_properties(obj);
    aarch64_add_pauth_properties(obj);
    arm_add_cpu_props(obj);
    arm_add_composite_props(obj);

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

    arm_idregs_get_blockers(cpu, host_isar, blockers);
    arm_ccsidr_get_blockers(cpu, host_isar, blockers);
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
