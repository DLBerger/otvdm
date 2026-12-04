/*
 * Wine virtual DOS machine
 *
 * Copyright 2003 Alexandre Julliard
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 */
#include "config.h"
#define CP_UNIXCP CP_ACP
#include "wine/port.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
#include <io.h>

#include "windef.h"
#include "winbase.h"
#include "wine/winbase16.h"
#include "wine/unicode.h"
#include "wine/debug.h"
#include "resource.h"
#include "windows.h"
#include <winioctl.h>
#include <virtdisk.h>
#include "otvdm_config.h"

WINE_DEFAULT_DEBUG_CHANNEL(winevdm);

extern void __wine_load_dos_exe( LPCSTR filename, LPCSTR cmdline );

/***********************************************************************
 *           build_command_line
 *
 * Build the command line of a process from the argv array.
 * Copied from ENV_BuildCommandLine.
 */
static char *build_command_line( char **argv )
{
    int len;
    char *p, **arg, *cmd_line;

    if (!argv[0])
        return "";
    len = 0;
    for (arg = argv; *arg; arg++)
    {
        BOOL has_space;
        int bcount;
        char* a;

        has_space=FALSE;
        bcount=0;
        a=*arg;
        if( !*a ) has_space=TRUE;
        while (*a!='\0') {
            if (*a=='\\') {
                bcount++;
            } else {
                if (*a==' ' || *a=='\t') {
                    has_space=TRUE;
                } else if (*a=='"') {
                    /* doubling of '\' preceding a '"',
                     * plus escaping of said '"'
                     */
                    len+=2*bcount+1;
                }
                bcount=0;
            }
            a++;
        }
        len+=(a-*arg)+1 /* for the separating space */;
        if (has_space)
            len+=2; /* for the quotes */
    }

    if (!(cmd_line = HeapAlloc( GetProcessHeap(), 0, len ? len + 1 : 2 ))) 
        return NULL;

    p = cmd_line;
    *p++ = (len - 1 < 256) ? len - 1 /* remove last space */ : 255;
    for (arg = argv; *arg; arg++)
    {
        BOOL has_space,has_quote;
        char* a;

        /* Check for quotes and spaces in this argument */
        has_space=has_quote=FALSE;
        a=*arg;
        if( !*a ) has_space=TRUE;
        while (*a!='\0') {
            if (*a==' ' || *a=='\t') {
                has_space=TRUE;
                if (has_quote)
                    break;
            } else if (*a=='"') {
                has_quote=TRUE;
                if (has_space)
                    break;
            }
            a++;
        }

        /* Now transfer it to the command line */
        if (has_space)
            *p++='"';
        if (has_quote) {
            int bcount;

            bcount=0;
            a=*arg;
            while (*a!='\0') {
                if (*a=='\\') {
                    *p++=*a;
                    bcount++;
                } else {
                    if (*a=='"') {
                        int i;

                        /* Double all the '\\' preceding this '"', plus one */
                        for (i=0;i<=bcount;i++)
                            *p++='\\';
                        *p++='"';
                    } else {
                        *p++=*a;
                    }
                    bcount=0;
                }
                a++;
            }
        } else {
            strcpy(p,*arg);
            p+=strlen(*arg);
        }
        if (has_space)
            *p++='"';
        *p++=' ';
    }
    if (len) p--;  /* remove last space */
    *p = '\0';
    return cmd_line;
}

/***********************************************************************
 *           usage
 */
static void usage(void)
{
    WINE_MESSAGE( "Usage: winevdm.exe [--app-name app.exe] command line\n\n" );
    ExitProcess(1);
}

#include <winternl.h>

typedef struct _CURDIR
{
    UNICODE_STRING DosPath;
    PVOID Handle;
} CURDIR, *PCURDIR;

typedef struct RTL_DRIVE_LETTER_CURDIR
{
    USHORT              Flags;
    USHORT              Length;
    ULONG               TimeStamp;
    UNICODE_STRING      DosPath;
} RTL_DRIVE_LETTER_CURDIR, *PRTL_DRIVE_LETTER_CURDIR;

typedef struct tagRTL_BITMAP {
    ULONG  SizeOfBitMap; /* Number of bits in the bitmap */
    PULONG Buffer; /* Bitmap data, assumed sized to a DWORD boundary */
} RTL_BITMAP, *PRTL_BITMAP;

typedef const RTL_BITMAP *PCRTL_BITMAP;

typedef struct tagRTL_BITMAP_RUN {
    ULONG StartingIndex; /* Bit position at which run starts */
    ULONG NumberOfBits;  /* Size of the run in bits */
} RTL_BITMAP_RUN, *PRTL_BITMAP_RUN;

typedef const RTL_BITMAP_RUN *PCRTL_BITMAP_RUN;

/* value for Flags field (FIXME: not the correct name) */
#define PROCESS_PARAMS_FLAG_NORMALIZED 1

typedef struct _GDI_TEB_BATCH
{
    ULONG  Offset;
    HANDLE HDC;
    ULONG  Buffer[0x136];
} GDI_TEB_BATCH;

typedef struct _RTL_ACTIVATION_CONTEXT_STACK_FRAME
{
    struct _RTL_ACTIVATION_CONTEXT_STACK_FRAME *Previous;
    struct _ACTIVATION_CONTEXT                 *ActivationContext;
    ULONG                                       Flags;
} RTL_ACTIVATION_CONTEXT_STACK_FRAME, *PRTL_ACTIVATION_CONTEXT_STACK_FRAME;

typedef struct _ACTIVATION_CONTEXT_STACK
{
    ULONG                               Flags;
    ULONG                               NextCookieSequenceNumber;
    RTL_ACTIVATION_CONTEXT_STACK_FRAME *ActiveFrame;
    LIST_ENTRY                          FrameListCache;
} ACTIVATION_CONTEXT_STACK, *PACTIVATION_CONTEXT_STACK;

