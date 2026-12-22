#pragma once

#include <windows.h>
#include <string>
#include <vector>

#define IDS_APP_TITLE               2001
#define IDS_WIZARD_WELCOME_TITLE    2002
#define IDS_WIZARD_WELCOME_SUB      2003
#define IDS_WIZARD_INSTALL_TITLE    2004
#define IDS_WIZARD_INSTALL_SUB      2005
#define IDS_WIZARD_INI_TITLE        2006
#define IDS_WIZARD_INI_SUB          2007
#define IDS_WIZARD_APPS_TITLE       2008
#define IDS_WIZARD_APPS_SUB         2009
#define IDS_WIZARD_EXEC_TITLE       2010
#define IDS_WIZARD_EXEC_SUB         2011
#define IDS_WIZARD_UNINST_TITLE     2012
#define IDS_WIZARD_UNINST_SUB       2013
#define IDS_STATUS_INSTALLED        2014
#define IDS_STATUS_NOT_INSTALLED    2015
#define IDS_READY                   2016
#define IDS_INSTALL_COMPLETE        2017
#define IDS_UNINSTALL_COMPLETE      2018
#define IDS_RECORDING_ACTIVE        2019
#define IDS_RECORDING_PAUSED        2020
#define IDS_BTN_INSTALL             2021
#define IDS_BTN_FINISHED            2022
#define IDS_BTN_OK                  2023
#define IDS_BTN_CANCEL              2024
#define IDS_BTN_BROWSE              2025
#define IDS_BTN_ADD                 2026
#define IDS_BTN_EDIT                2027
#define IDS_BTN_REMOVE              2028
#define IDS_BTN_MOVE_UP             2029
#define IDS_BTN_MOVE_DOWN           2030
#define IDS_BTN_SAVE                2031
#define IDS_STATUS_DETECTING        2032
#define IDS_BTN_NEXT                2033
#define IDS_STATUS_INSTALLED_VER_DIR 2034
#define IDS_STATUS_INSTALLED_AT      2035
#define IDS_STATUS_NONE_DETECTED     2036
#define IDS_UNINSTALL_TITLE          2037
#define IDS_UNINSTALL_ERROR          2038
#define IDS_STATUS_INSTALLED_VER     2039

#define IDS_DLG_WELCOME_STATUS_GRP  2100
#define IDS_DLG_WELCOME_ACTION      2101
#define IDS_DLG_WELCOME_RAD_INSTALL 2102
#define IDS_DLG_WELCOME_RAD_INI     2103
#define IDS_DLG_WELCOME_RAD_UNINST  2104
#define IDS_DLG_WELCOME_RAD_APPS    2105

#define IDS_DLG_INSTALL_DIR         2110
#define IDS_DLG_INSTALL_OPTS_GRP    2111
#define IDS_DLG_CHK_HIDE_CONSOLE    2112
#define IDS_DLG_CHK_MERGE_INI       2113
#define IDS_DLG_CHK_PRESERVE_WIN    2114
#define IDS_DLG_CHK_SHORTCUTS       2115
#define IDS_DLG_CHK_ASSOC_HLP       2116
#define IDS_DLG_CHK_ASSOC_HLP_NOTE  2117

#define IDS_DLG_INI_CAT             2120
#define IDS_DLG_INI_RESET_CUR       2121
#define IDS_DLG_INI_RESET_CAT       2122
#define IDS_DLG_INI_LOAD            2123
#define IDS_DLG_INI_SAVE            2124
#define IDS_DLG_INI_EDIT_SEL        2125

#define IDS_DLG_EXEC_ADD_APP        2130
#define IDS_DLG_EXEC_LOAD           2131
#define IDS_DLG_EXEC_SAVE           2132
#define IDS_DLG_EXEC_SAVE_LOG       2291
#define IDS_STEP_INSTALL_OTVDM      2133
#define IDS_STEP_UPGRADE_OTVDM      2134
#define IDS_STEP_TEST_16            2135
#define IDS_STEP_INSTALL_PREFIX     2136
#define IDS_WIZARD_INSTALL_PAGE_TITLE 2137

#define IDS_DLG_UNINST_GRP          2140
#define IDS_DLG_UNINST_DEL_FILES    2141

