/*
 * ╔══════════════════════════════════════════════════════════════════╗
 * ║  PA-PR: Priority Accumulation Page Replacement Algorithm        ║
 * ║  Author: Muhammed Seyrek                                        ║
 * ║  Erzurum Technical University, Institute of Natural and          ║
 * ║  Graduate School of Sciences, Department of Artificial Intelligence         ║
 * ╚══════════════════════════════════════════════════════════════════╝
 *
 * Description:
 *   A page replacement algorithm that uses externally provided
 *   priority values to make eviction decisions. On each page
 *   reference, if the page is already in memory (hit), its
 *   accumulated priority is increased by the new priority value.
 *   On a miss, the page with the lowest accumulated priority is
 *   evicted. Memory is maintained as a sorted doubly-linked list.
 *
 * Time Complexity:  O(n) per reference (n = number of frames)
 * Space Complexity: O(n)
 *
 * Build:
 *   gcc -Wall -Wextra -pedantic -std=c99 -O2 \
 *       -o papr priority_accumulation.c
 *
 * Usage:
 *   ./papr            (interactive: prompts for frame count)
 *   echo 4 | ./papr   (pipe frame count)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

/* ──────────────────────────────────────────────────────────────────
 *  Configuration: Reference string and priority values
 * ────────────────────────────────────────────────────────────────── */

static const int REF_STRING[] = {
    1, 2, 3, 4, 5, 3, 4, 1, 6, 7, 8, 7, 8, 9, 7, 8, 9, 5, 4, 5, 4, 2
};

static const int PRI_STRING[] = {
    5, 4, 3, 5, 4, 7, 2, 1, 2, 5, 3, 5, 4, 2, 3, 1, 4, 4, 2, 3, 2, 2
};

#define REF_COUNT  ((int)(sizeof(REF_STRING) / sizeof(REF_STRING[0])))

/* ──────────────────────────────────────────────────────────────────
 *  Data Structures
 * ────────────────────────────────────────────────────────────────── */

/**
 * Process node: singly-linked list representing the reference string.
 */
typedef struct Process {
    int             page_id;
    int             priority;
    struct Process *next;
} Process;

/**
 * Memory frame node: doubly-linked list, sorted by accumulated
 * priority in descending order.
 */
typedef struct Frame {
    int            page_id;
    int            acc_priority;   /* accumulated priority */
    struct Frame  *prev;
    struct Frame  *next;
} Frame;

/**
 * Algorithm state container.
 */
typedef struct {
    Frame *head;           /* head of sorted DLL (highest priority)  */
    int    frame_count;    /* current number of occupied frames      */
    int    frame_capacity; /* maximum number of frames               */
    int    page_faults;    /* total page faults                      */
    int    total_refs;     /* total references processed             */
} PAPRState;

/* ──────────────────────────────────────────────────────────────────
 *  Memory Allocation Helpers
 * ────────────────────────────────────────────────────────────────── */

static void *safe_malloc(size_t size)
{
    void *ptr = malloc(size);
    if (ptr == NULL) {
        fprintf(stderr, "Error: memory allocation failed (%zu bytes): %s\n",
                size, strerror(errno));
        exit(EXIT_FAILURE);
    }
    return ptr;
}

/* ──────────────────────────────────────────────────────────────────
 *  Process List (Reference String) Management
 * ────────────────────────────────────────────────────────────────── */

static Process *build_process_list(void)
{
    Process *head = NULL;
    Process *tail = NULL;

    for (int i = 0; i < REF_COUNT; i++) {
        Process *node = (Process *)safe_malloc(sizeof(Process));
        node->page_id  = REF_STRING[i];
        node->priority = PRI_STRING[i];
        node->next     = NULL;

        if (head == NULL) {
            head = node;
            tail = node;
        } else {
            tail->next = node;
            tail = node;
        }
    }
    return head;
}

static void free_process_list(Process *head)
{
    while (head != NULL) {
        Process *tmp = head;
        head = head->next;
        free(tmp);
    }
}

/* ──────────────────────────────────────────────────────────────────
 *  Frame List (Memory) Management
 * ────────────────────────────────────────────────────────────────── */

/**
 * Sort operation: adaptive insertion sort on the DLL.
 *
 * After a priority update or insertion, walks the list and
 * performs adjacent swaps to maintain descending-priority order.
 * Only data is swapped, not pointers, keeping the operation simple.
 *
 * Complexity: O(n) worst case, O(1) amortized for small changes.
 */
static void sort_frames(Frame *head)
{
    if (head == NULL) return;

    for (Frame *it = head; it != NULL; it = it->next) {
        /* Bubble this node backward while it has higher priority */
        if (it->prev != NULL && it->acc_priority > it->prev->acc_priority) {
            /* Swap data with predecessor */
            int tmp_id  = it->acc_priority;
            int tmp_pid = it->page_id;
            it->acc_priority   = it->prev->acc_priority;
            it->page_id        = it->prev->page_id;
            it->prev->acc_priority = tmp_id;
            it->prev->page_id      = tmp_pid;

            /* Continue bubbling backward */
            Frame *check = it->prev;
            while (check != NULL && check->prev != NULL &&
                   check->acc_priority > check->prev->acc_priority) {
                tmp_id  = check->acc_priority;
                tmp_pid = check->page_id;
                check->acc_priority   = check->prev->acc_priority;
                check->page_id        = check->prev->page_id;
                check->prev->acc_priority = tmp_id;
                check->prev->page_id      = tmp_pid;
                check = check->prev;
            }
        }
    }
}

/**
 * Search for a page in memory.
 * Returns pointer to the frame if found, NULL otherwise.
 */
