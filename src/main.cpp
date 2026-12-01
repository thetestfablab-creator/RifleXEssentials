// RifleX Essentials — post-install toolkit for Windows (C++ / WebView2)
// Single standalone exe: UI is embedded as an RCDATA resource.

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <dwmapi.h>
#include <wbemidl.h>
#include <comdef.h>
#include <wrl.h>
#include <WebView2.h>
#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <cwctype>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "resource.h"

#pragma comment(lib, "wbemuuid.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

static const wchar_t* kAppName    = L"RifleX Essentials";
static const wchar_t* kAppVersion = L"1.0.0";
static const wchar_t* kRegKey     = L"Software\\RifleXEssentials";
static const wchar_t* kDataFolder = L"RifleXEssentials";
static const UINT     WM_APP_POST = WM_APP + 1;
static const UINT     WM_APP_DESTRUCT = WM_APP + 2;
static const UINT     WM_APP_UPDATE_RESTART = WM_APP + 3;
// Where auto-update checks GitHub Releases for a newer RifleXEssentials.exe
static const wchar_t* kUpdateOwner = L"thetestfablab-creator";
static const wchar_t* kUpdateRepo  = L"RifleXEssentials";

static HWND                            g_hwnd = nullptr;
static ComPtr<ICoreWebView2Controller> g_ctrl;
static ComPtr<ICoreWebView2>           g_web;
static std::atomic<bool>               g_scanning{false};
static std::atomic<bool>               g_installing{false};
static std::atomic<bool>               g_toolBusy{false};

// ───────────────────────────── string helpers ─────────────────────────────
static std::wstring Trim(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && iswspace(s[a])) ++a;
    while (b > a && iswspace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

static std::wstring Lower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return (wchar_t)towlower(c); });
    return s;
}

static std::wstring Esc(const std::wstring& s) {
    std::wstring o;
    o.reserve(s.size() + 8);
    for (wchar_t c : s) {
        switch (c) {
        case L'"':  o += L"\\\""; break;
        case L'\\': o += L"\\\\"; break;
        case L'\n': o += L"\\n"; break;
        case L'\r': o += L"\\r"; break;
        case L'\t': o += L"\\t"; break;
        default:
            if (c < 0x20) { wchar_t b[8]; swprintf_s(b, L"\\u%04x", (unsigned)c); o += b; }
            else o += c;
        }
    }
    return o;
}
static std::wstring Q(const std::wstring& s) { return L"\"" + Esc(s) + L"\""; }

