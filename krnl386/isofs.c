#include "config.h"
#include "wine/port.h"

#include <Windows.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kernel16_private.h"
#include "isofs.h"

#define ISOFS_MAX_DRIVES 26
#define ISOFS_DOS_TABLE_SIZE 256
#define ISOFS_SECTOR_2048 2048
#define ISOFS_SECTOR_RAW  2352
#define ISOFS_HANDLE_TAG  ((HANDLE)(ULONG_PTR)0x150F0000)

extern HANDLE *FILE_GetTable(void);

typedef struct {
    BOOL active;
    CHAR drive_letter;
    HANDLE hFile;
    DWORD sector_size;
    DWORD data_offset;
    DWORD block_size;
    DWORD vol_space;
    DWORD root_lba;
    DWORD root_size;
    char volume_id[33];
    char cwd[MAX_PATH];
} ISOFS_MOUNT;

typedef struct {
    BOOL active;
    int iso_idx;
    DWORD lba;
    DWORD size;
    DWORD pos;
} ISOFS_HANDLE_INFO;

static ISOFS_MOUNT isofs_mounts[ISOFS_MAX_DRIVES];
static ISOFS_HANDLE_INFO isofs_handles[ISOFS_DOS_TABLE_SIZE];
static CRITICAL_SECTION isofs_cs;
static BOOL isofs_cs_init = FALSE;

static void ensure_cs(void)
{
    if (!isofs_cs_init)
    {
        InitializeCriticalSection(&isofs_cs);
        isofs_cs_init = TRUE;
    }
}

static BOOL read_raw_bytes(HANDLE hFile, LONGLONG file_offset, void *buf, DWORD size)
{
    LARGE_INTEGER li;
    DWORD total = 0;
    li.QuadPart = file_offset;
    if (!SetFilePointerEx(hFile, li, NULL, FILE_BEGIN))
        return FALSE;
    while (total < size)
    {
        DWORD read = 0;
        if (!ReadFile(hFile, (BYTE *)buf + total, size - total, &read, NULL) || read == 0)
            return FALSE;
        total += read;
    }
    return TRUE;
}

static BOOL read_cooked_bytes(const ISOFS_MOUNT *m, LONGLONG logical_byte_offset, void *buf, DWORD size)
{
    if (m->sector_size == ISOFS_SECTOR_2048)
        return read_raw_bytes(m->hFile, logical_byte_offset, buf, size);

    DWORD done = 0;
    while (done < size)
    {
        LONGLONG cur = logical_byte_offset + done;
        LONGLONG sector_idx = cur / ISOFS_SECTOR_2048;
        DWORD sector_off = (DWORD)(cur % ISOFS_SECTOR_2048);
        DWORD chunk = ISOFS_SECTOR_2048 - sector_off;
        if (chunk > size - done)
            chunk = size - done;
        LONGLONG phys_off = sector_idx * (LONGLONG)m->sector_size + (LONGLONG)m->data_offset + sector_off;
        if (!read_raw_bytes(m->hFile, phys_off, (BYTE *)buf + done, chunk))
            return FALSE;
        done += chunk;
    }
    return TRUE;
}

static WORD make_dos_date(const BYTE *rec)
{
    int year = rec[18] + 1900;
    int month = rec[19];
    int day = rec[20];
    if (year < 1980) year = 1980;
    return (WORD)(((year - 1980) << 9) | ((month & 0x0F) << 5) | (day & 0x1F));
}

static WORD make_dos_time(const BYTE *rec)
{
    int hour = rec[21];
    int min = rec[22];
    int sec = rec[23] / 2;
    return (WORD)(((hour & 0x1F) << 11) | ((min & 0x3F) << 5) | (sec & 0x1F));
}

static void clean_iso_name(const BYTE *raw, BYTE len, char *out, DWORD out_size)
{
    DWORD copy_len = (len < out_size - 1) ? len : out_size - 1;
    memcpy(out, raw, copy_len);
    out[copy_len] = '\0';
    char *semi = strchr(out, ';');
    if (semi)
        *semi = '\0';
    size_t n = strlen(out);
    if (n > 0 && out[n - 1] == '.')
        out[n - 1] = '\0';
}