/***********************************************************************
* PEB data structure
*/
typedef struct 
{                                                                 /* win32/win64 */
    BOOLEAN                      InheritedAddressSpace;             /* 000/000 */
    BOOLEAN                      ReadImageFileExecOptions;          /* 001/001 */
    BOOLEAN                      BeingDebugged;                     /* 002/002 */
    BOOLEAN                      SpareBool;                         /* 003/003 */
    HANDLE                       Mutant;                            /* 004/008 */
    HMODULE                      ImageBaseAddress;                  /* 008/010 */
    PPEB_LDR_DATA                LdrData;                           /* 00c/018 */
    RTL_USER_PROCESS_PARAMETERS *ProcessParameters;                 /* 010/020 */
    PVOID                        SubSystemData;                     /* 014/028 */
    HANDLE                       ProcessHeap;                       /* 018/030 */
    PRTL_CRITICAL_SECTION        FastPebLock;                       /* 01c/038 */
    PVOID /*PPEBLOCKROUTINE*/    FastPebLockRoutine;                /* 020/040 */
    PVOID /*PPEBLOCKROUTINE*/    FastPebUnlockRoutine;              /* 024/048 */
    ULONG                        EnvironmentUpdateCount;            /* 028/050 */
    PVOID                        KernelCallbackTable;               /* 02c/058 */
    ULONG                        Reserved[2];                       /* 030/060 */
    PVOID /*PPEB_FREE_BLOCK*/    FreeList;                          /* 038/068 */
    ULONG                        TlsExpansionCounter;               /* 03c/070 */
    PRTL_BITMAP                  TlsBitmap;                         /* 040/078 */
    ULONG                        TlsBitmapBits[2];                  /* 044/080 */
    PVOID                        ReadOnlySharedMemoryBase;          /* 04c/088 */
    PVOID                        ReadOnlySharedMemoryHeap;          /* 050/090 */
    PVOID                       *ReadOnlyStaticServerData;          /* 054/098 */
    PVOID                        AnsiCodePageData;                  /* 058/0a0 */
    PVOID                        OemCodePageData;                   /* 05c/0a8 */
    PVOID                        UnicodeCaseTableData;              /* 060/0b0 */
    ULONG                        NumberOfProcessors;                /* 064/0b8 */
    ULONG                        NtGlobalFlag;                      /* 068/0bc */
    LARGE_INTEGER                CriticalSectionTimeout;            /* 070/0c0 */
    SIZE_T                       HeapSegmentReserve;                /* 078/0c8 */
    SIZE_T                       HeapSegmentCommit;                 /* 07c/0d0 */
    SIZE_T                       HeapDeCommitTotalFreeThreshold;    /* 080/0d8 */
    SIZE_T                       HeapDeCommitFreeBlockThreshold;    /* 084/0e0 */
    ULONG                        NumberOfHeaps;                     /* 088/0e8 */
    ULONG                        MaximumNumberOfHeaps;              /* 08c/0ec */
    PVOID                       *ProcessHeaps;                      /* 090/0f0 */
    PVOID                        GdiSharedHandleTable;              /* 094/0f8 */
    PVOID                        ProcessStarterHelper;              /* 098/100 */
    PVOID                        GdiDCAttributeList;                /* 09c/108 */
    PVOID                        LoaderLock;                        /* 0a0/110 */
    ULONG                        OSMajorVersion;                    /* 0a4/118 */
    ULONG                        OSMinorVersion;                    /* 0a8/11c */
    ULONG                        OSBuildNumber;                     /* 0ac/120 */
    ULONG                        OSPlatformId;                      /* 0b0/124 */
    ULONG                        ImageSubSystem;                    /* 0b4/128 */
    ULONG                        ImageSubSystemMajorVersion;        /* 0b8/12c */
    ULONG                        ImageSubSystemMinorVersion;        /* 0bc/130 */
    ULONG                        ImageProcessAffinityMask;          /* 0c0/134 */
    HANDLE                       GdiHandleBuffer[28];               /* 0c4/138 */
    ULONG                        unknown[6];                        /* 134/218 */
    PVOID                        PostProcessInitRoutine;            /* 14c/230 */
    PRTL_BITMAP                  TlsExpansionBitmap;                /* 150/238 */
    ULONG                        TlsExpansionBitmapBits[32];        /* 154/240 */
    ULONG                        SessionId;                         /* 1d4/2c0 */
    ULARGE_INTEGER               AppCompatFlags;                    /* 1d8/2c8 */
    ULARGE_INTEGER               AppCompatFlagsUser;                /* 1e0/2d0 */
    PVOID                        ShimData;                          /* 1e8/2d8 */
    PVOID                        AppCompatInfo;                     /* 1ec/2e0 */
    UNICODE_STRING               CSDVersion;                        /* 1f0/2e8 */
    PVOID                        ActivationContextData;             /* 1f8/2f8 */
    PVOID                        ProcessAssemblyStorageMap;         /* 1fc/300 */
    PVOID                        SystemDefaultActivationData;       /* 200/308 */
    PVOID                        SystemAssemblyStorageMap;          /* 204/310 */
    SIZE_T                       MinimumStackCommit;                /* 208/318 */
    PVOID                       *FlsCallback;                       /* 20c/320 */
    LIST_ENTRY                   FlsListHead;                       /* 210/328 */
    PRTL_BITMAP                  FlsBitmap;                         /* 218/338 */
    ULONG                        FlsBitmapBits[4];                  /* 21c/340 */
} PEB2, *PPEB2;
/***********************************************************************
* TEB data structure
*/
typedef struct
{                                                                 /* win32/win64 */
    NT_TIB                       Tib;                               /* 000/0000 */
    PVOID                        EnvironmentPointer;                /* 01c/0038 */
    HANDLE                    ClientId1, ClientId2;                          /* 020/0040 */
    PVOID                        ActiveRpcHandle;                   /* 028/0050 */
    PVOID                        ThreadLocalStoragePointer;         /* 02c/0058 */
    PPEB2                         Peb;                               /* 030/0060 */
} TEB2, *PTEB2;

//===reactos/sdk/include/ndk/pstypes.h==
// PEB.AppCompatFlags
// Tag FLAG_MASK_KERNEL
//
typedef enum _APPCOMPAT_FLAGS
{
    GetShortPathNameNT4 = 0x1,
    GetDiskFreeSpace2GB = 0x8,
    FTMFromCurrentAPI = 0x20,
    DisallowCOMBindingNotifications = 0x40,
    Ole32ValidatePointers = 0x80,
    DisableCicero = 0x100,
    Ole32EnableAsyncDocFile = 0x200,
    EnableLegacyExceptionHandlinginOLE = 0x400,
    DisableAdvanceRPCClientHardening = 0x800,
    DisableMaybeNULLSizeisConsistencycheck = 0x1000,
    DisableAdvancedRPCrangeCheck = 0x4000,
    EnableLegacyExceptionHandlingInRPC = 0x8000,
    EnableLegacyNTFSFlagsForDocfileOpens = 0x10000,
    DisableNDRIIDConsistencyCheck = 0x20000,
    UserDisableForwarderPatch = 0x40000,
    DisableNewWMPAINTDispatchInOLE = 0x100000,
    Unknown0x00400000 = 0x00400000,
    DoNotAddToCache = 0x80000000,
} APPCOMPAT_FLAGS;


//
// PEB.AppCompatFlagsUser.LowPart
// Tag FLAG_MASK_USER
//
typedef enum _APPCOMPAT_USERFLAGS
{
    DisableAnimation = 0x1,
    DisableKeyboardCues = 0x2,
    No50StylebitsInSetWindowLong = 0x4,
    DisableDrawPatternRect = 0x8,
    MSShellDialog = 0x10,
    NoDDETerminateDuringDestroy = 0x20,
    GiveupForeground = 0x40,
    AlwaysActiveMenus = 0x80,
    NoMouseHideInEdit = 0x100,
    NoGdiBatching = 0x200,
    FontSubstitution = 0x400,
    No50StylebitsInCreateWindow = 0x800,
    NoCustomPaperSizes = 0x1000,
    AllTheDdeHacks = 0x2000,
    UseDefaultCharset = 0x4000,
    NoCharDeadKey = 0x8000,
    NoTryExceptForWindowProc = 0x10000,
    NoInitInsertReplaceFlags = 0x20000,
    NoDdeSync = 0x40000,
    NoGhost = 0x80000,
    NoDdeAsyncReg = 0x100000,
    StrictLLHook = 0x200000,
    NoShadow = 0x400000,
    NoTimerCallbackProtection = 0x1000000,
    HighDpiAware = 0x2000000,
    OpenGLEmfAware = 0x4000000,
    EnableTransparantBltMirror = 0x8000000,
    NoPaddedBorder = 0x10000000,
    ForceLegacyResizeCM = 0x20000000,
    HardwareAudioMixer = 0x40000000,
    DisableSWCursorOnMoveSize = 0x80000000,
#if 0
    DisableWindowArrangement = 0x100000000,
    ReorderWaveForCommunications = 0x200000000,
    NoGdiHwAcceleration = 0x400000000,
#endif
} APPCOMPAT_USERFLAGS;

//
// PEB.AppCompatFlagsUser.HighPart
// Tag FLAG_MASK_USER
//
typedef enum _APPCOMPAT_USERFLAGS_HIGHPART
{
    DisableWindowArrangement = 0x1,
    ReorderWaveForCommunications = 0x2,
    NoGdiHwAcceleration = 0x4,
} APPCOMPAT_USERFLAGS_HIGHPART;
//===reactos/sdk/include/ndk/pstypes.h==

