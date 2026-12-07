/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef ARM_CPU_MODELS_H
#define ARM_CPU_MODELS_H

#include "qapi/error.h"
#include "qom/object.h"
#include "cpu.h"

typedef enum ArmModelPropType {
    ARM_MODEL_PROP_BOOL,
    ARM_MODEL_PROP_NUM,
} ArmModelPropType;

typedef struct ArmModelPropValue {
    const char *name;
    ArmModelPropType type;
    union {
        bool b;
        uint64_t num;
    } u;
} ArmModelPropValue;

typedef struct ArmNamedCpuModel {
    const char *name;
    const char *parent;
    const ArmModelPropValue *props;
} ArmNamedCpuModel;

void arm_register_named_cpu_models(void);

const ArmNamedCpuModel *arm_find_model(const char *name);
void arm_apply_model_props(Object *obj, const ArmModelPropValue *props,
                           Error **errp);
void arm_realize_model_chain(Object *obj, const ArmNamedCpuModel *model,
                             Error **errp);
void arm_cpu_class_check_missing_features(ARMCPUClass *acc,
                                          Object *host_obj,
                                          strList **blockers);

#endif /* ARM_CPU_MODELS_H */
