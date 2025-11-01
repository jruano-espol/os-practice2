#include <assert.h>
#include <ctype.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

size_t NEXT_POWER_OF_2_OF_PROCESSOR_COUNT = 0; // Gets modified in main.

#define panic(fmt, ...) (fprintf(stderr, fmt "\n", ##__VA_ARGS__), exit(1))

typedef int64_t Number;

typedef struct {
    Number *data;
    size_t count;
    size_t capacity;
} Numbers;

typedef struct {
    char* data;
    size_t length;
} String;

typedef struct {
    uint8_t* data;
    size_t count;
} Bytes;

#define String_from_cstring(cstr) (String){ .data = (char*)(cstr), .length = strlen(cstr) }

bool has_csv_extension(String const path)
{
    for (size_t i = 0; i < path.length; i++) {
        if (path.data[i] == '.') {
            if (i + 3 >= path.length) continue;
            if (path.data[i + 1] != 'c') return false;
            if (path.data[i + 2] != 's') return false;
            if (path.data[i + 3] != 'v') return false;
            return true;
        }
    }
    return false;
}

Bytes load_entire_file(String const path)
{
    Bytes bytes = {0};
    FILE* file = fopen(path.data, "rb");
    fseek(file, 0, SEEK_END);
    bytes.count = ftell(file);
    fseek(file, 0, SEEK_SET);

    assert(sizeof(*bytes.data) == sizeof(uint8_t) == 1);
    bytes.data = malloc(bytes.count);
    assert(bytes.data != NULL);
    fread(bytes.data, 1, bytes.count, file);

    fclose(file);
    return bytes;
}

void numbers_append(Numbers* numbers, Number number)
{
    if (numbers->count + 1 >= numbers->capacity) {
        if (numbers->capacity <= 0) {
            numbers->capacity = 8;
            numbers->data = malloc(numbers->capacity * sizeof(*numbers->data));
        } else {
            numbers->capacity *= 2;
            assert(numbers->count + 1 < numbers->capacity);
            numbers->data = realloc(numbers->data, numbers->capacity * sizeof(*numbers->data));
        }
    }
    assert(numbers->data != NULL);
    numbers->data[numbers->count++] = number;
}

#define numbers_println(numbers) (numbers_print(numbers), printf("\n"))

void numbers_print(Numbers const* numbers)
{
    for (size_t i = 0; i < numbers->count; i++) {
        if (i > 0) {
            printf(", ");
        }
        printf("%ld", numbers->data[i]);
    }
}

Numbers numbers_parse_from_csv(String const path)
{
    assert(sizeof(long long) == sizeof(Number));
    if (!has_csv_extension(path)) {
        panic("Expected a csv file.");
    }

    Numbers numbers = {0};
    Bytes csv = load_entire_file(path);

    size_t start = 0;
    for (size_t i = 0; i < csv.count; i++) {
        if ((csv.data[i] == ',') || (i + 1 == csv.count)) {
            while (isspace(csv.data[start])) {
                start++;
            }
            Number number = atoll(csv.data + start);
            numbers_append(&numbers, number);
            start = i + 1;
        }
    }
    return numbers;
}

void numbers_destroy(Numbers* numbers)
{
    assert(numbers->data != NULL);
    free(numbers->data);
    memset(numbers, 0, sizeof(Numbers));
}

bool numbers_equal(Numbers const* restrict a, Numbers const* restrict b)
{
    if (a->count != b->count) {
        return false;
    }
    for (size_t i = 0; i < a->count; i++) {
        if (a->data[i] != b->data[i]) {
            return false;
        }
    }
    return true;
}

Numbers numbers_clone(Numbers const* numbers)
{
    Numbers clone = {
        .data = malloc(numbers->count * sizeof(*numbers->data)),
        .count = numbers->count,
        .capacity = numbers->count,
    };
    assert(clone.data != NULL);
    memcpy(clone.data, numbers->data, numbers->count * sizeof(*numbers->data));
    return clone;
}

#define numbers_slice(numbers, start, end) (Numbers){.data = (numbers).data + (start), .count = (end) - (start)}

// Resources:
// - https://www.youtube.com/watch?v=TSmLKoipDHQ
// - https://www.selkie.macalester.edu/csinparallel/modules/ParallelSorting/build/html/MergeSort/MergeSort.html
// - https://redixhumayun.github.io/systems/2023/12/29/parallel-merge-sort.html

void merge(Numbers const* a, Numbers const* b, Numbers* result)
{
    assert(a->count + b->count <= result->capacity);
    result->count = 0;

    size_t a_idx = 0, b_idx = 0;

    // Deplete one of the lists, consuming the smaller element.
    while (a_idx < a->count && b_idx < b->count) {
        Number first_a = a->data[a_idx];
        Number first_b = b->data[b_idx];

        if (first_a < first_b) {
            result->data[result->count++] = first_a;
            a_idx++;
        } else {
            result->data[result->count++] = first_b;
            b_idx++;
        }
    }

    // Consume what's left in A
    while (a_idx < a->count) {
        result->data[result->count++] = a->data[a_idx];
        a_idx++;
    }

    // Consume what's left in B
    while (b_idx < b->count) {
        result->data[result->count++] = b->data[b_idx];
        b_idx++;
    }
}

void merge_sort_sync(Numbers* numbers)
{
    if (numbers->count == 1) {
        return;
    }
    size_t const mid = numbers->count / 2;
    Numbers left = numbers_clone(&numbers_slice(*numbers, 0, mid));
    Numbers right = numbers_clone(&numbers_slice(*numbers, mid, numbers->count));

    merge_sort_sync(&left);
    merge_sort_sync(&right);

    merge(&left, &right, numbers);
    numbers_destroy(&left);
    numbers_destroy(&right);
}

