#include "startup.h"

#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <string>

namespace {

HRESULT setStartupShortcut(const std::wstring& shortcutPath, const std::wstring& executable, bool enabled) {
    using Microsoft::WRL::ComPtr;

    ComPtr<IShellLinkW> shortcut;
    HRESULT status = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(shortcut.GetAddressOf()));
    if (FAILED(status)) {
        return status;
    }
    ComPtr<IPersistFile> file;
    if (FAILED(status = shortcut.As(&file))) {
        return status;
    }

    const DWORD attributes = GetFileAttributesW(shortcutPath.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES) {
        const DWORD unexpected = FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT;
        if (attributes & unexpected) {
            return HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);
        }
        if (FAILED(status = file->Load(shortcutPath.c_str(), STGM_READ))) {
            return status;
        }

        // Własność skrótu potwierdza ścieżka do bieżącego pliku wykonywalnego.
        std::wstring target(32'768, L'\0');
        status = shortcut->GetPath(target.data(), static_cast<int>(target.size()), nullptr, SLGP_RAWPATH);
        if (status != S_OK || CompareStringOrdinal(target.c_str(), -1, executable.c_str(), -1, TRUE) != CSTR_EQUAL) {
            return HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);
        }
        if (enabled || DeleteFileW(shortcutPath.c_str())) {
            return S_OK;
        }
        return HRESULT_FROM_WIN32(GetLastError());
    }

    const DWORD error = GetLastError();
    if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) {
        return HRESULT_FROM_WIN32(error);
    }
    if (!enabled) {
        return S_OK;
    }

    if (FAILED(status = shortcut->SetPath(executable.c_str()))
        || FAILED(status = shortcut->SetDescription(L"Scrapper"))) {
        return status;
    }
    return file->Save(shortcutPath.c_str(), TRUE);
}

} // namespace

HRESULT setAutostart(bool enabled) {
    std::wstring executable(32'768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    if (length == 0 || length == executable.size()) {
        return HRESULT_FROM_WIN32(GetLastError());
    }
    executable.resize(length);

    PWSTR startupFolder = nullptr;
    const HRESULT folderStatus = SHGetKnownFolderPath(FOLDERID_Startup, KF_FLAG_DEFAULT, nullptr, &startupFolder);
    if (FAILED(folderStatus)) {
        return folderStatus;
    }
    std::wstring shortcutPath{startupFolder};
    CoTaskMemFree(startupFolder);
    shortcutPath += L"\\Scrapper.lnk";
    return setStartupShortcut(shortcutPath, executable, enabled);
}