static std::wstring FromBytes(const std::string& s, UINT cp) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(cp, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(cp, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
static std::string ToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

// Keep only the last few meaningful lines of console output (winget prints spinners).
static std::wstring Tail(const std::wstring& s, size_t maxLines = 6) {
    std::vector<std::wstring> lines;
    std::wstring cur;
    for (wchar_t c : s) {
        if (c == L'\n' || c == L'\r') { auto t = Trim(cur); if (t.size() > 1) lines.push_back(t); cur.clear(); }
        else cur += c;
    }
    auto t = Trim(cur); if (t.size() > 1) lines.push_back(t);
    std::wstring o;
    size_t start = lines.size() > maxLines ? lines.size() - maxLines : 0;
    for (size_t i = start; i < lines.size(); ++i) { if (!o.empty()) o += L"\n"; o += lines[i]; }
    if (o.size() > 1200) o = o.substr(o.size() - 1200);
    return o;
}

static std::wstring Base64Utf16(const std::wstring& w) {
    static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const unsigned char* p = reinterpret_cast<const unsigned char*>(w.data());
    size_t len = w.size() * sizeof(wchar_t);
    std::wstring o;
    for (size_t i = 0; i < len; i += 3) {
        unsigned v = p[i] << 16;
        if (i + 1 < len) v |= p[i + 1] << 8;
        if (i + 2 < len) v |= p[i + 2];
        o += (wchar_t)tbl[(v >> 18) & 63];
        o += (wchar_t)tbl[(v >> 12) & 63];
        o += i + 1 < len ? (wchar_t)tbl[(v >> 6) & 63] : L'=';
        o += i + 2 < len ? (wchar_t)tbl[v & 63] : L'=';
    }
    return o;
}

static std::wstring PsLiteral(const std::wstring& s) {  // single-quoted PowerShell literal
    std::wstring o = L"'";
    for (wchar_t c : s) { o += c; if (c == L'\'') o += L'\''; }
    return o + L"'";
}

// Post JSON to the page from any thread.
static void PostJson(const std::wstring& json) {
    if (g_hwnd) PostMessageW(g_hwnd, WM_APP_POST, 0, (LPARAM) new std::wstring(json));
}

// ───────────────────────────── process helpers ─────────────────────────────
struct RunResult { DWORD code; std::wstring out; };

static RunResult RunHidden(const std::wstring& cmdline, UINT outCp = CP_OEMCP) {
    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return { (DWORD)-1, L"CreatePipe failed" };
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{}; si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = wr; si.hStdError = wr; si.hStdInput = nullptr;

    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> buf(cmdline.begin(), cmdline.end()); buf.push_back(0);
    if (!CreateProcessW(nullptr, buf.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(rd); CloseHandle(wr);
        return { (DWORD)-1, L"ไม่สามารถเริ่มโปรเซสได้" };
    }
    CloseHandle(wr);
    std::string out; char b[4096]; DWORD n = 0;
    while (ReadFile(rd, b, sizeof(b), &n, nullptr) && n) out.append(b, n);
    CloseHandle(rd);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0; GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    return { code, FromBytes(out, outCp) };
}

static RunResult RunPowerShell(const std::wstring& script) {
    std::wstring full = L"$ProgressPreference='SilentlyContinue';[Console]::OutputEncoding=[Text.Encoding]::UTF8;" + script;
    return RunHidden(L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -EncodedCommand " + Base64Utf16(full), CP_UTF8);
}

// ───────────────────────────── auto-update (WinHTTP) ─────────────────────────────
static bool ParseUrl(const std::wstring& url, std::wstring& host, std::wstring& path) {
    size_t p = url.find(L"://");
    if (p == std::wstring::npos) return false;
    size_t s = p + 3;
    size_t slash = url.find(L'/', s);
    if (slash == std::wstring::npos) { host = url.substr(s); path = L"/"; }
    else { host = url.substr(s, slash - s); path = url.substr(slash); }
    return !host.empty();
}

static std::wstring HttpGetText(const std::wstring& host, const std::wstring& path, bool& ok) {
    ok = false;
    std::wstring out;
    HINTERNET hSession = WinHttpOpen(L"RifleXEssentials-Updater/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return out;
    WinHttpSetTimeouts(hSession, 8000, 8000, 15000, 15000);
    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET hRequest = hConnect ? WinHttpOpenRequest(hConnect, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    if (hRequest) {
        WinHttpAddRequestHeaders(hRequest, L"Accept: application/vnd.github+json\r\n", (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);
        BOOL res = WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
        if (res) res = WinHttpReceiveResponse(hRequest, nullptr);
        if (res) {
            DWORD status = 0, sz = sizeof(status);
            WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_FLAG_NUMBER | WINHTTP_QUERY_STATUS_CODE, WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
            if (status == 200) {
                std::string body;
                for (;;) {
                    DWORD avail = 0;
                    if (!WinHttpQueryDataAvailable(hRequest, &avail) || avail == 0) break;
                    std::vector<char> buf(avail);
                    DWORD read = 0;
                    if (!WinHttpReadData(hRequest, buf.data(), avail, &read)) break;
                    body.append(buf.data(), read);
                }
                out = FromBytes(body, CP_UTF8);
                ok = true;
            }
        }
    }
    if (hRequest) WinHttpCloseHandle(hRequest);
    if (hConnect) WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return out;
}

static bool DownloadFile(const std::wstring& url, const std::wstring& dest, const std::function<void(long long, long long)>& onProgress) {
    std::wstring host, path;
    if (!ParseUrl(url, host, path)) return false;
    bool ok = false;
    HINTERNET hSession = WinHttpOpen(L"RifleXEssentials-Updater/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;
    WinHttpSetTimeouts(hSession, 8000, 8000, 15000, 30000);
    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET hRequest = hConnect ? WinHttpOpenRequest(hConnect, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
    if (hRequest) {
        BOOL res = WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
        if (res) res = WinHttpReceiveResponse(hRequest, nullptr);
        if (res) {
            DWORD status = 0, sz = sizeof(status);
            WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_FLAG_NUMBER | WINHTTP_QUERY_STATUS_CODE, WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
            if (status == 200) {
                DWORD lenDw = 0, lsz = sizeof(lenDw);
                long long total = WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_FLAG_NUMBER | WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, &lenDw, &lsz, WINHTTP_NO_HEADER_INDEX) ? (long long)lenDw : 0;
                HANDLE f = CreateFileW(dest.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (f != INVALID_HANDLE_VALUE) {
                    long long got = 0;
                    for (;;) {
                        DWORD avail = 0;
                        if (!WinHttpQueryDataAvailable(hRequest, &avail) || avail == 0) break;
                        std::vector<char> buf(avail);
                        DWORD read = 0;
                        if (!WinHttpReadData(hRequest, buf.data(), avail, &read) || read == 0) break;
                        DWORD written = 0;
                        WriteFile(f, buf.data(), read, &written, nullptr);
                        got += read;
                        if (onProgress) onProgress(got, total);
                    }
                    CloseHandle(f);
                    ok = total == 0 || got == total;
                }
            }
        }
    }
    if (hRequest) WinHttpCloseHandle(hRequest);
    if (hConnect) WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
}

static std::wstring JsonStr(const std::wstring& json, const std::wstring& key) {
    std::wstring pat = L"\"" + key + L"\":\"";
    size_t p = json.find(pat);
    if (p == std::wstring::npos) return L"";
    p += pat.size();
    size_t e = p;
    while (e < json.size() && !(json[e] == L'"' && json[e - 1] != L'\\')) ++e;
    if (e >= json.size()) return L"";
    std::wstring raw = json.substr(p, e - p), out; out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) { if (raw[i] == L'\\' && i + 1 < raw.size()) out += raw[++i]; else out += raw[i]; }
    return out;
}

static std::wstring FindExeDownloadUrl(const std::wstring& json) {
    size_t pos = 0;
    const std::wstring key = L"\"browser_download_url\":\"";
    for (;;) {
        size_t p = json.find(key, pos);
        if (p == std::wstring::npos) return L"";
        p += key.size();
        size_t e = json.find(L'"', p);
        if (e == std::wstring::npos) return L"";
        std::wstring url = json.substr(p, e - p);
        std::wstring low = Lower(url);
        if (low.size() >= 4 && low.compare(low.size() - 4, 4, L".exe") == 0) return url;
        pos = e + 1;
    }
}

static std::vector<int> ParseVer(std::wstring v) {
    if (!v.empty() && (v[0] == L'v' || v[0] == L'V')) v.erase(0, 1);
    std::vector<int> parts; std::wstringstream ss(v); std::wstring tok;
    while (std::getline(ss, tok, L'.')) { try { parts.push_back(std::stoi(tok)); } catch (...) { parts.push_back(0); } }
    while (parts.size() < 3) parts.push_back(0);
    return parts;
}
static bool IsNewerVersion(const std::wstring& remote, const std::wstring& local) {
    auto r = ParseVer(remote), l = ParseVer(local);
    for (size_t i = 0; i < 3; ++i) if (r[i] != l[i]) return r[i] > l[i];
    return false;
}

// Downloads the new exe, then hands off to a small PowerShell script that waits for
// this process to exit, swaps the exe file, and relaunches it (Windows allows renaming
// a running exe, just not overwriting its bytes in place while it's locked).
static void ApplyUpdateAndRestart(const std::wstring& newExe) {
    wchar_t exeBuf[MAX_PATH]; GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
    std::wstring exe = exeBuf;
    wchar_t tmp[MAX_PATH]; GetTempPathW(MAX_PATH, tmp);
    std::wstring script = std::wstring(tmp) + L"rx_update_" + std::to_wstring(GetTickCount64()) + L".ps1";

    std::wstringstream ps;
    ps << L"$ErrorActionPreference='SilentlyContinue'\r\n"
       << L"$exe=" << PsLiteral(exe) << L"\r\n$new=" << PsLiteral(newExe) << L"\r\n"
       << L"$p=" << GetCurrentProcessId() << L"\r\n"
       << L"while(Get-Process -Id $p){ Start-Sleep -Milliseconds 300 }\r\n"
       << L"for($i=0;$i -lt 40;$i++){ try { Move-Item -LiteralPath $new -Destination $exe -Force; break } catch { Start-Sleep -Milliseconds 300 } }\r\n"
       << L"Start-Process -FilePath $exe\r\n"
       << L"Remove-Item -LiteralPath $MyInvocation.MyCommand.Path -Force\r\n";

    std::string body = "\xEF\xBB\xBF" + ToUtf8(ps.str());
    HANDLE f = CreateFileW(script.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD w = 0; WriteFile(f, body.data(), (DWORD)body.size(), &w, nullptr); CloseHandle(f);

    std::wstring cmd = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -File \"" + script + L"\"";
    std::vector<wchar_t> buf(cmd.begin(), cmd.end()); buf.push_back(0);
    STARTUPINFOW si{}; si.cb = sizeof(si); si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    }
    PostMessageW(g_hwnd, WM_APP_UPDATE_RESTART, 0, 0);
}

// Runs on the background "ready" thread, before anything else loads. Returns true if
// it found a newer release and is applying it (the process is on its way out, after
// posting progress to the UI); false if there was nothing to do — offline, already on
// the latest version, or the download failed — so the normal startup flow continues.
static bool TryAutoUpdate() {
    bool ok = false;
    std::wstring path = L"/repos/" + std::wstring(kUpdateOwner) + L"/" + kUpdateRepo + L"/releases/latest";
    std::wstring json = HttpGetText(L"api.github.com", path, ok);
    if (!ok || json.empty()) return false;
    std::wstring tag = JsonStr(json, L"tag_name");
    if (tag.empty() || !IsNewerVersion(tag, kAppVersion)) return false;
    std::wstring url = FindExeDownloadUrl(json);
    if (url.empty()) return false;

    PostJson(L"{\"type\":\"update\",\"state\":\"available\",\"version\":" + Q(tag) + L"}");

    wchar_t tmp[MAX_PATH]; GetTempPathW(MAX_PATH, tmp);
    std::wstring newExe = std::wstring(tmp) + L"RifleXEssentials_new_" + std::to_wstring(GetTickCount64()) + L".exe";
    int lastPct = -1;
    bool dlOk = DownloadFile(url, newExe, [&](long long got, long long total) {
        int pct = total > 0 ? (int)(got * 100 / total) : 0;
        if (pct != lastPct) { lastPct = pct; PostJson(L"{\"type\":\"update\",\"state\":\"downloading\",\"pct\":" + std::to_wstring(pct) + L"}"); }
    });
    if (!dlOk) { DeleteFileW(newExe.c_str()); PostJson(L"{\"type\":\"update\",\"state\":\"error\"}"); return false; }

    PostJson(L"{\"type\":\"update\",\"state\":\"restarting\"}");
    ApplyUpdateAndRestart(newExe);
    return true;
}

// ───────────────────────────── registry helpers ─────────────────────────────
static std::wstring RegStr(HKEY h, const wchar_t* sub, const wchar_t* name) {
    wchar_t buf[1024]; DWORD sz = sizeof(buf);
    if (RegGetValueW(h, sub, name, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, buf, &sz) == ERROR_SUCCESS) return Trim(buf);
    return L"";
}
static DWORD RegDword(HKEY h, const wchar_t* sub, const wchar_t* name, DWORD def = 0) {
    DWORD v = 0, sz = sizeof(v);
    if (RegGetValueW(h, sub, name, RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS) return v;
    return def;
}
static bool TosAccepted() { return RegDword(HKEY_CURRENT_USER, kRegKey, L"TosAccepted") == 1; }
static void SetTosAccepted() {
    HKEY h; if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegKey, 0, nullptr, 0, KEY_WRITE, nullptr, &h, nullptr) == ERROR_SUCCESS) {
        DWORD one = 1; RegSetValueExW(h, L"TosAccepted", 0, REG_DWORD, (BYTE*)&one, sizeof(one)); RegCloseKey(h);
    }
}

static std::wstring DataRoot() {
    PWSTR p = nullptr; std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p))) { r = p; CoTaskMemFree(p); }
    return r + L"\\" + kDataFolder;
}

// ───────────────────────────── WMI ─────────────────────────────
using Row = std::map<std::wstring, std::wstring>;

static std::wstring VarStr(VARIANT& v) {
    if (v.vt == VT_NULL || v.vt == VT_EMPTY) return L"";
    if (v.vt == VT_BSTR) return Trim(v.bstrVal ? v.bstrVal : L"");
    VARIANT t; VariantInit(&t); std::wstring s;
    if (SUCCEEDED(VariantChangeType(&t, &v, 0, VT_BSTR)) && t.bstrVal) s = t.bstrVal;
    VariantClear(&t);
    return Trim(s);
}

static IWbemServices* WmiConnect(IWbemLocator* loc, const wchar_t* ns) {
    IWbemServices* svc = nullptr;
    if (FAILED(loc->ConnectServer(_bstr_t(ns), nullptr, nullptr, nullptr, 0, nullptr, nullptr, &svc))) return nullptr;
    CoSetProxyBlanket(svc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                      RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
    return svc;
}

static std::vector<Row> Wmi(IWbemServices* svc, const wchar_t* wql, std::initializer_list<const wchar_t*> props) {
    std::vector<Row> rows;
    if (!svc) return rows;
    ComPtr<IEnumWbemClassObject> en;
    if (FAILED(svc->ExecQuery(_bstr_t(L"WQL"), _bstr_t(wql), WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, en.GetAddressOf())))
        return rows;
    for (;;) {
        ComPtr<IWbemClassObject> obj; ULONG got = 0;
        HRESULT hr = en->Next(5000, 1, obj.GetAddressOf(), &got);
        if (FAILED(hr) || got == 0) break;
        Row r;
        for (auto p : props) {
            VARIANT v; VariantInit(&v);
            if (SUCCEEDED(obj->Get(p, 0, &v, nullptr, nullptr))) r[p] = VarStr(v);
            VariantClear(&v);
        }
        rows.push_back(std::move(r));
    }
    return rows;
}

// Real VRAM from the display adapter class key (WMI AdapterRAM is capped at 4 GB).
static std::map<std::wstring, unsigned long long> ReadVram() {
    std::map<std::wstring, unsigned long long> m;
    const wchar_t* cls = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}";
    HKEY h;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, cls, 0, KEY_READ, &h) != ERROR_SUCCESS) return m;
    for (DWORD i = 0;; ++i) {
        wchar_t name[256]; DWORD nl = 256;
        if (RegEnumKeyExW(h, i, name, &nl, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        std::wstring desc = RegStr(h, name, L"DriverDesc");
        if (desc.empty()) continue;
        unsigned long long q = 0; DWORD sz = sizeof(q);
        if (RegGetValueW(h, name, L"HardwareInformation.qwMemorySize", RRF_RT_ANY, nullptr, &q, &sz) != ERROR_SUCCESS || q == 0) {
            DWORD d = 0; sz = sizeof(d);
            if (RegGetValueW(h, name, L"HardwareInformation.MemorySize", RRF_RT_ANY, nullptr, &d, &sz) == ERROR_SUCCESS) q = d;
        }
        if (q) m[desc] = std::max(m[desc], q);
    }
    RegCloseKey(h);
    return m;
}

// ───────────────────────────── installed software ─────────────────────────────
struct App { std::wstring name, ver, pub; };

static void EnumUninstall(HKEY root, REGSAM view, std::vector<App>& out, std::set<std::wstring>& seen) {
    const wchar_t* path = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
    HKEY h;
    if (RegOpenKeyExW(root, path, 0, KEY_READ | view, &h) != ERROR_SUCCESS) return;
    for (DWORD i = 0;; ++i) {
        wchar_t sub[512]; DWORD sl = 512;
        LONG r = RegEnumKeyExW(h, i, sub, &sl, nullptr, nullptr, nullptr, nullptr);
        if (r == ERROR_NO_MORE_ITEMS) break;
        if (r != ERROR_SUCCESS) continue;
        std::wstring n = RegStr(h, sub, L"DisplayName");
        if (n.empty()) continue;
        std::wstring key = Lower(n);
        if (!seen.insert(key).second) continue;
        out.push_back({ n, RegStr(h, sub, L"DisplayVersion"), RegStr(h, sub, L"Publisher") });
    }
    RegCloseKey(h);
}

static std::vector<App> InstalledApps() {
    std::vector<App> apps; std::set<std::wstring> seen;
    EnumUninstall(HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY, apps, seen);
    EnumUninstall(HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY, apps, seen);
    EnumUninstall(HKEY_CURRENT_USER, 0, apps, seen);
    // Store / AppX packages (Armoury Crate, NVIDIA Control Panel, Windows Terminal, ...)
    auto r = RunPowerShell(L"Get-AppxPackage | ForEach-Object { $_.Name + '|' + $_.Version }");
    std::wstringstream ss(r.out); std::wstring line;
    while (std::getline(ss, line)) {
        line = Trim(line);
        auto bar = line.find(L'|');
        if (bar == std::wstring::npos) continue;
        std::wstring n = line.substr(0, bar);
        if (!seen.insert(Lower(n)).second) continue;
        apps.push_back({ n, line.substr(bar + 1), L"Microsoft Store" });
    }
    return apps;
}

// ───────────────────────────── scan ─────────────────────────────
static void ScanThread() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::wstringstream js;
    js << L"{\"type\":\"scan\"";

    ComPtr<IWbemLocator> loc;
    IWbemServices* cim = nullptr; IWbemServices* stor = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&loc)))) {
        cim  = WmiConnect(loc.Get(), L"ROOT\\CIMV2");
        stor = WmiConnect(loc.Get(), L"ROOT\\Microsoft\\Windows\\Storage");
    }

    // CPU
    auto cpu = Wmi(cim, L"SELECT Name,Manufacturer,NumberOfCores,NumberOfLogicalProcessors,MaxClockSpeed,SocketDesignation FROM Win32_Processor",
                   { L"Name", L"Manufacturer", L"NumberOfCores", L"NumberOfLogicalProcessors", L"MaxClockSpeed", L"SocketDesignation" });
    js << L",\"cpu\":{";
    if (!cpu.empty()) {
        auto& c = cpu[0];
        js << L"\"name\":" << Q(c[L"Name"]) << L",\"maker\":" << Q(c[L"Manufacturer"])
           << L",\"cores\":" << Q(c[L"NumberOfCores"]) << L",\"threads\":" << Q(c[L"NumberOfLogicalProcessors"])
           << L",\"clock\":" << Q(c[L"MaxClockSpeed"]) << L",\"socket\":" << Q(c[L"SocketDesignation"]);
    }
    js << L"}";

    // GPU
    auto vram = ReadVram();
    auto gpus = Wmi(cim, L"SELECT Name,DriverVersion,DriverDate,AdapterCompatibility,CurrentHorizontalResolution,CurrentVerticalResolution,CurrentRefreshRate FROM Win32_VideoController",
                    { L"Name", L"DriverVersion", L"DriverDate", L"AdapterCompatibility", L"CurrentHorizontalResolution", L"CurrentVerticalResolution", L"CurrentRefreshRate" });
    js << L",\"gpus\":[";
    bool first = true;
    for (auto& g : gpus) {
        std::wstring n = g[L"Name"];
        if (n.find(L"Basic Display") != std::wstring::npos || n.find(L"Remote Display") != std::wstring::npos) continue;
        unsigned long long vr = vram.count(n) ? vram[n] : 0;
        if (!first) js << L","; first = false;
        js << L"{\"name\":" << Q(n) << L",\"vendor\":" << Q(g[L"AdapterCompatibility"]) << L",\"driver\":" << Q(g[L"DriverVersion"])
           << L",\"driverDate\":" << Q(g[L"DriverDate"].substr(0, 8)) << L",\"vram\":\"" << vr << L"\""
           << L",\"w\":" << Q(g[L"CurrentHorizontalResolution"]) << L",\"h\":" << Q(g[L"CurrentVerticalResolution"])
           << L",\"hz\":" << Q(g[L"CurrentRefreshRate"]) << L"}";
    }
    js << L"]";

    // RAM
    MEMORYSTATUSEX ms{}; ms.dwLength = sizeof(ms); GlobalMemoryStatusEx(&ms);
    auto mods = Wmi(cim, L"SELECT Capacity,Speed,ConfiguredClockSpeed,Manufacturer,PartNumber,SMBIOSMemoryType,DeviceLocator FROM Win32_PhysicalMemory",
                    { L"Capacity", L"Speed", L"ConfiguredClockSpeed", L"Manufacturer", L"PartNumber", L"SMBIOSMemoryType", L"DeviceLocator" });
    js << L",\"ram\":{\"total\":\"" << ms.ullTotalPhys << L"\",\"avail\":\"" << ms.ullAvailPhys << L"\",\"modules\":[";
    first = true;
    for (auto& m : mods) {
        if (!first) js << L","; first = false;
        js << L"{\"cap\":" << Q(m[L"Capacity"]) << L",\"speed\":" << Q(m[L"Speed"]) << L",\"cfg\":" << Q(m[L"ConfiguredClockSpeed"])
           << L",\"maker\":" << Q(m[L"Manufacturer"]) << L",\"part\":" << Q(m[L"PartNumber"])
           << L",\"type\":" << Q(m[L"SMBIOSMemoryType"]) << L",\"slot\":" << Q(m[L"DeviceLocator"]) << L"}";
    }
    js << L"]}";

    // Mainboard + BIOS
    auto bb   = Wmi(cim, L"SELECT Manufacturer,Product,Version FROM Win32_BaseBoard", { L"Manufacturer", L"Product", L"Version" });
    auto bios = Wmi(cim, L"SELECT SMBIOSBIOSVersion,ReleaseDate,Manufacturer FROM Win32_BIOS", { L"SMBIOSBIOSVersion", L"ReleaseDate", L"Manufacturer" });
    js << L",\"board\":{";
    js << L"\"maker\":" << Q(bb.empty() ? L"" : bb[0][L"Manufacturer"]) << L",\"product\":" << Q(bb.empty() ? L"" : bb[0][L"Product"])
       << L",\"bios\":" << Q(bios.empty() ? L"" : bios[0][L"SMBIOSBIOSVersion"])
       << L",\"biosDate\":" << Q(bios.empty() ? L"" : bios[0][L"ReleaseDate"].substr(0, 8)) << L"}";

    // OS
    auto os = Wmi(cim, L"SELECT Caption,Version,BuildNumber,OSArchitecture FROM Win32_OperatingSystem", { L"Caption", L"Version", L"BuildNumber", L"OSArchitecture" });
    std::wstring disp = RegStr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"DisplayVersion");
    wchar_t pc[MAX_COMPUTERNAME_LENGTH + 1]; DWORD pcl = MAX_COMPUTERNAME_LENGTH + 1; GetComputerNameW(pc, &pcl);
    js << L",\"os\":{";
    if (!os.empty()) js << L"\"name\":" << Q(os[0][L"Caption"]) << L",\"build\":" << Q(os[0][L"BuildNumber"]) << L",\"arch\":" << Q(os[0][L"OSArchitecture"]) << L",";
    js << L"\"release\":" << Q(disp) << L",\"pc\":" << Q(pc) << L"}";

    // Storage
    auto disks = Wmi(stor, L"SELECT FriendlyName,MediaType,BusType,Size FROM MSFT_PhysicalDisk", { L"FriendlyName", L"MediaType", L"BusType", L"Size" });
    js << L",\"disks\":[";
    first = true;
    for (auto& d : disks) {
        if (!first) js << L","; first = false;
        js << L"{\"name\":" << Q(d[L"FriendlyName"]) << L",\"media\":" << Q(d[L"MediaType"]) << L",\"bus\":" << Q(d[L"BusType"]) << L",\"size\":" << Q(d[L"Size"]) << L"}";
    }
    js << L"]";

    if (cim) cim->Release();
    if (stor) stor->Release();
    loc.Reset();

    // Installed apps
    auto apps = InstalledApps();
    js << L",\"apps\":[";
    first = true;
    for (auto& a : apps) {
        if (!first) js << L","; first = false;
        js << L"{\"n\":" << Q(a.name) << L",\"v\":" << Q(a.ver) << L",\"p\":" << Q(a.pub) << L"}";
    }
    js << L"]}";

    PostJson(js.str());
    CoUninitialize();
    g_scanning = false;
}

