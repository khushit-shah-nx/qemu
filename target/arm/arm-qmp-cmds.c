/*
 * QEMU monitor.c for ARM.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#include "qemu/osdep.h"
#include "qemu/error-report.h"
#include "qemu/target-info.h"
#include "hw/core/boards.h"
#include "kvm_arm.h"
#include "qapi/error.h"
#include "qapi/visitor.h"
#include "qapi/qobject-input-visitor.h"
#include "qapi/qapi-commands-machine.h"
#include "qapi/qapi-commands-misc-arm.h"
#include "qobject/qdict.h"
#include "qobject/qnum.h"
#include "qom/qom-qobject.h"
#include <linux/kvm.h>
#include "system/kvm.h"
#include "cpu.h"
#include "cpu-models.h"

static GICCapability *gic_cap_new(int version)
{
    GICCapability *cap = g_new0(GICCapability, 1);
    cap->version = version;
    /* by default, support none */
    cap->emulated = false;
    cap->kernel = false;
    return cap;
}

GICCapabilityList *qmp_query_gic_capabilities(Error **errp)
{
    GICCapabilityList *head = NULL;
    GICCapability *v2 = gic_cap_new(2), *v3 = gic_cap_new(3);

    v2->emulated = true;
    v3->emulated = true;

    if (kvm_enabled()) {
        arm_gic_cap_kvm_probe(v2, v3);
    }

    QAPI_LIST_PREPEND(head, v2);
    QAPI_LIST_PREPEND(head, v3);

    return head;
}

QEMU_BUILD_BUG_ON(ARM_MAX_VQ > 16);

/*
 * These are cpu model features we want to advertise. The order here
 * matters as this is the order in which qmp_query_cpu_model_expansion
 * will attempt to set them. If there are dependencies between features,
 * then the order that considers those dependencies must be used.
 */
static const char *cpu_model_advertised_features[] = {
    "aarch64", "pmu", "sve",
    "sve128", "sve256", "sve384", "sve512",
    "sve640", "sve768", "sve896", "sve1024", "sve1152", "sve1280",
    "sve1408", "sve1536", "sve1664", "sve1792", "sve1920", "sve2048",
    "kvm-no-adjvtime", "kvm-steal-time",
    "pauth", "pauth-impdef", "pauth-qarma3", "pauth-qarma5",
    NULL
};

CpuPropertyInfoList *qmp_query_cpu_props_info(Error **errp)
{
    CpuPropertyInfoList *head = NULL;
    const ARMISARegisters *host_isar;
    ObjectPropertyIterator iter;
    ObjectProperty *prop;
    Error *err = NULL;
    ObjectClass *oc;
    Object *obj;

    if (!kvm_enabled()) {
        error_setg(errp, "query-cpu-props-info requires KVM");
        return NULL;
    }

    oc = cpu_class_by_name(TYPE_ARM_CPU, "host");
    if (!oc) {
        error_setg(errp, "The 'host' CPU type is not available");
        return NULL;
    }

    host_isar = kvm_arm_get_host_isar();

    /* Spin up a scratch "host" vCPU object and walk its QOM properties. */
    obj = object_new_with_class(oc);
    arm_cpu_finalize_features(ARM_CPU(obj), &err);
    if (err) {
        error_propagate(errp, err);
        object_unref(obj);
        return NULL;
    }

    object_property_iter_init(&iter, obj);
    while ((prop = object_property_iter_next(&iter))) {
        CpuPropertyInfo *info;

        if (g_str_has_prefix(prop->name, "SYSREG_")) {
            const ARM64SysRegField *field = prop->opaque;
            CpuPropertyValueRangeList *ranges = NULL;
            ArmFieldValueSet *vs = NULL;

            info = g_new0(CpuPropertyInfo, 1);
            info->name = g_strdup(prop->name);
            info->type = CPU_PROPERTY_TYPE_NUMBER;

            kvm_arm_field_get_supported_values(field, host_isar, &vs);
            for (size_t k = 0; k < vs->n_ranges; k++) {
                CpuPropertyValueRange *r = g_new0(CpuPropertyValueRange, 1);
                r->min = vs->ranges[k].min;
                r->max = vs->ranges[k].max;
                QAPI_LIST_PREPEND(ranges, r);
            }
            info->u.number.supported_values = ranges;

            g_free(vs->ranges);
            g_free(vs);
        } else if (g_strv_contains(cpu_model_advertised_features, prop->name)) {
            bool cur = object_property_get_bool(obj, prop->name, &error_abort);
            boolList *values = NULL;

            info = g_new0(CpuPropertyInfo, 1);
            info->name = g_strdup(prop->name);
            info->type = CPU_PROPERTY_TYPE_BOOLEAN;

            /*
             * "off" is always supported. "on" is only supported when the
             * host already has the feature enabled.
             */
            QAPI_LIST_PREPEND(values, false);
            if (cur) {
                QAPI_LIST_PREPEND(values, true);
            }
            info->u.boolean.supported_values = values;
        } else {
            continue;
        }

        QAPI_LIST_PREPEND(head, info);
    }

    object_unref(obj);
    return head;
}