static BOOL match_wildcard(const char *pattern, const char *name)
{
    if (!pattern[0]) return !name[0];
    if (pattern[0] == '*')
    {
        while (pattern[1] == '*') pattern++;
        if (!pattern[1]) return TRUE;
        for (const char *p = name; ; p++)
        {
            if (match_wildcard(pattern + 1, p)) return TRUE;
            if (!*p) break;
        }
        return FALSE;
    }
    if (!name[0]) return FALSE;
    if (pattern[0] == '?' || toupper((unsigned char)pattern[0]) == toupper((unsigned char)name[0]))
        return match_wildcard(pattern + 1, name + 1);
    return FALSE;
}

BOOL WINAPI krnl386_isofs_register(CHAR drive_letter, LPCSTR iso_path, LPSTR errbuf, DWORD errbuf_size)
{
    int idx = toupper((unsigned char)drive_letter) - 'A';
    HANDLE hFile;
    BYTE pvd[ISOFS_SECTOR_2048];
    static const struct { DWORD sector_size; DWORD data_offset; } layouts[] = {
        { 2048, 0 },
        { 2352, 16 },
        { 2352, 24 },
    };
    BOOL found_pvd = FALSE;
    DWORD matched_sec_size = 0, matched_data_off = 0;

    ensure_cs();
    if (idx < 0 || idx >= ISOFS_MAX_DRIVES || !iso_path || !iso_path[0])
    {
        if (errbuf) snprintf(errbuf, errbuf_size, "Invalid drive letter or ISO path.");
        return FALSE;
    }

    hFile = CreateFileA(iso_path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        if (errbuf) snprintf(errbuf, errbuf_size, "Cannot open ISO file '%s' (error %lu).", iso_path, (unsigned long)GetLastError());
        return FALSE;
    }

    for (size_t i = 0; i < _countof(layouts); i++)
    {
        LONGLONG off = 16LL * layouts[i].sector_size + layouts[i].data_offset;
        if (read_raw_bytes(hFile, off, pvd, sizeof(pvd)) &&
            pvd[0] == 1 && memcmp(pvd + 1, "CD001", 5) == 0)
        {
            found_pvd = TRUE;
            matched_sec_size = layouts[i].sector_size;
            matched_data_off = layouts[i].data_offset;
            break;
        }
    }

    if (!found_pvd)
    {
        CloseHandle(hFile);
        if (errbuf) snprintf(errbuf, errbuf_size, "ISO '%s' does not contain a valid ISO-9660 Primary Volume Descriptor.", iso_path);
        return FALSE;
    }

    EnterCriticalSection(&isofs_cs);
    if (isofs_mounts[idx].active && isofs_mounts[idx].hFile != INVALID_HANDLE_VALUE)
        CloseHandle(isofs_mounts[idx].hFile);

    ISOFS_MOUNT *m = &isofs_mounts[idx];
    memset(m, 0, sizeof(*m));
    m->active = TRUE;
    m->drive_letter = (CHAR)('A' + idx);
    m->hFile = hFile;
    m->sector_size = matched_sec_size;
    m->data_offset = matched_data_off;
    m->vol_space = *(const DWORD *)(pvd + 80);
    m->block_size = *(const WORD *)(pvd + 128);
    if (m->block_size == 0) m->block_size = 2048;
    m->root_lba = *(const DWORD *)(pvd + 156 + 2);
    m->root_size = *(const DWORD *)(pvd + 156 + 10);
    memcpy(m->volume_id, pvd + 40, 32);
    m->volume_id[32] = '\0';
    for (int k = 31; k >= 0 && m->volume_id[k] == ' '; k--)
        m->volume_id[k] = '\0';
    m->cwd[0] = '\0';
    LeaveCriticalSection(&isofs_cs);
    return TRUE;
}