typedef struct {
    Numbers* numbers;
    size_t divisor;
} Merge_Sort_Thread_Args;

void merge_sort_async(Numbers* numbers, size_t divisor);

void* merge_sort_thread_fn(void* arg)
{
    Merge_Sort_Thread_Args* args = (Merge_Sort_Thread_Args*)arg;
    merge_sort_async(args->numbers, args->divisor);
}

typedef struct {
    pthread_t id;
    Merge_Sort_Thread_Args* args;
} Merge_Sort_Thread;

Merge_Sort_Thread merge_sort_thread_create(Numbers* numbers, size_t divisor)
{
    Merge_Sort_Thread_Args* args = (Merge_Sort_Thread_Args*)malloc(sizeof(*args));
    args->numbers = numbers;
    args->divisor = divisor;

    pthread_t thread;
    if (pthread_create(&thread, NULL, merge_sort_thread_fn, args) != 0) {
        panic("Couldn't create merge sort thread with number count %zu.", numbers->count);
    }
    return (Merge_Sort_Thread){ .id = thread, .args = (void*)args };
}

void merge_sort_thread_join(Merge_Sort_Thread thread)
{
    if (pthread_join(thread.id, NULL) != 0) {
        panic("Couldn't join merge sort thread with number count %zu.", thread.args->numbers->count);
    }
    free(thread.args);
}

void merge_sort_async(Numbers* numbers, size_t divisor)
{
    if (numbers->count == 1) {
        return;
    } else if (divisor == NEXT_POWER_OF_2_OF_PROCESSOR_COUNT) {
        merge_sort_sync(numbers);
    } else {
        size_t const mid = numbers->count / 2;
        size_t const next_divisor = divisor * 2;

        Numbers left = numbers_clone(&numbers_slice(*numbers, 0, mid));
        Numbers right = numbers_clone(&numbers_slice(*numbers, mid, numbers->count));

        Merge_Sort_Thread thread = merge_sort_thread_create(&left, next_divisor);
        merge_sort_async(&right, next_divisor);
        merge_sort_thread_join(thread);

        merge(&left, &right, numbers);
        numbers_destroy(&left);
        numbers_destroy(&right);
    }
}

#define is_power_of_2(x) ( ((x) & ((x) - 1)) == 0 )

size_t next_power_of_2(size_t x)
{
    assert(x >= 0);
    if (x == 0) return x;
    if (is_power_of_2(x)) return x;

    size_t p = 1;
    while (p < x) {
        p <<= 1;
    }
    return p;
}

typedef struct timespec Time_Spec;

Time_Spec time_spec_get()
{
    Time_Spec spec;
    if (clock_gettime(CLOCK_MONOTONIC, &spec) != 0) {
        panic("Couldn't get time.");
    }
    return spec;
}

Time_Spec time_spec_diff(Time_Spec t2, Time_Spec t1)
{
    Time_Spec diff = {
        .tv_nsec = t2.tv_nsec - t1.tv_nsec,
        .tv_sec  = t2.tv_sec  - t1.tv_sec,
    };
    if (diff.tv_nsec < 0) {
        diff.tv_nsec += 1e9;
        diff.tv_sec--;
    }
    else if (diff.tv_sec < 0) {
        diff.tv_nsec -= 1e9;
        diff.tv_sec++;
    }
    return diff;
}

int main(int argc, const char** argv)
{
    if (!(argc == 2 || argc == 3)) {
        fprintf(stderr, "usage: %s file.csv [-show]\n", argv[0]);
        fprintf(stderr, "\n");
        fprintf(stderr, "Characteristics of file.csv:\n");
        fprintf(stderr, "    - Should contain only one row of the numbers to sort.\n");
        fprintf(stderr, "    - The numbers must be separated by commas.\n");
        fprintf(stderr, "\n");
        fprintf(stderr, "Flags:\n");
        fprintf(stderr, "    -show: If set shows the before and after of the list.\n");
        fprintf(stderr, "\n");
        exit(1);
    }
    Numbers numbers = numbers_parse_from_csv(String_from_cstring(argv[1]));
    bool show = argc == 3 && strcmp("-show", argv[2]) == 0;

    size_t processor_count = sysconf(_SC_NPROCESSORS_ONLN);
    NEXT_POWER_OF_2_OF_PROCESSOR_COUNT = next_power_of_2(processor_count);

    printf("Using processor count: %zu\n", processor_count);
    printf("Next power of 2 of processor count: %zu\n", NEXT_POWER_OF_2_OF_PROCESSOR_COUNT);
    printf("Number of entries in the csv: %zu\n", numbers.count);

    Numbers test_sync = numbers_clone(&numbers);
    Numbers test_async = numbers_clone(&numbers);

    Time_Spec sync_start = time_spec_get();
    merge_sort_sync(&test_sync);
    Time_Spec sync_end = time_spec_get();

    Time_Spec async_start = time_spec_get();
    merge_sort_async(&test_async, 1);
    Time_Spec async_end = time_spec_get();

    assert(numbers_equal(&test_sync, &test_async));

    Time_Spec sync_diff = time_spec_diff(sync_end, sync_start);
    Time_Spec async_diff = time_spec_diff(async_end, async_start);

    printf("\nMerge Sort Timings:\n");
    printf("-  sync: %zu s + %zu ns\n", sync_diff.tv_sec, sync_diff.tv_nsec);
    printf("- async: %zu s + %zu ns\n", async_diff.tv_sec, async_diff.tv_nsec);

    if (show) {
        printf("\nBefore: ");
        numbers_println(&numbers);
        printf("\nAfter: ");
        numbers_println(&test_async);
    }

    numbers_destroy(&test_sync);
    numbers_destroy(&test_async);
}
