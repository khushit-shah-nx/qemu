/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * ARM named CPU model definitions - public API.
 */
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
    const char     *name;
    ArmModelPropType type;
    union {
        bool            b;
        uint64_t        num;
    } u;
} ArmModelPropValue;

typedef struct ArmNamedCpuModel {
    const char              *name;
    const char              *parent;
    const ArmModelPropValue *props;
} ArmNamedCpuModel;

void arm_register_named_cpu_models(void);

const ArmNamedCpuModel *arm_find_model(const char *name);
void arm_cpu_class_check_missing_features(ARMCPUClass *acc, strList **blockers);

#endif /* ARM_CPU_MODELS_H */
