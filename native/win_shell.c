// Native Windows shell shims for BloodFiles (WinShell service).
#include "win_common.h"
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <objbase.h>
#include <shlwapi.h>
#include <aclapi.h>
#include <sddl.h>
#include <wincrypt.h>
#include <wintrust.h>
#include <softpub.h>
#include <winnetwk.h>
#include <winioctl.h>
#include <knownfolders.h>
#include <mmsystem.h>
#include <shlguid.h>

// ---------------------------------------------------------------------------
// Known folders
// ---------------------------------------------------------------------------

static const KNOWNFOLDERID *bf_known_folder_id(uint32_t id) {
    switch (id) {
        case 0: return &FOLDERID_Profile;
        case 1: return &FOLDERID_Desktop;
        case 2: return &FOLDERID_Downloads;
        case 3: return &FOLDERID_Documents;
        case 4: return &FOLDERID_Pictures;
        case 5: return &FOLDERID_Music;
        case 6: return &FOLDERID_Videos;
        case 8: return &FOLDERID_LocalAppData;
        case 9: return &FOLDERID_RoamingAppData;
        case 10: return &FOLDERID_Windows;
        case 11: return &FOLDERID_ProgramFiles;
        case 12: return &FOLDERID_System;
        case 13: return &FOLDERID_ProgramData;
        default: return NULL;
    }
}

int32_t bloodfiles_known_folder(uint32_t id, uint8_t *out, size_t out_cap) {
    const KNOWNFOLDERID *fid = bf_known_folder_id(id);
    if (!fid) return 0;
    PWSTR path = NULL;
    HRESULT hr = SHGetKnownFolderPath(fid, 0, NULL, &path);
    if (FAILED(hr) || !path) return 0;
    int32_t rc = bf_wide_to_utf8_buf(path, out, out_cap);
    CoTaskMemFree(path);
    return rc;
}

// ---------------------------------------------------------------------------
// Drives
// ---------------------------------------------------------------------------

static const char *bf_drive_kind(UINT type) {
    switch (type) {
        case DRIVE_REMOVABLE: return "removable";
        case DRIVE_FIXED: return "fixed";
        case DRIVE_REMOTE: return "network";
        case DRIVE_CDROM: return "cdrom";
        case DRIVE_RAMDISK: return "ram";
        case DRIVE_NO_ROOT_DIR: return "norootdirectory";
        default: return "unknown";
    }
}

static void bf_append_drive(bf_buf *b, const wchar_t *root) {
    UINT type = GetDriveTypeW(root);
    wchar_t label[256];
    wchar_t fs[64];
    label[0] = 0;
    fs[0] = 0;
    DWORD serial = 0, max_comp = 0, flags = 0;
    BOOL ready = GetVolumeInformationW(root, label, 256, &serial, &max_comp, &flags, fs, 64);
    ULARGE_INTEGER avail, total, free_total;
    avail.QuadPart = 0;
    total.QuadPart = 0;
    free_total.QuadPart = 0;
    GetDiskFreeSpaceExW(root, &avail, &total, &free_total);
    wchar_t win_dir[MAX_PATH];
    UINT win_len = GetWindowsDirectoryW(win_dir, MAX_PATH);
    int is_system = 0;
    if (win_len >= 2) {
        wchar_t sys_letter = win_dir[0];
        if (sys_letter >= L'a' && sys_letter <= L'z') sys_letter = (wchar_t)(sys_letter - 32);
        wchar_t root_letter = root[0];
        if (root_letter >= L'a' && root_letter <= L'z') root_letter = (wchar_t)(root_letter - 32);
        is_system = sys_letter == root_letter;
    }
    int ejectable = (type == DRIVE_REMOVABLE || type == DRIVE_CDROM);
    bf_buf_append(b, "{");
    bf_buf_key_wide(b, "root", root);
    bf_buf_append(b, ",");
    bf_buf_key_wide(b, "label", label);
    bf_buf_append(b, ",");
    bf_buf_key_str(b, "kind", bf_drive_kind(type));
    bf_buf_append(b, ",");
    bf_buf_key_u64(b, "total", total.QuadPart);
    bf_buf_append(b, ",");
    bf_buf_key_u64(b, "free", avail.QuadPart);
    bf_buf_append(b, ",");
    bf_buf_key_wide(b, "fs", fs);
    bf_buf_append(b, ",");
    bf_buf_key_bool(b, "ready", ready != 0);
    bf_buf_append(b, ",");
    bf_buf_key_bool(b, "ejectable", ejectable);
    bf_buf_append(b, ",");
    bf_buf_key_bool(b, "system", is_system);
    bf_buf_append(b, "}");
}

int32_t bloodfiles_drives(uint8_t *out, size_t out_cap) {
    wchar_t buf[512];
    DWORD n = GetLogicalDriveStringsW(512, buf);
    if (n == 0) return 0;
    bf_buf b;
    bf_buf_init(&b);
    bf_buf_append(&b, "[");
    int first = 1;
    for (wchar_t *p = buf; *p; p += wcslen(p) + 1) {
        if (!first) bf_buf_append(&b, ",");
        first = 0;
        bf_append_drive(&b, p);
    }
    bf_buf_append(&b, "]");
    int32_t rc = bf_copy_out(&b, out, out_cap);
    bf_buf_free(&b);
    return rc;
}

int32_t bloodfiles_volume_info(const uint8_t *root, size_t rlen, uint8_t *out, size_t out_cap) {
    if (!root || rlen == 0) return 0;
    wchar_t *wroot = bf_utf8_to_wide(root, rlen);
    if (!wroot) return 0;
    if (GetDriveTypeW(wroot) == DRIVE_NO_ROOT_DIR) { free(wroot); return 0; }
    bf_buf b;
    bf_buf_init(&b);
    bf_append_drive(&b, wroot);
    free(wroot);
    int32_t rc = bf_copy_out(&b, out, out_cap);
    bf_buf_free(&b);
    return rc;
}

// ---------------------------------------------------------------------------
// Shell execution, properties, format, eject
// ---------------------------------------------------------------------------

int32_t bloodfiles_shell_execute(const uint8_t *path, size_t plen, const uint8_t *verb, size_t vlen,
                                 const uint8_t *args, size_t alen, int32_t admin) {
    if (!path || plen == 0) return 1;
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    wchar_t *wverb = bf_utf8_to_wide(verb, vlen);
    wchar_t *wargs = bf_utf8_to_wide(args, alen);
    if (!wpath) { free(wverb); free(wargs); return 1; }
    SHELLEXECUTEINFOW sei;
    memset(&sei, 0, sizeof sei);
    sei.cbSize = sizeof sei;
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    sei.hwnd = NULL;
    const wchar_t *v = (wverb && wverb[0]) ? wverb : (admin ? L"runas" : L"open");
    sei.lpVerb = v;
    sei.lpFile = wpath;
    sei.lpParameters = (wargs && wargs[0]) ? wargs : NULL;
    sei.nShow = SW_SHOWNORMAL;
    BOOL ok = ShellExecuteExW(&sei);
    if (ok && sei.hProcess) CloseHandle(sei.hProcess);
    free(wpath);
    free(wverb);
    free(wargs);
    return ok ? 0 : 1;
}

static IContextMenu *bf_shell_menu_bind(const wchar_t *wpath, IShellItem **out_item) {
    *out_item = NULL;
    IShellItem *item = NULL;
    HRESULT hr = SHCreateItemFromParsingName(wpath, NULL, &IID_IShellItem, (void **)&item);
    if (FAILED(hr) || !item) return NULL;
    IContextMenu *cm = NULL;
    hr = item->lpVtbl->BindToHandler(item, NULL, &BHID_SFUIObject, &IID_IContextMenu, (void **)&cm);
    if (FAILED(hr) || !cm) {
        item->lpVtbl->Release(item);
        return NULL;
    }
    *out_item = item;
    return cm;
}

