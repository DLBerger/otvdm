#include <Windows.h>
#include <Shlwapi.h>
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wine/debug.h"
#include "otvdm_config.h"

typedef enum {
    OPT_BOOL,
    OPT_INT,
    OPT_STRING,
    OPT_VERSION,
    OPT_WINDOW_MODE
} OTVDM_OPT_TYPE;

typedef struct {
    const char *name;
    const char *env_name;
    const char *compat_env_name;
    OTVDM_OPT_TYPE type;
    int min_int;
    int max_int;
    BOOL cli_set;
    BOOL cli_negated;
    char cli_value[MAX_PATH];
} OTVDM_OPTION_DEF;

static OTVDM_OPTION_DEF option_defs[] = {
    { OTVDM_OPT_ENABLE_VISUAL_STYLE,      OTVDM_ENV_ENABLE_VISUAL_STYLE,      NULL,                       OPT_BOOL,        0,       1,       FALSE, FALSE, "" },
    { OTVDM_OPT_DISABLE_AERO,             OTVDM_ENV_DISABLE_AERO,             NULL,                       OPT_BOOL,        0,       1,       FALSE, FALSE, "" },
    { OTVDM_OPT_WINDIR,                   OTVDM_ENV_WINDIR,                   NULL,                       OPT_STRING,      0,       0,       FALSE, FALSE, "" },
    { OTVDM_OPT_INI_DIR,                  OTVDM_ENV_INI_DIR,                  NULL,                       OPT_STRING,      0,       0,       FALSE, FALSE, "" },
    { OTVDM_OPT_VDM_DOS_VER,              OTVDM_ENV_VDM_DOS_VER,              OTVDM_COMPAT_ENV_DOS_VER,   OPT_VERSION,     0,       0,       FALSE, FALSE, "" },
    { OTVDM_OPT_WINVER,                   OTVDM_ENV_WINVER,                   OTVDM_COMPAT_ENV_WINVER,    OPT_VERSION,     0,       0,       FALSE, FALSE, "" },
    { OTVDM_OPT_I_AM_NOT_NT,              OTVDM_ENV_I_AM_NOT_NT,              NULL,                       OPT_BOOL,        0,       1,       FALSE, FALSE, "" },
    { OTVDM_OPT_SEPARATE_TASKBAR,         OTVDM_ENV_SEPARATE_TASKBAR,         NULL,                       OPT_INT,         0,       2,       FALSE, FALSE, "" },
    { OTVDM_OPT_SEPARATE_WOW_VDM,         OTVDM_ENV_SEPARATE_WOW_VDM,         NULL,                       OPT_BOOL,        0,       1,       FALSE, FALSE, "" },
    { OTVDM_OPT_VM,                       OTVDM_ENV_VM,                       NULL,                       OPT_STRING,      0,       0,       FALSE, FALSE, "" },
    { OTVDM_OPT_FIX_SCREEN_SIZE,          OTVDM_ENV_FIX_SCREEN_SIZE,          NULL,                       OPT_BOOL,        0,       1,       FALSE, FALSE, "" },
    { OTVDM_OPT_ENABLE_REG_REDIRECTION,   OTVDM_ENV_ENABLE_REG_REDIRECTION,   NULL,                       OPT_BOOL,        0,       1,       FALSE, FALSE, "" },
    { OTVDM_OPT_ENUM_FONT_LIMITATION,     OTVDM_ENV_ENUM_FONT_LIMITATION,     NULL,                       OPT_BOOL,        0,       1,       FALSE, FALSE, "" },
    { OTVDM_OPT_FORCE_FONT_QUALITY,       OTVDM_ENV_FORCE_FONT_QUALITY,       NULL,                       OPT_INT,        -1,       5,       FALSE, FALSE, "" },
    { OTVDM_OPT_ENABLE_FONT_ANTIALIAS,    OTVDM_ENV_ENABLE_FONT_ANTIALIAS,    NULL,                       OPT_BOOL,        0,       1,       FALSE, FALSE, "" },
    { OTVDM_OPT_DWM_DESKTOP_DC_FIX,       OTVDM_ENV_DWM_DESKTOP_DC_FIX,       NULL,                       OPT_BOOL,        0,       1,       FALSE, FALSE, "" },
    { OTVDM_OPT_DWM_BG_COLOR_R,           OTVDM_ENV_DWM_BG_COLOR_R,           NULL,                       OPT_INT,         0,     255,       FALSE, FALSE, "" },
    { OTVDM_OPT_DWM_BG_COLOR_G,           OTVDM_ENV_DWM_BG_COLOR_G,           NULL,                       OPT_INT,         0,     255,       FALSE, FALSE, "" },
    { OTVDM_OPT_DWM_BG_COLOR_B,           OTVDM_ENV_DWM_BG_COLOR_B,           NULL,                       OPT_INT,         0,     255,       FALSE, FALSE, "" },
    { OTVDM_OPT_DOSEMU,                   OTVDM_ENV_DOSEMU,                   NULL,                       OPT_STRING,      0,       0,       FALSE, FALSE, "" },
    { OTVDM_OPT_ENV_VAR_LIMITATION,       OTVDM_ENV_ENV_VAR_LIMITATION,       NULL,                       OPT_BOOL,        0,       1,       FALSE, FALSE, "" },
    { OTVDM_OPT_FORCE_SINGLE_PROCESSOR,   OTVDM_ENV_FORCE_SINGLE_PROCESSOR,   NULL,                       OPT_BOOL,        0,       1,       FALSE, FALSE, "" },
    { OTVDM_OPT_PEEK_MESSAGE_SLEEP,       OTVDM_ENV_PEEK_MESSAGE_SLEEP,       NULL,                       OPT_INT,         0, INT_MAX,       FALSE, FALSE, "" },
    { OTVDM_OPT_DIB_PALETTE,              OTVDM_ENV_DIB_PALETTE,              NULL,                       OPT_BOOL,        0,       1,       FALSE, FALSE, "" },
    { OTVDM_OPT_ELEVATION_SHIM,           OTVDM_ENV_ELEVATION_SHIM,           NULL,                       OPT_STRING,      0,       0,       FALSE, FALSE, "" },
    { OTVDM_OPT_ADJUST_DPI,               OTVDM_ENV_ADJUST_DPI,               NULL,                       OPT_INT,         0, INT_MAX,       FALSE, FALSE, "" },
    { OTVDM_OPT_WINDOW_MODE,              OTVDM_ENV_WINDOW_MODE,              NULL,                       OPT_WINDOW_MODE, 0,       0,       FALSE, FALSE, "" },
    { OTVDM_OPT_MAP_LOW_WORD_USER_HANDLE, OTVDM_ENV_MAP_LOW_WORD_USER_HANDLE, NULL,                       OPT_BOOL,        0,       1,       FALSE, FALSE, "" },
    { OTVDM_OPT_WINE_DEBUG,               OTVDM_ENV_WINE_DEBUG,               OTVDM_COMPAT_ENV_WINE_DEBUG, OPT_STRING,     0,       0,       FALSE, FALSE, "" },
    { OTVDM_OPT_WINE_DEBUG_LOG,           OTVDM_ENV_WINE_DEBUG_LOG,           NULL,                       OPT_STRING,      0,       0,       FALSE, FALSE, "" },
    { OTVDM_OPT_ISO,                      OTVDM_ENV_ISO,                      NULL,                       OPT_STRING,      0,       0,       FALSE, FALSE, "" },
    { OTVDM_OPT_UNMOUNT_ISO,              OTVDM_ENV_UNMOUNT_ISO,              NULL,                       OPT_BOOL,        0,       1,       FALSE, FALSE, "" },
};