void set_dll_path()
{
    WCHAR mod_path[MAX_PATH];
    DWORD attr;
    GetModuleFileNameW(NULL, mod_path, _countof(mod_path));
    LPWSTR last = wcsrchr(mod_path, L'\\');
    last[0] = 0;
    LPCWSTR dir = L"\\dll";
    if (wcslen(mod_path) + wcslen(dir) + 1 < MAX_PATH)
    {
        memcpy(last, dir, (wcslen(dir) + 1) * sizeof(*dir));
        attr = GetFileAttributesW(mod_path);
        if (attr != INVALID_FILE_ATTRIBUTES && attr & FILE_ATTRIBUTE_DIRECTORY)
        {
            WINE_TRACE("%s\n", wine_dbgstr_wn(mod_path, -1));
            SetDllDirectoryW(mod_path);
            return;
        }
    }
    last[0] = 0;
    WINE_TRACE("%s\n", wine_dbgstr_wn(mod_path, -1));
    SetDllDirectoryW(mod_path);
}

static BOOL set_peb_compatible_flag()
{
    BOOL success = TRUE;
    TEB2 *teb = (TEB2*)NtCurrentTeb();
    APPCOMPAT_FLAGS flags1 = (APPCOMPAT_FLAGS)teb->Peb->AppCompatFlags.LowPart;
    APPCOMPAT_USERFLAGS flags2 = (APPCOMPAT_USERFLAGS)teb->Peb->AppCompatFlagsUser.LowPart;
    APPCOMPAT_USERFLAGS_HIGHPART flags3 = (APPCOMPAT_USERFLAGS_HIGHPART)teb->Peb->AppCompatFlagsUser.HighPart;
    APPCOMPAT_FLAGS f = NoPaddedBorder | NoGhost;
    HMODULE user32 = GetModuleHandleA("user32.dll");
    set_dll_path();
    /* is old windows? */
    if (GetProcAddress(GetModuleHandleA("kernel32"), "GetFileInformationByHandleEx") == NULL)
        return TRUE;
    if ((flags2 & f) != f && user32 != NULL)
    {
        /* Lazy loading currently only works with MSVC. */
#ifdef _MSC_VER
        WINE_ERR("user32.dll has already been loaded. (Anti-virus software may be the cause.)\n");
#else
        WINE_ERR("user32.dll has already been loaded.\n");
#endif
        WINE_ERR("Some compatibility flags can not be applied.\n");
        success = FALSE;
    }
    teb->Peb->AppCompatFlagsUser.LowPart |= f;
    //teb->Peb->AppCompatFlagsUser.LowPart = -1;
    //teb->Peb->AppCompatFlagsUser.HighPart = -1;
    //teb->Peb->AppCompatFlags.LowPart = -1;
    return success;
}

static BOOL fix_compatible(void)
{
    WCHAR image_path[MAX_PATH];
    LPWSTR arg = GetCommandLineW();
    DWORD pid = GetCurrentProcessId();
    LPWSTR compat_arg = L"--fix-compat-mode ";
    PROCESS_BASIC_INFORMATION pbi;
    PWSTR arg2;
    PROCESS_INFORMATION proc_inf;
    STARTUPINFOW start_inf = { sizeof(STARTUPINFOW) };
    GetModuleFileNameW(NULL, image_path, sizeof(image_path));
#ifdef SET_COMPAT_LAYER
    {
        HKEY hkey;
        LSTATUS stat = RegOpenKeyW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows NT\\CurrentVersion\\AppCompatFlags\\Layers", &hkey);
        if (stat)
            return FALSE;
        LPWSTR reg_value = L"VistaRTM";// L"~ Win7RTM";
        stat = RegSetValueExW(hkey, image_path, 0, REG_SZ, reg_value, strlenW(reg_value) * sizeof(WCHAR));
        if (stat)
            return FALSE;
        RegCloseKey(hkey);
    }
#endif
    arg2 = (PWSTR)malloc(sizeof(WCHAR) * (11 + strlenW(arg) + strlenW(compat_arg)));
    sprintfW(arg2, L"%s%d %s", compat_arg, pid, arg);
    if (!CreateProcessW(image_path, arg2, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, NULL, &start_inf, &proc_inf))
    {
        free(arg2);
        return FALSE;
    }
    free(arg2);
    WINE_ERR("child pid = %d\n", proc_inf.dwProcessId);
    if (NT_SUCCESS(NtQueryInformationProcess(proc_inf.hProcess, ProcessBasicInformation, &pbi, sizeof(pbi), NULL)))
    {
        ULARGE_INTEGER AppCompatFlagsUser;
        if (ReadProcessMemory(proc_inf.hProcess, (ULONG_PTR)pbi.PebBaseAddress + offsetof(PEB2, AppCompatFlagsUser), &AppCompatFlagsUser, sizeof(AppCompatFlagsUser), NULL))
        {
            AppCompatFlagsUser.LowPart |= NoPaddedBorder;
            WriteProcessMemory(proc_inf.hProcess, (ULONG_PTR)pbi.PebBaseAddress + offsetof(PEB2, AppCompatFlagsUser), &AppCompatFlagsUser, sizeof(AppCompatFlagsUser), NULL);
        }
    }
    ResumeThread(proc_inf.hThread);
    WaitForSingleObject(proc_inf.hProcess, INFINITE);
    CloseHandle(proc_inf.hProcess);
    CloseHandle(proc_inf.hThread);
    return TRUE;
}

static BOOL is_win32_exe(LPCSTR appname)
{
    HANDLE file = CreateFileA(appname, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    IMAGE_DOS_HEADER header;
    DWORD read = 0;
    ReadFile(file, &header, sizeof(header), &read, NULL);
    if (read == sizeof(header) && header.e_lfanew >= sizeof(header))
    {
        SetFilePointer(file, header.e_lfanew, 0, FILE_BEGIN);
        WORD magic;
        ReadFile(file, &magic, sizeof(WORD), &read, NULL);
        if (read == sizeof(WORD))
        {
            if (magic == IMAGE_NT_SIGNATURE)
            {
                CloseHandle(file);
                return TRUE;
            }
        }
    }
    CloseHandle(file);
    return FALSE;
}
BOOL WINAPI krnl386_init_config(int *argc_ptr, char ***argv_ptr, char *errbuf, DWORD errbuf_size);
DWORD WINAPI krnl386_get_config_dir_path(LPCSTR keyname, LPCSTR def, LPSTR ret, DWORD size);
INT WINAPI krnl386_get_iso_count(void);
BOOL WINAPI krnl386_get_iso_entry(INT index, LPSTR iso_path, DWORD iso_path_size, CHAR *drive_letter);
void WINAPI krnl386_register_exit_cleanup(void (WINAPI *fn)(void));
BOOL WINAPI krnl386_isofs_register(CHAR drive_letter, LPCSTR iso_path, LPSTR errbuf, DWORD errbuf_size);
BOOL WINAPI krnl386_isofs_is_drive(CHAR drive_letter);
BOOL WINAPI krnl386_isofs_exists(LPCSTR path);
BOOL WINAPI krnl386_isofs_find_first_exe(CHAR drive_letter, LPSTR exe_path, DWORD size);
INT WINAPI krnl386_get_window_mode(void);

static void exec16(LOADPARAMS16 params, LPCSTR appname, LPCSTR cmdline, BOOL exit)
{
    char *p;
    HINSTANCE16 instance;
    char shortpath[MAX_PATH];
    if (!krnl386_isofs_is_drive(appname[0]) && GetShortPathNameA(appname, shortpath, MAX_PATH) > 0)
        appname = shortpath;

    if (!krnl386_isofs_is_drive(appname[0]) && is_win32_exe(appname))
    {
        WINE_ERR("%s is a win32 executable file!\n", appname);
    }
    if ((instance = LoadModule16(appname, &params)) < 32)
    {
        if (instance == 11)
        {
            __wine_load_dos_exe(appname, cmdline + 1);
            /* if we get back here it failed */
            instance = GetLastError();
        }

        WINE_MESSAGE("winevdm: can't exec '%s': ", appname);
        switch (instance)
        {
        case  2: WINE_MESSAGE("file not found\n"); break;
        case 11: WINE_MESSAGE("invalid program file\n"); break;
        default: WINE_MESSAGE("error=%d\n", instance); break;
        }
        if (exit)
            ExitProcess(instance);
    }

}

#include <pshpack1.h>
#define SHARED_WOW_CURDIR_SUPPORTED 1
typedef struct {
    WORD header;
    WORD showCmd;
    CHAR appname[MAX_PATH];
    CHAR cmdline[MAX_PATH];
    CHAR curdir[MAX_PATH];
    /* environment variables... */
} shared_wow_exec;
#include <poppack.h>

typedef struct {
    char drive_letter;
    char target_device[MAX_PATH];
} OTVDM_DOS_ALIAS;

static HANDLE mounted_iso_handles[OTVDM_MAX_ISOS];
static char mounted_iso_roots[OTVDM_MAX_ISOS][4];
static int mounted_iso_count = 0;
static OTVDM_DOS_ALIAS mounted_iso_aliases[OTVDM_MAX_ISOS];
static int mounted_iso_alias_count = 0;

static void WINAPI cleanup_iso_aliases(void)
{
    for (int i = 0; i < mounted_iso_alias_count; i++)
    {
        char dos_dev[3] = { mounted_iso_aliases[i].drive_letter, ':', '\0' };
        DefineDosDeviceA(DDD_RAW_TARGET_PATH | DDD_REMOVE_DEFINITION | DDD_EXACT_MATCH_ON_REMOVE,
            dos_dev, mounted_iso_aliases[i].target_device);
    }
    mounted_iso_alias_count = 0;
}

static void format_win32_error(DWORD err, char *buf, DWORD buf_size)
{
    DWORD len = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        NULL, err, 0, buf, buf_size, NULL);
    while (len > 0 && (buf[len - 1] == '\r' || buf[len - 1] == '\n' || buf[len - 1] == ' '))
        buf[--len] = '\0';
    if (len == 0)
        snprintf(buf, buf_size, "Win32 error %lu", (unsigned long)err);
}