BOOL WINAPI krnl386_isofs_is_drive(CHAR drive_letter)
{
    int idx = toupper((unsigned char)drive_letter) - 'A';
    if (idx < 0 || idx >= ISOFS_MAX_DRIVES)
        return FALSE;
    return isofs_mounts[idx].active;
}

static BOOL lookup_in_dir(const ISOFS_MOUNT *m, DWORD dir_lba, DWORD dir_size, const char *component, ISOFS_ENTRY *out)
{
    BYTE *dir_buf = HeapAlloc(GetProcessHeap(), 0, dir_size);
    DWORD pos = 0;
    BOOL found = FALSE;
    if (!dir_buf) return FALSE;

    if (!read_cooked_bytes(m, (LONGLONG)dir_lba * m->block_size, dir_buf, dir_size))
    {
        HeapFree(GetProcessHeap(), 0, dir_buf);
        return FALSE;
    }

    while (pos < dir_size)
    {
        BYTE rec_len = dir_buf[pos];
        if (rec_len == 0)
        {
            DWORD next_sec = (pos / m->block_size + 1) * m->block_size;
            if (next_sec >= dir_size) break;
            pos = next_sec;
            continue;
        }
        if (pos + rec_len > dir_size || rec_len < 34) break;
        BYTE name_len = dir_buf[pos + 32];
        if (33 + name_len <= rec_len)
        {
            if (!(name_len == 1 && (dir_buf[pos + 33] == 0 || dir_buf[pos + 33] == 1)))
            {
                char name[MAX_PATH];
                clean_iso_name(dir_buf + pos + 33, name_len, name, sizeof(name));
                if (!_stricmp(name, component))
                {
                    out->is_dir = (dir_buf[pos + 25] & 2) != 0;
                    out->lba = *(const DWORD *)(dir_buf + pos + 2);
                    out->size = *(const DWORD *)(dir_buf + pos + 10);
                    out->dos_date = make_dos_date(dir_buf + pos);
                    out->dos_time = make_dos_time(dir_buf + pos);
                    snprintf(out->name, sizeof(out->name), "%s", name);
                    found = TRUE;
                    break;
                }
            }
        }
        pos += rec_len;
    }

    HeapFree(GetProcessHeap(), 0, dir_buf);
    return found;
}

BOOL isofs_resolve_path(LPCSTR path, int *iso_idx_out, ISOFS_ENTRY *entry_out, LPSTR normalized_out, DWORD norm_size)
{
    int idx;
    char rel[MAX_PATH];
    const char *p;
    ISOFS_ENTRY cur;

    ensure_cs();
    if (!path || !path[0]) return FALSE;

    if (isalpha((unsigned char)path[0]) && path[1] == ':')
    {
        idx = toupper((unsigned char)path[0]) - 'A';
        p = path + 2;
    }
    else
    {
        return FALSE;
    }

    if (idx < 0 || idx >= ISOFS_MAX_DRIVES || !isofs_mounts[idx].active)
        return FALSE;

    EnterCriticalSection(&isofs_cs);
    const ISOFS_MOUNT *m = &isofs_mounts[idx];
    if (*p == '\\' || *p == '/')
    {
        while (*p == '\\' || *p == '/') p++;
        snprintf(rel, sizeof(rel), "%s", p);
    }
    else if (m->cwd[0])
    {
        snprintf(rel, sizeof(rel), "%s\\%s", m->cwd, p);
    }
    else
    {
        snprintf(rel, sizeof(rel), "%s", p);
    }

    if (normalized_out && norm_size > 0)
        snprintf(normalized_out, norm_size, "%c:\\%s", m->drive_letter, rel);

    cur.is_dir = TRUE;
    cur.lba = m->root_lba;
    cur.size = m->root_size;
    cur.dos_date = 0;
    cur.dos_time = 0;
    snprintf(cur.name, sizeof(cur.name), "%c:\\", m->drive_letter);

    char work[MAX_PATH];
    snprintf(work, sizeof(work), "%s", rel);
    char *tok = work;
    while (*tok)
    {
        while (*tok == '\\' || *tok == '/') tok++;
        if (!*tok) break;
        char *sep = tok;
        while (*sep && *sep != '\\' && *sep != '/') sep++;
        if (*sep) *sep++ = '\0';

        if (!strcmp(tok, "."))
        {
            tok = sep;
            continue;
        }
        if (!cur.is_dir || !lookup_in_dir(m, cur.lba, cur.size, tok, &cur))
        {
            LeaveCriticalSection(&isofs_cs);
            return FALSE;
        }
        tok = sep;
    }

    if (iso_idx_out) *iso_idx_out = idx;
    if (entry_out) *entry_out = cur;
    LeaveCriticalSection(&isofs_cs);
    return TRUE;
}