// ───────────────────────────── winget install queue ─────────────────────────────
static bool ValidId(const std::wstring& id) {
    if (id.empty() || id.size() > 128) return false;
    for (wchar_t c : id) if (!(iswalnum(c) || c == L'.' || c == L'-' || c == L'_' || c == L'+')) return false;
    return true;
}

static void InstallThread(std::vector<std::wstring> ids) {
    for (auto& id : ids) PostJson(L"{\"type\":\"install\",\"id\":" + Q(id) + L",\"state\":\"queued\"}");
    for (auto& id : ids) {
        PostJson(L"{\"type\":\"install\",\"id\":" + Q(id) + L",\"state\":\"running\"}");
        auto r = RunHidden(L"winget install --id " + id +
                           L" -e --source winget --silent --accept-package-agreements --accept-source-agreements --disable-interactivity");
        std::wstring state;
        if (r.code == 0) state = L"done";
        else if (r.code == 0x8A15002B || r.code == 0x8A150061 || r.code == 0x8A150109) state = L"already";
        else state = L"fail";
        wchar_t hex[16]; swprintf_s(hex, L"0x%08X", r.code);
        PostJson(L"{\"type\":\"install\",\"id\":" + Q(id) + L",\"state\":\"" + state + L"\",\"code\":\"" + hex + L"\",\"msg\":" + Q(Tail(r.out, 3)) + L"}");
    }
    PostJson(L"{\"type\":\"installEnd\"}");
    g_installing = false;
}

