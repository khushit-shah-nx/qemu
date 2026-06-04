/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * ARM CPU feature properties - stub implementation.
 */
#include "qemu/osdep.h"
#include "cpu.h"
#include "arm-cpu-props.h"

const ArmCpuPropDesc *arm_find_prop(const char *name)
{
    return NULL;
}

void arm_prop_append_supported_values(const ArmCpuPropDesc *prop,
    const ARMISARegisters *host_isar,
    QList *out)
{
        return;

}

const ArmCpuPropDesc *arm_prop_get_composite_of(const ArmCpuPropDesc *prop)
{
    return NULL;
}

static const ArmCpuPropDesc empty_props[] = { {.name = NULL} };
const ArmCpuPropDesc *get_arm_cpu_props(void)
{
    return empty_props;
}

const ArmCpuPropDesc *get_arm_composite_props(void)
{
    return empty_props;
}
