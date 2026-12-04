#define _POSIX_C_SOURCE 200809L
#include <inttypes.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <yyjson.h>

// This driver deliberately measures the dependency API and native tree access.
typedef int64_t (*Operation)(int size, int seed);

static double monotonic(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now))
    {
        abort();
    }
    return (double)now.tv_sec + (double)now.tv_nsec / 1e9;
}

static int64_t json_parse(int size, int seed)
{
    char payload[128];
    int length =
        snprintf(payload,
                 sizeof(payload),
                 "{\"zone\": %d, \"items\":[{\"id\":7,\"price\":19},{\"id\":8,\"price\":31}], \"active\":true}",
                 seed);
    int64_t total = 0;
    for (int i = 0; i < size; ++i)
    {
        yyjson_doc *document = yyjson_read(payload, (size_t)length, 0);
        if (!document)
        {
            abort();
        }
        yyjson_val *root = yyjson_doc_get_root(document);
        yyjson_val *item = yyjson_arr_get(yyjson_obj_get(root, "items"), (size_t)i % 2);
        total += yyjson_get_sint(yyjson_obj_get(root, "zone")) +
                 yyjson_get_sint(yyjson_obj_get(item, "id")) * yyjson_get_sint(yyjson_obj_get(item, "price"));
        yyjson_doc_free(document);
    }
    return total;
}

static int64_t digest(int size, int seed)
{
    char payload[64];
    int length = snprintf(payload, sizeof(payload), "entity:%d:status:active", seed);
    int64_t total = 0;
    for (int i = 0; i < size; ++i)
    {
        payload[0] = (char)(i % 256);
        unsigned char result[EVP_MAX_MD_SIZE];
        size_t written;
        ERR_clear_error();
        if (!EVP_Q_digest(NULL, "SHA256", NULL, payload, (size_t)length, result, &written) || written != 32)
        {
            abort();
        }
        total += result[0] + result[31];
    }
    return total;
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "start"))
    {
        puts("0 0 0 0");
        return 0;
    }
    if (argc < 6)
    {
        return 2;
    }
    Operation work;
    if (!strcmp(argv[1], "json_parse"))
    {
        work = json_parse;
    }
    else if (!strcmp(argv[1], "digest"))
    {
        work = digest;
    }
    else
    {
        return 2;
    }
    int size = atoi(argv[2]), seed = atoi(argv[3]), warmups = atoi(argv[4]), repeats = atoi(argv[5]);
    for (int i = 0; i < warmups; ++i)
    {
        work(size, seed);
    }
    double start = monotonic();
    int64_t checksum = 0;
    for (int i = 0; i < repeats; ++i)
    {
        checksum += work(size, seed);
    }
    printf("%" PRId64 " %.12f 0 0\n", checksum, monotonic() - start);
    return 0;
}