BOOL WINAPI krnl386_isofs_exists(LPCSTR path)
{
    ISOFS_ENTRY e;
    return isofs_resolve_path(path, NULL, &e, NULL, 0) && !e.is_dir;
}

BOOL WINAPI krnl386_isofs_get_autorun(CHAR drive_letter, LPSTR open_path, DWORD size)
{
    char inf_path[32];
    int iso_idx;
    ISOFS_ENTRY entry;
    char buf[512];
    DWORD read_len;

    snprintf(inf_path, sizeof(inf_path), "%c:\\AUTORUN.INF", drive_letter);
    if (!isofs_resolve_path(inf_path, &iso_idx, &entry, NULL, 0) || entry.is_dir || entry.size == 0)
        return FALSE;

    read_len = min(entry.size, (DWORD)(sizeof(buf) - 1));
    EnterCriticalSection(&isofs_cs);
    BOOL ok = read_cooked_bytes(&isofs_mounts[iso_idx], (LONGLONG)entry.lba * isofs_mounts[iso_idx].block_size, buf, read_len);
    LeaveCriticalSection(&isofs_cs);
    if (!ok) return FALSE;
    buf[read_len] = '\0';

    char *line = buf;
    while (*line)
    {
        char *eol = strpbrk(line, "\r\n");
        if (eol) *eol++ = '\0';
        while (*line == ' ' || *line == '\t') line++;
        if (!_strnicmp(line, "open", 4))
        {
            char *eq = strchr(line + 4, '=');
            if (eq)
            {
                eq++;
                while (*eq == ' ' || *eq == '\t') eq++;
                size_t len = strlen(eq);
                while (len > 0 && (eq[len - 1] == ' ' || eq[len - 1] == '\t')) eq[--len] = '\0';
                if (len > 0)
                {
                    snprintf(open_path, size, "%c:\\%s", (char)toupper((unsigned char)drive_letter), eq);
                    return TRUE;
                }
            }
        }
        if (!eol) break;
        line = eol;
    }
    return FALSE;
}

static BOOL isofs_is_dos_or_win16_exe(LPCSTR path)
{
    int iso_idx;
    ISOFS_ENTRY entry;
    BYTE hdr[256];
    DWORD e_lfanew;
    BYTE sig[4];

    if (!isofs_resolve_path(path, &iso_idx, &entry, NULL, 0) || entry.is_dir || entry.size < 64)
        return FALSE;

    EnterCriticalSection(&isofs_cs);
    const ISOFS_MOUNT *m = &isofs_mounts[iso_idx];
    LONGLONG base = (LONGLONG)entry.lba * m->block_size;
    BOOL ok = read_cooked_bytes(m, base, hdr, min(entry.size, (DWORD)sizeof(hdr)));
    if (ok && hdr[0] == 'M' && hdr[1] == 'Z')
    {
        e_lfanew = *(const DWORD *)(hdr + 0x3C);
        if (e_lfanew >= 0x40 && e_lfanew + 4 <= entry.size)
        {
            if (read_cooked_bytes(m, base + e_lfanew, sig, 4) && memcmp(sig, "PE\0\0", 4) == 0)
                ok = FALSE;
        }
    }
    else
    {
        ok = FALSE;
    }
    LeaveCriticalSection(&isofs_cs);
    return ok;
}

