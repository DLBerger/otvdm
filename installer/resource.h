#pragma once

#ifndef IDC_STATIC
#define IDC_STATIC (-1)
#endif

#define IDI_APP_ICON            101
#define IDR_PAYLOAD_ZIP         201

// Wizard Pages
#define IDD_PAGE_WELCOME        301
#define IDD_PAGE_INSTALL_OPTS   302
#define IDD_PAGE_INI_EDITOR     303
#define IDD_PAGE_APPS           304
#define IDD_PAGE_EXECUTE        305
#define IDD_PAGE_UNINSTALL      306
#define IDD_PAGE_UNINSTALL_APP  307

// Modal Dialogs
#define IDD_INI_EDITOR_MODAL    310
#define IDD_APP_EDIT            311
#define IDD_RECORD_STATUS       312
#define IDD_INI_FIELD_EDIT      313
#define IDD_ISO_NONSTANDARD     314
#define IDD_ISO_PROGRESS        315
#define IDD_ADD_WINDIR_PROG     316
#define IDD_SCAN_PROGRESS       317
#define IDD_APP_SCRIPTS         318

// Welcome Page Controls
#define IDC_STATIC_STATUS       1001
#define IDC_RAD_ACTION_INSTALL  1002
#define IDC_RAD_ACTION_INI      1003
#define IDC_RAD_ACTION_APPS     1004
#define IDC_RAD_ACTION_UNINST   1005
#define IDC_RAD_ACTION_PLAY     1006
#define IDC_EDIT_PLAY_FILE      1007
#define IDC_BTN_BROWSE_PLAY     1008
#define IDC_CHK_EDIT_PLAY       1009
#define IDC_RAD_ACTION_UNINST_APP 1010
#define IDC_RAD_ACTION_OPEN_OTVDM 1011

// Install Options Page Controls
#define IDC_EDIT_DIR            1020
#define IDC_BTN_BROWSE          1021
#define IDC_CHK_HIDE_CONSOLE    1022
#define IDC_CHK_MERGE_INI       1023
#define IDC_CHK_PRESERVE_WIN    1024
#define IDC_CHK_SHORTCUTS       1025
#define IDC_CHK_ASSOC_HLP       1026
#define IDC_LBL_ASSOC_HLP_NOTE  1027

// INI Editor Controls (shared by Page 3 & Modal)
#define IDC_COMBO_INI_CAT       1040
#define IDC_LIST_INI_OPTS       1041
#define IDC_BTN_INI_EDIT        1042
#define IDC_BTN_INI_LOAD        1043
#define IDC_BTN_INI_SAVE        1044
#define IDC_BTN_INI_RESET_ALL   1045
#define IDC_BTN_INI_RESET_CUR   1046

// INI Field Sub-Panel Controls
#define IDC_STATIC_FIELD_NAME   1050
#define IDC_EDIT_FIELD_DESC     1051
#define IDC_CHK_INI_DEFAULT     1052
#define IDC_EDIT_INI_VAL        1053
#define IDC_COMBO_INI_VAL       1054
#define IDC_BTN_FIELD_BROWSE    1055

// Apps Queue Page Controls
#define IDC_LIST_APPS           1060
#define IDC_BTN_APP_ADD         1061
#define IDC_BTN_APP_EDIT        1062
#define IDC_BTN_APP_REMOVE      1063
#define IDC_BTN_APP_UP          1064
#define IDC_BTN_APP_DOWN        1065
#define IDC_BTN_APPS_LOAD       1066
#define IDC_BTN_APPS_SAVE       1067

// App Edit Modal Controls
#define IDC_EDIT_APP_NAME       1070
#define IDC_RAD_SRC_EXE         1071
#define IDC_RAD_SRC_ISO         1072
#define IDC_EDIT_SRC_PATH       1073
#define IDC_BTN_BROWSE_SRC      1074
#define IDC_RAD_ISO_MOUNT       1075
#define IDC_RAD_ISO_COPY        1076
#define IDC_EDIT_ISO_COPY_DIR   1077
#define IDC_BTN_BROWSE_ISOCOPY  1078
#define IDC_CHK_ISO_TEMP        1079
#define IDC_CHK_AUTORUN         1080
#define IDC_EDIT_APP_EXE        1081
#define IDC_EDIT_APP_ARGS       1082
#define IDC_EDIT_APP_TARGET     1083
#define IDC_BTN_BROWSE_TARGET   1084
#define IDC_BTN_APP_INI         1085
#define IDC_BTN_APP_RECORD      1086
#define IDC_STATIC_STEPS_INFO   1087
#define IDC_BTN_CLEAR_STEPS     1088
#define IDC_BTN_APP_SAVE_OTVDM  1091
#define IDC_CHK_32BIT_APP       1089
#define IDC_BTN_CLEAR_APP_INI   1095