CpuModelExpansionInfo *qmp_query_cpu_model_expansion(CpuModelExpansionType type,
                                                     CpuModelInfo *model,
                                                     Error **errp)
{
    CpuModelExpansionInfo *expansion_info;
    ObjectPropertyIterator iter;
    const QDict *qdict_in;
    ObjectProperty *idregprop;
    QDict *qdict_out;
    ObjectClass *oc;
    Object *obj;
    const char *name;
    int fdarray[3];
    bool named_model = (arm_find_model(model->name) != NULL);
    int i;

    if (type != CPU_MODEL_EXPANSION_TYPE_FULL) {
        error_setg(errp, "The requested expansion type is not supported");
        return NULL;
    }

    if (!kvm_enabled() && !strcmp(model->name, "host")) {
        error_setg(errp, "The CPU type '%s' requires KVM", model->name);
        return NULL;
    }

    if (!kvm_enabled() && named_model) {
        error_setg(errp, "The CPU type '%s' requires KVM", model->name);
        return NULL;
    }

    oc = cpu_class_by_name(TYPE_ARM_CPU, model->name);
    if (!oc) {
        error_setg(errp, "The CPU type '%s' is not a recognized ARM CPU type",
                   model->name);
        return NULL;
    }

    if (kvm_enabled()) {
        bool supported = false;

        if (!strcmp(model->name, "host") || !strcmp(model->name, "max")) {
            /* These are kvmarm's recommended cpu types */
            supported = true;
        } else if (named_model) {
            supported = true;
        } else if (current_machine->cpu_type) {
            const char *cpu_type = current_machine->cpu_type;
            int len = strlen(cpu_type) - strlen(ARM_CPU_TYPE_SUFFIX);

            if (strlen(model->name) == len &&
                !strncmp(model->name, cpu_type, len)) {
                /* KVM is enabled and we're using this type, so it works. */
                supported = true;
            }
        }
        if (!supported) {
            error_setg(errp, "We cannot guarantee the CPU type '%s' works "
                             "with KVM on this host", model->name);
            return NULL;
        }
    }

    obj = object_new(object_class_get_name(oc));

    if (kvm_enabled()) {
        uint32_t init_features0, target;
        bool success;

        success = kvm_arm_create_scratch_max_host_vcpu(fdarray, &init_features0,
                                                       &target, errp);
        if (!success) {
            return NULL;
        }
    }

    if (model->props) {
        Visitor *visitor;
        Error *err = NULL;

        visitor = qobject_input_visitor_new(model->props);
        if (!visit_start_struct(visitor, "model.props", NULL, 0, errp)) {
            visit_free(visitor);
            object_unref(obj);
            return NULL;
        }

        qdict_in = qobject_to(QDict, model->props);

        for (const QDictEntry *entry = qdict_first(qdict_in);
                 entry != NULL; entry = qdict_next(qdict_in, entry)) {
            const char *key = qdict_entry_key(entry);
            QObject *val_obj = qdict_entry_value(entry);
            ObjectProperty *prop;
            Visitor *v;
            bool success;
            uint64_t val;

            prop = object_property_find(obj, key);

            if (!g_str_has_prefix(key, "SYSREG_")) {
                continue;
            }

            /* consume the prop to avoid unexpected parameter */
            if (!visit_type_uint64(visitor, key, &val, errp)) {
                return NULL;
            }

            v = qobject_input_visitor_new(val_obj);

            if (!object_property_set(obj, key, v, errp)) {
                visit_free(v);
                return NULL;
            }

            if (kvm_enabled()) {
                success = kvm_idreg_write_scratch_vcpu(fdarray[2], v, key,
                                                       prop->opaque, errp);
                if (!success) {
                    visit_free(v);
                    return NULL;
                }
            }
            visit_free(v);
        }

        i = 0;
        while ((name = cpu_model_advertised_features[i++]) != NULL) {
            if (qdict_get(qdict_in, name)) {
                if (!object_property_set(obj, name, visitor, &err)) {
                    break;
                }
            }
        }

        if (!err) {
            visit_check_struct(visitor, &err);
        }
        if (!err) {
            arm_cpu_finalize_features(ARM_CPU(obj), &err);
        }

        if (kvm_enabled()) {
            kvm_arm_destroy_scratch_host_vcpu(fdarray);
        }
        visit_end_struct(visitor, NULL);
        visit_free(visitor);
        if (err) {
            object_unref(obj);
            error_propagate(errp, err);
            return NULL;
        }
    } else {
        arm_cpu_finalize_features(ARM_CPU(obj), &error_abort);
    }

    expansion_info = g_new0(CpuModelExpansionInfo, 1);
    expansion_info->model = g_malloc0(sizeof(*expansion_info->model));
    expansion_info->model->name = g_strdup(model->name);

    qdict_out = qdict_new();

    i = 0;
    while ((name = cpu_model_advertised_features[i++]) != NULL) {
        ObjectProperty *prop = object_property_find(obj, name);
        if (prop) {
            QObject *value;

            assert(prop->get);
            value = object_property_get_qobject(obj, name, &error_abort);

            qdict_put_obj(qdict_out, name, value);
        }
    }

    object_property_iter_init(&iter, obj);

    while ((idregprop = object_property_iter_next(&iter))) {
        QObject *value;

        if (!g_str_has_prefix(idregprop->name, "SYSREG_")) {
            continue;
        }
        value = object_property_get_qobject(obj, idregprop->name, &error_abort);
        qdict_put_obj(qdict_out, idregprop->name, value);
    }

    if (!qdict_size(qdict_out)) {
        qobject_unref(qdict_out);
    } else {
        expansion_info->model->props = QOBJECT(qdict_out);
    }

    object_unref(obj);

    return expansion_info;
}

static void arm_cpu_add_definition(gpointer data, gpointer user_data)
{
    ObjectClass *oc = data;
    CpuDefinitionInfoList **cpu_list = user_data;
    CpuDefinitionInfo *info;
    const char *typename;

    typename = object_class_get_name(oc);
    info = g_malloc0(sizeof(*info));
    info->name = cpu_model_from_type(typename);
    info->q_typename = g_strdup(typename);

    /* calculate blockers */
    if (kvm_enabled()
            && !g_str_equal(info->name, "host")
            && !g_str_equal(info->name, "max")
            && arm_find_model(info->name) != NULL) {
        arm_cpu_class_check_missing_features(ARM_CPU_CLASS(oc),
                                    &info->unavailable_features);
        if (info->unavailable_features) {
            info->has_unavailable_features = true;
        }
    }

    QAPI_LIST_PREPEND(*cpu_list, info);
}

CpuDefinitionInfoList *qmp_query_cpu_definitions(Error **errp)
{
    CpuDefinitionInfoList *cpu_list = NULL;
    GSList *list;

    list = object_class_get_list(target_cpu_type(), false);
    g_slist_foreach(list, arm_cpu_add_definition, &cpu_list);
    g_slist_free(list);

    return cpu_list;
}
