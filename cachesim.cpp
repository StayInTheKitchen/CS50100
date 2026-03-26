#include "cachesim.hpp"
#include <stdio.h>

typedef char cache_result_t;
static const cache_result_t L1_HIT    = 0;
static const cache_result_t L1_MISS   = 1;
static const cache_result_t L2_HIT    = 2;
static const cache_result_t L2_MISS   = 3;


void print_log(char rw, uint64_t address, cache_result_t L1_result, cache_result_t L2_result, bool prefetchhit, uint64_t prefetch_start, uint64_t prefetch_end) {
    return;

    static int cnt = 0;
    printf("\n");

    printf("%d|%c|%" PRIx64 "|", cnt++, rw, address);

    if (L1_result == L1_HIT) {
        printf("L1Hit");
        return;
    }
    printf("L1Miss");

    if (L2_result == L2_HIT) {
        printf("|L2Hit");
    }
    else {
        printf("|L2Miss");
    }

    if (prefetchhit) {
        printf("|PrefetchHit");
        return;
    }

    if (prefetch_start == 0 && prefetch_end == 0)
        return;

    printf("|Prefetch(2,%" PRIx64 "-%" PRIx64 ")", prefetch_start, prefetch_end);

    return;
}

uint64_t Block_Addr(uint64_t address, uint64_t b) {
    return (address >> b) << b;
}


typedef struct cache_tag_t {
    uint64_t tag;
    uint64_t timestamp;
    bool valid;
    bool dirty;
    bool is_prefetched;
} cache_tag_t;

class L1_cache {
private:
    uint64_t c1;
    uint64_t b1;
    uint64_t s1;
    cache_tag_t **tag_arrays;

public:
    L1_cache() {}

    void init(int c1, int b1, int s1) {
        this->c1 = c1;
        this->b1 = b1;
        this->s1 = s1;

        uint64_t num_sets = (1 << c1) / ((1 << b1) * (1 << s1));
        tag_arrays = new cache_tag_t*[num_sets];
        for (uint64_t i = 0; i < num_sets; i++) {
            tag_arrays[i] = new cache_tag_t[1 << s1];
            for (uint64_t j = 0; j < (1ULL << s1); j++) {
                tag_arrays[i][j].valid = false;
                tag_arrays[i][j].dirty = false;
                tag_arrays[i][j].timestamp = 0;
                tag_arrays[i][j].tag = 0;
                tag_arrays[i][j].is_prefetched = false;
            }
        }
    }

    cache_result_t access(char rw, uint64_t address, cache_stats_t* p_stats, uint64_t timestamp);
};

class L2_cache {
private:
    uint64_t c2;
    uint64_t b2;
    uint64_t s2;
    uint32_t k;
    cache_tag_t **tag_arrays;

    uint64_t Last_Miss_Block_Address;
    uint64_t Pending_Stride;

public:
    L2_cache() {}

    void init(int c2, int b2, int s2, int k) {
        this->c2 = c2;
        this->b2 = b2;
        this->s2 = s2;
        this->k = k;

        uint64_t num_sets = (1 << c2) / ((1 << b2) * (1 << s2));
        tag_arrays = new cache_tag_t*[num_sets];
        for (uint64_t i = 0; i < num_sets; i++) {
            tag_arrays[i] = new cache_tag_t[1 << s2];
            for (uint64_t j = 0; j < (1ULL << s2); j++) {
                tag_arrays[i][j].valid = false;
                tag_arrays[i][j].dirty = false;
                tag_arrays[i][j].timestamp = 0;
                tag_arrays[i][j].tag = 0;
                tag_arrays[i][j].is_prefetched = false;
            }
        }

        this->Last_Miss_Block_Address = 0;
        this->Pending_Stride = 0;
    }


    // set_dirty에서 dirty 할때 timestamp update 해야되도냐?
    bool set_dirty(uint64_t address, cache_stats_t* p_stats, uint64_t timestamp) {
        uint64_t tag, index;
        get_tag_index(address, c2, b2, s2, &tag, &index);
        cache_tag_t* set = tag_arrays[index];

        for (uint64_t i = 0; i < (1ULL << s2); i++) {
            if (set[i].valid && set[i].tag == tag) {
                set[i].dirty = true;
                return true;
            }
        }
        return false;
    }

    cache_result_t access(char rw, uint64_t address, cache_stats_t* p_stats, uint64_t timestamp);
};

L1_cache L1;
L2_cache L2;

