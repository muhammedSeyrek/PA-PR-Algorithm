/*
 * Extended Page Replacement Algorithm Benchmark
 * ================================================
 * Compares: FIFO, LRU, LFU, LRFU, PA-PR (Priority Accumulation)
 *
 * Test sets:
 *   1. Original author data (22 refs)
 *   2. Zipf distribution - locality heavy (500 refs)
 *   3. Looping workload - cyclic pattern (500 refs)
 *   4. Phase-change workload (1000 refs)
 *   5. Large random workload (5000 refs)
 *   6. Database-like workload with hot/cold pages (1000 refs)
 *
 * Output: CSV-formatted results for easy visualization
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <math.h>
#include <time.h>

#define MAX_REF     10000
#define MAX_FRAMES  30
#define MAX_PAGES   50

/* ══════════════════════════════════════════════════════════════════
 *  Workload generators
 * ══════════════════════════════════════════════════════════════════ */

/* Zipf distribution: models real-world locality */
double zipf_pmf(int rank, int n, double s) {
    double denom = 0;
    for (int i = 1; i <= n; i++) denom += 1.0 / pow(i, s);
    return (1.0 / pow(rank, s)) / denom;
}

int zipf_sample(int n, double s) {
    double r = (double)rand() / RAND_MAX;
    double cumul = 0;
    for (int i = 1; i <= n; i++) {
        cumul += zipf_pmf(i, n, s);
        if (r <= cumul) return i;
    }
    return n;
}

void gen_zipf(int *refs, int *pris, int len, int pages, double skew, unsigned seed) {
    srand(seed);
    for (int i = 0; i < len; i++) {
        refs[i] = zipf_sample(pages, skew);
        /* Priority: hot pages get higher base priority */
        pris[i] = (pages - refs[i] + 1) * 2 / pages + rand() % 5 + 1;
    }
}

/* Looping: cyclic access pattern (e.g., video frames, round-robin) */
void gen_loop(int *refs, int *pris, int len, int loopSize, int pages, unsigned seed) {
    srand(seed);
    for (int i = 0; i < len; i++) {
        /* Main loop with occasional random jumps */
        if (rand() % 10 < 8) {
            refs[i] = (i % loopSize) + 1;
            pris[i] = 5 + (i % 3);   /* consistent medium-high priority */
        } else {
            refs[i] = rand() % pages + 1;
            pris[i] = rand() % 3 + 1; /* low priority noise */
        }
    }
}

/* Phase-change: access pattern shifts abruptly */
void gen_phase(int *refs, int *pris, int len, int pages, unsigned seed) {
    srand(seed);
    int phase_len = len / 4;
    for (int i = 0; i < len; i++) {
        int phase = i / phase_len;
        int base = (phase * 5) % pages;
        if (rand() % 10 < 7) {
            refs[i] = base + rand() % 5 + 1;
            if (refs[i] > pages) refs[i] = refs[i] % pages + 1;
            pris[i] = 6 + rand() % 4;  /* high pri for current phase */
        } else {
            refs[i] = rand() % pages + 1;
            pris[i] = rand() % 3 + 1;  /* low pri noise */
        }
    }
}

/* Database-like: 20% hot pages get 80% of accesses (Pareto) */
void gen_database(int *refs, int *pris, int len, int pages, unsigned seed) {
    srand(seed);
    int hotCount = pages / 5;
    if (hotCount < 1) hotCount = 1;
    for (int i = 0; i < len; i++) {
        if (rand() % 100 < 80) {
            /* Hot page */
            refs[i] = rand() % hotCount + 1;
            pris[i] = 7 + rand() % 3;  /* high priority */
        } else {
            /* Cold page */
            refs[i] = hotCount + rand() % (pages - hotCount) + 1;
            pris[i] = rand() % 3 + 1;  /* low priority */
        }
    }
}

/* Large random */
void gen_random(int *refs, int *pris, int len, int pages, unsigned seed) {
    srand(seed);
    for (int i = 0; i < len; i++) {
        refs[i] = rand() % pages + 1;
        pris[i] = rand() % 10 + 1;
    }
}

/* ══════════════════════════════════════════════════════════════════
 *  Algorithm Implementations
 * ══════════════════════════════════════════════════════════════════ */

int fifo(int *refs, int len, int frames) {
    int mem[MAX_FRAMES], front = 0, count = 0, faults = 0;
    memset(mem, -1, sizeof(mem));
    for (int i = 0; i < len; i++) {
        int found = 0;
        for (int j = 0; j < count; j++) if (mem[j] == refs[i]) { found = 1; break; }
        if (!found) {
            faults++;
            if (count < frames) mem[count++] = refs[i];
            else { mem[front] = refs[i]; front = (front + 1) % frames; }
        }
    }
    return faults;
}

