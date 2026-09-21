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

static const ArmNamedCpuModel arm_cpu_models[] = {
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