void get_tag_index(uint64_t address, uint64_t c, uint64_t b, uint64_t s, uint64_t* tag, uint64_t* index) {
    *tag = address >> (c - s);
    *index = (address & ((1ULL << (c -s)) - 1)) >> b;
}

cache_result_t L1_cache::access(char rw, uint64_t address, cache_stats_t* p_stats, uint64_t timestamp) {
    p_stats->L1_accesses++;

    uint64_t tag, index;
    get_tag_index(address, c1, b1, s1, &tag, &index);
    cache_tag_t* set = tag_arrays[index];

    for (uint64_t i = 0; i < (1ULL << s1); i++) {
        // L1 hit
        if (set[i].valid && set[i].tag == tag) {
            set[i].timestamp = timestamp;
            if (rw == WRITE) {
                set[i].dirty = true;
            }
            print_log(rw, address, L1_HIT, L2_HIT, 0, 0, 0);
            return L1_HIT;
        }
    }

    // L1 miss
    p_stats->L1_read_misses += (rw == READ);
    p_stats->L1_write_misses += (rw == WRITE);

    cache_result_t L2_result = L2.access(rw, address, p_stats, timestamp);


    for (uint64_t i = 0; i < (1ULL << s1); i++) {
        if (!set[i].valid) {
            set[i].valid = true;
            set[i].dirty = (rw == WRITE);
            set[i].tag = tag;
            set[i].timestamp = timestamp;
            return L1_MISS;
        }
    }

    // evict the least recently used block
    uint64_t evict_index = 0;
    for (uint64_t i = 1; i < (1ULL << s1); i++) {
        if (set[i].timestamp < set[evict_index].timestamp) {
            evict_index = i;
        }
    }
    if (set[evict_index].dirty) {
        // write back
        uint64_t evict_address = (set[evict_index].tag << (c1 - s1)) | (index << b1);

        // lookup L2 to find the corresponding block to write back
        bool result = L2.set_dirty(evict_address, p_stats, timestamp);

        if (!result) {
            p_stats->write_backs++;
        }
    }

    set[evict_index].valid = true;
    set[evict_index].dirty = (rw == WRITE);
    set[evict_index].tag = tag;
    set[evict_index].timestamp = timestamp;
    set[evict_index].is_prefetched = false;

    return L1_MISS;
}

cache_result_t L2_cache::access(char rw, uint64_t address, cache_stats_t* p_stats, uint64_t timestamp) {
    p_stats->L2_accesses++;

    uint64_t tag, index;
    get_tag_index(address, c2, b2, s2, &tag, &index);
    cache_tag_t* set = tag_arrays[index];

    for (uint64_t i = 0; i < (1ULL << s2); i++) {
        // L2 hit
        if (set[i].valid && set[i].tag == tag) {
            if (set[i].is_prefetched) {
                p_stats->successful_prefetches++;
                set[i].is_prefetched = false;
                print_log(rw, address, L1_MISS, L2_HIT, 1, 0, 0);
            }
            else{
                print_log(rw, address, L1_MISS, L2_HIT, 0, 0, 0);
            }

            set[i].timestamp = timestamp;
            if (rw == WRITE) {
                set[i].dirty = true;
            }
            return L2_HIT;
        }
    }

    // L2 miss

    p_stats->L2_read_misses += (rw == READ);
    p_stats->L2_write_misses += (rw == WRITE);

    // prefetching
    uint64_t d = Block_Addr(address, b2) - Last_Miss_Block_Address;
    Last_Miss_Block_Address = Block_Addr(address, b2);

    if (d == Pending_Stride) {
        print_log(rw, address, L1_MISS, L2_MISS, 0, Block_Addr(address, b2) + 1 * Pending_Stride, Block_Addr(address, b2) + k * Pending_Stride);
        for (uint32_t i = 1; i <= k; i++) {
            uint64_t prefetch_address = Block_Addr(address, b2) + i * Pending_Stride;
            // uint64_t prefetch_address = address + i * Pending_Stride;
            uint64_t prefetch_tag, prefetch_index;
            get_tag_index(prefetch_address, c2, b2, s2, &prefetch_tag, &prefetch_index);
            cache_tag_t* prefetch_set = tag_arrays[prefetch_index];

            bool hit = false;
            for (uint64_t j = 0; j < (1ULL << s2); j++) {
                if (prefetch_set[j].valid && prefetch_set[j].tag == prefetch_tag) {
                    hit = true;
                    break;
                }
            }

            if (!hit) {
                p_stats->prefetched_blocks++;
                bool inserted = false;
                for (uint64_t j = 0; j < (1ULL << s2); j++) {
                    if (!prefetch_set[j].valid) {
                        prefetch_set[j].valid = true;
                        prefetch_set[j].dirty = false;
                        prefetch_set[j].tag = prefetch_tag;
                        prefetch_set[j].timestamp = 0;
                        prefetch_set[j].is_prefetched = true;

                        inserted = true;
                        break;
                    }
                }

                if (!inserted) {
                    uint64_t evict_index = 0;
                    for (uint64_t j = 1; j < (1ULL << s2); j++) {
                        if (prefetch_set[j].timestamp < prefetch_set[evict_index].timestamp) {
                            evict_index = j;
                        }
                    }
                    if (prefetch_set[evict_index].dirty) {
                        // write back to memory
                        p_stats->write_backs++;
                    }

                    prefetch_set[evict_index].valid = true;
                    prefetch_set[evict_index].dirty = false;
                    prefetch_set[evict_index].tag = prefetch_tag;
                    prefetch_set[evict_index].timestamp = 0;
                    prefetch_set[evict_index].is_prefetched = true;
                }
            }
        }
    }
    else{
        print_log(rw, address, L1_MISS, L2_MISS, 0, 0, 0);
    }
    Pending_Stride = d;

    // memory access
    // ...

    for (uint64_t i = 0; i < (1ULL << s2); i++) {
        if (!set[i].valid) {
            set[i].valid = true;
            set[i].dirty = (rw == WRITE);
            set[i].tag = tag;
            set[i].timestamp = timestamp;
            return L2_MISS;
        }
    }

    // evict the least recently used block
    uint64_t evict_index = 0;
    for (uint64_t i = 1; i < (1ULL << s2); i++) {
        if (set[i].timestamp < set[evict_index].timestamp) {
            evict_index = i;
        }
    }
    if (set[evict_index].dirty) {
        // write back to memory
        p_stats->write_backs++;
    }

    set[evict_index].valid = true;
    set[evict_index].dirty = (rw == WRITE);
    set[evict_index].tag = tag;
    set[evict_index].timestamp = timestamp;
    set[evict_index].is_prefetched = false;
    return L2_MISS;
}

