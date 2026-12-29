// Native Windows file-system shims for BloodFiles (WinFs service).
#include "win_common.h"
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <objbase.h>
#include <winioctl.h>

typedef struct {
    ULONG ReparseTag;
    USHORT ReparseDataLength;
    USHORT Reserved;
    union {
        struct {
            USHORT SubstituteNameOffset;
            USHORT SubstituteNameLength;
            USHORT PrintNameOffset;
            USHORT PrintNameLength;
            ULONG Flags;
            WCHAR PathBuffer[1];
        } SymbolicLinkReparseBuffer;
        struct {
            USHORT SubstituteNameOffset;
            USHORT SubstituteNameLength;
            USHORT PrintNameOffset;
            USHORT PrintNameLength;
            WCHAR PathBuffer[1];
        } MountPointReparseBuffer;
    } u;
} BfReparseData;

// ---------------------------------------------------------------------------
// Listing and metadata
// ---------------------------------------------------------------------------

static void bf_append_item_fields(bf_buf *b, const wchar_t *name, DWORD attrs, uint64_t size,
                                  FILETIME created, FILETIME modified, FILETIME accessed) {
    bf_buf_append(b, "{");
    bf_buf_key_wide(b, "name", name);
    bf_buf_append(b, ",");
    bf_buf_key_str(b, "kind", bf_attr_kind(attrs));
    bf_buf_append(b, ",");
    bf_buf_key_u64(b, "size", size);
    bf_buf_append(b, ",");
    bf_buf_key_i64(b, "created", bf_filetime_to_ms(created));
    bf_buf_append(b, ",");
    bf_buf_key_i64(b, "modified", bf_filetime_to_ms(modified));
    bf_buf_append(b, ",");
    bf_buf_key_i64(b, "accessed", bf_filetime_to_ms(accessed));
    bf_buf_append(b, ",");
    bf_buf_key_bool(b, "hidden", (attrs & FILE_ATTRIBUTE_HIDDEN) != 0);
    bf_buf_append(b, ",");
    bf_buf_key_bool(b, "system", (attrs & FILE_ATTRIBUTE_SYSTEM) != 0);
    bf_buf_append(b, ",");
    bf_buf_key_bool(b, "readonly", (attrs & FILE_ATTRIBUTE_READONLY) != 0);
    bf_buf_append(b, ",");
    bf_buf_key_bool(b, "symlink", (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0);
    bf_buf_append(b, ",");
    bf_buf_key_u64(b, "attrs", (uint64_t)attrs);
    bf_buf_append(b, "}");
}

int32_t bloodfiles_list_dir(const uint8_t *path, size_t plen, uint8_t *out, size_t out_cap) {
    if (!path || plen == 0) return 0;
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    if (!wpath) return 0;
    size_t n = wcslen(wpath);
    wchar_t *pattern = (wchar_t *)malloc((n + 4) * sizeof(wchar_t));
    if (!pattern) { free(wpath); return 0; }
    wcscpy(pattern, wpath);
    if (n == 0 || (pattern[n - 1] != L'\\' && pattern[n - 1] != L'/')) wcscat(pattern, L"\\");
    wcscat(pattern, L"*");
    wchar_t *longpat = bf_long_wide(pattern);
    free(pattern);
    free(wpath);
    if (!longpat) return 0;

    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(longpat, &fd);
    free(longpat);
    if (h == INVALID_HANDLE_VALUE) return 0;

    bf_buf b;
    bf_buf_init(&b);
    bf_buf_append(&b, "[");
    int first = 1;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        if (!first) bf_buf_append(&b, ",");
        first = 0;
        uint64_t size = ((uint64_t)fd.nFileSizeHigh << 32) | (uint64_t)fd.nFileSizeLow;
        bf_append_item_fields(&b, fd.cFileName, fd.dwFileAttributes, size, fd.ftCreationTime, fd.ftLastWriteTime, fd.ftLastAccessTime);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    bf_buf_append(&b, "]");
    int32_t rc = bf_copy_out(&b, out, out_cap);
    bf_buf_free(&b);
    return rc;
}

int32_t bloodfiles_stat(const uint8_t *path, size_t plen, uint8_t *out, size_t out_cap) {
    if (!path || plen == 0) return 0;
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    if (!wpath) return 0;
    wchar_t *longp = bf_long_wide(wpath);
    if (!longp) { free(wpath); return 0; }
    WIN32_FILE_ATTRIBUTE_DATA fad;
    BOOL ok = GetFileAttributesExW(longp, GetFileExInfoStandard, &fad);
    free(longp);
    if (!ok) { free(wpath); return 0; }
    const wchar_t *name = wcsrchr(wpath, L'\\');
    name = name ? name + 1 : wpath;
    uint64_t size = ((uint64_t)fad.nFileSizeHigh << 32) | (uint64_t)fad.nFileSizeLow;
    bf_buf b;
    bf_buf_init(&b);
    bf_append_item_fields(&b, name, fad.dwFileAttributes, size, fad.ftCreationTime, fad.ftLastWriteTime, fad.ftLastAccessTime);
    free(wpath);
    int32_t rc = bf_copy_out(&b, out, out_cap);
    bf_buf_free(&b);
    return rc;
}

int32_t bloodfiles_attrs(const uint8_t *path, size_t plen) {
    if (!path || plen == 0) return -1;
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    if (!wpath) return -1;
    wchar_t *longp = bf_long_wide(wpath);
    DWORD attrs = longp ? GetFileAttributesW(longp) : INVALID_FILE_ATTRIBUTES;
    free(longp);
    free(wpath);
    if (attrs == INVALID_FILE_ATTRIBUTES) return -1;
    return (int32_t)attrs;
}

int32_t bloodfiles_set_attrs(const uint8_t *path, size_t plen, int32_t attrs) {
    if (!path || plen == 0) return 1;
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    if (!wpath) return 1;
    wchar_t *longp = bf_long_wide(wpath);
    BOOL ok = longp ? SetFileAttributesW(longp, (DWORD)attrs) : FALSE;
    free(longp);
    free(wpath);
    return ok ? 0 : 1;
}

int32_t bloodfiles_set_times(const uint8_t *path, size_t plen, int64_t created_ms, int64_t modified_ms, int64_t accessed_ms) {
    if (!path || plen == 0) return 1;
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    if (!wpath) return 1;
    wchar_t *longp = bf_long_wide(wpath);
    free(wpath);
    if (!longp) return 1;
    HANDLE h = CreateFileW(longp, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    free(longp);
    if (h == INVALID_HANDLE_VALUE) return 1;
    FILETIME fc, fm, fa;
    FILETIME *pc = NULL, *pm = NULL, *pa = NULL;
    if (created_ms > 0) { fc = bf_ms_to_filetime(created_ms); pc = &fc; }
    if (modified_ms > 0) { fm = bf_ms_to_filetime(modified_ms); pm = &fm; }
    if (accessed_ms > 0) { fa = bf_ms_to_filetime(accessed_ms); pa = &fa; }
    BOOL ok = SetFileTime(h, pc, pa, pm);
    CloseHandle(h);
    return ok ? 0 : 1;
}

// ---------------------------------------------------------------------------
// Recycle Bin
// ---------------------------------------------------------------------------

int32_t bloodfiles_trash(const uint8_t *path, size_t plen) {
    if (!path || plen == 0) return 1;
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    if (!wpath) return 1;
    wchar_t *longp = bf_long_wide(wpath);
    if (!longp) { free(wpath); return 1; }
    DWORD attrs = GetFileAttributesW(longp);
    free(longp);
    if (attrs == INVALID_FILE_ATTRIBUTES) { free(wpath); return 1; }
    size_t n = wcslen(wpath);
    wchar_t *from = (wchar_t *)malloc((n + 2) * sizeof(wchar_t));
    if (!from) { free(wpath); return 1; }
    wcscpy(from, wpath);
    from[n] = 0;
    from[n + 1] = 0;
    free(wpath);
    SHFILEOPSTRUCTW op;
    memset(&op, 0, sizeof op);
    op.wFunc = FO_DELETE;
    op.pFrom = from;
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    int res = SHFileOperationW(&op);
    int aborted = op.fAnyOperationsAborted;
    free(from);
    return (res == 0 && !aborted) ? 0 : 1;
}

int32_t bloodfiles_empty_recycle_bin(void) {
    HRESULT hr = SHEmptyRecycleBinW(NULL, NULL, SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND);
    if (hr == S_OK || hr == S_FALSE || hr == E_UNEXPECTED) return 0;
    return 1;
}

int32_t bloodfiles_recycle_info(uint8_t *out, size_t out_cap) {
    SHQUERYRBINFO info;
    memset(&info, 0, sizeof info);
    info.cbSize = sizeof info;
    SHQueryRecycleBinW(NULL, &info);
    bf_buf b;
    bf_buf_init(&b);
    bf_buf_append(&b, "{");
    bf_buf_key_u64(&b, "count", (uint64_t)(info.i64NumItems > 0 ? info.i64NumItems : 0));
    bf_buf_append(&b, ",");
    bf_buf_key_u64(&b, "size", (uint64_t)(info.i64Size > 0 ? info.i64Size : 0));
    bf_buf_append(&b, "}");
    int32_t rc = bf_copy_out(&b, out, out_cap);
    bf_buf_free(&b);
    return rc;
}

static int bf_read_recycle_meta(const wchar_t *meta_path, wchar_t **out_original, int64_t *out_deleted, uint64_t *out_size) {
    HANDLE h = CreateFileW(meta_path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    uint8_t buf[8192];
    DWORD got = 0;
    BOOL ok = ReadFile(h, buf, sizeof buf, &got, NULL);
    CloseHandle(h);
    if (!ok || got < 24) return 0;
    uint64_t version = 0;
    memcpy(&version, buf, 8);
    uint64_t size = 0;
    memcpy(&size, buf + 8, 8);
    uint64_t ft_raw = 0;
    memcpy(&ft_raw, buf + 16, 8);
    FILETIME ft;
    ft.dwLowDateTime = (DWORD)(ft_raw & 0xFFFFFFFFULL);
    ft.dwHighDateTime = (DWORD)(ft_raw >> 32);
    if (out_deleted) *out_deleted = bf_filetime_to_ms(ft);
    if (out_size) *out_size = size;
    wchar_t *path = NULL;
    if (got >= 28) {
        uint32_t chars = 0;
        memcpy(&chars, buf + 24, 4);
        if (chars > 4096) chars = 4096;
        size_t avail = (got - 28) / 2;
        if ((size_t)chars > avail) chars = (uint32_t)avail;
        path = (wchar_t *)malloc(((size_t)chars + 1) * sizeof(wchar_t));
        if (path) {
            memcpy(path, buf + 28, (size_t)chars * 2);
            path[chars] = 0;
        }
    } else if (got > 24) {
        size_t avail = (got - 24) / 2;
        if (avail > 260) avail = 260;
        wchar_t *tmp = (wchar_t *)malloc((avail + 1) * sizeof(wchar_t));
        if (tmp) {
            memcpy(tmp, buf + 24, avail * 2);
            tmp[avail] = 0;
            size_t len = wcslen(tmp);
            path = (wchar_t *)malloc((len + 1) * sizeof(wchar_t));
            if (path) wcscpy(path, tmp);
            free(tmp);
        }
    }
    if (!path) return 0;
    if (out_original) *out_original = path; else free(path);
    return 1;
}

int32_t bloodfiles_recycle_list(uint8_t *out, size_t out_cap) {
    bf_buf b;
    bf_buf_init(&b);
    bf_buf_append(&b, "[");
    int first = 1;
    for (wchar_t drive = L'A'; drive <= L'Z'; drive++) {
        wchar_t bin_dir[MAX_PATH];
        _snwprintf(bin_dir, MAX_PATH, L"%c:\\$Recycle.Bin", drive);
        DWORD battrs = GetFileAttributesW(bin_dir);
        if (battrs == INVALID_FILE_ATTRIBUTES || !(battrs & FILE_ATTRIBUTE_DIRECTORY)) continue;
        wchar_t search[MAX_PATH];
        _snwprintf(search, MAX_PATH, L"%ls\\*", bin_dir);
        wchar_t *long_search = bf_long_wide(search);
        if (!long_search) continue;
        WIN32_FIND_DATAW sfd;
        HANDLE sh = FindFirstFileW(long_search, &sfd);
        free(long_search);
        if (sh == INVALID_HANDLE_VALUE) continue;
        do {
            if (!(sfd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (wcscmp(sfd.cFileName, L".") == 0 || wcscmp(sfd.cFileName, L"..") == 0) continue;
            wchar_t sid_dir[MAX_PATH * 2];
            _snwprintf(sid_dir, MAX_PATH * 2, L"%ls\\%ls", bin_dir, sfd.cFileName);
            wchar_t meta_search[MAX_PATH * 2 + 8];
            _snwprintf(meta_search, MAX_PATH * 2 + 8, L"%ls\\$I*", sid_dir);
            wchar_t *long_meta = bf_long_wide(meta_search);
            if (!long_meta) continue;
            WIN32_FIND_DATAW mfd;
            HANDLE mh = FindFirstFileW(long_meta, &mfd);
            free(long_meta);
            if (mh == INVALID_HANDLE_VALUE) continue;
            do {
                if (mfd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                wchar_t meta_path[MAX_PATH * 2 + 300];
                _snwprintf(meta_path, MAX_PATH * 2 + 300, L"%ls\\%ls", sid_dir, mfd.cFileName);
                wchar_t *long_meta_file = bf_long_wide(meta_path);
                if (!long_meta_file) continue;
                wchar_t *original = NULL;
                int64_t deleted = 0;
                uint64_t size = 0;
                int ok = bf_read_recycle_meta(long_meta_file, &original, &deleted, &size);
                free(long_meta_file);
                if (!ok) continue;
                wchar_t data_name[MAX_PATH];
                _snwprintf(data_name, MAX_PATH, L"$R%ls", mfd.cFileName + 2);
                wchar_t data_path[MAX_PATH * 2 + 300];
                _snwprintf(data_path, MAX_PATH * 2 + 300, L"%ls\\%ls", sid_dir, data_name);
                wchar_t *long_data = bf_long_wide(data_path);
                DWORD dattrs = long_data ? GetFileAttributesW(long_data) : INVALID_FILE_ATTRIBUTES;
                free(long_data);
                if (dattrs == INVALID_FILE_ATTRIBUTES) { free(original); continue; }
                int is_folder = (dattrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
                const wchar_t *orig_name = wcsrchr(original, L'\\');
                orig_name = orig_name ? orig_name + 1 : original;
                wchar_t fallback_name[MAX_PATH];
                if (orig_name[0] == 0) {
                    wcscpy(fallback_name, data_name + 2);
                    orig_name = fallback_name;
                }
                if (!first) bf_buf_append(&b, ",");
                first = 0;
                bf_buf_append(&b, "{");
                bf_buf_key_wide(&b, "name", orig_name);
                bf_buf_append(&b, ",");
                bf_buf_key_wide(&b, "data", data_path);
                bf_buf_append(&b, ",");
                bf_buf_key_wide(&b, "meta", meta_path);
                bf_buf_append(&b, ",");
                bf_buf_key_wide(&b, "original", original);
                bf_buf_append(&b, ",");
                bf_buf_key_i64(&b, "deleted", deleted);
                bf_buf_append(&b, ",");
                bf_buf_key_u64(&b, "size", is_folder ? 0 : size);
                bf_buf_append(&b, ",");
                bf_buf_key_bool(&b, "folder", is_folder);
                bf_buf_append(&b, "}");
                free(original);
            } while (FindNextFileW(mh, &mfd));
            FindClose(mh);
        } while (FindNextFileW(sh, &sfd));
        FindClose(sh);
    }
    bf_buf_append(&b, "]");
    int32_t rc = bf_copy_out(&b, out, out_cap);
    bf_buf_free(&b);
    return rc;
}

// ---------------------------------------------------------------------------
// Shortcuts, watchers, ADS, links
// ---------------------------------------------------------------------------

int32_t bloodfiles_create_shortcut(const uint8_t *lnk, size_t lnk_len, const uint8_t *target, size_t target_len,
                                   const uint8_t *args, size_t args_len, const uint8_t *desc, size_t desc_len,
                                   const uint8_t *workdir, size_t workdir_len) {
    wchar_t *wlnk = bf_utf8_to_wide(lnk, lnk_len);
    wchar_t *wtarget = bf_utf8_to_wide(target, target_len);
    wchar_t *wargs = bf_utf8_to_wide(args, args_len);
    wchar_t *wdesc = bf_utf8_to_wide(desc, desc_len);
    wchar_t *wdir = bf_utf8_to_wide(workdir, workdir_len);
    if (!wlnk || !wtarget) {
        free(wlnk); free(wtarget); free(wargs); free(wdesc); free(wdir);
        return 1;
    }
    HRESULT init = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    int uninit = (init == S_OK || init == S_FALSE);
    IShellLinkW *link = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&link);
    int32_t rc = 1;
    if (SUCCEEDED(hr) && link) {
        link->lpVtbl->SetPath(link, wtarget);
        if (wargs && wargs[0]) link->lpVtbl->SetArguments(link, wargs);
        if (wdesc && wdesc[0]) link->lpVtbl->SetDescription(link, wdesc);
        if (wdir && wdir[0]) link->lpVtbl->SetWorkingDirectory(link, wdir);
        IPersistFile *pf = NULL;
        hr = link->lpVtbl->QueryInterface(link, &IID_IPersistFile, (void **)&pf);
        if (SUCCEEDED(hr) && pf) {
            hr = pf->lpVtbl->Save(pf, wlnk, TRUE);
            pf->lpVtbl->Release(pf);
            if (SUCCEEDED(hr)) rc = 0;
        }
        link->lpVtbl->Release(link);
    }
    if (uninit) CoUninitialize();
    free(wlnk); free(wtarget); free(wargs); free(wdesc); free(wdir);
    return rc;
}

typedef struct {
    wchar_t *name;
    uint64_t size;
    int64_t mtime;
    int is_dir;
} BfWatchItem;

typedef struct {
    wchar_t *dir;
    BfWatchItem *items;
    size_t count;
} BfWatch;

static void bf_watch_free_items(BfWatch *w) {
    if (!w) return;
    for (size_t i = 0; i < w->count; i++) free(w->items[i].name);
    free(w->items);
    w->items = NULL;
    w->count = 0;
}

static void bf_watch_snapshot(BfWatch *w, BfWatchItem **out_items, size_t *out_count) {
    *out_items = NULL;
    *out_count = 0;
    size_t n = wcslen(w->dir);
    wchar_t *pattern = (wchar_t *)malloc((n + 4) * sizeof(wchar_t));
    if (!pattern) return;
    wcscpy(pattern, w->dir);
    if (n == 0 || pattern[n - 1] != L'\\') wcscat(pattern, L"\\");
    wcscat(pattern, L"*");
    wchar_t *longp = bf_long_wide(pattern);
    free(pattern);
    if (!longp) return;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(longp, &fd);
    free(longp);
    if (h == INVALID_HANDLE_VALUE) return;
    size_t cap = 32, count = 0;
    BfWatchItem *items = (BfWatchItem *)malloc(cap * sizeof(BfWatchItem));
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        if (count == cap) {
            cap *= 2;
            BfWatchItem *grown = (BfWatchItem *)realloc(items, cap * sizeof(BfWatchItem));
            if (!grown) break;
            items = grown;
        }
        size_t len = wcslen(fd.cFileName);
        wchar_t *copy = (wchar_t *)malloc((len + 1) * sizeof(wchar_t));
        if (!copy) continue;
        wcscpy(copy, fd.cFileName);
        items[count].name = copy;
        items[count].size = ((uint64_t)fd.nFileSizeHigh << 32) | (uint64_t)fd.nFileSizeLow;
        items[count].mtime = bf_filetime_to_ms(fd.ftLastWriteTime);
        items[count].is_dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        count++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    *out_items = items;
    *out_count = count;
}

uint64_t bloodfiles_watch_start(const uint8_t *path, size_t plen) {
    if (!path || plen == 0) return 0;
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    if (!wpath) return 0;
    wchar_t *longp = bf_long_wide(wpath);
    DWORD attrs = longp ? GetFileAttributesW(longp) : INVALID_FILE_ATTRIBUTES;
    free(longp);
    if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
        free(wpath);
        return 0;
    }
    BfWatch *w = (BfWatch *)calloc(1, sizeof(BfWatch));
    if (!w) { free(wpath); return 0; }
    w->dir = wpath;
    bf_watch_snapshot(w, &w->items, &w->count);
    return (uint64_t)(uintptr_t)w;
}

static BfWatchItem *bf_find_item(BfWatchItem *items, size_t count, const wchar_t *name) {
    for (size_t i = 0; i < count; i++) {
        if (wcscmp(items[i].name, name) == 0) return &items[i];
    }
    return NULL;
}

int32_t bloodfiles_watch_poll(uint64_t handle, uint8_t *out, size_t out_cap) {
    BfWatch *w = (BfWatch *)(uintptr_t)handle;
    if (!w) return 0;
    BfWatchItem *now = NULL;
    size_t now_count = 0;
    bf_watch_snapshot(w, &now, &now_count);
    bf_buf b;
    bf_buf_init(&b);
    bf_buf_append(&b, "[");
    int first = 1;
    // created / modified
    for (size_t i = 0; i < now_count; i++) {
        BfWatchItem *old = bf_find_item(w->items, w->count, now[i].name);
        const char *action = NULL;
        if (!old) action = "created";
        else if (old->mtime != now[i].mtime || old->size != now[i].size) action = "modified";
        if (!action) continue;
        if (!first) bf_buf_append(&b, ",");
        first = 0;
        bf_buf_append(&b, "{");
        bf_buf_key_str(&b, "action", action);
        bf_buf_append(&b, ",");
        bf_buf_key_wide(&b, "path", now[i].name);
        bf_buf_append(&b, "}");
    }
    // deleted
    for (size_t i = 0; i < w->count; i++) {
        if (bf_find_item(now, now_count, w->items[i].name)) continue;
        if (!first) bf_buf_append(&b, ",");
        first = 0;
        bf_buf_append(&b, "{");
        bf_buf_key_str(&b, "action", "deleted");
        bf_buf_append(&b, ",");
        bf_buf_key_wide(&b, "path", w->items[i].name);
        bf_buf_append(&b, "}");
    }
    bf_buf_append(&b, "]");
    for (size_t i = 0; i < now_count; i++) free(now[i].name);
    free(now);
    bf_watch_free_items(w);
    w->items = now;
    w->count = now_count;
    int32_t rc = bf_copy_out(&b, out, out_cap);
    bf_buf_free(&b);
    return rc;
}

void bloodfiles_watch_close(uint64_t handle) {
    BfWatch *w = (BfWatch *)(uintptr_t)handle;
    if (!w) return;
    bf_watch_free_items(w);
    free(w->dir);
    free(w);
}

int32_t bloodfiles_ads_list(const uint8_t *path, size_t plen, uint8_t *out, size_t out_cap) {
    if (!path || plen == 0) return 0;
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    if (!wpath) return 0;
    wchar_t *longp = bf_long_wide(wpath);
    free(wpath);
    if (!longp) return 0;
    DWORD attrs = GetFileAttributesW(longp);
    if (attrs == INVALID_FILE_ATTRIBUTES) { free(longp); return 0; }
    bf_buf b;
    bf_buf_init(&b);
    bf_buf_append(&b, "[");
    WIN32_FIND_STREAM_DATA sd;
    HANDLE h = FindFirstStreamW(longp, FindStreamInfoStandard, &sd, 0);
    int first = 1;
    if (h != INVALID_HANDLE_VALUE) {
        do {
            // cStreamName looks like ":$DATA" or ":name:$DATA"
            const wchar_t *sname = sd.cStreamName;
            if (!sname || sname[0] != L':') continue;
            const wchar_t *end = wcsstr(sname, L":$DATA");
            if (!end) continue;
            size_t len = (size_t)(end - (sname + 1));
            if (len == 0) continue; // unnamed default stream
            wchar_t name[300];
            if (len >= 300) len = 299;
            memcpy(name, sname + 1, len * sizeof(wchar_t));
            name[len] = 0;
            if (!first) bf_buf_append(&b, ",");
            first = 0;
            bf_buf_append_wide_json_str(&b, name);
        } while (FindNextStreamW(h, &sd));
        FindClose(h);
    }
    free(longp);
    bf_buf_append(&b, "]");
    int32_t rc = bf_copy_out(&b, out, out_cap);
    bf_buf_free(&b);
    return rc;
}

int32_t bloodfiles_ads_read(const uint8_t *path, size_t plen, uint8_t *out, size_t out_cap) {
    if (!path || plen == 0) return 0;
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    if (!wpath) return 0;
    wchar_t *longp = bf_long_wide(wpath);
    free(wpath);
    if (!longp) return 0;
    HANDLE h = CreateFileW(longp, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    free(longp);
    if (h == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0) { CloseHandle(h); return 0; }
    if ((uint64_t)sz.QuadPart > out_cap) { CloseHandle(h); return -2; }
    DWORD got = 0;
    BOOL ok = sz.QuadPart == 0 ? TRUE : ReadFile(h, out, (DWORD)sz.QuadPart, &got, NULL);
    CloseHandle(h);
    if (!ok) return 0;
    return (int32_t)got;
}

int32_t bloodfiles_ads_write(const uint8_t *path, size_t plen, const uint8_t *data, size_t dlen) {
    if (!path || plen == 0) return 1;
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    if (!wpath) return 1;
    wchar_t *longp = bf_long_wide(wpath);
    free(wpath);
    if (!longp) return 1;
    HANDLE h = CreateFileW(longp, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    free(longp);
    if (h == INVALID_HANDLE_VALUE) return 1;
    DWORD written = 0;
    BOOL ok = dlen == 0 ? TRUE : WriteFile(h, data, (DWORD)dlen, &written, NULL);
    CloseHandle(h);
    return (ok && written == (DWORD)dlen) ? 0 : 1;
}

int32_t bloodfiles_ads_delete(const uint8_t *path, size_t plen) {
    if (!path || plen == 0) return 1;
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    if (!wpath) return 1;
    wchar_t *longp = bf_long_wide(wpath);
    free(wpath);
    if (!longp) return 1;
    BOOL ok = DeleteFileW(longp);
    free(longp);
    return ok ? 0 : 1;
}

int32_t bloodfiles_symlink_target(const uint8_t *path, size_t plen, uint8_t *out, size_t out_cap) {
    if (!path || plen == 0) return 0;
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    if (!wpath) return 0;
    wchar_t *longp = bf_long_wide(wpath);
    if (!longp) { free(wpath); return 0; }
    HANDLE h = CreateFileW(longp, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) { free(longp); free(wpath); return 0; }
    uint8_t buf[16 * 1024];
    DWORD returned = 0;
    int32_t rc = 0;
    if (DeviceIoControl(h, FSCTL_GET_REPARSE_POINT, NULL, 0, buf, sizeof buf, &returned, NULL)) {
        BfReparseData *rdb = (BfReparseData *)buf;
        wchar_t target[1024];
        target[0] = 0;
        if (rdb->ReparseTag == IO_REPARSE_TAG_SYMLINK) {
            USHORT sub_off = rdb->u.SymbolicLinkReparseBuffer.SubstituteNameOffset / 2;
            USHORT sub_len = rdb->u.SymbolicLinkReparseBuffer.SubstituteNameLength / 2;
            USHORT print_off = rdb->u.SymbolicLinkReparseBuffer.PrintNameOffset / 2;
            USHORT print_len = rdb->u.SymbolicLinkReparseBuffer.PrintNameLength / 2;
            const wchar_t *base = rdb->u.SymbolicLinkReparseBuffer.PathBuffer;
            const wchar_t *src = print_len > 0 ? base + print_off : base + sub_off;
            size_t len = print_len > 0 ? print_len : sub_len;
            if (len > 1023) len = 1023;
            memcpy(target, src, len * sizeof(wchar_t));
            target[len] = 0;
        } else if (rdb->ReparseTag == IO_REPARSE_TAG_MOUNT_POINT) {
            USHORT sub_off = rdb->u.MountPointReparseBuffer.SubstituteNameOffset / 2;
            USHORT sub_len = rdb->u.MountPointReparseBuffer.SubstituteNameLength / 2;
            const wchar_t *base = rdb->u.MountPointReparseBuffer.PathBuffer;
            size_t len = sub_len > 1023 ? 1023 : sub_len;
            memcpy(target, base + sub_off, len * sizeof(wchar_t));
            target[len] = 0;
        }
        if (target[0]) {
            const wchar_t *t = target;
            if (wcsncmp(t, L"\\??\\", 4) == 0) t += 4;
            else if (wcsncmp(t, L"\\\\?\\", 4) == 0) t += 4;
            rc = bf_wide_to_utf8_buf(t, out, out_cap);
        }
    }
    if (rc == 0) {
        wchar_t final_path[4096];
        DWORD n = GetFinalPathNameByHandleW(h, final_path, 4096, VOLUME_NAME_DOS);
        if (n > 0 && n < 4096) {
            wchar_t stripped[4096];
            bf_strip_long_prefix(final_path, stripped, 4096);
            if (_wcsicmp(stripped, wpath) != 0 && _wcsicmp(stripped, longp) != 0) {
                rc = bf_wide_to_utf8_buf(stripped, out, out_cap);
            }
        }
    }
    CloseHandle(h);
    free(longp);
    free(wpath);
    return rc;
}

int32_t bloodfiles_long_path(const uint8_t *path, size_t plen, uint8_t *out, size_t out_cap) {
    if (!path || plen == 0) return 0;
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    if (!wpath) return 0;
    wchar_t *longp = bf_long_wide(wpath);
    free(wpath);
    if (!longp) return 0;
    int32_t rc = bf_wide_to_utf8_buf(longp, out, out_cap);
    free(longp);
    return rc;
}

int32_t bloodfiles_is_elevated(void) {
    HANDLE token = NULL;
    int elevated = 0;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        TOKEN_ELEVATION elev;
        DWORD len = 0;
        if (GetTokenInformation(token, TokenElevation, &elev, sizeof elev, &len)) {
            elevated = elev.TokenIsElevated ? 1 : 0;
        }
        CloseHandle(token);
    }
    return elevated;
}

int32_t bloodfiles_free_space(const uint8_t *path, size_t plen, uint64_t *free_bytes, uint64_t *total_bytes) {
    if (!path || plen == 0) return 1;
    wchar_t *wpath = bf_utf8_to_wide(path, plen);
    if (!wpath) return 1;
    wchar_t *longp = bf_long_wide(wpath);
    free(wpath);
    if (!longp) return 1;
    ULARGE_INTEGER avail, total, free_total;
    BOOL ok = GetDiskFreeSpaceExW(longp, &avail, &total, &free_total);
    free(longp);
    if (!ok) return 1;
    if (free_bytes) *free_bytes = avail.QuadPart;
    if (total_bytes) *total_bytes = total.QuadPart;
    return 0;
}

int32_t bloodfiles_create_hardlink(const uint8_t *link, size_t llen, const uint8_t *target, size_t tlen) {
    wchar_t *wl = bf_utf8_to_wide(link, llen);
    wchar_t *wt = bf_utf8_to_wide(target, tlen);
    if (!wl || !wt) { free(wl); free(wt); return 1; }
    wchar_t *ll = bf_long_wide(wl);
    wchar_t *lt = bf_long_wide(wt);
    free(wl); free(wt);
    BOOL ok = ll && lt ? CreateHardLinkW(ll, lt, NULL) : FALSE;
    free(ll); free(lt);
    return ok ? 0 : 1;
}

int32_t bloodfiles_create_symlink(const uint8_t *link, size_t llen, const uint8_t *target, size_t tlen, int32_t is_dir) {
    wchar_t *wl = bf_utf8_to_wide(link, llen);
    wchar_t *wt = bf_utf8_to_wide(target, tlen);
    if (!wl || !wt) { free(wl); free(wt); return 1; }
    wchar_t *ll = bf_long_wide(wl);
    wchar_t *lt = bf_long_wide(wt);
    free(wl); free(wt);
    DWORD flags = is_dir ? SYMBOLIC_LINK_FLAG_DIRECTORY : 0;
    flags |= 0x2; // SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE
    BOOL ok = ll && lt ? CreateSymbolicLinkW(ll, lt, flags) : FALSE;
    free(ll); free(lt);
    return ok ? 0 : 1;
}

int64_t bloodfiles_now_ms(void) {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    return bf_filetime_to_ms(ft);
}