static BOOL find_drive_for_cdrom_path(LPCWSTR phys_path, char *drive_out)
{
    int target_num = -1;
    const wchar_t *p = wcsstr(phys_path, L"CDROM");
    if (!p)
        p = wcsstr(phys_path, L"cdrom");
    if (p)
        target_num = _wtoi(p + 5);
    if (target_num < 0)
        return FALSE;

    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; i++)
    {
        if (!(mask & (1u << i)))
            continue;
        char root[4] = { (char)('A' + i), ':', '\\', '\0' };
        if (GetDriveTypeA(root) != DRIVE_CDROM)
            continue;
        char dev_path[8];
        snprintf(dev_path, sizeof(dev_path), "\\\\.\\%c:", 'A' + i);
        HANDLE hDev = CreateFileA(dev_path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
            NULL, OPEN_EXISTING, 0, NULL);
        if (hDev == INVALID_HANDLE_VALUE)
            continue;
        STORAGE_DEVICE_NUMBER sdn;
        DWORD bytes = 0;
        BOOL ok = DeviceIoControl(hDev, IOCTL_STORAGE_GET_DEVICE_NUMBER,
            NULL, 0, &sdn, sizeof(sdn), &bytes, NULL);
        CloseHandle(hDev);
        if (ok && sdn.DeviceType == FILE_DEVICE_CD_ROM && (int)sdn.DeviceNumber == target_num)
        {
            *drive_out = (char)('A' + i);
            return TRUE;
        }
    }
    return FALSE;
}

static BOOL create_dos_drive_alias(char from_drive, char to_drive, BOOL register_cleanup, char *errbuf, DWORD errbuf_size)
{
    char from_dev[3] = { from_drive, ':', '\0' };
    char to_dev[3] = { to_drive, ':', '\0' };
    char target[MAX_PATH] = "";

    if (!QueryDosDeviceA(from_dev, target, sizeof(target)) || !target[0])
    {
        char sys_err[256];
        format_win32_error(GetLastError(), sys_err, sizeof(sys_err));
        snprintf(errbuf, errbuf_size, "Failed to query DOS device for drive %c: (%s).", from_drive, sys_err);
        return FALSE;
    }
    if (!DefineDosDeviceA(DDD_RAW_TARGET_PATH, to_dev, target))
    {
        char sys_err[256];
        format_win32_error(GetLastError(), sys_err, sizeof(sys_err));
        snprintf(errbuf, errbuf_size, "Failed to create drive alias %c: -> %c: (%s).", to_drive, from_drive, sys_err);
        return FALSE;
    }
    if (register_cleanup && mounted_iso_alias_count < OTVDM_MAX_ISOS)
    {
        mounted_iso_aliases[mounted_iso_alias_count].drive_letter = to_drive;
        snprintf(mounted_iso_aliases[mounted_iso_alias_count].target_device, MAX_PATH, "%s", target);
        mounted_iso_alias_count++;
    }
    return TRUE;
}

static BOOL reassign_drive_letter(char from_drive, char to_drive, BOOL cleanup_on_exit, BOOL *used_alias_out, char *errbuf, DWORD errbuf_size)
{
    char from_root[4] = { from_drive, ':', '\\', '\0' };
    char to_root[4] = { to_drive, ':', '\\', '\0' };
    char vol_guid[MAX_PATH] = "";
    DWORD err;

    *used_alias_out = FALSE;
    if (!GetVolumeNameForVolumeMountPointA(from_root, vol_guid, sizeof(vol_guid)))
    {
        char sys_err[256];
        format_win32_error(GetLastError(), sys_err, sizeof(sys_err));
        snprintf(errbuf, errbuf_size, "Failed to query volume for drive %c: (%s).", from_drive, sys_err);
        return FALSE;
    }
    if (!DeleteVolumeMountPointA(from_root))
    {
        err = GetLastError();
        if (err == ERROR_ACCESS_DENIED && create_dos_drive_alias(from_drive, to_drive, cleanup_on_exit, errbuf, errbuf_size))
        {
            *used_alias_out = TRUE;
            return TRUE;
        }
        char sys_err[256];
        format_win32_error(err, sys_err, sizeof(sys_err));
        snprintf(errbuf, errbuf_size,
            "Cannot remove temporary drive letter %c: to reassign to %c: (%s).",
            from_drive, to_drive, sys_err);
        return FALSE;
    }
    if (!SetVolumeMountPointA(to_root, vol_guid))
    {
        err = GetLastError();
        SetVolumeMountPointA(from_root, vol_guid);
        if (err == ERROR_ACCESS_DENIED && create_dos_drive_alias(from_drive, to_drive, cleanup_on_exit, errbuf, errbuf_size))
        {
            *used_alias_out = TRUE;
            return TRUE;
        }
        char sys_err[256];
        format_win32_error(err, sys_err, sizeof(sys_err));
        snprintf(errbuf, errbuf_size,
            "Failed to assign drive letter %c: to mounted ISO (%s).",
            to_drive, sys_err);
        return FALSE;
    }
    return TRUE;
}

typedef DWORD (WINAPI *PFN_OpenVirtualDisk)(PVIRTUAL_STORAGE_TYPE, PCWSTR, VIRTUAL_DISK_ACCESS_MASK, OPEN_VIRTUAL_DISK_FLAG, POPEN_VIRTUAL_DISK_PARAMETERS, PHANDLE);
typedef DWORD (WINAPI *PFN_AttachVirtualDisk)(HANDLE, PSECURITY_DESCRIPTOR, ATTACH_VIRTUAL_DISK_FLAG, ULONG, PATTACH_VIRTUAL_DISK_PARAMETERS, LPOVERLAPPED);
typedef DWORD (WINAPI *PFN_DetachVirtualDisk)(HANDLE, DETACH_VIRTUAL_DISK_FLAG, ULONG);
typedef DWORD (WINAPI *PFN_GetVirtualDiskPhysicalPath)(HANDLE, PULONG, PWSTR);

static char pick_free_drive_letter(DWORD taken_mask)
{
    for (int i = 3; i < 26; i++) /* D..Z */
    {
        if (!(taken_mask & (1u << i)))
            return (char)('A' + i);
    }
    return '\0';
}