static void bf_append_shell_menu_items(bf_buf *b, HMENU menu, int *first) {
    int count = GetMenuItemCount(menu);
    for (int i = 0; i < count; i++) {
        MENUITEMINFOW mii;
        memset(&mii, 0, sizeof mii);
        mii.cbSize = sizeof mii;
        mii.fMask = MIIM_ID | MIIM_FTYPE | MIIM_STATE | MIIM_STRING | MIIM_SUBMENU;
        wchar_t label[512];
        label[0] = 0;
        mii.dwTypeData = label;
        mii.cch = 511;
        if (!GetMenuItemInfoW(menu, i, TRUE, &mii)) continue;
        if (mii.fType & MFT_SEPARATOR) continue;
        if (!*first) bf_buf_append(b, ",");
        *first = 0;
        bf_buf_append(b, "{");
        bf_buf_key_u64(b, "id", (uint64_t)mii.wID);
        bf_buf_append(b, ",");
        wchar_t clean[512];
        int ci = 0;
        for (int li = 0; label[li] && ci < 510; li++) {
            if (label[li] == L'&') {
                if (label[li + 1] == L'&') { clean[ci++] = L'&'; li++; }
                continue;
            }
            clean[ci++] = label[li];
        }
        clean[ci] = 0;
        bf_buf_key_wide(b, "label", clean);
        bf_buf_append(b, ",");
        bf_buf_key_bool(b, "submenu", mii.hSubMenu != NULL);
        bf_buf_append(b, ",");
        bf_buf_key_bool(b, "enabled", (mii.fState & MFS_DISABLED) == 0);
        bf_buf_append(b, "}");
    }
}

static int bf_has_ext(const wchar_t *path, const wchar_t *ext) {
    size_t plen = wcslen(path);
    size_t elen = wcslen(ext);
    if (plen < elen) return 0;
    return _wcsicmp(path + plen - elen, ext) == 0;
}

static int32_t bf_media_open_play(const wchar_t *wpath) {
    mciSendStringW(L"close bfmedia", NULL, 0, NULL);
    const wchar_t *type = NULL;
    if (bf_has_ext(wpath, L".wav")) type = L"waveaudio";
    else if (bf_has_ext(wpath, L".mp3") || bf_has_ext(wpath, L".mp4") || bf_has_ext(wpath, L".m4a")
        || bf_has_ext(wpath, L".wma") || bf_has_ext(wpath, L".avi") || bf_has_ext(wpath, L".mov")
        || bf_has_ext(wpath, L".mid") || bf_has_ext(wpath, L".midi")) type = L"mpegvideo";
    wchar_t cmd[4096];
    MCIERROR err = 0;
    if (type) {
        _snwprintf(cmd, 4096, L"open \"%ls\" type %ls alias bfmedia", wpath, type);
        err = mciSendStringW(cmd, NULL, 0, NULL);
    }
    if (err != 0) {
        _snwprintf(cmd, 4096, L"open \"%ls\" alias bfmedia", wpath);
        err = mciSendStringW(cmd, NULL, 0, NULL);
    }
    if (err != 0) return 1;
    mciSendStringW(L"set bfmedia time format milliseconds", NULL, 0, NULL);
    err = mciSendStringW(L"play bfmedia", NULL, 0, NULL);
    if (err != 0) {
        mciSendStringW(L"close bfmedia", NULL, 0, NULL);
        return 1;
    }
    return 0;
}

static int bf_media_alias_mode(wchar_t *mode, size_t cap) {
    mode[0] = 0;
    if (mciSendStringW(L"status bfmedia mode", mode, (UINT)cap, NULL) != 0) {
        mode[0] = 0;
        return 0;
    }
    return 1;
}

static uint64_t bf_media_alias_value(const wchar_t *what) {
    wchar_t buf[64];
    buf[0] = 0;
    wchar_t cmd[64];
    _snwprintf(cmd, 64, L"status bfmedia %ls", what);
    if (mciSendStringW(cmd, buf, 64, NULL) != 0) return 0;
    return _wcstoui64(buf, NULL, 10);
}

int32_t bloodfiles_media_play(const uint8_t *path, size_t plen) {
    if (!path || plen == 0) return 1;
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    if (!wpath) return 1;
    int32_t rc = bf_media_open_play(wpath);
    free(wpath);
    return rc;
}

int32_t bloodfiles_media_play_wait(const uint8_t *path, size_t plen) {
    if (!path || plen == 0) return 1;
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    if (!wpath) return 1;
    int32_t rc = bf_media_open_play(wpath);
    free(wpath);
    if (rc != 0) return 1;
    wchar_t mode[64];
    for (int i = 0; i < 24000; i++) {
        mode[0] = 0;
        if (mciSendStringW(L"status bfmedia mode", mode, 64, NULL) != 0) break;
        if (_wcsicmp(mode, L"playing") != 0 && _wcsicmp(mode, L"paused") != 0) break;
        Sleep(25);
    }
    mciSendStringW(L"stop bfmedia", NULL, 0, NULL);
    mciSendStringW(L"close bfmedia", NULL, 0, NULL);
    return 0;
}

int32_t bloodfiles_media_pause(void) {
    wchar_t mode[64];
    if (!bf_media_alias_mode(mode, 64)) return 1;
    if (_wcsicmp(mode, L"paused") == 0) return 0;
    if (_wcsicmp(mode, L"playing") != 0) return 1;
    return mciSendStringW(L"pause bfmedia", NULL, 0, NULL) == 0 ? 0 : 1;
}

int32_t bloodfiles_media_resume(void) {
    wchar_t mode[64];
    if (!bf_media_alias_mode(mode, 64)) return 1;
    if (_wcsicmp(mode, L"playing") == 0) return 0;
    if (_wcsicmp(mode, L"paused") == 0) {
        return mciSendStringW(L"resume bfmedia", NULL, 0, NULL) == 0 ? 0 : 1;
    }
    if (_wcsicmp(mode, L"stopped") == 0 || _wcsicmp(mode, L"open") == 0) {
        return mciSendStringW(L"play bfmedia", NULL, 0, NULL) == 0 ? 0 : 1;
    }
    return 1;
}

int32_t bloodfiles_media_seek(uint64_t ms) {
    wchar_t mode[64];
    if (!bf_media_alias_mode(mode, 64)) return 1;
    uint64_t len = bf_media_alias_value(L"length");
    uint64_t target = ms;
    if (len > 0 && target > len) target = len;
    wchar_t cmd[128];
    _snwprintf(cmd, 128, L"seek bfmedia to %llu", (unsigned long long)target);
    if (mciSendStringW(cmd, NULL, 0, NULL) != 0) return 1;
    if (_wcsicmp(mode, L"playing") == 0) {
        if (mciSendStringW(L"play bfmedia", NULL, 0, NULL) != 0) return 1;
    }
    return 0;
}

int32_t bloodfiles_media_status(uint8_t *out, size_t out_cap) {
    wchar_t mode[64];
    int open = bf_media_alias_mode(mode, 64);
    if (!open) _snwprintf(mode, 64, L"stopped");
    uint64_t pos = open ? bf_media_alias_value(L"position") : 0;
    uint64_t len = open ? bf_media_alias_value(L"length") : 0;
    bf_buf b;
    bf_buf_init(&b);
    bf_buf_append(&b, "{");
    bf_buf_key_wide(&b, "mode", mode);
    bf_buf_append(&b, ",");
    bf_buf_key_u64(&b, "position_ms", pos);
    bf_buf_append(&b, ",");
    bf_buf_key_u64(&b, "length_ms", len);
    bf_buf_append(&b, "}");
    int32_t rc = bf_copy_out(&b, out, out_cap);
    bf_buf_free(&b);
    return rc;
}

int32_t bloodfiles_media_wait(void) {
    wchar_t mode[64];
    for (int i = 0; i < 24000; i++) {
        if (!bf_media_alias_mode(mode, 64)) break;
        if (_wcsicmp(mode, L"playing") != 0 && _wcsicmp(mode, L"paused") != 0) break;
        Sleep(25);
    }
    mciSendStringW(L"stop bfmedia", NULL, 0, NULL);
    mciSendStringW(L"close bfmedia", NULL, 0, NULL);
    return 0;
}

int32_t bloodfiles_media_stop(void) {
    mciSendStringW(L"stop bfmedia", NULL, 0, NULL);
    mciSendStringW(L"close bfmedia", NULL, 0, NULL);
    return 0;
}