// Record Status Modal Controls
#define IDC_STATIC_REC_STATE    1090
#define IDC_STATIC_REC_COUNT    1091
#define IDC_STATIC_REC_LAST     1092
#define IDC_BTN_REC_PAUSE       1093
#define IDC_BTN_REC_STOP        1094

// Execute Page Controls
#define IDC_EDIT_SUMMARY        1100
#define IDC_BTN_SAVE_PLAN       1101
#define IDC_BTN_RUN_PLAN        1102
#define IDC_PROGRESS_BAR        1103
#define IDC_EDIT_LOG            1104
#define IDC_BTN_SAVE_LOG        1105
#define IDC_BTN_TEST16          1105
#define IDC_EXEC_STEPS_HOST     1106
#define IDC_BTN_EXEC_ADD_APP    1107
#define IDC_BTN_EXEC_LOAD       1108
#define IDC_BTN_EXEC_CANCEL     1109

// Uninstall Page Controls
#define IDC_STATIC_UNINST_INFO  1120
#define IDC_CHK_DELETE_FILES    1121
#define IDC_STATIC_UNINST_PROG  1123

// Non-standard ISO Modal Controls
#define IDC_STATIC_ISO_WARN     1130
#define IDC_BTN_ISO_TEMP        1131
#define IDC_BTN_ISO_CONVERT     1132
#define IDC_BTN_ISO_COPYMODE    1133
#define IDC_STATIC_ISO_PROG     1134
#define IDC_ISO_PROGRESS_BAR    1135
#define IDC_LIST_FIELD_MULTI    1150
#define IDC_BTN_MULTI_ADD       1151
#define IDC_BTN_MULTI_DEL       1152
#define IDC_BTN_MULTI_UP        1153
#define IDC_BTN_MULTI_DOWN      1154
#define IDC_STATIC_ISO_DRIVE    1155
#define IDC_COMBO_ISO_DRIVE     1156

// Uninstall 16-bit App Page Controls
#define IDC_LIST_UNINST_APPS       1160
#define IDC_BTN_UNINST_APP_BROWSE  1161
#define IDC_CHK_UNINST_APP_FILES   1163
#define IDC_STATIC_UNINST_APP_INFO 1165
#define IDC_STATIC_SCAN_MSG        1166
#define IDC_PROGRESS_SCAN          1167
#define IDC_EDIT_UNINST_LOG        1168
#define IDC_BTN_UNINST_SAVE_LOG    1169
#define IDC_STATIC_ADD_PROG_PROMPT 1170
#define IDC_EDIT_ADD_PROG_NAME     1171
#define IDC_STATIC_ADD_PROG_TARGET 1172
#define IDC_EDIT_ADD_PROG_TARGET   1173
#define IDC_BTN_ADD_PROG_BROWSE    1174
#define IDC_EDIT_POST_EXE          1175
#define IDC_BTN_BROWSE_POST        1176
#define IDC_EDIT_POST_ARGS         1177
#define IDC_CHK_POST_AUTOCLOSE     1178
#define IDC_BTN_APP_SCRIPTS        1179
#define IDC_EDIT_POST_SCRIPT       1181
#define IDC_BTN_BROWSE_POST_SCRIPT 1182
#define IDC_CHK_POST_SCRIPT_CONSOLE 1183
#define IDC_EDIT_PRE_UNINST_SCRIPT 1184
#define IDC_BTN_BROWSE_PRE_UNINST  1185
#define IDC_CHK_PRE_UNINST_CONSOLE 1186
#define IDC_EDIT_SCRIPTS_HELP      1187

// Static Label / Groupbox IDs for Localization
#define IDC_LBL_WELCOME_STATUS_GRP 1200
#define IDC_LBL_WELCOME_ACTION     1201
#define IDC_LBL_INSTALL_DIR        1202
#define IDC_LBL_INSTALL_OPTS_GRP   1203
#define IDC_LBL_INI_CAT            1204
#define IDC_LBL_APPS_HEADER        1205
#define IDC_LBL_UNINST_GRP         1206
#define IDC_LBL_APP_NAME           1207
#define IDC_LBL_SRC_TYPE           1208
#define IDC_LBL_SRC_PATH           1209
#define IDC_LBL_ISO_GRP            1210
#define IDC_LBL_APP_EXE            1211
#define IDC_LBL_APP_ARGS           1212
#define IDC_LBL_APP_TARGET         1213
#define IDC_LBL_UNINST_APP_LIST    1214
#define IDC_LBL_POST_GRP           1215
#define IDC_LBL_POST_EXE           1216
#define IDC_LBL_POST_ARGS          1217
#define IDC_LBL_POST_SCRIPT_GRP    1218
#define IDC_LBL_POST_SCRIPT        1219
#define IDC_LBL_PRE_UNINST_GRP     1220
#define IDC_LBL_PRE_UNINST_SCRIPT  1221
#define IDC_LBL_SCRIPTS_HELP_GRP   1222