static BOOL fallback_usermode_iso(const char *iso_path, char req_drive, DWORD *taken_mask, char root_out[4], char *errbuf, DWORD errbuf_size)
{
    char target_drive = req_drive ? req_drive : pick_free_drive_letter(*taken_mask);
    if (!target_drive)
    {
        snprintf(errbuf, errbuf_size, "Cannot mount ISO '%s': no free drive letters available.", iso_path);
        return FALSE;
    }
    if (!krnl386_isofs_register(target_drive, iso_path, errbuf, errbuf_size))
        return FALSE;
    *taken_mask |= (1u << (target_drive - 'A'));
    snprintf(root_out, 4, "%c:\\", target_drive);
    return TRUE;
}

static BOOL mount_one_iso(
    const char *iso_path, char req_drive, BOOL unmount_iso, DWORD *taken_mask,
    PFN_OpenVirtualDisk pOpenVirtualDisk, PFN_AttachVirtualDisk pAttachVirtualDisk,
    PFN_DetachVirtualDisk pDetachVirtualDisk, PFN_GetVirtualDiskPhysicalPath pGetVirtualDiskPhysicalPath,
    HANDLE *handle_out, char root_out[4], char *errbuf, DWORD errbuf_size)
{
    static const GUID vendor_ms = { 0xEC984AEC, 0xA0F9, 0x47E9, { 0x90, 0x1F, 0x71, 0x41, 0x5A, 0x66, 0x34, 0x5B } };
    WCHAR iso_path_w[MAX_PATH];
    VIRTUAL_STORAGE_TYPE storage_type;
    HANDLE hVhd = INVALID_HANDLE_VALUE;
    WCHAR phys_path[MAX_PATH];
    ULONG phys_size = sizeof(phys_path);
    char assigned_drive = '\0';
    BOOL used_alias = FALSE;
    DWORD status;

    *handle_out = INVALID_HANDLE_VALUE;
    root_out[0] = '\0';

    if (!MultiByteToWideChar(CP_ACP, 0, iso_path, -1, iso_path_w, MAX_PATH))
    {
        snprintf(errbuf, errbuf_size, "Invalid ISO path '%s'.", iso_path);
        return FALSE;
    }

    memset(&storage_type, 0, sizeof(storage_type));
    storage_type.DeviceId = VIRTUAL_STORAGE_TYPE_DEVICE_ISO;
    storage_type.VendorId = vendor_ms;

    status = pOpenVirtualDisk(&storage_type, iso_path_w,
        VIRTUAL_DISK_ACCESS_ATTACH_RO | VIRTUAL_DISK_ACCESS_GET_INFO | VIRTUAL_DISK_ACCESS_DETACH,
        OPEN_VIRTUAL_DISK_FLAG_NONE, NULL, &hVhd);
    if (status != ERROR_SUCCESS)
    {
        char sys_err[256];
        format_win32_error(status, sys_err, sizeof(sys_err));
        snprintf(errbuf, errbuf_size, "Failed to open ISO '%s' (%s).", iso_path, sys_err);
        return FALSE;
    }

    /* Check if this exact ISO is already mounted */
    phys_size = sizeof(phys_path);
    if (pGetVirtualDiskPhysicalPath(hVhd, &phys_size, phys_path) == ERROR_SUCCESS &&
        find_drive_for_cdrom_path(phys_path, &assigned_drive))
    {
        if (req_drive && assigned_drive != req_drive)
        {
            if (*taken_mask & (1u << (req_drive - 'A')))
            {
                CloseHandle(hVhd);
                snprintf(errbuf, errbuf_size,
                    "Cannot mount ISO '%s' on drive %c:: drive letter %c: is already in use (ISO is currently mounted on %c:).",
                    iso_path, req_drive, req_drive, assigned_drive);
                return FALSE;
            }
            if (!reassign_drive_letter(assigned_drive, req_drive, unmount_iso, &used_alias, errbuf, errbuf_size))
            {
                CloseHandle(hVhd);
                return FALSE;
            }
            if (used_alias)
                *taken_mask |= (1u << (assigned_drive - 'A'));
            else
                *taken_mask &= ~(1u << (assigned_drive - 'A'));
            assigned_drive = req_drive;
        }
        *taken_mask |= (1u << (assigned_drive - 'A'));
        CloseHandle(hVhd);
        snprintf(root_out, 4, "%c:\\", assigned_drive);
        return TRUE;
    }

    if (req_drive && (*taken_mask & (1u << (req_drive - 'A'))))
    {
        CloseHandle(hVhd);
        snprintf(errbuf, errbuf_size,
            "Cannot mount ISO '%s' on drive %c:: drive letter %c: is already in use.",
            iso_path, req_drive, req_drive);
        return FALSE;
    }

    ATTACH_VIRTUAL_DISK_FLAG attach_flags = ATTACH_VIRTUAL_DISK_FLAG_READ_ONLY;
    if (!unmount_iso)
        attach_flags |= ATTACH_VIRTUAL_DISK_FLAG_PERMANENT_LIFETIME;

    status = pAttachVirtualDisk(hVhd, NULL, attach_flags, 0, NULL, NULL);
    if (status != ERROR_SUCCESS)
    {
        CloseHandle(hVhd);
        if (fallback_usermode_iso(iso_path, req_drive, taken_mask, root_out, errbuf, errbuf_size))
            return TRUE;
        char sys_err[256];
        format_win32_error(status, sys_err, sizeof(sys_err));
        snprintf(errbuf, errbuf_size, "Failed to mount ISO '%s' (%s).", iso_path, sys_err);
        return FALSE;
    }

    for (int attempt = 0; attempt < 50; attempt++)
    {
        phys_size = sizeof(phys_path);
        if (pGetVirtualDiskPhysicalPath(hVhd, &phys_size, phys_path) == ERROR_SUCCESS &&
            find_drive_for_cdrom_path(phys_path, &assigned_drive))
            break;
        Sleep(100);
    }

    if (!assigned_drive)
    {
        pDetachVirtualDisk(hVhd, DETACH_VIRTUAL_DISK_FLAG_NONE, 0);
        CloseHandle(hVhd);
        if (fallback_usermode_iso(iso_path, req_drive, taken_mask, root_out, errbuf, errbuf_size))
            return TRUE;
        snprintf(errbuf, errbuf_size,
            "Mounted ISO '%s', but timed out waiting for Windows to assign a CD-ROM drive letter.",
            iso_path);
        return FALSE;
    }

    /* Verify Windows' CDFS can actually read this ISO; if not (e.g. BlockSize != 2048), fall back to user-mode ISO-9660 */
    {
        char probe_root[4] = { assigned_drive, ':', '\\', '\0' };
        BOOL vol_ok = FALSE;
        for (int probe_try = 0; probe_try < 10; probe_try++)
        {
            if (GetVolumeInformationA(probe_root, NULL, 0, NULL, NULL, NULL, NULL, 0))
            {
                vol_ok = TRUE;
                break;
            }
            if (GetLastError() != ERROR_NOT_READY)
                break;
            Sleep(100);
        }
        if (!vol_ok)
        {
            pDetachVirtualDisk(hVhd, DETACH_VIRTUAL_DISK_FLAG_NONE, 0);
            CloseHandle(hVhd);
            *taken_mask &= ~(1u << (assigned_drive - 'A'));
            return fallback_usermode_iso(iso_path, req_drive, taken_mask, root_out, errbuf, errbuf_size);
        }
    }

    *taken_mask |= (1u << (assigned_drive - 'A'));

    if (req_drive && assigned_drive != req_drive)
    {
        if (!reassign_drive_letter(assigned_drive, req_drive, unmount_iso, &used_alias, errbuf, errbuf_size))
        {
            pDetachVirtualDisk(hVhd, DETACH_VIRTUAL_DISK_FLAG_NONE, 0);
            CloseHandle(hVhd);
            *taken_mask &= ~(1u << (assigned_drive - 'A'));
            return FALSE;
        }
        if (used_alias)
            *taken_mask |= (1u << (assigned_drive - 'A'));
        else
            *taken_mask &= ~(1u << (assigned_drive - 'A'));
        assigned_drive = req_drive;
        *taken_mask |= (1u << (assigned_drive - 'A'));
    }

    if (unmount_iso)
        *handle_out = hVhd;
    else
        CloseHandle(hVhd);

    snprintf(root_out, 4, "%c:\\", assigned_drive);
    return TRUE;
}

