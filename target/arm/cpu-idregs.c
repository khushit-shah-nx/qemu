/*
 * ARM ID register field table.
 *
 * Builds the per-id-register field descriptor arrays and the global
 * arm_idregs[] table.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "qemu/osdep.h"
#include "cpu.h"
#include "cpu-idregs.h"
#include "cpu-sysregs.h"
#include "qemu/error-report.h"
#include "qapi/error.h"
#include "arm-cpu-props.h"

/*
 * Generate an array of architecturely defined values for each field
 * in arch-value format
 */
#define IDREG_START(reg)
#define IDREG_END(reg)
#define IDREG_FIELD_START(reg, field, shift, length, safe, defval) \
    static const ArmIdRegArchVal reg##_##field##_arch_vals[] = {
#define IDREG_FIELD_ARCH_VAL(v, n) { (v), (n) },
#define IDREG_FIELD_ARCH_VAL_ANY   { 0xffffffffUL, NULL },
#define IDREG_FIELD_END(reg, field) \
    };
#include "cpu-idregs.h.inc"
#undef IDREG_START
#undef IDREG_END
#undef IDREG_FIELD_START
#undef IDREG_FIELD_ARCH_VAL
#undef IDREG_FIELD_ARCH_VAL_ANY
#undef IDREG_FIELD_END
/* generate an array of per-register ArmIdRegField[] descriptors */
#define IDREG_FIELD_ARCH_VAL(v, n)
#define IDREG_FIELD_ARCH_VAL_ANY
#define IDREG_FIELD_END(reg, field)
#define IDREG_START(reg) \
    static ArmIdRegField reg##_fields[] = {

#define IDREG_END(reg) \
    };