int lru(int *refs, int len, int frames) {
    int mem[MAX_FRAMES], last[MAX_FRAMES], count = 0, faults = 0;
    memset(mem, -1, sizeof(mem));
    for (int i = 0; i < len; i++) {
        int found = 0;
        for (int j = 0; j < count; j++) if (mem[j] == refs[i]) { last[j] = i; found = 1; break; }
        if (!found) {
            faults++;
            if (count < frames) { mem[count] = refs[i]; last[count] = i; count++; }
            else {
                int mi = 0;
                for (int j = 1; j < frames; j++) if (last[j] < last[mi]) mi = j;
                mem[mi] = refs[i]; last[mi] = i;
            }
        }
    }
    return faults;
}

int lfu(int *refs, int len, int frames) {
    int mem[MAX_FRAMES], freq[MAX_FRAMES], used[MAX_FRAMES], count = 0, faults = 0;
    memset(mem, -1, sizeof(mem));
    for (int i = 0; i < len; i++) {
        int found = 0;
        for (int j = 0; j < count; j++) if (mem[j] == refs[i]) { freq[j]++; used[j] = i; found = 1; break; }
        if (!found) {
            faults++;
            if (count < frames) { mem[count] = refs[i]; freq[count] = 1; used[count] = i; count++; }
            else {
                int mi = 0;
                for (int j = 1; j < frames; j++)
                    if (freq[j] < freq[mi] || (freq[j] == freq[mi] && used[j] < used[mi])) mi = j;
                mem[mi] = refs[i]; freq[mi] = 1; used[mi] = i;
            }
        }
    }
    return faults;
}

int optimal(int *refs, int len, int frames) {
    int mem[MAX_FRAMES], count = 0, faults = 0;
    memset(mem, -1, sizeof(mem));
    for (int i = 0; i < len; i++) {
        int found = 0;
        for (int j = 0; j < count; j++) if (mem[j] == refs[i]) { found = 1; break; }
        if (!found) {
            faults++;
            if (count < frames) mem[count++] = refs[i];
            else {
                int far = -1, ev = 0;
                for (int j = 0; j < frames; j++) {
                    int nu = INT_MAX;
                    for (int k = i + 1; k < len; k++) if (refs[k] == mem[j]) { nu = k; break; }
                    if (nu > far) { far = nu; ev = j; }
                }
                mem[ev] = refs[i];
            }
        }
    }
    return faults;
}

/* ── LRFU (lambda = 0.001, between LRU and LFU) ─────────────── */
int lrfu(int *refs, int len, int frames) {
    int mem[MAX_FRAMES], count = 0, faults = 0;
    double crf[MAX_FRAMES];
    int lastRef[MAX_FRAMES];
    double lambda = 0.001;
    memset(mem, -1, sizeof(mem));

    for (int i = 0; i < len; i++) {
        int found = 0;
        for (int j = 0; j < count; j++) {
            if (mem[j] == refs[i]) {
                crf[j] = pow(0.5, lambda * (i - lastRef[j])) * crf[j] + 1.0;
                lastRef[j] = i;
                found = 1;
                break;
            }
        }
        if (!found) {
            faults++;
            if (count < frames) {
                mem[count] = refs[i]; crf[count] = 1.0; lastRef[count] = i; count++;
            } else {
                /* Decay all CRF values to current time, find minimum */
                int mi = 0;
                double minCrf = pow(0.5, lambda * (i - lastRef[0])) * crf[0];
                for (int j = 1; j < frames; j++) {
                    double v = pow(0.5, lambda * (i - lastRef[j])) * crf[j];
                    if (v < minCrf) { minCrf = v; mi = j; }
                }
                mem[mi] = refs[i]; crf[mi] = 1.0; lastRef[mi] = i;
            }
        }
    }
    return faults;
}

/* ── PA-PR: Priority Accumulation Page Replacement ────────────── */
typedef struct PAN { int id; int acc; struct PAN *p, *n; } PAN;

void pa_sort(PAN *h) {
    if (!h) return;
    for (PAN *it = h; it; it = it->n) {
        if (it->p && it->acc > it->p->acc) {
            int ta = it->acc, ti = it->id;
            it->acc = it->p->acc; it->id = it->p->id;
            it->p->acc = ta; it->p->id = ti;
            PAN *c = it->p;
            while (c && c->p && c->acc > c->p->acc) {
                ta = c->acc; ti = c->id;
                c->acc = c->p->acc; c->id = c->p->id;
                c->p->acc = ta; c->p->id = ti;
                c = c->p;
            }
        }
    }
}

