#include "vm.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

struct VmOutput {
    FILE *events;
    char *directory;
    VmConfig config;
    VmPolicy policy;
    unsigned long long accesses;
    unsigned long long hits;
    unsigned long long page_faults;
    unsigned long long evictions;
    unsigned long long write_backs;
    unsigned long long total_time_ns;
    bool summary_written;
};

static void trim_newline(char *line)
{
    size_t length = strlen(line);
    while (length > 0 && (line[length - 1] == '\n' || line[length - 1] == '\r')) {
        line[--length] = '\0';
    }
}

int read_trace(const char *path, VmAccess **accesses, size_t *access_count)
{
    if (path == NULL || accesses == NULL || access_count == NULL) return EINVAL;
    *accesses = NULL;
    *access_count = 0;
    FILE *file = fopen(path, "r");
    if (file == NULL) return errno;
    char line[512];
    if (fgets(line, sizeof(line), file) == NULL) {
        fclose(file);
        return EINVAL;
    }
    trim_newline(line);
    if (strcmp(line, "access_id,address,operation") != 0) {
        fclose(file);
        return EINVAL;
    }

    size_t capacity = 32;
    VmAccess *items = malloc(capacity * sizeof(*items));
    if (items == NULL) {
        fclose(file);
        return ENOMEM;
    }
    size_t count = 0;
    unsigned long long previous_id = 0;
    while (fgets(line, sizeof(line), file) != NULL) {
        if (strchr(line, '\n') == NULL && !feof(file)) {
            free(items);
            fclose(file);
            return EINVAL;
        }
        trim_newline(line);
        if (line[0] == '\0') continue;
        unsigned long long id = 0, address = 0;
        char operation = '\0', extra = '\0';
        if (sscanf(line, "%llu,%llu,%c%c", &id, &address, &operation, &extra) != 3 ||
            id == 0 || id <= previous_id || (operation != 'R' && operation != 'W')) {
            free(items);
            fclose(file);
            return EINVAL;
        }
        if (count == capacity) {
            if (capacity > SIZE_MAX / 2U / sizeof(*items)) {
                free(items);
                fclose(file);
                return ENOMEM;
            }
            capacity *= 2U;
            VmAccess *grown = realloc(items, capacity * sizeof(*items));
            if (grown == NULL) {
                free(items);
                fclose(file);
                return ENOMEM;
            }
            items = grown;
        }
        items[count++] = (VmAccess){id, (uint64_t)address, operation};
        previous_id = id;
    }
    int read_failed = ferror(file);
    int close_failed = fclose(file) != 0;
    if (read_failed || close_failed || count == 0) {
        free(items);
        return EINVAL;
    }
    *accesses = items;
    *access_count = count;
    return 0;
}

void free_trace(VmAccess *accesses)
{
    free(accesses);
}

const char *vm_policy_name(VmPolicy policy)
{
    switch (policy) {
    case VM_POLICY_FIFO: return "FIFO";
    case VM_POLICY_LRU: return "LRU";
    case VM_POLICY_CLOCK: return "CLOCK";
    default: return "UNKNOWN";
    }
}

int parse_vm_policy(const char *text, VmPolicy *policy)
{
    if (text == NULL || policy == NULL) return EINVAL;
    if (strcasecmp(text, "fifo") == 0) *policy = VM_POLICY_FIFO;
    else if (strcasecmp(text, "lru") == 0) *policy = VM_POLICY_LRU;
    else if (strcasecmp(text, "clock") == 0) *policy = VM_POLICY_CLOCK;
    else return EINVAL;
    return 0;
}

static int make_path(char *path, size_t capacity, const char *directory,
                     const char *filename)
{
    int length = snprintf(path, capacity, "%s/%s", directory, filename);
    return length < 0 || (size_t)length >= capacity ? ENAMETOOLONG : 0;
}