int32_t bloodfiles_shell_context_menu_verbs(const uint8_t *path, size_t plen, uint8_t *out, size_t out_cap) {
    if (!path || plen == 0) return 0;
    HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    IShellItem *item = NULL;
    IContextMenu *cm = wpath ? bf_shell_menu_bind(wpath, &item) : NULL;
    free(wpath);
    bf_buf b;
    bf_buf_init(&b);
    bf_buf_append(&b, "{\"entries\":[");
    int first = 1;
    if (cm) {
        HMENU hmenu = CreatePopupMenu();
        if (hmenu) {
            if (SUCCEEDED(cm->lpVtbl->QueryContextMenu(cm, hmenu, 0, 1, 0x7FFF, CMF_DEFAULTONLY))) {
                bf_append_shell_menu_items(&b, hmenu, &first);
            }
            DestroyMenu(hmenu);
        }
        cm->lpVtbl->Release(cm);
    }
    if (item) item->lpVtbl->Release(item);
    bf_buf_append(&b, "]}");
    int32_t rc = bf_copy_out(&b, out, out_cap);
    bf_buf_free(&b);
    if (SUCCEEDED(co)) CoUninitialize();
    return rc;
}

static LRESULT CALLBACK bf_shell_menu_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_DRAWITEM || msg == WM_MEASUREITEM || msg == WM_INITMENUPOPUP || msg == WM_MENUCHAR) {
        IContextMenu2 *cm2 = (IContextMenu2 *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
        if (cm2) {
            LRESULT res = 0;
            if (SUCCEEDED(cm2->lpVtbl->HandleMenuMsg(cm2, msg, wp, lp))) return res;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int32_t bloodfiles_shell_context_menu_show(const uint8_t *path, size_t plen) {
    if (!path || plen == 0) return 1;
    HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    IShellItem *item = NULL;
    IContextMenu *cm = wpath ? bf_shell_menu_bind(wpath, &item) : NULL;
    free(wpath);
    if (!cm) {
        if (item) item->lpVtbl->Release(item);
        if (SUCCEEDED(co)) CoUninitialize();
        return 1;
    }
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSW wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = bf_shell_menu_wndproc;
    wc.hInstance = inst;
    wc.lpszClassName = L"BloodFilesShellMenu";
    RegisterClassW(&wc);
    HWND hwnd = CreateWindowExW(0, L"BloodFilesShellMenu", L"", WS_POPUP, 0, 0, 0, 0, NULL, NULL, inst, NULL);
    IContextMenu2 *cm2 = NULL;
    if (hwnd) {
        if (SUCCEEDED(cm->lpVtbl->QueryInterface(cm, &IID_IContextMenu2, (void **)&cm2)) && cm2) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)cm2);
        }
    }
    HMENU hmenu = CreatePopupMenu();
    int cmd = 0;
    int rc = 1;
    if (hwnd && hmenu) {
        if (SUCCEEDED(cm->lpVtbl->QueryContextMenu(cm, hmenu, 0, 1, 0x7FFF, CMF_DEFAULTONLY))) {
            POINT pt;
            GetCursorPos(&pt);
            SetForegroundWindow(hwnd);
            cmd = TrackPopupMenu(hmenu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, hwnd, NULL);
            PostMessageW(hwnd, WM_NULL, 0, 0);
            if (cmd > 0) {
                CMINVOKECOMMANDINFOEX ici;
                memset(&ici, 0, sizeof ici);
                ici.cbSize = sizeof ici;
                ici.fMask = CMIC_MASK_UNICODE;
                ici.hwnd = hwnd;
                ici.lpVerb = (LPCSTR)(INT_PTR)(cmd - 1);
                ici.lpVerbW = (LPCWSTR)(INT_PTR)(cmd - 1);
                ici.nShow = SW_SHOWNORMAL;
                if (SUCCEEDED(cm->lpVtbl->InvokeCommand(cm, (LPCMINVOKECOMMANDINFO)&ici))) rc = 0;
                else rc = 1;
            } else {
                rc = 2;
            }
        }
    }
    if (hmenu) DestroyMenu(hmenu);
    if (hwnd) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        DestroyWindow(hwnd);
    }
    if (cm2) cm2->lpVtbl->Release(cm2);
    cm->lpVtbl->Release(cm);
    if (item) item->lpVtbl->Release(item);
    if (SUCCEEDED(co)) CoUninitialize();
    return rc;
}

int32_t bloodfiles_launch_new_window(const uint8_t *path, size_t plen) {
    wchar_t exe[4096];
    DWORD n = GetModuleFileNameW(NULL, exe, 4096);
    if (n == 0 || n >= 4096) return 1;
    wchar_t *wpath = (path && plen > 0) ? bf_utf8_to_wide(path, plen) : NULL;
    wchar_t args[8192];
    if (wpath && wpath[0]) _snwprintf(args, 8192, L"ui \"%ls\"", wpath);
    else _snwprintf(args, 8192, L"ui");
    SHELLEXECUTEINFOW sei;
    memset(&sei, 0, sizeof sei);
    sei.cbSize = sizeof sei;
    sei.fMask = SEE_MASK_FLAG_NO_UI;
    sei.lpVerb = L"open";
    sei.lpFile = exe;
    sei.lpParameters = args;
    sei.nShow = SW_SHOWNORMAL;
    BOOL ok = ShellExecuteExW(&sei);
    if (wpath) free(wpath);
    return ok ? 0 : 1;
}

// ---------------------------------------------------------------------------
// OS file drag-and-drop into the main window
// ---------------------------------------------------------------------------

static HWND g_drop_hwnd = NULL;
static WNDPROC g_drop_old_proc = NULL;
static char **g_drop_paths = NULL;
static size_t g_drop_count = 0;
static size_t g_drop_cap = 0;

static void bf_drop_push_utf8(char *s) {
    if (!s) return;
    if (g_drop_count == g_drop_cap) {
        size_t cap = g_drop_cap ? g_drop_cap * 2 : 8;
        char **grown = (char **)realloc(g_drop_paths, cap * sizeof(char *));
        if (!grown) { free(s); return; }
        g_drop_paths = grown;
        g_drop_cap = cap;
    }
    g_drop_paths[g_drop_count++] = s;
}

static LRESULT CALLBACK bf_drop_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_DROPFILES) {
        HDROP drop = (HDROP)wp;
        UINT count = DragQueryFileW(drop, 0xFFFFFFFFu, NULL, 0);
        for (UINT i = 0; i < count; i++) {
            UINT len = DragQueryFileW(drop, i, NULL, 0);
            if (len == 0) continue;
            wchar_t *buf = (wchar_t *)malloc(((size_t)len + 1) * sizeof(wchar_t));
            if (!buf) continue;
            if (DragQueryFileW(drop, i, buf, len + 1) > 0) {
                char *u = bf_wide_to_utf8_alloc(buf, NULL);
                bf_drop_push_utf8(u);
            }
            free(buf);
        }
        DragFinish(drop);
        return 0;
    }
    if (g_drop_old_proc) return CallWindowProcW(g_drop_old_proc, hwnd, msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

typedef struct {
    DWORD pid;
    HWND hwnd;
} BfFindMain;

static BOOL CALLBACK bf_find_main_window(HWND hwnd, LPARAM lp) {
    BfFindMain *ctx = (BfFindMain *)lp;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != ctx->pid) return TRUE;
    if (!IsWindowVisible(hwnd)) return TRUE;
    wchar_t title[256];
    title[0] = 0;
    GetWindowTextW(hwnd, title, 256);
    if (wcsncmp(title, L"BloodFiles", 10) != 0) return TRUE;
    ctx->hwnd = hwnd;
    return FALSE;
}

int32_t bloodfiles_drop_enable(void) {
    if (g_drop_hwnd && IsWindow(g_drop_hwnd)) return 0;
    BfFindMain ctx;
    ctx.pid = GetCurrentProcessId();
    ctx.hwnd = NULL;
    EnumWindows(bf_find_main_window, (LPARAM)&ctx);
    if (!ctx.hwnd) return 1;
    WNDPROC old = (WNDPROC)SetWindowLongPtrW(ctx.hwnd, GWLP_WNDPROC, (LONG_PTR)bf_drop_wndproc);
    if (!old) return 1;
    g_drop_old_proc = old;
    g_drop_hwnd = ctx.hwnd;
    DragAcceptFiles(ctx.hwnd, TRUE);
    ChangeWindowMessageFilterEx(ctx.hwnd, WM_DROPFILES, MSGFLT_ALLOW, NULL);
    ChangeWindowMessageFilterEx(ctx.hwnd, 0x0049u, MSGFLT_ALLOW, NULL);
    return 0;
}