static BOOL mount_configured_iso(char *errbuf, DWORD errbuf_size)
{
    int count = krnl386_get_iso_count();
    HMODULE hVirtDisk;
    PFN_OpenVirtualDisk pOpenVirtualDisk;
    PFN_AttachVirtualDisk pAttachVirtualDisk;
    PFN_DetachVirtualDisk pDetachVirtualDisk;
    PFN_GetVirtualDiskPhysicalPath pGetVirtualDiskPhysicalPath;
    BOOL unmount_iso;
    DWORD taken_mask;

    mounted_iso_count = 0;
    mounted_iso_alias_count = 0;
    if (count <= 0)
        return TRUE;

    hVirtDisk = LoadLibraryA("virtdisk.dll");
    if (!hVirtDisk)
    {
        snprintf(errbuf, errbuf_size, "Cannot mount ISO: virtdisk.dll is not available on this system.");
        return FALSE;
    }
    pOpenVirtualDisk = (PFN_OpenVirtualDisk)GetProcAddress(hVirtDisk, "OpenVirtualDisk");
    pAttachVirtualDisk = (PFN_AttachVirtualDisk)GetProcAddress(hVirtDisk, "AttachVirtualDisk");
    pDetachVirtualDisk = (PFN_DetachVirtualDisk)GetProcAddress(hVirtDisk, "DetachVirtualDisk");
    pGetVirtualDiskPhysicalPath = (PFN_GetVirtualDiskPhysicalPath)GetProcAddress(hVirtDisk, "GetVirtualDiskPhysicalPath");
    if (!pOpenVirtualDisk || !pAttachVirtualDisk || !pDetachVirtualDisk || !pGetVirtualDiskPhysicalPath)
    {
        snprintf(errbuf, errbuf_size, "Cannot mount ISO: required virtdisk.dll exports were not found.");
        return FALSE;
    }

    unmount_iso = krnl386_get_config_int(OTVDM_CFG_SECTION, OTVDM_OPT_UNMOUNT_ISO, TRUE);
    taken_mask = GetLogicalDrives();
    for (int i = 0; i < count; i++)
    {
        char iso_path[MAX_PATH];
        char req_drive = '\0';
        HANDLE hVhd = INVALID_HANDLE_VALUE;
        char root[4] = "";

        if (!krnl386_get_iso_entry(i, iso_path, sizeof(iso_path), &req_drive))
            continue;

        if (!mount_one_iso(iso_path, req_drive, unmount_iso, &taken_mask,
                pOpenVirtualDisk, pAttachVirtualDisk, pDetachVirtualDisk, pGetVirtualDiskPhysicalPath,
                &hVhd, root, errbuf, errbuf_size))
        {
            cleanup_iso_aliases();
            for (int j = 0; j < mounted_iso_count; j++)
            {
                if (mounted_iso_handles[j] != INVALID_HANDLE_VALUE)
                {
                    pDetachVirtualDisk(mounted_iso_handles[j], DETACH_VIRTUAL_DISK_FLAG_NONE, 0);
                    CloseHandle(mounted_iso_handles[j]);
                    mounted_iso_handles[j] = INVALID_HANDLE_VALUE;
                }
            }
            mounted_iso_count = 0;
            return FALSE;
        }
        mounted_iso_handles[mounted_iso_count] = hVhd;
        snprintf(mounted_iso_roots[mounted_iso_count], 4, "%s", root);
        mounted_iso_count++;
    }

    if (mounted_iso_alias_count > 0)
        krnl386_register_exit_cleanup(cleanup_iso_aliases);

    return TRUE;
}
static WORD get_configured_show_cmd(WORD host_cmd)
{
    INT mode = krnl386_get_window_mode();
    if (mode == -1)
        return host_cmd;
    if (mode == -3)
        return SW_SHOWNORMAL;
    return (WORD)mode;
}

DWORD exec16_thread(LPVOID args)
{
    shared_wow_exec exec_data = *(shared_wow_exec*)args;
    HeapFree(GetProcessHeap(), 0, args);
    LOADPARAMS16 params;
    WORD showCmd[2];
    params.hEnvironment = 0;
    params.reserved = 0;
    if (exec_data.header == SHARED_WOW_CURDIR_SUPPORTED)
    {
        params.hEnvironment = 0x0bef;
        params.reserved = &exec_data.curdir;
    }
    showCmd[0] = 2;
    showCmd[1] = get_configured_show_cmd(SW_SHOW);

    params.cmdLine = MapLS(exec_data.cmdline);
    params.showCmd = MapLS(showCmd);
    exec16(params, exec_data.appname, exec_data.cmdline, FALSE);
    return 0;
}

/* Returns TRUE if the pipe is pending. */
static BOOL connect_new_client(HANDLE handle, LPOVERLAPPED lpov)
{
    DWORD err;
    if (ConnectNamedPipe(handle, lpov))
    {
        return FALSE;
    }
    err = GetLastError();
    if (err == ERROR_IO_PENDING)
    {
        return TRUE;
    }
    if (err == ERROR_PIPE_CONNECTED)
    {
        SetEvent(lpov->hEvent);
    }
    return FALSE;
}

