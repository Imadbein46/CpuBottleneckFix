#define _GNU_SOURCE
#include <sys/mman.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <tlhelp32.h>
static int prot(DWORD p) { return p >= 0x10 ? PROT_READ | PROT_WRITE | PROT_EXEC : (p == PAGE_READONLY ? PROT_READ : PROT_READ | PROT_WRITE); }
LPVOID VirtualAlloc(LPVOID a, SIZE_T n, DWORD t, DWORD p) { (void)t; void* r = mmap(a, n, prot(p), MAP_PRIVATE | MAP_ANONYMOUS | (a ? MAP_FIXED_NOREPLACE : 0), -1, 0); return r == MAP_FAILED ? 0 : r; }
BOOL VirtualFree(LPVOID a, SIZE_T n, DWORD t) { (void)t; munmap(a, n ? n : 4096); return 1; }
BOOL VirtualProtect(LPVOID a, SIZE_T n, DWORD p, PDWORD old) { uintptr_t s = (uintptr_t)a & ~4095UL; uintptr_t e = ((uintptr_t)a + n + 4095) & ~4095UL; if (old) *old = PAGE_EXECUTE_READ; return mprotect((void*)s, e - s, p == PAGE_EXECUTE_READ ? PROT_READ | PROT_WRITE | PROT_EXEC : prot(p)) == 0; }
SIZE_T VirtualQuery(LPCVOID addr, PMEMORY_BASIC_INFORMATION m, SIZE_T len) {   /* from /proc/self/maps */
    FILE* f = fopen("/proc/self/maps", "r"); if (!f) return 0;
    uintptr_t q = (uintptr_t)addr & ~4095UL, prevEnd = 0, lo, hi; char perms[8], line[512]; memset(m, 0, sizeof(*m));
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "%lx-%lx %7s", &lo, &hi, perms) != 3) continue;
        if (q >= lo && q < hi) { m->BaseAddress = (void*)q; m->AllocationBase = (void*)lo; m->RegionSize = hi - q; m->State = MEM_COMMIT; m->Protect = strchr(perms, 'x') ? PAGE_EXECUTE_READ : PAGE_READWRITE; fclose(f); return len; }
        if (q < lo) { m->BaseAddress = (void*)q; m->AllocationBase = 0; m->RegionSize = lo - q; m->State = MEM_FREE; m->Protect = PAGE_NOACCESS; fclose(f); return len; }
        prevEnd = hi;
    }
    fclose(f); (void)prevEnd; m->BaseAddress = (void*)q; m->RegionSize = 0x10000; m->State = MEM_FREE; return len;
}
void GetSystemInfo(SYSTEM_INFO* s) { memset(s, 0, sizeof *s); s->dwPageSize = 4096; s->dwAllocationGranularity = 0x10000; s->lpMinimumApplicationAddress = (void*)0x10000; s->lpMaximumApplicationAddress = (void*)0x7ffffffeffffUL; }
BOOL FlushInstructionCache(HANDLE h, LPCVOID a, SIZE_T n) { (void)h; (void)a; (void)n; return 1; }
HANDLE GetCurrentProcess(void) { return INVALID_HANDLE_VALUE; }
DWORD GetCurrentProcessId(void) { return 1; }
DWORD GetCurrentThreadId(void) { return 1; }
DWORD GetLastError(void) { return ERROR_NO_MORE_FILES; }  /* what Thread32First sets on an empty list */
HANDLE HeapCreate(DWORD a, SIZE_T b, SIZE_T c) { (void)a; (void)b; (void)c; return (HANDLE)1; }
BOOL HeapDestroy(HANDLE h) { (void)h; return 1; }
LPVOID HeapAlloc(HANDLE h, DWORD f, SIZE_T n) { (void)h; (void)f; return malloc(n); }
LPVOID HeapReAlloc(HANDLE h, DWORD f, LPVOID p, SIZE_T n) { (void)h; (void)f; return realloc(p, n); }
BOOL HeapFree(HANDLE h, DWORD f, LPVOID p) { (void)h; (void)f; free(p); return 1; }
/* single-threaded test: there are no other threads to freeze */
HANDLE CreateToolhelp32Snapshot(DWORD a, DWORD b) { (void)a; (void)b; return (HANDLE)2; }
BOOL Thread32First(HANDLE h, LPTHREADENTRY32 e) { (void)h; e->dwSize = sizeof *e; e->th32OwnerProcessID = 1; e->th32ThreadID = 1; return 1; }  /* the only (current) thread, which MinHook skips */
BOOL Thread32Next(HANDLE h, LPTHREADENTRY32 e) { (void)h; (void)e; return 0; }
HANDLE OpenThread(DWORD a, BOOL b, DWORD c) { (void)a; (void)b; (void)c; return 0; }
DWORD SuspendThread(HANDLE h) { (void)h; return 0; }
DWORD ResumeThread(HANDLE h) { (void)h; return 0; }
BOOL GetThreadContext(HANDLE h, CONTEXT* c) { (void)h; (void)c; return 0; }
BOOL SetThreadContext(HANDLE h, const CONTEXT* c) { (void)h; (void)c; return 0; }
BOOL CloseHandle(HANDLE h) { (void)h; return 1; }
void Sleep(DWORD ms) { usleep(ms * 1000); }
HMODULE GetModuleHandleW(LPCWSTR n) { (void)n; return 0; }
FARPROC GetProcAddress(HMODULE m, LPCSTR n) { (void)m; (void)n; return 0; }
LONG InterlockedCompareExchange(volatile LONG* d, LONG x, LONG c) { return __sync_val_compare_and_swap(d, c, x); }
LONG InterlockedExchange(volatile LONG* d, LONG x) { return __atomic_exchange_n(d, x, __ATOMIC_SEQ_CST); }