int32_t bloodfiles_drop_poll(uint8_t *out, size_t out_cap) {
    if (g_drop_count == 0) return 0;
    bf_buf b;
    bf_buf_init(&b);
    bf_buf_append(&b, "[");
    for (size_t i = 0; i < g_drop_count; i++) {
        if (i > 0) bf_buf_append(&b, ",");
        bf_buf_append_json_str(&b, g_drop_paths[i]);
        free(g_drop_paths[i]);
    }
    bf_buf_append(&b, "]");
    free(g_drop_paths);
    g_drop_paths = NULL;
    g_drop_count = 0;
    g_drop_cap = 0;
    int32_t rc = bf_copy_out(&b, out, out_cap);
    bf_buf_free(&b);
    return rc;
}

int32_t bloodfiles_open_properties(const uint8_t *path, size_t plen) {
    if (!path || plen == 0) return 1;
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    if (!wpath) return 1;
    SHELLEXECUTEINFOW sei;
    memset(&sei, 0, sizeof sei);
    sei.cbSize = sizeof sei;
    sei.fMask = SEE_MASK_INVOKEIDLIST;
    sei.hwnd = NULL;
    sei.lpVerb = L"properties";
    sei.lpFile = wpath;
    sei.nShow = SW_SHOWNORMAL;
    BOOL ok = ShellExecuteExW(&sei);
    free(wpath);
    return ok ? 0 : 1;
}

typedef LONG (WINAPI *BfSHFormatDrive)(HWND, UINT, UINT, UINT);

int32_t bloodfiles_format_dialog(const uint8_t *root, size_t rlen) {
    if (!root || rlen == 0) return 1;
    wchar_t *wroot = bf_utf8_to_wide(root, rlen);
    if (!wroot) return 1;
    UINT drive = 0;
    wchar_t c = wroot[0];
    if (c >= L'a' && c <= L'z') c = (wchar_t)(c - 32);
    if (c >= L'A' && c <= L'Z') drive = (UINT)(c - L'A');
    free(wroot);
    HMODULE shell = GetModuleHandleW(L"shell32.dll");
    if (!shell) return 1;
    BfSHFormatDrive fn = (BfSHFormatDrive)(void *)GetProcAddress(shell, "SHFormatDrive");
    if (!fn) return 1;
    LONG res = fn(NULL, drive, 0xFFFF, 0);
    return res >= 0 ? 0 : 1;
}

int32_t bloodfiles_eject_drive(const uint8_t *root, size_t rlen) {
    if (!root || rlen == 0) return 1;
    wchar_t *wroot = bf_utf8_to_wide(root, rlen);
    if (!wroot) return 1;
    wchar_t device[16];
    wchar_t c = wroot[0];
    if (c >= L'a' && c <= L'z') c = (wchar_t)(c - 32);
    free(wroot);
    if (c < L'A' || c > L'Z') return 1;
    _snwprintf(device, 16, L"\\\\.\\%c:", c);
    HANDLE h = CreateFileW(device, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return 1;
    DWORD bytes = 0;
    DeviceIoControl(h, FSCTL_LOCK_VOLUME, NULL, 0, NULL, 0, &bytes, NULL);
    DeviceIoControl(h, FSCTL_DISMOUNT_VOLUME, NULL, 0, NULL, 0, &bytes, NULL);
    BOOL ok = DeviceIoControl(h, IOCTL_STORAGE_EJECT_MEDIA, NULL, 0, NULL, 0, &bytes, NULL);
    CloseHandle(h);
    return ok ? 0 : 1;
}

// ---------------------------------------------------------------------------
// Clipboard
// ---------------------------------------------------------------------------

static int bf_open_clipboard(void) {
    for (int i = 0; i < 20; i++) {
        if (OpenClipboard(NULL)) return 1;
        Sleep(10);
    }
    return 0;
}

int32_t bloodfiles_clipboard_set_files(const uint8_t *paths, size_t plen, int32_t cut) {
    if (!paths) return 1;
    size_t count = 0;
    size_t total_chars = 0;
    size_t i = 0;
    while (i < plen) {
        size_t start = i;
        while (i < plen && paths[i] != '\n') i++;
        size_t end = i;
        if (end > start && paths[end - 1] == '\r') end--;
        if (end > start) {
            wchar_t *wp = bf_utf8_to_wide(paths + start, end - start);
            if (wp) {
                total_chars += wcslen(wp) + 1;
                free(wp);
                count++;
            }
        }
        if (i < plen) i++;
    }
    if (count == 0) return 1;
    size_t bytes = sizeof(DROPFILES) + (total_chars + 1) * sizeof(wchar_t);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
    if (!hMem) return 1;
    DROPFILES *df = (DROPFILES *)GlobalLock(hMem);
    if (!df) { GlobalFree(hMem); return 1; }
    df->pFiles = sizeof(DROPFILES);
    df->fWide = TRUE;
    wchar_t *dest = (wchar_t *)((uint8_t *)df + sizeof(DROPFILES));
    i = 0;
    while (i < plen) {
        size_t start = i;
        while (i < plen && paths[i] != '\n') i++;
        size_t end = i;
        if (end > start && paths[end - 1] == '\r') end--;
        if (end > start) {
            wchar_t *wp = bf_utf8_to_wide(paths + start, end - start);
            if (wp) {
                size_t len = wcslen(wp);
                memcpy(dest, wp, (len + 1) * sizeof(wchar_t));
                dest += len + 1;
                free(wp);
            }
        }
        if (i < plen) i++;
    }
    *dest = 0;
    GlobalUnlock(hMem);
    if (!bf_open_clipboard()) { GlobalFree(hMem); return 1; }
    EmptyClipboard();
    if (!SetClipboardData(CF_HDROP, hMem)) {
        CloseClipboard();
        GlobalFree(hMem);
        return 1;
    }
    UINT effect_fmt = RegisterClipboardFormatW(L"Preferred DropEffect");
    if (effect_fmt) {
        HGLOBAL hEffect = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DWORD));
        if (hEffect) {
            DWORD *eff = (DWORD *)GlobalLock(hEffect);
            if (eff) {
                *eff = cut ? DROPEFFECT_MOVE : DROPEFFECT_COPY;
                GlobalUnlock(hEffect);
                if (!SetClipboardData(effect_fmt, hEffect)) GlobalFree(hEffect);
            } else {
                GlobalFree(hEffect);
            }
        }
    }
    CloseClipboard();
    return 0;
}

int32_t bloodfiles_clipboard_get_files(uint8_t *out, size_t out_cap, int32_t *cut) {
    if (cut) *cut = 0;
    if (!bf_open_clipboard()) return 0;
    HDROP drop = (HDROP)GetClipboardData(CF_HDROP);
    if (!drop) { CloseClipboard(); return 0; }
    UINT count = DragQueryFileW(drop, 0xFFFFFFFF, NULL, 0);
    bf_buf b;
    bf_buf_init(&b);
    bf_buf_append(&b, "[");
    for (UINT i = 0; i < count; i++) {
        wchar_t path[32768];
        UINT len = DragQueryFileW(drop, i, path, 32768);
        if (len == 0) continue;
        if (i > 0) bf_buf_append(&b, ",");
        bf_buf_append_wide_json_str(&b, path);
    }
    bf_buf_append(&b, "]");
    UINT effect_fmt = RegisterClipboardFormatW(L"Preferred DropEffect");
    if (effect_fmt) {
        HGLOBAL hEffect = GetClipboardData(effect_fmt);
        if (hEffect) {
            DWORD *eff = (DWORD *)GlobalLock(hEffect);
            if (eff) {
                if (cut && (*eff & DROPEFFECT_MOVE)) *cut = 1;
                GlobalUnlock(hEffect);
            }
        }
    }
    CloseClipboard();
    int32_t rc = bf_copy_out(&b, out, out_cap);
    bf_buf_free(&b);
    return rc;
}

int32_t bloodfiles_clipboard_set_text(const uint8_t *text, size_t tlen) {
    if (!text) return 1;
    wchar_t *wtext = bf_utf8_to_wide(text, tlen);
    if (!wtext) return 1;
    size_t bytes = (wcslen(wtext) + 1) * sizeof(wchar_t);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hMem) { free(wtext); return 1; }
    void *dst = GlobalLock(hMem);
    if (!dst) { GlobalFree(hMem); free(wtext); return 1; }
    memcpy(dst, wtext, bytes);
    GlobalUnlock(hMem);
    free(wtext);
    if (!bf_open_clipboard()) { GlobalFree(hMem); return 1; }
    EmptyClipboard();
    if (!SetClipboardData(CF_UNICODETEXT, hMem)) {
        CloseClipboard();
        GlobalFree(hMem);
        return 1;
    }
    CloseClipboard();
    return 0;
}