#define IDREG_FIELD_START(reg, field, _shift, _length, safe, defval)  \
    {                                                                 \
        .idx = ARM_FIELD_IDX(reg, field),                             \
        .name = #field,                                               \
        .shift = (_shift),                                            \
        .length = (_length),                                          \
        .safe_rule = IDREG_SAFE_##safe,                               \
        .default_val = (defval),                                      \
        .arch_vals = (ArmIdRegArchVal *)reg##_##field##_arch_vals,    \
        .arch_vals_count = ARRAY_SIZE(reg##_##field##_arch_vals),     \
    },
#include "cpu-idregs.h.inc"
#undef IDREG_START
#undef IDREG_END
#undef IDREG_FIELD_START
#undef IDREG_FIELD_ARCH_VAL
#undef IDREG_FIELD_END

/* generate an array of top level ID registers */
#define IDREG_END(reg)
#define IDREG_FIELD_START(reg, field, shift, length, safe, defval)
#define IDREG_FIELD_ARCH_VAL(v, n)
#define IDREG_FIELD_ARCH_VAL_ANY
#define IDREG_FIELD_END(reg, field)

#define IDREG_START(reg) \
    [reg##_IDX] = { \
        .name = #reg, \
        .fields = reg##_fields, \
        .fields_count = ARRAY_SIZE(reg##_fields), \
        .writable_mask = 0, \
    },

ArmIdReg arm_idregs[NUM_ID_IDX] = {
#include "cpu-idregs.h.inc"
};
#undef IDREG_START
#undef IDREG_END
#undef IDREG_FIELD_START
#undef IDREG_FIELD_ARCH_VAL
#undef IDREG_FIELD_END


/* Per-register field position enums (0..N-1 inside each register). */
#define IDREG_START(reg) enum {
#define IDREG_END(reg)   reg##_FIELD_POS__MAX };
#define IDREG_FIELD_START(reg, field, shift, length, safe, defval) \
    reg##_FIELD_POS_##field,
#define IDREG_FIELD_ARCH_VAL(v, n)
#define IDREG_FIELD_ARCH_VAL_ANY
#define IDREG_FIELD_END(reg, field)

#include "cpu-idregs.h.inc"

#undef IDREG_FIELD_END
#undef IDREG_FIELD_ARCH_VAL_ANY
#undef IDREG_FIELD_ARCH_VAL
#undef IDREG_FIELD_START
#undef IDREG_END
#undef IDREG_START

/* Flat ArmFieldIdx -> {reg, field slot, shift, length}. */
#define IDREG_START(reg)
#define IDREG_END(reg)
#define IDREG_FIELD_START(reg, field, _shift, _length, safe, defval) \
    [ARM_FIELD_##reg##_##field] = {                                  \
        .reg_idx = reg##_EL1_IDX,                                    \
        .field_idx = reg##_FIELD_POS_##field,                        \
        .shift = (_shift),                                           \
        .length = (_length),                                         \
    },
#define IDREG_FIELD_ARCH_VAL(v, n)
#define IDREG_FIELD_ARCH_VAL_ANY
#define IDREG_FIELD_END(reg, field)

const ArmIdRegFieldLoc arm_field_locs[ARM_FIELD__MAX] = {
#include "cpu-idregs.h.inc"
};

#undef IDREG_FIELD_END
#undef IDREG_FIELD_ARCH_VAL_ANY
#undef IDREG_FIELD_ARCH_VAL
#undef IDREG_FIELD_START
#undef IDREG_END
#undef IDREG_START

void arm_idreg_field_read(const ARMISARegisters *isar, ArmFieldIdx field,
                          uint64_t *value)
{
    ARMIDRegisterIdx reg_idx = ARM_FIELD_REG(field);
    uint64_t reg_value = isar->idregs[reg_idx];
    uint32_t shift = ARM_FIELD_SHIFT(field);
    uint32_t length = ARM_FIELD_LENGTH(field);

    *value = extract64(reg_value, shift, length);
}

bool arm_idreg_field_write(ARMCPU *cpu, ArmFieldIdx field, uint64_t value,
                           Error **errp)
{
    ARMIDRegisterIdx reg_idx = ARM_FIELD_REG(field);
    uint64_t reg_value = cpu->isar.idregs[reg_idx];
    uint32_t shift = ARM_FIELD_SHIFT(field);
    uint32_t length = ARM_FIELD_LENGTH(field);
    ArmIdReg *reg;
    ArmIdRegField *fdesc;

    if (length < 64 && value > ((1ULL << length) - 1)) {
        reg = &arm_idregs[reg_idx];
        fdesc = &reg->fields[ARM_FIELD_REG_FIELD(field)];

        error_setg(errp, "value %" PRIu64 " is too large for field %s.%s",
                   value, reg->name, fdesc->name);
        return false;
    }

    cpu->isar.idregs[reg_idx] = deposit64(reg_value, shift,
        length, value);
    return true;
}

static const ArmIdRegField *arm_get_field_desc(ArmFieldIdx field)
{
    ARMIDRegisterIdx reg_idx = ARM_FIELD_REG(field);
    uint16_t field_idx = ARM_FIELD_REG_FIELD(field);
    return &arm_idregs[reg_idx].fields[field_idx];
}

const char *arm_arch_val_name(ArmFieldIdx field, uint64_t val)
{
    uint32_t i;
    const ArmIdRegField *f = arm_get_field_desc(field);

    for (i = 0; i < f->arch_vals_count; i++) {
        if (f->arch_vals[i].value == val && f->arch_vals[i].name) {
            return f->arch_vals[i].name;
        }
    }
    return NULL;
}

bool arm_arch_val_from_name(ArmFieldIdx field, const char *name,
                            uint64_t *val)
{
    uint32_t i;
    ArmIdRegArchVal *av;
    const ArmIdRegField *f = arm_get_field_desc(field);

    for (i = 0; i < f->arch_vals_count; i++) {
        av = &f->arch_vals[i];

        if (av->name && g_ascii_strcasecmp(av->name, name) == 0) {
            *val = av->value;
            return true;
        }
    }
    return false;
}

bool arm_field_is_idreg_any(ArmFieldIdx field)
{
    const ArmIdRegField *f = arm_get_field_desc(field);

    return f->arch_vals_count == 1 &&
           f->arch_vals[0].value == 0xffffffffUL &&
           f->arch_vals[0].name == NULL;
}

void arm_idreg_field_reset_to_default(ARMCPU *cpu, ArmFieldIdx field)
{
    const ArmIdRegField *f = arm_get_field_desc(field);
    ARMIDRegisterIdx reg_idx = ARM_FIELD_REG(field);

    cpu->isar.idregs[reg_idx] = deposit64(cpu->isar.idregs[reg_idx],
                                           f->shift, f->length,
                                           f->default_val);
}

void arm_idregs_reset_to_defaults(ARMCPU *cpu)
{
    int i;
    uint32_t j;
    ArmIdReg *reg;

    for (i = 0; i < NUM_ID_IDX; i++) {
        reg = &arm_idregs[i];

        if (!reg->name) {
            warn_report("target/arm: no field table for ID register slot"
                        " %d; cpu->isar.idregs[%d] left at 0x%016"
                        PRIx64, i,
                        i, cpu->isar.idregs[i]);
            continue;
        }

        cpu->isar.idregs[i] = 0;
        for (j = 0; j < reg->fields_count; j++) {
            arm_idreg_field_reset_to_default(cpu, reg->fields[j].idx);
        }
    }
}

bool arm_field_check_val_safe(ArmFieldIdx field, uint64_t val,
                              const ARMISARegisters *host_isar)
{
    const ArmIdRegField *f = arm_get_field_desc(field);
    uint64_t host_val;

    arm_idreg_field_read(host_isar, f->idx, &host_val);
    switch (f->safe_rule) {
    case IDREG_SAFE_LOWER:
        return val <= host_val;
    case IDREG_SAFE_HIGHER:
        return val >= host_val;
    case IDREG_SAFE_HIGHER_OR_ZERO:
        return val >= host_val || val == 0;
    case IDREG_SAFE_SIGNED_LOWER:
        return sextract64(val, 0, f->length) <=
                sextract64(host_val, 0, f->length);
    case IDREG_SAFE_EXACT:
        return val == host_val || val == f->default_val;
    case IDREG_SAFE_ANY:
        return true;
    default:
        return false;
    }
    return false;
}

bool arm_idregs_validate_safe_rule(ARMCPU *cpu,
                                   const ARMISARegisters *host_isar,
                                   Error **errp)
{
    const ArmIdRegField *err_field = NULL;

    for (int i = 0; i < NUM_ID_IDX; i++) {
        const ArmIdReg *reg = &arm_idregs[i];
        if (!reg->name) {
            continue;
        }

        for (uint32_t j = 0; j < reg->fields_count; j++) {
            uint64_t val;
            const ArmIdRegField *f = &reg->fields[j];
            arm_idreg_field_read(&cpu->isar, f->idx, &val);
            if (!arm_field_check_val_safe(f->idx, val, host_isar)) {
                err_field = f;
                error_setg(errp, "value %" PRIu64 " is not safe for field"
                           " %s.%s", val, reg->name, f->name);
                goto ret;
            }
        }
    }
ret:
    if (err_field) {
        const ArmCpuPropDesc *prop = arm_prop_for_field(err_field->idx);
        if (prop) {
            error_prepend(errp, "Property %s: ", prop->name);
        }
        return false;
    }

    return true;
}

bool arm_field_is_writable(ArmFieldIdx field)
{
    uint64_t field_mask = arm_get_field_mask(field);

    return (arm_idregs[ARM_FIELD_REG(field)].writable_mask & field_mask)
           == field_mask;
}

bool arm_field_skip_writeback_always(ArmFieldIdx field)
{
    /*
     * GIC is handled gic-version property, and the values are fabricated
     * by KVM when the device is created. Skip writeback always.
     *
     * KVM does not allow writing 0 to COPDBG, this leads to an error
     * when trying to boot model on hosts that supports Aarch32.
     * So, skip writeback always for COPDBG for now.
     */
    return field == ARM_FIELD_ID_AA64PFR0_GIC
            || field == ARM_FIELD_ID_PFR1_GIC
            || field == ARM_FIELD_ID_DFR0_COPDBG;
}

bool arm_field_skip_writeback_if_not_writable(ArmFieldIdx field)
{
    /*
     * Even for an AArch64 guest, KVM writes ARM_FIELD_ID_DFR0_PMU.
     * Furthermore, they are not exposed as writable fields on fully
     * AArch64 hosts. So, we skip writing them back to KVM if the field
     * is not writable on host.
     */
    return field == ARM_FIELD_ID_DFR0_PMU;
}

uint64_t arm_get_field_mask(ArmFieldIdx field)
{
    uint64_t field_mask;

    if (ARM_FIELD_LENGTH(field) == 64) {
        field_mask = UINT64_MAX;
    } else {
        field_mask = ((1ULL << ARM_FIELD_LENGTH(field)) - 1)
                          << ARM_FIELD_SHIFT(field);
    }
    return field_mask;
}

/*
 * Some fields which may not be writable but can be disabled or set
 * to host by not passing appropiate vCPU init flags.
 * These is needed because supported values are derived from scract-vCPU.
 * Actual vCPU and scratch vCPU might have different init flags.
 */
static bool arm_field_supports_off_via_vcpu_flags(ArmFieldIdx field)
{
    /* sve and pauth can be disabled by not passing appropiate vCPU init flags */
    switch (field) {
    case ARM_FIELD_ID_AA64PFR0_SVE:
    case ARM_FIELD_ID_AA64ISAR1_APA:
    case ARM_FIELD_ID_AA64ISAR1_API:
    case ARM_FIELD_ID_AA64ISAR2_APA3:
    case ARM_FIELD_ID_AA64ISAR1_GPA:
    case ARM_FIELD_ID_AA64ISAR2_GPA3:
    case ARM_FIELD_ID_AA64ISAR1_GPI:
        return true;
    default:
        return false;
    }
}

void arm_field_foreach_supported_arch_val(ArmFieldIdx field,
                                          const ARMISARegisters *host_isar,
                                          ArmFieldValVisitor fn, void *opaque)
{
    const ArmIdRegField *f = arm_get_field_desc(field);
    uint64_t host_val;

    assert(!arm_field_is_idreg_any(field));

    arm_idreg_field_read(host_isar, field, &host_val);

    if (!arm_field_is_writable(field)) {
        const char *name = arm_arch_val_name(field, host_val);
        if (name) {
            fn(name, host_val, opaque);
        }

        /* not writable, but can be disabled. */
        if (arm_field_supports_off_via_vcpu_flags(field) && host_val != 0) {
            uint64_t off_val = 0;
            const char *off_name = arm_arch_val_name(field, off_val);
            if (off_name) {
                fn(off_name, off_val, opaque);
            }
        }

        return;
    }

    for (uint32_t i = 0; i < f->arch_vals_count; i++) {
        if (f->arch_vals[i].name &&
            arm_field_check_val_safe(f->idx, f->arch_vals[i].value, host_isar)) {
            fn(f->arch_vals[i].name, f->arch_vals[i].value, opaque);
        }
    }
}

char *arm_field_supported_numeric_range(ArmFieldIdx field,
                                        const ARMISARegisters *host_isar)
{
    const ArmIdRegField *f = arm_get_field_desc(field);
    uint64_t host_val;
    uint64_t max;

    if (f->length == 64) {
        max = UINT64_MAX;
    } else {
        max = (1ULL << f->length) - 1;
    }

    arm_idreg_field_read(host_isar, field, &host_val);

    if (!arm_field_is_writable(field)) {
        return g_strdup_printf("%" PRIu64, host_val);
    }

    switch (f->safe_rule) {
    case IDREG_SAFE_LOWER:
        return g_strdup_printf("0-%" PRIu64, host_val);
    case IDREG_SAFE_HIGHER:
        return g_strdup_printf("%" PRIu64 "-%" PRIu64, host_val, max);
    case IDREG_SAFE_HIGHER_OR_ZERO:
        if (host_val <= 1) {
            return g_strdup_printf("0-%" PRIu64, max);
        }
        return g_strdup_printf("0,%" PRIu64 "-%" PRIu64, host_val, max);
    case IDREG_SAFE_SIGNED_LOWER:
        g_assert_not_reached();
    case IDREG_SAFE_EXACT:
        if (f->default_val != host_val) {
            return g_strdup_printf("%" PRIu64 ",%" PRIu64,
                                   f->default_val, host_val);
        }
        return g_strdup_printf("%" PRIu64, host_val);
    case IDREG_SAFE_ANY:
        return g_strdup_printf("0-%" PRIu64, max);
    default:
        return g_strdup_printf("%" PRIu64, host_val);
    }
}

void arm_idregs_get_blockers(ARMCPU *cpu,
                             const ARMISARegisters *host_isar,
                             strList **blockers)
{
    for (int i = 0; i < NUM_ID_IDX; i++) {
        const ArmIdReg *reg = &arm_idregs[i];
        if (!reg->name) {
            continue;
        }

        for (uint32_t j = 0; j < reg->fields_count; j++) {
            const ArmIdRegField *f = &reg->fields[j];
            uint64_t model_val, host_val;

            arm_idreg_field_read(&cpu->isar, f->idx, &model_val);
            arm_idreg_field_read(host_isar, f->idx, &host_val);

            if (!arm_field_is_writable(f->idx)
                && !arm_field_skip_writeback_always(f->idx)
                && !arm_field_skip_writeback_if_not_writable(f->idx)
                && model_val != host_val
                && !(arm_field_supports_off_via_vcpu_flags(f->idx)
                     && model_val == 0)) {
                const ArmCpuPropDesc *prop = arm_prop_for_field(f->idx);
                if (prop) {
                    QAPI_LIST_PREPEND(*blockers, g_strdup(prop->name));
                } else {
                    QAPI_LIST_PREPEND(*blockers,
                        g_strdup_printf("idreg_%s_%s", reg->name, f->name));
                }
                continue;
            }

            if (arm_field_is_writable(f->idx)
                && !arm_field_check_val_safe(f->idx, model_val, host_isar)
                && !arm_field_skip_writeback_always(f->idx)) {
                const ArmCpuPropDesc *prop = arm_prop_for_field(f->idx);
                if (prop) {
                    QAPI_LIST_PREPEND(*blockers, g_strdup(prop->name));
                } else {
                    QAPI_LIST_PREPEND(*blockers,
                        g_strdup_printf("idreg_%s_%s", reg->name, f->name));
                }
            }
        }
    }
}
