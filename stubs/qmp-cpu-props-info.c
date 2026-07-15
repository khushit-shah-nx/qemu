/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qapi/qapi-commands-machine.h"

CpuPropertyInfoList *
qmp_query_cpu_props_info(Error **errp)
{
    error_setg(errp, "CPU model properties are not supported on this target");
    return NULL;
}