int32_t bloodfiles_clipboard_get_text(uint8_t *out, size_t out_cap) {
    if (!bf_open_clipboard()) return 0;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (!h) { CloseClipboard(); return 0; }
    const wchar_t *w = (const wchar_t *)GlobalLock(h);
    int32_t rc = 0;
    if (w) {
        rc = bf_wide_to_utf8_buf(w, out, out_cap);
        GlobalUnlock(h);
    }
    CloseClipboard();
    return rc;
}

// ---------------------------------------------------------------------------
// WSL distros and network locations
// ---------------------------------------------------------------------------

int32_t bloodfiles_wsl_distros(uint8_t *out, size_t out_cap) {
    HKEY root = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Lxss", 0, KEY_READ, &root) != ERROR_SUCCESS) {
        return 0;
    }
    wchar_t default_guid[128];
    DWORD def_len = sizeof default_guid;
    default_guid[0] = 0;
    RegQueryValueExW(root, NULL, NULL, NULL, (LPBYTE)default_guid, &def_len);
    bf_buf b;
    bf_buf_init(&b);
    bf_buf_append(&b, "[");
    int first = 1;
    for (DWORD idx = 0;; idx++) {
        wchar_t sub[256];
        DWORD sub_len = 256;
        LONG r = RegEnumKeyExW(root, idx, sub, &sub_len, NULL, NULL, NULL, NULL);
        if (r != ERROR_SUCCESS) break;
        HKEY sk = NULL;
        if (RegOpenKeyExW(root, sub, 0, KEY_READ, &sk) != ERROR_SUCCESS) continue;
        wchar_t name[256];
        wchar_t base[1024];
        DWORD name_len = sizeof name;
        DWORD base_len = sizeof base;
        name[0] = 0;
        base[0] = 0;
        DWORD type = 0;
        RegQueryValueExW(sk, L"DistributionName", NULL, &type, (LPBYTE)name, &name_len);
        RegQueryValueExW(sk, L"BasePath", NULL, &type, (LPBYTE)base, &base_len);
        RegCloseKey(sk);
        if (!name[0]) continue;
        if (!first) bf_buf_append(&b, ",");
        first = 0;
        bf_buf_append(&b, "{");
        bf_buf_key_wide(&b, "name", name);
        bf_buf_append(&b, ",");
        bf_buf_key_wide(&b, "base_path", base);
        bf_buf_append(&b, ",");
        bf_buf_key_bool(&b, "default", _wcsicmp(sub, default_guid) == 0);
        bf_buf_append(&b, "}");
    }
    RegCloseKey(root);
    bf_buf_append(&b, "]");
    int32_t rc = bf_copy_out(&b, out, out_cap);
    bf_buf_free(&b);
    return rc;
}

typedef struct {
    wchar_t **paths;
    size_t count;
} BfSeen;

static int bf_seen_add(BfSeen *seen, const wchar_t *path) {
    for (size_t i = 0; i < seen->count; i++) {
        if (_wcsicmp(seen->paths[i], path) == 0) return 0;
    }
    wchar_t **grown = (wchar_t **)realloc(seen->paths, (seen->count + 1) * sizeof(wchar_t *));
    if (!grown) return 0;
    seen->paths = grown;
    size_t len = wcslen(path);
    wchar_t *copy = (wchar_t *)malloc((len + 1) * sizeof(wchar_t));
    if (!copy) return 0;
    wcscpy(copy, path);
    seen->paths[seen->count++] = copy;
    return 1;
}

static void bf_append_network_entry(bf_buf *b, int *first, const wchar_t *local, const wchar_t *remote, const char *kind) {
    if (!remote || !remote[0]) return;
    if (!*first) bf_buf_append(b, ",");
    *first = 0;
    const wchar_t *name = (local && local[0]) ? local : remote;
    const wchar_t *path = (local && local[0]) ? local : remote;
    bf_buf_append(b, "{");
    bf_buf_key_wide(b, "name", name);
    bf_buf_append(b, ",");
    bf_buf_key_wide(b, "path", path);
    bf_buf_append(b, ",");
    bf_buf_key_str(b, "kind", kind);
    bf_buf_append(b, ",");
    bf_buf_key_bool(b, "reachable", 1);
    bf_buf_append(b, "}");
}

int32_t bloodfiles_network_locations(uint8_t *out, size_t out_cap) {
    bf_buf b;
    bf_buf_init(&b);
    bf_buf_append(&b, "[");
    int first = 1;
    BfSeen seen;
    seen.paths = NULL;
    seen.count = 0;
    for (int pass = 0; pass < 2; pass++) {
        DWORD scope = pass == 0 ? RESOURCE_CONNECTED : RESOURCE_REMEMBERED;
        HANDLE hEnum = NULL;
        if (WNetOpenEnumW(scope, RESOURCETYPE_DISK, 0, NULL, &hEnum) != NO_ERROR) continue;
        NETRESOURCEW *nr = (NETRESOURCEW *)malloc(16384);
        if (!nr) { WNetCloseEnum(hEnum); continue; }
        for (;;) {
            DWORD count = 0xFFFFFFFF;
            DWORD size = 16384;
            DWORD r = WNetEnumResourceW(hEnum, &count, nr, &size);
            if (r != NO_ERROR) break;
            for (DWORD i = 0; i < count; i++) {
                const wchar_t *remote = nr[i].lpRemoteName;
                const wchar_t *local = nr[i].lpLocalName;
                const wchar_t *path = (local && local[0]) ? local : remote;
                if (!path) continue;
                if (!bf_seen_add(&seen, path)) continue;
                bf_append_network_entry(&b, &first, local, remote, (local && local[0]) ? "drive" : "share");
            }
        }
        free(nr);
        WNetCloseEnum(hEnum);
    }
    for (size_t i = 0; i < seen.count; i++) free(seen.paths[i]);
    free(seen.paths);
    bf_buf_append(&b, "]");
    int32_t rc = bf_copy_out(&b, out, out_cap);
    bf_buf_free(&b);
    return rc;
}

// ---------------------------------------------------------------------------
// Security
// ---------------------------------------------------------------------------

static void bf_sid_string(PSID sid, wchar_t *out, size_t out_cap) {
    out[0] = 0;
    if (!sid) return;
    LPWSTR s = NULL;
    if (ConvertSidToStringSidW(sid, &s)) {
        _snwprintf(out, out_cap, L"%ls", s);
        LocalFree(s);
    }
}

static void bf_sid_principal(PSID sid, wchar_t *out, size_t out_cap, wchar_t *sid_out, size_t sid_cap) {
    out[0] = 0;
    sid_out[0] = 0;
    if (!sid) return;
    bf_sid_string(sid, sid_out, sid_cap);
    wchar_t name[256];
    wchar_t domain[256];
    DWORD name_len = 256;
    DWORD dom_len = 256;
    SID_NAME_USE use;
    if (LookupAccountSidW(NULL, sid, name, &name_len, domain, &dom_len, &use)) {
        if (domain[0]) _snwprintf(out, out_cap, L"%ls\\%ls", domain, name);
        else _snwprintf(out, out_cap, L"%ls", name);
    } else {
        _snwprintf(out, out_cap, L"%ls", sid_out);
    }
}

static void bf_append_rights(bf_buf *b, DWORD mask) {
    if (mask == 0x1F01FF || mask == GENERIC_ALL) {
        bf_buf_append(b, "Full control");
        return;
    }
    char out[256];
    out[0] = 0;
    struct { DWORD bit; const char *name; } bits[] = {
        { FILE_READ_DATA, "Read" },
        { FILE_WRITE_DATA, "Write" },
        { FILE_APPEND_DATA, "Append" },
        { FILE_EXECUTE, "Execute" },
        { DELETE, "Delete" },
        { WRITE_DAC, "Change permissions" },
        { WRITE_OWNER, "Take ownership" },
        { READ_CONTROL, "Read permissions" },
    };
    for (size_t i = 0; i < sizeof bits / sizeof bits[0]; i++) {
        if (mask & bits[i].bit) {
            if (out[0]) strncat(out, ", ", sizeof out - strlen(out) - 1);
            strncat(out, bits[i].name, sizeof out - strlen(out) - 1);
        }
    }
    if (!out[0]) {
        snprintf(out, sizeof out, "0x%lx", (unsigned long)mask);
    }
    bf_buf_append_json_str(b, out);
}

