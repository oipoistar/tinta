#include "file_utils.h"
#include "document.h"
#include "utils.h"

#include <algorithm>

void updateFileWriteTime(App& app) {
    if (app.currentFile.empty()) return;
    std::wstring widePath = toWide(app.currentFile);
    HANDLE h = CreateFileW(widePath.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        GetFileTime(h, nullptr, nullptr, &app.lastFileWriteTime);
        CloseHandle(h);
    }
}

bool isRootPath(const std::wstring& path) {
    if (path.length() == 3 && path[1] == L':' && (path[2] == L'\\' || path[2] == L'/')) {
        return true;
    }
    return false;
}

std::wstring getParentPath(const std::wstring& path) {
    if (path.empty()) return path;
    // Remove trailing slash if present
    std::wstring p = path;
    while (!p.empty() && (p.back() == L'\\' || p.back() == L'/')) {
        p.pop_back();
    }
    // Find last separator
    size_t pos = p.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return p;
    // Handle root case (C:\ -> C:\)
    if (pos == 2 && p[1] == L':') return p.substr(0, 3);
    return p.substr(0, pos);
}

std::wstring getDirectoryFromFile(const std::string& filePath) {
    std::wstring wide = toWide(filePath);
    size_t pos = wide.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return L".";
    return wide.substr(0, pos);
}

const std::wstring& launchDirectory() {
    static const std::wstring directory = [] {
        DWORD capacity = GetCurrentDirectoryW(0, nullptr);
        std::wstring current(capacity, L'\0');
        DWORD length = capacity ? GetCurrentDirectoryW(capacity, current.data()) : 0;
        current.resize(length && length < capacity ? length : 0);
        return current;
    }();
    return directory;
}

void parkWorkingDirectory() {
    launchDirectory();  // capture it before the first move
    wchar_t system[MAX_PATH];
    UINT length = GetSystemDirectoryW(system, MAX_PATH);
    if (length && length < MAX_PATH) SetCurrentDirectoryW(system);
}

bool runOpenFileDialog(OPENFILENAMEW& ofn) {
    bool picked = GetOpenFileNameW(&ofn) != FALSE;
    parkWorkingDirectory();
    return picked;
}

bool runSaveFileDialog(OPENFILENAMEW& ofn) {
    bool picked = GetSaveFileNameW(&ofn) != FALSE;
    parkWorkingDirectory();
    return picked;
}

void populateFolderItems(App& app, bool filesOnly) {
    app.folderPreview = {};
    app.folderFilesOnly = filesOnly;
    app.folderItems.clear();
    app.hoveredFolderIndex = -1;
    app.folderBrowserScroll = 0.0f;

    if (app.folderBrowserPath.empty()) return;

    // Add ".." entry if not at root
    if (!filesOnly && !isRootPath(app.folderBrowserPath)) {
        app.folderItems.push_back({L"..", true});
    }

    // Build search pattern
    std::wstring searchPath = app.folderBrowserPath;
    if (searchPath.back() != L'\\' && searchPath.back() != L'/') {
        searchPath += L'\\';
    }
    searchPath += L"*";

    WIN32_FIND_DATAW findData;
    HANDLE hFind = FindFirstFileW(searchPath.c_str(), &findData);
    if (hFind == INVALID_HANDLE_VALUE) return;

    std::vector<App::FolderItem> folders;
    std::vector<App::FolderItem> files;

    do {
        std::wstring name = findData.cFileName;

        // Skip . and ..
        if (name == L"." || name == L"..") continue;

        // Skip hidden files
        if (findData.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) continue;

        if (findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!filesOnly) folders.push_back({name, true});
        } else if (isSupportedDocumentPath(name)) {
            files.push_back({name, false});
        }
    } while (FindNextFileW(hFind, &findData));

    FindClose(hFind);

    // Sort alphabetically (case-insensitive)
    auto cmpFunc = [](const App::FolderItem& a, const App::FolderItem& b) {
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    };
    std::sort(folders.begin(), folders.end(), cmpFunc);
    std::sort(files.begin(), files.end(), cmpFunc);

    // Add folders first, then files
    for (auto& f : folders) app.folderItems.push_back(std::move(f));
    for (auto& f : files) app.folderItems.push_back(std::move(f));
}