// ───────────────────────────── tools (whitelisted) ─────────────────────────────
static const std::map<std::wstring, std::wstring>& ToolScripts() {
    static const std::map<std::wstring, std::wstring> m = {
        { L"dns", L"ipconfig /flushdns | Out-String" },
        { L"restore", L"Enable-ComputerRestore -Drive \"$env:SystemDrive\\\" -ErrorAction SilentlyContinue; "
                      L"Checkpoint-Computer -Description 'RifleX Essentials' -RestorePointType MODIFY_SETTINGS; 'Restore point created'" },
        { L"ultimate", L"$o = powercfg -duplicatescheme e9a42b02-d5df-448d-aa00-03f14749eb61 | Out-String; "
                       L"if($o -match '([0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12})'){ powercfg -setactive $matches[1]; 'Ultimate Performance: active' } else { $o }" },
        { L"balanced", L"powercfg -setactive 381b4222-f694-41f0-9685-ff5bb260df2e; 'Balanced: active'" },
        { L"ext", L"Set-ItemProperty 'HKCU:\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced' -Name HideFileExt -Value 0 -Type DWord; 'File extensions are now visible'" },
        { L"hidden", L"Set-ItemProperty 'HKCU:\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced' -Name Hidden -Value 1 -Type DWord; 'Hidden files are now visible'" },
        { L"dark", L"$k='HKCU:\\Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize'; "
                   L"Set-ItemProperty $k -Name AppsUseLightTheme -Value 0 -Type DWord; Set-ItemProperty $k -Name SystemUsesLightTheme -Value 0 -Type DWord; 'Dark mode on'" },
        { L"gamemode", L"$k='HKCU:\\Software\\Microsoft\\GameBar'; if(!(Test-Path $k)){ New-Item $k | Out-Null }; "
                       L"Set-ItemProperty $k -Name AutoGameModeEnabled -Value 1 -Type DWord; 'Game Mode on'" },
        { L"classic", L"$k='HKCU:\\Software\\Classes\\CLSID\\{86ca1aa0-34aa-4e8b-a509-50c905bae2a2}\\InprocServer32'; "
                      L"if(!(Test-Path $k)){ New-Item $k -Force | Out-Null }; Set-Item $k -Value ''; Stop-Process -Name explorer -Force; 'Classic context menu on'" },
        { L"modern", L"Remove-Item 'HKCU:\\Software\\Classes\\CLSID\\{86ca1aa0-34aa-4e8b-a509-50c905bae2a2}' -Recurse -Force -ErrorAction SilentlyContinue; "
                     L"Stop-Process -Name explorer -Force; 'Windows 11 context menu restored'" },
        { L"temp", L"$n=0; Get-ChildItem $env:TEMP -Force -ErrorAction SilentlyContinue | Where-Object { $_.Name -ne 'RifleXEssentials' } | "
                   L"ForEach-Object { try { Remove-Item $_.FullName -Recurse -Force -ErrorAction Stop; $n++ } catch {} }; \"Removed $n items from TEMP\"" },
        { L"upgrade", L"winget upgrade --all --silent --source winget --accept-package-agreements --accept-source-agreements --disable-interactivity | Out-String" },
    };
    return m;
}

