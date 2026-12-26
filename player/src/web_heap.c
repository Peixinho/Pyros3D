// The browser player's memory: small blocks (64 KB and less) kept in areas of their own.
//
// A page has 4 GB at the most, grown and never given back, and one heap for everything. A race loaded and left leaves a few
// tens of thousands of small blocks behind (names, cached shaders, script tables: 9 MB of them) wherever they fell - and
// they fell everywhere between the big ones: 3.2 GB free in 7,000 pieces, the largest 74 MB, and the third circuit's
// textures found no place. So the small ones come from a second heap, which takes the first one's memory 16 MB at a time
// and keeps it: what is left behind is left there, and the big blocks' places come back whole.
//
// Both are dlmalloc (Doug Lea's, public domain, the file emscripten itself builds): this is it once more, its names changed,
// growing by asking the first. malloc and the rest, defined here, are the program's (emscripten's own are weak).
#ifdef __EMSCRIPTEN__
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>

void* emscripten_builtin_malloc(size_t);
void emscripten_builtin_free(void*);
void* emscripten_builtin_calloc(size_t, size_t);
void* emscripten_builtin_realloc(void*, size_t);
void* emscripten_builtin_memalign(size_t, size_t);

#define SMALL_AREA (16u << 20)
#define SMALL_MOST 65536u
#define PAGE_BITS 16
static uint8_t smallPage[1u << (32 - PAGE_BITS)];     // (each 64 KB of the page's 4 GB: a small area's?)
static size_t smallBytes;
static char* smallEnd;
// (the second heap's "sbrk", called under its own lock: an area's start; asked for nothing, where the last one ends)
static void* SmallCore(intptr_t n)
{
	if (n == 0) return smallEnd ? smallEnd : (void*)(~(size_t)0);
	const size_t size = ((size_t)n + 65535u) & ~(size_t)65535u;
	char* p = (char*)emscripten_builtin_memalign(65536, size);
	if (!p) return (void*)(~(size_t)0);
	for (size_t k = 0; k < size >> PAGE_BITS; k++) __atomic_store_n(&smallPage[((uintptr_t)p >> PAGE_BITS) + k], 1, __ATOMIC_RELEASE);
	__atomic_add_fetch(&smallBytes, size, __ATOMIC_RELAXED);
	smallEnd = p + size;
	return p;
}

#define MORECORE SmallCore
#define MORECORE_CONTIGUOUS 0
#define DEFAULT_GRANULARITY SMALL_AREA
#define __libc_malloc small_libc_malloc
#define __libc_free small_libc_free
#define __libc_calloc small_libc_calloc
#define __libc_realloc small_libc_realloc
#define malloc small_malloc
#define free small_free
#define calloc small_calloc
#define realloc small_realloc
#define realloc_in_place small_realloc_in_place
#define memalign small_memalign
#define posix_memalign small_posix_memalign
#define valloc small_valloc
#define pvalloc small_pvalloc
#define mallinfo small_mallinfo
#define mallopt small_mallopt
#define malloc_trim small_malloc_trim
#define malloc_stats small_malloc_stats
#define malloc_usable_size small_malloc_usable_size
#define malloc_footprint small_malloc_footprint
#define malloc_max_footprint small_malloc_max_footprint
#define malloc_footprint_limit small_malloc_footprint_limit
#define malloc_set_footprint_limit small_malloc_set_footprint_limit
#define malloc_inspect_all small_malloc_inspect_all
#define independent_calloc small_independent_calloc
#define independent_comalloc small_independent_comalloc
#define bulk_free small_bulk_free
#define emscripten_builtin_malloc small_builtin_malloc
#define emscripten_builtin_free small_builtin_free
#define emscripten_builtin_calloc small_builtin_calloc
#define emscripten_builtin_realloc small_builtin_realloc
#define emscripten_builtin_memalign small_builtin_memalign
#include PYROS_DLMALLOC_C
#undef __libc_malloc
#undef __libc_free
#undef __libc_calloc
#undef __libc_realloc
#undef malloc
#undef free
#undef calloc
#undef realloc
#undef memalign
#undef posix_memalign
#undef mallinfo
#undef malloc_usable_size
#undef emscripten_builtin_malloc
#undef emscripten_builtin_free
#undef emscripten_builtin_calloc
#undef emscripten_builtin_realloc
#undef emscripten_builtin_memalign

static inline int IsSmall(const void* p) { return __atomic_load_n(&smallPage[(uintptr_t)p >> PAGE_BITS], __ATOMIC_ACQUIRE); }
// (a big block's length: its header, just before it - dlmalloc's own layout; the first heap's block, the same)
static inline size_t Usable(const void* p) { return dlmalloc_usable_size((void*)p); }

void* malloc(size_t n)
{
	if (n <= SMALL_MOST) { void* p = dlmalloc(n); if (p) return p; }
	return emscripten_builtin_malloc(n);
}
void free(void* p)
{
	if (!p) return;
	if (IsSmall(p)) dlfree(p); else emscripten_builtin_free(p);
}
void* calloc(size_t a, size_t b)
{
	size_t n;
	if (__builtin_mul_overflow(a, b, &n)) { errno = ENOMEM; return NULL; }
	if (n <= SMALL_MOST) { void* p = dlcalloc(1, n); if (p) return p; }
	return emscripten_builtin_calloc(1, n);
}
void* realloc(void* p, size_t n)
{
	if (!p) return malloc(n);
	const int small = IsSmall(p);
	if (small && n <= SMALL_MOST) { void* q = dlrealloc(p, n); if (q) return q; }
	else if (!small && n > SMALL_MOST) return emscripten_builtin_realloc(p, n);
	void* q = malloc(n);
	if (!q) return NULL;
	const size_t had = Usable(p);
	memcpy(q, p, had < n ? had : n);
	free(p);
	return q;
}
void* memalign(size_t align, size_t n)
{
	if (n <= SMALL_MOST && align <= 4096) { void* p = dlmemalign(align, n); if (p) return p; }
	return emscripten_builtin_memalign(align, n);
}
void* aligned_alloc(size_t align, size_t n) { return memalign(align, n); }
int posix_memalign(void** out, size_t align, size_t n)
{
	if (align < sizeof(void*) || (align & (align - 1))) return EINVAL;
	void* p = memalign(align, n);
	if (!p) return ENOMEM;
	*out = p; return 0;
}
size_t malloc_usable_size(void* p) { return p ? Usable(p) : 0; }
void* __libc_malloc(size_t n) { return malloc(n); }
void __libc_free(void* p) { free(p); }
void* __libc_calloc(size_t a, size_t b) { return calloc(a, b); }
void* __libc_realloc(void* p, size_t n) { return realloc(p, n); }

// For what is in use of both (player/src/main.cpp): the areas, which the first heap counts as blocks of its own, and what is
// in them
size_t pyrosSmallAreas(void) { return __atomic_load_n(&smallBytes, __ATOMIC_RELAXED); }
size_t pyrosSmallUsed(void) { return (size_t)dlmallinfo().uordblks; }
#endif