static Frame *find_page(Frame *head, int page_id)
{
    for (Frame *it = head; it != NULL; it = it->next) {
        if (it->page_id == page_id)
            return it;
    }
    return NULL;
}

/**
 * Get the tail (last node) of the frame list.
 */
static Frame *get_tail(Frame *head)
{
    if (head == NULL) return NULL;
    Frame *it = head;
    while (it->next != NULL) it = it->next;
    return it;
}

static void free_frame_list(Frame *head)
{
    while (head != NULL) {
        Frame *tmp = head;
        head = head->next;
        free(tmp);
    }
}

/* ──────────────────────────────────────────────────────────────────
 *  PA-PR Algorithm Core
 * ────────────────────────────────────────────────────────────────── */

static void papr_init(PAPRState *state, int capacity)
{
    state->head           = NULL;
    state->frame_count    = 0;
    state->frame_capacity = capacity;
    state->page_faults    = 0;
    state->total_refs     = 0;
}

/**
 * Process a single page reference.
 * Returns 1 if page fault occurred, 0 if hit.
 */
static int papr_reference(PAPRState *state, int page_id, int priority)
{
    state->total_refs++;

    /* Phase 1: Search for page in memory */
    Frame *found = find_page(state->head, page_id);

    if (found != NULL) {
        /* HIT: accumulate priority and re-sort */
        found->acc_priority += priority;
        sort_frames(state->head);
        return 0;
    }

    /* MISS: page fault */
    state->page_faults++;

    Frame *new_frame = (Frame *)safe_malloc(sizeof(Frame));
    new_frame->page_id      = page_id;
    new_frame->acc_priority = priority;
    new_frame->next         = NULL;
    new_frame->prev         = NULL;

    if (state->frame_count < state->frame_capacity) {
        /* Memory not full: append new frame */
        if (state->head == NULL) {
            state->head = new_frame;
        } else {
            Frame *tail = get_tail(state->head);
            tail->next      = new_frame;
            new_frame->prev = tail;
        }
        state->frame_count++;
    } else {
        /* Memory full: evict lowest priority (tail) */
        Frame *tail = get_tail(state->head);
        tail->page_id      = new_frame->page_id;
        tail->acc_priority = new_frame->acc_priority;
        free(new_frame);
        new_frame = NULL;  /* prevent dangling reference */
    }

    sort_frames(state->head);
    return 1;
}

static void papr_destroy(PAPRState *state)
{
    free_frame_list(state->head);
    state->head        = NULL;
    state->frame_count = 0;
}

/* ──────────────────────────────────────────────────────────────────
 *  Display Helpers
 * ────────────────────────────────────────────────────────────────── */

static void print_reference_string(void)
{
    printf("Reference string: ");
    for (int i = 0; i < REF_COUNT; i++)
        printf("%d ", REF_STRING[i]);
    printf("\n");

    printf("Priority string:  ");
    for (int i = 0; i < REF_COUNT; i++)
        printf("%d ", PRI_STRING[i]);
    printf("\n\n");
}

static void print_memory_state(const PAPRState *state)
{
    printf("  Memory [%d/%d frames]:\n", state->frame_count, state->frame_capacity);
    int rank = 1;
    for (Frame *it = state->head; it != NULL && rank <= state->frame_capacity;
         it = it->next, rank++) {
        printf("    #%d  Page: %-3d  AccPriority: %d\n",
               rank, it->page_id, it->acc_priority);
    }
    printf("\n");
}

static void print_summary(const PAPRState *state)
{
    double hit_rate = 100.0 * (state->total_refs - state->page_faults)
                      / state->total_refs;

    printf("════════════════════════════════════════\n");
    printf("  Algorithm:      PA-PR (Priority Accumulation)\n");
    printf("  Frame capacity: %d\n",   state->frame_capacity);
    printf("  Total refs:     %d\n",   state->total_refs);
    printf("  Page faults:    %d\n",   state->page_faults);
    printf("  Hits:           %d\n",   state->total_refs - state->page_faults);
    printf("  Hit rate:       %.2f%%\n", hit_rate);
    printf("════════════════════════════════════════\n");
}

/* ──────────────────────────────────────────────────────────────────
 *  Main
 * ────────────────────────────────────────────────────────────────── */

int main(void)
{
    printf("╔══════════════════════════════════════════╗\n");
    printf("║  PA-PR: Priority Accumulation Algorithm  ║\n");
    printf("║  Author: Muhammed Seyrek                 ║\n");
    printf("╚══════════════════════════════════════════╝\n\n");

    print_reference_string();

    /* Get frame count from user */
    int frame_capacity;
    printf("Enter memory size (number of frames): ");
    if (scanf("%d", &frame_capacity) != 1 || frame_capacity < 1) {
        fprintf(stderr, "Error: invalid frame count.\n");
        return EXIT_FAILURE;
    }
    printf("\n");

    /* Build reference string as linked list */
    Process *proc_list = build_process_list();

    /* Initialize PA-PR state */
    PAPRState state;
    papr_init(&state, frame_capacity);

    /* Process each reference */
    int step = 0;
    for (Process *cur = proc_list; cur != NULL; cur = cur->next) {
        step++;
        int fault = papr_reference(&state, cur->page_id, cur->priority);

        printf("Step %2d | Page %d (pri %d) | %s\n",
               step, cur->page_id, cur->priority,
               fault ? "FAULT" : "HIT");
        print_memory_state(&state);
    }

    /* Print summary */
    print_summary(&state);

    /* Cleanup */
    papr_destroy(&state);
    free_process_list(proc_list);

    return EXIT_SUCCESS;
}
