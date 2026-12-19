#pragma once

// Application icon resource ID (lowest ID -> default Windows Explorer .exe icon)
#define IDI_APPICON          101

// Window messages
#define WM_TRAYICON          (WM_APP + 1)
#define WM_CONFIG_CHANGED    (WM_APP + 2)
#define WM_OVERLAY_DRAGGED   (WM_APP + 3)

// Tray menu IDs
#define IDM_TRAY_SETTINGS    1001
#define IDM_TRAY_TOGGLE      1002
#define IDM_TRAY_CYCLE_POS   1003
#define IDM_TRAY_CYCLE_MODE  1004
#define IDM_TRAY_DRAG_MODE   1005
#define IDM_TRAY_ADMIN       1006
#define IDM_TRAY_EXIT        1007

// Global hotkey IDs
#define HK_TOGGLE_OVERLAY    2001
#define HK_CYCLE_POSITION    2002
#define HK_CYCLE_PRESET      2003

// Settings window control IDs
#define IDC_COMBO_PRESET     3001
#define IDC_COMBO_LAYOUT     3002
#define IDC_COMBO_THEME      3003
#define IDC_COMBO_POSITION   3004
#define IDC_COMBO_MONITOR    3005
#define IDC_COMBO_REFRESH    3006

#define IDC_CHK_FPS          3101
#define IDC_CHK_FPS_MINMAX   3102
#define IDC_CHK_FPS_1PCT     3103
#define IDC_CHK_FRAMETIME    3104
#define IDC_CHK_FPS_GRAPH    3105
#define IDC_CHK_CPU_PCT      3106
#define IDC_CHK_CPU_CORES    3107
#define IDC_CHK_CPU_CLOCK    3108
#define IDC_CHK_CPU_TEMP     3115
#define IDC_CHK_GPU_PCT      3109
#define IDC_CHK_GPU_VRAM     3110
#define IDC_CHK_GPU_TEMP     3111
#define IDC_CHK_GPU_CLOCK    3112
#define IDC_CHK_RAM          3113
#define IDC_CHK_APP_NAME     3114

#define IDC_CHK_VISIBLE      3201
#define IDC_CHK_GAMES_ONLY   3202
#define IDC_CHK_DRAG_MODE    3203
#define IDC_CHK_STARTUP      3204

#define IDC_SLIDER_FONT      3301
#define IDC_SLIDER_BG_ALPHA  3302
#define IDC_SLIDER_TXT_ALPHA 3303
#define IDC_SLIDER_OFFSET_X  3304
#define IDC_SLIDER_OFFSET_Y  3305

#define IDC_LBL_FONT_VAL     3401
#define IDC_LBL_BG_VAL       3402
#define IDC_LBL_TXT_VAL      3403
#define IDC_LBL_OFFX_VAL     3404
#define IDC_LBL_OFFY_VAL     3405
#define IDC_LBL_STATUS       3406

#define IDC_BTN_RESET        3501
#define IDC_BTN_ELEVATE      3502
#define IDC_BTN_HIDE_TRAY    3503
