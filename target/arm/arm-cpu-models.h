/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * ARM named CPU model definitions - public API.
 */
#ifndef ARM_CPU_MODELS_H
#define ARM_CPU_MODELS_H

#include "qapi/error.h"
#include "qom/object.h"
#include "cpu.h"
#include "qemu/typedefs.h"

typedef enum ArmModelPropType {
    ARM_MODEL_PROP_STR,
    ARM_MODEL_PROP_BOOL,
    ARM_MODEL_PROP_NUM,
    ARM_MODEL_PROP_COMP,
} ArmModelPropType;

typedef struct ArmModelPropValue {
    const char     *name;
    ArmModelPropType type;
    union {
        bool            b;
        uint64_t        num;
        const char      *str;
        struct {
            bool                b;
            const struct ArmModelPropValue *sub_props;
        } comp;
    } u;
} ArmModelPropValue;

typedef struct ArmNamedCpuModel {
    const char              *name;
    const char              *parent;
    const ArmModelPropValue *props;
} ArmNamedCpuModel;

void arm_register_named_cpu_models(void);

const ArmNamedCpuModel *arm_find_model(const char *name);
const ArmModelPropValue *arm_cpu_get_composite_subprop(ARMCPU *cpu, const char *comp);

void arm_cpu_class_check_missing_features(ARMCPUClass *acc, strList **blockers);

void arm_apply_model_prop(Object *obj, const ArmModelPropValue *prop, Error **errp);

#endif /* ARM_CPU_MODELS_H */
