#include "vm.h"

#include <errno.h>
#include <stdlib.h>

/*
 * Start with validation and translation. Leave run_simulation() returning
 * ENOSYS until those two public test groups pass.
 *
 * The simulator needs one record per virtual page and a way to find the page
 * occupying each frame. A possible page record is shown below. Add the
 * FIFO/LRU/Clock bookkeeping that fits your design, or replace it entirely.
 */

typedef struct {
    bool resident;
    bool dirty;
    size_t frame;
    size_t load_order;
    size_t last_use;
    bool referenced;
} PageEntry;

/*
 * Before coding run_simulation(), trace fifo_basic on paper. For each access:
 *
 *   translate the address
 *   check whether the page is resident
 *   on a fault, use a free frame or select and remove a victim
 *   install/update the requested page
 *   fill one VmOutcome and call record_access()
 *
 * Keep Clock's hand outside the per-access loop. Call write_summary() only
 * after every access has been recorded successfully.
 */

int vm_validate_config(const VmConfig *config)
{
    if (config == NULL || config->page_size == 0 ||
        (config->page_size & (config->page_size - 1U)) != 0 ||
        config->virtual_pages == 0 || config->frame_count == 0 ||
        config->frame_count > config->virtual_pages) {
        return EINVAL;
    }

    uintmax_t page_size = (uintmax_t)config->page_size;
    uintmax_t virtual_pages = (uintmax_t)config->virtual_pages;

    if (page_size > UINT64_MAX || virtual_pages > UINT64_MAX ||
        virtual_pages > UINT64_MAX / page_size) {
        return EINVAL;
    }

    return 0;
}

int vm_translate_address(const VmConfig *config, uint64_t address,
                         size_t *page, size_t *offset)
{
    if (config == NULL || page == NULL || offset == NULL ||
        vm_validate_config(config) != 0) {
        return EINVAL;
    }

    uint64_t page_size = (uint64_t)config->page_size;
    uint64_t address_space_size =
        page_size * (uint64_t)config->virtual_pages;

    if (address >= address_space_size) {
        return EINVAL;
    }

    *page = (size_t)(address / page_size);
    *offset = (size_t)(address % page_size);
    return 0;
}

/*
 * Complete this function by processing accesses[0] through
 * accesses[access_count - 1] in order. For each read or write, translate the
 * address, check whether the page is in memory, and handle any page fault.
 * Use a free frame first; if memory is full, use the selected policy to choose
 * a page to replace. Update your page/frame state, dirty bits, and replacement
 * bookkeeping before recording the result.
 *
 * The output functions below are declared in vm.h and implemented in io.c.
 * Call them from your code; you do not need to implement them or write CSV
 * files yourself. Pass them the output pointer supplied to this function.
 * The driver opens and closes that output context for you.
 *
 * int record_access(VmOutput *output, const VmAccess *access,
 *                   const VmOutcome *outcome);
 *
 * Call record_access() exactly once for each access, after you have handled
 * it. Fill in all four fields of a VmOutcome for that access:
 *   frame        - the frame holding the requested page after handling it;
 *   page_fault   - true if the page was not in memory before this access;
 *   evicted_page - the page removed, or VM_NO_PAGE if none was removed;
 *   write_back   - true only if the page you removed was dirty.
 * Reset the outcome fields for each new access.
 *
 * For example, once you have filled in a local VmOutcome named outcome for
 * accesses[i], log it with:
 *
 *     int status = record_access(output, &accesses[i], &outcome);
 *
 * This writes one row to events.csv and updates the summary counters. It
 * calculates the page, offset, physical address, and simulated access time
 * from the supplied access and outcome. It does not manage your page table
 * or choose a replacement page; those are your responsibilities.
 *
 * int write_summary(VmOutput *output);
 *
 * After every access has been handled and logged successfully, call this
 * once, outside the access loop:
 *
 *     int status = write_summary(output);
 *
 * It writes summary.csv using the totals collected by record_access(),
 * including hits, faults, evictions, write-backs, and simulated access times.
 * Do not call it after an earlier error or write back pages just because
 * the trace has ended.
 *
 * Both functions return 0 on success or a nonzero errno-style error code.
 * Check each return value. On an error, stop, free any memory you allocated,
 * and return that error code from run_simulation(). Also free your simulation
 * state before returning 0 after a successful run. Do not free output or
 * accesses; the driver owns them. The two examples above are separate call
 * examples; reuse your status variable if both calls are in the same scope.
 */

