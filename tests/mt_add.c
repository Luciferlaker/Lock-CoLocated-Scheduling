// Simple multithreaded addition test for sched_ext validation.
#define _GNU_SOURCE
#include <errno.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct worker_args {
    uint64_t iters;
    atomic_uint_fast64_t *counter;
};

static void *worker(void *arg) {
    struct worker_args *wa = (struct worker_args *)arg;
    for (uint64_t i = 0; i < wa->iters; i++) {
        atomic_fetch_add_explicit(wa->counter, 1, memory_order_relaxed);
    }
    return NULL;
}

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "Usage: %s <threads> <iters_per_thread>\n", argv[0]);
        return 2;
    }

    char *endp = NULL;
    long threads = strtol(argv[1], &endp, 10);
    if (endp == argv[1] || threads <= 0) {
        fprintf(stderr, "Invalid threads: %s\n", argv[1]);
        return 2;
    }

    endp = NULL;
    uint64_t iters = strtoull(argv[2], &endp, 10);
    if (endp == argv[2] || iters == 0) {
        fprintf(stderr, "Invalid iters_per_thread: %s\n", argv[2]);
        return 2;
    }

    pthread_t *tids = calloc((size_t)threads, sizeof(*tids));
    if (!tids) {
        perror("calloc");
        return 1;
    }

    atomic_uint_fast64_t counter = 0;
    struct worker_args wa = {
        .iters = iters,
        .counter = &counter,
    };

    for (long i = 0; i < threads; i++) {
        int rc = pthread_create(&tids[i], NULL, worker, &wa);
        if (rc != 0) {
            fprintf(stderr, "pthread_create failed: %s\n", strerror(rc));
            free(tids);
            return 1;
        }
    }

    for (long i = 0; i < threads; i++) {
        int rc = pthread_join(tids[i], NULL);
        if (rc != 0) {
            fprintf(stderr, "pthread_join failed: %s\n", strerror(rc));
            free(tids);
            return 1;
        }
    }

    free(tids);

    uint64_t expected = (uint64_t)threads * iters;
    uint64_t got = atomic_load_explicit(&counter, memory_order_relaxed);
    printf("threads=%ld iters=%" PRIu64 " expected=%" PRIu64 " got=%" PRIu64 "\n",
           threads, iters, expected, got);

    return (got == expected) ? 0 : 1;
}