int vm_output_open(const char *directory, const VmConfig *config,
                   VmPolicy policy, VmOutput **output)
{
    if (directory == NULL || config == NULL || output == NULL) return EINVAL;
    *output = NULL;
    if (mkdir(directory, 0777) != 0 && errno != EEXIST) return errno;
    VmOutput *context = calloc(1, sizeof(*context));
    if (context == NULL) return ENOMEM;
    size_t length = strlen(directory);
    context->directory = malloc(length + 1U);
    if (context->directory == NULL) {
        free(context);
        return ENOMEM;
    }
    memcpy(context->directory, directory, length + 1U);
    context->config = *config;
    context->policy = policy;
    char path[4096];
    int status = make_path(path, sizeof(path), directory, "events.csv");
    if (status != 0) {
        free(context->directory);
        free(context);
        return status;
    }
    context->events = fopen(path, "w");
    if (context->events == NULL) {
        status = errno;
        free(context->directory);
        free(context);
        return status;
    }
    fprintf(context->events,
            "access_id,operation,address,page,offset,result,frame,physical_address,evicted_page,write_back,access_time_ns\n");
    *output = context;
    return 0;
}

int record_access(VmOutput *output, const VmAccess *access,
                  const VmOutcome *outcome)
{
    if (output == NULL || access == NULL || outcome == NULL ||
        output->summary_written || outcome->frame >= output->config.frame_count ||
        (outcome->evicted_page != VM_NO_PAGE &&
         outcome->evicted_page >= output->config.virtual_pages) ||
        (access->operation != 'R' && access->operation != 'W') ||
        access->address >= (uint64_t)output->config.page_size *
                           output->config.virtual_pages ||
        (outcome->write_back && (!outcome->page_fault ||
                                 outcome->evicted_page == VM_NO_PAGE)) ||
        (outcome->evicted_page != VM_NO_PAGE && !outcome->page_fault)) {
        return EINVAL;
    }
    uint64_t page = access->address / output->config.page_size;
    uint64_t offset = access->address % output->config.page_size;
    uint64_t physical = (uint64_t)outcome->frame * output->config.page_size + offset;
    unsigned long long access_time = VM_MEMORY_ACCESS_NS;
    if (outcome->page_fault) access_time += VM_PAGE_IN_NS;
    if (outcome->write_back) access_time += VM_DIRTY_WRITE_BACK_NS;

    output->accesses++;
    if (outcome->page_fault) output->page_faults++;
    else output->hits++;
    if (outcome->evicted_page != VM_NO_PAGE) output->evictions++;
    if (outcome->write_back) output->write_backs++;
    output->total_time_ns += access_time;

    fprintf(output->events, "%llu,%c,%llu,%llu,%llu,%s,%zu,%llu,",
            access->access_id, access->operation,
            (unsigned long long)access->address,
            (unsigned long long)page, (unsigned long long)offset,
            outcome->page_fault ? "PAGE_FAULT" : "HIT", outcome->frame,
            (unsigned long long)physical);
    if (outcome->evicted_page != VM_NO_PAGE) fprintf(output->events, "%zu", outcome->evicted_page);
    fprintf(output->events, ",%s,%llu\n", outcome->write_back ? "YES" : "NO", access_time);
    return ferror(output->events) ? EIO : 0;
}

int write_summary(VmOutput *output)
{
    if (output == NULL || output->summary_written || output->accesses == 0) return EINVAL;
    char path[4096];
    int status = make_path(path, sizeof(path), output->directory, "summary.csv");
    if (status != 0) return status;
    FILE *summary = fopen(path, "w");
    if (summary == NULL) return errno;
    double hit_rate = 100.0 * output->hits / output->accesses;
    double average = (double)output->total_time_ns / output->accesses;
    fprintf(summary,
            "policy,page_size,virtual_pages,frames,accesses,hits,page_faults,evictions,write_backs,hit_rate_percent,total_access_time_ns,average_access_time_ns\n");
    fprintf(summary, "%s,%zu,%zu,%zu,%llu,%llu,%llu,%llu,%llu,%.2f,%llu,%.2f\n",
            vm_policy_name(output->policy), output->config.page_size,
            output->config.virtual_pages, output->config.frame_count,
            output->accesses, output->hits, output->page_faults,
            output->evictions, output->write_backs, hit_rate,
            output->total_time_ns, average);
    status = fclose(summary) == 0 ? 0 : EIO;
    if (status == 0) output->summary_written = true;
    return status;
}

int vm_output_close(VmOutput *output)
{
    if (output == NULL) return EINVAL;
    int status = fclose(output->events) == 0 ? 0 : EIO;
    free(output->directory);
    free(output);
    return status;
}