BOOL WINAPI krnl386_isofs_find_first_exe(CHAR drive_letter, LPSTR exe_path, DWORD size)
{
    static const char *const candidates[] = { "SETUP.EXE", "INSTALL.EXE" };
    if (krnl386_isofs_get_autorun(drive_letter, exe_path, size) && isofs_is_dos_or_win16_exe(exe_path))
        return TRUE;
    for (size_t i = 0; i < _countof(candidates); i++)
    {
        snprintf(exe_path, size, "%c:\\%s", (char)toupper((unsigned char)drive_letter), candidates[i]);
        if (isofs_is_dos_or_win16_exe(exe_path))
            return TRUE;
    }
    return FALSE;
}

HFILE16 WINAPI isofs_open_file(LPCSTR path, OFSTRUCT *ofs, UINT16 mode)
{
    int iso_idx;
    ISOFS_ENTRY entry;
    char norm[MAX_PATH];

    if (!isofs_resolve_path(path, &iso_idx, &entry, norm, sizeof(norm)) || entry.is_dir)
    {
        if (ofs) ofs->nErrCode = ERROR_FILE_NOT_FOUND;
        SetLastError(ERROR_FILE_NOT_FOUND);
        return HFILE_ERROR16;
    }

    if ((mode & 0x3) == OF_WRITE || (mode & 0x3) == OF_READWRITE || (mode & (OF_CREATE | OF_DELETE)))
    {
        if (ofs) ofs->nErrCode = ERROR_ACCESS_DENIED;
        SetLastError(ERROR_ACCESS_DENIED);
        return HFILE_ERROR16;
    }

    if (ofs)
    {
        ofs->cBytes = sizeof(OFSTRUCT);
        ofs->nErrCode = 0;
        snprintf(ofs->szPathName, sizeof(ofs->szPathName), "%s", norm);
        if (mode & (OF_EXIST | OF_PARSE))
            return 1;
    }

    HANDLE *dos_handles = FILE_GetTable();
    for (HFILE16 h = 5; h < ISOFS_DOS_TABLE_SIZE; h++)
    {
        if (!dos_handles[h])
        {
            dos_handles[h] = (HANDLE)((ULONG_PTR)ISOFS_HANDLE_TAG | h);
            isofs_handles[h].active = TRUE;
            isofs_handles[h].iso_idx = iso_idx;
            isofs_handles[h].lba = entry.lba;
            isofs_handles[h].size = entry.size;
            isofs_handles[h].pos = 0;
            return h;
        }
    }

    SetLastError(ERROR_TOO_MANY_OPEN_FILES);
    return HFILE_ERROR16;
}

BOOL WINAPI isofs_is_handle(HFILE16 hFile)
{
    return hFile < ISOFS_DOS_TABLE_SIZE && isofs_handles[hFile].active;
}

LONG WINAPI isofs_seek_handle(HFILE16 hFile, LONG offset, INT16 origin)
{
    if (!isofs_is_handle(hFile)) return -1;
    ISOFS_HANDLE_INFO *hi = &isofs_handles[hFile];
    LONGLONG target = 0;
    switch (origin)
    {
    case FILE_BEGIN:   target = offset; break;
    case FILE_CURRENT: target = (LONGLONG)hi->pos + offset; break;
    case FILE_END:     target = (LONGLONG)hi->size + offset; break;
    default:
        SetLastError(ERROR_INVALID_PARAMETER);
        return -1;
    }
    if (target < 0) target = 0;
    hi->pos = (DWORD)target;
    return (LONG)hi->pos;
}

LONG WINAPI isofs_read_handle(HFILE16 hFile, LPVOID buffer, LONG count)
{
    if (!isofs_is_handle(hFile) || count < 0) return -1;
    ISOFS_HANDLE_INFO *hi = &isofs_handles[hFile];
    if (hi->pos >= hi->size || count == 0)
        return 0;
    DWORD avail = hi->size - hi->pos;
    DWORD to_read = ((DWORD)count < avail) ? (DWORD)count : avail;

    EnterCriticalSection(&isofs_cs);
    const ISOFS_MOUNT *m = &isofs_mounts[hi->iso_idx];
    LONGLONG byte_off = (LONGLONG)hi->lba * m->block_size + hi->pos;
    BOOL ok = read_cooked_bytes(m, byte_off, buffer, to_read);
    LeaveCriticalSection(&isofs_cs);
    if (!ok) return -1;
    hi->pos += to_read;
    return (LONG)to_read;
}