int run_simulation(const VmConfig *config, const VmAccess *accesses,
                   size_t access_count, VmPolicy policy, VmOutput *output)
{
    /* Validate the configuration, trace, output, and selected replacement policy. */
    if (vm_validate_config(config) != 0 || accesses == NULL ||
        access_count == 0 || output == NULL ||
        (policy != VM_POLICY_FIFO && policy != VM_POLICY_LRU &&
         policy != VM_POLICY_CLOCK)) {
        return EINVAL;
    }

    /* Allocate one state record per virtual page and one page number per frame. */
    if (config->virtual_pages > SIZE_MAX / sizeof(PageEntry) ||
        config->frame_count > SIZE_MAX / sizeof(size_t)) {
        return ENOMEM;
    }

    PageEntry *pages = calloc(config->virtual_pages, sizeof(*pages));
    size_t *frame_to_page = malloc(config->frame_count * sizeof(*frame_to_page));
    if (pages == NULL || frame_to_page == NULL) {
        free(pages);
        free(frame_to_page);
        return ENOMEM;
    }

    /* Track how many frames are currently in use and Clock's next scan position. */
    size_t occupied_frames = 0;
    size_t clock_hand = 0;
    int status = 0;

    /* Process memory accesses in trace order. */
    for (size_t i = 0; i < access_count; ++i) {
        const VmAccess *access = &accesses[i];
        size_t page_number;
        size_t offset;

        /* Reject unknown operations and addresses outside the virtual address space. */
        if ((access->operation != 'R' && access->operation != 'W') ||
            vm_translate_address(config, access->address,
                                 &page_number, &offset) != 0) {
            status = EINVAL;
            break;
        }

        (void)offset;
        PageEntry *page = &pages[page_number];
        VmOutcome outcome = {
            .frame = 0,
            .page_fault = false,
            .evicted_page = VM_NO_PAGE,
            .write_back = false
        };

        /* A resident page is a hit and already has a frame. */
        if (page->resident) {
            outcome.frame = page->frame;
        } else {
            /* A missing page requires a fault and either a free frame or a victim. */
            outcome.page_fault = true;

            if (occupied_frames < config->frame_count) {
                /* Fill free frames in increasing frame-number order. */
                outcome.frame = occupied_frames++;
                if (policy == VM_POLICY_CLOCK) {
                    /* Begin Clock's next scan after the frame just used. */
                    clock_hand = (outcome.frame + 1U) % config->frame_count;
                }
            } else {
                size_t victim_frame = 0;
                size_t victim_page = 0;

                if (policy == VM_POLICY_CLOCK) {
                    /* Clock: scan for an unreferenced page, clearing references as it goes. */
                    for (;;) {
                        victim_frame = clock_hand;
                        victim_page = frame_to_page[victim_frame];

                        if (!pages[victim_page].referenced) {
                            break;
                        }

                        pages[victim_page].referenced = false;
                        clock_hand = (clock_hand + 1U) % config->frame_count;
                    }
                    /* Advance the hand so the next fault starts after the victim. */
                    clock_hand = (victim_frame + 1U) % config->frame_count;
                } else {
                    /* FIFO starts at the oldest load; LRU starts at the oldest use. */
                    victim_frame = 0;
                    victim_page = frame_to_page[victim_frame];

                    for (size_t frame = 1; frame < config->frame_count; ++frame) {
                        size_t candidate_page = frame_to_page[frame];
                        size_t candidate_order =
                            policy == VM_POLICY_FIFO
                                ? pages[candidate_page].load_order
                                : pages[candidate_page].last_use;
                        size_t victim_order =
                            policy == VM_POLICY_FIFO
                                ? pages[victim_page].load_order
                                : pages[victim_page].last_use;

                        if (candidate_order < victim_order) {
                            /* Candidate is older according to the active replacement policy. */
                            victim_frame = frame;
                            victim_page = candidate_page;
                        }
                    }
                }

                /* Remove the victim and report whether its dirty data needs a write-back. */
                PageEntry *victim = &pages[victim_page];
                outcome.frame = victim_frame;
                outcome.evicted_page = victim_page;
                outcome.write_back = victim->dirty;

                victim->resident = false;
                victim->dirty = false;
                victim->referenced = false;
            }

            /* Install the requested page in the selected frame. */
            page->resident = true;
            page->dirty = false;
            page->frame = outcome.frame;
            page->load_order = i;
            page->last_use = i;
            page->referenced = false;
            frame_to_page[outcome.frame] = page_number;
        }

        /* Every access updates LRU time; reads and writes both reference Clock pages. */
        page->last_use = i;
        if (policy == VM_POLICY_CLOCK) {
            page->referenced = true;
        }
        /* Writes mark the resident page dirty until it is evicted. */
        if (access->operation == 'W') {
            page->dirty = true;
        }

        /* Record this access once after all page-table and replacement updates. */
        status = record_access(output, access, &outcome);
        if (status != 0) {
            break;
        }
    }

    /* Only write the summary after every access succeeds. */
    if (status == 0) {
        status = write_summary(output);
    }

    /* Return all simulation-owned memory to the allocator. */
    free(frame_to_page);
    free(pages);
    return status;
}