/*
 *   ARM ID register field table declarations
 *
 *   SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef CPU_IDREGS_H
#define CPU_IDREGS_H

typedef enum ArmIdRegSafeRule {
    IDREG_SAFE_LOWER,
    IDREG_SAFE_HIGHER,
    IDREG_SAFE_HIGHER_OR_ZERO,
    IDREG_SAFE_SIGNED_LOWER,
    IDREG_SAFE_EXACT,
    IDREG_SAFE_ANY,
} ArmIdRegSafeRule;

#define DCZID_EL0_EL1_IDX         DCZID_EL0_IDX
#define CTR_EL0_EL1_IDX           CTR_EL0_IDX
#define CLIDR_EL1_EL1_IDX         CLIDR_EL1_IDX

/* ArmFieldIdx: per-field enum generated from cpu-idregs.h.inc */
#define IDREG_START(reg)
#define IDREG_END(reg)
#define IDREG_FIELD_START(reg, field, shift, length, safe, defval) \
    ARM_FIELD_##reg##_##field,
#define IDREG_FIELD_ARCH_VAL(v, n)
#define IDREG_FIELD_ARCH_VAL_ANY
#define IDREG_FIELD_END(reg, field)
typedef enum ArmFieldIdx {
#include "cpu-idregs.h.inc"
    ARM_FIELD__MAX,
} ArmFieldIdx;
#undef IDREG_FIELD_END
#undef IDREG_FIELD_ARCH_VAL_ANY
#undef IDREG_FIELD_ARCH_VAL
#undef IDREG_FIELD_START
#undef IDREG_END
#undef IDREG_START

typedef struct ArmIdRegFieldLoc {
    ARMIDRegisterIdx reg_idx;
    uint16_t field_idx;
    uint8_t shift;
    uint8_t length;
} ArmIdRegFieldLoc;
extern const ArmIdRegFieldLoc arm_field_locs[ARM_FIELD__MAX];
#define ARM_FIELD_REG(idx)       (arm_field_locs[(idx)].reg_idx)
#define ARM_FIELD_REG_FIELD(idx) (arm_field_locs[(idx)].field_idx)
#define ARM_FIELD_SHIFT(idx)     (arm_field_locs[(idx)].shift)
#define ARM_FIELD_LENGTH(idx)    (arm_field_locs[(idx)].length)
#define ARM_FIELD_IDX(reg, field) ARM_FIELD_##reg##_##field

typedef struct ArmIdRegArchVal {
    uint64_t value;
    const char *name;
} ArmIdRegArchVal;

typedef struct ArmIdRegField {
    ArmFieldIdx idx;
    const char *name;
    uint32_t shift;
    uint32_t length;
    ArmIdRegSafeRule safe_rule;
    uint64_t default_val;
    ArmIdRegArchVal *arch_vals;
    uint32_t arch_vals_count;
} ArmIdRegField;

typedef struct ArmIdReg {
    const char *name;
    struct ArmIdRegField *fields;
    uint32_t fields_count;
    uint64_t writable_mask;
} ArmIdReg;

extern ArmIdReg arm_idregs[NUM_ID_IDX];

void arm_idreg_field_read(const ARMISARegisters *isar, ArmFieldIdx field,
                          uint64_t *value);
bool arm_idreg_field_write(ARMCPU *cpu, ArmFieldIdx field,
                           uint64_t value, Error **errp);
const char *arm_arch_val_name(ArmFieldIdx field, uint64_t val);
bool arm_arch_val_from_name(ArmFieldIdx field, const char *name,
                            uint64_t *val);
bool arm_field_is_idreg_any(ArmFieldIdx field);
void arm_idreg_field_reset_to_default(ARMCPU *cpu, ArmFieldIdx field);
void arm_idregs_reset_to_defaults(ARMCPU *cpu);

/*
 * Validate the ID registers values against safe values tags with host vals
 */
bool arm_idregs_validate_safe_rule(ARMCPU *cpu,
    const ARMISARegisters *host_isar,
    Error **errp);
bool arm_field_check_val_safe(ArmFieldIdx field, uint64_t val,
    const ARMISARegisters *host_isar);

bool arm_field_is_writable(ArmFieldIdx field);

bool arm_field_skip_writeback_always(ArmFieldIdx field);

bool arm_field_skip_writeback_if_not_writable(ArmFieldIdx field);

uint64_t arm_get_field_mask(ArmFieldIdx field);

typedef void (*ArmFieldValVisitor)(const char *name, uint64_t value,
                                    void *opaque);
void arm_field_foreach_supported_arch_val(ArmFieldIdx field,
           const ARMISARegisters *host_isar,
           ArmFieldValVisitor fn, void *opaque);
char *arm_field_supported_numeric_range(ArmFieldIdx field,
           const ARMISARegisters *host_isar);
void arm_idregs_get_blockers(ARMCPU *cpu,
                             const ARMISARegisters *host_isar,
                             strList **blockers);

#endif /* CPU_IDREGS_H */
