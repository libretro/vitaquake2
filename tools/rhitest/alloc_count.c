/* alloc_count: preloaded (LD_PRELOAD) under a test host, counts the
 * allocations made between rhitest_alloc_arm(1) and rhitest_alloc_arm(0)
 * and says where they came from.  The hosts arm it for the last quarter
 * of a run, when a map is up and nothing is loading: the core is to
 * allocate nothing then. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>

#define SITES 256

static void *(*real_malloc)(size_t);
static void *(*real_calloc)(size_t, size_t);
static void *(*real_realloc)(void *, size_t);
static int armed, resolving;
static void *site[SITES];
static unsigned long site_count[SITES];
/* (dlsym allocates while calloc is being looked up) */
static char early[4096];
static size_t early_used;

static void note(void *caller)
{
   int i;
   if (!armed)
      return;
   for (i = 0; i < SITES; i++)
   {
      if (site[i] == caller || !site[i])
      {
         site[i] = caller;
         site_count[i]++;
         return;
      }
   }
}

void *malloc(size_t size)
{
   if (!real_malloc)
      *(void **)&real_malloc = dlsym(RTLD_NEXT, "malloc");
   note(__builtin_return_address(0));
   return real_malloc(size);
}

void *calloc(size_t count, size_t size)
{
   if (!real_calloc)
   {
      if (resolving)
      {
         void *p = early + early_used;
         early_used += (count * size + 15) & ~(size_t)15;
         return early_used <= sizeof(early) ? p : NULL;
      }
      resolving = 1;
      *(void **)&real_calloc = dlsym(RTLD_NEXT, "calloc");
      resolving = 0;
   }
   note(__builtin_return_address(0));
   return real_calloc(count, size);
}

void *realloc(void *p, size_t size)
{
   if (!real_realloc)
      *(void **)&real_realloc = dlsym(RTLD_NEXT, "realloc");
   note(__builtin_return_address(0));
   return real_realloc(p, size);
}

void *memalign(size_t align, size_t size)
{
   static void *(*real_memalign)(size_t, size_t);
   if (!real_memalign)
      *(void **)&real_memalign = dlsym(RTLD_NEXT, "memalign");
   note(__builtin_return_address(0));
   return real_memalign(align, size);
}

void rhitest_alloc_arm(int on)
{
   armed = on;
}

/* Allocations counted whose caller is in a module named like @module
 * (NULL: any), each site printed; libc's own (fopen's buffer, say) are
 * counted with it, being made on a caller's behalf */
unsigned long rhitest_alloc_count(const char *module)
{
   unsigned long total = 0;
   int i;
   armed = 0;
   for (i = 0; i < SITES && site[i]; i++)
   {
      Dl_info info;
      const char *name = "?";
      if (dladdr(site[i], &info) && info.dli_fname)
         name = info.dli_fname;
      if (module && !strstr(name, module) && !strstr(name, "libc.so"))
         continue;
      total += site_count[i];
      fprintf(stderr, "   %lu allocations from %s+0x%lx\n", site_count[i], name,
            (unsigned long)((char *)site[i] - (char *)info.dli_fbase));
   }
   return total;
}
