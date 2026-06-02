/*
 * ARM CPU feature properties.
 *
 * User-facing QOM properties that map to fields of the AArch64 ID
 * registers described in cpu-idregs.inc.h.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef ARM_CPU_PROPS_H
#define ARM_CPU_PROPS_H

#include "cpu-idregs.h"
#include "cpu.h"
#include "qemu/typedefs.h"
#include "qobject/qlist.h"

typedef enum ArmCpuPropType {
    ARM_PROP_STRING,
    ARM_PROP_BOOLEAN,
    ARM_PROP_NUMERIC,
    ARM_PROP_FRACTIONAL,
    ARM_PROP_COMPOSITE,
    ARM_PROP_CUSTOM
} ArmCpuPropType;

typedef struct ArmFracVal {
    const char *name;
    uint64_t base_val;
    uint64_t frac_val;
} ArmFracVal;

typedef struct ArmCpuPropDesc {
    const char *name;
    ArmCpuPropType type;
    union {
        ArmFieldIdx field;
        struct {
            ArmFieldIdx base_field;
            ArmFieldIdx frac_field;
            const ArmFracVal *vals;
        } frac;
        const char **comp_sub_props;
        const char *custom_type;
    } u;

    void (*get)(ARMCPU *cpu, Visitor *v, const char *name, Error **errp);
    void (*set)(ARMCPU *cpu, Visitor *v, const char *name, Error **errp);
    void (*reset)(ARMCPU *cpu, const char *name, Error **errp);
    void (*get_supported_values)(const struct ArmCpuPropDesc *prop,
                                 const ARMISARegisters *host_isar,
                                 QList *out);
} ArmCpuPropDesc;

const ArmCpuPropDesc *get_arm_cpu_props(void);
const ArmCpuPropDesc *get_arm_composite_props(void);

const ArmCpuPropDesc *arm_find_prop(const char *name);

const ArmCpuPropDesc *arm_prop_get_composite_of(const ArmCpuPropDesc *prop);
void arm_add_cpu_props(Object *obj);
void arm_add_composite_props(Object *obj);
const ArmCpuPropDesc *arm_prop_for_field(ArmFieldIdx field);
void arm_prop_append_supported_values(const ArmCpuPropDesc *prop,
                                      const ARMISARegisters *host_isar,
                                      QList *out);
void arm_ccsidr_get_blockers(ARMCPU *cpu, const ARMISARegisters *host_isar,
                             strList **blockers);

#endif
