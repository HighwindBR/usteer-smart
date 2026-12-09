/* Host-only runtime test that proves the LD_PRELOAD hook is actually used.
 * The target functions are in a separate .so to preserve dynamic interposition.
 * This validates the *test instrument*; it is NOT real procd/ubus acceptance. */
#define _GNU_SOURCE
#include <assert.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
struct blob_attr { uint32_t value; };
struct blob_attr *blob_memdup(const struct blob_attr *);
void *__calloc_a(size_t, void **, size_t, void *);

static void arm(const char *symbol, unsigned int nth, const char *token)
{
    FILE *file = fopen("/tmp/a6-arm", "w");
    assert(file);
    assert(fprintf(file, "%s %u %s\n", symbol, nth, token) > 0);
    assert(!fclose(file));
}
static void require_loader(void)
{
    FILE *file = fopen("/tmp/a6-loader-trace", "r");
    char line[128];
    int found = 0;
    assert(file);
    while (fgets(line, sizeof(line), file))
        if (strstr(line, "A6_LOADED pid="))
            found = 1;
    fclose(file);
    assert(found);
}
int main(void)
{
    struct blob_attr input = { .value = 123 }, *out;
    char *word, *chunk;
    void *extra = NULL;
    int *obj;

    unlink("/tmp/a6-arm");
    unlink("/tmp/a6-trace");
    unlink("/tmp/a6-loader-trace");
    /* The constructor ran before main; reopening /tmp/a6-loader-trace
     * would lose that marker. The workflow handles trace cleanup first. */
    require_loader();
    arm("blob_memdup", 1, "one");
    assert(blob_memdup(&input) == NULL);
    assert(access("/tmp/a6-arm", F_OK) != 0);
    out = blob_memdup(&input);
    assert(out && out->value == input.value);
    free(out);

    arm("blob_memdup", 1, "two");
    assert(blob_memdup(&input) == NULL);
    out = blob_memdup(&input);
    assert(out && out->value == input.value);
    free(out);

    arm("blob_memdup", 2, "three");
    out = blob_memdup(&input);
    assert(out);
    free(out);
    assert(blob_memdup(&input) == NULL);

    arm("strdup", 1, "four");
    word = strdup("test-word");
    assert(word == NULL);
    word = strdup("test-word");
    assert(word && !strcmp(word, "test-word"));
    free(word);

    arm("calloc_a", 1, "five");
    chunk = __calloc_a(8, &extra, 32, NULL);
    assert(chunk == NULL);
    chunk = __calloc_a(8, &extra, 32, NULL);
    assert(chunk && extra == chunk + 8);
    free(chunk);

    arm("calloc", 1, "six");
    obj = calloc(2, sizeof(*obj));
    assert(obj == NULL);
    obj = calloc(2, sizeof(*obj));
    assert(obj && !obj[0] && !obj[1]);
    free(obj);
    puts("PASS: host runtime interposition, token reset, first/second ordinals, and normal retries");
    return 0;
}