static void bf_append_ace_flags(bf_buf *b, BYTE flags) {
    char out[256];
    out[0] = 0;
    struct { BYTE bit; const char *name; } bits[] = {
        { OBJECT_INHERIT_ACE, "ObjectInherit" },
        { CONTAINER_INHERIT_ACE, "ContainerInherit" },
        { NO_PROPAGATE_INHERIT_ACE, "NoPropagate" },
        { INHERIT_ONLY_ACE, "InheritOnly" },
        { INHERITED_ACE, "Inherited" },
    };
    for (size_t i = 0; i < sizeof bits / sizeof bits[0]; i++) {
        if (flags & bits[i].bit) {
            if (out[0]) strncat(out, ", ", sizeof out - strlen(out) - 1);
            strncat(out, bits[i].name, sizeof out - strlen(out) - 1);
        }
    }
    bf_buf_append_json_str(b, out);
}

static DWORD bf_current_user_sid(PSID *out_sid, PSECURITY_DESCRIPTOR *out_sd) {
    *out_sid = NULL;
    *out_sd = NULL;
    HANDLE token = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return 1;
    DWORD len = 0;
    GetTokenInformation(token, TokenUser, NULL, 0, &len);
    if (len == 0) { CloseHandle(token); return 1; }
    TOKEN_USER *tu = (TOKEN_USER *)malloc(len);
    if (!tu) { CloseHandle(token); return 1; }
    DWORD err = 1;
    if (GetTokenInformation(token, TokenUser, tu, len, &len)) {
        DWORD sid_len = GetLengthSid(tu->User.Sid);
        PSID copy = (PSID)malloc(sid_len);
        if (copy) {
            CopySid(sid_len, copy, tu->User.Sid);
            *out_sid = copy;
            err = 0;
        }
    }
    free(tu);
    CloseHandle(token);
    return err;
}

int32_t bloodfiles_security_info(const uint8_t *path, size_t plen, uint8_t *out, size_t out_cap) {
    if (!path || plen == 0) return 0;
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    if (!wpath) return 0;
    wchar_t *longp = bf_long_wide(wpath);
    free(wpath);
    if (!longp) return 0;
    PSID owner = NULL, group = NULL;
    PACL dacl = NULL;
    PSECURITY_DESCRIPTOR sd = NULL;
    DWORD err = GetNamedSecurityInfoW(longp, SE_FILE_OBJECT,
                                      OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                                      &owner, &group, &dacl, NULL, &sd);
    free(longp);
    bf_buf b;
    bf_buf_init(&b);
    bf_buf_append(&b, "{");
    if (err != ERROR_SUCCESS) {
        bf_buf_key_str(&b, "owner", "");
        bf_buf_append(&b, ",");
        bf_buf_key_str(&b, "owner_sid", "");
        bf_buf_append(&b, ",");
        bf_buf_key_str(&b, "group", "");
        bf_buf_append(&b, ",");
        bf_buf_key_bool(&b, "can_write", 0);
        bf_buf_append(&b, ",");
        bf_buf_key_str(&b, "error", err == ERROR_ACCESS_DENIED ? "Access denied" : "Could not read security descriptor");
        bf_buf_append(&b, ",\"entries\":[]}");
        int32_t rc = bf_copy_out(&b, out, out_cap);
        bf_buf_free(&b);
        return rc;
    }
    wchar_t owner_name[512], owner_sid[256], group_name[512], group_sid[256];
    bf_sid_principal(owner, owner_name, 512, owner_sid, 256);
    bf_sid_principal(group, group_name, 512, group_sid, 256);
    int can_write = 0;
    if (dacl) {
        PSID user_sid = NULL;
        PSECURITY_DESCRIPTOR dummy = NULL;
        if (bf_current_user_sid(&user_sid, &dummy) == 0) {
            TRUSTEE_W trustee;
            memset(&trustee, 0, sizeof trustee);
            trustee.TrusteeForm = TRUSTEE_IS_SID;
            trustee.TrusteeType = TRUSTEE_IS_USER;
            trustee.ptstrName = (LPWSTR)user_sid;
            DWORD rights = 0;
            if (GetEffectiveRightsFromAclW(dacl, &trustee, &rights) == ERROR_SUCCESS) {
                if (rights & (FILE_WRITE_DATA | FILE_APPEND_DATA | GENERIC_WRITE | WRITE_DAC | WRITE_OWNER | GENERIC_ALL)) can_write = 1;
            }
            free(user_sid);
        }
    }
    bf_buf_key_wide(&b, "owner", owner_name);
    bf_buf_append(&b, ",");
    bf_buf_key_wide(&b, "owner_sid", owner_sid);
    bf_buf_append(&b, ",");
    bf_buf_key_wide(&b, "group", group_name);
    bf_buf_append(&b, ",");
    bf_buf_key_bool(&b, "can_write", can_write);
    bf_buf_append(&b, ",");
    bf_buf_key_str(&b, "error", "");
    bf_buf_append(&b, ",\"entries\":[");
    int first = 1;
    if (dacl) {
        ACL_SIZE_INFORMATION asi;
        if (GetAclInformation(dacl, &asi, sizeof asi, AclSizeInformation)) {
            for (DWORD i = 0; i < asi.AceCount; i++) {
                LPVOID ace_ptr = NULL;
                if (!GetAce(dacl, i, &ace_ptr)) continue;
                ACE_HEADER *hdr = (ACE_HEADER *)ace_ptr;
                int is_allow = hdr->AceType == ACCESS_ALLOWED_ACE_TYPE;
                int is_deny = hdr->AceType == ACCESS_DENIED_ACE_TYPE;
                if (!is_allow && !is_deny) continue;
                ACCESS_ALLOWED_ACE *ace = (ACCESS_ALLOWED_ACE *)ace_ptr;
                PSID sid = (PSID)&ace->SidStart;
                wchar_t principal[512], sid_str[256];
                bf_sid_principal(sid, principal, 512, sid_str, 256);
                if (!first) bf_buf_append(&b, ",");
                first = 0;
                bf_buf_append(&b, "{");
                bf_buf_key_wide(&b, "principal", principal);
                bf_buf_append(&b, ",");
                bf_buf_key_wide(&b, "sid", sid_str);
                bf_buf_append(&b, ",");
                bf_buf_key_str(&b, "type", is_allow ? "Allow" : "Deny");
                bf_buf_append(&b, ",\"acl_index\":");
                bf_buf_append_u64(&b, i);
                bf_buf_append(&b, ",\"rights\":");
                bf_append_rights(&b, ace->Mask);
                bf_buf_append(&b, ",\"flags\":");
                bf_append_ace_flags(&b, hdr->AceFlags);
                bf_buf_append(&b, "}");
            }
        }
    }
    bf_buf_append(&b, "]}");
    if (sd) LocalFree(sd);
    int32_t rc = bf_copy_out(&b, out, out_cap);
    bf_buf_free(&b);
    return rc;
}

static PSID bf_text_to_sid(const wchar_t *text) {
    if (!text || !text[0]) return NULL;
    PSID temp = NULL;
    int from_sid_string = 0;
    if (ConvertStringSidToSidW(text, &temp)) {
        from_sid_string = 1;
    } else {
        DWORD sid_size = 0, dom_size = 0;
        SID_NAME_USE use;
        LookupAccountNameW(NULL, text, NULL, &sid_size, NULL, &dom_size, &use);
        if (sid_size == 0) return NULL;
        wchar_t *domain = (wchar_t *)malloc((dom_size + 1) * sizeof(wchar_t));
        PSID buf = (PSID)malloc(sid_size);
        if (!domain || !buf) { free(domain); free(buf); return NULL; }
        if (!LookupAccountNameW(NULL, text, buf, &sid_size, domain, &dom_size, &use)) {
            free(domain);
            free(buf);
            return NULL;
        }
        free(domain);
        temp = buf;
    }
    if (!temp) return NULL;
    DWORD len = GetLengthSid(temp);
    PSID out = (PSID)LocalAlloc(LPTR, len);
    if (out) CopySid(len, out, temp);
    if (from_sid_string) LocalFree(temp); else free(temp);
    return out;
}