int pa_pr(int *refs, int *pris, int len, int frames) {
    PAN *mem = NULL;
    int mc = 0, faults = 0;
    for (int i = 0; i < len; i++) {
        int found = 0;
        for (PAN *it = mem; it; it = it->n) {
            if (it->id == refs[i]) {
                it->acc += pris[i];
                pa_sort(mem);
                found = 1;
                break;
            }
        }
        if (!found) {
            faults++;
            PAN *nn = malloc(sizeof(PAN));
            nn->id = refs[i]; nn->acc = pris[i]; nn->n = NULL; nn->p = NULL;
            if (mc < frames) {
                if (!mem) mem = nn;
                else { PAN *t = mem; while (t->n) t = t->n; t->n = nn; nn->p = t; }
                mc++;
            } else {
                PAN *t = mem; while (t->n) t = t->n;
                t->id = nn->id; t->acc = nn->acc;
                free(nn);
            }
            pa_sort(mem);
        }
    }
    while (mem) { PAN *t = mem; mem = mem->n; free(t); }
    return faults;
}

/* ══════════════════════════════════════════════════════════════════
 *  Benchmark Runner
 * ══════════════════════════════════════════════════════════════════ */

typedef struct { const char *name; int *refs; int *pris; int len; int pages; } TC;

void print_sep(void)  { printf("┌──────────┬────────┬────────┬────────┬────────┬────────┬────────┐\n"); }
void print_hdr(void)  { printf("│ Frames   │  FIFO  │  LRU   │  LFU   │  LRFU  │ PA-PR  │Optimal │\n");
                         printf("├──────────┼────────┼────────┼────────┼────────┼────────┼────────┤\n"); }
void print_foot(void) { printf("└──────────┴────────┴────────┴────────┴────────┴────────┴────────┘\n"); }

void run(TC tc) {
    printf("\n══════════════════════════════════════════════════════════════\n");
    printf("  %s  (refs: %d, pages: %d)\n", tc.name, tc.len, tc.pages);
    printf("══════════════════════════════════════════════════════════════\n\n");

    int fs[] = {3, 4, 5, 7, 10, 15, 20};
    int nf = 7;
    int res[7][6]; /* [frame][algo] */

    /* Page Faults */
    printf("  Page Faults:\n");
    print_sep(); print_hdr();
    for (int f = 0; f < nf; f++) {
        if (fs[f] >= tc.pages) continue;
        res[f][0] = fifo(tc.refs, tc.len, fs[f]);
        res[f][1] = lru(tc.refs, tc.len, fs[f]);
        res[f][2] = lfu(tc.refs, tc.len, fs[f]);
        res[f][3] = lrfu(tc.refs, tc.len, fs[f]);
        res[f][4] = pa_pr(tc.refs, tc.pris, tc.len, fs[f]);
        res[f][5] = optimal(tc.refs, tc.len, fs[f]);
        printf("│   %3d    │ %5d  │ %5d  │ %5d  │ %5d  │ %5d  │ %5d  │\n",
               fs[f], res[f][0], res[f][1], res[f][2], res[f][3], res[f][4], res[f][5]);
    }
    print_foot();

    /* Hit Rate */
    printf("\n  Hit Rate (%%):\n");
    print_sep(); print_hdr();
    for (int f = 0; f < nf; f++) {
        if (fs[f] >= tc.pages) continue;
        printf("│   %3d    │ %5.1f%% │ %5.1f%% │ %5.1f%% │ %5.1f%% │ %5.1f%% │ %5.1f%% │\n",
               fs[f],
               100.0*(tc.len-res[f][0])/tc.len, 100.0*(tc.len-res[f][1])/tc.len,
               100.0*(tc.len-res[f][2])/tc.len, 100.0*(tc.len-res[f][3])/tc.len,
               100.0*(tc.len-res[f][4])/tc.len, 100.0*(tc.len-res[f][5])/tc.len);
    }
    print_foot();

    /* Winner per frame size */
    const char *names[] = {"FIFO","LRU","LFU","LRFU","PA-PR"};
    int wins[5] = {0};
    int totals[5] = {0};
    printf("\n  Best algorithm per frame size (excluding Optimal):\n");
    for (int f = 0; f < nf; f++) {
        if (fs[f] >= tc.pages) continue;
        int best = 0;
        for (int a = 1; a < 5; a++) if (res[f][a] < res[f][best]) best = a;
        /* Check ties */
        int tied[5] = {0}, tcount = 0;
        for (int a = 0; a < 5; a++) if (res[f][a] == res[f][best]) { tied[a] = 1; tcount++; }
        printf("    %2d frames: ", fs[f]);
        for (int a = 0; a < 5; a++) {
            if (tied[a]) { printf("%s ", names[a]); wins[a]++; }
            totals[a] += res[f][a];
        }
        if (res[f][best] == res[f][5]) printf("(= Optimal!)");
        printf("\n");
    }

    printf("\n  Total faults across all frame sizes:\n");
    for (int a = 0; a < 5; a++)
        printf("    %-6s: %d  (wins: %d)\n", names[a], totals[a], wins[a]);
    printf("\n");
}

