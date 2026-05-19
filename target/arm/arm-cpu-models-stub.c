/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * ARM named CPU model definitions - stub implementation.
 */
#include "qemu/osdep.h"
#include "cpu.h"
#include "arm-cpu-models.h"


const ArmNamedCpuModel *arm_find_model(const char *name)
{
    return NULL;
}

void arm_cpu_class_check_missing_features(ARMCPUClass *acc, strList **blockers)
{
    return;
}