#define IDS_DLG_FIELD_CAP           2150
#define IDS_DLG_FIELD_DEFAULT       2151
#define IDS_DLG_FIELD_DRIVE         2152

#define IDS_DLG_APP_CAP             2160
#define IDS_DLG_APP_NAME            2161
#define IDS_DLG_APP_SRC_TYPE        2162
#define IDS_DLG_APP_RAD_EXE         2163
#define IDS_DLG_APP_RAD_ISO         2164
#define IDS_DLG_APP_SRC_PATH        2165
#define IDS_DLG_APP_ISO_GRP         2166
#define IDS_DLG_APP_ISO_MOUNT       2167
#define IDS_DLG_APP_ISO_COPY        2168
#define IDS_DLG_APP_ISO_TEMP        2169
#define IDS_DLG_APP_AUTORUN         2170
#define IDS_DLG_APP_EXE             2171
#define IDS_DLG_APP_ARGS            2172
#define IDS_DLG_APP_TARGET          2173
#define IDS_DLG_APP_32BIT           2174
#define IDS_DLG_APP_EDIT_INI        2175
#define IDS_DLG_APP_CLEAR_INI       2176
#define IDS_DLG_APP_RECORD          2177
#define IDS_DLG_APP_CLEAR_STEPS     2178
#define IDS_DLG_APP_STEPS_INIT      2179

#define IDS_DLG_REC_CAP             2180
#define IDS_DLG_REC_COUNT_INIT      2181
#define IDS_DLG_REC_PAUSE           2182
#define IDS_DLG_REC_FINISH          2183
#define IDS_DLG_REC_RESUME          2184

#define IDS_DLG_ISO_CAP             2190
#define IDS_DLG_ISO_TEMP            2191
#define IDS_DLG_ISO_CONVERT         2192
#define IDS_DLG_ISO_COPYMODE        2193

#define IDS_DLG_ISOPROG_CAP         2195
#define IDS_DLG_ISOPROG_WORK        2196

