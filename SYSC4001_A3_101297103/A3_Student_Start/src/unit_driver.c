#include "vm.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

typedef struct {
    const char *mode;
    const char *output;
    VmConfig config;
    uint64_t address;
    bool have_address;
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

static int parse_address(const char *text, uint64_t *value)
{
    char *end = NULL;
    errno = 0;
    unsigned long long parsed = strtoull(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0') return EINVAL;
    *value = (uint64_t)parsed;
    return 0;
}

static int parse_options(int argc, char **argv, Options *options)
{
    memset(options, 0, sizeof(*options));
    for (int index = 1; index < argc; ++index) {
        if (index + 1 >= argc) return EINVAL;
        const char *name = argv[index++];
        const char *value = argv[index];
        if (strcmp(name, "--mode") == 0) options->mode = value;
        else if (strcmp(name, "--output") == 0) options->output = value;
        else if (strcmp(name, "--page-size") == 0) {
            if (parse_size(value, &options->config.page_size) != 0) return EINVAL;
        } else if (strcmp(name, "--virtual-pages") == 0) {
            if (parse_size(value, &options->config.virtual_pages) != 0) return EINVAL;
        } else if (strcmp(name, "--frames") == 0) {
            if (parse_size(value, &options->config.frame_count) != 0) return EINVAL;
        } else if (strcmp(name, "--address") == 0) {
            if (parse_address(value, &options->address) != 0) return EINVAL;
            options->have_address = true;
        } else return EINVAL;
    }
    return options->mode && options->output ? 0 : EINVAL;
}

static const char *status_name(int status, char *buffer, size_t capacity)
{
    if (status == 0) return "OK";
    if (status == EINVAL) return "EINVAL";
    snprintf(buffer, capacity, "OTHER_%d", status);
    return buffer;
}

int main(int argc, char **argv)
{
    Options options;
    if (parse_options(argc, argv, &options) != 0) return 2;
    size_t page = 0, offset = 0;
    int status;
    if (strcmp(options.mode, "validate") == 0) {
        status = vm_validate_config(&options.config);
    } else if (strcmp(options.mode, "translate") == 0 && options.have_address) {
        status = vm_translate_address(&options.config, options.address, &page, &offset);
    } else return 2;

    if (mkdir(options.output, 0777) != 0 && errno != EEXIST) return 2;
    char path[4096];
    if (snprintf(path, sizeof(path), "%s/results.csv", options.output) >= (int)sizeof(path)) return 2;
    FILE *file = fopen(path, "w");
    if (file == NULL) return 2;
    char other[32];
    fprintf(file, "mode,status,page,offset\n");
    fprintf(file, "%s,%s,", options.mode, status_name(status, other, sizeof(other)));
    if (status == 0 && strcmp(options.mode, "translate") == 0) {
        fprintf(file, "%zu,%zu\n", page, offset);
    } else {
        fprintf(file, ",\n");
    }
    return fclose(file) == 0 ? 0 : 2;
}
