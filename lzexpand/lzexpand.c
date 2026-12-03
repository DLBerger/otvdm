/*
 * LZ Decompression functions
 *
 * Copyright 1996 Marcus Meissner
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
//memo
//windows compatible settings
//EmulateLZHandles

#include <stdarg.h>

#include "windef.h"
#include "winbase.h"
#include "lzexpand.h"

#include "wine/winbase16.h"
#include "../krnl386/isofs.h"

#include "wine/debug.h"

WINE_DEFAULT_DEBUG_CHANNEL(file);

#define MAX_LZSTATES 16

#define IS_LZ_HANDLE(h) (((h) >= 0x400) && ((h) < 0x400+MAX_LZSTATES))

/***********************************************************************
 *           LZStart   (LZEXPAND.7)
 */
INT16 WINAPI LZStart16(void)
{
    TRACE("(void)\n");
    return 1;
}


HFILE WINAPI LZInit32( HFILE hfSrc, BOOL *lzhandle );
/***********************************************************************
 *           LZInit   (LZEXPAND.3)
 */
HFILE16 WINAPI LZInit16( HFILE16 hfSrc )
{
    BOOL lzhandle = FALSE;
    HFILE ret = LZInit32( (HFILE)DosFileHandleToWin32Handle(hfSrc), &lzhandle );
    if (lzhandle) return ret;
    if ((INT)ret <= 0) return ret;
    return hfSrc;
}


/***********************************************************************
 *           GetExpandedName   (LZEXPAND.10)
 */
INT16 WINAPI GetExpandedName16( LPSTR in, LPSTR out )
{
    return (INT16)GetExpandedNameA( in, out );
}


/***********************************************************************
 *           LZRead   (LZEXPAND.5)
 */
INT16 WINAPI LZRead16( HFILE16 fd, LPVOID buf, UINT16 toread )
{
    if (IS_LZ_HANDLE(fd)) return LZRead( fd, buf, toread );
    if (isofs_is_handle(fd)) return (INT16)isofs_read_handle(fd, buf, (LONG)toread);
    return _lread( (HFILE)DosFileHandleToWin32Handle(fd), buf, toread );
}


/***********************************************************************
 *           LZSeek   (LZEXPAND.4)
 */
LONG WINAPI LZSeek16( HFILE16 fd, LONG off, INT16 type )
{
    if (IS_LZ_HANDLE(fd)) return LZSeek( fd, off, type );
    if (isofs_is_handle(fd)) return isofs_seek_handle(fd, off, type);
    return _llseek( (HFILE)DosFileHandleToWin32Handle(fd), off, type );
}


/***********************************************************************
 *           LZCopy   (LZEXPAND.1)
 *
 */
LONG WINAPI LZCopy16( HFILE16 src, HFILE16 dest )
{
    /* already a LZ handle? */
    if (IS_LZ_HANDLE(src)) return LZCopy( src, (HFILE)DosFileHandleToWin32Handle(dest) );

    if (isofs_is_handle(src))
    {
        BYTE buf[32768];
        LONG total = 0;
        LONG r;
        HANDLE hDest = DosFileHandleToWin32Handle(dest);
        isofs_seek_handle(src, 0, FILE_BEGIN);
        while ((r = isofs_read_handle(src, buf, sizeof(buf))) > 0)
        {
            DWORD written = 0;
            if (!WriteFile(hDest, buf, (DWORD)r, &written, NULL) || (LONG)written != r)
                return LZERROR_WRITE;
            total += r;
        }
        return (r < 0) ? LZERROR_READ : total;
    }

    /* no, try to open one */
    src = LZInit16(src);
    if ((INT16)src <= 0) return 0;
    if (IS_LZ_HANDLE(src))
    {
        LONG ret = LZCopy( src, (HFILE)DosFileHandleToWin32Handle(dest) );
        LZClose( src );
        return ret;
    }
    /* it was not a compressed file */
    return LZCopy( (HFILE)DosFileHandleToWin32Handle(src), (HFILE)DosFileHandleToWin32Handle(dest) );
}


HFILE WINAPI LZOpenFile32( LPSTR fn, LPOFSTRUCT ofs, WORD mode, BOOL *lzhandle );
/***********************************************************************
 *           LZOpenFile   (LZEXPAND.2)
 */
HFILE16 WINAPI LZOpenFile16(LPSTR fn, LPOFSTRUCT ofs, UINT16 mode)
{
	BOOL lzhandle = FALSE;
	if (fn && isalpha((unsigned char)fn[0]) && fn[1] == ':' && krnl386_isofs_is_drive(fn[0]))
	{
		HFILE16 h = isofs_open_file(fn, ofs, mode);
		if (h == HFILE_ERROR16 || (mode & (OF_EXIST | OF_PARSE)))
			return h;
		/* If SZDD-compressed, spool to a temporary delete-on-close Win32 handle so LZInit/LZCopy/LZRead work */
		BYTE hdr[8];
		if (isofs_read_handle(h, hdr, 8) == 8 && memcmp(hdr, "SZDD\x88\xf0\x27\x33", 8) == 0)
		{
			char tmp_dir[MAX_PATH], tmp_file[MAX_PATH];
			GetTempPathA(sizeof(tmp_dir), tmp_dir);
			if (GetTempFileNameA(tmp_dir, "otv", 0, tmp_file))
			{
				HANDLE hTmp = CreateFileA(tmp_file, GENERIC_READ | GENERIC_WRITE, 0, NULL,
					CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
				if (hTmp != INVALID_HANDLE_VALUE)
				{
					BYTE copybuf[32768];
					LONG r;
					isofs_seek_handle(h, 0, FILE_BEGIN);
					while ((r = isofs_read_handle(h, copybuf, sizeof(copybuf))) > 0)
					{
						DWORD wr = 0;
						WriteFile(hTmp, copybuf, (DWORD)r, &wr, NULL);
					}
					isofs_close_handle(h);
					SetFilePointer(hTmp, 0, NULL, FILE_BEGIN);
					HFILE16 lz = LZInit16(Win32HandleToDosFileHandle(hTmp));
					return lz;
				}
			}
		}
		isofs_seek_handle(h, 0, FILE_BEGIN);
		return h;
	}
	HFILE hfret = LZOpenFile32(fn, ofs, mode, &lzhandle);
	/* return errors and LZ handles unmodified */
	if ((INT)hfret < 0) return hfret;
	if (lzhandle) return hfret;
	/* but allocate a dos handle for 'normal' files */
	return Win32HandleToDosFileHandle((HANDLE)hfret);
}


/***********************************************************************
 *           LZClose   (LZEXPAND.6)
 */
void WINAPI LZClose16( HFILE16 fd )
{
    if (IS_LZ_HANDLE(fd)) LZClose( fd );
    else if (isofs_is_handle(fd)) isofs_close_handle( fd );
    else
    {
        HANDLE fh = DosFileHandleToWin32Handle((HFILE)fd);
        if (DeleteDosFileHandle(fh))
            CloseHandle(fh);
    }
}


/***********************************************************************
 *           CopyLZFile   (LZEXPAND.8)
 */
LONG WINAPI CopyLZFile16( HFILE16 src, HFILE16 dest )
{
    TRACE("(%d,%d)\n",src,dest);
    return LZCopy16(src,dest);
}


/***********************************************************************
 *           LZDone   (LZEXPAND.9)
 */
void WINAPI LZDone16(void)
{
    TRACE("(void)\n");
}