int32_t bloodfiles_security_set_owner(const uint8_t *path, size_t plen, const uint8_t *sid, size_t slen) {
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    wchar_t *wsid = bf_utf8_to_wide(sid, slen);
    if (!wpath || !wsid) { free(wpath); free(wsid); return 1; }
    PSID psid = bf_text_to_sid(wsid);
    if (!psid) { free(wpath); free(wsid); return 1; }
    wchar_t *longp = bf_long_wide(wpath);
    free(wpath);
    free(wsid);
    DWORD err = longp ? SetNamedSecurityInfoW(longp, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION, psid, NULL, NULL, NULL) : 1;
    free(longp);
    LocalFree(psid);
    return err == ERROR_SUCCESS ? 0 : 1;
}

static DWORD bf_security_rights_mask(uint32_t level) {
    switch (level) {
        case 0: return FILE_GENERIC_READ;
        case 1: return FILE_GENERIC_READ | FILE_GENERIC_EXECUTE;
        case 2: return FILE_GENERIC_READ | FILE_GENERIC_WRITE | FILE_GENERIC_EXECUTE | DELETE;
        default: return FILE_ALL_ACCESS;
    }
}

static BYTE bf_security_inheritance_flags(uint32_t mode) {
    switch (mode) {
        case 0: return 0;
        case 2: return CONTAINER_INHERIT_ACE;
        case 3: return OBJECT_INHERIT_ACE;
        default: return SUB_CONTAINERS_AND_OBJECTS_INHERIT;
    }
}

int32_t bloodfiles_security_add_ace_ex(const uint8_t *path, size_t plen, const uint8_t *sid, size_t slen, int32_t allow, uint32_t rights_level, uint32_t inheritance_mode) {
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    wchar_t *wsid = bf_utf8_to_wide(sid, slen);
    if (!wpath || !wsid) { free(wpath); free(wsid); return 1; }
    PSID psid = bf_text_to_sid(wsid);
    if (!psid) { free(wpath); free(wsid); return 1; }
    free(wsid);
    wchar_t *longp = bf_long_wide(wpath);
    free(wpath);
    if (!longp) { LocalFree(psid); return 1; }
    PACL dacl = NULL;
    PSECURITY_DESCRIPTOR sd = NULL;
    DWORD err = GetNamedSecurityInfoW(longp, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, &dacl, NULL, &sd);
    if (err != ERROR_SUCCESS) { free(longp); LocalFree(psid); return 1; }
    EXPLICIT_ACCESS_W ea;
    memset(&ea, 0, sizeof ea);
    ea.grfAccessPermissions = bf_security_rights_mask(rights_level);
    ea.grfAccessMode = allow ? GRANT_ACCESS : DENY_ACCESS;
    ea.grfInheritance = bf_security_inheritance_flags(inheritance_mode);
    ea.Trustee.TrusteeForm = TRUSTEE_IS_SID;
    ea.Trustee.TrusteeType = TRUSTEE_IS_USER;
    ea.Trustee.ptstrName = (LPWSTR)psid;
    PACL new_acl = NULL;
    err = SetEntriesInAclW(1, &ea, dacl, &new_acl);
    if (err == ERROR_SUCCESS) {
        err = SetNamedSecurityInfoW(longp, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, new_acl, NULL);
    }
    if (new_acl) LocalFree(new_acl);
    if (sd) LocalFree(sd);
    LocalFree(psid);
    free(longp);
    return err == ERROR_SUCCESS ? 0 : 1;
}

int32_t bloodfiles_security_add_ace(const uint8_t *path, size_t plen, const uint8_t *sid, size_t slen, int32_t allow) {
    return bloodfiles_security_add_ace_ex(path, plen, sid, slen, allow, 2u, 1u);
}

int32_t bloodfiles_security_remove_ace(const uint8_t *path, size_t plen, uint32_t index) {
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    if (!wpath) return 1;
    wchar_t *longp = bf_long_wide(wpath);
    free(wpath);
    if (!longp) return 1;
    PACL dacl = NULL;
    PSECURITY_DESCRIPTOR sd = NULL;
    DWORD err = GetNamedSecurityInfoW(longp, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, &dacl, NULL, &sd);
    if (err != ERROR_SUCCESS || !dacl) { free(longp); if (sd) LocalFree(sd); return 1; }
    ACL_SIZE_INFORMATION asi;
    if (!GetAclInformation(dacl, &asi, sizeof asi, AclSizeInformation) || index >= asi.AceCount) {
        free(longp);
        if (sd) LocalFree(sd);
        return 1;
    }
    PACL new_acl = (PACL)LocalAlloc(LPTR, dacl->AclSize);
    if (!new_acl) { free(longp); if (sd) LocalFree(sd); return 1; }
    InitializeAcl(new_acl, dacl->AclSize, dacl->AclRevision);
    for (DWORD i = 0; i < asi.AceCount; i++) {
        if (i == index) continue;
        LPVOID ace = NULL;
        if (!GetAce(dacl, i, &ace)) continue;
        ACE_HEADER *hdr = (ACE_HEADER *)ace;
        AddAce(new_acl, dacl->AclRevision, MAXDWORD, ace, hdr->AceSize);
    }
    err = SetNamedSecurityInfoW(longp, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, new_acl, NULL);
    LocalFree(new_acl);
    if (sd) LocalFree(sd);
    free(longp);
    return err == ERROR_SUCCESS ? 0 : 1;
}

int32_t bloodfiles_security_move_ace(const uint8_t *path, size_t plen, uint32_t index, int32_t delta) {
    if (delta != -1 && delta != 1) return 1;
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    if (!wpath) return 1;
    wchar_t *longp = bf_long_wide(wpath);
    free(wpath);
    if (!longp) return 1;
    PACL dacl = NULL;
    PSECURITY_DESCRIPTOR sd = NULL;
    DWORD err = GetNamedSecurityInfoW(longp, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, &dacl, NULL, &sd);
    if (err != ERROR_SUCCESS || !dacl) { free(longp); if (sd) LocalFree(sd); return 1; }
    ACL_SIZE_INFORMATION asi;
    if (!GetAclInformation(dacl, &asi, sizeof asi, AclSizeInformation) || index >= asi.AceCount) {
        free(longp);
        if (sd) LocalFree(sd);
        return 1;
    }
    int64_t target = (int64_t)index + (int64_t)delta;
    if (target < 0 || target >= (int64_t)asi.AceCount) {
        free(longp);
        if (sd) LocalFree(sd);
        return 1;
    }
    uint32_t lo = index < (uint32_t)target ? index : (uint32_t)target;
    uint32_t hi = index < (uint32_t)target ? (uint32_t)target : index;
    PACL new_acl = (PACL)LocalAlloc(LPTR, dacl->AclSize);
    if (!new_acl) { free(longp); if (sd) LocalFree(sd); return 1; }
    InitializeAcl(new_acl, dacl->AclSize, dacl->AclRevision);
    for (DWORD i = 0; i < asi.AceCount; i++) {
        DWORD src = i;
        if (i == lo) src = hi;
        else if (i == hi) src = lo;
        LPVOID ace = NULL;
        if (!GetAce(dacl, src, &ace)) continue;
        ACE_HEADER *hdr = (ACE_HEADER *)ace;
        AddAce(new_acl, dacl->AclRevision, MAXDWORD, ace, hdr->AceSize);
    }
    err = SetNamedSecurityInfoW(longp, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, new_acl, NULL);
    LocalFree(new_acl);
    if (sd) LocalFree(sd);
    free(longp);
    return err == ERROR_SUCCESS ? 0 : 1;
}

// ---------------------------------------------------------------------------
// Authenticode signatures
// ---------------------------------------------------------------------------

static const char *bf_signature_status(LONG status) {
    if (status == ERROR_SUCCESS) return "Valid";
    if (status == TRUST_E_NOSIGNATURE || status == TRUST_E_SUBJECT_FORM_UNKNOWN || status == TRUST_E_PROVIDER_UNKNOWN) return "NotSigned";
    if (status == TRUST_E_BAD_DIGEST) return "Invalid";
    if (status == CERT_E_EXPIRED) return "Expired";
    if (status == CERT_E_UNTRUSTEDROOT) return "Unknown";
    if (status == CERT_E_REVOKED) return "Revoked";
    if (status == TRUST_E_EXPLICIT_DISTRUST) return "Distrusted";
    if (status == CERT_E_WRONG_USAGE) return "Invalid";
    return "Invalid";
}

