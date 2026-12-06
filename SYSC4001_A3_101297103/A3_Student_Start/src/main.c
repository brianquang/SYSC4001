#include "vm.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *input;
    const char *output;
    VmPolicy policy;
    VmConfig config;
    bool have_policy;
    bool have_page_size;
    bool have_virtual_pages;
    bool have_frames;
} Options;

static int parse_size(const char *text, size_t *value)
{
    char *end = NULL;
    errno = 0;
    unsigned long long parsed = strtoull(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || parsed > SIZE_MAX) return EINVAL;
    *value = (size_t)parsed;
    return 0;
}

static int parse_options(int argc, char **argv, Options *options)
{
    memset(options, 0, sizeof(*options));
    for (int index = 1; index < argc; ++index) {
        if (index + 1 >= argc) return EINVAL;
        const char *name = argv[index++];
        const char *value = argv[index];
        if (strcmp(name, "-i") == 0) options->input = value;
        else if (strcmp(name, "-o") == 0) options->output = value;
        else if (strcmp(name, "-a") == 0) {
            if (parse_vm_policy(value, &options->policy) != 0) return EINVAL;
            options->have_policy = true;
        } else if (strcmp(name, "-p") == 0) {
            if (parse_size(value, &options->config.page_size) != 0) return EINVAL;
            options->have_page_size = true;
        } else if (strcmp(name, "-v") == 0) {
            if (parse_size(value, &options->config.virtual_pages) != 0) return EINVAL;
            options->have_virtual_pages = true;
        } else if (strcmp(name, "-f") == 0) {
            if (parse_size(value, &options->config.frame_count) != 0) return EINVAL;
            options->have_frames = true;
        } else return EINVAL;
    }
    return options->input && options->output && options->have_policy &&
           options->have_page_size && options->have_virtual_pages && options->have_frames
        ? 0 : EINVAL;
}

int main(int argc, char **argv)
{
    Options options;
    if (parse_options(argc, argv, &options) != 0) {
        fprintf(stderr, "Usage: %s -i TRACE.csv -a fifo|lru|clock -p PAGE_SIZE -v VIRTUAL_PAGES -f FRAMES -o OUTPUT_DIR\n", argv[0]);
        return 2;
    }
    int status = vm_validate_config(&options.config);
    if (status != 0) {
        fprintf(stderr, "Invalid configuration: vm_validate_config returned %d\n", status);
        return 1;
    }
    VmAccess *accesses = NULL;
    size_t access_count = 0;
    status = read_trace(options.input, &accesses, &access_count);
    if (status != 0) {
        fprintf(stderr, "Could not read trace: status %d\n", status);
        return 1;
    }
    VmOutput *output = NULL;
    status = vm_output_open(options.output, &options.config, options.policy, &output);
    if (status != 0) {
        fprintf(stderr, "Could not open output: status %d\n", status);
        free_trace(accesses);
        return 1;
    }
    status = run_simulation(&options.config, accesses, access_count, options.policy, output);
    int close_status = vm_output_close(output);
    free_trace(accesses);
    if (status != 0) {
        fprintf(stderr, "Simulation failed: run_simulation returned %d\n", status);
        return 1;
    }
    if (close_status != 0) {
        fprintf(stderr, "Could not close output: status %d\n", close_status);
        return 1;
    }
    return 0;
}