static BOOL init = FALSE;
static CRITICAL_SECTION critical_section;
static CHAR otvdm_ini_path[MAX_PATH];
static CHAR app_ini_path[MAX_PATH];
static CHAR explicit_ini_path[MAX_PATH];
static CHAR cli_iso_entries[OTVDM_MAX_ISOS][MAX_PATH];
static int cli_iso_count = 0;

DWORD WINAPI krnl386_get_config_string(LPCSTR appname, LPCSTR keyname, LPCSTR def, LPSTR ret, DWORD size);
DWORD WINAPI krnl386_get_config_int(LPCSTR appname, LPCSTR keyname, INT def);

static void ensure_init(void)
{
    if (init)
        return;
    init = TRUE;
    InitializeCriticalSection(&critical_section);
    EnterCriticalSection(&critical_section);
    DWORD filename_len = GetModuleFileNameA(GetModuleHandleA(NULL), otvdm_ini_path, MAX_PATH);
    if (filename_len > 0)
    {
        CHAR ininame[] = "otvdm.ini";
        LPSTR last = strrchr(otvdm_ini_path, '\\');
        if (last && (size_t)(last + 1 - otvdm_ini_path) + sizeof(ininame) <= MAX_PATH)
            memcpy(last + 1, ininame, sizeof(ininame));
        else
            otvdm_ini_path[0] = '\0';
    }
    LeaveCriticalSection(&critical_section);
}

static OTVDM_OPTION_DEF *find_option(const char *name)
{
    for (size_t i = 0; i < _countof(option_defs); i++)
    {
        if (!_stricmp(option_defs[i].name, name))
            return &option_defs[i];
    }
    return NULL;
}

static BOOL parse_bool_value(const char *val, BOOL *out)
{
    if (!_stricmp(val, "1") || !_stricmp(val, "true") || !_stricmp(val, "yes") || !_stricmp(val, "on"))
    {
        *out = TRUE;
        return TRUE;
    }
    if (!_stricmp(val, "0") || !_stricmp(val, "false") || !_stricmp(val, "no") || !_stricmp(val, "off"))
    {
        *out = FALSE;
        return TRUE;
    }
    return FALSE;
}

static BOOL parse_int_value(const char *val, int *out)
{
    char *end = NULL;
    long parsed;
    if (!val || !val[0])
        return FALSE;
    parsed = strtol(val, &end, 10);
    if (end == val || *end != '\0' || parsed < INT_MIN || parsed > INT_MAX)
        return FALSE;
    *out = (int)parsed;
    return TRUE;
}

static BOOL is_valid_version_string(const char *val)
{
    const char *p = val;
    if (!val || !val[0])
        return TRUE;
    if (!isdigit((unsigned char)*p))
        return FALSE;
    while (isdigit((unsigned char)*p))
        p++;
    if (*p != '.')
        return FALSE;
    p++;
    if (!isdigit((unsigned char)*p))
        return FALSE;
    while (isdigit((unsigned char)*p))
        p++;
    return *p == '\0';
}

static BOOL is_valid_window_mode(const char *val)
{
    static const char *const modes[] = {
        "default", "normal", "minimized", "maximized", "fullscreen", "minnoactive", "noactive"
    };
    for (size_t i = 0; i < _countof(modes); i++)
    {
        if (!_stricmp(val, modes[i]))
            return TRUE;
    }
    return FALSE;
}