static const char *bf_signature_message(const char *status) {
    if (strcmp(status, "Valid") == 0) return "The signature is valid.";
    if (strcmp(status, "NotSigned") == 0) return "The file is not digitally signed.";
    if (strcmp(status, "Expired") == 0) return "The signature certificate has expired.";
    if (strcmp(status, "Revoked") == 0) return "The signature certificate has been revoked.";
    if (strcmp(status, "Unknown") == 0) return "The signature could not be verified.";
    if (strcmp(status, "Distrusted") == 0) return "The signature is explicitly distrusted.";
    return "The signature is invalid.";
}

int32_t bloodfiles_signature_info(const uint8_t *path, size_t plen, uint8_t *out, size_t out_cap) {
    if (!path || plen == 0) return 0;
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    if (!wpath) return 0;
    WINTRUST_FILE_INFO file_info;
    memset(&file_info, 0, sizeof file_info);
    file_info.cbStruct = sizeof file_info;
    file_info.pcwszFilePath = wpath;
    WINTRUST_DATA wd;
    memset(&wd, 0, sizeof wd);
    wd.cbStruct = sizeof wd;
    wd.dwUIChoice = WTD_UI_NONE;
    wd.fdwRevocationChecks = WTD_REVOKE_NONE;
    wd.dwUnionChoice = WTD_CHOICE_FILE;
    wd.pFile = &file_info;
    wd.dwStateAction = WTD_STATEACTION_VERIFY;
    wd.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    LONG status = WinVerifyTrust(NULL, &action, &wd);
    const char *status_s = bf_signature_status(status);
    wchar_t signer[512];
    wchar_t issuer[512];
    signer[0] = 0;
    issuer[0] = 0;
    int64_t timestamp = 0;
    if (strcmp(status_s, "NotSigned") != 0) {
        HCERTSTORE hStore = NULL;
        HCRYPTMSG hMsg = NULL;
        DWORD enc = 0, content_type = 0, format = 0;
        if (CryptQueryObject(CERT_QUERY_OBJECT_FILE, wpath,
                             CERT_QUERY_CONTENT_FLAG_PKCS7_SIGNED_EMBED | CERT_QUERY_CONTENT_FLAG_PKCS7_UNSIGNED,
                             CERT_QUERY_FORMAT_FLAG_BINARY, 0,
                             &enc, &content_type, &format, &hStore, &hMsg, NULL)) {
            PCCERT_CONTEXT cert = NULL;
            if (hMsg) {
                DWORD size = 0;
                CryptMsgGetParam(hMsg, CMSG_SIGNER_INFO_PARAM, 0, NULL, &size);
                if (size > 0) {
                    PCMSG_SIGNER_INFO si = (PCMSG_SIGNER_INFO)malloc(size);
                    if (si && CryptMsgGetParam(hMsg, CMSG_SIGNER_INFO_PARAM, 0, si, &size)) {
                        CERT_INFO ci;
                        memset(&ci, 0, sizeof ci);
                        ci.Issuer = si->Issuer;
                        ci.SerialNumber = si->SerialNumber;
                        if (hStore) cert = CertFindCertificateInStore(hStore, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, 0, CERT_FIND_SUBJECT_CERT, &ci, NULL);
                    }
                    free(si);
                }
            }
            if (!cert && hStore) cert = CertEnumCertificatesInStore(hStore, NULL);
            if (cert) {
                CertGetNameStringW(cert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, NULL, signer, 512);
                CertGetNameStringW(cert, CERT_NAME_SIMPLE_DISPLAY_TYPE, CERT_NAME_ISSUER_FLAG, NULL, issuer, 512);
            }
            if (hStore) CertCloseStore(hStore, 0);
            if (hMsg) CryptMsgClose(hMsg);
        }
    }
    wd.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(NULL, &action, &wd);
    free(wpath);
    bf_buf b;
    bf_buf_init(&b);
    bf_buf_append(&b, "{");
    bf_buf_key_str(&b, "status", status_s);
    bf_buf_append(&b, ",");
    bf_buf_key_wide(&b, "signer", signer);
    bf_buf_append(&b, ",");
    bf_buf_key_wide(&b, "issuer", issuer);
    bf_buf_append(&b, ",");
    bf_buf_key_i64(&b, "timestamp", timestamp);
    bf_buf_append(&b, ",");
    bf_buf_key_str(&b, "message", bf_signature_message(status_s));
    bf_buf_append(&b, "}");
    int32_t rc = bf_copy_out(&b, out, out_cap);
    bf_buf_free(&b);
    return rc;
}

// ---------------------------------------------------------------------------
// File icons
// ---------------------------------------------------------------------------

int32_t bloodfiles_file_icon(const uint8_t *path, size_t plen, uint32_t size, uint8_t *out, size_t out_cap, int32_t *out_w, int32_t *out_h) {
    if (!path || plen == 0 || size == 0) return 1;
    if (size > 256) size = 256;
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    if (!wpath) return 1;
    HICON icon = NULL;
    UINT icon_id = 0;
    if (PrivateExtractIconsW(wpath, 0, (int)size, (int)size, &icon, &icon_id, 1, 0) == 0 || !icon) {
        SHFILEINFOW sfi;
        memset(&sfi, 0, sizeof sfi);
        DWORD flags = SHGFI_ICON | (size <= 16 ? SHGFI_SMALLICON : SHGFI_LARGEICON);
        if (SHGetFileInfoW(wpath, 0, &sfi, sizeof sfi, flags)) icon = sfi.hIcon;
    }
    if (!icon) {
        SHFILEINFOW sfi;
        memset(&sfi, 0, sizeof sfi);
        if (SHGetFileInfoW(L"*", FILE_ATTRIBUTE_NORMAL, &sfi, sizeof sfi, SHGFI_ICON | SHGFI_USEFILEATTRIBUTES | SHGFI_LARGEICON)) icon = sfi.hIcon;
    }
    free(wpath);
    if (!icon) return 1;
    uint64_t need = (uint64_t)size * (uint64_t)size * 4;
    if (need > out_cap) { DestroyIcon(icon); return 1; }
    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof bmi);
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = (LONG)size;
    bmi.bmiHeader.biHeight = -(LONG)size;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    HDC screen = GetDC(NULL);
    HDC mem = CreateCompatibleDC(screen);
    void *bits = NULL;
    HBITMAP dib = CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
    int32_t rc = 1;
    if (dib && bits) {
        HGDIOBJ old = SelectObject(mem, dib);
        memset(bits, 0, (size_t)need);
        DrawIconEx(mem, 0, 0, icon, (int)size, (int)size, 0, NULL, DI_NORMAL);
        const uint8_t *src = (const uint8_t *)bits;
        int any_alpha = 0;
        for (uint64_t i = 0; i < (uint64_t)size * size; i++) {
            if (src[i * 4 + 3] != 0) { any_alpha = 1; break; }
        }
        for (uint64_t i = 0; i < (uint64_t)size * size; i++) {
            uint8_t b = src[i * 4 + 0];
            uint8_t g = src[i * 4 + 1];
            uint8_t r = src[i * 4 + 2];
            uint8_t a = src[i * 4 + 3];
            if (!any_alpha) a = (r || g || b) ? 255 : 0;
            out[i * 4 + 0] = r;
            out[i * 4 + 1] = g;
            out[i * 4 + 2] = b;
            out[i * 4 + 3] = a;
        }
        SelectObject(mem, old);
        if (out_w) *out_w = (int32_t)size;
        if (out_h) *out_h = (int32_t)size;
        rc = 0;
    }
    if (dib) DeleteObject(dib);
    if (mem) DeleteDC(mem);
    if (screen) ReleaseDC(NULL, screen);
    DestroyIcon(icon);
    return rc;
}

int32_t bloodfiles_set_wallpaper(const uint8_t *path, size_t plen) {
    if (!path || plen == 0) return 1;
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    if (!wpath) return 1;
    BOOL ok = SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, wpath, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
    free(wpath);
    return ok ? 0 : 1;
}
