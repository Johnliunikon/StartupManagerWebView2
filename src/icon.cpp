#include "common.h"
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <commoncontrols.h>
#include <map>
#include <cstdio>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "shlwapi.lib")

namespace {

std::map<std::string, std::vector<BYTE>> g_icons;

std::string KeyFor(const std::wstring& text) {
    unsigned long long h = 1469598103934665603ULL;
    std::string u = U8(ToLower(text));
    for (unsigned char c : u) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    char buf[32];
    sprintf_s(buf, sizeof(buf), "%016llx", h);
    return std::string(buf);
}

std::wstring TrimQuotes(const std::wstring& s) {
    std::wstring t = Trim(s);
    if (t.size() >= 2 && t.front() == L'"' && t.back() == L'"') return t.substr(1, t.size() - 2);
    return t;
}

std::wstring ResolveTarget(const std::wstring& raw) {
    std::wstring cmd = Trim(raw);
    if (cmd.empty()) return L"";
    std::wstring candidate;
    if (cmd[0] == L'"') {
        size_t end = cmd.find(L'"', 1);
        candidate = (end == std::wstring::npos) ? cmd.substr(1) : cmd.substr(1, end - 1);
    } else {
        std::wstring low = ToLower(cmd);
        size_t pos = low.find(L".exe");
        if (pos != std::wstring::npos) candidate = cmd.substr(0, pos + 4);
        else {
            size_t sp = cmd.find(L' ');
            candidate = (sp == std::wstring::npos) ? cmd : cmd.substr(0, sp);
        }
    }

    if (!candidate.empty()) {
        std::wstring low = ToLower(candidate);
        if (low.size() > 4 && low.compare(low.size() - 4, 4, L".lnk") == 0) {
            IShellLinkW* link = nullptr;
            if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                           (void**)&link)) && link) {
                IPersistFile* pf = nullptr;
                if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, (void**)&pf)) && pf) {
                    if (SUCCEEDED(pf->Load(candidate.c_str(), STGM_READ))) {
                        wchar_t target[MAX_PATH * 2] = {0};
                        WIN32_FIND_DATAW wfd;
                        if (SUCCEEDED(link->GetPath(target, (int)(sizeof(target) / sizeof(target[0])), &wfd, 0)) &&
                            target[0]) {
                            candidate = target;
                        }
                    }
                    pf->Release();
                }
                link->Release();
            }
        }
    }
    return candidate;
}

HICON LoadIconForFile(const std::wstring& path, bool exists) {
    HICON icon = nullptr;
    SHFILEINFOW sfi = {0};
    DWORD flags = SHGFI_SYSICONINDEX;
    if (!exists) flags |= SHGFI_USEFILEATTRIBUTES;
    if (SHGetFileInfoW(path.c_str(), exists ? 0 : FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi), flags)) {
        IImageList* list = nullptr;
        if (SUCCEEDED(SHGetImageList(SHIL_EXTRALARGE, IID_IImageList, (void**)&list)) && list) {
            list->GetIcon(sfi.iIcon, ILD_TRANSPARENT, &icon);
            list->Release();
        }
        if (!icon && SUCCEEDED(SHGetImageList(SHIL_LARGE, IID_IImageList, (void**)&list)) && list) {
            list->GetIcon(sfi.iIcon, ILD_TRANSPARENT, &icon);
            list->Release();
        }
    }
    if (!icon) {
        SHFILEINFOW sfi2 = {0};
        if (SHGetFileInfoW(path.c_str(), exists ? 0 : FILE_ATTRIBUTE_NORMAL, &sfi2, sizeof(sfi2),
                           SHGFI_ICON | SHGFI_LARGEICON | (exists ? 0 : SHGFI_USEFILEATTRIBUTES))) {
            icon = sfi2.hIcon;
        }
    }
    return icon;
}