BOOL WINAPI isofs_close_handle(HFILE16 hFile)
{
    if (!isofs_is_handle(hFile)) return FALSE;
    HANDLE *dos_handles = FILE_GetTable();
    isofs_handles[hFile].active = FALSE;
    dos_handles[hFile] = 0;
    return TRUE;
}

BOOL isofs_read_handle_alloc(HFILE16 hFile, void **ptr_out, SIZE_T *size_out)
{
    if (!isofs_is_handle(hFile)) return FALSE;
    ISOFS_HANDLE_INFO *hi = &isofs_handles[hFile];
    void *ptr = VirtualAlloc(NULL, hi->size ? hi->size : 1, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!ptr) return FALSE;
    EnterCriticalSection(&isofs_cs);
    const ISOFS_MOUNT *m = &isofs_mounts[hi->iso_idx];
    BOOL ok = (hi->size == 0) || read_cooked_bytes(m, (LONGLONG)hi->lba * m->block_size, ptr, hi->size);
    LeaveCriticalSection(&isofs_cs);
    if (!ok)
    {
        VirtualFree(ptr, 0, MEM_RELEASE);
        return FALSE;
    }
    *ptr_out = ptr;
    *size_out = hi->size;
    return TRUE;
}

BOOL isofs_read_sectors(CHAR drive_letter, DWORD start_sector, DWORD count, void *buffer)
{
    int idx = toupper((unsigned char)drive_letter) - 'A';
    if (idx < 0 || idx >= ISOFS_MAX_DRIVES || !isofs_mounts[idx].active)
        return FALSE;
    EnterCriticalSection(&isofs_cs);
    BOOL ok = read_cooked_bytes(&isofs_mounts[idx], (LONGLONG)start_sector * ISOFS_SECTOR_2048, buffer, count * ISOFS_SECTOR_2048);
    LeaveCriticalSection(&isofs_cs);
    return ok;
}

BOOL isofs_get_volume_info(CHAR drive_letter, LPSTR vol_label, DWORD label_size, DWORD *block_size_out, DWORD *total_blocks_out)
{
    int idx = toupper((unsigned char)drive_letter) - 'A';
    if (idx < 0 || idx >= ISOFS_MAX_DRIVES || !isofs_mounts[idx].active)
        return FALSE;
    EnterCriticalSection(&isofs_cs);
    if (vol_label && label_size > 0)
        snprintf(vol_label, label_size, "%s", isofs_mounts[idx].volume_id);
    if (block_size_out) *block_size_out = isofs_mounts[idx].block_size;
    if (total_blocks_out) *total_blocks_out = isofs_mounts[idx].vol_space;
    LeaveCriticalSection(&isofs_cs);
    return TRUE;
}

BOOL isofs_find_first(LPCSTR pattern, BYTE attr, ISOFS_FIND_STATE *state, ISOFS_ENTRY *entry_out)
{
    char dir_path[MAX_PATH];
    const char *slash = strrchr(pattern, '\\');
    const char *fslash = strrchr(pattern, '/');
    if (fslash && (!slash || fslash > slash)) slash = fslash;

    if (slash)
    {
        size_t dlen = (size_t)(slash - pattern);
        if (dlen >= sizeof(dir_path)) return FALSE;
        memcpy(dir_path, pattern, dlen);
        dir_path[dlen] = '\0';
        if (dlen == 2 && dir_path[1] == ':')
        {
            dir_path[2] = '\\';
            dir_path[3] = '\0';
        }
        snprintf(state->pattern, sizeof(state->pattern), "%s", slash + 1);
    }
    else
    {
        return FALSE;
    }

    ISOFS_ENTRY dir_entry;
    int iso_idx;
    if (!isofs_resolve_path(dir_path, &iso_idx, &dir_entry, NULL, 0) || !dir_entry.is_dir)
        return FALSE;

    state->active = TRUE;
    state->iso_idx = iso_idx;
    state->dir_lba = dir_entry.lba;
    state->dir_size = dir_entry.size;
    state->offset = 0;
    state->search_attr = attr;
    return isofs_find_next(state, entry_out);
}