#define IDS_ERR_LOAD_INI            2200
#define IDS_ERR_LOAD_INI_TITLE      2201
#define IDS_ERR_ISO_CONV_TITLE      2202
#define IDS_ERR_OTVDM_INST_TITLE    2203
#define IDS_ERR_ISO_TITLE           2204
#define IDS_ERR_REC_NO_EXE          2205
#define IDS_ERR_REC_TITLE           2206
#define IDS_ERR_APP_INI_TITLE       2207
#define IDS_ERR_LAUNCH_TITLE        2208
#define IDS_ERR_LOAD_TITLE          2209
#define IDS_DLG_SAVE_INI_TITLE      2210
#define IDS_DLG_SAVED_INI_MSG       2211
#define IDS_ERR_SAVE_INI_TITLE      2212
#define IDS_ERR_SAVE_INI_MSG        2213
#define IDS_DLG_SAVED_PLAN_MSG      2214
#define IDS_ERR_SAVE_TITLE          2215
#define IDS_ERR_SAVE_PLAN_MSG       2216
#define IDS_ERR_SAVE_PLAN_DETAIL    2217
#define IDS_BROWSE_DIR              2218
#define IDS_BROWSE_ISO_COPY_DIR     2219
#define IDS_BROWSE_APP_TARGET_DIR   2220
#define IDS_BROWSE_OTVDM_DIR        2221
#define IDS_PROMPT_OTVDM_REQ_TITLE  2222
#define IDS_PROMPT_OTVDM_REQ_MSG    2223
#define IDS_DLG_WELCOME_RAD_UNINST_APP 2224
#define IDS_WIZARD_UNINST_APP_TITLE 2225
#define IDS_WIZARD_UNINST_APP_SUB   2226
#define IDS_DLG_UNINST_APP_LIST     2227
#define IDS_DLG_UNINST_APP_BROWSE   2228
#define IDS_DLG_UNINST_APP_FILES    2230
#define IDS_COL_APPLICATION         2232
#define IDS_COL_VERSION             2233
#define IDS_COL_LOCATION            2234
#define IDS_UNINST_APP_NONE         2235
#define IDS_UNINST_APP_COUNT        2236
#define IDS_UNINST_APP_BROWSE_TITLE 2237
#define IDS_ERR_COPY_FILE           2238
#define IDS_UNINST_APP_DONE         2239
#define IDS_UNINST_APP_DONE_DIRS    2240
#define IDS_UNINST_APP_REMOVED      2241
#define IDS_UNINST_APP_REMOVED_DIRS 2242
#define IDS_ERR_LAUNCH_UNINST       2243
#define IDS_EXEC_DONE               2244
#define IDS_EXEC_DONE_RESTART_EXP   2245
#define IDS_INI_CAT_WINDIR_PROGS    2246
#define IDS_INI_ADD_WINDIR_PROG     2247
#define IDS_INI_ADD_PROG_PROMPT     2248
#define IDS_INI_ADD_PROG_TARGET     2249
#define IDS_BTN_UNINSTALL           2250
#define IDS_UNINST_OTVDM_WARN_TITLE 2251
#define IDS_UNINST_OTVDM_NOT_ADDED  2252
#define IDS_UNINST_OTVDM_ADDED_MISSING 2253
#define IDS_UNINST_OTVDM_NO_TARGET  2254
#define IDS_UNINST_OTVDM_NO_ISO     2255
#define IDS_UNINST_OTVDM_NO_PATHS   2256
#define IDS_SCAN_APPS_TITLE         2257
#define IDS_SCAN_APPS_MSG           2258
#define IDS_UNINST_PROTECTED_DIR    2259
#define IDS_UNINST_APP_NOTHING_DONE 2260
#define IDS_UNINST_NOT_16BIT_EXE    2261
#define IDS_UNINST_ADD_WARN2        2262
#define IDS_UNINST_EXEC_WARN1       2263
#define IDS_UNINST_EXEC_WARN2       2264
#define IDS_DLG_WELCOME_RAD_OPEN_OTVDM 2265
#define IDS_DLG_APP_SAVE_OTVDM      2266
#define IDS_CHK_USE_REL_PATHS       2267
#define IDS_DLG_APP_POST_GRP        2268
#define IDS_DLG_APP_POST_EXE        2269
#define IDS_DLG_APP_POST_ARGS       2270
#define IDS_DLG_APP_POST_AUTOCLOSE  2271
#define IDS_BROWSE_POST_EXE         2272
#define IDS_DLG_APP_SCRIPTS_BTN     2273
#define IDS_DLG_SCRIPTS_CAP         2274
#define IDS_DLG_SCRIPTS_POST_GRP    2275
#define IDS_DLG_SCRIPTS_SCRIPT_LBL  2276
#define IDS_DLG_SCRIPTS_SHOW_CON    2277
#define IDS_DLG_SCRIPTS_PRE_GRP     2278
#define IDS_DLG_SCRIPTS_SHOW_CON_UNINST 2279
#define IDS_DLG_SCRIPTS_HELP_GRP    2280
#define IDS_DLG_SCRIPTS_HELP_1      2281
#define IDS_BROWSE_POST_SCRIPT      2282
#define IDS_BROWSE_PRE_UNINST_SCRIPT 2283
#define IDS_DLG_SCRIPTS_HELP_2      2284
#define IDS_DLG_SCRIPTS_HELP_3      2285
#define IDS_DLG_SCRIPTS_HELP_4      2286
#define IDS_DLG_SCRIPTS_HELP_5      2287
#define IDS_DLG_SCRIPTS_HELP_6      2288
#define IDS_DLG_SAVED_LOG_MSG       2289
#define IDS_ERR_SAVE_LOG_MSG        2290

// Applies /lang=<tag> override if provided (or detects user default UI language).
// Enables RTL layout automatically for Hebrew (he-IL) and Arabic (ar-SA).
void InitializeInstallerLanguage(const std::wstring& langTagOverride);

// Loads a localized string from resources with fallback.
std::wstring LoadLocString(UINT id, const wchar_t* fallback = L"");

// Formats a localized string template using Win32 FormatMessageW (%1, %2, ...).
std::wstring FormatLocString(UINT id, const wchar_t* fallback, const std::vector<std::wstring>& args);
