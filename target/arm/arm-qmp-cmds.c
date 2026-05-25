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
#include "qemu/target-info.h"
#include "hw/core/boards.h"
#include "kvm_arm.h"
#include "qapi/error.h"
#include "qapi/visitor.h"
#include "qapi/qobject-input-visitor.h"
#include "qapi/qapi-commands-machine.h"
#include "qapi/qapi-commands-misc-arm.h"
#include "qobject/qdict.h"
#include "qom/qom-qobject.h"
#include "cpu.h"
#include "arm-cpu-props.h"
#include "arm-cpu-models.h"
#include "qobject/qlist.h"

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

CpuPropInfoList *qmp_query_arm_cpu_props_info(Error **errp)
{
    CpuPropInfoList *info = NULL;
    CpuPropInfo *prop_info;
    QList *sv;
    int i;
    const ArmCpuPropDesc *props = get_arm_cpu_props();

    if (!kvm_enabled()) {
        error_setg(errp, "query-arm-cpu-props-info requires KVM");
        return NULL;
    }

    for (i = 0; props[i].name; i++) {
        const ArmCpuPropDesc *pdesc = &props[i];
        const ArmCpuPropDesc *composite_of = arm_prop_get_composite_of(pdesc);

        prop_info = g_new0(CpuPropInfo, 1);
        prop_info->name = g_strdup(pdesc->name);
        prop_info->type = g_strdup(pdesc->type == ARM_PROP_STRING ? "string" :
                                   pdesc->type == ARM_PROP_BOOLEAN ? "boolean" :
                                   pdesc->type == ARM_PROP_NUMERIC ? "number" :
                                   pdesc->type == ARM_PROP_FRACTIONAL ? "string" :
                                   pdesc->type == ARM_PROP_CUSTOM ? pdesc->u.custom_type :
                                   "unknown");

        sv = qlist_new();
        arm_prop_append_supported_values(pdesc,
                                         kvm_arm_get_host_isar(false),
                                         sv);

        prop_info->supported_values = QOBJECT(sv);
        prop_info->composite = NULL;

        if (composite_of) {
            prop_info->composite = g_strdup(composite_of->name);
        }

        QAPI_LIST_PREPEND(info, prop_info);
    }

    return info;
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

CpuModelExpansionInfo *qmp_query_cpu_model_expansion(CpuModelExpansionType type,
                                                     CpuModelInfo *model,
                                                     Error **errp)
{
    CpuModelExpansionInfo *expansion_info;
    const QDict *qdict_in;
    QDict *qdict_out;
    ObjectClass *oc;
    Object *obj;
    const char *name;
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
        i = 0;
        while ((name = cpu_model_advertised_features[i++]) != NULL) {
            if (qdict_get(qdict_in, name)) {
                if (named_model && arm_find_prop(name)) {
                    /*
                     * For named model prop; the processing is done later.
                     * for -cpu host this does not double process as the
                     * arm_cpu_props are distinct from
                     * cpu_model_advertised_features.
                     */
                    continue;
                }
                if (!object_property_set(obj, name, visitor, &err)) {
                    break;
                }
            }
        }

        if (kvm_enabled()) {
            /* Set properties in order of model->props definition */
            const QDictEntry *entry;
            for (entry = qdict_first(qdict_in);
                 entry; entry = qdict_next(qdict_in, entry)) {
                const char *nm = qdict_entry_key(entry);

                if (!arm_find_prop(nm)) {
                    continue;
                }

                if (!object_property_set(obj, nm, visitor, &err)) {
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
        if (prop && !(named_model && arm_find_prop(name))) {
            QObject *value;

            assert(prop->get);
            value = object_property_get_qobject(obj, name, &error_abort);

            qdict_put_obj(qdict_out, name, value);
        }
    }

    if (kvm_enabled()) {
        const ArmCpuPropDesc *props = get_arm_cpu_props();
        for (i = 0; props[i].name; i++) {
            ObjectProperty *prop = object_property_find(obj, props[i].name);

            if (prop) {
                QObject *value;

                assert(prop->get);
                value = object_property_get_qobject(obj, props[i].name,
                                                    &error_abort);
                qdict_put_obj(qdict_out, props[i].name, value);
            }
        }

        if (named_model) {

            const ArmCpuPropDesc *composite_props = get_arm_composite_props();
            for (i = 0; composite_props[i].name; i++) {
                ObjectProperty *prop = object_property_find(obj, composite_props[i].name);

                if (prop) {
                    QObject *value;

                    assert(prop->get);
                    value = object_property_get_qobject(obj, composite_props[i].name,
                                                        &error_abort);
                    qdict_put_obj(qdict_out, composite_props[i].name, value);
                }
            }
        }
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

    /* calcualte blockers */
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
