/*
 * ARM named CPU models stubs.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "cpu-models.h"
#include "kvm_arm.h"

const ArmNamedCpuModel *arm_find_model(const char *name)
{
    return NULL;
}

void arm_cpu_class_check_missing_features(ARMCPUClass *acc,
                                          Object *host_obj,
                                          strList **blockers)
{
}
