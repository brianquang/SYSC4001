#ifndef SYSC4001_VM_H
#define SYSC4001_VM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VM_NO_PAGE SIZE_MAX
#define VM_MEMORY_ACCESS_NS 100ULL
#define VM_PAGE_IN_NS 5000000ULL
#define VM_DIRTY_WRITE_BACK_NS 5000000ULL

typedef enum {
    VM_POLICY_FIFO = 0,
    VM_POLICY_LRU = 1,
    VM_POLICY_CLOCK = 2
} VmPolicy;

typedef struct {
    size_t page_size;
    size_t virtual_pages;
    size_t frame_count;
} VmConfig;

typedef struct {
    unsigned long long access_id;
    uint64_t address;
    char operation; /* 'R' for read or 'W' for write. */
} VmAccess;

typedef struct {
    size_t frame;
    bool page_fault;
    size_t evicted_page; /* VM_NO_PAGE when no resident page was evicted. */
    bool write_back;
} VmOutcome;

typedef struct VmOutput VmOutput;

/*
 * Validate config.
 *
 * config: virtual-memory geometry to validate.
 *
 * page_size must be a nonzero power of two; virtual_pages and frame_count
 * must be positive; frame_count must not exceed virtual_pages; and the
 * virtual address-space size must fit in uint64_t.
 *
 * Returns 0 when valid, otherwise EINVAL.
 */
int vm_validate_config(const VmConfig *config);

/*
 * Split one virtual address into a page number and page offset.
 *
 * config: a valid configuration.
 * address: byte address in [0, page_size * virtual_pages).
 * page: receives address / page_size.
 * offset: receives address % page_size.
 *
 * Returns 0 on success, otherwise EINVAL. All pointer parameters are required.
 */
int vm_translate_address(const VmConfig *config, uint64_t address,
                         size_t *page, size_t *offset);

/*
 * Simulate the supplied trace using the selected replacement policy.
 *
 * config: validated page/frame geometry.
 * accesses: input-order array of read/write accesses.
 * access_count: number of elements in accesses; must be positive.
 * policy: FIFO, LRU, or Clock/Second Chance.
 * output: supplied output context used only through record_access() and
 *         write_summary().
 *
 * Call record_access() exactly once per access and write_summary() exactly
 * once after the final access. Returns 0 on success or an errno-style code.
 */
int run_simulation(const VmConfig *config, const VmAccess *accesses,
                   size_t access_count, VmPolicy policy, VmOutput *output);

/* Supplied output functions. Students call these but do not implement them. */
int record_access(VmOutput *output, const VmAccess *access,
                  const VmOutcome *outcome);
int write_summary(VmOutput *output);

/* Supplied package functions used by the fixed drivers. */
int read_trace(const char *path, VmAccess **accesses, size_t *access_count);
void free_trace(VmAccess *accesses);
int vm_output_open(const char *directory, const VmConfig *config,
                   VmPolicy policy, VmOutput **output);
int vm_output_close(VmOutput *output);
const char *vm_policy_name(VmPolicy policy);
int parse_vm_policy(const char *text, VmPolicy *policy);

#endif