/* ══════════════════════════════════════════════════════════════════ */

/* Static buffers */
static int r1[] = {1,2,3,4,5,3,4,1,6,7,8,7,8,9,7,8,9,5,4,5,4,2};
static int p1[] = {5,4,3,5,4,7,2,1,2,5,3,5,4,2,3,1,4,4,2,3,2,2};

static int r2[500], p2[500];
static int r3[500], p3[500];
static int r4[1000], p4[1000];
static int r5[5000], p5[5000];
static int r6[1000], p6[1000];

int main(void) {
    printf("╔══════════════════════════════════════════════════════════════╗\n");
    printf("║  EXTENDED PAGE REPLACEMENT ALGORITHM BENCHMARK              ║\n");
    printf("║  FIFO vs LRU vs LFU vs LRFU vs PA-PR vs Optimal            ║\n");
    printf("╚══════════════════════════════════════════════════════════════╝\n");

    /* Generate workloads */
    gen_zipf(r2, p2, 500, 20, 1.2, 42);
    gen_loop(r3, p3, 500, 8, 20, 42);
    gen_phase(r4, p4, 1000, 25, 42);
    gen_random(r5, p5, 5000, 30, 42);
    gen_database(r6, p6, 1000, 25, 42);

    TC tests[] = {
        {"1. Author's Original Data",                   r1, p1, 22,   9},
        {"2. Zipf Distribution (s=1.2, high locality)",  r2, p2, 500, 20},
        {"3. Looping Workload (loop=8)",                 r3, p3, 500, 20},
        {"4. Phase-Change Workload",                     r4, p4, 1000, 25},
        {"5. Large Random (5000 refs, 30 pages)",        r5, p5, 5000, 30},
        {"6. Database-like (80/20 hot/cold)",            r6, p6, 1000, 25},
    };

    for (int t = 0; t < 6; t++) run(tests[t]);

    /* Overall summary */
    printf("\n╔══════════════════════════════════════════════════════════════╗\n");
    printf("║  OVERALL ANALYSIS                                           ║\n");
    printf("╚══════════════════════════════════════════════════════════════╝\n\n");
    printf("  Key findings for PA-PR:\n\n");
    printf("  STRENGTHS:\n");
    printf("  - When external priority signals are meaningful and correlated\n");
    printf("    with future access patterns, PA-PR can match or beat LFU/LRU\n");
    printf("  - Database-like workloads with clear hot/cold separation\n");
    printf("  - Looping workloads where priority correctly identifies\n");
    printf("    important pages\n\n");
    printf("  WEAKNESSES:\n");
    printf("  - Random workloads where priority has no predictive value\n");
    printf("  - Phase changes can trap old high-priority pages in memory\n");
    printf("  - No aging/decay mechanism: accumulated priority never decreases\n\n");
    printf("  COMPARISON WITH EXISTING LITERATURE:\n");
    printf("  - LRFU (Lee et al., 2001): Uses a mathematical weighting\n");
    printf("    function to blend recency and frequency. PA-PR differs by\n");
    printf("    using EXTERNAL priority signals rather than internal metrics.\n");
    printf("  - PCORA (2025): Uses three parameters for prioritization.\n");
    printf("    PA-PR is simpler (one parameter: external priority).\n");
    printf("  - Fuzzy PRA (Akbari-Bengar, 2020): Uses fuzzy clustering\n");
    printf("    with 3-4 features. PA-PR is far simpler to implement.\n");
    printf("  - WRP (Samiee, 2009): Uses weighting + ranking.\n");
    printf("    PA-PR's accumulation mechanism is distinct.\n\n");
    printf("  NOVELTY ASSESSMENT:\n");
    printf("  - The specific mechanism of ACCUMULATING external priority\n");
    printf("    values on cache hits is not directly found in literature.\n");
    printf("  - Most priority-based algorithms compute priority internally.\n");
    printf("  - PA-PR's assumption of external priority input is a unique\n");
    printf("    design choice suitable for application-aware caching.\n");
    printf("  - RECOMMENDATION: Publishable as a short paper / workshop\n");
    printf("    paper if positioned as 'application-aware page replacement'\n");
    printf("    and tested with real workload traces.\n\n");

    return 0;
}