static void ToolThread(std::wstring key) {
    auto& m = ToolScripts();
    auto it = m.find(key);
    if (it == m.end()) { g_toolBusy = false; return; }
    auto r = RunPowerShell(it->second);
    PostJson(L"{\"type\":\"tool\",\"key\":" + Q(key) + L",\"ok\":" + (r.code == 0 ? L"true" : L"false") + L",\"out\":" + Q(Tail(r.out)) + L"}");
    g_toolBusy = false;
}

static void LaunchSystem(const std::wstring& key) {
    static const std::map<std::wstring, std::wstring> m = {
        { L"devmgmt", L"devmgmt.msc" }, { L"update", L"ms-settings:windowsupdate" }, { L"cleanmgr", L"cleanmgr.exe" },
        { L"msinfo", L"msinfo32.exe" }, { L"taskmgr", L"taskmgr.exe" }, { L"apps", L"ms-settings:appsfeatures" },
        { L"display", L"ms-settings:display" }, { L"sound", L"mmsys.cpl" }, { L"power", L"powercfg.cpl" },
        { L"startup", L"ms-settings:startupapps" }, { L"network", L"ncpa.cpl" }, { L"diskmgmt", L"diskmgmt.msc" },
    };
    auto it = m.find(key);
    if (it != m.end()) ShellExecuteW(g_hwnd, L"open", it->second.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

static void OpenUrl(const std::wstring& url) {
    if (url.rfind(L"https://", 0) == 0 && url.find_first_of(L" \"<>") == std::wstring::npos)
        ShellExecuteW(g_hwnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// ───────────────────────────── self-destruct ─────────────────────────────
// Removes ONLY this app: the exe, its WebView2/data folder, its registry key and the
// traces Windows keeps about this exe (Prefetch, MuiCache, Compatibility Assistant,
// Recent shortcuts, launcher lines in PowerShell history). Installed programs and
// tweaks the user applied stay as they are.
static void SelfDestruct() {
    wchar_t exeBuf[MAX_PATH]; GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
    std::wstring exe = exeBuf;
    std::wstring exeName = PathFindFileNameW(exeBuf);
    std::wstring stem = exeName.substr(0, exeName.find_last_of(L'.'));
    std::wstring upperName = exeName; std::transform(upperName.begin(), upperName.end(), upperName.begin(), towupper);
    std::wstring data = DataRoot();

    wchar_t tmp[MAX_PATH]; GetTempPathW(MAX_PATH, tmp);
    std::wstring script = std::wstring(tmp) + L"rx_cleanup_" + std::to_wstring(GetTickCount64()) + L".ps1";

    std::wstringstream ps;
    ps << L"$ErrorActionPreference='SilentlyContinue'\r\n"
       << L"$exe=" << PsLiteral(exe) << L"\r\n"
       << L"$data=" << PsLiteral(data) << L"\r\n"
       << L"$p=" << GetCurrentProcessId() << L"\r\n"
       << L"while(Get-Process -Id $p){ Start-Sleep -Milliseconds 250 }\r\n"
       << L"for($i=0;$i -lt 80;$i++){\r\n"
       << L"  if(Test-Path -LiteralPath $exe){ Remove-Item -LiteralPath $exe -Force }\r\n"
       << L"  if(Test-Path -LiteralPath $data){ Remove-Item -LiteralPath $data -Recurse -Force }\r\n"
       << L"  if(-not (Test-Path -LiteralPath $exe) -and -not (Test-Path -LiteralPath $data)){ break }\r\n"
       << L"  Start-Sleep -Milliseconds 400\r\n"
       << L"}\r\n"
       << L"$dir=Split-Path -LiteralPath $exe\r\n"
       << L"if((Test-Path -LiteralPath $dir) -and -not (Get-ChildItem -LiteralPath $dir -Force)){ Remove-Item -LiteralPath $dir -Force }\r\n"
       << L"Remove-Item -Path 'HKCU:\\" << kRegKey << L"' -Recurse -Force\r\n"
       << L"Get-ChildItem \"$env:WINDIR\\Prefetch\" -Filter " << PsLiteral(upperName + L"-*.pf") << L" | Remove-Item -Force\r\n"
       << L"foreach($k in @('HKCU:\\Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\Shell\\MuiCache',"
       << L"'HKCU:\\Software\\Microsoft\\Windows NT\\CurrentVersion\\AppCompatFlags\\Compatibility Assistant\\Store')){\r\n"
       << L"  if(Test-Path $k){ (Get-Item $k).Property | Where-Object { $_.StartsWith($exe,[StringComparison]::OrdinalIgnoreCase) } | "
       << L"ForEach-Object { Remove-ItemProperty -Path $k -Name $_ -Force } }\r\n"
       << L"}\r\n"
       << L"Get-ChildItem \"$env:APPDATA\\Microsoft\\Windows\\Recent\" -Filter " << PsLiteral(stem + L"*") << L" | Remove-Item -Force\r\n"
       << L"$h=\"$env:APPDATA\\Microsoft\\Windows\\PowerShell\\PSReadLine\\ConsoleHost_history.txt\"\r\n"
       << L"if(Test-Path $h){ $l=Get-Content $h | Where-Object { $_ -notmatch 'RifleXEssentials' }; Set-Content -Path $h -Value $l -Encoding UTF8 }\r\n"
       << L"Remove-Item -LiteralPath $MyInvocation.MyCommand.Path -Force\r\n";

    std::string body = "\xEF\xBB\xBF" + ToUtf8(ps.str());
    HANDLE f = CreateFileW(script.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        MessageBoxW(g_hwnd, L"ไม่สามารถเตรียมการลบตัวเองได้", kAppName, MB_ICONERROR);
        return;
    }
    DWORD w = 0; WriteFile(f, body.data(), (DWORD)body.size(), &w, nullptr); CloseHandle(f);

    std::wstring cmd = L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -File \"" + script + L"\"";
    std::vector<wchar_t> buf(cmd.begin(), cmd.end()); buf.push_back(0);
    STARTUPINFOW si{}; si.cb = sizeof(si); si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    }
    if (g_ctrl) { g_ctrl->Close(); }
    g_web.Reset(); g_ctrl.Reset();
    DestroyWindow(g_hwnd);
}

// ───────────────────────────── message bridge ─────────────────────────────
static void OnWebMessage(const std::wstring& msg) {
    size_t bar = msg.find(L'|');
    std::wstring cmd = msg.substr(0, bar);
    std::wstring arg = bar == std::wstring::npos ? L"" : msg.substr(bar + 1);

    if (cmd == L"ready") {
        std::thread([] {
            if (TryAutoUpdate()) return;  // found a newer release; process is restarting into it
            PostJson(L"{\"type\":\"state\",\"tos\":" + std::wstring(TosAccepted() ? L"true" : L"false") +
                     L",\"admin\":" + (IsUserAnAdmin() ? L"true" : L"false") + L",\"version\":" + Q(kAppVersion) + L"}");
            auto r = RunHidden(L"winget --version");
            PostJson(L"{\"type\":\"winget\",\"ok\":" + std::wstring(r.code == 0 ? L"true" : L"false") + L",\"ver\":" + Q(Trim(r.out)) + L"}");
        }).detach();
    } else if (cmd == L"scan") {
        bool expected = false;
        if (g_scanning.compare_exchange_strong(expected, true)) std::thread(ScanThread).detach();
    } else if (cmd == L"install") {
        std::vector<std::wstring> ids; std::wstringstream ss(arg); std::wstring id;
        while (std::getline(ss, id, L',')) { id = Trim(id); if (ValidId(id)) ids.push_back(id); }
        bool expected = false;
        if (!ids.empty() && g_installing.compare_exchange_strong(expected, true)) std::thread(InstallThread, ids).detach();
    } else if (cmd == L"tool") {
        bool expected = false;
        if (g_toolBusy.compare_exchange_strong(expected, true)) std::thread(ToolThread, arg).detach();
        else PostJson(L"{\"type\":\"tool\",\"key\":" + Q(arg) + L",\"ok\":false,\"out\":\"busy\"}");
    } else if (cmd == L"launch") {
        LaunchSystem(arg);
    } else if (cmd == L"open") {
        OpenUrl(arg);
    } else if (cmd == L"tos") {
        SetTosAccepted();
    } else if (cmd == L"quit") {
        PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
    } else if (cmd == L"destruct") {
        if (arg == L"CONFIRMED") PostMessageW(g_hwnd, WM_APP_DESTRUCT, 0, 0);  // leave the WebView2 callback first
    }
}

static std::wstring LoadUi() {
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_UI), RT_RCDATA);
    if (!r) return L"<h1>UI resource missing</h1>";
    HGLOBAL g = LoadResource(nullptr, r);
    const char* p = static_cast<const char*>(LockResource(g));
    DWORD n = SizeofResource(nullptr, r);
    return FromBytes(std::string(p, n), CP_UTF8);
}

static void Resize() {
    if (!g_ctrl) return;
    RECT rc; GetClientRect(g_hwnd, &rc);
    g_ctrl->put_Bounds(rc);
}

static void InitWebView() {
    std::wstring dataDir = DataRoot() + L"\\WebView2";
    HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(nullptr, dataDir.c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [](HRESULT res, ICoreWebView2Environment* env) -> HRESULT {
                if (FAILED(res) || !env) {
                    if (MessageBoxW(g_hwnd, L"ไม่พบ Microsoft Edge WebView2 Runtime\nต้องการเปิดหน้าดาวน์โหลดหรือไม่?", kAppName, MB_YESNO | MB_ICONWARNING) == IDYES)
                        ShellExecuteW(nullptr, L"open", L"https://developer.microsoft.com/microsoft-edge/webview2/", nullptr, nullptr, SW_SHOWNORMAL);
                    PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
                    return S_OK;
                }
                env->CreateCoreWebView2Controller(g_hwnd,
                    Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                        [](HRESULT res2, ICoreWebView2Controller* c) -> HRESULT {
                            if (FAILED(res2) || !c) return S_OK;
                            g_ctrl = c;
                            g_ctrl->get_CoreWebView2(&g_web);

                            ComPtr<ICoreWebView2Controller2> c2;
                            if (SUCCEEDED(g_ctrl.As(&c2))) { COREWEBVIEW2_COLOR bg{ 255, 9, 11, 15 }; c2->put_DefaultBackgroundColor(bg); }

                            ComPtr<ICoreWebView2Settings> st;
                            g_web->get_Settings(&st);
#ifdef NDEBUG
                            st->put_AreDevToolsEnabled(FALSE);
                            st->put_AreDefaultContextMenusEnabled(FALSE);
#endif
                            st->put_IsStatusBarEnabled(FALSE);
                            st->put_IsZoomControlEnabled(FALSE);
                            ComPtr<ICoreWebView2Settings3> st3;
                            if (SUCCEEDED(st.As(&st3))) st3->put_AreBrowserAcceleratorKeysEnabled(FALSE);

                            EventRegistrationToken t1, t2, t3;
                            g_web->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                                [](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) -> HRESULT {
                                    LPWSTR s = nullptr;
                                    if (SUCCEEDED(a->TryGetWebMessageAsString(&s)) && s) { OnWebMessage(s); CoTaskMemFree(s); }
                                    return S_OK;
                                }).Get(), &t1);
                            // Links never open inside the app: send https links to the default browser.
                            g_web->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                                [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) -> HRESULT {
                                    a->put_Handled(TRUE);
                                    LPWSTR u = nullptr;
                                    if (SUCCEEDED(a->get_Uri(&u)) && u) { OpenUrl(u); CoTaskMemFree(u); }
                                    return S_OK;
                                }).Get(), &t2);
                            g_web->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
                                [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* a) -> HRESULT {
                                    LPWSTR u = nullptr;
                                    if (SUCCEEDED(a->get_Uri(&u)) && u) {
                                        std::wstring s = u; CoTaskMemFree(u);
                                        if (s.rfind(L"data:", 0) != 0 && s.rfind(L"about:", 0) != 0) { a->put_Cancel(TRUE); OpenUrl(s); }
                                    }
                                    return S_OK;
                                }).Get(), &t3);

                            Resize();
                            g_web->NavigateToString(LoadUi().c_str());
                            return S_OK;
                        }).Get());
                return S_OK;
            }).Get());
    if (FAILED(hr)) {
        MessageBoxW(g_hwnd, L"ไม่สามารถเริ่ม WebView2 ได้ กรุณาติดตั้ง WebView2 Runtime", kAppName, MB_ICONERROR);
        PostMessageW(g_hwnd, WM_CLOSE, 0, 0);
    }
}