BOOL isofs_find_next(ISOFS_FIND_STATE *state, ISOFS_ENTRY *entry_out)
{
    if (!state || !state->active) return FALSE;
    BYTE *dir_buf = HeapAlloc(GetProcessHeap(), 0, state->dir_size);
    if (!dir_buf) return FALSE;

    EnterCriticalSection(&isofs_cs);
    const ISOFS_MOUNT *m = &isofs_mounts[state->iso_idx];
    BOOL ok = read_cooked_bytes(m, (LONGLONG)state->dir_lba * m->block_size, dir_buf, state->dir_size);
    LeaveCriticalSection(&isofs_cs);
    if (!ok)
    {
        HeapFree(GetProcessHeap(), 0, dir_buf);
        return FALSE;
    }

    while (state->offset < state->dir_size)
    {
        DWORD pos = state->offset;
        BYTE rec_len = dir_buf[pos];
        if (rec_len == 0)
        {
            DWORD next_sec = (pos / m->block_size + 1) * m->block_size;
            if (next_sec >= state->dir_size) break;
            state->offset = next_sec;
            continue;
        }
        state->offset += rec_len;
        if (pos + rec_len > state->dir_size || rec_len < 34) break;
        BYTE name_len = dir_buf[pos + 32];
        if (33 + name_len > rec_len) continue;
        if (name_len == 1 && (dir_buf[pos + 33] == 0 || dir_buf[pos + 33] == 1))
            continue;

        BOOL is_dir = (dir_buf[pos + 25] & 2) != 0;
        if (is_dir && !(state->search_attr & 0x10))
            continue;

        char name[MAX_PATH];
        clean_iso_name(dir_buf + pos + 33, name_len, name, sizeof(name));
        if (match_wildcard(state->pattern, name))
        {
            entry_out->is_dir = is_dir;
            entry_out->lba = *(const DWORD *)(dir_buf + pos + 2);
            entry_out->size = *(const DWORD *)(dir_buf + pos + 10);
            entry_out->dos_date = make_dos_date(dir_buf + pos);
            entry_out->dos_time = make_dos_time(dir_buf + pos);
            snprintf(entry_out->name, sizeof(entry_out->name), "%s", name);
            HeapFree(GetProcessHeap(), 0, dir_buf);
            return TRUE;
        }
    }

    HeapFree(GetProcessHeap(), 0, dir_buf);
    state->active = FALSE;
    return FALSE;
}

BOOL isofs_set_cwd(CHAR drive_letter, LPCSTR path)
{
    int idx = toupper((unsigned char)drive_letter) - 'A';
    ISOFS_ENTRY entry;
    char norm[MAX_PATH];
    if (!isofs_resolve_path(path, NULL, &entry, norm, sizeof(norm)) || !entry.is_dir)
        return FALSE;
    EnterCriticalSection(&isofs_cs);
    snprintf(isofs_mounts[idx].cwd, sizeof(isofs_mounts[idx].cwd), "%s", norm + 3);
    LeaveCriticalSection(&isofs_cs);
    return TRUE;
}

BOOL isofs_get_cwd(CHAR drive_letter, LPSTR buf, DWORD size)
{
    int idx = toupper((unsigned char)drive_letter) - 'A';
    if (idx < 0 || idx >= ISOFS_MAX_DRIVES || !isofs_mounts[idx].active)
        return FALSE;
    EnterCriticalSection(&isofs_cs);
    snprintf(buf, size, "%s", isofs_mounts[idx].cwd);
    LeaveCriticalSection(&isofs_cs);
    return TRUE;
}