/* \\.\pipe\otvdmpipe */
HANDLE run_shared_wow_server()
{
    OVERLAPPED overlapped = { 0 };
    BOOL pending;
    HANDLE server = CreateNamedPipeA("\\\\.\\pipe\\otvdmpipe", PIPE_ACCESS_INBOUND | PIPE_ACCESS_OUTBOUND | FILE_FLAG_OVERLAPPED, PIPE_TYPE_BYTE | PIPE_WAIT, 10, 0, 0, 1000, NULL);
    HANDLE event = CreateEventA(NULL, TRUE, TRUE, NULL);
    overlapped.hEvent = event;
    pending = connect_new_client(server, &overlapped);
    while (TRUE)
    {
        HANDLE handles[1] = { overlapped.hEvent };
        MSG msg;
        DWORD ret = MsgWaitForMultipleObjects(1, handles, FALSE, INFINITE, QS_ALLINPUT);

        if (ret == WAIT_OBJECT_0 + 1 && PeekMessageA(&msg, NULL, 0, 0, TRUE))
        {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        else if (pending)
        {
            DWORD read;
            shared_wow_exec exec_data = { 0 };
            BOOL r = ReadFile(server, &exec_data, sizeof(exec_data), &read, NULL);
            DisconnectNamedPipe(server);
            if (r)
            {
                WINE_TRACE("%s %s\n", exec_data.appname, exec_data.cmdline);
                LPVOID data = HeapAlloc(GetProcessHeap(), 0, sizeof(exec_data));
                memcpy(data, &exec_data, sizeof(exec_data));
                /* LoadModule16 blocks thread */
                HANDLE hThread = CreateThread(NULL, 0, (LPTHREAD_START_ROUTINE)exec16_thread, data, 0, NULL);
                CloseHandle(hThread);
            }
            pending = connect_new_client(server, &overlapped);
        }
    }
}

BOOL run_shared_wow(LPCSTR appname, WORD showCmd, LPCSTR cmdline)
{
    ULONG pid;
    HANDLE client = CreateFileA("\\\\.\\pipe\\otvdmpipe", GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    BOOL (WINAPI *pGetNamedPipeServerProcessId)(HANDLE, PULONG) = (BOOL(WINAPI *)(HANDLE, PULONG))GetProcAddress(GetModuleHandleA("kernel32"), "GetNamedPipeServerProcessId");
    if (client == INVALID_HANDLE_VALUE)
    {
        return FALSE;
    }
    if (pGetNamedPipeServerProcessId && pGetNamedPipeServerProcessId(client, &pid))
    {
        AllowSetForegroundWindow(pid);
    }
    shared_wow_exec exec_data = { 0 };
    exec_data.header = SHARED_WOW_CURDIR_SUPPORTED;
    exec_data.showCmd = showCmd;
    lstrcpynA(exec_data.cmdline, cmdline, MAX_PATH);
    lstrcpynA(exec_data.appname, appname, MAX_PATH);
    GetCurrentDirectoryA(MAX_PATH, exec_data.curdir);
    WriteFile(client, &exec_data, sizeof(exec_data), NULL, NULL);
    CloseHandle(client);
    return TRUE;

}

/***********************************************************************
 *           main
 */
#ifdef _CONSOLE
int main( int argc, char *argv[] )
#else
int entry_point( int argc, char *argv[] )
#endif
{
    DWORD count;
    LOADPARAMS16 params;
    WORD showCmd[2];
    char buffer[MAX_PATH];
    STARTUPINFOA info;
    char *cmdline, *appname, **first_arg;
    DWORD pid;
    const char *cmdline1 = strstr(argv[0], "  --ntvdm64:");
    char **argv_copy = HeapAlloc(GetProcessHeap(), 0, sizeof(*argv) * (argc + 1));
    BOOL compat_success = set_peb_compatible_flag();
    BOOL use_shared_wow_server;
#ifdef __CI_VERSION
#define STR(x) #x
#define STRSTR(x) STR(x)
    fprintf(stderr, "version: %s\n", STRSTR(__CI_VERSION));
#undef STR
#undef STRSTR
#endif
    memcpy(argv_copy, argv, argc * sizeof(*argv));
    argv = argv_copy;
    /*
    NtVdm64 command line handling is buggy.
    Can not be handled if the extension is omitted
    CommandLine = "%c"

    >A.EXE
    GetCommandLineA()="A.EXE "
    >"A.EXE"
    GetCommandLineA()="\"A.EXE\" "
    >A.EXE a b c d
    GetCommandLineA()="A.EXE a b c d"

    >A
    GetCommandLineA()="A "
    >"A"
    GetCommandLineA()="\"A \""
                          ^????????????
    >A a b c d
    GetCommandLineA()="A a b c d"
    >"A" a b c d
    GetCommandLineA()="\"A \"  a b c d"


    CommandLine = "aaaa%cbbbb"

    >A.EXE
    GetCommandLineA()="A.EXE aaaabbbb"
    >A.EXE 1 2 3 4
    GetCommandLineA()="A.EXE aaaa1 2 3 4bbbb"
    >"A.EXE"
    GetCommandLineA()="\"A\" aaaabbbb"
    >"A.EXE" 1 2 3 4
    GetCommandLineA()="\"A.EXE\" aaaa1 2 3 4bbbb"

    >A
    GetCommandLineA()="A aaaabbbb"
    >A 1 2 3 4
    GetCommandLineA()="A aaaa1 2 3 4bbbb"
    >"A"
    GetCommandLineA()="\"A aaaa\"bbbb"
    >"A" 1 2 3 4
    GetCommandLineA()="\"A aaaa\"  1 2 3 4bbbb~"
    Workaround
    " --ntvdm64: "%m" --ntvdm64-args: %c"

    if argv[0] contains " --ntvdm64:"
       "\"A  --ntvdm64: \"full-dos-path\A.EXE\" --ntvdm64-args \"  1 2 3 4"
    =>"\"A\"            \"full-dos-path\A.EXE\" --ntvdm64-args    1 2 3 4"
    */
    BOOL compat_mode_child = FALSE;
    DWORD parent_pid = 0;
    char conf_err[512] = "";

    if (!strcmp(argv[0], "--fix-compat-mode"))
    {
        parent_pid = atoi(argv[1]);
        argv += 2;
        argc -= 2;
        compat_success = TRUE;
        compat_mode_child = TRUE;
    }

    if (cmdline1)
    {
        LPWSTR raw = GetCommandLineW();
        if (raw[0] == L'"')
        {
            LPWSTR new_cmdline = HeapAlloc(GetProcessHeap(), 0, (wcslen(raw) + 1) * sizeof(WCHAR));
            memcpy(new_cmdline, raw, (wcslen(raw) + 1) * sizeof(WCHAR));
            LPWSTR magic = wcsstr(new_cmdline, L"  --ntvdm64:");
            if (magic)
            {
                magic[0] = L'\"';
            }
            LPWSTR magic2 = wcsstr(new_cmdline, L"--ntvdm64-args: \"");
            if (magic2)
            {
                *wcschr(magic2, L'\"') = L' ';
            }
            LPWSTR *argvw = CommandLineToArgvW(new_cmdline, &argc);
            HeapFree(GetProcessHeap(), 0, argv_copy);
            argv_copy = HeapAlloc(GetProcessHeap(), 0, sizeof(*argv) * (argc + 1));
            for (int i = 0; i < argc; i++)
            {
                int length = WideCharToMultiByte(CP_ACP, 0, argvw[i], -1, NULL, 0, NULL, NULL);
                LPSTR arg = HeapAlloc(GetProcessHeap(), NULL, (length + 1) * sizeof(CHAR));
                WideCharToMultiByte(CP_ACP, 0, argvw[i], -1, arg, length, NULL, NULL);
                arg[length] = '\0';
                argv_copy[i] = arg;
            }
            LocalFree(argvw);
            argv = argv_copy;
        }
    }
    if (argc > 1 && !strcmp(argv[1], "--ntvdm64:"))
    {
        //remove argv[1]
        for (int i = 1; i < argc - 1; i++)
        {
            argv[i] = argv[i + 1];
        }
        argc--;
    }
    if (argc > 2 && !strcmp(argv[2], "--ntvdm64-args:"))
    {
        //remove argv[2]
        for (int i = 2; i < argc - 1; i++)
        {
            argv[i] = argv[i + 1];
        }
        argc--;
    }
    /* argv must be null-terminated */
    argv[argc] = NULL;

    if (!krnl386_init_config(&argc, &argv, conf_err, sizeof(conf_err)))
    {
        fprintf(stderr, "otvdm: %s\n", conf_err);
#ifndef _CONSOLE
        MessageBoxA(NULL, conf_err, "OTVDM Configuration Error", MB_OK | MB_ICONERROR);
#endif
        return 1;
    }

    {
        char debug_log_path[MAX_PATH] = "";
        if (krnl386_get_config_dir_path(OTVDM_OPT_WINE_DEBUG_LOG, "", debug_log_path, sizeof(debug_log_path)) > 0)
        {
            FILE *fp = freopen(debug_log_path, compat_mode_child ? "a" : "w", stderr);
            if (!fp)
            {
                snprintf(conf_err, sizeof(conf_err), "Failed to open WINEDEBUG_LOG file '%s'.", debug_log_path);
#ifndef _CONSOLE
                MessageBoxA(NULL, conf_err, "OTVDM Configuration Error", MB_OK | MB_ICONERROR);
#endif
                return 1;
            }
            setvbuf(stderr, NULL, _IONBF, 0);
            SetStdHandle(STD_ERROR_HANDLE, (HANDLE)_get_osfhandle(_fileno(stderr)));
        }
    }

    if (compat_mode_child)
    {
        WINE_ERR("parent pid = %d\n", parent_pid);
    }
    //compatible mode
    else if ((!compat_success

#ifdef FIX_COMPAT_MODE
            || 1
#endif
            )
#ifdef SET_COMPAT_LAYER
        && getenv("__COMPAT_LAYER") == NULL
#endif
        )
    {
#ifdef SET_COMPAT_LAYER
        WINE_ERR("Set compatible mode to VistaRTM\n");
#else
        WINE_ERR("Spawn a child process to apply compatible flags.\n");
#endif
        if (fix_compatible())
        {
            return 0;
        }
        else
        {
            WINE_ERR("failed");
        }
    }


    if (!mount_configured_iso(conf_err, sizeof(conf_err)))
    {
        fprintf(stderr, "otvdm: %s\n", conf_err);
#ifndef _CONSOLE
        MessageBoxA(NULL, conf_err, "OTVDM ISO Mount Error", MB_OK | MB_ICONERROR);
#endif
        return 1;
    }

#ifndef _CONSOLE
    static char picked_file[MAX_PATH] = { 0 };
    if (!argv[1])
    {
        if (mounted_iso_count > 0 && krnl386_isofs_is_drive(mounted_iso_roots[0][0]))
        {
            if (!krnl386_isofs_find_first_exe(mounted_iso_roots[0][0], picked_file, sizeof(picked_file)))
            {
                MessageBoxA(NULL,
                    "The ISO was mounted in user-mode (incompatible with Windows CDFS), and no AUTORUN.INF or SETUP.EXE/INSTALL.EXE was found.\n\nPass the 16-bit executable path on the command line (e.g. J:\\SETUP.EXE).",
                    "OTVDM ISO", MB_OK | MB_ICONINFORMATION);
                return 1;
            }
        }
        else
        {
            OPENFILENAMEA ofn = { 0 };
            ofn.lpstrFilter = "Executables (*.EXE;*.COM)\0*.EXE;*.COM\0All Files (*.*)\0*.*\0";
            ofn.nFilterIndex = 1;
            ofn.lStructSize = sizeof(ofn);
            ofn.lpstrFile = picked_file;
            ofn.nMaxFile = sizeof(picked_file);
            ofn.Flags = OFN_FILEMUSTEXIST;
            ofn.lpstrDefExt = "EXE";
            ofn.lpstrInitialDir = (mounted_iso_count > 0) ? mounted_iso_roots[0] : NULL;
            ofn.lpstrTitle = "";
            if (!GetOpenFileNameA(&ofn))
                return 1;
        }
        argv_copy = HeapAlloc(GetProcessHeap(), 0, sizeof(*argv) * 3);
        argv_copy[0] = argv[0];
        argv_copy[1] = picked_file;
        argv_copy[2] = NULL;
        argv = argv_copy;
        argc = 2;
        if (!krnl386_isofs_is_drive(argv[1][0]) && is_win32_exe(argv[1]))
        {
            char buf[1000];
            snprintf(buf, sizeof(buf), "\"%s\" is a win32 executable file!\n", argv[1]);
            WINE_ERR("%s is a win32 executable file!\n", argv[1]);
            MessageBoxA(NULL, buf, NULL, MB_OK | MB_ICONWARNING);
        }
    }
#else
    if (!argv[1]) usage();
#endif

    if (!strcmp( argv[1], "--app-name" ))
    {
        if (!(appname = argv[2])) usage();
        first_arg = argv + 3;
    }
    else
    {
        BOOL found = FALSE;
        if (isalpha((unsigned char)argv[1][0]) && argv[1][1] == ':' && krnl386_isofs_is_drive(argv[1][0]))
        {
            if (krnl386_isofs_exists(argv[1]))
            {
                snprintf(buffer, sizeof(buffer), "%s", argv[1]);
                found = TRUE;
            }
        }
        if (!found)
        {
            found = SearchPathA( ".", argv[1], ".exe", sizeof(buffer), buffer, NULL ) ||
                    SearchPathA( ".", argv[1], ".com", sizeof(buffer), buffer, NULL );
        }
        for (int idx = 0; !found && idx < mounted_iso_count; idx++)
        {
            if (krnl386_isofs_is_drive(mounted_iso_roots[idx][0]))
            {
                char cand[MAX_PATH];
                snprintf(cand, sizeof(cand), "%s%s", mounted_iso_roots[idx], argv[1]);
                if (krnl386_isofs_exists(cand))
                {
                    snprintf(buffer, sizeof(buffer), "%s", cand);
                    found = TRUE;
                }
            }
            else
            {
                found = SearchPathA( mounted_iso_roots[idx], argv[1], ".exe", sizeof(buffer), buffer, NULL ) ||
                        SearchPathA( mounted_iso_roots[idx], argv[1], ".com", sizeof(buffer), buffer, NULL );
            }
        }
        if (!found &&
            !SearchPathA( NULL, argv[1], ".exe", sizeof(buffer), buffer, NULL ) &&
            !SearchPathA( NULL, argv[1], ".com", sizeof(buffer), buffer, NULL ))
        {
            WINE_MESSAGE( "winevdm: unable to exec '%s': file not found\n", argv[1] );
            ExitProcess(1);
        }
        appname = buffer;
        first_arg = argv + 1;
    }

    if (*first_arg) first_arg++;  /* skip program name */
    cmdline = build_command_line( first_arg );

    if (WINE_TRACE_ON(winevdm))
    {
        int i;
        WINE_TRACE( "GetCommandLine = '%s'\n", GetCommandLineA() );
        WINE_TRACE( "appname = '%s'\n", appname );
        WINE_TRACE( "cmdline = '%.*s'\n", cmdline[0], cmdline+1 );
        for (i = 0; argv[i]; i++) WINE_TRACE( "argv[%d]: '%s'\n", i, argv[i] );
    }

    GetStartupInfoA( &info );
    showCmd[0] = 2;
    showCmd[1] = get_configured_show_cmd((info.dwFlags & STARTF_USESHOWWINDOW) ? info.wShowWindow : SW_SHOWNORMAL);

    params.hEnvironment = 0;

    use_shared_wow_server = !krnl386_get_config_int(OTVDM_CFG_SECTION, OTVDM_OPT_SEPARATE_WOW_VDM, TRUE);
    if (use_shared_wow_server && run_shared_wow(appname, showCmd[1], cmdline))
    {
        return 0;
    }

    params.cmdLine = MapLS( cmdline );
    params.showCmd = MapLS( showCmd );
    params.reserved = 0;

    RestoreThunkLock(1);  /* grab the Win16 lock */

    if (krnl386_get_config_int(OTVDM_CFG_SECTION, OTVDM_OPT_FORCE_SINGLE_PROCESSOR, FALSE))
        SetProcessAffinityMask(GetCurrentProcess(), 1);

    /* some programs assume mmsystem is always present */
    LoadLibrary16( "gdi.exe" );
    LoadLibrary16( "user.exe" );
    LoadLibrary16( "mmsystem.dll" );
    LoadLibrary16( "shell.dll" );

    krnl386_set_compat_path(appname);

    if (krnl386_get_config_int(OTVDM_CFG_SECTION, OTVDM_OPT_ENABLE_VISUAL_STYLE, FALSE))
    {
        ACTCTXA actctx = { 0 };
        actctx.cbSize = sizeof(actctx);
        actctx.hModule = GetModuleHandleW(NULL);
        actctx.dwFlags = ACTCTX_FLAG_HMODULE_VALID | ACTCTX_FLAG_RESOURCE_NAME_VALID;
        actctx.lpResourceName = MAKEINTRESOURCE(IDS_MANIFEST);
        HANDLE result = CreateActCtxA(&actctx);
        ULONG_PTR lpCookie;
        BOOL res = ActivateActCtx(result, &lpCookie);
    }

    exec16(params, appname, cmdline, TRUE);
    /* wait forever; the process will be killed when the last task exits */
    ReleaseThunkLock(&count);
    if (use_shared_wow_server)
        run_shared_wow_server();
    Sleep(1000);  // sleep for a second so the loaded task can start, allows waitforinputidle to work
    while (TRUE)
    {
        MSG msg;
        GetMessageA(&msg, NULL, 0, 0);
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    Sleep( INFINITE );
    return 0;
}

#ifndef _CONSOLE
/* otvdmw.exe entry point */
int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInst, LPSTR lpszCmdLine, int nShowCmd)
{
    UNREFERENCED_PARAMETER(hInstance);
    UNREFERENCED_PARAMETER(hPrevInst);
    UNREFERENCED_PARAMETER(lpszCmdLine);
    UNREFERENCED_PARAMETER(nShowCmd);
    set_peb_compatible_flag();
    return entry_point(__argc, __argv);
}
#endif