// ───────────────────────────── window ─────────────────────────────
static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_SIZE: Resize(); return 0;
    case WM_GETMINMAXINFO: {
        auto* mm = reinterpret_cast<MINMAXINFO*>(l);
        UINT dpi = GetDpiForWindow(h); if (!dpi) dpi = 96;
        mm->ptMinTrackSize.x = MulDiv(760, dpi, 96);
        mm->ptMinTrackSize.y = MulDiv(540, dpi, 96);
        return 0;
    }
    case WM_APP_POST: {
        std::unique_ptr<std::wstring> p(reinterpret_cast<std::wstring*>(l));
        if (g_web) g_web->PostWebMessageAsJson(p->c_str());
        return 0;
    }
    case WM_APP_DESTRUCT:
        SelfDestruct();
        return 0;
    case WM_APP_UPDATE_RESTART:
        DestroyWindow(h);
        return 0;
    case WM_CLOSE:
        if (g_installing && MessageBoxW(h, L"กำลังติดตั้งโปรแกรมอยู่ ต้องการปิดจริงหรือไม่?", kAppName, MB_YESNO | MB_ICONQUESTION) != IDYES)
            return 0;
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        if (g_ctrl) g_ctrl->Close();
        g_web.Reset(); g_ctrl.Reset();
        g_hwnd = nullptr;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, PWSTR, int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    CoInitializeSecurity(nullptr, -1, nullptr, nullptr, RPC_C_AUTHN_LEVEL_DEFAULT, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE, nullptr);

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\RifleXEssentials.Single");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND other = FindWindowW(L"RifleXEssentialsWnd", nullptr)) { ShowWindow(other, SW_RESTORE); SetForegroundWindow(other); }
        return 0;
    }

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB(9, 11, 15));
    wc.lpszClassName = L"RifleXEssentialsWnd";
    wc.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(IDI_APP));
    wc.hIconSm = wc.hIcon;
    RegisterClassExW(&wc);

    UINT dpi = GetDpiForSystem();
    int ww = MulDiv(1320, dpi, 96), wh = MulDiv(840, dpi, 96);
    RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    ww = std::min<int>(ww, wa.right - wa.left); wh = std::min<int>(wh, wa.bottom - wa.top);
    int x = wa.left + ((wa.right - wa.left) - ww) / 2, y = wa.top + ((wa.bottom - wa.top) - wh) / 2;

    g_hwnd = CreateWindowExW(0, wc.lpszClassName, kAppName, WS_OVERLAPPEDWINDOW, x, y, ww, wh, nullptr, nullptr, hi, nullptr);

    BOOL dark = TRUE;
    DwmSetWindowAttribute(g_hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
    COLORREF cap = RGB(9, 11, 15), txt = RGB(220, 226, 236);
    DwmSetWindowAttribute(g_hwnd, 35 /*DWMWA_CAPTION_COLOR*/, &cap, sizeof(cap));
    DwmSetWindowAttribute(g_hwnd, 36 /*DWMWA_TEXT_COLOR*/, &txt, sizeof(txt));
    int corner = 2; DwmSetWindowAttribute(g_hwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &corner, sizeof(corner));

    ShowWindow(g_hwnd, show);
    UpdateWindow(g_hwnd);
    InitWebView();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) { TranslateMessage(&msg); DispatchMessageW(&msg); }

    if (mutex) { ReleaseMutex(mutex); CloseHandle(mutex); }
    CoUninitialize();
    return 0;
}