/**
 * Subroutine for initializing the cache. You many add and initialize any global or heap
 * variables as needed.
 *
 * @c1 Total size of L1 in bytes is 2^C1
 * @b1 Size of each block in L1 in bytes is 2^B1
 * @s1 Number of blocks per set in L1 is 2^S1
 * @c2 Total size of L2 in bytes is 2^C2
 * @b2 Size of each block in L2 in bytes is 2^B2
 * @s2 Number of blocks per set in L2 is 2^S2
 * @k Prefetch K subsequent blocks
 */

uint64_t global_s1, global_s2;
void setup_cache(uint64_t c1, uint64_t b1, uint64_t s1, uint64_t c2, uint64_t b2, uint64_t s2, uint32_t k) {
    global_s1 = s1;
    global_s2 = s2;

    L1.init(c1, b1, s1);
    L2.init(c2, b2, s2, k);
}

/**
 * Subroutine that simulates the cache one trace event at a time.
 *
 * @rw The type of event. Either READ or WRITE
 * @address  The target memory address
 * @p_stats Pointer to the statistics structure
 */
void cache_access(char rw, uint64_t address, cache_stats_t* p_stats) {
    p_stats->accesses++;
    if (rw == READ) {
        p_stats->reads++;
    } else if (rw == WRITE) {
        p_stats->writes++;
    }

    static uint64_t timestamp = 0;
    timestamp++;

    L1.access(rw, address, p_stats, timestamp);
}

/**
 * Subroutine for cleaning up any outstanding memory operations and calculating overall statistics
 * such as miss rate or average access time.
 *
 * @p_stats Pointer to the statistics structure
 */
void complete_cache(cache_stats_t *p_stats) {
    double HT1 = 2.0 + 0.2 * global_s1;
    double HT2 = 4.0 + 0.4 * global_s2;
    double MP2 = 500.0;

    double MR1 = (double)(p_stats->L1_read_misses + p_stats->L1_write_misses) 
                / (double)p_stats->L1_accesses;
    double MR2 = (double)(p_stats->L2_read_misses + p_stats->L2_write_misses) 
                / (double)p_stats->L2_accesses;

    double MP1 = HT2 + MR2 * MP2;
    p_stats->avg_access_time = HT1 + MR1 * MP1;
}
