#ifndef __OTVDM_ISOFS_H
#define __OTVDM_ISOFS_H

#include <Windows.h>
#include "wine/winbase16.h"

typedef struct {
    BOOL is_dir;
    DWORD lba;
    DWORD size;
    WORD dos_date;
    WORD dos_time;
    char name[MAX_PATH];
} ISOFS_ENTRY;

typedef struct {
    BOOL active;
    int iso_idx;
    DWORD dir_lba;
    DWORD dir_size;
    DWORD offset;
    BYTE search_attr;
    char pattern[MAX_PATH];
} ISOFS_FIND_STATE;

BOOL WINAPI krnl386_isofs_register(CHAR drive_letter, LPCSTR iso_path, LPSTR errbuf, DWORD errbuf_size);
BOOL WINAPI krnl386_isofs_is_drive(CHAR drive_letter);
BOOL WINAPI krnl386_isofs_exists(LPCSTR path);
BOOL WINAPI krnl386_isofs_get_autorun(CHAR drive_letter, LPSTR open_path, DWORD size);
BOOL WINAPI krnl386_isofs_find_first_exe(CHAR drive_letter, LPSTR exe_path, DWORD size);

BOOL isofs_resolve_path(LPCSTR path, int *iso_idx_out, ISOFS_ENTRY *entry_out, LPSTR normalized_out, DWORD norm_size);
HFILE16 WINAPI isofs_open_file(LPCSTR path, OFSTRUCT *ofs, UINT16 mode);
BOOL WINAPI isofs_is_handle(HFILE16 hFile);
LONG WINAPI isofs_seek_handle(HFILE16 hFile, LONG offset, INT16 origin);
LONG WINAPI isofs_read_handle(HFILE16 hFile, LPVOID buffer, LONG count);
BOOL WINAPI isofs_close_handle(HFILE16 hFile);
BOOL isofs_read_handle_alloc(HFILE16 hFile, void **ptr_out, SIZE_T *size_out);

BOOL isofs_read_sectors(CHAR drive_letter, DWORD start_sector, DWORD count, void *buffer);
BOOL isofs_get_volume_info(CHAR drive_letter, LPSTR vol_label, DWORD label_size, DWORD *block_size_out, DWORD *total_blocks_out);

BOOL isofs_find_first(LPCSTR pattern, BYTE attr, ISOFS_FIND_STATE *state, ISOFS_ENTRY *entry_out);
BOOL isofs_find_next(ISOFS_FIND_STATE *state, ISOFS_ENTRY *entry_out);

BOOL isofs_set_cwd(CHAR drive_letter, LPCSTR path);
BOOL isofs_get_cwd(CHAR drive_letter, LPSTR buf, DWORD size);

#endif /* __OTVDM_ISOFS_H */
