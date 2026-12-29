/* Just enough of the Win32 API to compile the unmodified MinHook sources on x86-64 Linux, for a reproduction. */
#pragma once
#include <stddef.h>
#include <stdint.h>
typedef int BOOL; typedef unsigned char BYTE, UINT8; typedef signed char INT8; typedef unsigned short WORD, UINT16, WCHAR; typedef short INT16;
typedef uint32_t DWORD, UINT32, ULONG, UINT; typedef int32_t INT32, LONG; typedef uint64_t UINT64, ULONG64; typedef int64_t INT64;
typedef uintptr_t ULONG_PTR, DWORD_PTR, UINT_PTR; typedef intptr_t INT_PTR, LONG_PTR; typedef size_t SIZE_T;
typedef void VOID, *LPVOID, *PVOID, *HANDLE, *HMODULE; typedef const void *LPCVOID; typedef const char *LPCSTR; typedef const WCHAR *LPCWSTR; typedef DWORD *LPDWORD, *PDWORD; typedef uint8_t *LPBYTE, *PBYTE;
typedef void (*FARPROC)(void);
#define WINAPI
#define TRUE 1
#define FALSE 0
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define MEM_COMMIT 0x1000
#define MEM_RESERVE 0x2000
#define MEM_RELEASE 0x8000
#define MEM_FREE 0x10000
#define PAGE_NOACCESS 0x01
#define PAGE_READONLY 0x02
#define PAGE_READWRITE 0x04
#define PAGE_EXECUTE 0x10
#define PAGE_EXECUTE_READ 0x20
#define PAGE_EXECUTE_READWRITE 0x40
#define PAGE_EXECUTE_WRITECOPY 0x80
#define THREAD_SUSPEND_RESUME 2
#define THREAD_GET_CONTEXT 8
#define THREAD_SET_CONTEXT 16
#define THREAD_QUERY_INFORMATION 64
#define CONTEXT_CONTROL 1
#define TH32CS_SNAPTHREAD 4
#define ERROR_NO_MORE_FILES 18
#define FIELD_OFFSET(t, f) ((LONG)offsetof(t, f))
typedef struct { DWORD ContextFlags; uint64_t Rip; DWORD Eip; } CONTEXT;
typedef struct { PVOID BaseAddress, AllocationBase; DWORD AllocationProtect; SIZE_T RegionSize; DWORD State, Protect, Type; } MEMORY_BASIC_INFORMATION, *PMEMORY_BASIC_INFORMATION;
typedef struct { DWORD dwPageSize; LPVOID lpMinimumApplicationAddress, lpMaximumApplicationAddress; DWORD_PTR dwActiveProcessorMask; DWORD dwNumberOfProcessors, dwProcessorType, dwAllocationGranularity; WORD wProcessorLevel, wProcessorRevision; } SYSTEM_INFO;
#ifdef __cplusplus
extern "C" {
#endif
LPVOID VirtualAlloc(LPVOID, SIZE_T, DWORD, DWORD); BOOL VirtualFree(LPVOID, SIZE_T, DWORD); BOOL VirtualProtect(LPVOID, SIZE_T, DWORD, PDWORD); SIZE_T VirtualQuery(LPCVOID, PMEMORY_BASIC_INFORMATION, SIZE_T);
void GetSystemInfo(SYSTEM_INFO*); BOOL FlushInstructionCache(HANDLE, LPCVOID, SIZE_T); HANDLE GetCurrentProcess(void); DWORD GetCurrentProcessId(void); DWORD GetCurrentThreadId(void); DWORD GetLastError(void);
HANDLE HeapCreate(DWORD, SIZE_T, SIZE_T); BOOL HeapDestroy(HANDLE); LPVOID HeapAlloc(HANDLE, DWORD, SIZE_T); LPVOID HeapReAlloc(HANDLE, DWORD, LPVOID, SIZE_T); BOOL HeapFree(HANDLE, DWORD, LPVOID);
HANDLE OpenThread(DWORD, BOOL, DWORD); DWORD SuspendThread(HANDLE); DWORD ResumeThread(HANDLE); BOOL GetThreadContext(HANDLE, CONTEXT*); BOOL SetThreadContext(HANDLE, const CONTEXT*); BOOL CloseHandle(HANDLE); void Sleep(DWORD);
HMODULE GetModuleHandleW(LPCWSTR); FARPROC GetProcAddress(HMODULE, LPCSTR);
LONG InterlockedCompareExchange(volatile LONG*, LONG, LONG); LONG InterlockedExchange(volatile LONG*, LONG);
#ifdef __cplusplus
}
#endif
typedef uint64_t DWORD64, *PDWORD64;
typedef uint32_t *PUINT32;