HRESULT HIconToPng(HICON hIcon, std::vector<BYTE>& out) {
    out.clear();
    IWICImagingFactory* fac = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory,
                                  (void**)&fac);
    if (FAILED(hr) || !fac) return hr;

    IWICBitmap* bmp = nullptr;
    hr = fac->CreateBitmapFromHICON(hIcon, &bmp);
    if (FAILED(hr) || !bmp) { fac->Release(); return hr; }

    IStream* stream = nullptr;
    hr = CreateStreamOnHGlobal(nullptr, TRUE, &stream);

    IWICBitmapEncoder* enc = nullptr;
    if (SUCCEEDED(hr)) hr = fac->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc);
    if (SUCCEEDED(hr) && enc) hr = enc->Initialize(stream, WICBitmapEncoderNoCache);

    IWICBitmapFrameEncode* frame = nullptr;
    IPropertyBag2* props = nullptr;
    if (SUCCEEDED(hr) && enc) hr = enc->CreateNewFrame(&frame, &props);
    if (SUCCEEDED(hr) && frame) hr = frame->Initialize(props);

    UINT w = 0, h = 0;
    if (SUCCEEDED(hr)) hr = bmp->GetSize(&w, &h);
    if (SUCCEEDED(hr) && frame) hr = frame->SetSize(w, h);

    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    if (SUCCEEDED(hr) && frame) hr = frame->SetPixelFormat(&fmt);
    if (SUCCEEDED(hr) && frame) hr = frame->WriteSource(bmp, nullptr);
    if (SUCCEEDED(hr) && frame) hr = frame->Commit();
    if (SUCCEEDED(hr) && enc) hr = enc->Commit();

    if (SUCCEEDED(hr) && stream) {
        STATSTG stat = {0};
        if (SUCCEEDED(stream->Stat(&stat, STATFLAG_NONAME)) && stat.cbSize.QuadPart > 0) {
            HGLOBAL mem = nullptr;
            if (SUCCEEDED(GetHGlobalFromStream(stream, &mem)) && mem) {
                void* p = GlobalLock(mem);
                if (p) {
                    out.assign((BYTE*)p, (BYTE*)p + (size_t)stat.cbSize.QuadPart);
                    GlobalUnlock(mem);
                }
            }
        }
    }

    if (props) props->Release();
    if (frame) frame->Release();
    if (enc) enc->Release();
    if (stream) stream->Release();
    bmp->Release();
    fac->Release();
    return hr;
}

}  // namespace

void IconsForTargets(const std::vector<std::wstring>& targets, std::string& keysJson, std::string& resultsJson) {
    std::string keys = "{";
    std::string results = "{";
    bool firstKey = true, firstRes = true;

    for (const auto& raw : targets) {
        std::wstring target = Trim(raw);
        if (target.empty()) continue;
        std::string key = KeyFor(target);

        if (!firstKey) keys += ",";
        firstKey = false;
        keys += "\"" + JsonEscW(target) + "\":\"" + key + "\"";

        if (!firstRes) results += ",";
        firstRes = false;

        auto cached = g_icons.find(key);
        if (cached != g_icons.end() && !cached->second.empty()) {
            results += "\"" + key + "\":{\"ok\":true}";
            continue;
        }

        std::wstring file = ResolveTarget(target);
        bool exists = false;
        if (!file.empty()) {
            DWORD attr = GetFileAttributesW(file.c_str());
            exists = attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
        }
        HICON icon = LoadIconForFile(file.empty() ? target : file, exists);
        if (!icon) {
            results += "\"" + key + "\":{\"ok\":false,\"error\":\"icon not found\"}";
            continue;
        }
        std::vector<BYTE> png;
        HRESULT hr = HIconToPng(icon, png);
        DestroyIcon(icon);
        if (SUCCEEDED(hr) && !png.empty()) {
            g_icons[key] = png;
            results += "\"" + key + "\":{\"ok\":true}";
        } else {
            results += "\"" + key + "\":{\"ok\":false,\"error\":\"encode failed\"}";
        }
    }

    keys += "}";
    results += "}";
    keysJson = keys;
    resultsJson = results;
}

bool IconPngByKey(const std::string& key, std::vector<BYTE>& out) {
    auto it = g_icons.find(key);
    if (it == g_icons.end() || it->second.empty()) return false;
    out = it->second;
    return true;
}