static BOOL file_exists_regular(const char *path)
{
    DWORD attrs = GetFileAttributesA(path);
    return (attrs != INVALID_FILE_ATTRIBUTES) && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

static BOOL read_ini_if_present(const char *ini_path, LPCSTR appname, LPCSTR keyname, LPSTR out, DWORD size)
{
    static const char sentinel[] = "__OTVDM_UNSET_SENTINEL__";
    char buf[MAX_PATH];
    if (!ini_path || !ini_path[0] || !file_exists_regular(ini_path))
        return FALSE;
    GetPrivateProfileStringA(appname, keyname, sentinel, buf, sizeof(buf), ini_path);
    if (!strcmp(buf, sentinel))
        return FALSE;
    snprintf(out, size, "%s", buf);
    return TRUE;
}

/*
 * Precedence (highest -> lowest):
 * 1. CLI option
 * 2. Environment variable (OTVDM_<OPTION>, plus compat env var if defined)
 * 3. Explicit INI (-ini=<file> or OTVDM_INI=<file>)
 * 4. Program directory otvdm.ini
 * 5. Global otvdm.ini (next to otvdm.exe)
 */
static BOOL resolve_option_value(const OTVDM_OPTION_DEF *opt, char *out, DWORD size, const char **source_out)
{
    char env_buf[MAX_PATH];
    DWORD len;

    if (opt->cli_set)
    {
        snprintf(out, size, "%s", opt->cli_value);
        if (source_out) *source_out = "command line";
        return TRUE;
    }

    len = GetEnvironmentVariableA(opt->env_name, env_buf, sizeof(env_buf));
    if (len > 0 && len < sizeof(env_buf))
    {
        snprintf(out, size, "%s", env_buf);
        if (source_out) *source_out = opt->env_name;
        return TRUE;
    }

    if (opt->compat_env_name)
    {
        len = GetEnvironmentVariableA(opt->compat_env_name, env_buf, sizeof(env_buf));
        if (len > 0 && len < sizeof(env_buf))
        {
            snprintf(out, size, "%s", env_buf);
            if (source_out) *source_out = opt->compat_env_name;
            return TRUE;
        }
    }

    if (read_ini_if_present(explicit_ini_path, "otvdm", opt->name, out, size))
    {
        if (source_out) *source_out = explicit_ini_path;
        return TRUE;
    }
    if (read_ini_if_present(app_ini_path, "otvdm", opt->name, out, size))
    {
        if (source_out) *source_out = app_ini_path;
        return TRUE;
    }
    if (read_ini_if_present(otvdm_ini_path, "otvdm", opt->name, out, size))
    {
        if (source_out) *source_out = otvdm_ini_path;
        return TRUE;
    }

    return FALSE;
}

static void set_app_ini_from_dir(const char *dir)
{
    app_ini_path[0] = '\0';
    if (!dir || !dir[0])
        return;
    PathCombineA(app_ini_path, dir, OTVDM_DEFAULT_INI_FILE);
    if (!_stricmp(app_ini_path, otvdm_ini_path))
        app_ini_path[0] = '\0';
}

static void set_app_ini_from_target(const char *target)
{
    char resolved[MAX_PATH];
    char *last_sep;
    app_ini_path[0] = '\0';
    if (!target || !target[0])
        return;

    if (!SearchPathA(".", target, ".exe", sizeof(resolved), resolved, NULL) &&
        !SearchPathA(".", target, ".com", sizeof(resolved), resolved, NULL) &&
        !SearchPathA(NULL, target, ".exe", sizeof(resolved), resolved, NULL) &&
        !SearchPathA(NULL, target, ".com", sizeof(resolved), resolved, NULL))
    {
        if (!GetFullPathNameA(target, sizeof(resolved), resolved, NULL))
            return;
    }

    last_sep = strrchr(resolved, '\\');
    if (!last_sep)
        last_sep = strrchr(resolved, '/');
    if (!last_sep)
        return;
    *last_sep = '\0';
    set_app_ini_from_dir(resolved);
}

static BOOL parse_iso_spec(const char *raw, const char *source, char *iso_path, DWORD iso_path_size, char *drive_letter, char *errbuf, DWORD errbuf_size)
{
    char file_part[MAX_PATH];
    const char *comma;

    if (iso_path && iso_path_size > 0) iso_path[0] = '\0';
    if (drive_letter) *drive_letter = '\0';
    if (!raw || !raw[0])
        return TRUE;

    comma = strrchr(raw, ',');
    if (comma)
    {
        size_t file_len = (size_t)(comma - raw);
        const char *drv = comma + 1;
        while (*drv == ' ' || *drv == '\t')
            drv++;
        if (!drv[0])
        {
            if (errbuf) snprintf(errbuf, errbuf_size, "Empty drive letter after ',' in ISO option '%s'.", raw);
            return FALSE;
        }
        if (!isalpha((unsigned char)drv[0]) ||
            !(drv[1] == '\0' || (drv[1] == ':' && (drv[2] == '\0' || (drv[2] == '\\' && drv[3] == '\0')))))
        {
            if (errbuf) snprintf(errbuf, errbuf_size, "Invalid drive letter '%s' in ISO option (expected e.g. E or E:).", drv);
            return FALSE;
        }
        if (drive_letter)
            *drive_letter = (char)toupper((unsigned char)drv[0]);
        if (file_len == 0 || file_len >= sizeof(file_part))
        {
            if (errbuf) snprintf(errbuf, errbuf_size, "Invalid ISO file path in '%s'.", raw);
            return FALSE;
        }
        memcpy(file_part, raw, file_len);
        file_part[file_len] = '\0';
    }
    else
    {
        snprintf(file_part, sizeof(file_part), "%s", raw);
    }

    StrTrimA(file_part, " \t");
    PathUnquoteSpacesA(file_part);
    StrTrimA(file_part, " \t");

    if (!file_part[0])
    {
        if (errbuf) snprintf(errbuf, errbuf_size, "ISO option requires a file path.");
        return FALSE;
    }

    if (PathIsRelativeA(file_part) && source &&
        (!strcmp(source, explicit_ini_path) || !strcmp(source, app_ini_path) || !strcmp(source, otvdm_ini_path)))
    {
        char base_dir[MAX_PATH];
        snprintf(base_dir, sizeof(base_dir), "%s", source);
        PathRemoveFileSpecA(base_dir);
        PathCombineA(iso_path, base_dir, file_part);
    }
    else
    {
        GetFullPathNameA(file_part, iso_path_size, iso_path, NULL);
    }

    if (!file_exists_regular(iso_path))
    {
        if (errbuf) snprintf(errbuf, errbuf_size, "ISO file not found: '%s'.", iso_path);
        return FALSE;
    }

    return TRUE;
}

static int collect_iso_specs(char out_specs[OTVDM_MAX_ISOS][MAX_PATH], const char *sources[OTVDM_MAX_ISOS], char *errbuf, DWORD errbuf_size)
{
    int count = 0;
    if (cli_iso_count > 0)
    {
        for (int i = 0; i < cli_iso_count; i++)
        {
            const char *p = cli_iso_entries[i];
            while (*p)
            {
                const char *semi = strchr(p, ';');
                size_t len = semi ? (size_t)(semi - p) : strlen(p);
                while (len > 0 && (*p == ' ' || *p == '\t')) { p++; len--; }
                while (len > 0 && (p[len - 1] == ' ' || p[len - 1] == '\t')) len--;
                if (len > 0)
                {
                    if (count >= OTVDM_MAX_ISOS)
                    {
                        if (errbuf) snprintf(errbuf, errbuf_size, "Too many ISOs specified (maximum is %d).", OTVDM_MAX_ISOS);
                        return -1;
                    }
                    if (len >= MAX_PATH) len = MAX_PATH - 1;
                    memcpy(out_specs[count], p, len);
                    out_specs[count][len] = '\0';
                    if (sources) sources[count] = "command line";
                    count++;
                }
                if (!semi) break;
                p = semi + 1;
            }
        }
        return count;
    }

    const OTVDM_OPTION_DEF *opt = find_option(OTVDM_OPT_ISO);
    if (!opt) return 0;

    char raw_lines[OTVDM_MAX_ISOS][MAX_PATH * 4];
    int raw_count = 0;
    const char *source = NULL;

    if (opt->cli_set)
    {
        snprintf(raw_lines[0], sizeof(raw_lines[0]), "%s", opt->cli_value);
        raw_count = 1;
        source = "command line";
    }
    else
    {
        char env_buf[MAX_PATH * 4];
        DWORD len = GetEnvironmentVariableA(opt->env_name, env_buf, sizeof(env_buf));
        if (len > 0 && len < sizeof(env_buf))
        {
            snprintf(raw_lines[0], sizeof(raw_lines[0]), "%s", env_buf);
            raw_count = 1;
            source = opt->env_name;
        }
        else
        {
            const char *inis[3] = { explicit_ini_path, app_ini_path, otvdm_ini_path };
            for (int ii = 0; ii < 3 && raw_count == 0; ii++)
            {
                const char *ini_path = inis[ii];
                FILE *fp;
                char line[MAX_PATH * 4];
                BOOL in_otvdm = FALSE;
                if (!ini_path || !ini_path[0]) continue;
                fp = fopen(ini_path, "r");
                if (!fp) continue;
                while (fgets(line, sizeof(line), fp))
                {
                    char *s = line;
                    char *eq;
                    char *end;
                    while (*s == ' ' || *s == '\t') s++;
                    if (*s == ';' || *s == '#' || *s == '\r' || *s == '\n' || !*s) continue;
                    if (*s == '[')
                    {
                        char *rb = strchr(s + 1, ']');
                        if (rb)
                        {
                            *rb = '\0';
                            in_otvdm = (!_stricmp(s + 1, "otvdm"));
                        }
                        continue;
                    }
                    if (!in_otvdm) continue;
                    eq = strchr(s, '=');
                    if (!eq) continue;
                    end = eq;
                    while (end > s && (end[-1] == ' ' || end[-1] == '\t')) end--;
                    if ((size_t)(end - s) == strlen(OTVDM_OPT_ISO) && !_strnicmp(s, OTVDM_OPT_ISO, strlen(OTVDM_OPT_ISO)))
                    {
                        char *val = eq + 1;
                        size_t vlen = strlen(val);
                        while (vlen > 0 && (val[vlen - 1] == '\r' || val[vlen - 1] == '\n' || val[vlen - 1] == ' ' || val[vlen - 1] == '\t'))
                            val[--vlen] = '\0';
                        while (*val == ' ' || *val == '\t') val++;
                        if (*val && raw_count < OTVDM_MAX_ISOS)
                        {
                            snprintf(raw_lines[raw_count], sizeof(raw_lines[raw_count]), "%s", val);
                            raw_count++;
                            source = ini_path;
                        }
                    }
                }
                fclose(fp);
            }
        }
    }

    for (int ri = 0; ri < raw_count; ri++)
    {
        const char *p = raw_lines[ri];
        while (*p)
        {
            const char *semi = strchr(p, ';');
            size_t len = semi ? (size_t)(semi - p) : strlen(p);
            while (len > 0 && (*p == ' ' || *p == '\t')) { p++; len--; }
            while (len > 0 && (p[len - 1] == ' ' || p[len - 1] == '\t')) len--;
            if (len > 0)
            {
                if (count >= OTVDM_MAX_ISOS)
                {
                    if (errbuf) snprintf(errbuf, errbuf_size, "Too many ISOs specified (maximum is %d).", OTVDM_MAX_ISOS);
                    return -1;
                }
                if (len >= MAX_PATH) len = MAX_PATH - 1;
                memcpy(out_specs[count], p, len);
                out_specs[count][len] = '\0';
                if (sources) sources[count] = source;
                count++;
            }
            if (!semi) break;
            p = semi + 1;
        }
    }
    return count;
}

static BOOL validate_all_options(char *errbuf, DWORD errbuf_size)
{
    BOOL antialias_set = FALSE;
    BOOL antialias_val = FALSE;
    BOOL font_qual_set = FALSE;
    int font_qual_val = -1;

    for (size_t i = 0; i < _countof(option_defs); i++)
    {
        const OTVDM_OPTION_DEF *opt = &option_defs[i];
        char val[MAX_PATH];
        const char *source = NULL;
        if (!resolve_option_value(opt, val, sizeof(val), &source))
            continue;

        switch (opt->type)
        {
        case OPT_BOOL:
        {
            BOOL bval = FALSE;
            if (!parse_bool_value(val, &bval))
            {
                snprintf(errbuf, errbuf_size,
                    "Invalid boolean value '%s' for %s (from %s). Expected 0/1, true/false, yes/no.",
                    val, opt->name, source);
                return FALSE;
            }
            if (!_stricmp(opt->name, OTVDM_OPT_ENABLE_FONT_ANTIALIAS))
            {
                antialias_set = TRUE;
                antialias_val = bval;
            }
            break;
        }
        case OPT_INT:
        {
            int ival = 0;
            if (!parse_int_value(val, &ival) || ival < opt->min_int || ival > opt->max_int)
            {
                if (opt->max_int == INT_MAX)
                    snprintf(errbuf, errbuf_size,
                        "Invalid integer value '%s' for %s (from %s). Expected >= %d.",
                        val, opt->name, source, opt->min_int);
                else
                    snprintf(errbuf, errbuf_size,
                        "Invalid integer value '%s' for %s (from %s). Expected %d..%d.",
                        val, opt->name, source, opt->min_int, opt->max_int);
                return FALSE;
            }
            if (!_stricmp(opt->name, OTVDM_OPT_FORCE_FONT_QUALITY))
            {
                font_qual_set = TRUE;
                font_qual_val = ival;
            }
            break;
        }
        case OPT_VERSION:
            if (!is_valid_version_string(val))
            {
                snprintf(errbuf, errbuf_size,
                    "Invalid version '%s' for %s (from %s). Expected major.minor (e.g. 3.1 or 8.0).",
                    val, opt->name, source);
                return FALSE;
            }
            break;
        case OPT_WINDOW_MODE:
            if (!is_valid_window_mode(val))
            {
                snprintf(errbuf, errbuf_size,
                    "Invalid WindowMode '%s' (from %s). Expected default, normal, minimized, maximized, fullscreen, minnoactive, or noactive.",
                    val, source);
                return FALSE;
            }
            break;
        case OPT_STRING:
            break;
        }
    }

    if (antialias_set && antialias_val && font_qual_set && font_qual_val != -1 && font_qual_val != 3)
    {
        snprintf(errbuf, errbuf_size,
            "Contradictory options: EnableFontAntialias=1 forces ForceFontQuality=3 (non-antialiased), which conflicts with ForceFontQuality=%d.",
            font_qual_val);
        return FALSE;
    }

    {
        char specs[OTVDM_MAX_ISOS][MAX_PATH];
        const char *sources[OTVDM_MAX_ISOS];
        BOOL used_drives[26] = { FALSE };
        int count = collect_iso_specs(specs, sources, errbuf, errbuf_size);
        if (count < 0)
            return FALSE;
        for (int i = 0; i < count; i++)
        {
            char iso_path[MAX_PATH];
            char drv = '\0';
            if (!parse_iso_spec(specs[i], sources[i], iso_path, sizeof(iso_path), &drv, errbuf, errbuf_size))
                return FALSE;
            if (drv >= 'A' && drv <= 'Z')
            {
                if (used_drives[drv - 'A'])
                {
                    snprintf(errbuf, errbuf_size,
                        "Conflicting ISO options: drive letter %c: is assigned to more than one ISO.",
                        drv);
                    return FALSE;
                }
                used_drives[drv - 'A'] = TRUE;
            }
        }
    }

    return TRUE;
}

BOOL WINAPI krnl386_init_config(int *argc_ptr, char ***argv_ptr, char *errbuf, DWORD errbuf_size)
{
    int argc = argc_ptr ? *argc_ptr : 0;
    char **argv = argv_ptr ? *argv_ptr : NULL;
    char cli_ini[MAX_PATH] = "";
    char env_ini[MAX_PATH] = "";
    int first_non_opt = 1;

    ensure_init();
    if (errbuf && errbuf_size > 0)
        errbuf[0] = '\0';

    explicit_ini_path[0] = '\0';
    app_ini_path[0] = '\0';
    cli_iso_count = 0;
    for (size_t i = 0; i < _countof(option_defs); i++)
    {
        option_defs[i].cli_set = FALSE;
        option_defs[i].cli_negated = FALSE;
        option_defs[i].cli_value[0] = '\0';
    }

    if (argv && argc > 1)
    {
        int i = 1;
        while (i < argc && argv[i] && argv[i][0] == '-')
        {
            const char *arg = argv[i];
            if (!strcmp(arg, "--app-name"))
                break;

            if (arg[1] == '-')
            {
                snprintf(errbuf, errbuf_size,
                    "Unsupported double-dash option '%s'. Only single-dash options (-option or -no<option>) are supported.",
                    arg);
                return FALSE;
            }
            if (arg[1] == '\0')
            {
                snprintf(errbuf, errbuf_size, "Invalid empty option '-'.");
                return FALSE;
            }

            const char *body = arg + 1;
            const char *eq = strchr(body, '=');
            char key[128];
            const char *val = eq ? eq + 1 : NULL;
            size_t key_len = eq ? (size_t)(eq - body) : strlen(body);
            if (key_len == 0 || key_len >= sizeof(key))
            {
                snprintf(errbuf, errbuf_size, "Invalid command-line option '%s'.", arg);
                return FALSE;
            }
            memcpy(key, body, key_len);
            key[key_len] = '\0';

            if (!_stricmp(key, OTVDM_OPT_INI))
            {
                if (!val || !val[0])
                {
                    snprintf(errbuf, errbuf_size, "Option -ini requires a file path (-ini=<file>).");
                    return FALSE;
                }
                snprintf(cli_ini, sizeof(cli_ini), "%s", val);
            }
            else if (!val && !_strnicmp(key, "no", 2) && find_option(key + 2))
            {
                OTVDM_OPTION_DEF *opt = find_option(key + 2);
                if (opt->type != OPT_BOOL)
                {
                    snprintf(errbuf, errbuf_size,
                        "Option '-%s' is invalid: -no<option> is only supported for boolean options.",
                        key);
                    return FALSE;
                }
                if (opt->cli_set && !opt->cli_negated && strcmp(opt->cli_value, "0") != 0)
                {
                    snprintf(errbuf, errbuf_size,
                        "Contradictory command-line options: %s cannot be both enabled and disabled (-%s).",
                        opt->name, key);
                    return FALSE;
                }
                opt->cli_set = TRUE;
                opt->cli_negated = TRUE;
                snprintf(opt->cli_value, sizeof(opt->cli_value), "0");
            }
            else
            {
                OTVDM_OPTION_DEF *opt = find_option(key);
                if (!opt)
                {
                    snprintf(errbuf, errbuf_size, "Unknown command-line option '-%s'.", key);
                    return FALSE;
                }
                if (!val)
                {
                    if (opt->type != OPT_BOOL)
                    {
                        snprintf(errbuf, errbuf_size,
                            "Option '-%s' requires a value (-%s=<value>).",
                            opt->name, opt->name);
                        return FALSE;
                    }
                    if (opt->cli_set && (opt->cli_negated || strcmp(opt->cli_value, "1") != 0))
                    {
                        snprintf(errbuf, errbuf_size,
                            "Contradictory command-line options: %s cannot be both enabled and disabled.",
                            opt->name);
                        return FALSE;
                    }
                    opt->cli_set = TRUE;
                    opt->cli_negated = FALSE;
                    snprintf(opt->cli_value, sizeof(opt->cli_value), "1");
                }
                else
                {
                    if (opt->type == OPT_BOOL)
                    {
                        BOOL bval = FALSE;
                        if (!parse_bool_value(val, &bval))
                        {
                            snprintf(errbuf, errbuf_size,
                                "Invalid boolean value '%s' for -%s (expected 0/1, true/false, yes/no).",
                                val, opt->name);
                            return FALSE;
                        }
                        const char *norm = bval ? "1" : "0";
                        if (opt->cli_set && strcmp(opt->cli_value, norm) != 0)
                        {
                            snprintf(errbuf, errbuf_size,
                                "Contradictory command-line options for -%s.",
                                opt->name);
                            return FALSE;
                        }
                        opt->cli_set = TRUE;
                        opt->cli_negated = !bval;
                        snprintf(opt->cli_value, sizeof(opt->cli_value), "%s", norm);
                    }
                    else if (!_stricmp(opt->name, OTVDM_OPT_ISO))
                    {
                        if (cli_iso_count >= OTVDM_MAX_ISOS)
                        {
                            snprintf(errbuf, errbuf_size, "Too many -ISO options specified (maximum is %d).", OTVDM_MAX_ISOS);
                            return FALSE;
                        }
                        snprintf(cli_iso_entries[cli_iso_count++], MAX_PATH, "%s", val);
                        opt->cli_set = TRUE;
                        opt->cli_negated = FALSE;
                        snprintf(opt->cli_value, sizeof(opt->cli_value), "%s", val);
                    }
                    else
                    {
                        opt->cli_set = TRUE;
                        opt->cli_negated = FALSE;
                        snprintf(opt->cli_value, sizeof(opt->cli_value), "%s", val);
                    }
                }
            }
            i++;
        }
        first_non_opt = i;

        /* Strip consumed otvdm CLI options so argv[1] is the target executable or --app-name */
        if (first_non_opt > 1)
        {
            int shift = first_non_opt - 1;
            for (int j = 1; j + shift <= argc; j++)
                argv[j] = argv[j + shift];
            argc -= shift;
            *argc_ptr = argc;
        }
    }

    if (cli_ini[0])
    {
        if (!GetFullPathNameA(cli_ini, sizeof(explicit_ini_path), explicit_ini_path, NULL) ||
            !file_exists_regular(explicit_ini_path))
        {
            snprintf(errbuf, errbuf_size, "Specified -ini file not found: '%s'.", cli_ini);
            return FALSE;
        }
    }
    else
    {
        DWORD elen = GetEnvironmentVariableA(OTVDM_ENV_INI, env_ini, sizeof(env_ini));
        if (elen > 0 && elen < sizeof(env_ini))
        {
            if (!GetFullPathNameA(env_ini, sizeof(explicit_ini_path), explicit_ini_path, NULL) ||
                !file_exists_regular(explicit_ini_path))
            {
                snprintf(errbuf, errbuf_size, "OTVDM_INI file not found: '%s'.", env_ini);
                return FALSE;
            }
        }
    }

    if (argv && argc > 1)
    {
        const char *target = (!strcmp(argv[1], "--app-name") && argc > 2) ? argv[2] : argv[1];
        set_app_ini_from_target(target);
        if (!app_ini_path[0] || !file_exists_regular(app_ini_path))
        {
            char cwd[MAX_PATH];
            DWORD clen = GetCurrentDirectoryA(sizeof(cwd), cwd);
            if (clen > 0 && clen < sizeof(cwd))
                set_app_ini_from_dir(cwd);
        }
    }
    else
    {
        char cwd[MAX_PATH];
        DWORD clen = GetCurrentDirectoryA(sizeof(cwd), cwd);
        if (clen > 0 && clen < sizeof(cwd))
            set_app_ini_from_dir(cwd);
    }

    if (!validate_all_options(errbuf, errbuf_size))
        return FALSE;

    {
        void krnl386_reset_redirect_dirs(void);
        krnl386_reset_redirect_dirs();
    }

    /* Propagate resolved WineDebug into WINEDEBUG before libwine initializes debug logging */
    {
        const OTVDM_OPTION_DEF *wdbg_opt = find_option(OTVDM_OPT_WINE_DEBUG);
        char wdbg_val[MAX_PATH];
        if (wdbg_opt && resolve_option_value(wdbg_opt, wdbg_val, sizeof(wdbg_val), NULL) && wdbg_val[0])
        {
            SetEnvironmentVariableA(OTVDM_COMPAT_ENV_WINE_DEBUG, wdbg_val);
            _putenv_s(OTVDM_COMPAT_ENV_WINE_DEBUG, wdbg_val);
            __wine_dbg_reinit();
        }
    }

    return TRUE;
}

DWORD WINAPI krnl386_get_config_string(LPCSTR appname, LPCSTR keyname, LPCSTR def, LPSTR ret, DWORD size)
{
    ensure_init();
    EnterCriticalSection(&critical_section);

    if (appname && !_stricmp(appname, OTVDM_CFG_SECTION) && keyname)
    {
        const OTVDM_OPTION_DEF *opt = find_option(keyname);
        if (opt)
        {
            char val[MAX_PATH];
            if (resolve_option_value(opt, val, sizeof(val), NULL))
            {
                DWORD len = (DWORD)snprintf(ret, size, "%s", val);
                LeaveCriticalSection(&critical_section);
                return (len < size) ? len : (size ? size - 1 : 0);
            }
            DWORD len = (DWORD)snprintf(ret, size, "%s", def ? def : "");
            LeaveCriticalSection(&critical_section);
            return (len < size) ? len : (size ? size - 1 : 0);
        }
    }

    DWORD result = 0;
    const char *inis[3] = { explicit_ini_path, app_ini_path, otvdm_ini_path };
    if (!keyname)
    {
        for (size_t i = 0; i < _countof(inis); i++)
        {
            if (inis[i][0] && file_exists_regular(inis[i]))
            {
                result = GetPrivateProfileStringA(appname, NULL, def, ret, size, inis[i]);
                if (result > 0)
                {
                    LeaveCriticalSection(&critical_section);
                    return result;
                }
            }
        }
        if (size > 0)
            ret[0] = '\0';
        LeaveCriticalSection(&critical_section);
        return 0;
    }

    for (size_t i = 0; i < _countof(inis); i++)
    {
        char val[MAX_PATH];
        if (read_ini_if_present(inis[i], appname, keyname, val, sizeof(val)))
        {
            DWORD len = (DWORD)snprintf(ret, size, "%s", val);
            LeaveCriticalSection(&critical_section);
            return (len < size) ? len : (size ? size - 1 : 0);
        }
    }

    DWORD len = (DWORD)snprintf(ret, size, "%s", def ? def : "");
    LeaveCriticalSection(&critical_section);
    return (len < size) ? len : (size ? size - 1 : 0);
}

DWORD WINAPI krnl386_get_config_dir_path(LPCSTR keyname, LPCSTR def, LPSTR ret, DWORD size)
{
    char val[MAX_PATH] = "";
    const char *source = NULL;
    const OTVDM_OPTION_DEF *opt;

    ensure_init();
    EnterCriticalSection(&critical_section);

    opt = keyname ? find_option(keyname) : NULL;
    if (!opt || !resolve_option_value(opt, val, sizeof(val), &source))
    {
        snprintf(val, sizeof(val), "%s", def ? def : "");
        source = otvdm_ini_path;
    }

    if (!val[0])
    {
        if (size > 0) ret[0] = '\0';
        LeaveCriticalSection(&critical_section);
        return 0;
    }

    if (strchr(val, '%'))
    {
        char exp_val[MAX_PATH] = "";
        DWORD exp_len = ExpandEnvironmentStringsA(val, exp_val, sizeof(exp_val));
        if (exp_len > 0 && exp_len < sizeof(exp_val))
        {
            snprintf(val, sizeof(val), "%s", exp_val);
        }
        if (!_stricmp(val, "%windir%"))
        {
            char win_dir[MAX_PATH] = "";
            if (GetWindowsDirectoryA(win_dir, sizeof(win_dir)) > 0)
            {
                snprintf(val, sizeof(val), "%s", win_dir);
            }
        }
    }

    if (!PathIsRelativeA(val))
    {
        GetFullPathNameA(val, size, ret, NULL);
    }
    else if (source && (!strcmp(source, explicit_ini_path) || !strcmp(source, app_ini_path) || !strcmp(source, otvdm_ini_path)))
    {
        char base_dir[MAX_PATH];
        char combined[MAX_PATH];
        snprintf(base_dir, sizeof(base_dir), "%s", source);
        PathRemoveFileSpecA(base_dir);
        PathCombineA(combined, base_dir, val);
        GetFullPathNameA(combined, size, ret, NULL);
    }
    else
    {
        GetFullPathNameA(val, size, ret, NULL);
    }

    LeaveCriticalSection(&critical_section);
    return (DWORD)strlen(ret);
}

DWORD WINAPI krnl386_get_windir_program(LPCSTR exe_name, LPSTR ret, DWORD size)
{
    char val[MAX_PATH] = "";
    char key[MAX_PATH] = "";

    if (!exe_name || !exe_name[0] || !ret || size == 0)
        return 0;

    ret[0] = '\0';
    snprintf(key, sizeof(key), "%s", exe_name);
    if (!krnl386_get_config_string("WinDirPrograms", key, "", val, sizeof(val)))
    {
        if (!strchr(key, '.') && strlen(key) + 4 < sizeof(key))
        {
            strcat(key, ".exe");
            krnl386_get_config_string("WinDirPrograms", key, "", val, sizeof(val));
        }
    }
    if (!val[0])
        return 0;

    if (strchr(val, '%'))
    {
        char exp_val[MAX_PATH] = "";
        DWORD exp_len = ExpandEnvironmentStringsA(val, exp_val, sizeof(exp_val));
        if (exp_len > 0 && exp_len < sizeof(exp_val))
            snprintf(val, sizeof(val), "%s", exp_val);
    }

    if (PathIsRelativeA(val))
    {
        char otvdm_dir[MAX_PATH] = "";
        char combined[MAX_PATH] = "";
        if (GetModuleFileNameA(NULL, otvdm_dir, sizeof(otvdm_dir)) > 0)
        {
            PathRemoveFileSpecA(otvdm_dir);
            PathCombineA(combined, otvdm_dir, val);
            GetFullPathNameA(combined, size, ret, NULL);
            return (DWORD)strlen(ret);
        }
    }

    GetFullPathNameA(val, size, ret, NULL);
    return (DWORD)strlen(ret);
}

BOOL WINAPI krnl386_resolve_windir_program(LPCSTR name, LPSTR resolved, DWORD resolved_size)
{
    const char *GetRedirectWindowsDir(void);
    if (!name || !name[0] || !resolved || resolved_size == 0)
        return FALSE;

    const char *win_dir = GetRedirectWindowsDir();
    BOOL allow_fallback = !strchr(name, '\\') && !strchr(name, '/') && !strchr(name, ':');

    if (!allow_fallback && win_dir && win_dir[0])
    {
        size_t wlen = strlen(win_dir);
        if (!_strnicmp(name, win_dir, wlen) && (name[wlen] == '\\' || name[wlen] == '/'))
        {
            allow_fallback = TRUE;
        }
        else
        {
            char full_name[MAX_PATH] = "";
            char full_win[MAX_PATH] = "";
            if (GetFullPathNameA(name, sizeof(full_name), full_name, NULL) > 0 &&
                GetFullPathNameA(win_dir, sizeof(full_win), full_win, NULL) > 0)
            {
                size_t fwlen = strlen(full_win);
                if (!_strnicmp(full_name, full_win, fwlen) && (full_name[fwlen] == '\\' || full_name[fwlen] == '/'))
                    allow_fallback = TRUE;
            }
        }
    }

    if (!allow_fallback)
        return FALSE;

    const char *fname = PathFindFileNameA(name);
    if (!fname || !fname[0])
        return FALSE;

    char exe_name[MAX_PATH] = "";
    snprintf(exe_name, sizeof(exe_name), "%s", fname);
    if (!strchr(exe_name, '.') && strlen(exe_name) + 4 < sizeof(exe_name))
        strcat(exe_name, ".exe");

    if (krnl386_get_windir_program(exe_name, resolved, resolved_size) > 0 &&
        GetFileAttributesA(resolved) != INVALID_FILE_ATTRIBUTES)
    {
        return TRUE;
    }

    char otvdm_dir[MAX_PATH] = "";
    if (GetModuleFileNameA(NULL, otvdm_dir, sizeof(otvdm_dir)) > 0)
    {
        PathRemoveFileSpecA(otvdm_dir);
        char cand[MAX_PATH] = "";
        snprintf(cand, sizeof(cand), "%s\\WINDOWS\\%s", otvdm_dir, exe_name);
        if (GetFileAttributesA(cand) != INVALID_FILE_ATTRIBUTES)
        {
            snprintf(resolved, resolved_size, "%s", cand);
            return TRUE;
        }
        snprintf(cand, sizeof(cand), "%s\\%s", otvdm_dir, exe_name);
        if (GetFileAttributesA(cand) != INVALID_FILE_ATTRIBUTES)
        {
            snprintf(resolved, resolved_size, "%s", cand);
            return TRUE;
        }
    }

    char sys_win[MAX_PATH] = "";
    UINT sys_win_len = GetSystemWindowsDirectoryA(sys_win, sizeof(sys_win));
    if (sys_win_len == 0 || sys_win_len >= sizeof(sys_win))
        sys_win_len = GetWindowsDirectoryA(sys_win, sizeof(sys_win));

    if (sys_win_len > 0 && sys_win_len < sizeof(sys_win))
    {
        char cand[MAX_PATH] = "";
        BOOL is_wow64 = FALSE;
        IsWow64Process(GetCurrentProcess(), &is_wow64);
        if (is_wow64)
        {
            snprintf(cand, sizeof(cand), "%s\\Sysnative\\%s", sys_win, exe_name);
            if (GetFileAttributesA(cand) != INVALID_FILE_ATTRIBUTES)
            {
                snprintf(resolved, resolved_size, "%s", cand);
                return TRUE;
            }
        }
        snprintf(cand, sizeof(cand), "%s\\%s", sys_win, exe_name);
        if (GetFileAttributesA(cand) != INVALID_FILE_ATTRIBUTES)
        {
            snprintf(resolved, resolved_size, "%s", cand);
            return TRUE;
        }
        snprintf(cand, sizeof(cand), "%s\\System32\\%s", sys_win, exe_name);
        if (GetFileAttributesA(cand) != INVALID_FILE_ATTRIBUTES)
        {
            snprintf(resolved, resolved_size, "%s", cand);
            return TRUE;
        }
    }

    return FALSE;
}

INT WINAPI krnl386_get_iso_count(void)
{
    char specs[OTVDM_MAX_ISOS][MAX_PATH];
    int count;
    ensure_init();
    EnterCriticalSection(&critical_section);
    count = collect_iso_specs(specs, NULL, NULL, 0);
    LeaveCriticalSection(&critical_section);
    return (count > 0) ? count : 0;
}

BOOL WINAPI krnl386_get_iso_entry(INT index, LPSTR iso_path, DWORD iso_path_size, CHAR *drive_letter)
{
    char specs[OTVDM_MAX_ISOS][MAX_PATH];
    const char *sources[OTVDM_MAX_ISOS];
    int count;
    BOOL ok = FALSE;

    ensure_init();
    EnterCriticalSection(&critical_section);
    count = collect_iso_specs(specs, sources, NULL, 0);
    if (index >= 0 && index < count)
        ok = parse_iso_spec(specs[index], sources[index], iso_path, iso_path_size, drive_letter, NULL, 0);
    LeaveCriticalSection(&critical_section);
    return ok && iso_path && iso_path[0] != '\0';
}

typedef void (WINAPI *OTVDM_EXIT_CLEANUP_FN)(void);
static OTVDM_EXIT_CLEANUP_FN exit_cleanup_fn = NULL;

void WINAPI krnl386_register_exit_cleanup(OTVDM_EXIT_CLEANUP_FN fn)
{
    exit_cleanup_fn = fn;
}

void krnl386_run_exit_cleanup(void)
{
    if (exit_cleanup_fn)
    {
        OTVDM_EXIT_CLEANUP_FN fn = exit_cleanup_fn;
        exit_cleanup_fn = NULL;
        fn();
    }
}

DWORD WINAPI krnl386_get_config_int(LPCSTR appname, LPCSTR keyname, INT def)
{
    char buf[64];
    char def_buf[32];
    snprintf(def_buf, sizeof(def_buf), "%d", def);
    krnl386_get_config_string(appname, keyname, def_buf, buf, sizeof(buf));
    BOOL bval = FALSE;
    if (parse_bool_value(buf, &bval))
        return (DWORD)(bval ? 1 : 0);
    int ival = def;
    if (parse_int_value(buf, &ival))
        return (DWORD)ival;
    return (DWORD)def;
}

/* Returns: -1 = default (host/app), -3 = fullscreen, or SW_* constant */
INT WINAPI krnl386_get_window_mode(void)
{
    char mode[32];
    krnl386_get_config_string(OTVDM_CFG_SECTION, OTVDM_OPT_WINDOW_MODE, OTVDM_DEFAULT_WINDOW_MODE, mode, sizeof(mode));
    if (!_stricmp(mode, "normal"))      return SW_SHOWNORMAL;
    if (!_stricmp(mode, "minimized"))   return SW_SHOWMINIMIZED;
    if (!_stricmp(mode, "maximized"))   return SW_SHOWMAXIMIZED;
    if (!_stricmp(mode, "fullscreen"))  return -3;
    if (!_stricmp(mode, "minnoactive")) return SW_SHOWMINNOACTIVE;
    if (!_stricmp(mode, "noactive"))    return SW_SHOWNA;
    return -1;
}
